# VoltFrame Wire Specification (Module 1)

Fixed size: **48 bytes**. Byte order: **Big-Endian** for all multi-byte integers. Signed integers use two's complement.

## Byte Layout

| Offset | Size (B) | Field | Wire Type | Description |
|---:|---:|---|---|---|
| 0 | 1 | `version_flags` | `uint8_t` | Upper 4 bits: protocol version (`1`). Lower 4 bits: `FrameType` (`0x1`=TELEMETRY, `0x2`=BID, `0x3`=ASK, `0x4`=CLEAR, `0x5`=FAULT). |
| 1 | 1 | `priority_tier` | `uint8_t` | `0`=LIFE_SAFETY, `1`=ESSENTIAL, `2`=COMMERCIAL_RESIDENTIAL, `3`=DEFERRABLE. |
| 2 | 2 | `node_id` | `uint16_t` | Unique local asset ID (`0..65535`). |
| 4 | 8 | `timestamp_us` | `uint64_t` | Monotonic microsecond timestamp. |
| 12 | 4 | `freq_mHz` | `uint32_t` | Local bus frequency in millihertz (e.g., `50000` = `50.000 Hz`). |
| 16 | 4 | `power_delta_W` | `int32_t` | Signed power in Watts (`+` supply/discharge, `-` load draw). |
| 20 | 4 | `predicted_5s_W` | `int32_t` | Signed 5-second lookahead ramp forecast in Watts. |
| 24 | 4 | `price_tick` | `uint32_t` | Integer priority/tariff tick. |
| 28 | 4 | `seq_nonce` | `uint32_t` | Per-node monotonic sequence counter. |
| 32 | 16 | `auth_tag` | `uint8_t[16]` | Reserved 128-bit authentication tag, copied in raw byte order. |

## Validation Rules

1. Buffer length must equal `48` bytes and buffer pointer must be non-null (`INVALID_BUFFER_SIZE`).
2. `version` must equal `1` (`UNSUPPORTED_VERSION`).
3. `type` must be in `[0x1, 0x5]` (`INVALID_FRAME_TYPE`).
4. `priority_tier` must be in `[0, 3]` (`INVALID_PRIORITY_TIER`).
5. `freq_mHz` must be in `[40000, 60000]` (`FREQUENCY_OUT_OF_BOUNDS`); `0` is additionally permitted when `type == FAULT`.
