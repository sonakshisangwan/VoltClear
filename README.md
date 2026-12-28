<div align="center">

<img src="assets/banner.svg?v=2" alt="VoltClear — Offline-First Autonomous Microgrid Load Re-Balancer" width="100%"/>

<br/>

![C++17](https://img.shields.io/badge/C%2B%2B17-Zero%20External%20Libs-FADADD?style=flat-square&labelColor=FFF0F5)
![Protocol](https://img.shields.io/badge/VoltFrame-48%20Bytes%20Big--Endian-F8C8DC?style=flat-square&labelColor=FFF0F5)
![Latency](https://img.shields.io/badge/Full%20Pipeline%20p99-4.90%20%C2%B5s-FFC2D4?style=flat-square&labelColor=FFF0F5)
![Security](https://img.shields.io/badge/Auth-128--bit%20HMAC%20%2B%20ReplayGuard-FFE4EC?style=flat-square&labelColor=FFF0F5)
![Testbed](https://img.shields.io/badge/Simulator-500--Node%20Live%20UDP-FADADD?style=flat-square&labelColor=FFF0F5)

<p>
  <a href="#architecture">Architecture</a> &nbsp;·&nbsp;
  <a href="#verified-benchmarks">Benchmarks</a> &nbsp;·&nbsp;
  <a href="#500-node-twin-grid-simulation">Simulation Proof</a> &nbsp;·&nbsp;
  <a href="#voltclear-v1-wire-protocol">Wire Protocol</a> &nbsp;·&nbsp;
  <a href="#build--run">Build &amp; Run</a>
</p>

</div>

---

### At a Glance

<table>
  <tr>
    <td align="center" width="25%">
      <strong>3.58M / sec</strong><br/>
      <sub>Pure C++17 Clearing Core<br/>(0.20 µs p50 · 0.70 µs p99)</sub>
    </td>
    <td align="center" width="25%">
      <strong>4.90 µs p99</strong><br/>
      <sub>Full Verified Wire Pipeline<br/>(471K frames/s w/ HMAC + SHA-256)</sub>
    </td>
    <td align="center" width="25%">
      <strong>49.968 Hz</strong><br/>
      <sub>Held Under 35% Supply Shock<br/>(Legacy UFLS: 45.00 Hz Blackout)</sub>
    </td>
    <td align="center" width="25%">
      <strong>100% Uptime</strong><br/>
      <sub>Tier-0 Hospitals Hard-Locked<br/>(Even Under Poisoned ML &amp; Attacks)</sub>
    </td>
  </tr>
</table>

---

### Overview

Power grids regulated under CERC IEGC 2023 operate inside a tight **49.90–50.05 Hz** band around **50.00 Hz** nominal. In low-inertia, solar-heavy microgrids, a sudden generation drop pushes bus frequency below **49.4 Hz in under 1 second**—far faster than cloud SCADA polling (**2–10 s**) or manual dispatch can respond, and external links fail altogether during storms or telecom outages.

Legacy Under-Frequency Load Shedding (UFLS) relays act locally, but blindly trip entire feeders across fixed stages (`49.4 / 49.2 / 49.0 / 48.8 Hz`), disconnecting hospitals alongside EV chargers and air conditioners.

**VoltClear** runs autonomous load balancing directly on the local substation LAN as a zero-dependency C++17 daemon over UDP. Batteries discharge first, deferrable Tier-3 EV/HVAC loads curtail next, and Tier-0 life-safety assets stay structurally unreachable by automatic shedding logic.

---

### Architecture

<p align="center">
  <img src="assets/arch.png" alt="VoltClear 4-Layer System Architecture" width="100%"/>
</p>

| Layer | Component | Responsibility |
| :--- | :--- | :--- |
| **1. Edge Assets** | 500 Microgrid Nodes | Solar, BESS (`ASK`), EV/HVAC/Commercial (`BID`), Hospitals (`Tier-0`), and bus sync heartbeat (`node_id = 0`) emit signed 48-byte UDP datagrams. |
| **2. Security Gate** | `frame_security` + `sha256` | Constant-time 128-bit HMAC-SHA256 verification and per-node 64-bit sliding `ReplayGuard` run **before** modifying order-book state. |
| **3. Clearing Core** | `ClearingEngine` + RoCoF | Integer-tick priority order book (`BESS → Tier 3 → Tier 2 → Tier 1`, Tier-0 hard-locked) with a deterministic RoCoF droop interlock (`df/dt <= -0.15 Hz/s`) that overrides faulty ML forecasts. |
| **4. Actuation &amp; Audit** | `voltclear_daemon` + `AuditLedger` | Emits signed 48-byte `CLEAR` frames over local UDP (`~122 µs` loopback RTT) and seals every dispatch, shed, fallback, and blocked attack into a tamper-evident SHA-256 hash chain. |

---

### Verified Benchmarks

Measured on a single consumer CPU core (`g++ -std=c++17 -O3 -Wall -Wextra -Wpedantic -Werror`) across **100,000 events** on a populated 500-node microgrid book (`benchmarks/clearing_benchmark.csv`):

| Pipeline Mode | Total (100k) | Throughput | Mean | p50 | p95 | p99 | p99.9 |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| **Pure C++17 Clearing Core** (Upsert + Evaluate/Clear) | 27.96 ms | **3,576,730 / s** | 0.223 µs | 0.200 µs | 0.400 µs | **0.700 µs** | 1.500 µs |
| **Full Verified Wire Pipeline** (HMAC + Replay + Clear + SHA-256) | 212.33 ms | **470,955 / s** | 2.069 µs | 1.800 µs | 3.300 µs | **4.900 µs** | 17.900 µs |

<p align="center">
  <img src="benchmarks/fig3_latency_percentiles.png" alt="C++17 Clearing Latency Percentiles vs Grid Collapse Window" width="84%"/>
</p>

---

### 500-Node Twin-Grid Simulation

Evaluated over live local UDP (`127.0.0.1:9100`) on a **5 MW urban microgrid** (1 Tier-0 Hospital `450 kW`, 5 Tier-1 Essential hubs `450 kW`, 200 Tier-2 Commercial/Residential `2,100 kW`, 214 Tier-3 EV/HVAC `2,000 kW`, 80 Solar/BESS supply nodes) using discrete swing-equation physics (`dt = 20 ms`, `H = 3.5 s`) and a **40 ms physical actuator delay**.

#### Scenario 1 — 35% Supply Shock (`-1,750 kW`) + Internet Outage + Live Cyber Attack

At `t = 2.0 s`, 35% of online generation trips alongside a full cloud outage. At `t = 4.0 s`, a tampered Tier-0 Hospital shed packet and an exact replay of a previously valid frame are injected over UDP.

| Metric | Legacy Reactive Grid (4-Stage UFLS) | VoltClear Autonomous Grid |
| :--- | :---: | :---: |
| **Final Bus Frequency** | `45.000 Hz` (Cascading Blackout) | **`49.968 Hz`** (IEGC Normal Band) |
| **Tier-0 Hospital Served** | `0 / 450 kW` (`0%`) | **`450 / 450 kW` (`100%`)** |
| **Tier-1 &amp; Tier-2 Served** | `0 / 2,550 kW` (`0%`) | **`2,550 / 2,550 kW` (`100%`)** |
| **Balancing Action** | Blind 4-stage feeder collapse | `1,000 kW` BESS + `750 kW` Tier-3 shed |
| **Spoof &amp; Replay Attacks** | Unprotected | **100% Blocked &amp; SHA-256 Logged** |

<table>
  <tr>
    <td width="50%">
      <img src="benchmarks/fig1_frequency_comparison.png" alt="Frequency Stability: Legacy UFLS vs VoltClear" width="100%"/>
    </td>
    <td width="50%">
      <img src="benchmarks/fig2_tier_allocation.png" alt="Tier-Wise Power Allocation Under 35% Shock" width="100%"/>
    </td>
  </tr>
</table>

#### Scenario 2 — Poisoned ML Forecast Bypass (`-1,250 kW` Trip + False `+100 kW` Surplus)

When corrupted forecasts report a `+100 kW` surplus during an active `-1,250 kW` generation loss, the legacy grid sheds 25% of hospital load (`337.5 / 450 kW`, `49.532 Hz`). VoltClear's deterministic RoCoF interlock overrides ML via `DROOP_FALLBACK`, dispatches `1,000 kW` BESS + `379.8 kW` Tier-3 curtailment, and stabilizes at **`50.045 Hz`** with **100% Tier-0 uptime**.

<p align="center">
  <img src="benchmarks/fig4_rocof_fallback.png" alt="Deterministic RoCoF Interlock Bypassing Poisoned ML Forecast" width="84%"/>
</p>

---

### `VoltClear-v1` Wire Protocol

Fixed **48-byte Big-Endian** frame fitting inside a single 64-byte CPU cache line with zero heap allocation, explicit bit-shift serialization (no `memcpy` padding or endianness UB), integer millihertz (`freq_mHz`), and byte-for-byte parity between C++17 and Python (`>BBHQIiiII16s`).

<p align="center">
  <img src="assets/wire.png" alt="VoltFrame 48-Byte Wire Format" width="100%"/>
</p>

<details>
<summary><strong>Inspect exact 48-byte wire layout (Bytes 0–47)</strong></summary>

<br/>

| Offset | Size | Field | Type | Description |
| :--- | :--- | :--- | :--- | :--- |
| `0` | 1 B | `version_flags` | `uint8_t` | High 4 bits: Version (`1`); Low 4 bits: FrameType (`1=TELEMETRY, 2=BID, 3=ASK, 4=CLEAR, 5=FAULT`) |
| `1` | 1 B | `priority_tier` | `uint8_t` | `0=LIFE_SAFETY`, `1=ESSENTIAL`, `2=COMMERCIAL_RESIDENTIAL`, `3=DEFERRABLE` |
| `2..3` | 2 B | `node_id` | `uint16_t` | Local asset ID (`0..65535`; `0` reserved for bus sync heartbeat) |
| `4..11` | 8 B | `timestamp_us` | `uint64_t` | Monotonic microsecond timestamp |
| `12..15` | 4 B | `freq_mHz` | `uint32_t` | Bus frequency in millihertz (e.g., `49850` = `49.850 Hz`) |
| `16..19` | 4 B | `power_delta_W` | `int32_t` | Signed power in Watts (`+` supply/reserve, `-` load draw) |
| `20..23` | 4 B | `predicted_5s_W` | `int32_t` | 5-second lookahead power ramp forecast in Watts |
| `24..27` | 4 B | `price_tick` | `uint32_t` | Integer priority/tariff tick (deterministic matching) |
| `28..31` | 4 B | `seq_nonce` | `uint32_t` | Per-node monotonic nonce for 64-bit sliding replay window |
| `32..47` | 16 B | `auth_tag` | `uint8_t[16]` | Truncated 128-bit HMAC-SHA256 over bytes `0..31` |

</details>

---

### Build & Run

<details>
<summary><strong>Repository Structure &amp; Build Commands (Windows MinGW/UCRT64 &amp; Linux)</strong></summary>

```text
voltclear/
├── assets/               # Banner, architecture, and wire-format diagrams
├── core/
│   ├── include/          # volt_frame, sha256, frame_security, audit_ledger, clearing_engine, udp_transport
│   ├── src/              # C++17 implementations, voltclear_daemon, benchmark_clearing, demos
│   └── tests/            # Self-contained unit tests (test_volt_frame, test_security, test_clearing)
├── sim/
│   ├── volt_wire.py      # Byte-for-byte Python 48-byte VoltFrame codec
│   ├── run_simulation.py # 500-node twin-grid swing-equation physics simulator over live UDP
│   └── plot_results.py   # 300-DPI Matplotlib chart generator
├── benchmarks/           # Clearing benchmark CSV, simulation traces, and generated figures
└── docs/                 # Module technical specifications
```

```powershell
# 1. Run Unit Tests
g++ -std=c++17 -O3 -Wall -Wextra -Wpedantic -Werror -Icore/include core/src/volt_frame.cpp core/tests/test_volt_frame.cpp -o test_volt_frame.exe
.\test_volt_frame.exe

g++ -std=c++17 -O3 -Wall -Wextra -Wpedantic -Werror -Icore/include core/src/volt_frame.cpp core/src/sha256.cpp core/src/frame_security.cpp core/src/audit_ledger.cpp core/tests/test_security.cpp -o test_security.exe
.\test_security.exe

g++ -std=c++17 -O3 -Wall -Wextra -Wpedantic -Werror -Icore/include core/src/volt_frame.cpp core/src/sha256.cpp core/src/frame_security.cpp core/src/audit_ledger.cpp core/src/clearing_engine.cpp core/tests/test_clearing.cpp -o test_clearing.exe
.\test_clearing.exe

# 2. Run 100,000-Event Latency Benchmark
g++ -std=c++17 -O3 -Wall -Wextra -Wpedantic -Werror -Icore/include core/src/volt_frame.cpp core/src/sha256.cpp core/src/frame_security.cpp core/src/audit_ledger.cpp core/src/clearing_engine.cpp core/src/benchmark_clearing.cpp -o benchmark_clearing.exe
.\benchmark_clearing.exe

# 3. Compile Live UDP Daemon & Run 500-Node Physics Simulation (omit -lws2_32 on Linux)
g++ -std=c++17 -O3 -Wall -Wextra -Wpedantic -Werror -Icore/include core/src/volt_frame.cpp core/src/sha256.cpp core/src/frame_security.cpp core/src/audit_ledger.cpp core/src/clearing_engine.cpp core/src/udp_transport.cpp core/src/voltclear_daemon.cpp -lws2_32 -o voltclear_daemon.exe

python sim/volt_wire.py
python sim/run_simulation.py --scenario all --daemon-exe ./voltclear_daemon.exe
python sim/plot_results.py
```

</details>

---

### Status & Engineering Boundaries

- [x] **Core Engine &amp; Testbed:** 48-byte `VoltFrame`, constant-time HMAC-SHA256 + 64-bit `ReplayGuard`, SHA-256 `AuditLedger`, C++17 Priority Clearing Core + RoCoF Interlock, 100k-event benchmark, live UDP daemon, and 500-node twin-grid simulator.
- [ ] **Local Control Room (In Progress):** Real-time split-screen Flask/WebSocket dashboard for offline fault injection, spoof/replay attack triggers, and live SHA-256 audit-chain inspection.
- **Scope &amp; Deployment Notes:** The current testbed models a lumped single-bus swing equation (constant inertia `H`, excluding multi-bus AC optimal power flow and voltage harmonics). Substation integration starts in Shadow Advisory Mode via Modbus TCP / IEEE 2030.5 edge gateways with scheduled session key rotation before 32-bit `seq_nonce` wraparound.
