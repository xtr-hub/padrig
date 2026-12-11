# Wire JSON protocol

The `jsonl`, `udp` and `inject` backends emit compact, single-line JSON objects
(one message per event, UTF-8, no whitespace). Field order is fixed and is part
of the byte-for-byte contract.

## Connect

```json
{"action":"gpd_connect","index":0}
```

## Update

```json
{"action":"gpd_update","index":0,"buttons":4096,"left_trigger":0,"right_trigger":0,"left_thumb_x":0,"left_thumb_y":0,"right_thumb_x":0,"right_thumb_y":0}
```

| Field | Type | Range / meaning |
|-------|------|-----------------|
| `index` | integer | `0..3` |
| `buttons` | unsigned 16-bit bitmask | `A=0x1000`, `B=0x2000`, `X=0x4000`, `Y=0x8000`, D-pad `0x0001..0x0008`, `START=0x0010`, `BACK=0x0020`, `L3=0x0040`, `R3=0x0080`, `LB=0x0100`, `RB=0x0200`, `GUIDE=0x0400` (extension bit) |
| `left_trigger`, `right_trigger` | integer | `0..255` |
| `left_thumb_x`, `left_thumb_y`, `right_thumb_x`, `right_thumb_y` | integer | `-32768..32767`; X positive = right, Y positive = up |

## Disconnect

```json
{"action":"gpd_disconnect","index":0}
```

## Backend framing

- `jsonl[:path]` and `inject:/path`: one JSON object per line (`\n`-terminated).
- `udp:host:port`: one JSON object per UDP datagram (no trailing newline).
- `dump`: human-readable trace, not wire JSON.

The canonical `jsonl` bytes are what `padrig expect --expected FILE` asserts
against; use `--update` to create or refresh a golden file. See
[`verification.md`](verification.md#2-wire-protocol-and-sockets).

## Units

Scenario inputs are unit floats (`-1.0..1.0`), converted by
`padrig_axis_from_unit()`: clamp first, then multiply negatives by `32768` and
non-negatives by `32767`, round half away from zero, clamp to `int16_t`.
Triggers are integer `0..255`.

See [`integrations/remote-play-json.md`](integrations/remote-play-json.md) for a
generic XInput-style remote-play control-channel mapping.
