#include "frame_security.hpp"

#include "sha256.hpp"

namespace voltclear {

const char* auth_error_to_string(AuthError err) noexcept {
    switch (err) {
        case AuthError::OK:
            return "OK";
        case AuthError::FRAME_INVALID:
            return "FRAME_INVALID";
        case AuthError::AUTH_TAG_MISMATCH:
            return "AUTH_TAG_MISMATCH";
        case AuthError::REPLAY_DETECTED:
            return "REPLAY_DETECTED";
        case AuthError::SEQUENCE_ZERO_INVALID:
            return "SEQUENCE_ZERO_INVALID";
    }
    return "UNKNOWN_AUTH_ERROR";
}

FrameError sign_and_serialize(
    VoltFrame& frame,
    const Key256& key,
    std::array<uint8_t, VOLT_FRAME_SIZE>& out) noexcept {
    const FrameError err = serialize_frame(frame, out);
    if (err != FrameError::OK) {
        return err;
    }

    const auto hmac = crypto::hmac_sha256(
        key.data(), key.size(), out.data(), AUTH_PAYLOAD_SIZE);

    for (std::size_t i = 0; i < AUTH_TAG_SIZE; ++i) {
        frame.auth_tag[i] = hmac[i];
        out[AUTH_PAYLOAD_SIZE + i] = hmac[i];
    }

    return FrameError::OK;
}

bool verify_wire_tag(
    const std::array<uint8_t, VOLT_FRAME_SIZE>& wire_buf,
    const Key256& key) noexcept {
    const auto expected = crypto::hmac_sha256(
        key.data(), key.size(), wire_buf.data(), AUTH_PAYLOAD_SIZE);

    return crypto::constant_time_equal(
        expected.data(), wire_buf.data() + AUTH_PAYLOAD_SIZE, AUTH_TAG_SIZE);
}

AuthError ReplayGuard::check_and_record(uint16_t node_id, uint32_t seq_nonce) noexcept {
    if (seq_nonce == 0U) {
        return AuthError::SEQUENCE_ZERO_INVALID;
    }

    NodeWindow* win_ptr = nullptr;
    try {
        win_ptr = &windows_[node_id];
    } catch (...) {
        return AuthError::FRAME_INVALID;
    }

    NodeWindow& win = *win_ptr;
    if (!win.initialized) {
        win.max_seq = seq_nonce;
        win.bitmap = 1ULL;
        win.initialized = true;
        return AuthError::OK;
    }

    if (seq_nonce > win.max_seq) {
        const uint32_t delta = seq_nonce - win.max_seq;
        if (delta >= 64U) {
            win.bitmap = 1ULL;
        } else {
            win.bitmap = (win.bitmap << delta) | 1ULL;
        }
        win.max_seq = seq_nonce;
        return AuthError::OK;
    }

    const uint32_t diff = win.max_seq - seq_nonce;
    if (diff >= 64U) {
        return AuthError::REPLAY_DETECTED;
    }

    const uint64_t mask = (1ULL << diff);
    if ((win.bitmap & mask) != 0ULL) {
        return AuthError::REPLAY_DETECTED;
    }

    win.bitmap |= mask;
    return AuthError::OK;
}

AuthError authenticate_and_deserialize(
    const uint8_t* data,
    std::size_t len,
    const Key256& key,
    ReplayGuard& guard,
    VoltFrame& out) noexcept {
    if (data == nullptr || len != VOLT_FRAME_SIZE) {
        return AuthError::FRAME_INVALID;
    }

    std::array<uint8_t, VOLT_FRAME_SIZE> wire_buf{};
    for (std::size_t i = 0; i < VOLT_FRAME_SIZE; ++i) {
        wire_buf[i] = data[i];
    }

    if (!verify_wire_tag(wire_buf, key)) {
        return AuthError::AUTH_TAG_MISMATCH;
    }

    VoltFrame candidate{};
    if (deserialize_frame(wire_buf.data(), wire_buf.size(), candidate) != FrameError::OK) {
        return AuthError::FRAME_INVALID;
    }

    const AuthError replay_err = guard.check_and_record(candidate.node_id, candidate.seq_nonce);
    if (replay_err != AuthError::OK) {
        return replay_err;
    }

    out = candidate;
    return AuthError::OK;
}

}  // namespace voltclear
