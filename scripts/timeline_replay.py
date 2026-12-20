#!/usr/bin/env python3
"""timeline_replay.py - replay/export a padrig JSONL scenario as a synthetic input timeline.

Zero third-party dependencies (Python 3 standard library only). Works on Linux,
macOS, and Windows. Reads the same scenario format described in docs/scenario-format.md, checks
timestamps and fields, flattens state-setting ops into explicit events, and writes
one flat JSON object per line with millisecond timestamps (`at_ms`).

Examples:
  # validate + print the flattened timeline
  scripts/timeline_replay.py --scenario examples/synthetic_gates.jsonl

  # write a timeline file
  scripts/timeline_replay.py --scenario examples/demo.jsonl --out build/demo.timeline.jsonl

  # replay in real time into a named pipe (FIFO) consumed by an external bridge
  mkfifo build/replay.fifo
  scripts/timeline_replay.py --scenario examples/demo.jsonl --realtime --out build/replay.fifo

  # check only (no output)
  scripts/timeline_replay.py --scenario examples/synthetic_gates.jsonl --check
"""
import argparse
import errno
import json
import math
import os
import signal
import sys
import time

try:  # behave like a normal Unix filter when the reader closes the pipe
    signal.signal(signal.SIGPIPE, signal.SIG_DFL)
except (AttributeError, ValueError):
    pass

ALIASES = {
    "DPAD_UP": "DPAD_UP", "UP": "DPAD_UP",
    "DPAD_DOWN": "DPAD_DOWN", "DOWN": "DPAD_DOWN",
    "DPAD_LEFT": "DPAD_LEFT", "LEFT": "DPAD_LEFT",
    "DPAD_RIGHT": "DPAD_RIGHT", "RIGHT": "DPAD_RIGHT",
    "START": "START", "MENU": "START",
    "BACK": "BACK", "SELECT": "BACK", "VIEW": "BACK",
    "L3": "L3", "LEFT_STICK": "L3",
    "R3": "R3", "RIGHT_STICK": "R3",
    "LB": "LB", "L1": "LB", "LEFT_SHOULDER": "LB",
    "RB": "RB", "R1": "RB", "RIGHT_SHOULDER": "RB",
    "GUIDE": "GUIDE", "HOME": "GUIDE",
    "A": "A", "B": "B", "X": "X", "Y": "Y",
}


def die(msg):
    print("timeline_replay: " + msg, file=sys.stderr)
    sys.exit(1)


def _is_subnormal(v):
    # padrig rejects nonzero subnormals uniformly (t/value/x/y) for cross-platform
    # C consistency; mirror it so the reference accepts exactly what the parser does.
    return v != 0 and abs(v) < sys.float_info.min


def _first_object(pairs):
    # padrig's find_key takes the first occurrence of a key; json.loads keeps the
    # last. Keep the first so duplicate numeric keys select the same value.
    obj = {}
    for key, val in pairs:
        if key not in obj:
            obj[key] = val
    return obj


def _raw_top_keys(line):
    # C's find_key matches raw key bytes and never unescapes keys, so an escaped
    # decoy (but\u0074on) is a distinct key, not a duplicate of button. Return the
    # top-level key spellings in order, mirroring find_key's string/brace walk.
    keys = []
    i = line.find("{")
    if i < 0:
        return keys
    i += 1
    depth, brackets = 1, 0
    in_str = esc = is_key = False
    expect_key = True
    key_start = 0
    while i < len(line):
        c = line[i]
        if in_str:
            if esc:
                esc = False
            elif c == "\\":
                esc = True
            elif c == '"':
                in_str = False
                if is_key:
                    is_key = False
                    keys.append(line[key_start:i])
        elif c == '"':
            in_str = True
            if depth == 1 and brackets == 0 and expect_key:
                is_key = True
                key_start = i + 1
                expect_key = False
        elif c == "{":
            depth += 1
        elif c == "}":
            depth -= 1
        elif c == "[":
            brackets += 1
        elif c == "]":
            brackets -= 1
        elif c == "," and depth == 1 and brackets == 0:
            expect_key = True
        i += 1
    return keys


def _parse_float(s):
    f = float(s)
    # C strtod flags ERANGE when a nonzero literal underflows to zero; json silently
    # yields 0.0. Reject so the reference accepts exactly what the parser does. Scan
    # the mantissa only: a zero mantissa (0e-999) is exactly zero, not an underflow.
    mantissa = s.split("e")[0].split("E")[0]
    if f == 0.0 and any(c in "123456789" for c in mantissa):
        raise ValueError("number underflows to zero")
    return f


def _is_closed_pipe(exc):
    # A reader that closed the pipe (`... | head`) is a benign Unix-filter exit:
    # POSIX raises BrokenPipeError (EPIPE), Windows reports EINVAL on the closed
    # stdout pipe. Any other OSError (bad fd, disk full) is a real write failure.
    return isinstance(exc, BrokenPipeError) or exc.errno in (errno.EPIPE, errno.EINVAL)


def _finite_float(v):
    # float() on a huge int raises OverflowError, and math.isfinite cannot take an
    # int too large to convert; reject cleanly instead of crashing.
    try:
        f = float(v)
    except (OverflowError, ValueError):
        return None
    return f if math.isfinite(f) else None


def load_scenario(path):
    events = []
    last_t = -1.0
    try:
        f = open(path, "r", encoding="utf-8-sig")
    except OSError as exc:
        die("cannot open %s: %s" % (path, exc))
    with f:
        for lineno, raw in enumerate(f, 1):
            line = raw.strip()
            if not line or line.startswith("#"):
                continue
            top_pairs = []

            def hook(pairs):
                top_pairs[:] = pairs  # last hook call is the top-level object
                return _first_object(pairs)

            try:
                obj = json.loads(line, object_pairs_hook=hook, parse_float=_parse_float)
            except (json.JSONDecodeError, ValueError) as exc:
                die("%s:%d: invalid JSON: %s" % (path, lineno, exc))
            if not isinstance(obj, dict):
                die("%s:%d: expected a JSON object" % (path, lineno))
            # Rebuild the top level on raw key spellings so an escaped decoy cannot
            # shadow a literal key (C ignores escaped keys); plain dups keep first-match.
            raw_keys = _raw_top_keys(line)
            if len(raw_keys) == len(top_pairs):
                obj = {}
                for rawkey, (deckey, val) in zip(raw_keys, top_pairs):
                    if rawkey == deckey and deckey not in obj:
                        obj[deckey] = val
            t = obj.get("t")
            ft = _finite_float(t) if not isinstance(t, bool) else None
            if isinstance(t, bool) or not isinstance(t, (int, float)) or ft is None or ft < 0:
                die("%s:%d: \"t\" must be a non-negative number" % (path, lineno))
            if _is_subnormal(ft):
                die("%s:%d: \"t\" must be a finite number" % (path, lineno))
            if ft < last_t:
                die("%s:%d: timestamps must be non-decreasing (%.6g < %.6g)" % (path, lineno, ft, last_t))
            last_t = ft
            op = obj.get("op")
            if not isinstance(op, str):
                die("%s:%d: missing string \"op\"" % (path, lineno))
            index = obj.get("index", 0)
            # padrig accepts an integral double (2.0, -0.0); match it, not just int.
            fi = _finite_float(index) if not isinstance(index, bool) else None
            if (isinstance(index, bool) or not isinstance(index, (int, float))
                    or fi is None or fi != int(fi) or not (0 <= fi <= 3)):
                die("%s:%d: \"index\" must be an integer in 0..3" % (path, lineno))
            events.append((lineno, ft, op, obj))
    return events


def round_half_away(value):
    # Half away from zero from the exact fractional part, mirroring padrig. trunc
    # toward zero keeps the fraction exact on both signs: floor reconstructs
    # -0.49999999999999994 + 1 as a 0.5 tie and rounds it to -1 where the true
    # fraction is below 0.5. A finite t can still overflow t*1000 to inf; refuse
    # that cleanly instead of crashing in floor/trunc.
    if not math.isfinite(value):
        die("timestamp too large to express in milliseconds")
    base = math.trunc(value)
    frac = value - base
    if frac >= 0.5:
        return base + 1
    if frac <= -0.5:
        return base - 1
    return base


def flatten(events, offset_ms=0.0, speed=1.0):
    if not math.isfinite(speed) or speed <= 0:
        die("--speed must be a positive finite number")
    out = []

    def push(t, fields):
        item = {"at_ms": round_half_away(offset_ms + t * 1000.0 / speed)}
        item.update(fields)
        out.append(item)

    for lineno, t, op, obj in events:
        where = "line %d" % lineno
        if op == "connect" or op == "disconnect":
            push(t, {"op": op, "index": int(obj.get("index", 0))})
        elif op == "neutral":
            push(t, {"op": "neutral"})
        elif op in ("press", "release", "button"):
            raw_name = obj.get("button")
            if not isinstance(raw_name, str):
                die("%s: \"%s\" needs string \"button\"" % (where, op))
            name = ALIASES.get(raw_name.upper())
            if name is None:
                die("%s: unknown button \"%s\"" % (where, raw_name))
            if op == "button":
                if not isinstance(obj.get("pressed"), bool):
                    die("%s: \"button\" needs boolean \"pressed\"" % where)
                pressed = obj["pressed"]
            else:
                pressed = op == "press"
            push(t, {"op": "key", "button": name, "pressed": 1 if pressed else 0})
        elif op == "trigger":
            axis = str(obj.get("axis", "")).upper()
            if axis in ("LT", "LEFT"):
                axis = "LT"
            elif axis in ("RT", "RIGHT"):
                axis = "RT"
            else:
                die("%s: trigger axis must be LT or RT" % where)
            value = obj.get("value")
            if isinstance(value, bool) or not isinstance(value, (int, float)) or not (0 <= value <= 255):
                die("%s: trigger \"value\" must be 0..255" % where)
            if _is_subnormal(value):
                die("%s: trigger \"value\" must be a finite number" % where)
            push(t, {"op": "trigger", "axis": axis, "value": round_half_away(value)})
        elif op == "stick":
            stick = str(obj.get("stick", "")).lower()
            if stick not in ("left", "right", "l", "r"):
                die("%s: stick must be left or right" % where)
            stick = "left" if stick in ("left", "l") else "right"
            x, y = obj.get("x"), obj.get("y")
            for key, val in (("x", x), ("y", y)):
                if isinstance(val, bool) or not isinstance(val, (int, float)) or not (-1.0 <= val <= 1.0):
                    die("%s: stick %s must be in -1.0..1.0" % (where, key))
                if _is_subnormal(val):
                    die("%s: stick %s must be a finite number" % (where, key))
            push(t, {"op": "stick", "stick": stick, "x": round(float(x), 6), "y": round(float(y), 6)})
        else:
            die("%s: unknown op \"%s\"" % (where, op))
    return out


def main(argv=None):
    ap = argparse.ArgumentParser(description="Export/flatten or replay a padrig scenario as a timed synthetic input timeline.")
    ap.add_argument("--scenario", required=True, help="input padrig JSONL scenario")
    ap.add_argument("--out", default="-", help="output file or FIFO ('-' = stdout)")
    ap.add_argument("--realtime", action="store_true", help="sleep according to at_ms before writing each line")
    ap.add_argument("--speed", type=float, default=1.0,
                    help="time scale for at_ms and --realtime pacing (default 1.0)")
    ap.add_argument("--offset-ms", type=float, default=0.0,
                    help="milliseconds added to every at_ms (default 0)")
    ap.add_argument("--check", action="store_true",
                    help="validate only; do not emit a timeline")
    args = ap.parse_args(argv)

    events = load_scenario(args.scenario)
    timeline = flatten(events, args.offset_ms, args.speed)
    if args.check:
        try:
            print("ok: %s - %d event(s), %d timeline line(s)" % (args.scenario, len(events), len(timeline)))
            sys.stdout.flush()  # pipe stdout is block-buffered; force the write here so a closed pipe is caught
        except OSError as exc:
            if not _is_closed_pipe(exc):
                raise
            os._exit(141)
        return 0

    if args.out == "-":
        out = sys.stdout
        if hasattr(out, "reconfigure"):
            out.reconfigure(newline="\n")  # keep wire bytes LF on Windows too
        close_out = False
    else:
        out_dir = os.path.dirname(os.path.abspath(args.out))
        if out_dir and not os.path.isdir(out_dir):
            die("output directory does not exist: " + out_dir)
        out = open(args.out, "w", encoding="utf-8", newline="\n")
        close_out = True

    try:
        start = time.monotonic()
        for item in timeline:
            if args.realtime:
                target = item["at_ms"] / 1000.0
                delay = target - (time.monotonic() - start)
                if delay > 0:
                    try:
                        time.sleep(delay)
                    except (OverflowError, OSError):
                        die("timestamp too large to replay in real time")
            out.write(json.dumps(item, separators=(",", ":"), ensure_ascii=True) + "\n")
            out.flush()
    except OSError as exc:
        # The reader closed the pipe (`... | head`): behave like a Unix filter and
        # exit quietly, not with a traceback. POSIX dies by SIGPIPE (141) before
        # reaching here; Windows raises OSError on the closed pipe instead. A real
        # file write error (close_out) or a non-pipe OSError must still propagate.
        if close_out or not _is_closed_pipe(exc):
            raise
        os._exit(141)
    finally:
        if close_out:
            out.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
