"""Unit tests for the dependency-free timeline_replay reference tool.

These lock the numeric parity with the C parser: half-away-from-zero rounding on
both signs, the overflow guard, and the accept/reject rules for subnormals,
integral-float index and duplicate keys.
"""

import contextlib
import io
import math
import os
import subprocess
import sys
import tempfile
import unittest
from decimal import Decimal, ROUND_HALF_UP
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "scripts"))
import timeline_replay as tr  # noqa: E402


def _quiet(fn, *a, **k):
    # die() prints to stderr before exiting; keep the test output clean.
    with contextlib.redirect_stderr(io.StringIO()):
        return fn(*a, **k)


class RoundHalfAwayTests(unittest.TestCase):
    def test_boundaries_both_signs(self):
        cases = [
            (0.0, 0), (-0.0, 0),
            (0.5, 1), (-0.5, -1),
            (1.5, 2), (-1.5, -2),
            (2.5, 3), (-2.5, -3),
            (127.5, 128), (254.5, 255), (255.0, 255),
            # The adjacent-below-tie doubles: floor reconstructs the negative one
            # as a 0.5 tie and rounds it away from zero; trunc keeps it exact.
            (0.49999999999999994, 0), (-0.49999999999999994, 0),
            (2.4999999999999996, 2), (-2.4999999999999996, -2),
        ]
        for value, want in cases:
            self.assertEqual(tr.round_half_away(value), want, repr(value))

    def test_matches_exact_decimal_reference(self):
        mis = 0
        for k in range(0, 500):
            for sign in (1, -1):
                for ulp in (-2, -1, 0, 1, 2):
                    v = sign * (k + 0.5) + ulp * math.ulp(max(1.0, k + 0.5))
                    if not math.isfinite(v):
                        continue
                    ref = int(Decimal(v).quantize(Decimal("1"), rounding=ROUND_HALF_UP))
                    if tr.round_half_away(v) != ref:
                        mis += 1
        self.assertEqual(mis, 0)

    def test_overflow_exits_cleanly_not_crash(self):
        # A finite t can overflow t*1000 to inf; refuse cleanly, no OverflowError.
        with self.assertRaises(SystemExit):
            _quiet(tr.round_half_away, float("inf"))
        events = [(1, 1e308, "neutral", {"t": 1e308, "op": "neutral"})]
        with self.assertRaises(SystemExit):
            _quiet(tr.flatten, events)


class ScenarioParityTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory(prefix="padrig_timeline_")
        cls.tmpdir = Path(cls.tmp.name)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def _load(self, text):
        p = self.tmpdir / "case.jsonl"
        p.write_text(text, encoding="utf-8")
        return _quiet(tr.load_scenario, str(p))

    def test_subnormal_t_rejected(self):
        with self.assertRaises(SystemExit):
            self._load('{"t":5e-324,"op":"neutral"}\n')

    def test_subnormal_trigger_and_stick_rejected(self):
        events = self._load('{"t":0,"op":"trigger","axis":"RT","value":5e-324}\n')
        with self.assertRaises(SystemExit):
            _quiet(tr.flatten, events)
        events = self._load('{"t":0,"op":"stick","stick":"left","x":5e-324,"y":0}\n')
        with self.assertRaises(SystemExit):
            _quiet(tr.flatten, events)

    def test_integral_float_index_accepted(self):
        for idx in ("2.0", "0.0", "-0.0", "2"):
            events = self._load('{"t":0,"op":"connect","index":%s}\n' % idx)
            self.assertEqual(len(events), 1, idx)
        with self.assertRaises(SystemExit):
            self._load('{"t":0,"op":"connect","index":2.5}\n')

    def test_duplicate_keys_first_wins(self):
        events = self._load('{"t":0,"t":-1,"op":"neutral"}\n')
        self.assertEqual(events[0][1], 0.0)
        events = self._load('{"t":1,"t":0,"op":"neutral"}\n')
        self.assertEqual(events[0][1], 1.0)

    def test_normal_scenario_still_flattens(self):
        events = self._load('{"t":0,"op":"neutral"}\n{"t":0.001,"op":"press","button":"A"}\n')
        out = tr.flatten(events)
        self.assertEqual([o["at_ms"] for o in out], [0, 1])

    def test_escaped_key_decoy_does_not_shadow(self):
        # C matches raw key bytes, so an escaped spelling is a distinct key and
        # must not win over (or shadow) the literal key on either side of it.
        for line in (
            '{"t":0,"op":"press","but\\u0074on":"A","button":"B"}\n',
            '{"t":0,"op":"press","button":"B","but\\u0074on":"A"}\n',
        ):
            events = self._load(line)
            key = [o for o in tr.flatten(events) if o["op"] == "key"][0]
            self.assertEqual(key["button"], "B", line)

    def test_huge_int_rejected_cleanly(self):
        # float() on a huge int overflows; reject cleanly, never raise OverflowError.
        for tmpl in ('{"t":0,"op":"connect","index":%d}\n', '{"t":%d,"op":"neutral"}\n'):
            with self.assertRaises(SystemExit):
                self._load(tmpl % (10 ** 400))

    def test_underflow_value_rejected(self):
        # C strtod flags ERANGE when a nonzero literal underflows to zero.
        with self.assertRaises(SystemExit):
            self._load('{"t":0,"op":"trigger","axis":"RT","value":1e-400}\n')

    def test_zero_mantissa_exponent_accepted(self):
        # A zero mantissa is exactly zero, not an underflow, even with nonzero
        # exponent digits; C strtod accepts these (errno 0). Scan mantissa only.
        for lit in ("0e1", "0e999", "0.0e5", "-0e5", "0e-999", "0E5", "-0.0e-999"):
            events = self._load('{"t":0,"op":"trigger","axis":"RT","value":%s}\n' % lit)
            self.assertEqual(len(events), 1, lit)
        events = self._load('{"t":0e999,"op":"neutral"}\n')
        self.assertEqual(events[0][1], 0.0)

    def test_bom_file_accepted(self):
        p = self.tmpdir / "bom.jsonl"
        p.write_bytes(b"\xef\xbb\xbf" + b'{"t":0,"op":"neutral"}\n')
        events = _quiet(tr.load_scenario, str(p))
        self.assertEqual(len(events), 1)

    def test_nonfinite_speed_rejected(self):
        events = [(1, 0.0, "neutral", {"t": 0, "op": "neutral"})]
        for speed in (float("nan"), float("inf"), 0, -1):
            with self.assertRaises(SystemExit):
                _quiet(tr.flatten, events, 0.0, speed)


class BrokenPipeTests(unittest.TestCase):
    # `timeline | head` closes the read end; the tool must exit like a Unix filter
    # (quietly, 141) while a genuine write failure still surfaces. POSIX dies by
    # SIGPIPE (-13); Windows raises OSError on the closed pipe and exits 141.
    SCRIPT = REPO / "scripts" / "timeline_replay.py"

    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory(prefix="padrig_pipe_")
        # Enough lines to overflow the ~64KiB pipe buffer so the child is still
        # writing (blocked) when the read end closes, not finished-and-exited.
        big = Path(cls.tmp.name) / "big.jsonl"
        big.write_text("".join('{"t":%d,"op":"neutral"}\n' % i for i in range(4000)),
                       encoding="utf-8")
        cls.big = big

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def _spawn(self, *extra, **kw):
        return subprocess.Popen(
            [sys.executable, str(self.SCRIPT), "--scenario", str(self.big), *extra],
            stderr=subprocess.PIPE, **kw)

    def test_closed_stdout_pipe_exits_quietly(self):
        proc = self._spawn(stdout=subprocess.PIPE)
        proc.stdout.readline()  # child is mid-stream
        proc.stdout.close()     # close read end -> next write hits a closed pipe
        err = proc.stderr.read()
        proc.stderr.close()
        proc.wait(timeout=30)
        self.assertIn(proc.returncode, (-13, 141), proc.returncode)
        self.assertEqual(err, b"")

    def test_check_closed_pipe_exits_quietly(self):
        # --check prints one line; close before the child writes (Python startup
        # latency guarantees the read end is gone first).
        proc = self._spawn("--check", stdout=subprocess.PIPE)
        proc.stdout.close()
        err = proc.stderr.read()
        proc.stderr.close()
        proc.wait(timeout=30)
        self.assertIn(proc.returncode, (-13, 141), proc.returncode)
        self.assertEqual(err, b"")

    def test_real_write_error_propagates(self):
        # A read-only stdout fd is a real write failure (EBADF), not a closed
        # pipe: it must surface with a traceback, not be swallowed as benign 141.
        ro = os.open(os.devnull, os.O_RDONLY)
        try:
            proc = self._spawn(stdout=ro)
            err = proc.stderr.read()
            proc.stderr.close()
            proc.wait(timeout=30)
        finally:
            os.close(ro)
        self.assertNotIn(proc.returncode, (0, -13, 141), proc.returncode)
        self.assertIn(b"OSError", err)


if __name__ == "__main__":
    unittest.main()
