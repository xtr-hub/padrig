"""Python interface to the ``padrig`` deterministic gamepad test lab.

The binding is intentionally dependency-free: it invokes the ``padrig`` CLI,
locating it through ``PADRIG_BIN``, an explicit ``binary=`` argument, or ``PATH``.

Example (pytest/unittest style)::

    import padrig

    padrig.validate("examples/press_a.jsonl")
    result = padrig.play(
        "examples/press_a.jsonl",
        backend="jsonl",
        remap="A=B,B=A",
    )
    assert '"buttons":8192' in result.stdout
    padrig.expect(
        "examples/gate_matrix.jsonl",
        "tests/golden/gate_matrix.wire.jsonl",
    )
"""

from __future__ import annotations

import os
import shutil
import subprocess
from dataclasses import dataclass
from typing import Any, Dict, List, Mapping, Optional, Sequence, Tuple, Union

__all__ = [
    "CommandResult",
    "Padrig",
    "PadrigError",
    "PadrigNotFoundError",
    "__version__",
    "default_binary",
    "demo",
    "expect",
    "play",
    "remap",
    "run",
    "validate",
    "version",
]

__version__ = "0.1.0"

PathLike = Union[str, "os.PathLike[str]"]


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


def _path_arg(value: PathLike) -> str:
    return os.fspath(value)


def _option_arg(value: Any) -> str:
    return str(value)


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
    converted: List[str] = []
    for arg in args:
        if isinstance(arg, os.PathLike):
            converted.append(os.fspath(arg))
        else:
            converted.append(str(arg))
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

    # The default construction is intentionally lazy: importing the bindings
    # should work even before a padrig binary is on PATH, and PADRIG_BIN can be
    # changed after import. A command that needs the binary resolves it then.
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
        """Run ``padrig`` with raw arguments and capture UTF-8 output."""

        binary = self.binary
        cmd = _command_line(binary, args)
        try:
            proc = subprocess.run(
                cmd,
                check=False,
                shell=False,
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                text=True,
                encoding="utf-8",
                errors="replace",
                timeout=timeout,
                cwd=_path_arg(cwd) if cwd is not None else None,
                env=dict(env) if env is not None else None,
            )
        except OSError as exc:
            raise PadrigNotFoundError(
                f"cannot execute padrig binary {binary!r}: {exc}"
            ) from exc
        result = CommandResult(
            args=tuple(str(a) for a in args),
            returncode=proc.returncode,
            stdout=proc.stdout,
            stderr=proc.stderr,
        )
        if check and proc.returncode != 0:
            raise PadrigError(result.args, result)
        return result

    def popen(
        self,
        args: Sequence[Any],
        **kwargs: Any,
    ) -> "subprocess.Popen[str]":
        """Start ``padrig`` without waiting (for ``--loop`` or streaming)."""

        binary = self.binary
        cmd = _command_line(binary, args)
        try:
            return subprocess.Popen(cmd, text=True, shell=False, **kwargs)
        except OSError as exc:
            raise PadrigNotFoundError(
                f"cannot execute padrig binary {binary!r}: {exc}"
            ) from exc

    def version(self, *, timeout: Optional[float] = None) -> str:
        """Return the version string printed by ``padrig version``."""

        return self.run(["version"], timeout=timeout).stdout.strip()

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
        if quiet:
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
        if quiet:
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
        if quiet:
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
        if quiet:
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
        if quiet:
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


def demo(**kwargs: Any) -> CommandResult:
    return _DEFAULT.demo(**kwargs)
