# Local UDP Bridge & 500-Node Twin-Grid Simulation (Module 4)

Connects the unchanged C++17 clearing/security/audit stack (Modules 1–3) to a Python 500-node swing-equation microgrid simulator strictly over authenticated 48-byte Big-Endian `VoltFrame` UDP datagrams on `127.0.0.1:9100`.

## Wire Framing & Synchronous Heartbeat ACK

- Every datagram is exactly **48 bytes** (`>BBHQIiiII16s`): bytes `[0..31]` header + payload, bytes `[32..47]` truncated HMAC-SHA256 tag. No JSON, no framing wrapper.
- Every verified `TELEMETRY` frame with `node_id == 0` acts as the substation bus sync heartbeat:
  1. Daemon runs `ClearingEngine::evaluate_and_clear(bus_freq_mHz, frame.timestamp_us, out_seq, &ledger)`.
  2. Each emitted `CLEAR` command is signed and returned via UDP.
  3. If `critical_deficit_remaining_W > 0`, a signed `FAULT` frame is emitted (`node_id = 0, priority_tier = 0`).
  4. An authenticated end-of-tick sentinel `CLEAR` frame (`node_id = 0`, `power_delta_W = 0`, `priority_tier = ClearingMode`, `predicted_5s_W = measured_rocof_mHz_per_s`) gives the simulator a zero-timeout-lag synchronous ACK.
- Cross-platform `UdpSocket` wraps Winsock2 (`SO_RCVTIMEO` as `DWORD` ms, `WinsockSession` RAII) on Windows and POSIX sockets (`struct timeval`) on Linux.

## Physics & Mapping Assumptions

- **Simplified single-bus lumped inertia swing equation:** `df/dt = (f0 / (2H)) * ((P_supply - P_demand) / P_base - D * (f - f0) / f0)` with `f0 = 50.0 Hz`, `H = 3.5 s`, `D = 1.0`, `P_base = 5 MW`, `dt = 20 ms`, `T = 10 s` (500 ticks).
- **Actuator delay:** Every received `CLEAR` command enters a 2-tick (**40 ms**) FIFO delay queue before physically ramping BESS discharge or shedding Tier-3 EV/HVAC loads.
- **Order-book mapping:** Node `0` sends `predicted_5s_W = S_expected - R_book`, which cancels `R_book` inside `ClearingEngine`'s `predicted_net_W = (R_book - L_active) + predicted_5s_W` formula so a `1,750 kW` physical generation loss maps to an exact `1,750 kW` balance command (`1,000 kW` BESS + `750 kW` Tier-3 shed).
- **Legacy Twin:** 4-stage blind UFLS relays (`49.4 / 49.2 / 49.0 / 48.8 Hz`, `6%/6%/6%/7%`, ~`160 ms` lag) plus cascading blackout collapse below `48.2 Hz` for `> 300 ms`.

## 6-Question Judge Summary

1. **Does Python share any memory with C++?** No. All telemetry, bids, asks, faults, attacks, and clearing commands travel strictly as 48-byte Big-Endian UDP datagrams verified with HMAC-SHA256 on both ends.
2. **Why use an end-of-tick sentinel frame?** Eliminates UDP receive timeout stalls when zero `CLEAR` commands are emitted while keeping every ACK cryptographically authenticated inside the exact same 48-byte wire format.
3. **What happens during a cloud outage?** The daemon binds strictly to `127.0.0.1` loopback with zero external dependencies, continuing autonomous clearing at sub-millisecond cadence.
4. **How does the simulation prove cyber resilience live?** At `t = 4.0 s` in `shock_35`, a mutated Hospital shed packet (`AUTH_TAG_MISMATCH`) and an exact replay of an earlier EV frame (`REPLAY_DETECTED`) are injected over UDP; both are rejected and hash-chained into `AuditLedger`.
5. **What if the ML forecast is poisoned?** In `ml_bypass`, a corrupted `+100 kW` surplus forecast hides a `25%` (`1,250 kW`) loss; once frequency drops below `49.90 Hz` with `RoCoF <= -150 mHz/s`, the C++ safety interlock overrides into `DROOP_FALLBACK` (`mode = 2`) deterministically. After 5 sustained `DROOP_FALLBACK` ticks (`100 ms`), the simulator watchdog quarantines the poisoned forecast to prevent over-shedding, and the swing model includes over-frequency BESS watt-frequency foldback above `50.02 Hz`.
6. **How is the swing-equation model bounded?** It is explicitly a simplified single-bus lumped-inertia model (not a multi-bus AC optimal power flow solver), designed to benchmark real-time clearing stability, tier protection, and cyber-physical control latency.
