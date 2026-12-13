# CNC Grinder v2 — PC ↔ STM32 Protocol v4 Reference

This is a software reference for the later integration milestone. The current application does not open a serial port or transmit these messages.

## Link and frame

- USB ST-LINK virtual serial port; Linux example: `/dev/ttyACM0`
- 230400 baud, 8 data bits, no parity, 1 stop bit (8N1)
- Frame: `COBS(type[1] | data[n] | CRC16[2]) 0x00`
- Multi-byte values: little-endian
- CRC: CRC-16/CCITT-FALSE, polynomial `0x1021`, initial `0xFFFF`, over `type + data`, stored little-endian
- Maximum encoded frame: 255 bytes

## PC → STM32

| Type | Name | Data |
|---|---|---|
| `0x01` | HELLO | none |
| `0x10` | SEGMENTS | `seq u8`, `n u8`, then `n × 5 × i8` step deltas for X/Y/Z/A/C; n=1–40; each axis delta −50…+50 per 1 ms |
| `0x20` | STOP | none |
| `0x21` | RESUME | `next_seq u8` |
| `0x22` | SET_POSITION | `5 × i32`; stopped only |
| `0x23` | PROBE_ARM | `input u8`, `flags u8`; only in IDLE with empty queue |
| `0x24` | PROBE_DISARM | none |
| `0x25` | SET_OUTPUTS | `bits u8`; bit 0 wheel, bit 1 coolant; OFF always accepted |
| `0x26` | HEARTBEAT | none; every 100 ms |

## STM32 → PC

- `INFO (0x81)`, 8 bytes: `proto u8`, `fw u8`, `naxes u8`, `max_steps u8`, `queue_len u16`, `seg_us u16`.
- `STATUS (0x82)`, 81 bytes every 10 ms: `state u8`, `fault u8`, `queue u16`, `rx_total u32`, `next_seq u8`, `inputs u16`, `probe u8`, `outputs u8`, `pos[5] i32`, `end[5] i32`, `probe_pos[5] i32`, `underruns u16`, `rx_errors u16`, `dropped u16`, `isr_max u16`.

## Required behavior from the supplied document

- Refuse connection if protocol version differs from 4.
- Sequence increments per SEGMENTS packet, wrapping 255→0. Missing/out-of-order sequence faults.
- Convert absolute target positions to rounded whole steps, then subtract previous rounded positions to get deltas.
- More than 50 steps on one axis in a 1 ms segment faults OVERSPEED; full queue faults OVERFLOW.
- End every motion sequence with one all-zero segment.
- Maintain about 100 queued segments; `in_flight = sent_total - STATUS.rx_total`; `fill = STATUS.queue + in_flight`; `can_send = target_fill - fill`.
- If the queue runs dry during motion and no segment arrives for 30 ms, STM32 faults LINK_LOST.
- Heartbeat runs in a background thread every 100 ms. If outputs are on and no valid packet arrives for 500 ms, STM32 turns outputs off and faults LINK_LOST.
- STOP/board button causes HOLD; errors and E-stop cause FAULT; RESUME is refused while E-stop is active.
- Before disconnecting, send `SET_OUTPUTS 0`.
- Probe sequence: wait for IDLE/empty queue; send PROBE_ARM; if ARMED, stream the planned move; REJECTED means already active and no movement should start; on HIT, read `probe_pos`, cancel the plan, then RESUME; if move ends while still ARMED, send PROBE_DISARM.
- Recommended probing is double-touch: fast approach, back off about 1 mm, then slow approach at one tenth speed and use the second result.

These rules must be implemented and reviewed as a separate safety-critical integration task. Do not treat this document transcription as a tested driver.
