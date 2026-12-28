#include "audit_ledger.hpp"
#include "clearing_engine.hpp"
#include "frame_security.hpp"
#include "udp_transport.hpp"
#include "volt_frame.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <limits>
#include <numeric>
#include <string>
#include <vector>

namespace {

volatile std::sig_atomic_t g_stop_requested = 0;

void handle_signal(int /*sig*/) {
    g_stop_requested = 1;
}

int hex_nibble(char c) noexcept {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return 10 + (c - 'a');
    }
    if (c >= 'A' && c <= 'F') {
        return 10 + (c - 'A');
    }
    return -1;
}

bool parse_key_hex(const std::string& hex, voltclear::Key256& out) noexcept {
    if (hex.size() != 64) {
        return false;
    }
    for (std::size_t i = 0; i < 32; ++i) {
        const int hi = hex_nibble(hex[i * 2]);
        const int lo = hex_nibble(hex[i * 2 + 1]);
        if (hi < 0 || lo < 0) {
            return false;
        }
        out[i] = static_cast<uint8_t>((hi << 4) | lo);
    }
    return true;
}

int32_t clamp_to_i32(int64_t val) noexcept {
    constexpr int64_t kMin = static_cast<int64_t>(std::numeric_limits<int32_t>::min());
    constexpr int64_t kMax = static_cast<int64_t>(std::numeric_limits<int32_t>::max());
    if (val < kMin) {
        return std::numeric_limits<int32_t>::min();
    }
    if (val > kMax) {
        return std::numeric_limits<int32_t>::max();
    }
    return static_cast<int32_t>(val);
}

uint64_t steady_now_us() noexcept {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

}  // namespace

int main(int argc, char* argv[]) {
    std::signal(SIGINT, handle_signal);
#ifdef SIGTERM
    std::signal(SIGTERM, handle_signal);
#endif

    uint16_t port = 9100;
    std::string key_hex = "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";
    uint64_t max_ticks = 0;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--port" && i + 1 < argc) {
            const long p = std::strtol(argv[++i], nullptr, 10);
            if (p <= 0 || p > 65535) {
                std::cerr << "Invalid --port value.\n";
                return 1;
            }
            port = static_cast<uint16_t>(p);
        } else if (arg == "--key-hex" && i + 1 < argc) {
            key_hex = argv[++i];
        } else if (arg == "--max-ticks" && i + 1 < argc) {
            max_ticks = std::strtoull(argv[++i], nullptr, 10);
        } else {
            std::cerr << "Unknown or incomplete argument: " << arg << '\n';
            return 1;
        }
    }

    voltclear::Key256 key{};
    if (!parse_key_hex(key_hex, key)) {
        std::cerr << "Invalid --key-hex (expected 64 hex chars).\n";
        return 1;
    }

    voltclear::WinsockSession wsa;
    if (!wsa.ok()) {
        std::cerr << "Failed to initialize Winsock.\n";
        return 1;
    }

    voltclear::UdpSocket sock;
    if (!sock.bind_local("127.0.0.1", port, 250)) {
        std::cerr << "Failed to bind UDP 127.0.0.1:" << port << '\n';
        return 1;
    }

    voltclear::ClearingEngine engine;
    voltclear::ReplayGuard guard;
    voltclear::AuditLedger ledger;

    uint64_t packets_received = 0;
    uint64_t accepted = 0;
    uint64_t malformed = 0;
    uint64_t rejected_spoof = 0;
    uint64_t rejected_replay = 0;
    uint64_t other_err = 0;
    uint64_t clear_cmds_emitted = 0;
    uint64_t eval_count = 0;
    uint64_t droop_fallback_ticks = 0;
    uint32_t out_seq_counter = 0;

    std::vector<uint64_t> eval_latencies_ns;
    if (max_ticks > 0) {
        eval_latencies_ns.reserve(static_cast<std::size_t>(max_ticks));
    }

    std::cout << "VoltClear daemon listening on 127.0.0.1:" << port << std::endl;

    uint8_t buf[64]{};
    sockaddr_in sender{};

    while (g_stop_requested == 0) {
        const int n = sock.recv_datagram(buf, sizeof(buf), sender);
        if (n == 0) {
            continue;
        }
        if (n < 0) {
            std::cerr << "Fatal UDP receive error.\n";
            break;
        }

        ++packets_received;
        if (static_cast<std::size_t>(n) != voltclear::VOLT_FRAME_SIZE) {
            ++malformed;
            continue;
        }

        const uint64_t arrival_us = steady_now_us();
        const auto err = engine.process_wire_frame(
            buf, static_cast<std::size_t>(n), key, guard, ledger, arrival_us);

        switch (err) {
            case voltclear::AuthError::OK:
                ++accepted;
                break;
            case voltclear::AuthError::AUTH_TAG_MISMATCH:
                ++rejected_spoof;
                continue;
            case voltclear::AuthError::REPLAY_DETECTED:
            case voltclear::AuthError::SEQUENCE_ZERO_INVALID:
                ++rejected_replay;
                continue;
            case voltclear::AuthError::FRAME_INVALID:
                ++other_err;
                continue;
        }

        // Buffer has already passed HMAC-SHA256, ReplayGuard, and validation.
        voltclear::VoltFrame frame{};
        if (voltclear::deserialize_frame(buf, voltclear::VOLT_FRAME_SIZE, frame) !=
            voltclear::FrameError::OK) {
            ++other_err;
            continue;
        }

        // Deterministic bus sync trigger: verified TELEMETRY from node_id == 0.
        if (frame.type == voltclear::FrameType::TELEMETRY && frame.node_id == 0) {
            const uint32_t bus_freq_mHz = frame.freq_mHz;
            const uint64_t tick_us = frame.timestamp_us;

            const auto t0 = std::chrono::steady_clock::now();
            auto decision = engine.evaluate_and_clear(
                bus_freq_mHz, tick_us, out_seq_counter, &ledger);
            const auto t1 = std::chrono::steady_clock::now();

            eval_latencies_ns.push_back(static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count()));
            ++eval_count;
            if (decision.mode == voltclear::ClearingMode::DROOP_FALLBACK) {
                ++droop_fallback_ticks;
            }

            std::array<uint8_t, voltclear::VOLT_FRAME_SIZE> tx{};
            for (auto& cmd : decision.clear_commands) {
                if (voltclear::sign_and_serialize(cmd, key, tx) == voltclear::FrameError::OK) {
                    sock.send_datagram(tx.data(), tx.size(), sender);
                    ++clear_cmds_emitted;
                }
            }

            if (decision.critical_deficit_remaining_W > 0) {
                voltclear::VoltFrame fault{};
                fault.version = voltclear::PROTOCOL_VERSION;
                fault.type = voltclear::FrameType::FAULT;
                fault.priority_tier = voltclear::PriorityTier::LIFE_SAFETY;
                fault.node_id = 0;
                fault.timestamp_us = tick_us;
                fault.freq_mHz = bus_freq_mHz;
                fault.power_delta_W = -clamp_to_i32(decision.critical_deficit_remaining_W);
                fault.predicted_5s_W = decision.measured_rocof_mHz_per_s;
                fault.price_tick = 0;
                fault.seq_nonce = ++out_seq_counter;
                if (voltclear::sign_and_serialize(fault, key, tx) == voltclear::FrameError::OK) {
                    sock.send_datagram(tx.data(), tx.size(), sender);
                }
            }

            // Authenticated end-of-tick sentinel CLEAR frame (mode encoded in priority_tier).
            voltclear::VoltFrame sentinel{};
            sentinel.version = voltclear::PROTOCOL_VERSION;
            sentinel.type = voltclear::FrameType::CLEAR;
            sentinel.priority_tier = static_cast<voltclear::PriorityTier>(
                static_cast<uint8_t>(decision.mode));
            sentinel.node_id = 0;
            sentinel.timestamp_us = tick_us;
            sentinel.freq_mHz = bus_freq_mHz;
            sentinel.power_delta_W = 0;
            sentinel.predicted_5s_W = decision.measured_rocof_mHz_per_s;
            sentinel.price_tick = 0;
            sentinel.seq_nonce = ++out_seq_counter;
            if (voltclear::sign_and_serialize(sentinel, key, tx) == voltclear::FrameError::OK) {
                sock.send_datagram(tx.data(), tx.size(), sender);
            }

            if (max_ticks > 0 && eval_count >= max_ticks) {
                break;
            }
        }
    }

    double avg_us = 0.0;
    double p99_us = 0.0;
    if (!eval_latencies_ns.empty()) {
        std::sort(eval_latencies_ns.begin(), eval_latencies_ns.end());
        const double sum_ns = std::accumulate(
            eval_latencies_ns.begin(), eval_latencies_ns.end(), 0.0);
        avg_us = (sum_ns / static_cast<double>(eval_latencies_ns.size())) / 1000.0;
        const std::size_t p99_idx =
            static_cast<std::size_t>(0.99 * static_cast<double>(eval_latencies_ns.size() - 1));
        p99_us = static_cast<double>(eval_latencies_ns[p99_idx]) / 1000.0;
    }

    std::size_t corrupted_idx = 0;
    const bool chain_ok = ledger.verify_chain(&corrupted_idx);

    std::cout << std::fixed << std::setprecision(2)
              << "\n=== VoltClear Daemon Shutdown Report ===\n"
              << "Packets received   : " << packets_received << '\n'
              << "Accepted           : " << accepted << '\n'
              << "Malformed          : " << malformed << '\n'
              << "Rejected spoof     : " << rejected_spoof << '\n'
              << "Rejected replay    : " << rejected_replay << '\n'
              << "Other errors       : " << other_err << '\n'
              << "Clear cmds emitted : " << clear_cmds_emitted << '\n'
              << "Evaluate ticks     : " << eval_count << '\n'
              << "Droop fallback tks : " << droop_fallback_ticks << '\n'
              << "Eval avg latency   : " << avg_us << " us\n"
              << "Eval p99 latency   : " << p99_us << " us\n"
              << "AuditLedger size   : " << ledger.size() << '\n'
              << "Ledger verify      : " << (chain_ok ? "PASS" : "FAIL");
    if (!chain_ok) {
        std::cout << " (corrupted index: " << corrupted_idx << ")";
    }
    std::cout << '\n';

    return chain_ok ? 0 : 1;
}
