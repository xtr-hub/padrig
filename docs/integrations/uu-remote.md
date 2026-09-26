# Integration example: `gpd_*` JSON remote-play channel

Some remote-play control channels accept XInput-style JSON messages on an existing
control/data channel. `vpad`'s `jsonl` and `udp` backends emit the exact subset
below, so scenarios can be replayed into a compatible endpoint during testing.

| Event | Message |
| --- | --- |
| connect | `{"action":"gpd_connect","index":0}` |
| update | `{"action":"gpd_update","index":0,"buttons":0,...}` |
| disconnect | `{"action":"gpd_disconnect","index":0}` |

Typical consumer requirements:

- The control channel must already be open before `gpd_connect`/`gpd_update`.
- There is no acknowledgement; some consumers send a neutral update after connect
  and periodically refresh state while a physical button is held.
- View-only modes and unfocused windows may intentionally suppress controller input.
- The remote host is responsible for translating the JSON into an OS virtual gamepad
  (for example ViGEm/XInput on Windows or uinput on Linux).

`vpad` is deliberately transport-agnostic: use `udp:` for a local harness, pipe
`jsonl` output into your own adapter, or link `libvpad` sources directly to
generate protocol messages.

No vendor-specific credentials, device identifiers, or service endpoints are stored
in this repository.
