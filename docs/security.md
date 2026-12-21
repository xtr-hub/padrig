# Security notes and trust model

padrig is an unprivileged local test tool that feeds synthetic controller input
to backends you choose. Treat scenarios, remap files, and command lines as test
code, and keep credentials separate.

## Tokens and OJD

The ojd backend talks to a privileged local driver app. It uses a control
token from the environment or a private file:

```sh
export PADRIG_OJD_TOKEN='ojd_...'   # keep this value out of repository files
```

- Pass OJD tokens through the environment, or through a 0600 file named by
  `PADRIG_OJD_TOKEN_FILE`. The file must be a regular file owned by you with
  no group or other access; padrig refuses anything looser. At open, padrig
  hashes the token in memory and uses the digest for the endpoint's HMAC
  proof, then wipes the read buffer.
- Use a dedicated token with the narrowest scope the grant offers, rotate it if
  it leaks, and pass it only to the process that needs it.

## Subprocess bindings and argument handling

- The Python binding uses `subprocess.run` and `popen` with argv lists and
  `shell=False`. The Node binding uses `spawn` and `spawnSync` with
  `shell: false`. Scenario paths, remap specs, and backend specs are separate
  arguments.
- `PADRIG_BIN`, or the `binary` option in the wrappers, is an executable path
  you choose. In CI, pin it to an absolute build path.
- The wrappers inherit the parent environment or pass custom `env`. Results
  include stdout and stderr from padrig; keep sensitive output out of shared
  logs.
- Install binding packages from a trusted wheel, npm tarball, or reviewed
  source.

## Privileges and platform boundaries

padrig runs without elevation. When macOS refuses virtual HID creation, the
iohid backend reports the missing entitlement and the CLI exits non-zero.

On macOS, the real virtual gamepad path is the ojd backend. OpenJoystickDriver
owns the entitlement and user grants; padrig sends frames over the local
endpoint using a token the user created and checks that the endpoint socket
belongs to the current user. Linux details are in [linux.md](linux.md).

On Windows, vigem opens the ViGEmBus driver directly; installing the driver
needs administrator rights, and playback runs as a normal user. Install it
from the official
[ViGEmBus releases](https://github.com/nefarius/ViGEmBus/releases). Windows
details are in [windows.md](windows.md).

## Network and socket backends

`udp:host:port` sends unauthenticated UDP datagrams to the address you name.
`inject:/path` connects to an existing UNIX stream socket and writes
newline-delimited JSON. Send both only to local test harnesses or trusted hosts,
do not expose them to untrusted networks, and keep socket paths in private
directories. Access to the ojd socket is governed by filesystem permissions
and OJD's token checks.

## Scenarios, snapshots, and files

The scenario parser reads flat JSON objects and checks required fields, known
ops, finite numeric values and ranges, non-decreasing timestamps, and integer
indices. Extra fields are ignored. Treat scenario files as untrusted test data.

`padrig expect --scenario PATH --expected PATH --update` and
`padrig remap --output PATH` validate the scenario or mapping before opening the
destination. Writes go directly to the destination, so a failed write can leave
a partial file; check paths before using `--update`. `padrig expect` compares
snapshots line by line and prints the first differing line with expected and
actual values.

Report security issues with a minimal reproduction, placeholder values, and the
exact padrig command.
