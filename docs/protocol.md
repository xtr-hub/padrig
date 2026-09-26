# Wire protocol (XInput-style JSON)

The `jsonl` and `udp` backends serialize events as compact UTF-8 JSON objects, one
per line/datagram. The schema is intentionally small and matches the `gpd_*`
messages used by several remote-play control channels.

## Messages

Connect (sent on scenario `connect`):

```json
{"action":"gpd_connect","index":0}
```

Update (sent on every state-changing event while connected):

```json
{"action":"gpd_update","index":0,"buttons":4096,"left_trigger":0,"right_trigger":0,"left_thumb_x":0,"left_thumb_y":0,"right_thumb_x":0,"right_thumb_y":0}
```

Disconnect:

```json
{"action":"gpd_disconnect","index":0}
```

## Fields

| Field | Type | Notes |
| --- | --- | --- |
| `action` | string | `gpd_connect`, `gpd_update`, or `gpd_disconnect`. |
| `index` | integer 0..3 | Controller slot. |
| `buttons` | unsigned 16-bit | XInput button mask (see `docs/scenario-format.md`). |
| `left_trigger`, `right_trigger` | unsigned 8-bit | `0..255`. |
| `left_thumb_x/y`, `right_thumb_x/y` | signed 16-bit | `-32768..32767`; up/right positive. |

Backends do not add trailing spaces; `jsonl` terminates each object with `\n`, while
`udp` sends the object followed by a newline as a single datagram. Consumers must
ignore unknown fields for forward compatibility.

The mappings are implemented in `src/core/gamepad.c` and covered by
`tests/test_vpad.c`.
