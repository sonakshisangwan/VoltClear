#ifndef VOLTCLEAR_CLEARING_ENGINE_HPP
#define VOLTCLEAR_CLEARING_ENGINE_HPP

#include "audit_ledger.hpp"
#include "frame_security.hpp"
#include "volt_frame.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <list>
#include <map>
#include <unordered_map>
#include <vector>

namespace voltclear {

struct EngineConfig {
    uint32_t nominal_freq_mHz = 50000;       // 50.000 Hz
    uint32_t droop_trigger_freq_mHz = 49900; // 49.900 Hz (IEGC lower normal bound)
    uint32_t emergency_freq_mHz = 49500;     // 49.500 Hz emergency override
    int32_t rocof_bypass_mHz_per_s = -150;   // -0.150 Hz/s bypass threshold
    int64_t droop_gain_W_per_mHz = 200;      // Linear droop gain (200 kW/Hz)
};

enum class ClearingMode : uint8_t {
    BALANCED = 0,
    PREDICTIVE_CLEAR = 1,
    DROOP_FALLBACK = 2
};

const char* clearing_mode_to_string(ClearingMode mode) noexcept;

struct ClearingDecision {
    ClearingMode mode = ClearingMode::BALANCED;
    int64_t required_balance_W = 0;
    int64_t reserves_dispatched_W = 0;
    int64_t load_shed_W = 0;
    int64_t critical_deficit_remaining_W = 0; // >0 ONLY if reserves + Tiers 3,2,1 are exhausted
    int32_t measured_rocof_mHz_per_s = 0;
    bool tier0_preserved = true;
    std::vector<VoltFrame> clear_commands;
};

struct NodeEntry {
    uint16_t node_id = 0;
    FrameType type = FrameType::ASK; // ASK or BID
    PriorityTier priority_tier = PriorityTier::COMMERCIAL_RESIDENTIAL;
    int64_t power_W = 0;             // Positive magnitude: reserve for ASK, load draw for BID
    int32_t predicted_5s_W = 0;
    uint32_t price_tick = 0;
    uint64_t timestamp_us = 0;
    uint64_t arrival_seq = 0;
};

class ClearingEngine {
public:
    explicit ClearingEngine(EngineConfig cfg = {});

    void upsert_verified_frame(const VoltFrame& frame);

    ClearingDecision evaluate_and_clear(
        uint32_t bus_freq_mHz,
        uint64_t now_us,
        uint32_t& out_seq_counter,
        AuditLedger* ledger = nullptr);

    AuthError process_wire_frame(
        const uint8_t* data,
        std::size_t len,
        const Key256& key,
        ReplayGuard& guard,
        AuditLedger& ledger,
        uint64_t now_us);

    std::size_t active_node_count() const noexcept { return node_index_.size(); }
    int64_t total_ask_W() const noexcept { return total_ask_W_; }
    int64_t total_bid_W() const noexcept { return total_bid_W_; }
    int64_t tier_bid_W(PriorityTier tier) const noexcept;
    int64_t total_predicted_delta_W() const noexcept { return total_predicted_delta_W_; }
    uint32_t last_observed_freq_mHz() const noexcept { return last_observed_freq_mHz_; }

private:
    using TickBook = std::map<uint32_t, std::list<NodeEntry>>;

    struct EntryLocation {
        FrameType book_type = FrameType::ASK;
        PriorityTier tier = PriorityTier::COMMERCIAL_RESIDENTIAL;
        uint32_t price_tick = 0;
        std::list<NodeEntry>::iterator iter;
    };

    void remove_node_from_book(uint16_t node_id) noexcept;
    void update_node_prediction(uint16_t node_id, int32_t new_pred);
    void clear_node_prediction(uint16_t node_id) noexcept;

    EngineConfig cfg_;
    TickBook asks_;
    std::array<TickBook, 4> bids_by_tier_;
    std::unordered_map<uint16_t, EntryLocation> node_index_;
    std::unordered_map<uint16_t, int32_t> predicted_by_node_;

    int64_t total_ask_W_ = 0;
    int64_t total_bid_W_ = 0;
    std::array<int64_t, 4> tier_bid_W_{};
    int64_t total_predicted_delta_W_ = 0;
    uint64_t next_arrival_seq_ = 1;

    bool has_prev_sample_ = false;
    uint32_t last_freq_mHz_ = 50000;
    uint64_t last_sample_us_ = 0;

    uint32_t last_observed_freq_mHz_ = 50000;
    uint64_t last_observed_ts_us_ = 0;
};

}  // namespace voltclear

#endif  // VOLTCLEAR_CLEARING_ENGINE_HPP
