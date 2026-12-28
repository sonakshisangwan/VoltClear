#include "clearing_engine.hpp"

#include <array>
#include <cstdint>
#include <iostream>
#include <string>

namespace {

int g_passed = 0;
int g_failed = 0;

void report(const char* name, bool ok, const std::string& detail = {}) {
    if (ok) {
        ++g_passed;
        std::cout << "[PASS] " << name << '\n';
    } else {
        ++g_failed;
        std::cout << "[FAIL] " << name;
        if (!detail.empty()) {
            std::cout << " -- " << detail;
        }
        std::cout << '\n';
    }
}

voltclear::VoltFrame make_frame(
    voltclear::FrameType type,
    voltclear::PriorityTier tier,
    uint16_t node_id,
    int32_t power_delta_W,
    int32_t predicted_5s_W,
    uint32_t price_tick,
    uint32_t freq_mHz = 50000,
    uint64_t ts_us = 1000000ULL,
    uint32_t seq_nonce = 1) {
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

void test_priority_strict_clearing() {
    voltclear::ClearingEngine engine;
    voltclear::AuditLedger ledger;
    uint32_t seq = 0;

    // Book: Tier-0 Hospital (100 kW), Tier-1 Telecom (50 kW),
    // Tier-2 Commercial (50 kW), Tier-3 EV (40 kW), Battery ASK (30 kW).
    // Current net = 30k - 240k = -210k W. Set predicted_5s_W = +130k W so predictive_need = 80k W.
    engine.upsert_verified_frame(
        make_frame(voltclear::FrameType::BID, voltclear::PriorityTier::LIFE_SAFETY, 1, -100000, 0, 1000));
    engine.upsert_verified_frame(
        make_frame(voltclear::FrameType::BID, voltclear::PriorityTier::ESSENTIAL, 2, -50000, 0, 500));
    engine.upsert_verified_frame(
        make_frame(voltclear::FrameType::BID, voltclear::PriorityTier::COMMERCIAL_RESIDENTIAL, 3, -50000, 0, 200));
    engine.upsert_verified_frame(
        make_frame(voltclear::FrameType::BID, voltclear::PriorityTier::DEFERRABLE, 4, -40000, 0, 50));
    engine.upsert_verified_frame(
        make_frame(voltclear::FrameType::ASK, voltclear::PriorityTier::COMMERCIAL_RESIDENTIAL, 5, 30000, 130000, 10));

    const auto d = engine.evaluate_and_clear(49950, 2000000ULL, seq, &ledger);

    const bool mode_ok = d.mode == voltclear::ClearingMode::PREDICTIVE_CLEAR;
    const bool totals_ok = d.required_balance_W == 80000 &&
                           d.reserves_dispatched_W == 30000 &&
                           d.load_shed_W == 50000 &&
                           d.critical_deficit_remaining_W == 0 &&
                           d.tier0_preserved;
    const bool order_ok = d.clear_commands.size() == 3 &&
                          d.clear_commands[0].node_id == 5 && d.clear_commands[0].power_delta_W == 30000 &&
                          d.clear_commands[1].node_id == 4 && d.clear_commands[1].power_delta_W == 40000 &&
                          d.clear_commands[2].node_id == 3 && d.clear_commands[2].power_delta_W == 10000;
    const bool remaining_ok = engine.total_ask_W() == 0 &&
                              engine.tier_bid_W(voltclear::PriorityTier::DEFERRABLE) == 0 &&
                              engine.tier_bid_W(voltclear::PriorityTier::COMMERCIAL_RESIDENTIAL) == 40000 &&
                              engine.tier_bid_W(voltclear::PriorityTier::ESSENTIAL) == 50000 &&
                              engine.tier_bid_W(voltclear::PriorityTier::LIFE_SAFETY) == 100000;

    report("priority_strict_clearing_80kW", mode_ok && totals_ok && order_ok && remaining_ok);
}

void test_price_time_fifo_same_tier() {
    voltclear::ClearingEngine engine;
    uint32_t seq = 0;

    // Three Tier-3 EVs with ticks [20, 10, 10].
    // Node 101: tick 20, Node 102: tick 10 (earlier), Node 103: tick 10 (later).
    engine.upsert_verified_frame(
        make_frame(voltclear::FrameType::BID, voltclear::PriorityTier::DEFERRABLE, 101, -10000, 0, 20));
    engine.upsert_verified_frame(
        make_frame(voltclear::FrameType::BID, voltclear::PriorityTier::DEFERRABLE, 102, -10000, 0, 10));
    engine.upsert_verified_frame(
        make_frame(voltclear::FrameType::BID, voltclear::PriorityTier::DEFERRABLE, 103, -10000, 0, 10));

    // Shed all 30 kW and verify order: 102 -> 103 -> 101
    const auto d = engine.evaluate_and_clear(49950, 2000000ULL, seq);

    const bool order_ok = d.clear_commands.size() == 3 &&
                          d.clear_commands[0].node_id == 102 &&
                          d.clear_commands[1].node_id == 103 &&
                          d.clear_commands[2].node_id == 101;
    report("price_time_fifo_within_same_tier", order_ok);
}

void test_partial_fill_and_node_replacement() {
    voltclear::ClearingEngine engine;

    engine.upsert_verified_frame(
        make_frame(voltclear::FrameType::BID, voltclear::PriorityTier::DEFERRABLE, 200, -15000, 0, 10));
    const bool initial_ok = engine.active_node_count() == 1 && engine.total_bid_W() == 15000;

    // Update same node_id -> must replace without doubling totals.
    engine.upsert_verified_frame(
        make_frame(voltclear::FrameType::BID, voltclear::PriorityTier::DEFERRABLE, 200, -25000, 0, 12));
    const bool replaced_ok = engine.active_node_count() == 1 && engine.total_bid_W() == 25000;

    // Explicit withdrawal with power_delta_W == 0 removes node cleanly.
    engine.upsert_verified_frame(
        make_frame(voltclear::FrameType::BID, voltclear::PriorityTier::DEFERRABLE, 200, 0, 0, 12));
    const bool removed_ok = engine.active_node_count() == 0 && engine.total_bid_W() == 0;

    report("node_replacement_and_zero_withdrawal", initial_ok && replaced_ok && removed_ok);
}

void test_tier0_life_safety_hard_lock() {
    voltclear::ClearingEngine engine;
    uint32_t seq = 0;

    engine.upsert_verified_frame(
        make_frame(voltclear::FrameType::BID, voltclear::PriorityTier::LIFE_SAFETY, 1, -100000, 0, 999));
    engine.upsert_verified_frame(
        make_frame(voltclear::FrameType::BID, voltclear::PriorityTier::ESSENTIAL, 2, -20000, 0, 500));
    engine.upsert_verified_frame(
        make_frame(voltclear::FrameType::BID, voltclear::PriorityTier::COMMERCIAL_RESIDENTIAL, 3, -20000, 0, 200));
    engine.upsert_verified_frame(
        make_frame(voltclear::FrameType::BID, voltclear::PriorityTier::DEFERRABLE, 4, -20000, 0, 100));
    engine.upsert_verified_frame(
        make_frame(voltclear::FrameType::ASK, voltclear::PriorityTier::COMMERCIAL_RESIDENTIAL, 5, 10000, -200000, 50));

    // Massive deficit: 10k - 160k - 200k = -350k W need.
    // Available: 10k ASK + 60k Tiers 3,2,1 = 70k W. Remaining = 280k W.
    const auto d = engine.evaluate_and_clear(49920, 2000000ULL, seq);

    const bool ok = d.tier0_preserved &&
                    d.critical_deficit_remaining_W == 280000 &&
                    d.reserves_dispatched_W == 10000 &&
                    d.load_shed_W == 60000 &&
                    engine.tier_bid_W(voltclear::PriorityTier::LIFE_SAFETY) == 100000 &&
                    engine.tier_bid_W(voltclear::PriorityTier::ESSENTIAL) == 0 &&
                    engine.tier_bid_W(voltclear::PriorityTier::COMMERCIAL_RESIDENTIAL) == 0 &&
                    engine.tier_bid_W(voltclear::PriorityTier::DEFERRABLE) == 0;

    report("tier0_life_safety_hard_lock", ok);
}

void test_rocof_ml_bypass_fallback() {
    voltclear::ClearingEngine engine;
    voltclear::AuditLedger ledger;
    uint32_t seq = 0;

    // Node forecasts +50 kW surplus (misleading ML prediction).
    engine.upsert_verified_frame(
        make_frame(voltclear::FrameType::ASK, voltclear::PriorityTier::COMMERCIAL_RESIDENTIAL, 10, 20000, 50000, 10));
    engine.upsert_verified_frame(
        make_frame(voltclear::FrameType::BID, voltclear::PriorityTier::DEFERRABLE, 11, -30000, 0, 20));

    // First sample at 49900 mHz, t = 1,000,000 us
    const auto d0 = engine.evaluate_and_clear(49900, 1000000ULL, seq, &ledger);
    const bool first_balanced = d0.mode == voltclear::ClearingMode::BALANCED;

    // Second sample at 49820 mHz, t = 1,200,000 us -> df = -80 mHz, dt = 0.2 s -> rocof = -400 mHz/s <= -150 mHz/s
    // droop_need = (50000 - 49820) * 200 = 36,000 W
    const auto d1 = engine.evaluate_and_clear(49820, 1200000ULL, seq, &ledger);

    bool logged_droop = false;
    for (const auto& e : ledger.entries()) {
        if (e.action == voltclear::AuditAction::DROOP_FALLBACK) {
            logged_droop = true;
            break;
        }
    }

    const bool ok = first_balanced &&
                    d1.mode == voltclear::ClearingMode::DROOP_FALLBACK &&
                    d1.measured_rocof_mHz_per_s == -400 &&
                    d1.required_balance_W == 36000 &&
                    d1.reserves_dispatched_W == 20000 &&
                    d1.load_shed_W == 16000 &&
                    logged_droop &&
                    ledger.verify_chain();

    report("rocof_ml_bypass_triggers_droop_fallback", ok,
           "mode=" + std::string(voltclear::clearing_mode_to_string(d1.mode)) +
           " rocof=" + std::to_string(d1.measured_rocof_mHz_per_s) +
           " req=" + std::to_string(d1.required_balance_W));
}

void test_process_wire_frame_attack_pipeline() {
    const voltclear::Key256 key = {
        0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88,
        0x99, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF, 0x01,
        0x12, 0x23, 0x34, 0x45, 0x56, 0x67, 0x78, 0x89,
        0x9A, 0xAB, 0xBC, 0xCD, 0xDE, 0xEF, 0xF0, 0x02
    };

    voltclear::ClearingEngine engine;
    voltclear::ReplayGuard guard;
    voltclear::AuditLedger ledger;

    voltclear::VoltFrame valid = make_frame(
        voltclear::FrameType::BID, voltclear::PriorityTier::DEFERRABLE, 500, -22000, 0, 50, 49980, 1000000ULL, 1);
    std::array<uint8_t, voltclear::VOLT_FRAME_SIZE> wire{};
    const auto sign_err = voltclear::sign_and_serialize(valid, key, wire);

    const auto err_ok = engine.process_wire_frame(
        wire.data(), wire.size(), key, guard, ledger, 1000000ULL);
    const bool inserted_ok = engine.active_node_count() == 1 && engine.total_bid_W() == 22000;

    // Tampered frame -> AUTH_TAG_MISMATCH, REJECTED_SPOOF logged, book untouched.
    auto spoof = wire;
    spoof[1] = static_cast<uint8_t>(voltclear::PriorityTier::LIFE_SAFETY);
    const auto err_spoof = engine.process_wire_frame(
        spoof.data(), spoof.size(), key, guard, ledger, 1000500ULL);
    const bool book_unchanged_after_spoof = engine.active_node_count() == 1 && engine.total_bid_W() == 22000;

    // Replayed valid frame -> REPLAY_DETECTED, REJECTED_REPLAY logged, book untouched.
    const auto err_replay = engine.process_wire_frame(
        wire.data(), wire.size(), key, guard, ledger, 1001000ULL);
    const bool book_unchanged_after_replay = engine.active_node_count() == 1 && engine.total_bid_W() == 22000;

    const bool ledger_ok = ledger.size() == 2 &&
                           ledger.entries()[0].action == voltclear::AuditAction::REJECTED_SPOOF &&
                           ledger.entries()[1].action == voltclear::AuditAction::REJECTED_REPLAY &&
                           ledger.verify_chain();

    report("process_wire_frame_blocks_spoof_and_replay",
           sign_err == voltclear::FrameError::OK &&
               err_ok == voltclear::AuthError::OK &&
               inserted_ok &&
               err_spoof == voltclear::AuthError::AUTH_TAG_MISMATCH &&
               book_unchanged_after_spoof &&
               err_replay == voltclear::AuthError::REPLAY_DETECTED &&
               book_unchanged_after_replay &&
               ledger_ok);
}

void test_fault_removes_active_ask() {
    voltclear::ClearingEngine engine;

    engine.upsert_verified_frame(
        make_frame(voltclear::FrameType::ASK, voltclear::PriorityTier::ESSENTIAL, 77, 45000, 10000, 15));
    const bool before_ok = engine.active_node_count() == 1 && engine.total_ask_W() == 45000;

    engine.upsert_verified_frame(
        make_frame(voltclear::FrameType::FAULT, voltclear::PriorityTier::ESSENTIAL, 77, 0, 0, 0, 0));
    const bool after_ok = engine.active_node_count() == 0 &&
                          engine.total_ask_W() == 0 &&
                          engine.total_predicted_delta_W() == 0;

    report("fault_frame_removes_active_ask", before_ok && after_ok);
}

}  // namespace

int main() {
    test_priority_strict_clearing();
    test_price_time_fifo_same_tier();
    test_partial_fill_and_node_replacement();
    test_tier0_life_safety_hard_lock();
    test_rocof_ml_bypass_fallback();
    test_process_wire_frame_attack_pipeline();
    test_fault_removes_active_ask();

    std::cout << "\nSummary: " << g_passed << " passed, " << g_failed << " failed.\n";
    return (g_failed == 0) ? 0 : 1;
}
