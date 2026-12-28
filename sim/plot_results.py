"""Generate 300-DPI publication-grade matplotlib figures from VoltClear benchmark CSVs."""

import csv
from pathlib import Path

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np


BENCH_DIR = Path("benchmarks")

# Clean engineering palette
COLOR_LEGACY = "#c0392b"
COLOR_VC = "#0f766e"
COLOR_T0 = "#b91c1c"
COLOR_T1 = "#d97706"
COLOR_T2 = "#2563eb"
COLOR_T3 = "#0d9488"
COLOR_T3_SHED = "#94a3b8"
COLOR_BESS = "#059669"
COLOR_DARK = "#1e293b"


def setup_style():
    plt.rcParams.update({
        "figure.facecolor": "white",
        "axes.facecolor": "white",
        "axes.edgecolor": "#cbd5e1",
        "axes.linewidth": 0.9,
        "axes.grid": True,
        "grid.color": "#e2e8f0",
        "grid.linewidth": 0.7,
        "font.family": "DejaVu Sans",
        "font.size": 10,
        "axes.titlesize": 12.5,
        "axes.titleweight": "bold",
        "axes.labelsize": 10.5,
        "legend.frameon": True,
        "legend.facecolor": "white",
        "legend.edgecolor": "#cbd5e1",
        "legend.fontsize": 9,
    })


def load_csv(path: Path) -> list[dict]:
    with path.open("r", encoding="utf-8") as fh:
        return list(csv.DictReader(fh))


def fig1_frequency_comparison():
    rows = load_csv(BENCH_DIR / "simulation_twin_grid.csv")
    t = np.array([float(r["time_s"]) for r in rows])
    f_leg = np.array([float(r["legacy_freq_Hz"]) for r in rows])
    f_vc = np.array([float(r["voltclear_freq_Hz"]) for r in rows])

    fig, ax = plt.subplots(figsize=(10.5, 5.4))
    ax.plot(t, f_leg, color=COLOR_LEGACY, lw=2.3, label="Legacy UFLS Grid (150 ms relay lag)")
    ax.plot(t, f_vc, color=COLOR_VC, lw=2.4, label="VoltClear Autonomous Grid (Live C++17 Daemon)")

    # Reference frequency lines
    ax.axhline(50.00, color="#334155", ls="--", lw=0.9, alpha=0.8)
    ax.text(9.92, 50.03, "50.00 Hz nominal", ha="right", va="bottom", fontsize=8, color="#334155")
    ax.axhline(49.90, color="#0284c7", ls=":", lw=1.0, alpha=0.8)
    ax.text(0.08, 49.88, "49.90 Hz IEGC lower normal", ha="left", va="top", fontsize=7.5, color="#0284c7")

    for ufls_hz, lbl in [(49.4, "UFLS S1 49.4"), (49.2, "S2 49.2"), (49.0, "S3 49.0"), (48.8, "S4 48.8")]:
        ax.axhline(ufls_hz, color="#dc2626", ls="--", lw=0.65, alpha=0.4)
        ax.text(0.08, ufls_hz + 0.02, f"{lbl} Hz", ha="left", va="bottom", fontsize=7.2, color="#991b1b", alpha=0.85)

    # Event markers
    ax.axvline(2.0, color="#475569", ls="--", lw=1.0, alpha=0.7)
    ax.text(2.08, 50.58, "t = 2.0 s: 35% Trip\n+ Cloud Cut", fontsize=8.3, color=COLOR_DARK, va="top",
            bbox=dict(boxstyle="round,pad=0.2", fc="white", ec="none", alpha=0.85))

    ax.axvline(4.0, color="#7c3aed", ls=":", lw=1.2, alpha=0.8)
    ax.text(4.08, 50.58, "t = 4.0 s: Spoof &\nReplay Blocked", fontsize=8.3, color="#5b21b6", va="top",
            bbox=dict(boxstyle="round,pad=0.2", fc="white", ec="none", alpha=0.85))

    # Nadir annotations
    leg_idx = int(np.argmin(f_leg))
    vc_idx = int(np.argmin(f_vc))
    ax.scatter([t[vc_idx]], [f_vc[vc_idx]], color=COLOR_VC, s=36, zorder=5)
    ax.annotate(
        f"VoltClear nadir: {f_vc[vc_idx]:.2f} Hz",
        xy=(t[vc_idx], f_vc[vc_idx]),
        xytext=(t[vc_idx] + 0.72, 49.48),
        arrowprops=dict(arrowstyle="->", color=COLOR_VC, lw=1.0),
        fontsize=8.5,
        color=COLOR_VC,
        fontweight="bold",
        bbox=dict(boxstyle="round,pad=0.2", fc="white", ec="none", alpha=0.85),
    )

    leg_y_off = 0.28 if f_leg[leg_idx] < 46.5 else -0.35
    ax.scatter([t[leg_idx]], [f_leg[leg_idx]], color=COLOR_LEGACY, s=36, zorder=5)
    ax.annotate(
        f"Legacy nadir: {f_leg[leg_idx]:.2f} Hz",
        xy=(t[leg_idx], f_leg[leg_idx]),
        xytext=(max(2.3, t[leg_idx] - 2.3), f_leg[leg_idx] + leg_y_off),
        arrowprops=dict(arrowstyle="->", color=COLOR_LEGACY, lw=1.0),
        fontsize=8.5,
        color=COLOR_LEGACY,
        fontweight="bold",
    )

    y_min = min(48.0, float(np.min(f_leg)) - 0.35)
    ax.set_ylim(y_min, 50.68)
    ax.set_xlim(0.0, 10.0)
    ax.set_xlabel("Time (s)")
    ax.set_ylabel("Grid Frequency (Hz)")
    ax.set_title("Grid Frequency Stability Under 35% Supply Trip & Internet Blackout")
    ax.legend(loc="lower right")
    fig.tight_layout()
    fig.savefig(BENCH_DIR / "fig1_frequency_comparison.png", dpi=300)
    plt.close(fig)


def fig2_tier_allocation():
    rows = load_csv(BENCH_DIR / "simulation_twin_grid.csv")
    t = np.array([float(r["time_s"]) for r in rows])
    vc_t0 = np.array([float(r["vc_tier0_kW"]) for r in rows])
    vc_t1 = np.array([float(r["vc_tier1_kW"]) for r in rows])
    vc_t2 = np.array([float(r["vc_tier2_kW"]) for r in rows])
    vc_t3 = np.array([float(r["vc_tier3_kW"]) for r in rows])
    vc_t3_shed = np.array([float(r["vc_tier3_shed_kW"]) for r in rows])
    vc_bess = np.array([float(r["vc_bess_dispatched_kW"]) for r in rows])

    last = rows[-1]
    nom_kw = [450.0, 450.0, 2100.0, 2000.0]
    leg_pct = [
        100.0 * float(last["leg_tier0_kW"]) / nom_kw[0],
        100.0 * float(last["leg_tier1_kW"]) / nom_kw[1],
        100.0 * float(last["leg_tier2_kW"]) / nom_kw[2],
        100.0 * float(last["leg_tier3_kW"]) / nom_kw[3],
    ]
    vc_pct = [
        100.0 * float(last["vc_tier0_kW"]) / nom_kw[0],
        100.0 * float(last["vc_tier1_kW"]) / nom_kw[1],
        100.0 * float(last["vc_tier2_kW"]) / nom_kw[2],
        100.0 * float(last["vc_tier3_kW"]) / nom_kw[3],
    ]

    fig, (ax1, ax2) = plt.subplots(1, 2, figsize=(12.2, 5.0), gridspec_kw={"width_ratios": [1.45, 1.0]})

    ax1.stackplot(
        t,
        vc_t0,
        vc_t1,
        vc_t2,
        vc_t3,
        vc_t3_shed,
        labels=[
            "Tier-0 Hospital (served)",
            "Tier-1 Essential (served)",
            "Tier-2 Commercial (served)",
            "Tier-3 EV/HVAC (served)",
            "Tier-3 EV/HVAC (curtailed)",
        ],
        colors=[COLOR_T0, COLOR_T1, COLOR_T2, COLOR_T3, COLOR_T3_SHED],
        alpha=0.88,
    )
    ax1.plot(t, vc_bess, color="#064e3b", lw=2.2, ls="--", label="BESS Discharged (kW)")
    ax1.axvline(2.0, color=COLOR_DARK, ls=":", lw=1.0)
    ax1.set_xlim(0.0, 10.0)
    ax1.set_ylim(0.0, 5600.0)
    ax1.set_xlabel("Time (s)")
    ax1.set_ylabel("Power (kW)")
    ax1.set_title("VoltClear Power Allocation (35% Shock)")
    ax1.legend(loc="center right", bbox_to_anchor=(0.99, 0.56), fontsize=8.0)

    labels = ["Tier-0\nHospital", "Tier-1\nEssential", "Tier-2\nCommercial", "Tier-3\nEV/HVAC"]
    x = np.arange(len(labels))
    w = 0.36
    b1 = ax2.bar(x - w / 2, leg_pct, w, color=COLOR_LEGACY, label="Legacy UFLS")
    b2 = ax2.bar(x + w / 2, vc_pct, w, color=COLOR_VC, label="VoltClear")

    for bars in (b1, b2):
        for bar in bars:
            h = bar.get_height()
            ax2.text(bar.get_x() + bar.get_width() / 2, h + 1.8, f"{h:.0f}%", ha="center", va="bottom", fontsize=8)

    ax2.set_xticks(x)
    ax2.set_xticklabels(labels)
    ax2.set_ylim(0, 118)
    ax2.set_ylabel("Final Load Served (%)")
    ax2.set_title("Final Served Load by Priority Tier")
    ax2.legend(loc="upper right")

    fig.tight_layout()
    fig.savefig(BENCH_DIR / "fig2_tier_allocation.png", dpi=300)
    plt.close(fig)


def fig3_latency_percentiles():
    rows = load_csv(BENCH_DIR / "clearing_benchmark.csv")
    pure_row = rows[0]
    full_row = rows[1]

    pct_keys = [("p50_us", "p50"), ("p95_us", "p95"), ("p99_us", "p99"), ("p99_9_us", "p99.9")]
    pure_vals = [float(pure_row[k]) for k, _ in pct_keys]
    full_vals = [float(full_row[k]) for k, _ in pct_keys]
    labels = [lbl for _, lbl in pct_keys]

    x = np.arange(len(labels))
    w = 0.36

    fig, ax = plt.subplots(figsize=(9.8, 5.2))
    b1 = ax.bar(x - w / 2, pure_vals, w, color="#0284c7", label="Pure C++17 Clearing Core (500 nodes)")
    b2 = ax.bar(x + w / 2, full_vals, w, color=COLOR_VC, label="Full Wire Pipeline (HMAC + Replay + Audit)")

    ax.set_yscale("log")
    ax.set_ylim(0.1, 30_000_000)

    for bars in (b1, b2):
        for bar in bars:
            h = bar.get_height()
            ax.text(bar.get_x() + bar.get_width() / 2, h * 1.18, f"{h:.1f} us", ha="center", va="bottom", fontsize=8.3, color=COLOR_DARK)

    # Reference bands in microseconds
    ax.axhspan(500_000, 1_000_000, color="#f59e0b", alpha=0.14)
    ax.axhline(500_000, color="#d97706", ls="--", lw=0.9)
    ax.text(3.38, 680_000, "Grid Collapse Window (500-1,000 ms)", ha="right", va="center", fontsize=8.2, color="#92400e", fontweight="bold")

    ax.axhspan(2_000_000, 10_000_000, color="#dc2626", alpha=0.11)
    ax.axhline(2_000_000, color="#b91c1c", ls="--", lw=0.9)
    ax.text(3.38, 4_500_000, "Cloud SCADA / Human Response (2-10 s)", ha="right", va="center", fontsize=8.2, color="#991b1b", fontweight="bold")

    ax.set_xticks(x)
    ax.set_xticklabels(labels)
    ax.set_xlabel("Latency Percentile (100,000 events)")
    ax.set_ylabel("Latency (us, log scale)")
    ax.set_title("VoltClear Sub-100 us C++17 Execution vs. Grid Time Constants")
    ax.legend(loc="center left", bbox_to_anchor=(0.01, 0.54))

    fig.tight_layout()
    fig.savefig(BENCH_DIR / "fig3_latency_percentiles.png", dpi=300)
    plt.close(fig)


def fig4_rocof_fallback():
    rows = load_csv(BENCH_DIR / "simulation_ml_bypass.csv")
    t = np.array([float(r["time_s"]) for r in rows])
    f_vc = np.array([float(r["voltclear_freq_Hz"]) for r in rows])
    f_leg = np.array([float(r["legacy_freq_Hz"]) for r in rows])
    modes = np.array([int(r["clearing_mode"]) for r in rows])

    fig, ax = plt.subplots(figsize=(10.2, 5.1))
    ax.plot(t, f_leg, color=COLOR_LEGACY, lw=2.0, ls="--", alpha=0.85, label="Legacy UFLS Grid")
    ax.plot(t, f_vc, color=COLOR_VC, lw=2.4, label="VoltClear + RoCoF Safety Interlock")

    # Shade exact windows where ClearingMode == DROOP_FALLBACK (2)
    in_droop = modes == 2
    labeled = False
    start = None
    for i, flag in enumerate(in_droop):
        if flag and start is None:
            start = i
        elif not flag and start is not None:
            ax.axvspan(t[start], t[i - 1] + 0.02, color="#f59e0b", alpha=0.22,
                       label="DROOP_FALLBACK active (mode = 2)" if not labeled else None)
            labeled = True
            start = None
    if start is not None:
        ax.axvspan(t[start], t[-1], color="#f59e0b", alpha=0.22,
                   label="DROOP_FALLBACK active (mode = 2)" if not labeled else None)

    ax.axhline(50.00, color="#334155", ls="--", lw=0.85, alpha=0.75)
    ax.axhline(49.90, color="#0284c7", ls=":", lw=1.0, alpha=0.8)
    ax.axvline(2.0, color=COLOR_DARK, ls="--", lw=1.0, alpha=0.7)
    ax.text(2.08, 50.29, "t = 2.0 s: 25% Trip +\nPoisoned +100 kW ML Forecast", fontsize=8.3, color=COLOR_DARK, va="top",
            bbox=dict(boxstyle="round,pad=0.2", fc="white", ec="none", alpha=0.88))

    vc_idx = int(np.argmin(f_vc))
    ax.scatter([t[vc_idx]], [f_vc[vc_idx]], color=COLOR_VC, s=36, zorder=5)
    ax.annotate(
        f"Arrested at {f_vc[vc_idx]:.2f} Hz\n(ML bypassed deterministically)",
        xy=(t[vc_idx], f_vc[vc_idx]),
        xytext=(t[vc_idx] + 0.55, f_vc[vc_idx] - 0.35),
        arrowprops=dict(arrowstyle="->", color=COLOR_VC, lw=1.0),
        fontsize=8.4,
        color=COLOR_VC,
        fontweight="bold",
    )

    y_min = min(48.3, float(np.min(f_leg)) - 0.3, float(np.min(f_vc)) - 0.5)
    ax.set_xlim(0.0, 10.0)
    ax.set_ylim(y_min, 50.34)
    ax.set_xlabel("Time (s)")
    ax.set_ylabel("Grid Frequency (Hz)")
    ax.set_title("Deterministic RoCoF Fallback Overrides Poisoned ML Forecast")
    ax.legend(loc="lower right")

    fig.tight_layout()
    fig.savefig(BENCH_DIR / "fig4_rocof_fallback.png", dpi=300)
    plt.close(fig)


def main():
    setup_style()
    fig1_frequency_comparison()
    fig2_tier_allocation()
    fig3_latency_percentiles()
    fig4_rocof_fallback()
    print("[PASS] Generated all 4 charts in benchmarks/:")
    for name in [
        "fig1_frequency_comparison.png",
        "fig2_tier_allocation.png",
        "fig3_latency_percentiles.png",
        "fig4_rocof_fallback.png",
    ]:
        p = BENCH_DIR / name
        print(f"  - {p} ({p.stat().st_size:,} bytes)")


if __name__ == "__main__":
    main()
