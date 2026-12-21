"""Python wrapper for the padrig CLI.

Find the executable via ``Padrig(binary=...)``, ``PADRIG_BIN``, or ``PATH``.
The classes and helpers below mirror the CLI commands and raise
``PadrigError`` on non-zero exit unless ``check=False``.
"""

from __future__ import annotations

import errno
import math
import os
import shutil
import subprocess
import threading
from dataclasses import dataclass
from typing import Any, List, Mapping, Optional, Sequence, Tuple, Union

__all__ = [
    "CommandResult",
    "Padrig",
    "PadrigError",
    "PadrigNotFoundError",
    "PadrigTimeoutError",
    "__version__",
    "default_binary",
    "demo",
    "expect",
    "play",
    "popen",
    "remap",
    "run",
    "validate",
    "version",
]

__version__ = "0.2.0"

PathLike = Union[str, "os.PathLike[str]"]

# After SIGTERM, give the CLI this long to close its backend cleanly before SIGKILL.
_TIMEOUT_GRACE_S = 0.5


class PadrigNotFoundError(FileNotFoundError):
    """Raised when the ``padrig`` executable cannot be found or executed."""


@dataclass(frozen=True)
class CommandResult:
    """Result of one ``padrig`` invocation."""

    args: Tuple[str, ...]
    returncode: int
    stdout: str
    stderr: str

    @property
    def ok(self) -> bool:
        return self.returncode == 0


class PadrigError(RuntimeError):
    """Raised when ``padrig`` exits non-zero (by default for every command)."""

    def __init__(self, args: Sequence[str], result: CommandResult) -> None:
        detail = result.stderr.strip() or result.stdout.strip() or "no output"
        command = "padrig " + " ".join(args)
        super().__init__(f"{command} failed with exit {result.returncode}: {detail}")
        self.args_used = tuple(args)
        self.result = result
        self.returncode = result.returncode
        self.stdout = result.stdout
        self.stderr = result.stderr


class PadrigTimeoutError(PadrigError):
    """Raised when ``timeout`` (seconds) elapses before padrig exits.

    A subclass of :class:`PadrigError`, so ``except PadrigError`` catches it too.
    The CLI is sent SIGTERM and given a short grace to close its backend before
    SIGKILL; ``result`` holds whatever output was captured and the exit code.
    """

    def __init__(self, args: Sequence[str], result: CommandResult, timeout: float) -> None:
        super().__init__(args, result)
        self.timeout = timeout
        detail = result.stderr.strip() or result.stdout.strip() or "no output"
        self.args = (
            f"padrig {' '.join(args)} timed out after {timeout}s "
            f"(exit {result.returncode}): {detail}",
        )


def _not_found(binary: str, exc: OSError) -> "PadrigNotFoundError":
    return PadrigNotFoundError(f"cannot execute padrig binary {binary!r}: {exc}")


def _spawn_error(binary: str, exc: OSError) -> OSError:
    """ENOENT/EACCES on the binary itself means it is missing/unexecutable; the
    same errno from a bad cwd is a different problem and must not masquerade as
    a missing binary (matches the Node wrapper)."""
    if exc.errno in (errno.ENOENT, errno.EACCES) and exc.filename in (None, binary):
        return _not_found(binary, exc)
    return exc


def _clean_env(env: Optional[Mapping[str, str]]) -> Optional[dict]:
    if env is None:
        return None
    # Drop None values the way Node drops undefined, so a caller can unset a var;
    # coerce the rest to str so a non-str value matches Node instead of raising.
    return {str(k): str(v) for k, v in env.items() if v is not None}


def _path_arg(value: PathLike) -> str:
    return os.fspath(value)


def _text(value: Any) -> str:
    # communicate() returns str on normal completion, but TimeoutExpired carries
    # raw bytes (POSIX) or None (Windows); normalize to the str result contract.
    if value is None:
        return ""
    if isinstance(value, bytes):
        return value.decode("utf-8", "replace")
    return value


def _close_streams(proc: subprocess.Popen) -> None:
    # POSIX communicate() uses select, so close() is instant; free the fds before
    # GC warns about them. On Windows close() blocks on a reader thread until a
    # grandchild releases the pipe, so leave those to exit on their own.
    if os.name == "nt":
        return
    for stream in (proc.stdout, proc.stderr):
        if stream is not None:
            stream.close()


def _option_arg(value: Any) -> str:
    # Mirror the argv coercion (and Node's toArgv): reject containers pre-spawn
    # rather than str()-coercing {} into a CLI argument that fails later.
    if isinstance(value, os.PathLike):
        return os.fspath(value)
    if isinstance(value, bool):
        return "true" if value else "false"
    if isinstance(value, (str, int, float)):
        return str(value)
    raise TypeError(
        f"padrig options must be str, numbers or paths, got {type(value).__name__}"
    )


def default_binary() -> str:
    """Return the configured ``padrig`` binary path.

    Resolution order: ``PADRIG_BIN``, then ``padrig`` on ``PATH``. Raises
    :class:`PadrigNotFoundError` if neither is available.
    """

    env = os.environ.get("PADRIG_BIN")
    if env:
        return env
    found = shutil.which("padrig")
    if found:
        return found
    raise PadrigNotFoundError(
        "padrig executable not found; set PADRIG_BIN or add padrig to PATH"
    )


def _command_line(binary: str, args: Sequence[Any]) -> List[str]:
    if isinstance(args, (str, bytes)):
        raise TypeError("args must be a sequence of arguments, not a single string")
    # Node requires an array; reject dict/set/generator too rather than iterating
    # keys or a nondeterministic order into argv.
    if not isinstance(args, (list, tuple)):
        raise TypeError("args must be a list or tuple of arguments")
    converted: List[str] = []
    for arg in args:
        if isinstance(arg, os.PathLike):
            converted.append(os.fspath(arg))
        elif isinstance(arg, bool):
            converted.append("true" if arg else "false")
        elif isinstance(arg, (str, int, float)):
            converted.append(str(arg))
        else:
            raise TypeError(
                f"padrig arguments must be str, numbers or paths, got {type(arg).__name__}"
            )
    return [binary] + converted


def _append_remap(
    args: List[str],
    remap: Optional[str],
    remap_file: Optional[PathLike],
) -> None:
    if remap is not None:
        args.extend(["--remap", _option_arg(remap)])
    if remap_file is not None:
        args.extend(["--remap-file", _path_arg(remap_file)])


class Padrig:
    """Client for one ``padrig`` executable.

    ``binary`` may be an explicit path; otherwise :func:`default_binary` is
    consulted for every command. All high-level helpers raise :class:`PadrigError`
    on non-zero exit unless ``check=False``.
    """

    # Resolve lazily so setting PADRIG_BIN after import still works.
    def __init__(self, binary: Optional[PathLike] = None) -> None:
        self._binary: Optional[str] = _path_arg(binary) if binary is not None else None

    @property
    def binary(self) -> str:
        return self._binary if self._binary is not None else default_binary()

    def run(
        self,
        args: Sequence[Any],
        *,
        check: bool = True,
        timeout: Optional[float] = None,
        cwd: Optional[PathLike] = None,
        env: Optional[Mapping[str, str]] = None,
    ) -> CommandResult:
        """Run ``padrig`` with raw arguments and capture UTF-8 output.

        ``timeout`` is in seconds. On expiry the CLI gets SIGTERM and a short
        grace to close its backend cleanly, then SIGKILL, and
        :class:`PadrigTimeoutError` is raised regardless of ``check``.
        """

        if timeout is not None and (
            isinstance(timeout, bool)
            or not isinstance(timeout, (int, float))
            or not math.isfinite(timeout)
            or timeout <= 0
            or timeout > threading.TIMEOUT_MAX
        ):
            # Above the platform's timeout limit communicate() raises OverflowError
            # mid-wait; reject up front so a huge value is a clean ValueError.
            raise ValueError("timeout must be a positive finite number of seconds within the platform limit")
        binary = self.binary
        cmd = _command_line(binary, args)
        argv = tuple(cmd[1:])
        cwd_path = _path_arg(cwd) if cwd is not None else None
        if cwd_path is not None and not os.path.isdir(cwd_path):
            raise FileNotFoundError(errno.ENOENT, "cwd does not exist", cwd_path)
        try:
            proc = subprocess.Popen(
                cmd,
                shell=False,
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                text=True,
                encoding="utf-8",
                errors="replace",
                cwd=cwd_path,
                env=_clean_env(env),
            )
        except OSError as exc:
            raise _spawn_error(binary, exc) from exc
        try:
            out, errout = proc.communicate(timeout=timeout)
        except subprocess.TimeoutExpired as exc:
            # The bound is on the CLI's lifetime, not pipe EOF: if it already
            # exited (a grandchild may still hold the pipe), this is not a timeout.
            if proc.poll() is not None:
                # POSIX attaches partial output as bytes even in text mode; decode
                # to honor the str contract. Windows reads pipes to EOF in one shot,
                # so a grandchild outliving the deadline leaves exc.output None and
                # the already-written output cannot be recovered here (see README).
                result = CommandResult(
                    args=argv,
                    returncode=proc.returncode,
                    stdout=_text(exc.output),
                    stderr=_text(exc.stderr),
                )
                _close_streams(proc)
                if check is not False and proc.returncode != 0:
                    raise PadrigError(result.args, result)
                return result
            try:
                proc.terminate()
                try:
                    out, errout = proc.communicate(timeout=_TIMEOUT_GRACE_S)
                except subprocess.TimeoutExpired as grace_exc:
                    proc.kill()
                    try:
                        out, errout = proc.communicate(timeout=_TIMEOUT_GRACE_S)
                    except subprocess.TimeoutExpired as kill_exc:
                        # A grandchild can hold the pipes past the kill; take what
                        # was captured rather than waiting for EOF (may never come).
                        out = kill_exc.output or grace_exc.output
                        errout = kill_exc.stderr or grace_exc.stderr
                        proc.wait()  # SIGKILL landed; reap so returncode is -9, not None
            except BaseException:
                # A KeyboardInterrupt during the grace window must still kill+reap
                # the child; the CLI traps SIGTERM, so it would otherwise orphan.
                proc.kill()
                proc.wait()
                _close_streams(proc)
                raise
            _close_streams(proc)
            result = CommandResult(
                args=argv,
                returncode=proc.returncode,
                stdout=_text(out),
                stderr=_text(errout),
            )
            raise PadrigTimeoutError(result.args, result, timeout) from None
        except BaseException:
            # subprocess.run kills the child on any exception; do the same so a
            # KeyboardInterrupt or OOM here cannot orphan a --loop process.
            proc.kill()
            proc.wait()
            _close_streams(proc)
            raise
        result = CommandResult(
            args=argv,
            returncode=proc.returncode,
            stdout=out,
            stderr=errout,
        )
        if check is not False and proc.returncode != 0:
            raise PadrigError(result.args, result)
        return result

    def popen(
        self,
        args: Sequence[Any],
        **kwargs: Any,
    ) -> "subprocess.Popen[str]":
        """Start ``padrig`` without waiting (for ``--loop`` or streaming).

        The wrapper fixes ``shell=False`` and UTF-8 text mode; passing ``shell``,
        ``text`` or its ``universal_newlines`` alias raises ``TypeError`` rather
        than a confusing Popen collision.
        """

        for fixed in ("shell", "text", "universal_newlines"):
            if fixed in kwargs:
                raise TypeError(
                    f"popen() fixes {fixed!r} (shell=False, UTF-8 text); do not pass it"
                )
        if "env" in kwargs:
            kwargs["env"] = _clean_env(kwargs["env"])
        binary = self.binary
        cmd = _command_line(binary, args)
        cwd = kwargs.get("cwd")
        if cwd is not None:
            # Pre-check like run() so a bad cwd is ENOENT, not the platform's
            # ENOTDIR (Windows) leaking through Popen.
            cwd_path = _path_arg(cwd)
            if not os.path.isdir(cwd_path):
                raise FileNotFoundError(errno.ENOENT, "cwd does not exist", cwd_path)
            kwargs["cwd"] = cwd_path
        # Match run(): the CLI emits UTF-8, so never fall back to the locale
        # (cp936/strict on Windows kills the reader thread on non-ASCII content).
        # Pin these rather than setdefault so a caller override cannot reintroduce
        # the locale crash.
        kwargs["encoding"] = "utf-8"
        kwargs["errors"] = "replace"
        try:
            return subprocess.Popen(cmd, text=True, shell=False, **kwargs)
        except OSError as exc:
            raise _spawn_error(binary, exc) from exc

    def version(self, **kwargs: Any) -> str:
        """Return the version string printed by ``padrig version``."""

        return self.run(["version"], **kwargs).stdout.strip()

    def validate(
        self,
        scenario: PathLike,
        *,
        remap: Optional[str] = None,
        remap_file: Optional[PathLike] = None,
        quiet: bool = True,
        check: bool = True,
        timeout: Optional[float] = None,
        cwd: Optional[PathLike] = None,
        env: Optional[Mapping[str, str]] = None,
    ) -> CommandResult:
        args = ["validate", "--scenario", _path_arg(scenario)]
        _append_remap(args, remap, remap_file)
        if quiet is not False:
            args.append("--quiet")
        return self.run(
            args, check=check, timeout=timeout, cwd=cwd, env=env
        )

    def remap(
        self,
        scenario: PathLike,
        *,
        remap: Optional[str] = None,
        remap_file: Optional[PathLike] = None,
        output: Optional[PathLike] = None,
        quiet: bool = True,
        check: bool = True,
        timeout: Optional[float] = None,
        cwd: Optional[PathLike] = None,
        env: Optional[Mapping[str, str]] = None,
    ) -> CommandResult:
        args = ["remap", "--scenario", _path_arg(scenario)]
        _append_remap(args, remap, remap_file)
        if output is not None:
            args.extend(["--output", _path_arg(output)])
        if quiet is not False:
            args.append("--quiet")
        return self.run(
            args, check=check, timeout=timeout, cwd=cwd, env=env
        )

    def expect(
        self,
        scenario: PathLike,
        expected: PathLike,
        *,
        update: bool = False,
        remap: Optional[str] = None,
        remap_file: Optional[PathLike] = None,
        quiet: bool = True,
        check: bool = True,
        timeout: Optional[float] = None,
        cwd: Optional[PathLike] = None,
        env: Optional[Mapping[str, str]] = None,
    ) -> CommandResult:
        args = [
            "expect",
            "--scenario",
            _path_arg(scenario),
            "--expected",
            _path_arg(expected),
        ]
        if update:
            args.append("--update")
        _append_remap(args, remap, remap_file)
        if quiet is not False:
            args.append("--quiet")
        return self.run(
            args, check=check, timeout=timeout, cwd=cwd, env=env
        )

    def play(
        self,
        scenario: PathLike,
        *,
        backend: Optional[str] = None,
        remap: Optional[str] = None,
        remap_file: Optional[PathLike] = None,
        realtime: bool = False,
        speed: Optional[float] = None,
        repeat: Optional[int] = None,
        loop: bool = False,
        quiet: bool = True,
        check: bool = True,
        timeout: Optional[float] = None,
        cwd: Optional[PathLike] = None,
        env: Optional[Mapping[str, str]] = None,
    ) -> CommandResult:
        args = ["play", "--scenario", _path_arg(scenario)]
        if backend is not None:
            args.extend(["--backend", backend])
        _append_remap(args, remap, remap_file)
        if realtime:
            args.append("--realtime")
        if speed is not None:
            args.extend(["--speed", _option_arg(speed)])
        if repeat is not None:
            args.extend(["--repeat", _option_arg(repeat)])
        if loop:
            args.append("--loop")
        if quiet is not False:
            args.append("--quiet")
        return self.run(
            args, check=check, timeout=timeout, cwd=cwd, env=env
        )

    def demo(
        self,
        *,
        backend: Optional[str] = None,
        remap: Optional[str] = None,
        remap_file: Optional[PathLike] = None,
        realtime: bool = False,
        speed: Optional[float] = None,
        repeat: Optional[int] = None,
        loop: bool = False,
        quiet: bool = True,
        check: bool = True,
        timeout: Optional[float] = None,
        cwd: Optional[PathLike] = None,
        env: Optional[Mapping[str, str]] = None,
    ) -> CommandResult:
        args = ["demo"]
        if backend is not None:
            args.extend(["--backend", backend])
        _append_remap(args, remap, remap_file)
        if realtime:
            args.append("--realtime")
        if speed is not None:
            args.extend(["--speed", _option_arg(speed)])
        if repeat is not None:
            args.extend(["--repeat", _option_arg(repeat)])
        if loop:
            args.append("--loop")
        if quiet is not False:
            args.append("--quiet")
        return self.run(
            args, check=check, timeout=timeout, cwd=cwd, env=env
        )


_DEFAULT = Padrig()


def run(args: Sequence[Any], **kwargs: Any) -> CommandResult:
    return _DEFAULT.run(args, **kwargs)


def version(**kwargs: Any) -> str:
    return _DEFAULT.version(**kwargs)


def validate(scenario: PathLike, **kwargs: Any) -> CommandResult:
    return _DEFAULT.validate(scenario, **kwargs)


def remap(scenario: PathLike, **kwargs: Any) -> CommandResult:
    return _DEFAULT.remap(scenario, **kwargs)


def expect(scenario: PathLike, expected: PathLike, **kwargs: Any) -> CommandResult:
    return _DEFAULT.expect(scenario, expected, **kwargs)


def play(scenario: PathLike, **kwargs: Any) -> CommandResult:
    return _DEFAULT.play(scenario, **kwargs)


def popen(args: Sequence[Any], **kwargs: Any) -> "subprocess.Popen[str]":
    return _DEFAULT.popen(args, **kwargs)


def demo(**kwargs: Any) -> CommandResult:
    return _DEFAULT.demo(**kwargs)
