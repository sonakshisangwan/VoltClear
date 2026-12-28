# VoltClear

**Offline-First Autonomous Microgrid Load Re-Balancer (`VoltClear-v1` Protocol)**

VoltClear is a sub-millisecond local substation clearing protocol written in C++17 (zero external dependencies) with a 500-node Python swing-equation physics testbed. It replaces blunt, cloud-dependent Under-Frequency Load Shedding (UFLS) with deterministic, priority-tiered local balancing over UDP—preventing cascading blackouts when internet backhaul fails and human operators cannot react in time.

Built for **CodeBuild 2.0 (Open Innovation)**.

---

## The Problem

India's power grid operates around a nominal **50.00 Hz** (CERC IEGC 2023 normal band: **49.90–50.05 Hz**). In solar-heavy, low-inertia microgrids, a sudden generation trip or transformer fault can drive frequency below the **49.4 Hz** Stage-1 UFLS trip threshold in under a second:

- **Cloud SCADA & Human Dispatch:** React in 2–10 seconds and fail completely during storm or telecom outages.
- **Legacy UFLS Relays:** Cut entire distribution feeders blindly across fixed thresholds (49.4 / 49.2 / 49.0 / 48.8 Hz), disconnecting hospitals and emergency telecom alongside deferrable EV chargers and HVAC loads.

## How VoltClear Works

VoltClear runs as an autonomous C++17 daemon directly on the local substation LAN:

1. **48-Byte Binary Wire Protocol (`VoltFrame`):** Fixed-width Big-Endian wire format fitting inside a single 64-byte CPU cache line. Uses integer millihertz (`freq_mHz`) and signed Watts (`int32_t`) to eliminate floating-point drift and JSON parsing jitter. Verified byte-for-byte across C++17 and Python (`>BBHQIiiII16s`).
2. **Authenticate-Before-State Security Gate:** Every packet carries a truncated 128-bit HMAC-SHA256 `auth_tag` verified in constant time, followed by a per-node **64-bit sliding replay window** (`ReplayGuard`). Spoofed and replayed packets are dropped before modifying book state.
3. **Priority-Tiered Clearing Core (C++17):** Deterministic price-time order book (`std::map` + FIFO `std::list` + $O(1)$ `node_index_`) enforcing strict clearing order:
   - Dispatch Battery Energy Storage (BESS) reserves (`ASK`) first.
   - Curtail **Tier 3 (Deferrable: EV/HVAC)** -> **Tier 2 (Commercial/Residential)** -> **Tier 1 (Essential: Telecom/Water)**.
   - **Tier 0 (Life-Safety: Hospitals/ICUs)** is hard-locked and structurally unreachable by auto-shed logic.
4. **Deterministic RoCoF Safety Interlock:** Continuously checks measured Rate of Change of Frequency ($df/dt$) against the 5-second forecast. If live frequency falls faster than `-0.150 Hz/s` below `49.90 Hz` (or crosses `49.50 Hz`), the engine bypasses potentially corrupted ML forecasts and enforces linear droop control ($\Delta P = -K \cdot \Delta f$).
5. **Tamper-Evident Black-Box Audit Ledger:** Every dispatch, shed, droop fallback, and blocked attack is sealed into a local SHA-256 hash chain (`AuditLedger`) for post-outage utility reconciliation.

---

## `VoltClear-v1` Wire Format (48 Bytes, Big-Endian)

| Offset | Size | Field | Type | Description |
| :--- | :--- | :--- | :--- | :--- |
| `0` | 1 B | `version_flags` | `uint8_t` | Upper 4 bits: Version (`1`); Lower 4 bits: FrameType (`1=TELEMETRY, 2=BID, 3=ASK, 4=CLEAR, 5=FAULT`) |
| `1` | 1 B | `priority_tier` | `uint8_t` | `0=LIFE_SAFETY`, `1=ESSENTIAL`, `2=COMMERCIAL_RESIDENTIAL`, `3=DEFERRABLE` |
| `2..3` | 2 B | `node_id` | `uint16_t` | Local asset identifier (`0..65535`; `0` reserved for bus sync heartbeat) |
| `4..11` | 8 B | `timestamp_us` | `uint64_t` | Monotonic microsecond timestamp |
| `12..15` | 4 B | `freq_mHz` | `uint32_t` | Bus frequency in millihertz (e.g., `49850` = 49.850 Hz) |
| `16..19` | 4 B | `power_delta_W` | `int32_t` | Signed power in Watts (`+` supply/reserve, `-` load draw) |
| `20..23` | 4 B | `predicted_5s_W` | `int32_t` | 5-second lookahead power ramp forecast in Watts |
| `24..27` | 4 B | `price_tick` | `uint32_t` | Integer priority/tariff tick (no floating-point matching) |
| `28..31` | 4 B | `seq_nonce` | `uint32_t` | Per-node monotonic sequence counter for 64-bit replay window |
| `32..47` | 16 B | `auth_tag` | `uint8_t[16]` | Truncated 128-bit HMAC-SHA256 over bytes `0..31` |

---

## Verified Performance Benchmarks

Measured on a single CPU core (`g++ -std=c++17 -O3`) across **100,000 events** on a 500-node microgrid book (`benchmarks/clearing_benchmark.csv`):

| Pipeline Mode | Total Time (100k) | Throughput | Mean | p50 | p95 | p99 | p99.9 |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| **Pure C++17 Clearing Core** (Upsert + Evaluate/Clear) | 27.96 ms | **3,576,730 events/s** | 0.223 µs | 0.200 µs | 0.400 µs | **0.700 µs** | 1.500 µs |
| **Full Verified Wire Pipeline** (HMAC + Replay + Deserialize + Clear + SHA-256 Audit) | 212.33 ms | **470,955 frames/s** | 2.069 µs | 1.800 µs | 3.300 µs | **4.900 µs** | 17.900 µs |

![Latency Percentiles](benchmarks/fig3_latency_percentiles.png)

---

## 500-Node Twin-Grid Simulation Results (Live UDP Loopback)

Evaluated over live local UDP (`127.0.0.1:9100`, `~122 µs` steady-state RTT) on a 5 MW urban microgrid (1 Tier-0 Hospital, 5 Tier-1 Essential hubs, 200 Tier-2 Commercial/Residential blocks, 214 Tier-3 EV/HVAC loads, 80 Solar/BESS supply nodes) using discrete swing-equation physics (`dt = 20 ms`, `H = 3.5 s`) and a realistic **40 ms physical actuator delay**.

### Scenario 1: 35% Generation Loss (`-1,750 kW`) + Cloud Outage + Live Cyber Attack

At `t = 2.0 s`, 35% of online solar generation trips while internet backhaul is severed. At `t = 4.0 s`, a spoofed Tier-0 Hospital shed frame and a replayed valid packet are injected over UDP.

| Metric | Legacy Reactive Grid (4-Stage UFLS) | VoltClear Autonomous Grid |
| :--- | :---: | :---: |
| **Final Bus Frequency** | `45.000 Hz` (Cascading Blackout) | **`49.968 Hz`** (IEGC Normal Band) |
| **Tier-0 Hospital Served** | `0 / 450 kW` (`0%`) | **`450 / 450 kW` (`100%`)** |
| **Tier-1 & Tier-2 Served** | `0 / 2,550 kW` (`0%`) | **`2,550 / 2,550 kW` (`100%`)** |
| **Balancing Action** | Blind 4-stage feeder collapse | `1,000 kW` BESS + `750 kW` Tier-3 EV/HVAC shed |
| **Spoof & Replay Attacks** | Unprotected | **100% Blocked & Hash-Logged** |

![Frequency Comparison](benchmarks/fig1_frequency_comparison.png)
![Tier Power Allocation](benchmarks/fig2_tier_allocation.png)

### Scenario 2: Poisoned ML Forecast Bypass (`-1,250 kW` Trip + False `+100 kW` Surplus)

When corrupted forecasts claim a `+100 kW` surplus during an active `-1,250 kW` generation drop, the Legacy grid sheds 25% of hospital load (`337.5 / 450 kW`, `49.532 Hz`). VoltClear's deterministic RoCoF interlock detects the physics mismatch, overrides ML with `DROOP_FALLBACK`, dispatches `1,000 kW` BESS + `379.8 kW` Tier-3 curtailment, and stabilizes at **`50.045 Hz`** with **100% Tier-0 uptime**.

![RoCoF Deterministic Fallback](benchmarks/fig4_rocof_fallback.png)

---

## Repository Structure

```text
voltclear/
├── core/
│   ├── include/          # volt_frame.hpp, sha256.hpp, frame_security.hpp, audit_ledger.hpp, clearing_engine.hpp, udp_transport.hpp
│   ├── src/              # C++17 implementations, voltclear_daemon.cpp, benchmark_clearing.cpp, CLI demos
│   └── tests/            # Self-contained unit test suites (test_volt_frame, test_security, test_clearing)
├── sim/
│   ├── volt_wire.py      # Byte-for-byte Python 48-byte VoltFrame encoder/decoder
│   ├── run_simulation.py # 500-node twin-grid swing-equation physics simulator over live UDP
│   └── plot_results.py   # 300-DPI Matplotlib chart generator
├── benchmarks/           # Clearing benchmark CSV, simulation traces, and generated figures
└── docs/                 # Module technical specifications and engineering notes
