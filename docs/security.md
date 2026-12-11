# Security notes and trust model

`padrig` is a local testing tool that feeds synthetic controller input to
backends you choose. Treat scenarios, remap files, and command lines as test
code, and treat credentials as a separate concern. The short version: no
elevation, no shell interpolation, no tokens in files or output.

## Tokens and OJD

The `ojd` backend is the only part of `padrig` that talks to a privileged local
driver app. It uses a control token in the environment:

```sh
export PADRIG_OJD_TOKEN='ojd_...'   # do not put this in scripts tracked by git
```

- `padrig` never accepts a token on the command line and never writes it to a
  scenario, snapshot, or log line. It hashes the token in memory and uses the
  digest for the endpoint's HMAC proof; backend state is wiped when the
  backend closes.
- Do not commit `.ojd_token` files or paste token values into issues, CI logs,
  screenshots, or chat. Use a dedicated token with the narrowest scope the
  grant command offers, rotate it if it leaks, and pass it only through the
  environment of the process that needs it.
- `padrig doctor` and the Python/Node wrappers report command results, not the
  environment. Tests run a fake OJD endpoint with a fake token and assert that
  the fake token is not echoed in stdout or stderr.

## Subprocess bindings and argument handling

- The Python binding uses `subprocess.run` / `popen` with argv lists and
  `shell=False`; the Node binding uses `spawn` / `spawnSync` with
  `shell=false`. Scenario paths, remap specs, and backend specs are passed as
  separate arguments, so they are not interpreted by a shell.
- `PADRIG_BIN` (or the `binary` option in the wrappers) is an executable path
  chosen by you. In CI, pin it to an absolute path from your build step rather
  than relying on a broad `PATH`.
- The wrappers inherit the child environment by design so `PADRIG_OJD_TOKEN`
  and proxy/test variables keep working. If you pass a custom `env`, pass a
  minimal copy of what `padrig` needs. Results include stdout/stderr from `padrig`;
  do not log them blindly if your scenarios or custom harness print sensitive
  data.
- The binding packages contain no runtime dependencies and no install/postinstall
  lifecycle scripts. Install them from reviewed source or a trusted wheel/npm
  tarball; use `npm install --ignore-scripts` if you want that guarantee
  enforced by npm as well.

## Privileges and platform boundaries

`padrig` never asks for `sudo`, never edits installed third-party apps, and never
tries to disable or get around SIP, TCC, AMFI, or other OS protections. It does
not create kernel drivers. The `iohid` backend fails closed with a clear error
when macOS denies the restricted virtual HID entitlement.

On macOS, the real virtual gamepad path is the `ojd` backend: OpenJoystickDriver
owns the entitlement and user grants, while `padrig` sends frames over the local
endpoint using a token the user created. On Linux, `padrig` does not open
`/dev/uinput` or load kernel modules; see [linux.md](linux.md).

## Network and socket backends

`udp:host:port` sends unauthenticated UDP datagrams to the address you name.
`inject:/path` connects to an existing UNIX stream socket and writes newline
JSON. Neither backend listens for inbound connections, but they are still I/O:
point them at a local test harness or a host you trust, avoid exposing them to
untrusted networks, and use socket paths in private directories. The `ojd`
endpoint socket is governed by filesystem permissions and OJD's own token
checks; `padrig` does not weaken either.

## Scenarios, snapshots, and files

Scenario files are data, not executable code. The parser accepts flat JSON
objects in the documented format, rejects unknown ops and out-of-range values,
and stops on backwards timestamps or malformed lines. It does not evaluate
expressions or load code.

`padrig expect --update PATH` and `padrig remap --output PATH` intentionally write
to the path you provide. Both build their output before opening the destination
so a bad scenario or mapping does not clobber an existing file, but you should
still be deliberate about paths in scripts. `padrig expect` compares snapshots
line by line and prints the first differing line with expected and actual
values; it never executes snapshot contents.

If you find a security issue, avoid putting real tokens or private harness
details in a public issue. Share a minimal reproduction with placeholder values
and the exact `padrig` command instead.
