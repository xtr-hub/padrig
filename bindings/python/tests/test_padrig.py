"""Unit tests for the dependency-free Python binding."""

from __future__ import annotations

import errno
import os
import subprocess
import sys
import tempfile
import threading
import time
import unittest
from pathlib import Path
from unittest import mock

import padrig

REPO = Path(__file__).resolve().parents[3]
BIN = os.environ.get("PADRIG_BIN", str(REPO / "build" / "padrig"))
CLIENT = padrig.Padrig(BIN)


class PadrigBindingTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory(prefix="padrig_py_")
        cls.tmpdir = Path(cls.tmp.name)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_version(self):
        self.assertEqual(CLIENT.version(), "padrig 0.1.0")
        self.assertRegex(padrig.__version__, r"^0\.1\.0$")

    def test_validate_quiet_and_nonquiet(self):
        quiet = CLIENT.validate(REPO / "examples" / "press_a.jsonl")
        self.assertEqual(quiet.returncode, 0)
        self.assertEqual(quiet.stdout, "")
        self.assertTrue(quiet.ok)
        loud = CLIENT.validate(REPO / "examples" / "press_a.jsonl", quiet=False)
        self.assertIn("ok: 8 events", loud.stdout)
        self.assertEqual(CLIENT.validate(
            REPO / "examples" / "press_a.jsonl",
            remap_file=REPO / "examples" / "switch_layout.remap",
        ).returncode, 0)

    def test_validate_failure_raises_with_details(self):
        with self.assertRaises(padrig.PadrigError) as ctx:
            CLIENT.validate(self.tmpdir / "missing.jsonl")
        err = ctx.exception
        self.assertEqual(err.returncode, 1)
        self.assertIn("cannot open", err.stderr)
        self.assertEqual(err.result.returncode, 1)
        raw = CLIENT.validate(self.tmpdir / "missing.jsonl", check=False)
        self.assertEqual(raw.returncode, 1)
        self.assertFalse(raw.ok)

    def test_remap_returns_canonical_jsonl(self):
        mapped = CLIENT.remap(
            REPO / "examples" / "press_a.jsonl",
            remap="A=B,B=A,LT=RT,RT=LT",
        )
        self.assertEqual(mapped.returncode, 0)
        lines = mapped.stdout.splitlines()
        self.assertEqual(len(lines), 8)
        self.assertIn('"op":"press","button":"B"', mapped.stdout)
        self.assertIn('"op":"trigger","axis":"RT"', mapped.stdout)
        self.assertNotIn('"op":"trigger","axis":"LT"', mapped.stdout)

    def test_play_repeat_and_backend(self):
        result = CLIENT.play(
            REPO / "examples" / "press_a.jsonl",
            backend="jsonl",
            remap="A=B,B=A",
            repeat=2,
        )
        lines = result.stdout.splitlines()
        self.assertEqual(len(lines), 16)
        self.assertEqual(
            sum('"action":"gpd_connect"' in line for line in lines), 2
        )
        self.assertEqual(
            sum('"buttons":8192' in line for line in lines), 2
        )
        mapped_file = CLIENT.play(
            REPO / "examples" / "press_a.jsonl",
            backend="jsonl",
            remap_file=REPO / "examples" / "switch_layout.remap",
        )
        self.assertIn('"buttons":8192', mapped_file.stdout)
        self.assertIn('"left_trigger":0,"right_trigger":128', mapped_file.stdout)

    def test_demo_and_null_backend(self):
        result = CLIENT.demo(backend="null", repeat=2)
        self.assertEqual(result.returncode, 0)
        self.assertEqual(result.stdout, "")
        self.assertEqual(result.stderr, "")

    def test_invalid_options_raise(self):
        with self.assertRaises(padrig.PadrigError) as ctx:
            CLIENT.play(
                REPO / "examples" / "press_a.jsonl",
                remap="A=B",
            )
        self.assertEqual(ctx.exception.returncode, 2)
        self.assertIn("not one-to-one", ctx.exception.stderr)

    def test_expect_golden_and_mismatch(self):
        golden = REPO / "tests" / "golden" / "gate_matrix.wire.jsonl"
        ok = CLIENT.expect(
            REPO / "examples" / "gate_matrix.jsonl",
            golden,
            quiet=False,
        )
        self.assertEqual(ok.returncode, 0)
        self.assertIn("ok: 42 wire lines match", ok.stdout)

        target = self.tmpdir / "press_a.golden.jsonl"
        updated = CLIENT.expect(
            REPO / "examples" / "press_a.jsonl", target, update=True
        )
        self.assertEqual(updated.returncode, 0)
        self.assertTrue(target.is_file())
        direct = CLIENT.play(
            REPO / "examples" / "press_a.jsonl", backend="jsonl"
        ).stdout
        self.assertEqual(target.read_text(encoding="utf-8"), direct)

        lines = target.read_text(encoding="utf-8").splitlines(True)
        lines[0] = lines[0].replace('"index":0', '"index":2')
        bad = self.tmpdir / "bad.golden.jsonl"
        bad.write_text("".join(lines), encoding="utf-8")
        with self.assertRaises(padrig.PadrigError) as ctx:
            CLIENT.expect(REPO / "examples" / "press_a.jsonl", bad)
        self.assertEqual(ctx.exception.returncode, 1)
        self.assertIn("mismatch at line 1", ctx.exception.stderr)
        self.assertIn("expected", ctx.exception.stderr)
        self.assertIn("actual", ctx.exception.stderr)
        raw = CLIENT.expect(
            REPO / "examples" / "press_a.jsonl", bad, check=False
        )
        self.assertEqual(raw.returncode, 1)

        CLIENT.expect(REPO / "examples" / "press_a.jsonl", bad, update=True)
        CLIENT.expect(REPO / "examples" / "press_a.jsonl", bad)

    def test_expect_remap_snapshot(self):
        target = self.tmpdir / "mapped.wire.jsonl"
        CLIENT.expect(
            REPO / "examples" / "press_a.jsonl",
            target,
            remap="A=B,B=A",
            update=True,
        )
        text = target.read_text(encoding="utf-8")
        self.assertIn('"buttons":8192', text)
        CLIENT.expect(
            REPO / "examples" / "press_a.jsonl",
            target,
            remap="A=B,B=A",
        )

    def test_generic_run_and_popen(self):
        result = CLIENT.run(["doctor"])
        self.assertEqual(result.returncode, 0)
        self.assertIn("doctor: basic checks passed", result.stdout)
        cmd = [
            BIN,
            "play",
            "--scenario",
            str(REPO / "examples" / "press_a.jsonl"),
            "--backend",
            "jsonl",
            "--repeat",
            "2",
            "--quiet",
        ]
        proc = CLIENT.popen(cmd[1:], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        out, err = proc.communicate(timeout=10)
        self.assertEqual(proc.returncode, 0)
        self.assertEqual(len(out.splitlines()), 16)
        self.assertEqual(err, "")

    def test_popen_decodes_utf8_not_locale(self):
        # The CLI echoes scenario content as raw UTF-8; popen must decode it like
        # run() does, not with the locale (cp936/strict kills the reader thread).
        bad = self.tmpdir / "nonascii.jsonl"
        bad.write_text('{"t":0,"op":"press","button":"\u20ac"}\n', encoding="utf-8")
        proc = CLIENT.popen(
            ["validate", "--scenario", str(bad)],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
        )
        enc = proc.stdout.encoding.lower().replace("-", "").replace("_", "")
        self.assertEqual(enc, "utf8")
        out, err = proc.communicate(timeout=10)
        self.assertIsNotNone(err)
        self.assertNotEqual(proc.returncode, 0)
        self.assertIn("\u20ac", err)

    def test_binary_not_found(self):
        missing = padrig.Padrig(self.tmpdir / "no-such-padrig")
        with self.assertRaises(padrig.PadrigNotFoundError):
            missing.version()
        with self.assertRaises(padrig.PadrigNotFoundError):
            missing.popen(["version"])

    def test_ojd_failure_never_echoes_token(self):
        secret = "secret_test_token_do_not_echo"
        env = dict(os.environ)
        env["PADRIG_OJD_TOKEN"] = secret
        env["PADRIG_OJD_SOCKET"] = str(self.tmpdir / "missing-ojd.sock")
        result = CLIENT.play(
            REPO / "examples" / "press_a.jsonl",
            backend="ojd",
            check=False,
            env=env,
        )
        self.assertNotEqual(result.returncode, 0)
        self.assertNotIn(secret, result.stdout)
        self.assertNotIn(secret, result.stderr)

    def test_timeout_raises_padrig_timeout_error(self):
        # --loop --realtime runs until terminated; a short timeout must trip it.
        with self.assertRaises(padrig.PadrigTimeoutError) as ctx:
            CLIENT.play(
                REPO / "examples" / "press_a.jsonl",
                backend="null", loop=True, realtime=True, timeout=0.3,
            )
        err = ctx.exception
        self.assertIsInstance(err, padrig.PadrigError)
        self.assertEqual(err.timeout, 0.3)
        self.assertIn("timed out", str(err))

    def test_non_string_args_rejected(self):
        with self.assertRaises(TypeError):
            CLIENT.run(["version", None])
        with self.assertRaises(TypeError):
            CLIENT.run(["version", {"a": 1}])

    def test_bad_cwd_is_not_a_missing_binary(self):
        with self.assertRaises(FileNotFoundError) as ctx:
            CLIENT.run(["version"], cwd=self.tmpdir / "no-such-dir")
        self.assertNotIsInstance(ctx.exception, padrig.PadrigNotFoundError)

    def test_non_positive_timeout_rejected(self):
        for bad in (0, -1):
            with self.assertRaises(ValueError):
                CLIENT.run(["version"], timeout=bad)

    def test_bare_string_args_rejected(self):
        with self.assertRaises(TypeError):
            CLIENT.run("version")

    def test_bool_args_lowercase(self):
        result = CLIENT.run(["version", True, False], check=False)
        self.assertEqual(result.args, ("version", "true", "false"))

    def test_result_args_uses_fspath(self):
        class FakePath(os.PathLike):
            def __fspath__(self):
                return "version"

            def __str__(self):
                return "WRONG-STR"

        result = CLIENT.run([FakePath()])
        self.assertEqual(result.args, ("version",))

    def test_env_none_values_are_dropped(self):
        env = dict(os.environ)
        env["PADRIG_TEST_NONE"] = None
        result = CLIENT.run(["version"], env=env)
        self.assertEqual(result.returncode, 0)

    def test_popen_fixed_kwargs_rejected(self):
        with self.assertRaises(TypeError):
            CLIENT.popen(["version"], shell=True)
        with self.assertRaises(TypeError):
            CLIENT.popen(["version"], text=False)

    def test_version_accepts_cwd(self):
        self.assertEqual(CLIENT.version(cwd=REPO), "padrig 0.1.0")

    def test_module_level_popen_exists(self):
        proc = padrig.popen(["version"], stdout=subprocess.PIPE)
        out, _ = proc.communicate(timeout=10)
        self.assertEqual(proc.returncode, 0)
        self.assertIn("padrig", out)

    def test_communicate_exception_kills_child(self):
        captured = {}
        real_popen = subprocess.Popen

        class TrackingPopen(real_popen):
            def __init__(self, *a, **k):
                super().__init__(*a, **k)
                captured["proc"] = self

        pyclient = padrig.Padrig(sys.executable)
        with mock.patch.object(subprocess, "Popen", TrackingPopen):
            with mock.patch.object(
                TrackingPopen, "communicate", side_effect=KeyboardInterrupt
            ):
                with self.assertRaises(KeyboardInterrupt):
                    pyclient.run(["-c", "import time; time.sleep(30)"])
        # The wrapper must kill+reap the child, not orphan a sleeping process.
        self.assertIsNotNone(captured["proc"].poll())

    def test_clean_exit_before_deadline_is_not_timeout(self):
        # The child exits 0 well before the deadline; a grandchild holds the pipe
        # past it. The bound is on the CLI's lifetime, so this is not a timeout and
        # must not wait out the grandchild's EOF (closing the pipes would).
        code = (
            "import subprocess,sys;"
            "subprocess.Popen([sys.executable,'-c','import time;time.sleep(3)'],"
            "stdout=sys.stdout,stderr=sys.stderr);"
            "sys.stdout.write('done\\n');sys.stdout.flush();sys.exit(0)"
        )
        pyclient = padrig.Padrig(sys.executable)
        t0 = time.monotonic()
        result = pyclient.run(["-c", code], timeout=0.2)
        self.assertLess(time.monotonic() - t0, 2.0)
        self.assertEqual(result.returncode, 0)
        if os.name != "nt":
            # POSIX attaches partial output as bytes even in text mode; it must be
            # decoded to str. Windows reads pipes to EOF in one shot, so a grandchild
            # outliving the deadline leaves the output unrecoverable (see README).
            self.assertEqual(result.stdout, "done\n")

    def test_grace_window_interrupt_kills_child(self):
        # A KeyboardInterrupt during the SIGTERM grace window must still kill+reap;
        # the CLI traps SIGTERM, so it would otherwise orphan on POSIX.
        captured = {}
        real_popen = subprocess.Popen

        class TrackingPopen(real_popen):
            def __init__(self, *a, **k):
                super().__init__(*a, **k)
                captured["proc"] = self

        calls = {"n": 0}

        def fake_communicate(self, input=None, timeout=None):
            calls["n"] += 1
            if calls["n"] == 1:
                raise subprocess.TimeoutExpired(self.args, timeout or 0)
            raise KeyboardInterrupt

        pyclient = padrig.Padrig(sys.executable)
        with mock.patch.object(subprocess, "Popen", TrackingPopen):
            with mock.patch.object(TrackingPopen, "communicate", fake_communicate):
                with self.assertRaises(KeyboardInterrupt):
                    pyclient.run(["-c", "import time; time.sleep(30)"], timeout=0.1)
        self.assertIsNotNone(captured["proc"].poll())

    def test_non_finite_non_number_timeout_rejected(self):
        for bad in (float("nan"), float("inf"), float("-inf"), "5", True):
            with self.assertRaises(ValueError):
                CLIENT.run(["version"], timeout=bad)

    def test_timeout_above_platform_limit_rejected(self):
        # A huge finite timeout passes isfinite but overflows communicate(); reject
        # it up front as a clean ValueError instead of a mid-wait OverflowError.
        for bad in (threading.TIMEOUT_MAX + 1, 1e308):
            with self.assertRaises(ValueError):
                CLIENT.run(["version"], timeout=bad)

    def test_option_arg_coerced_like_args(self):
        self.assertEqual(padrig._option_arg(True), "true")
        self.assertEqual(padrig._option_arg(False), "false")
        self.assertEqual(padrig._option_arg(5), "5")
        self.assertEqual(padrig._option_arg(Path("x")), "x")
        for bad in ({}, [1], None, object()):
            with self.assertRaises(TypeError):
                padrig._option_arg(bad)

    def test_container_option_rejected_pre_spawn(self):
        # A container option must fail with TypeError before spawning, not be
        # str()-coerced into a CLI argument that fails later with a confusing error.
        with self.assertRaises(TypeError):
            CLIENT.play(REPO / "examples" / "press_a.jsonl", speed={})

    def test_popen_bad_cwd_is_enoent(self):
        with self.assertRaises(FileNotFoundError) as ctx:
            CLIENT.popen(["version"], cwd=self.tmpdir / "no-such-dir")
        self.assertEqual(ctx.exception.errno, errno.ENOENT)

    def test_timeout_with_grandchild_holding_pipe_is_bounded(self):
        if os.name == "nt":
            self.skipTest("Windows communicate reads to EOF; Node parity covers it")
        # Child ignores SIGTERM and a grandchild holds the pipe past SIGKILL; the
        # post-kill drain must be bounded, not wait for the grandchild's EOF.
        code = (
            "import subprocess,sys,signal,time;"
            "signal.signal(signal.SIGTERM, signal.SIG_IGN);"
            "subprocess.Popen([sys.executable,'-c','import time;time.sleep(3)'],"
            "stdout=sys.stdout,stderr=sys.stderr);"
            "sys.stdout.write('partial\\n');sys.stdout.flush();"
            "time.sleep(30)"
        )
        pyclient = padrig.Padrig(sys.executable)
        t0 = time.monotonic()
        with self.assertRaises(padrig.PadrigTimeoutError) as ctx:
            pyclient.run(["-c", code], timeout=0.2)
        # deadline 0.2 + grace 0.5 + post-kill grace 0.5 ~ 1.2s; grandchild holds 3s.
        self.assertLess(time.monotonic() - t0, 2.5)
        # The SIGKILL'd child must be reaped: returncode is -9, not an unreaped None.
        self.assertEqual(ctx.exception.result.returncode, -9)

    def test_timeout_with_grandchild_is_bounded_on_windows(self):
        if os.name != "nt":
            self.skipTest("Windows reader-thread path; POSIX bounded test covers select")
        # A grandchild holding the pipe past SIGKILL must not make run() wait for
        # its EOF: closing the pipes blocks on the reader thread, so the timeout
        # stays bounded by deadline+grace (~1.2s), not the grandchild's 3s hold.
        code = (
            "import subprocess,sys,time;"
            "subprocess.Popen([sys.executable,'-c','import time;time.sleep(3)'],"
            "stdout=sys.stdout,stderr=sys.stderr);"
            "time.sleep(30)"
        )
        pyclient = padrig.Padrig(sys.executable)
        t0 = time.monotonic()
        with self.assertRaises(padrig.PadrigTimeoutError) as ctx:
            pyclient.run(["-c", code], timeout=0.2)
        self.assertLess(time.monotonic() - t0, 2.5)
        self.assertIsInstance(ctx.exception.result.returncode, int)

    def test_popen_universal_newlines_alias_rejected(self):
        with self.assertRaises(TypeError):
            CLIENT.popen(["version"], universal_newlines=True)

    def test_popen_encoding_pinned_utf8(self):
        proc = CLIENT.popen(["version"], stdout=subprocess.PIPE, encoding="ascii")
        enc = proc.stdout.encoding.lower().replace("-", "").replace("_", "")
        self.assertEqual(enc, "utf8")
        proc.communicate(timeout=10)

    def test_check_falsy_but_not_false_is_strict(self):
        for check in (0, None, ""):
            with self.assertRaises(padrig.PadrigError):
                CLIENT.validate(self.tmpdir / "missing.jsonl", check=check)

    def test_quiet_falsy_but_not_false_still_quiets(self):
        result = CLIENT.validate(REPO / "examples" / "press_a.jsonl", quiet=0)
        self.assertEqual(result.stdout, "")

    def test_env_non_str_values_coerced(self):
        env = dict(os.environ)
        env["PADRIG_TEST_NUM"] = 123
        result = CLIENT.run(["version"], env=env)
        self.assertEqual(result.returncode, 0)

    def test_dict_set_generator_args_rejected(self):
        with self.assertRaises(TypeError):
            CLIENT.run({"a": 1})
        with self.assertRaises(TypeError):
            CLIENT.run({"version"})
        with self.assertRaises(TypeError):
            CLIENT.run(x for x in ["version"])


if __name__ == "__main__":
    unittest.main()
