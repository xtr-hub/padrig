#!/usr/bin/env python3
"""End-to-end test for the ojd backend against a fake OJD endpoint.

No OpenJoystickDriver installation is needed: the test speaks the documented
endpoint wire protocol over an AF_UNIX socket in a temporary directory. It
checks the HMAC token proof, FeedRequest profile, Frame mapping (buttons and
dpad), KeepAlive during a >2 s idle gap, clean disconnect, token-file
permissions, rejected-token diagnostics, mid-feed and trailing-gap Status
failures, and doctor's tokenless endpoint probe.
"""
import hashlib
import hmac
import json
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import time

API = "openjoystickdriver/v1alpha6"
NONCE = "dGVzdC1ub25jZQ"
TOKEN = "ojd_test_token"


class FakeEndpoint(threading.Thread):
    def __init__(self, sock_path, profile, reject=False, send_rumble=True, fail_after=None):
        super().__init__(daemon=True)
        self.sock_path = sock_path
        self.profile = profile
        self.reject = reject
        self.send_rumble = send_rumble
        self.fail_after = fail_after
        self.ready = threading.Event()
        self.error = None
        self.result = {"frames": [], "keepalives": 0, "feed_line_times": []}
        self._server = None
        self._conn = None

    def run(self):
        try:
            if os.path.exists(self.sock_path):
                os.unlink(self.sock_path)
            srv = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            self._server = srv
            srv.bind(self.sock_path)
            srv.listen(1)
            srv.settimeout(6.0)
            self.ready.set()
            conn, _ = srv.accept()
            self._conn = conn
            conn.settimeout(6.0)
            stream = conn.makefile("rwb", buffering=0)

            def send(obj):
                data = (json.dumps(obj, separators=(",", ":")) + "\n").encode("utf-8")
                stream.write(data)

            def recv():
                line = stream.readline()
                if not line:
                    return None
                return json.loads(line.decode("utf-8"))

            send({"apiVersion": API, "kind": "Challenge", "nonce": NONCE})
            hello = recv()
            if hello is None:
                raise AssertionError("client closed before Hello")
            self.result["hello"] = hello

            key = hashlib.sha256(TOKEN.encode("utf-8")).digest()
            message = ("OpenJoystickDriver endpoint hello 1\n" + NONCE + "\n\n\n").encode("utf-8")
            expected_proof = hmac.new(key, message, hashlib.sha256).hexdigest()
            if self.reject or hello.get("proof") != expected_proof:
                send({
                    "apiVersion": API,
                    "kind": "Status",
                    "status": "Failure",
                    "code": "E1002",
                    "message": "The token proof is wrong.",
                })
                return

            send({"apiVersion": API, "kind": "Welcome", "version": "0.8.0",
                  "scopes": ["Control"]})
            req = recv()
            if req is None:
                raise AssertionError("client closed before FeedRequest")
            self.result["feed_request"] = req
            send({"apiVersion": API, "kind": "FeedSession", "as": req.get("as")})
            if self.send_rumble:
                send({"apiVersion": API, "kind": "RumbleCommand", "type": "StopRumble",
                      "intensities": {"lowFrequency": 0, "highFrequency": 0}})

            while True:
                line = stream.readline()
                if not line:
                    break
                now = time.monotonic()
                obj = json.loads(line.decode("utf-8"))
                self.result["feed_line_times"].append(now)
                if obj.get("kind") == "Frame":
                    self.result["frames"].append(obj)
                    if (self.fail_after is not None and
                            len(self.result["frames"]) >= self.fail_after):
                        send({"apiVersion": API, "kind": "Status", "status": "Failure",
                              "code": "E1008", "message": "The feed was revoked."})
                        return
                elif obj.get("kind") == "KeepAlive":
                    self.result["keepalives"] += 1
                else:
                    self.result.setdefault("unexpected", []).append(obj)
            self.result["eof_time"] = time.monotonic()
        except Exception as exc:  # pragma: no cover - reported by assertions
            self.error = repr(exc)
        finally:
            self.ready.set()
            try:
                if self._conn is not None:
                    self._conn.close()
            except OSError:
                pass
            try:
                if self._server is not None:
                    self._server.close()
            except OSError:
                pass


def frame_axes(frame, name):
    return frame.get("axes", {}).get(name, 0.0)


def check(cond, message):
    if not cond:
        raise AssertionError(message)


def main():
    if len(sys.argv) < 2:
        print("usage: test_ojd_backend.py /path/to/padrig", file=sys.stderr)
        return 2
    padrig = os.path.abspath(sys.argv[1])
    repo = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
    example = os.path.join(repo, "examples", "press_a.jsonl")
    tmpdir = tempfile.mkdtemp(prefix="padrig_ojd_test_")

    try:
        # 1. Successful real-time run with a 2.5 s idle gap that needs KeepAlive.
        sock_path = os.path.join(tmpdir, "ojd.sock")
        endpoint = FakeEndpoint(sock_path, "GameControllerCompatible")
        endpoint.start()
        check(endpoint.ready.wait(5.0), "fake endpoint did not start")
        scenario = os.path.join(tmpdir, "scenario.jsonl")
        with open(scenario, "w", encoding="utf-8") as handle:
            handle.write("\n".join([
                '{"t":0.0,"op":"connect","index":0}',
                '{"t":0.1,"op":"press","button":"A"}',
                '{"t":0.5,"op":"release","button":"A"}',
                '{"t":0.6,"op":"press","button":"DPAD_UP"}',
                '{"t":0.7,"op":"release","button":"DPAD_UP"}',
                '{"t":3.0,"op":"press","button":"B"}',
                '{"t":3.2,"op":"trigger","axis":"RT","value":128}',
                '{"t":3.4,"op":"stick","stick":"left","x":0.5,"y":-0.5}',
                '{"t":3.6,"op":"neutral"}',
                '{"t":3.8,"op":"disconnect","index":0}',
            ]) + "\n")
        env = os.environ.copy()
        env["PADRIG_OJD_SOCKET"] = sock_path
        env["PADRIG_OJD_TOKEN"] = TOKEN
        env["PADRIG_OJD_TOKEN_NAME"] = "padrig"
        proc = subprocess.run(
            [padrig, "play", "--scenario", scenario, "--backend",
             "ojd:game-controller-compatible", "--realtime", "--quiet"],
            env=env, capture_output=True, text=True, timeout=20)
        endpoint.join(timeout=5.0)
        check(endpoint.error is None, f"fake endpoint error: {endpoint.error}")
        check(not endpoint.is_alive(), "fake endpoint did not finish")
        check(proc.returncode == 0, f"padrig failed rc={proc.returncode}: {proc.stderr}")
        check(proc.stdout == "", f"unexpected stdout: {proc.stdout!r}")
        check(proc.stderr == "", f"unexpected stderr: {proc.stderr!r}")
        run = endpoint.result

        hello = run.get("hello", {})
        check(hello.get("apiVersion") == API, f"Hello apiVersion: {hello}")
        check(hello.get("kind") == "Hello", f"Hello kind: {hello}")
        check(hello.get("scopes") == ["Control"], f"Hello scopes: {hello}")
        check(hello.get("tokenName") == "padrig", f"Hello tokenName: {hello}")
        check(run.get("feed_request") == {
            "apiVersion": API, "kind": "FeedRequest", "as": "GameControllerCompatible"
        }, f"FeedRequest: {run.get('feed_request')}")

        frames = run.get("frames", [])
        check(len(frames) == 8, f"expected 8 Frame lines, got {len(frames)}: {frames}")
        check(all(f.get("apiVersion") == API and f.get("kind") == "Frame" for f in frames),
              "Frame envelope is wrong")
        check(all(isinstance(f.get("dpad"), list) for f in frames),
              "every Frame must carry a dpad list")
        check(all(not any(str(b).startswith("Dpad") for b in f.get("buttons", []))
                  for f in frames),
              "D-pad directions must not appear in buttons")
        check(frames[0].get("buttons") == ["South"], f"frame 0 buttons: {frames[0]}")
        check(frames[1].get("buttons") == [], f"frame 1 buttons: {frames[1]}")
        check(frames[2].get("dpad") == ["DpadUp"] and frames[2].get("buttons") == [],
              f"frame 2 dpad: {frames[2]}")
        check(frames[3].get("dpad") == [], f"frame 3 dpad: {frames[3]}")
        check(frames[4].get("buttons") == ["East"], f"frame 4 buttons: {frames[4]}")
        check(frames[5].get("buttons") == ["East"], f"frame 5 buttons: {frames[5]}")
        check(abs(frame_axes(frames[5], "RightTrigger") - 128.0 / 255.0) < 0.001,
              f"frame 5 RightTrigger: {frames[5]}")
        check(abs(frame_axes(frames[6], "LeftStickX") - 0.5) < 0.001,
              f"frame 6 LeftStickX: {frames[6]}")
        check(abs(frame_axes(frames[6], "LeftStickY") - 0.5) < 0.001,
              f"frame 6 LeftStickY (padrig -0.5 becomes OJD +0.5): {frames[6]}")
        check(frames[7].get("buttons") == [] and frames[7].get("dpad") == [] and
              all(abs(v) < 1e-9 for v in frames[7].get("axes", {}).values()),
              f"frame 7 neutral: {frames[7]}")

        # KeepAlive must have bridged the 2.5 s gap with no gap near OJD's 2 s idle limit.
        times = run.get("feed_line_times", [])
        times.append(run.get("eof_time", times[-1] if times else 0.0))
        max_gap = max((b - a for a, b in zip(times, times[1:])), default=0.0)
        check(run.get("keepalives", 0) >= 2,
              f"expected KeepAlive lines during idle gap, got {run.get('keepalives', 0)}")
        check(max_gap < 1.9, f"line gap too close to OJD's 2 s idle timeout: {max_gap:.3f}s")
        check("unexpected" not in run, f"unexpected lines: {run.get('unexpected')}")
        check("RumbleCommand" not in proc.stderr, "rumble feedback leaked to stderr")

        # 2. Rejected token: clear diagnostic and non-zero exit, no crash.
        sock_bad = os.path.join(tmpdir, "ojd_bad.sock")
        bad = FakeEndpoint(sock_bad, "GameControllerCompatible", reject=True)
        bad.start()
        check(bad.ready.wait(5.0), "fake endpoint (reject) did not start")
        env_bad = os.environ.copy()
        env_bad["PADRIG_OJD_SOCKET"] = sock_bad
        env_bad["PADRIG_OJD_TOKEN"] = "wrong-token"
        env_bad["PADRIG_OJD_TOKEN_NAME"] = "padrig"
        proc_bad = subprocess.run(
            [padrig, "play", "--scenario", example, "--backend", "ojd", "--quiet"],
            env=env_bad, capture_output=True, text=True, timeout=20)
        bad.join(timeout=5.0)
        check(not bad.is_alive(), "fake endpoint (reject) did not finish")
        check(bad.error is None, f"fake endpoint (reject) error: {bad.error}")
        check(bad.result.get("hello", {}).get("kind") == "Hello",
              f"rejected client never sent Hello: {bad.result.get('hello')}")
        check(proc_bad.returncode != 0, "rejected token should fail")
        check(proc_bad.stdout == "", f"unexpected stdout on rejection: {proc_bad.stdout!r}")
        check("E1002" in proc_bad.stderr or "rejected hello" in proc_bad.stderr,
              f"missing rejection diagnostic: {proc_bad.stderr!r}")
        check("wrong-token" not in proc_bad.stdout and "wrong-token" not in proc_bad.stderr,
              "configured token leaked into output")
        check(TOKEN not in proc_bad.stdout and TOKEN not in proc_bad.stderr,
              "test token leaked into output")

        # 3. Token from a 0600 file: no PADRIG_OJD_TOKEN in the environment.
        token_file = os.path.join(tmpdir, "ojd-token")
        with open(token_file, "w", encoding="utf-8") as handle:
            handle.write(TOKEN + "\n")
        os.chmod(token_file, 0o600)
        sock_file = os.path.join(tmpdir, "ojd_file.sock")
        file_endpoint = FakeEndpoint(sock_file, "GameControllerCompatible")
        file_endpoint.start()
        check(file_endpoint.ready.wait(5.0), "fake endpoint (token file) did not start")
        env_file = os.environ.copy()
        env_file.pop("PADRIG_OJD_TOKEN", None)
        env_file["PADRIG_OJD_TOKEN_FILE"] = token_file
        env_file["PADRIG_OJD_SOCKET"] = sock_file
        env_file["PADRIG_OJD_TOKEN_NAME"] = "padrig"
        proc_file = subprocess.run(
            [padrig, "play", "--scenario", example, "--backend", "ojd", "--quiet"],
            env=env_file, capture_output=True, text=True, timeout=20)
        file_endpoint.join(timeout=5.0)
        check(not file_endpoint.is_alive(), "fake endpoint (token file) did not finish")
        check(file_endpoint.error is None,
              f"fake endpoint (token file) error: {file_endpoint.error}")
        check(proc_file.returncode == 0,
              f"token file run failed rc={proc_file.returncode}: {proc_file.stderr}")
        check(file_endpoint.result.get("hello", {}).get("tokenName") == "padrig",
              "token file client never completed Hello")
        check(TOKEN not in proc_file.stdout and TOKEN not in proc_file.stderr,
              "token file value leaked into output")

        # 4. Group-readable token file is refused before any socket connection.
        os.chmod(token_file, 0o644)
        env_perm = os.environ.copy()
        env_perm.pop("PADRIG_OJD_TOKEN", None)
        env_perm["PADRIG_OJD_TOKEN_FILE"] = token_file
        proc_perm = subprocess.run(
            [padrig, "play", "--scenario", example, "--backend", "ojd", "--quiet"],
            env=env_perm, capture_output=True, text=True, timeout=20)
        check(proc_perm.returncode != 0, "group-readable token file should fail")
        check("chmod 600" in proc_perm.stderr,
              f"missing permission diagnostic: {proc_perm.stderr!r}")
        check(TOKEN not in proc_perm.stdout and TOKEN not in proc_perm.stderr,
              "token file value leaked into output")

        # 5. A Status failure mid-feed stops playback with the server's code and message.
        sock_fail = os.path.join(tmpdir, "ojd_fail.sock")
        fail_endpoint = FakeEndpoint(sock_fail, "GameControllerCompatible", fail_after=2)
        fail_endpoint.start()
        check(fail_endpoint.ready.wait(5.0), "fake endpoint (status failure) did not start")
        fail_scenario = os.path.join(tmpdir, "fail_scenario.jsonl")
        with open(fail_scenario, "w", encoding="utf-8") as handle:
            handle.write("\n".join([
                '{"t":0.0,"op":"connect","index":0}',
                '{"t":0.1,"op":"press","button":"A"}',
                '{"t":0.5,"op":"release","button":"A"}',
                '{"t":1.2,"op":"press","button":"B"}',
                '{"t":1.4,"op":"disconnect","index":0}',
            ]) + "\n")
        env_fail = os.environ.copy()
        env_fail["PADRIG_OJD_SOCKET"] = sock_fail
        env_fail["PADRIG_OJD_TOKEN"] = TOKEN
        env_fail["PADRIG_OJD_TOKEN_NAME"] = "padrig"
        proc_fail = subprocess.run(
            [padrig, "play", "--scenario", fail_scenario, "--backend", "ojd",
             "--realtime", "--quiet"],
            env=env_fail, capture_output=True, text=True, timeout=20)
        fail_endpoint.join(timeout=5.0)
        check(not fail_endpoint.is_alive(), "fake endpoint (status failure) did not finish")
        check(fail_endpoint.error is None,
              f"fake endpoint (status failure) error: {fail_endpoint.error}")
        check(proc_fail.returncode != 0, "a revoked feed should fail playback")
        check("E1008" in proc_fail.stderr and "The feed was revoked." in proc_fail.stderr,
              f"missing Status failure diagnostic: {proc_fail.stderr!r}")
        check(TOKEN not in proc_fail.stdout and TOKEN not in proc_fail.stderr,
              "test token leaked into output")

        # 5b. A revocation in the idle gap after the last frame fails at disconnect.
        sock_gap = os.path.join(tmpdir, "ojd_gap.sock")
        gap_endpoint = FakeEndpoint(sock_gap, "GameControllerCompatible", fail_after=2)
        gap_endpoint.start()
        check(gap_endpoint.ready.wait(5.0), "fake endpoint (trailing gap) did not start")
        gap_scenario = os.path.join(tmpdir, "gap_scenario.jsonl")
        with open(gap_scenario, "w", encoding="utf-8") as handle:
            handle.write("\n".join([
                '{"t":0.0,"op":"connect","index":0}',
                '{"t":0.1,"op":"press","button":"A"}',
                '{"t":0.5,"op":"release","button":"A"}',
                '{"t":2.0,"op":"disconnect","index":0}',
            ]) + "\n")
        env_gap = os.environ.copy()
        env_gap["PADRIG_OJD_SOCKET"] = sock_gap
        env_gap["PADRIG_OJD_TOKEN"] = TOKEN
        env_gap["PADRIG_OJD_TOKEN_NAME"] = "padrig"
        proc_gap = subprocess.run(
            [padrig, "play", "--scenario", gap_scenario, "--backend", "ojd",
             "--realtime", "--quiet"],
            env=env_gap, capture_output=True, text=True, timeout=20)
        gap_endpoint.join(timeout=5.0)
        check(not gap_endpoint.is_alive(), "fake endpoint (trailing gap) did not finish")
        check(gap_endpoint.error is None,
              f"fake endpoint (trailing gap) error: {gap_endpoint.error}")
        check(proc_gap.returncode != 0, "a trailing-gap revocation should fail playback")
        check("E1008" in proc_gap.stderr and "The feed was revoked." in proc_gap.stderr,
              f"missing trailing-gap Status diagnostic: {proc_gap.stderr!r}")
        check(TOKEN not in proc_gap.stdout and TOKEN not in proc_gap.stderr,
              "test token leaked into output")

        # 6. doctor probes the endpoint without a token and without sending Hello.
        sock_probe = os.path.join(tmpdir, "ojd_probe.sock")
        probe_ready = threading.Event()
        probe_result = {}

        def probe_server():
            srv = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            try:
                srv.bind(sock_probe)
                srv.listen(1)
                srv.settimeout(6.0)
                probe_ready.set()
                conn, _ = srv.accept()
                conn.sendall((json.dumps({"apiVersion": API, "kind": "Challenge",
                                          "nonce": NONCE}, separators=(",", ":")) + "\n")
                             .encode("utf-8"))
                conn.settimeout(6.0)
                probe_result["client_bytes"] = conn.recv(4096)
                conn.close()
            except Exception as exc:
                probe_result["error"] = repr(exc)
            finally:
                srv.close()

        probe_thread = threading.Thread(target=probe_server, daemon=True)
        probe_thread.start()
        check(probe_ready.wait(5.0), "probe endpoint did not start")
        env_probe = os.environ.copy()
        env_probe.pop("PADRIG_OJD_TOKEN", None)
        env_probe.pop("PADRIG_OJD_TOKEN_FILE", None)
        env_probe["PADRIG_OJD_SOCKET"] = sock_probe
        proc_probe = subprocess.run([padrig, "doctor"], env=env_probe,
                                    capture_output=True, text=True, timeout=20)
        probe_thread.join(timeout=5.0)
        check("error" not in probe_result, f"probe endpoint error: {probe_result.get('error')}")
        check(proc_probe.returncode == 0,
              f"doctor failed rc={proc_probe.returncode}: {proc_probe.stderr}")
        check("ready at" in proc_probe.stdout and sock_probe in proc_probe.stdout,
              f"doctor did not report endpoint readiness: {proc_probe.stdout!r}")
        check(probe_result.get("client_bytes") == b"", "probe must not send Hello")

        print("ojd backend test: fake endpoint handshake, frames, keepalive, token file, "
              "status failure and doctor probe passed")
        return 0
    finally:
        shutil.rmtree(tmpdir, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
