"""500-Node Twin-Grid Swing-Equation Physics Simulator driven by live C++17 voltclear_daemon."""

import argparse
from collections import deque
import csv
from pathlib import Path
import socket
import subprocess
import time

from volt_wire import (
    ClearingMode,
    FrameType,
    PriorityTier,
    VoltFrame,
    sign_and_pack,
    verify_and_unpack,
)

DEFAULT_KEY_HEX = "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f"

# Simplified single-bus lumped swing equation parameters (5 MW urban microgrid)
F0_HZ = 50.0
H_SEC = 3.5
D_PU = 1.0
P_BASE_W = 5_000_000.0
DT_SEC = 0.02
TOTAL_TICKS = 500  # 10.0 seconds
ACTUATOR_DELAY_TICKS = 2  # 40 ms physical actuator delay


def swing_step(f_hz: float, supply_W: float, demand_W: float, dt: float) -> float:
    delta_p_pu = (supply_W - demand_W) / P_BASE_W
    delta_f_pu = (f_hz - F0_HZ) / F0_HZ
    df_dt = (F0_HZ / (2.0 * H_SEC)) * (delta_p_pu - D_PU * delta_f_pu)
    return max(45.0, min(55.0, f_hz + df_dt * dt))


def build_topology():
    """Returns 500 nodes: 420 BID loads (5.0 MW) + 40 solar/feeder + 40 BESS (1.0 MW reserve)."""
    loads = {}
    # 1 Tier-0 Hospital (450 kW)
    loads[1] = (PriorityTier.LIFE_SAFETY, 450_000, 1000)

    # 5 Tier-1 Essential hubs (450 kW total = 90 kW each)
    for nid in range(2, 7):
        loads[nid] = (PriorityTier.ESSENTIAL, 90_000, 600 + nid)

    # 200 Tier-2 Commercial/Residential (2,100 kW total = 10,500 W each)
    for nid in range(7, 207):
        loads[nid] = (PriorityTier.COMMERCIAL_RESIDENTIAL, 10_500, 200 + (nid % 50))

    # 214 Tier-3 Deferrable EV/HVAC (2,000 kW total)
    base_t3 = 2_000_000 // 214
    rem_t3 = 2_000_000 - base_t3 * 214
    for idx, nid in enumerate(range(207, 421)):
        pw = base_t3 + (1 if idx < rem_t3 else 0)
        loads[nid] = (PriorityTier.DEFERRABLE, pw, 50 + (nid % 40))

    # 40 BESS reserve ASK units (1,000 kW total = 25 kW each, lowest price ticks)
    bess = {}
    for nid in range(461, 501):
        bess[nid] = (25_000, 10 + (nid - 461))

    # 40 Solar/Feeder nodes (node_id 421..460, nominal 5,000 kW total = 125 kW each)
    solar_ids = list(range(421, 461))

    assert sum(v[1] for v in loads.values()) == 5_000_000
    assert sum(v[0] for v in bess.values()) == 1_000_000
    return loads, bess, solar_ids


class LegacyGrid:
    """Reactive grid with 4-stage blind UFLS relays (150 ms breaker lag) + collapse threshold."""

    def __init__(self, initial_loads):
        self.tier_nominal = {
            0: sum(p for t, p, _ in initial_loads.values() if t == PriorityTier.LIFE_SAFETY),
            1: sum(p for t, p, _ in initial_loads.values() if t == PriorityTier.ESSENTIAL),
            2: sum(p for t, p, _ in initial_loads.values() if t == PriorityTier.COMMERCIAL_RESIDENTIAL),
            3: sum(p for t, p, _ in initial_loads.values() if t == PriorityTier.DEFERRABLE),
        }
        self.total_nominal = sum(self.tier_nominal.values())
        self.f_hz = F0_HZ
        self.shed_fraction = 0.0
        self.stages = [
            (49.4, 0.06, False, None),
            (49.2, 0.06, False, None),
            (49.0, 0.06, False, None),
            (48.8, 0.07, False, None),
        ]
        self.relay_delay_ticks = 8  # ~160 ms
        self.under_collapse_ticks = 0
        self.collapsed = False

    def step(self, tick: int, solar_online_W: float):
        if self.collapsed:
            self.f_hz = max(45.0, self.f_hz - 0.15)
            return self.f_hz, 0.0, {0: 0.0, 1: 0.0, 2: 0.0, 3: 0.0}

        for idx, (thresh, frac, armed, fire_tick) in enumerate(self.stages):
            if not armed and self.f_hz <= thresh:
                self.stages[idx] = (thresh, frac, True, tick + self.relay_delay_ticks)
            elif armed and fire_tick is not None and tick >= fire_tick:
                self.shed_fraction = min(0.25, self.shed_fraction + frac)
                self.stages[idx] = (thresh, frac, True, None)

        served_frac = 1.0 - self.shed_fraction
        demand_W = self.total_nominal * served_frac
        self.f_hz = swing_step(self.f_hz, solar_online_W, demand_W, DT_SEC)

        if self.f_hz < 48.2:
            self.under_collapse_ticks += 1
            if self.under_collapse_ticks > 15:  # > 300 ms
                self.collapsed = True
        else:
            self.under_collapse_ticks = 0

        served_by_tier = {t: self.tier_nominal[t] * served_frac for t in range(4)}
        return self.f_hz, demand_W, served_by_tier


def spawn_daemon(daemon_exe: str, port: int, key_hex: str, max_ticks: int):
    proc = subprocess.Popen(
        [
            daemon_exe,
            "--port",
            str(port),
            "--key-hex",
            key_hex,
            "--max-ticks",
            str(max_ticks),
        ],
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
    )
    assert proc.stdout is not None
    deadline = time.time() + 5.0
    while time.time() < deadline:
        line = proc.stdout.readline()
        if not line:
            break
        if "listening on" in line.lower():
            return proc
    proc.terminate()
    raise RuntimeError("Timed out waiting for voltclear_daemon ready banner")


def run_scenario(
    scenario_name: str,
    host: str,
    port: int,
    key_hex: str,
    daemon_exe: str | None,
    out_csv: Path,
):
    key_bytes = bytes.fromhex(key_hex)
    daemon_proc = None
    if daemon_exe:
        daemon_proc = spawn_daemon(daemon_exe, port, key_hex, TOTAL_TICKS)

    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.settimeout(2.0)
    dest = (host, port)

    loads, bess, solar_ids = build_topology()
    legacy = LegacyGrid(loads)

    tier_nominal = {
        0: sum(p for t, p, _ in loads.values() if t == PriorityTier.LIFE_SAFETY),
        1: sum(p for t, p, _ in loads.values() if t == PriorityTier.ESSENTIAL),
        2: sum(p for t, p, _ in loads.values() if t == PriorityTier.COMMERCIAL_RESIDENTIAL),
        3: sum(p for t, p, _ in loads.values() if t == PriorityTier.DEFERRABLE),
    }

    vc_tier_served = dict(tier_nominal)
    vc_bess_dispatched = 0
    vc_bess_book = sum(v[0] for v in bess.values())
    vc_f_hz = F0_HZ

    # Actuator delay queue: (apply_tick, kind, tier, delta_W)
    actuator_q = deque()
    pending_bess_W = 0
    pending_shed_W = 0

    seq_map: dict[int, int] = {}

    def next_seq(nid: int) -> int:
        seq_map[nid] = seq_map.get(nid, 0) + 1
        return seq_map[nid]

    def send_frame(frame: VoltFrame) -> bytes:
        raw = sign_and_pack(frame, key_bytes)
        sock.sendto(raw, dest)
        return raw

    # Register all 420 BID loads and 40 BESS ASK reserves at t = 0
    replay_candidate_wire = None
    sent_count = 0
    for nid, (tier, power_W, tick_price) in loads.items():
        vf = VoltFrame(
            frame_type=FrameType.BID,
            priority_tier=tier,
            node_id=nid,
            timestamp_us=1_000_000,
            freq_mHz=50000,
            power_delta_W=-power_W,
            predicted_5s_W=0,
            price_tick=tick_price,
            seq_nonce=next_seq(nid),
        )
        raw = send_frame(vf)
        if nid == 207:
            replay_candidate_wire = raw
        sent_count += 1
        if sent_count % 64 == 0:
            time.sleep(0.0005)

    for nid, (power_W, tick_price) in bess.items():
        vf = VoltFrame(
            frame_type=FrameType.ASK,
            priority_tier=PriorityTier.COMMERCIAL_RESIDENTIAL,
            node_id=nid,
            timestamp_us=1_000_000,
            freq_mHz=50000,
            power_delta_W=power_W,
            predicted_5s_W=0,
            price_tick=tick_price,
            seq_nonce=next_seq(nid),
        )
        send_frame(vf)
        sent_count += 1
        if sent_count % 64 == 0:
            time.sleep(0.0005)

    time.sleep(0.005)

    # Fault configuration
    if scenario_name == "shock_35":
        solar_drop_W = 1_750_000  # 35% of 5 MW
        fault_solar_count = 14
        poison_ml = False
        inject_attack = True
    elif scenario_name == "ml_bypass":
        solar_drop_W = 1_250_000  # 25% of 5 MW
        fault_solar_count = 10
        poison_ml = True
        inject_attack = False
    else:
        raise ValueError(f"Unknown scenario: {scenario_name}")

    rows = []
    rtt_samples_us = []
    droop_ticks = 0
    fault_injected = False
    attack_injected = False
    ml_quarantined = False
    legacy_nadir = 50.0
    vc_nadir = 50.0

    for tick in range(TOTAL_TICKS):
        t_sec = tick * DT_SEC
        ts_us = 1_000_000 + tick * int(DT_SEC * 1_000_000)

        # 1. Apply any matured 40 ms actuator commands
        while actuator_q and actuator_q[0][0] <= tick:
            _, kind, tier_int, delta_W = actuator_q.popleft()
            if kind == "bess":
                pending_bess_W -= delta_W
                vc_bess_dispatched += delta_W
            elif kind == "shed":
                pending_shed_W -= delta_W
                vc_tier_served[tier_int] = max(0, vc_tier_served[tier_int] - delta_W)

        # 2. Fault injection at t = 2.0 s
        if t_sec >= 2.0 and not fault_injected:
            fault_injected = True
            for nid in solar_ids[:fault_solar_count]:
                vf = VoltFrame(
                    frame_type=FrameType.FAULT,
                    priority_tier=PriorityTier.COMMERCIAL_RESIDENTIAL,
                    node_id=nid,
                    timestamp_us=ts_us,
                    freq_mHz=max(40000, min(60000, int(round(vc_f_hz * 1000.0)))),
                    power_delta_W=0,
                    predicted_5s_W=0,
                    price_tick=0,
                    seq_nonce=next_seq(nid),
                )
                send_frame(vf)

        solar_online_W = P_BASE_W - (solar_drop_W if fault_injected else 0.0)

        # 3. Cyber-attack injection at t = 4.0 s (shock_35 only)
        if inject_attack and t_sec >= 4.0 and not attack_injected:
            attack_injected = True
            # Spoofed Tier-0 Hospital shed frame (valid frame mutated byte 1 -> AUTH_TAG_MISMATCH)
            legit_hosp = VoltFrame(
                frame_type=FrameType.BID,
                priority_tier=PriorityTier.DEFERRABLE,
                node_id=1,
                timestamp_us=ts_us,
                freq_mHz=max(40000, min(60000, int(round(vc_f_hz * 1000.0)))),
                power_delta_W=-450_000,
                predicted_5s_W=0,
                price_tick=1,
                seq_nonce=next_seq(1),
            )
            spoof_raw = bytearray(sign_and_pack(legit_hosp, key_bytes))
            spoof_raw[1] = int(PriorityTier.LIFE_SAFETY)
            sock.sendto(bytes(spoof_raw), dest)
            # Exact replay of earlier valid EV charger frame (node 207)
            if replay_candidate_wire is not None:
                sock.sendto(replay_candidate_wire, dest)
            time.sleep(0.002)

        # 4. Build node 0 bus sync heartbeat
        vc_freq_mHz = max(40000, min(60000, int(round(vc_f_hz * 1000.0))))
        expected_supply_W = solar_online_W + vc_bess_dispatched + pending_bess_W
        expected_demand_W = sum(vc_tier_served.values()) - pending_shed_W

        if poison_ml and fault_injected and not ml_quarantined:
            # Corrupted ML forecast falsely claims +100 kW surplus despite actual deficit!
            current_net_book_W = vc_bess_book - expected_demand_W
            pred_5s_W = int(round((100_000.0) - current_net_book_W))
        else:
            # Exact forecast: (S_expected - R_book) cancels R_book in ClearingEngine
            pred_5s_W = int(round(expected_supply_W - vc_bess_book))

        heartbeat = VoltFrame(
            frame_type=FrameType.TELEMETRY,
            priority_tier=PriorityTier.LIFE_SAFETY,
            node_id=0,
            timestamp_us=ts_us,
            freq_mHz=vc_freq_mHz,
            power_delta_W=0,
            predicted_5s_W=pred_5s_W,
            price_tick=0,
            seq_nonce=next_seq(0),
        )

        rtt_t0 = time.perf_counter_ns()
        send_frame(heartbeat)

        # Receive CLEAR / FAULT commands until authenticated sentinel (node_id == 0, CLEAR)
        mode = ClearingMode.BALANCED
        measured_rocof = 0
        while True:
            raw_resp, _ = sock.recvfrom(128)
            resp = verify_and_unpack(raw_resp, key_bytes)
            if resp.frame_type == FrameType.CLEAR and resp.node_id == 0:
                mode = ClearingMode(int(resp.priority_tier))
                measured_rocof = resp.predicted_5s_W
                break
            if resp.frame_type == FrameType.CLEAR and resp.node_id > 0:
                if resp.node_id in bess:
                    vc_bess_book = max(0, vc_bess_book - resp.power_delta_W)
                    pending_bess_W += resp.power_delta_W
                    actuator_q.append((tick + ACTUATOR_DELAY_TICKS, "bess", int(resp.priority_tier), resp.power_delta_W))
                elif resp.node_id in loads:
                    pending_shed_W += resp.power_delta_W
                    actuator_q.append((tick + ACTUATOR_DELAY_TICKS, "shed", int(resp.priority_tier), resp.power_delta_W))

        rtt_t1 = time.perf_counter_ns()
        rtt_samples_us.append((rtt_t1 - rtt_t0) / 1000.0)
        if mode == ClearingMode.DROOP_FALLBACK:
            droop_ticks += 1
            # Protection watchdog: after 5 sustained DROOP_FALLBACK ticks (100 ms),
            # quarantine the poisoned ML forecast so deterministic balance takes over.
            if poison_ml and droop_ticks >= 5:
                ml_quarantined = True

        # 5. Step Twin Grid physics (with standard over-frequency BESS watt-freq foldback)
        bess_foldback_W = max(0.0, (vc_f_hz - 50.02) * 5_000_000.0)
        bess_physical_W = max(0.0, vc_bess_dispatched - bess_foldback_W)
        vc_supply_W = solar_online_W + bess_physical_W
        vc_demand_W = sum(vc_tier_served.values())
        vc_f_hz = swing_step(vc_f_hz, vc_supply_W, vc_demand_W, DT_SEC)
        leg_f_hz, leg_demand_W, leg_served = legacy.step(tick, solar_online_W)

        legacy_nadir = min(legacy_nadir, leg_f_hz)
        vc_nadir = min(vc_nadir, vc_f_hz)

        rows.append({
            "time_s": f"{t_sec:.2f}",
            "legacy_freq_Hz": f"{leg_f_hz:.4f}",
            "voltclear_freq_Hz": f"{vc_f_hz:.4f}",
            "clearing_mode": int(mode),
            "rocof_mHz_per_s": measured_rocof,
            "vc_bess_dispatched_kW": f"{vc_bess_dispatched / 1000.0:.2f}",
            "vc_tier0_kW": f"{vc_tier_served[0] / 1000.0:.2f}",
            "vc_tier1_kW": f"{vc_tier_served[1] / 1000.0:.2f}",
            "vc_tier2_kW": f"{vc_tier_served[2] / 1000.0:.2f}",
            "vc_tier3_kW": f"{vc_tier_served[3] / 1000.0:.2f}",
            "vc_tier3_shed_kW": f"{(tier_nominal[3] - vc_tier_served[3]) / 1000.0:.2f}",
            "leg_tier0_kW": f"{leg_served[0] / 1000.0:.2f}",
            "leg_tier1_kW": f"{leg_served[1] / 1000.0:.2f}",
            "leg_tier2_kW": f"{leg_served[2] / 1000.0:.2f}",
            "leg_tier3_kW": f"{leg_served[3] / 1000.0:.2f}",
            "vc_demand_kW": f"{vc_demand_W / 1000.0:.2f}",
            "leg_demand_kW": f"{leg_demand_W / 1000.0:.2f}",
            "solar_online_kW": f"{solar_online_W / 1000.0:.2f}",
            "attack_marker": 1 if (inject_attack and abs(t_sec - 4.0) < 1e-6) else 0,
            "udp_rtt_us": f"{rtt_samples_us[-1]:.1f}",
        })

    sock.close()

    out_csv.parent.mkdir(parents=True, exist_ok=True)
    with out_csv.open("w", newline="", encoding="utf-8") as fh:
        writer = csv.DictWriter(fh, fieldnames=list(rows[0].keys()))
        writer.writeheader()
        writer.writerows(rows)

    daemon_report = ""
    if daemon_proc is not None:
        assert daemon_proc.stdout is not None
        daemon_report = daemon_proc.stdout.read()
        daemon_proc.wait(timeout=5.0)

    tier0_uptime_vc = 100.0 * vc_tier_served[0] / tier_nominal[0]
    tier0_uptime_leg = 100.0 * (0.0 if legacy.collapsed else (1.0 - legacy.shed_fraction))
    t3_shed_kw = (tier_nominal[3] - vc_tier_served[3]) / 1000.0
    bess_kw = vc_bess_dispatched / 1000.0
    mean_rtt = sum(rtt_samples_us) / len(rtt_samples_us)

    print(f"\n==================== Scenario: {scenario_name} ====================")
    print(f"{'Metric':<28} | {'Legacy UFLS':>14} | {'VoltClear':>14}")
    print("-" * 62)
    print(f"{'Nadir Frequency (Hz)':<28} | {legacy_nadir:>14.3f} | {vc_nadir:>14.3f}")
    print(f"{'Final Frequency (Hz)':<28} | {legacy.f_hz:>14.3f} | {vc_f_hz:>14.3f}")
    print(f"{'Tier-0 Hospital Served (%)':<28} | {tier0_uptime_leg:>13.1f}% | {tier0_uptime_vc:>13.1f}%")
    print(f"{'Tier-3 EV/HVAC Shed (kW)':<28} | {'blind':>14} | {t3_shed_kw:>14.1f}")
    print(f"{'BESS Discharged (kW)':<28} | {'0.0':>14} | {bess_kw:>14.1f}")
    print(f"{'DROOP_FALLBACK ticks':<28} | {'n/a':>14} | {droop_ticks:>14d}")
    print(f"{'Mean UDP RTT (us)':<28} | {'n/a':>14} | {mean_rtt:>14.1f}")
    print(f"Exported CSV: {out_csv}")
    if daemon_report:
        print(daemon_report.strip())


def main():
    parser = argparse.ArgumentParser(description="VoltClear 500-node Twin-Grid Simulator")
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=9100)
    parser.add_argument("--key-hex", default=DEFAULT_KEY_HEX)
    parser.add_argument("--scenario", choices=["shock_35", "ml_bypass", "all"], default="all")
    parser.add_argument("--daemon-exe", default=None)
    args = parser.parse_args()

    bench_dir = Path("benchmarks")
    if args.scenario in ("shock_35", "all"):
        run_scenario(
            "shock_35",
            args.host,
            args.port,
            args.key_hex,
            args.daemon_exe,
            bench_dir / "simulation_twin_grid.csv",
        )
    if args.scenario in ("ml_bypass", "all"):
        run_scenario(
            "ml_bypass",
            args.host,
            args.port,
            args.key_hex,
            args.daemon_exe,
            bench_dir / "simulation_ml_bypass.csv",
        )


if __name__ == "__main__":
    main()
