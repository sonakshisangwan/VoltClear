#include "clearing_engine.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <numeric>
#include <string>
#include <vector>

namespace {

constexpr std::size_t kWarmupEvents = 5000;
constexpr std::size_t kBenchEvents = 100000;

struct LatencyStats {
    std::string name;
    std::size_t events = 0;
    double total_ms = 0.0;
    double throughput_eps = 0.0;
    double mean_us = 0.0;
    double min_us = 0.0;
    double p50_us = 0.0;
    double p95_us = 0.0;
    double p99_us = 0.0;
    double p999_us = 0.0;
    double max_us = 0.0;
};

double percentile_us(const std::vector<uint64_t>& sorted_ns, double pct) {
    if (sorted_ns.empty()) {
        return 0.0;
    }
    const double idx = (pct / 100.0) * static_cast<double>(sorted_ns.size() - 1);
    return static_cast<double>(sorted_ns[static_cast<std::size_t>(idx)]) / 1000.0;
}

LatencyStats compute_stats(
    const std::string& name,
    std::vector<uint64_t>& samples_ns,
    double total_ms) {
    LatencyStats s{};
    s.name = name;
    s.events = samples_ns.size();
    s.total_ms = total_ms;
    s.throughput_eps = (total_ms > 0.0)
                           ? (static_cast<double>(s.events) * 1000.0 / total_ms)
                           : 0.0;

    std::sort(samples_ns.begin(), samples_ns.end());
    const double sum_ns = std::accumulate(samples_ns.begin(), samples_ns.end(), 0.0);
    s.mean_us = (sum_ns / static_cast<double>(s.events)) / 1000.0;
    s.min_us = static_cast<double>(samples_ns.front()) / 1000.0;
    s.p50_us = percentile_us(samples_ns, 50.0);
    s.p95_us = percentile_us(samples_ns, 95.0);
    s.p99_us = percentile_us(samples_ns, 99.0);
    s.p999_us = percentile_us(samples_ns, 99.9);
    s.max_us = static_cast<double>(samples_ns.back()) / 1000.0;
    return s;
}

void print_stats(const LatencyStats& s) {
    std::cout << std::fixed << std::setprecision(2)
              << "=== " << s.name << " ===\n"
              << "  Events     : " << s.events << '\n'
              << "  Total time : " << s.total_ms << " ms\n"
              << "  Throughput : " << s.throughput_eps << " events/sec\n"
              << "  Mean       : " << s.mean_us << " us\n"
              << "  Min        : " << s.min_us << " us\n"
              << "  p50        : " << s.p50_us << " us\n"
              << "  p95        : " << s.p95_us << " us\n"
              << "  p99        : " << s.p99_us << " us\n"
              << "  p99.9      : " << s.p999_us << " us\n"
              << "  Max        : " << s.max_us << " us\n\n";
}

voltclear::VoltFrame make_book_frame(
    voltclear::FrameType type,
    voltclear::PriorityTier tier,
    uint16_t node_id,
    int32_t power_delta_W,
    int32_t predicted_5s_W,
    uint32_t price_tick,
    uint32_t freq_mHz,
    uint64_t ts_us,
    uint32_t seq_nonce) {
    voltclear::VoltFrame f{};
    f.version = voltclear::PROTOCOL_VERSION;
    f.type = type;
    f.priority_tier = tier;
    f.node_id = node_id;
    f.timestamp_us = ts_us;
    f.freq_mHz = freq_mHz;
    f.power_delta_W = power_delta_W;
    f.predicted_5s_W = predicted_5s_W;
    f.price_tick = price_tick;
    f.seq_nonce = seq_nonce;
    return f;
}

void populate_500_node_book(voltclear::ClearingEngine& engine) {
    // 1 Hospital (Tier 0, LIFE_SAFETY)
    engine.upsert_verified_frame(
        make_book_frame(voltclear::FrameType::BID, voltclear::PriorityTier::LIFE_SAFETY, 1, -120000, 0, 1000, 50000, 1000, 1));

    // 5 Essential (Tier 1, ESSENTIAL): node IDs 2..6
    for (uint16_t id = 2; id <= 6; ++id) {
        engine.upsert_verified_frame(
            make_book_frame(voltclear::FrameType::BID, voltclear::PriorityTier::ESSENTIAL, id, -25000, 0, 600 + id, 50000, 1000, 1));
    }

    // 200 Commercial/Residential (Tier 2): node IDs 7..206
    for (uint16_t id = 7; id <= 206; ++id) {
        engine.upsert_verified_frame(
            make_book_frame(voltclear::FrameType::BID, voltclear::PriorityTier::COMMERCIAL_RESIDENTIAL, id, -4000, 0, 200 + (id % 50), 50000, 1000, 1));
    }

    // 214 Deferrable EV/HVAC (Tier 3): node IDs 207..420
    for (uint16_t id = 207; id <= 420; ++id) {
        engine.upsert_verified_frame(
            make_book_frame(voltclear::FrameType::BID, voltclear::PriorityTier::DEFERRABLE, id, -2500, 0, 50 + (id % 40), 50000, 1000, 1));
    }

    // 80 Solar/Battery ASKs: node IDs 421..500
    for (uint16_t id = 421; id <= 500; ++id) {
        engine.upsert_verified_frame(
            make_book_frame(voltclear::FrameType::ASK, voltclear::PriorityTier::COMMERCIAL_RESIDENTIAL, id, 22000, 0, 10 + (id % 30), 50000, 1000, 1));
    }
}

LatencyStats run_benchmark_a() {
    voltclear::ClearingEngine engine;
    populate_500_node_book(engine);

    uint32_t out_seq = 0;
    volatile int64_t sink = 0;

    // Warm-up
    for (std::size_t i = 0; i < kWarmupEvents; ++i) {
        const uint16_t ask_id = static_cast<uint16_t>(421 + (i % 80));
        const int32_t power = 20000 + static_cast<int32_t>((i % 7) * 500);
        const int32_t pred = (i % 4 == 0) ? -12000 : 15000;
        engine.upsert_verified_frame(make_book_frame(
            voltclear::FrameType::ASK, voltclear::PriorityTier::COMMERCIAL_RESIDENTIAL,
            ask_id, power, pred, 10 + static_cast<uint32_t>(i % 30), 49960, 1000000ULL + i * 100ULL, 1));
        auto d = engine.evaluate_and_clear(49960, 1000000ULL + i * 100ULL, out_seq, nullptr);
        sink += d.reserves_dispatched_W + d.load_shed_W;
    }

    std::vector<uint64_t> latencies_ns(kBenchEvents);
    const auto total_start = std::chrono::steady_clock::now();

    for (std::size_t i = 0; i < kBenchEvents; ++i) {
        const uint16_t ask_id = static_cast<uint16_t>(421 + (i % 80));
        const int32_t power = 20000 + static_cast<int32_t>((i % 7) * 500);
        const int32_t pred = (i % 10 == 0) ? -4000 : 2000;
        const uint32_t freq = (i % 20 == 0) ? 49890 : 49980;
        const uint64_t ts = 2000000ULL + i * 100ULL;
        const auto f = make_book_frame(
            voltclear::FrameType::ASK, voltclear::PriorityTier::COMMERCIAL_RESIDENTIAL,
            ask_id, power, pred, 10 + static_cast<uint32_t>(i % 30), freq, ts, 1);

        const auto t0 = std::chrono::steady_clock::now();
        engine.upsert_verified_frame(f);
        const auto d = engine.evaluate_and_clear(freq, ts, out_seq, nullptr);
        const auto t1 = std::chrono::steady_clock::now();

        sink += d.reserves_dispatched_W + d.load_shed_W;
        latencies_ns[i] = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count());
    }

    const auto total_end = std::chrono::steady_clock::now();
    const double total_ms =
        std::chrono::duration<double, std::milli>(total_end - total_start).count();
    (void)sink;
    return compute_stats("Benchmark A: Pure Core (Upsert + Evaluate/Clear)", latencies_ns, total_ms);
}

LatencyStats run_benchmark_b() {
    const voltclear::Key256 key = {
        0x3A, 0x9F, 0x22, 0x11, 0x4C, 0x8E, 0x77, 0x56,
        0x91, 0x23, 0xAB, 0xCD, 0xEF, 0x10, 0x54, 0x32,
        0x67, 0x89, 0x0A, 0xBC, 0xDE, 0xF1, 0x24, 0x68,
        0x13, 0x57, 0x9B, 0xDF, 0x02, 0x46, 0x8A, 0xCE
    };

    // Pre-generate and sign warm-up + benchmark wire frames off the timed path.
    std::vector<std::array<uint8_t, voltclear::VOLT_FRAME_SIZE>> warmup_frames(kWarmupEvents);
    std::vector<std::array<uint8_t, voltclear::VOLT_FRAME_SIZE>> bench_frames(kBenchEvents);
    std::array<uint32_t, 501> seqs{};

    for (std::size_t i = 0; i < kWarmupEvents; ++i) {
        const uint16_t ask_id = static_cast<uint16_t>(421 + (i % 80));
        auto f = make_book_frame(
            voltclear::FrameType::ASK, voltclear::PriorityTier::COMMERCIAL_RESIDENTIAL,
            ask_id, 22000, (i % 5 == 0) ? -2500 : 1000, 10 + static_cast<uint32_t>(i % 30),
            49960, 1000000ULL + i * 100ULL, ++seqs[ask_id]);
        voltclear::sign_and_serialize(f, key, warmup_frames[i]);
    }

    seqs.fill(0);
    for (std::size_t i = 0; i < kBenchEvents; ++i) {
        const uint16_t ask_id = static_cast<uint16_t>(421 + (i % 80));
        const int32_t power = 22000 + static_cast<int32_t>((i % 5) * 400);
        const int32_t pred = (i % 4 == 0) ? -5000 : 0;
        const uint32_t freq = (i % 20 == 0) ? 49890 : 49970;
        auto f = make_book_frame(
            voltclear::FrameType::ASK, voltclear::PriorityTier::COMMERCIAL_RESIDENTIAL,
            ask_id, power, pred, 10 + static_cast<uint32_t>(i % 30),
            freq, 2000000ULL + i * 100ULL, ++seqs[ask_id]);
        voltclear::sign_and_serialize(f, key, bench_frames[i]);
    }

    // Warm-up on separate instances
    {
        voltclear::ClearingEngine warm_engine;
        voltclear::ReplayGuard warm_guard;
        voltclear::AuditLedger warm_ledger;
        populate_500_node_book(warm_engine);
        uint32_t out_seq = 0;
        for (std::size_t i = 0; i < kWarmupEvents; ++i) {
            warm_engine.process_wire_frame(
                warmup_frames[i].data(), warmup_frames[i].size(), key, warm_guard, warm_ledger,
                1000000ULL + i * 100ULL);
            (void)warm_engine.evaluate_and_clear(49960, 1000000ULL + i * 100ULL, out_seq, &warm_ledger);
        }
    }

    voltclear::ClearingEngine engine;
    voltclear::ReplayGuard guard;
    voltclear::AuditLedger ledger;
    populate_500_node_book(engine);
    uint32_t out_seq = 0;
    volatile int64_t sink = 0;

    std::vector<uint64_t> latencies_ns(kBenchEvents);
    const auto total_start = std::chrono::steady_clock::now();

    for (std::size_t i = 0; i < kBenchEvents; ++i) {
        const uint32_t freq = (i % 20 == 0) ? 49890 : 49970;
        const uint64_t ts = 2000000ULL + i * 100ULL;

        const auto t0 = std::chrono::steady_clock::now();
        const auto err = engine.process_wire_frame(
            bench_frames[i].data(), bench_frames[i].size(), key, guard, ledger, ts);
        const auto d = engine.evaluate_and_clear(freq, ts, out_seq, &ledger);
        const auto t1 = std::chrono::steady_clock::now();

        sink += static_cast<int64_t>(err) + d.reserves_dispatched_W + d.load_shed_W;
        latencies_ns[i] = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count());
    }

    const auto total_end = std::chrono::steady_clock::now();
    const double total_ms =
        std::chrono::duration<double, std::milli>(total_end - total_start).count();
    (void)sink;

    return compute_stats(
        "Benchmark B: Full Verified Wire Pipeline (HMAC + Replay + Deserialize + Clear + SHA256 Audit)",
        latencies_ns,
        total_ms);
}

bool write_csv(const std::string& path, const std::vector<LatencyStats>& results) {
    std::ofstream out(path);
    if (!out.is_open()) {
        return false;
    }

    out << "benchmark,events,total_ms,throughput_events_per_sec,"
           "mean_us,min_us,p50_us,p95_us,p99_us,p99_9_us,max_us\n";
    out << std::fixed << std::setprecision(3);
    for (const auto& s : results) {
        out << '"' << s.name << '"' << ','
            << s.events << ','
            << s.total_ms << ','
            << s.throughput_eps << ','
            << s.mean_us << ','
            << s.min_us << ','
            << s.p50_us << ','
            << s.p95_us << ','
            << s.p99_us << ','
            << s.p999_us << ','
            << s.max_us << '\n';
    }
    return true;
}

}  // namespace

int main() {
    const auto stats_a = run_benchmark_a();
    const auto stats_b = run_benchmark_b();

    print_stats(stats_a);
    print_stats(stats_b);

    const std::string csv_path = "benchmarks/clearing_benchmark.csv";
    if (write_csv(csv_path, {stats_a, stats_b})) {
        std::cout << "Exported benchmark CSV to: " << csv_path << '\n';
        return 0;
    }

    std::cerr << "Failed to write CSV to: " << csv_path << '\n';
    return 1;
}
