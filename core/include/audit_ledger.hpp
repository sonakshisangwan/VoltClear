#ifndef VOLTCLEAR_AUDIT_LEDGER_HPP
#define VOLTCLEAR_AUDIT_LEDGER_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace voltclear {

enum class AuditAction : uint8_t {
    CLEAR_DISCHARGE = 1,
    CLEAR_SHED = 2,
    DROOP_FALLBACK = 3,
    REJECTED_SPOOF = 4,
    REJECTED_REPLAY = 5
};

const char* audit_action_to_string(AuditAction action) noexcept;

struct AuditEntry {
    uint64_t index = 0;
    uint64_t timestamp_us = 0;
    uint16_t node_id = 0;
    AuditAction action = AuditAction::CLEAR_DISCHARGE;
    uint8_t priority_tier = 0;
    int32_t power_delta_W = 0;
    uint32_t freq_mHz = 0;
    std::array<uint8_t, 32> prev_hash{};
    std::array<uint8_t, 32> entry_hash{};
};

class AuditLedger {
public:
    const AuditEntry& append(
        uint64_t timestamp_us,
        uint16_t node_id,
        AuditAction action,
        uint8_t priority_tier,
        int32_t power_delta_W,
        uint32_t freq_mHz);

    bool verify_chain(std::size_t* corrupted_index_out = nullptr) const noexcept;

    const std::vector<AuditEntry>& entries() const noexcept { return entries_; }
    std::size_t size() const noexcept { return entries_.size(); }
    std::array<uint8_t, 32> latest_hash() const noexcept;

    // Controlled helper strictly for tamper-detection unit tests.
    bool tamper_entry_power_for_test(
        std::size_t index,
        int32_t new_power_delta_W) noexcept;

private:
    static std::array<uint8_t, 32> compute_entry_hash(const AuditEntry& entry) noexcept;

    std::vector<AuditEntry> entries_;
};

}  // namespace voltclear

#endif  // VOLTCLEAR_AUDIT_LEDGER_HPP
