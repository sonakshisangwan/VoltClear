#ifndef VOLTCLEAR_FRAME_SECURITY_HPP
#define VOLTCLEAR_FRAME_SECURITY_HPP

#include "volt_frame.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <unordered_map>

namespace voltclear {

using Key256 = std::array<uint8_t, 32>;

constexpr std::size_t AUTH_PAYLOAD_SIZE = 32;
constexpr std::size_t AUTH_TAG_SIZE = 16;

enum class AuthError : uint8_t {
    OK = 0,
    FRAME_INVALID,
    AUTH_TAG_MISMATCH,
    REPLAY_DETECTED,
    SEQUENCE_ZERO_INVALID
};

const char* auth_error_to_string(AuthError err) noexcept;

FrameError sign_and_serialize(
    VoltFrame& frame,
    const Key256& key,
    std::array<uint8_t, VOLT_FRAME_SIZE>& out) noexcept;

bool verify_wire_tag(
    const std::array<uint8_t, VOLT_FRAME_SIZE>& wire_buf,
    const Key256& key) noexcept;

class ReplayGuard {
public:
    struct NodeWindow {
        uint32_t max_seq = 0;
        uint64_t bitmap = 0;
        bool initialized = false;
    };

    AuthError check_and_record(uint16_t node_id, uint32_t seq_nonce) noexcept;

    std::size_t tracked_nodes() const noexcept { return windows_.size(); }

private:
    std::unordered_map<uint16_t, NodeWindow> windows_;
};

AuthError authenticate_and_deserialize(
    const uint8_t* data,
    std::size_t len,
    const Key256& key,
    ReplayGuard& guard,
    VoltFrame& out) noexcept;

}  // namespace voltclear

#endif  // VOLTCLEAR_FRAME_SECURITY_HPP
