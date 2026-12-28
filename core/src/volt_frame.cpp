#include "volt_frame.hpp"

#include <iomanip>
#include <limits>
#include <sstream>

namespace voltclear {
namespace {

constexpr void write_be16(uint8_t* dst, uint16_t val) noexcept {
    dst[0] = static_cast<uint8_t>((val >> 8) & 0xFFU);
    dst[1] = static_cast<uint8_t>(val & 0xFFU);
}

constexpr void write_be32(uint8_t* dst, uint32_t val) noexcept {
    dst[0] = static_cast<uint8_t>((val >> 24) & 0xFFU);
    dst[1] = static_cast<uint8_t>((val >> 16) & 0xFFU);
    dst[2] = static_cast<uint8_t>((val >> 8) & 0xFFU);
    dst[3] = static_cast<uint8_t>(val & 0xFFU);
}

constexpr void write_be64(uint8_t* dst, uint64_t val) noexcept {
    dst[0] = static_cast<uint8_t>((val >> 56) & 0xFFU);
    dst[1] = static_cast<uint8_t>((val >> 48) & 0xFFU);
    dst[2] = static_cast<uint8_t>((val >> 40) & 0xFFU);
    dst[3] = static_cast<uint8_t>((val >> 32) & 0xFFU);
    dst[4] = static_cast<uint8_t>((val >> 24) & 0xFFU);
    dst[5] = static_cast<uint8_t>((val >> 16) & 0xFFU);
    dst[6] = static_cast<uint8_t>((val >> 8) & 0xFFU);
    dst[7] = static_cast<uint8_t>(val & 0xFFU);
}

constexpr uint16_t read_be16(const uint8_t* src) noexcept {
    return static_cast<uint16_t>(
        (static_cast<uint16_t>(src[0]) << 8) |
        static_cast<uint16_t>(src[1]));
}

constexpr uint32_t read_be32(const uint8_t* src) noexcept {
    return (static_cast<uint32_t>(src[0]) << 24) |
           (static_cast<uint32_t>(src[1]) << 16) |
           (static_cast<uint32_t>(src[2]) << 8) |
           static_cast<uint32_t>(src[3]);
}

constexpr uint64_t read_be64(const uint8_t* src) noexcept {
    return (static_cast<uint64_t>(src[0]) << 56) |
           (static_cast<uint64_t>(src[1]) << 48) |
           (static_cast<uint64_t>(src[2]) << 40) |
           (static_cast<uint64_t>(src[3]) << 32) |
           (static_cast<uint64_t>(src[4]) << 24) |
           (static_cast<uint64_t>(src[5]) << 16) |
           (static_cast<uint64_t>(src[6]) << 8) |
           static_cast<uint64_t>(src[7]);
}

constexpr uint32_t i32_to_u32(int32_t v) noexcept {
    return static_cast<uint32_t>(v);
}

constexpr int32_t u32_to_i32(uint32_t u) noexcept {
    return (u <= static_cast<uint32_t>(std::numeric_limits<int32_t>::max()))
               ? static_cast<int32_t>(u)
               : static_cast<int32_t>(
                     u - static_cast<uint32_t>(std::numeric_limits<int32_t>::max()) - 1U) +
                     std::numeric_limits<int32_t>::min();
}

constexpr bool is_valid_frame_type(FrameType type) noexcept {
    const uint8_t raw = static_cast<uint8_t>(type);
    return raw >= static_cast<uint8_t>(FrameType::TELEMETRY) &&
           raw <= static_cast<uint8_t>(FrameType::FAULT);
}

constexpr bool is_valid_priority_tier(PriorityTier tier) noexcept {
    return static_cast<uint8_t>(tier) <= static_cast<uint8_t>(PriorityTier::DEFERRABLE);
}

}  // namespace

FrameError validate_frame(const VoltFrame& frame) noexcept {
    if (frame.version != PROTOCOL_VERSION) {
        return FrameError::UNSUPPORTED_VERSION;
    }
    if (!is_valid_frame_type(frame.type)) {
        return FrameError::INVALID_FRAME_TYPE;
    }
    if (!is_valid_priority_tier(frame.priority_tier)) {
        return FrameError::INVALID_PRIORITY_TIER;
    }
    if (frame.type == FrameType::FAULT && frame.freq_mHz == 0U) {
        return FrameError::OK;
    }
    if (frame.freq_mHz < MIN_FREQ_MHZ || frame.freq_mHz > MAX_FREQ_MHZ) {
        return FrameError::FREQUENCY_OUT_OF_BOUNDS;
    }
    return FrameError::OK;
}

FrameError serialize_frame(
    const VoltFrame& frame,
    std::array<uint8_t, VOLT_FRAME_SIZE>& out) noexcept {
    const FrameError err = validate_frame(frame);
    if (err != FrameError::OK) {
        return err;
    }

    const uint8_t version_nibble = static_cast<uint8_t>((frame.version & 0x0FU) << 4);
    const uint8_t type_nibble = static_cast<uint8_t>(static_cast<uint8_t>(frame.type) & 0x0FU);
    out[0] = static_cast<uint8_t>(version_nibble | type_nibble);
    out[1] = static_cast<uint8_t>(frame.priority_tier);

    write_be16(&out[2], frame.node_id);
    write_be64(&out[4], frame.timestamp_us);
    write_be32(&out[12], frame.freq_mHz);
    write_be32(&out[16], i32_to_u32(frame.power_delta_W));
    write_be32(&out[20], i32_to_u32(frame.predicted_5s_W));
    write_be32(&out[24], frame.price_tick);
    write_be32(&out[28], frame.seq_nonce);

    for (std::size_t i = 0; i < frame.auth_tag.size(); ++i) {
        out[32 + i] = frame.auth_tag[i];
    }

    return FrameError::OK;
}

FrameError deserialize_frame(
    const uint8_t* data,
    std::size_t len,
    VoltFrame& out) noexcept {
    if (data == nullptr || len != VOLT_FRAME_SIZE) {
        return FrameError::INVALID_BUFFER_SIZE;
    }

    VoltFrame candidate{};
    candidate.version = static_cast<uint8_t>((data[0] >> 4) & 0x0FU);
    candidate.type = static_cast<FrameType>(data[0] & 0x0FU);
    candidate.priority_tier = static_cast<PriorityTier>(data[1]);
    candidate.node_id = read_be16(&data[2]);
    candidate.timestamp_us = read_be64(&data[4]);
    candidate.freq_mHz = read_be32(&data[12]);
    candidate.power_delta_W = u32_to_i32(read_be32(&data[16]));
    candidate.predicted_5s_W = u32_to_i32(read_be32(&data[20]));
    candidate.price_tick = read_be32(&data[24]);
    candidate.seq_nonce = read_be32(&data[28]);

    for (std::size_t i = 0; i < candidate.auth_tag.size(); ++i) {
        candidate.auth_tag[i] = data[32 + i];
    }

    const FrameError err = validate_frame(candidate);
    if (err != FrameError::OK) {
        return err;
    }

    out = candidate;
    return FrameError::OK;
}

std::string to_hex_string(const std::array<uint8_t, VOLT_FRAME_SIZE>& buf) {
    std::ostringstream oss;
    oss << std::hex << std::setfill('0');
    for (std::size_t i = 0; i < buf.size(); ++i) {
        if (i > 0) {
            oss << ' ';
        }
        oss << std::setw(2) << static_cast<unsigned int>(buf[i]);
    }
    return oss.str();
}

std::string format_frame_summary(const VoltFrame& frame) {
    std::ostringstream oss;
    const uint32_t hz_whole = frame.freq_mHz / 1000U;
    const uint32_t hz_frac = frame.freq_mHz % 1000U;

    oss << "Version        : " << static_cast<unsigned int>(frame.version) << '\n'
        << "Type           : " << frame_type_to_string(frame.type)
        << " (0x" << std::hex << static_cast<unsigned int>(static_cast<uint8_t>(frame.type))
        << std::dec << ")\n"
        << "Priority Tier  : " << static_cast<unsigned int>(static_cast<uint8_t>(frame.priority_tier))
        << " (" << priority_tier_to_string(frame.priority_tier) << ")\n"
        << "Node ID        : " << frame.node_id << '\n'
        << "Timestamp (us) : " << frame.timestamp_us << '\n'
        << "Frequency      : " << frame.freq_mHz << " mHz ("
        << hz_whole << '.' << std::setw(3) << std::setfill('0') << hz_frac << " Hz)\n"
        << "Power Delta    : " << frame.power_delta_W << " W\n"
        << "Predicted 5s   : " << frame.predicted_5s_W << " W\n"
        << "Price Tick     : " << frame.price_tick << '\n'
        << "Seq Nonce      : " << frame.seq_nonce << '\n'
        << "Auth Tag       : " << std::hex << std::setfill('0');

    for (std::size_t i = 0; i < frame.auth_tag.size(); ++i) {
        if (i > 0) {
            oss << ' ';
        }
        oss << std::setw(2) << static_cast<unsigned int>(frame.auth_tag[i]);
    }

    return oss.str();
}

const char* frame_error_to_string(FrameError err) noexcept {
    switch (err) {
        case FrameError::OK:
            return "OK";
        case FrameError::INVALID_BUFFER_SIZE:
            return "INVALID_BUFFER_SIZE";
        case FrameError::UNSUPPORTED_VERSION:
            return "UNSUPPORTED_VERSION";
        case FrameError::INVALID_FRAME_TYPE:
            return "INVALID_FRAME_TYPE";
        case FrameError::INVALID_PRIORITY_TIER:
            return "INVALID_PRIORITY_TIER";
        case FrameError::FREQUENCY_OUT_OF_BOUNDS:
            return "FREQUENCY_OUT_OF_BOUNDS";
    }
    return "UNKNOWN_ERROR";
}

const char* frame_type_to_string(FrameType type) noexcept {
    switch (type) {
        case FrameType::TELEMETRY:
            return "TELEMETRY";
        case FrameType::BID:
            return "BID";
        case FrameType::ASK:
            return "ASK";
        case FrameType::CLEAR:
            return "CLEAR";
        case FrameType::FAULT:
            return "FAULT";
    }
    return "INVALID";
}

const char* priority_tier_to_string(PriorityTier tier) noexcept {
    switch (tier) {
        case PriorityTier::LIFE_SAFETY:
            return "LIFE_SAFETY";
        case PriorityTier::ESSENTIAL:
            return "ESSENTIAL";
        case PriorityTier::COMMERCIAL_RESIDENTIAL:
            return "COMMERCIAL_RESIDENTIAL";
        case PriorityTier::DEFERRABLE:
            return "DEFERRABLE";
    }
    return "INVALID";
}

}  // namespace voltclear
