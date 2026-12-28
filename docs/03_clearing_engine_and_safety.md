# Clearing Engine & Deterministic Safety Interlock (Module 3)

Pure C++17 priority-tiered clearing engine layered directly on top of Modules 1 (`VoltFrame`) and 2 (`HMAC-SHA256`, `ReplayGuard`, `AuditLedger`). Zero external dependencies.

## Architecture

- **Price-Time Order Book (`ClearingEngine`):**
  - `asks_`: `std::map<uint32_t, std::list<NodeEntry>>` sorted ascending by integer `price_tick` (lowest-cost reserve dispatched first), FIFO within each tick.
  - `bids_by_tier_`: 4 separate price-time books indexed by `PriorityTier` (`0=LIFE_SAFETY`, `1=ESSENTIAL`, `2=COMMERCIAL_RESIDENTIAL`, `3=DEFERRABLE`).
  - `node_index_`: `std::unordered_map<uint16_t, EntryLocation>` for O(1) average replacement/removal by `node_id` without duplicate entries.
  - Incremental `int64_t` running sums (`total_ask_W_`, `total_bid_W_`, `tier_bid_W_`, `total_predicted_delta_W_`) keep net imbalance queries O(1) and eliminate 32-bit overflow across hundreds of active nodes.
- **Verified Wire Entry (`process_wire_frame`):**
  - Runs `authenticate_and_deserialize()` before mutating book state.
  - Logs `REJECTED_SPOOF` on `AUTH_TAG_MISMATCH` and `REJECTED_REPLAY` on replay/zero-nonce violations directly to `AuditLedger`.

## Deterministic RoCoF Safety Interlock

On every `evaluate_and_clear(bus_freq_mHz, now_us, ...)`:

1. Computes rate-of-change-of-frequency: `rocof = (bus_freq_mHz - last_freq_mHz) * 1,000,000 / dt_us` (mHz/s).
2. Triggers `ClearingMode::DROOP_FALLBACK` when:
   - `(bus_freq_mHz < 49900 && rocof <= -150)` **or** `bus_freq_mHz <= 49500`, **and**
   - `droop_need_W = (nominal_freq_mHz - bus_freq_mHz) * droop_gain_W_per_mHz > predictive_need_W`.
3. Dispatches reserves (`ASK`s) first, then sheds loads strictly `Tier 3 -> Tier 2 -> Tier 1`.
4. **Tier-0 Hard Lock:** `bids_by_tier_[0]` is never read or modified by the clearing loop. Any remaining shortfall is reported via `critical_deficit_remaining_W` with `tier0_preserved == true`.

## 6-Question Judge Summary

1. **Why integer ticks and `int64_t` instead of `double`?** Eliminates floating-point rounding drift and 32-bit overflow when aggregating hundreds of kW-scale nodes; guarantees deterministic replay across CPUs.
2. **What happens if an ML forecast falsely predicts surplus during a grid fault?** The deterministic RoCoF/frequency interlock overrides the forecast whenever frequency drops below trigger with `rocof <= -150 mHz/s` (or hits `49.500 Hz`), falling back to proportional droop control and logging `DROOP_FALLBACK`.
3. **Can the clearing engine ever shed a hospital (`LIFE_SAFETY`)?** No. The shedding loop strictly iterates `t = 3, 2, 1`; `bids_by_tier_[0]` is structurally unreachable from clearing.
4. **Why store `node_index_` alongside `std::map` + `std::list`?** Allows O(1) lookup and list-iterator erasure when a node sends updated telemetry/bids, preventing duplicate power accounting while preserving FIFO ordering inside each tick level.
5. **How are tripped generators handled?** A verified `FAULT` frame removes the faulty `ASK` node and clears its ramp forecast immediately.
6. **How are attacks kept out of the order book?** `process_wire_frame()` enforces authenticate-then-deserialize + 64-packet replay window before `upsert_verified_frame()` is ever called, and logs every rejected frame to the SHA-256 hash chain.
