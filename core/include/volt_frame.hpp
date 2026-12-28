#ifndef VOLTCLEAR_VOLT_FRAME_HPP
#define VOLTCLEAR_VOLT_FRAME_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace voltclear {

constexpr std::size_t VOLT_FRAME_SIZE = 48;
constexpr uint8_t PROTOCOL_VERSION = 1;
constexpr uint32_t MIN_FREQ_MHZ = 40000;
constexpr uint32_t MAX_FREQ_MHZ = 60000;

enum class FrameType : uint8_t {
    TELEMETRY = 0x1,
    BID = 0x2,
    ASK = 0x3,
    CLEAR = 0x4,
    FAULT = 0x5
};

enum class PriorityTier : uint8_t {
    LIFE_SAFETY = 0,
    ESSENTIAL = 1,
    COMMERCIAL_RESIDENTIAL = 2,
    DEFERRABLE = 3
};

enum class FrameError : uint8_t {
    OK = 0,
    INVALID_BUFFER_SIZE,
    UNSUPPORTED_VERSION,
    INVALID_FRAME_TYPE,
    INVALID_PRIORITY_TIER,
    FREQUENCY_OUT_OF_BOUNDS
};

struct VoltFrame {
    uint8_t version = PROTOCOL_VERSION;
    FrameType type = FrameType::TELEMETRY;
    PriorityTier priority_tier = PriorityTier::COMMERCIAL_RESIDENTIAL;
    uint16_t node_id = 0;
    uint64_t timestamp_us = 0;
    uint32_t freq_mHz = 50000;
    int32_t power_delta_W = 0;
    int32_t predicted_5s_W = 0;
    uint32_t price_tick = 0;
    uint32_t seq_nonce = 0;
    std::array<uint8_t, 16> auth_tag{};

    bool operator==(const VoltFrame& other) const noexcept {
        return version == other.version &&
               type == other.type &&
               priority_tier == other.priority_tier &&
               node_id == other.node_id &&
               timestamp_us == other.timestamp_us &&
               freq_mHz == other.freq_mHz &&
               power_delta_W == other.power_delta_W &&
               predicted_5s_W == other.predicted_5s_W &&
               price_tick == other.price_tick &&
               seq_nonce == other.seq_nonce &&
               auth_tag == other.auth_tag;
    }

    bool operator!=(const VoltFrame& other) const noexcept {
        return !(*this == other);
    }
};

FrameError validate_frame(const VoltFrame& frame) noexcept;

FrameError serialize_frame(
    const VoltFrame& frame,
    std::array<uint8_t, VOLT_FRAME_SIZE>& out) noexcept;

FrameError deserialize_frame(
    const uint8_t* data,
    std::size_t len,
    VoltFrame& out) noexcept;

std::string to_hex_string(const std::array<uint8_t, VOLT_FRAME_SIZE>& buf);

std::string format_frame_summary(const VoltFrame& frame);

const char* frame_error_to_string(FrameError err) noexcept;
const char* frame_type_to_string(FrameType type) noexcept;
const char* priority_tier_to_string(PriorityTier tier) noexcept;

}  // namespace voltclear

#endif  // VOLTCLEAR_VOLT_FRAME_HPP
