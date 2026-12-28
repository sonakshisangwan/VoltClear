#include "clearing_engine.hpp"

#include <algorithm>
#include <limits>

namespace voltclear {
namespace {

constexpr int32_t clamp_to_i32(int64_t val) noexcept {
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

constexpr bool is_valid_tier(PriorityTier tier) noexcept {
    return static_cast<uint8_t>(tier) <= static_cast<uint8_t>(PriorityTier::DEFERRABLE);
}

}  // namespace

const char* clearing_mode_to_string(ClearingMode mode) noexcept {
    switch (mode) {
        case ClearingMode::BALANCED:
            return "BALANCED";
        case ClearingMode::PREDICTIVE_CLEAR:
            return "PREDICTIVE_CLEAR";
        case ClearingMode::DROOP_FALLBACK:
            return "DROOP_FALLBACK";
    }
    return "UNKNOWN_MODE";
}

ClearingEngine::ClearingEngine(EngineConfig cfg)
    : cfg_(cfg),
      last_freq_mHz_(cfg.nominal_freq_mHz),
      last_observed_freq_mHz_(cfg.nominal_freq_mHz) {}

int64_t ClearingEngine::tier_bid_W(PriorityTier tier) const noexcept {
    if (!is_valid_tier(tier)) {
        return 0;
    }
    return tier_bid_W_[static_cast<std::size_t>(tier)];
}

void ClearingEngine::update_node_prediction(uint16_t node_id, int32_t new_pred) {
    auto it = predicted_by_node_.find(node_id);
    if (it != predicted_by_node_.end()) {
        total_predicted_delta_W_ -= static_cast<int64_t>(it->second);
        it->second = new_pred;
    } else {
        predicted_by_node_.emplace(node_id, new_pred);
    }
    total_predicted_delta_W_ += static_cast<int64_t>(new_pred);
}

void ClearingEngine::clear_node_prediction(uint16_t node_id) noexcept {
    auto it = predicted_by_node_.find(node_id);
    if (it != predicted_by_node_.end()) {
        total_predicted_delta_W_ -= static_cast<int64_t>(it->second);
        predicted_by_node_.erase(it);
    }
}

void ClearingEngine::remove_node_from_book(uint16_t node_id) noexcept {
    auto idx_it = node_index_.find(node_id);
    if (idx_it == node_index_.end()) {
        return;
    }

    const EntryLocation loc = idx_it->second;
    TickBook& book = (loc.book_type == FrameType::ASK)
                         ? asks_
                         : bids_by_tier_[static_cast<std::size_t>(loc.tier)];

    const int64_t removed_W = loc.iter->power_W;
    if (loc.book_type == FrameType::ASK) {
        total_ask_W_ -= removed_W;
    } else {
        const std::size_t tier_idx = static_cast<std::size_t>(loc.tier);
        total_bid_W_ -= removed_W;
        tier_bid_W_[tier_idx] -= removed_W;
    }

    auto map_it = book.find(loc.price_tick);
    if (map_it != book.end()) {
        map_it->second.erase(loc.iter);
        if (map_it->second.empty()) {
            book.erase(map_it);
        }
    }

    node_index_.erase(idx_it);
}

void ClearingEngine::upsert_verified_frame(const VoltFrame& frame) {
    last_observed_freq_mHz_ = frame.freq_mHz;
    last_observed_ts_us_ = frame.timestamp_us;

    if (!is_valid_tier(frame.priority_tier)) {
        return;
    }

    switch (frame.type) {
        case FrameType::ASK: {
            if (frame.power_delta_W == 0) {
                remove_node_from_book(frame.node_id);
                clear_node_prediction(frame.node_id);
                return;
            }
            if (frame.power_delta_W < 0) {
                return;
            }

            remove_node_from_book(frame.node_id);

            NodeEntry entry{};
            entry.node_id = frame.node_id;
            entry.type = FrameType::ASK;
            entry.priority_tier = frame.priority_tier;
            entry.power_W = static_cast<int64_t>(frame.power_delta_W);
            entry.predicted_5s_W = frame.predicted_5s_W;
            entry.price_tick = frame.price_tick;
            entry.timestamp_us = frame.timestamp_us;
            entry.arrival_seq = next_arrival_seq_++;

            auto& bucket = asks_[entry.price_tick];
            bucket.push_back(entry);
            auto iter = std::prev(bucket.end());

            node_index_[entry.node_id] = EntryLocation{
                FrameType::ASK,
                entry.priority_tier,
                entry.price_tick,
                iter
            };
            total_ask_W_ += entry.power_W;
            update_node_prediction(entry.node_id, entry.predicted_5s_W);
            break;
        }

        case FrameType::BID: {
            if (frame.power_delta_W == 0) {
                remove_node_from_book(frame.node_id);
                clear_node_prediction(frame.node_id);
                return;
            }
            if (frame.power_delta_W > 0) {
                return;
            }

            remove_node_from_book(frame.node_id);

            NodeEntry entry{};
            entry.node_id = frame.node_id;
            entry.type = FrameType::BID;
            entry.priority_tier = frame.priority_tier;
            entry.power_W = -static_cast<int64_t>(frame.power_delta_W);
            entry.predicted_5s_W = frame.predicted_5s_W;
            entry.price_tick = frame.price_tick;
            entry.timestamp_us = frame.timestamp_us;
            entry.arrival_seq = next_arrival_seq_++;

            const std::size_t tier_idx = static_cast<std::size_t>(entry.priority_tier);
            auto& bucket = bids_by_tier_[tier_idx][entry.price_tick];
            bucket.push_back(entry);
            auto iter = std::prev(bucket.end());

            node_index_[entry.node_id] = EntryLocation{
                FrameType::BID,
                entry.priority_tier,
                entry.price_tick,
                iter
            };
            total_bid_W_ += entry.power_W;
            tier_bid_W_[tier_idx] += entry.power_W;
            update_node_prediction(entry.node_id, entry.predicted_5s_W);
            break;
        }

        case FrameType::TELEMETRY: {
            update_node_prediction(frame.node_id, frame.predicted_5s_W);
            break;
        }

        case FrameType::FAULT: {
            auto idx_it = node_index_.find(frame.node_id);
            if (idx_it != node_index_.end() && idx_it->second.book_type == FrameType::ASK) {
                remove_node_from_book(frame.node_id);
            }
            clear_node_prediction(frame.node_id);
            break;
        }

        case FrameType::CLEAR:
            break;
    }
}

ClearingDecision ClearingEngine::evaluate_and_clear(
    uint32_t bus_freq_mHz,
    uint64_t now_us,
    uint32_t& out_seq_counter,
    AuditLedger* ledger) {
    ClearingDecision decision{};

    // 1. Compute RoCoF in mHz/s when a prior sample exists with positive dt.
    if (has_prev_sample_ && now_us > last_sample_us_) {
        const int64_t df_mHz =
            static_cast<int64_t>(bus_freq_mHz) - static_cast<int64_t>(last_freq_mHz_);
        const int64_t dt_us = static_cast<int64_t>(now_us - last_sample_us_);
        const int64_t rocof = (df_mHz * 1000000LL) / dt_us;
        decision.measured_rocof_mHz_per_s = clamp_to_i32(rocof);
    }
    has_prev_sample_ = true;
    last_freq_mHz_ = bus_freq_mHz;
    last_sample_us_ = now_us;

    // 2. Compute current and 5s predicted net balance.
    const int64_t current_net_W = total_ask_W_ - total_bid_W_;
    const int64_t predicted_net_W = current_net_W + total_predicted_delta_W_;
    const int64_t predictive_need_W = std::max<int64_t>(0, -predicted_net_W);

    // 3. Deterministic RoCoF Safety Interlock check.
    const bool rocof_violation =
        (bus_freq_mHz < cfg_.droop_trigger_freq_mHz &&
         decision.measured_rocof_mHz_per_s <= cfg_.rocof_bypass_mHz_per_s);
    const bool emergency_violation = (bus_freq_mHz <= cfg_.emergency_freq_mHz);

    int64_t droop_need_W = 0;
    if (bus_freq_mHz < cfg_.nominal_freq_mHz) {
        droop_need_W =
            static_cast<int64_t>(cfg_.nominal_freq_mHz - bus_freq_mHz) *
            cfg_.droop_gain_W_per_mHz;
    }

    if ((rocof_violation || emergency_violation) && droop_need_W > predictive_need_W) {
        decision.mode = ClearingMode::DROOP_FALLBACK;
        decision.required_balance_W = droop_need_W;
        if (ledger != nullptr) {
            ledger->append(
                now_us,
                0,
                AuditAction::DROOP_FALLBACK,
                0,
                clamp_to_i32(droop_need_W),
                bus_freq_mHz);
        }
    } else if (predictive_need_W > 0) {
        decision.mode = ClearingMode::PREDICTIVE_CLEAR;
        decision.required_balance_W = predictive_need_W;
    } else {
        decision.mode = ClearingMode::BALANCED;
        decision.tier0_preserved = true;
        return decision;
    }

    // 4. Execute strict priority-tiered clearing.
    int64_t remaining_W = decision.required_balance_W;

    // Step A: Dispatch ASKs (reserves), lowest price_tick FIFO first.
    while (remaining_W > 0 && !asks_.empty()) {
        auto map_it = asks_.begin();
        auto& bucket = map_it->second;
        NodeEntry& entry = bucket.front();

        const int64_t taken_W = std::min(remaining_W, entry.power_W);
        entry.power_W -= taken_W;
        total_ask_W_ -= taken_W;
        remaining_W -= taken_W;
        decision.reserves_dispatched_W += taken_W;

        VoltFrame cmd{};
        cmd.version = PROTOCOL_VERSION;
        cmd.type = FrameType::CLEAR;
        cmd.priority_tier = entry.priority_tier;
        cmd.node_id = entry.node_id;
        cmd.timestamp_us = now_us;
        cmd.freq_mHz = bus_freq_mHz;
        cmd.power_delta_W = clamp_to_i32(taken_W);
        cmd.predicted_5s_W = 0;
        cmd.price_tick = entry.price_tick;
        cmd.seq_nonce = ++out_seq_counter;
        decision.clear_commands.push_back(cmd);

        if (ledger != nullptr) {
            ledger->append(
                now_us,
                entry.node_id,
                AuditAction::CLEAR_DISCHARGE,
                static_cast<uint8_t>(entry.priority_tier),
                clamp_to_i32(taken_W),
                bus_freq_mHz);
        }

        if (entry.power_W == 0) {
            const uint16_t cleared_id = entry.node_id;
            node_index_.erase(cleared_id);
            clear_node_prediction(cleared_id);
            bucket.pop_front();
            if (bucket.empty()) {
                asks_.erase(map_it);
            }
        }
    }

    // Step B: Shed BIDs strictly in Tier 3 -> Tier 2 -> Tier 1 order, lowest price_tick FIFO first.
    for (int t = 3; t >= 1 && remaining_W > 0; --t) {
        const std::size_t tier_idx = static_cast<std::size_t>(t);
        TickBook& tier_book = bids_by_tier_[tier_idx];

        while (remaining_W > 0 && !tier_book.empty()) {
            auto map_it = tier_book.begin();
            auto& bucket = map_it->second;
            NodeEntry& entry = bucket.front();

            const int64_t shed_W = std::min(remaining_W, entry.power_W);
            entry.power_W -= shed_W;
            total_bid_W_ -= shed_W;
            tier_bid_W_[tier_idx] -= shed_W;
            remaining_W -= shed_W;
            decision.load_shed_W += shed_W;

            VoltFrame cmd{};
            cmd.version = PROTOCOL_VERSION;
            cmd.type = FrameType::CLEAR;
            cmd.priority_tier = entry.priority_tier;
            cmd.node_id = entry.node_id;
            cmd.timestamp_us = now_us;
            cmd.freq_mHz = bus_freq_mHz;
            cmd.power_delta_W = clamp_to_i32(shed_W);
            cmd.predicted_5s_W = 0;
            cmd.price_tick = entry.price_tick;
            cmd.seq_nonce = ++out_seq_counter;
            decision.clear_commands.push_back(cmd);

            if (ledger != nullptr) {
                ledger->append(
                    now_us,
                    entry.node_id,
                    AuditAction::CLEAR_SHED,
                    static_cast<uint8_t>(entry.priority_tier),
                    clamp_to_i32(shed_W),
                    bus_freq_mHz);
            }

            if (entry.power_W == 0) {
                const uint16_t cleared_id = entry.node_id;
                node_index_.erase(cleared_id);
                clear_node_prediction(cleared_id);
                bucket.pop_front();
                if (bucket.empty()) {
                    tier_book.erase(map_it);
                }
            }
        }
    }

    // Step C: Tier-0 (LIFE_SAFETY) Hard Lock — never touched.
    decision.tier0_preserved = true;
    decision.critical_deficit_remaining_W = remaining_W;
    return decision;
}

AuthError ClearingEngine::process_wire_frame(
    const uint8_t* data,
    std::size_t len,
    const Key256& key,
    ReplayGuard& guard,
    AuditLedger& ledger,
    uint64_t now_us) {
    VoltFrame frame{};
    const AuthError err = authenticate_and_deserialize(data, len, key, guard, frame);

    if (err == AuthError::AUTH_TAG_MISMATCH) {
        ledger.append(now_us, 0, AuditAction::REJECTED_SPOOF, 0, 0, last_observed_freq_mHz_);
        return err;
    }

    if (err == AuthError::REPLAY_DETECTED || err == AuthError::SEQUENCE_ZERO_INVALID) {
        ledger.append(now_us, 0, AuditAction::REJECTED_REPLAY, 0, 0, last_observed_freq_mHz_);
        return err;
    }

    if (err != AuthError::OK) {
        return err;
    }

    upsert_verified_frame(frame);
    return AuthError::OK;
}

}  // namespace voltclear
