# Wire JSON protocol

The jsonl, udp, and inject backends emit compact, single-line JSON objects,
one message per event, in UTF-8 with no whitespace. Field order is fixed and is
part of the byte-for-byte contract.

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
| `index` | integer | 0 to 3 |
| `buttons` | unsigned 16-bit bitmask | XInput-style button bits; see the bit map below |
| `left_trigger`, `right_trigger` | integer | 0 to 255 |
| `left_thumb_x`, `left_thumb_y`, `right_thumb_x`, `right_thumb_y` | integer | -32768 to 32767; X positive is right, Y positive is up |

Button bits: `DPAD_UP=0x0001`, `DPAD_DOWN=0x0002`, `DPAD_LEFT=0x0004`,
`DPAD_RIGHT=0x0008`, `START=0x0010`, `BACK=0x0020`, `L3=0x0040`, `R3=0x0080`,
`LB=0x0100`, `RB=0x0200`, `GUIDE=0x0400`, `A=0x1000`, `B=0x2000`, `X=0x4000`,
`Y=0x8000`. `GUIDE` is a padrig extension bit.

## Disconnect

```json
{"action":"gpd_disconnect","index":0}
```

## Backend framing

- `jsonl[:path]` and `inject:/path`, with alias `inject:unix:/path`: one JSON
  object per line, ending in `\n`.
- `udp:host:port`: one JSON object per UDP datagram, with no trailing newline.
- `dump`: human-readable trace.

The canonical JSONL line format is what `padrig expect` checks. Use
`padrig expect --scenario PATH --expected FILE` to compare line by line and
`--update` to create or refresh a golden file. Comparison accepts CRLF line
endings and an omitted final newline. See
[`verification.md`](verification.md#2-wire-protocol-and-sockets).

## Units

Stick inputs are unit floats in -1.0 to 1.0. They are converted by
`padrig_axis_from_unit()`: clamp first, then multiply negatives by 32768 and
non-negatives by 32767, round half away from zero, and clamp to `int16_t`.
Triggers accept numbers in 0 to 255, rounded half away from zero to an integer.

See [`integrations/remote-play-json.md`](integrations/remote-play-json.md) for a
generic XInput-style remote-play control-channel mapping.
