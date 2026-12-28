#include "audit_ledger.hpp"

#include "sha256.hpp"

namespace voltclear {
namespace {

constexpr void write_be16(uint8_t* dst, uint16_t val) noexcept {
    dst[0] = static_cast<uint8_t>((val >> 8U) & 0xFFU);
    dst[1] = static_cast<uint8_t>(val & 0xFFU);
}

constexpr void write_be32(uint8_t* dst, uint32_t val) noexcept {
    dst[0] = static_cast<uint8_t>((val >> 24U) & 0xFFU);
    dst[1] = static_cast<uint8_t>((val >> 16U) & 0xFFU);
    dst[2] = static_cast<uint8_t>((val >> 8U) & 0xFFU);
    dst[3] = static_cast<uint8_t>(val & 0xFFU);
}

constexpr void write_be64(uint8_t* dst, uint64_t val) noexcept {
    dst[0] = static_cast<uint8_t>((val >> 56U) & 0xFFU);
    dst[1] = static_cast<uint8_t>((val >> 48U) & 0xFFU);
    dst[2] = static_cast<uint8_t>((val >> 40U) & 0xFFU);
    dst[3] = static_cast<uint8_t>((val >> 32U) & 0xFFU);
    dst[4] = static_cast<uint8_t>((val >> 24U) & 0xFFU);
    dst[5] = static_cast<uint8_t>((val >> 16U) & 0xFFU);
    dst[6] = static_cast<uint8_t>((val >> 8U) & 0xFFU);
    dst[7] = static_cast<uint8_t>(val & 0xFFU);
}

}  // namespace

const char* audit_action_to_string(AuditAction action) noexcept {
    switch (action) {
        case AuditAction::CLEAR_DISCHARGE:
            return "CLEAR_DISCHARGE";
        case AuditAction::CLEAR_SHED:
            return "CLEAR_SHED";
        case AuditAction::DROOP_FALLBACK:
            return "DROOP_FALLBACK";
        case AuditAction::REJECTED_SPOOF:
            return "REJECTED_SPOOF";
        case AuditAction::REJECTED_REPLAY:
            return "REJECTED_REPLAY";
    }
    return "UNKNOWN_ACTION";
}

std::array<uint8_t, 32> AuditLedger::compute_entry_hash(const AuditEntry& entry) noexcept {
    // 8 + 8 + 2 + 1 + 1 + 4 + 4 + 32 = 60 bytes deterministic Big-Endian encoding
    std::array<uint8_t, 60> preimage{};
    write_be64(&preimage[0], entry.index);
    write_be64(&preimage[8], entry.timestamp_us);
    write_be16(&preimage[16], entry.node_id);
    preimage[18] = static_cast<uint8_t>(entry.action);
    preimage[19] = entry.priority_tier;
    write_be32(&preimage[20], static_cast<uint32_t>(entry.power_delta_W));
    write_be32(&preimage[24], entry.freq_mHz);
    for (std::size_t i = 0; i < 32; ++i) {
        preimage[28 + i] = entry.prev_hash[i];
    }

    return crypto::sha256(preimage.data(), preimage.size());
}

const AuditEntry& AuditLedger::append(
    uint64_t timestamp_us,
    uint16_t node_id,
    AuditAction action,
    uint8_t priority_tier,
    int32_t power_delta_W,
    uint32_t freq_mHz) {
    AuditEntry entry{};
    entry.index = static_cast<uint64_t>(entries_.size());
    entry.timestamp_us = timestamp_us;
    entry.node_id = node_id;
    entry.action = action;
    entry.priority_tier = priority_tier;
    entry.power_delta_W = power_delta_W;
    entry.freq_mHz = freq_mHz;
    entry.prev_hash = latest_hash();
    entry.entry_hash = compute_entry_hash(entry);

    entries_.push_back(entry);
    return entries_.back();
}

bool AuditLedger::verify_chain(std::size_t* corrupted_index_out) const noexcept {
    std::array<uint8_t, 32> expected_prev{};  // 32 zero bytes (genesis)

    for (std::size_t i = 0; i < entries_.size(); ++i) {
        const AuditEntry& entry = entries_[i];
        if (entry.index != static_cast<uint64_t>(i)) {
            if (corrupted_index_out != nullptr) {
                *corrupted_index_out = i;
            }
            return false;
        }

        if (!crypto::constant_time_equal(entry.prev_hash.data(), expected_prev.data(), 32)) {
            if (corrupted_index_out != nullptr) {
                *corrupted_index_out = i;
            }
            return false;
        }

        const auto expected_hash = compute_entry_hash(entry);
        if (!crypto::constant_time_equal(entry.entry_hash.data(), expected_hash.data(), 32)) {
            if (corrupted_index_out != nullptr) {
                *corrupted_index_out = i;
            }
            return false;
        }

        expected_prev = entry.entry_hash;
    }

    return true;
}

std::array<uint8_t, 32> AuditLedger::latest_hash() const noexcept {
    if (entries_.empty()) {
        return std::array<uint8_t, 32>{};
    }
    return entries_.back().entry_hash;
}

bool AuditLedger::tamper_entry_power_for_test(
    std::size_t index,
    int32_t new_power_delta_W) noexcept {
    if (index >= entries_.size()) {
        return false;
    }
    entries_[index].power_delta_W = new_power_delta_W;
    return true;
}

}  // namespace voltclear
