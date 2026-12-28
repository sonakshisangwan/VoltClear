#include "volt_frame.hpp"

#include <array>
#include <cstdint>
#include <iostream>
#include <limits>
#include <string>

static_assert(voltclear::VOLT_FRAME_SIZE == 48, "VoltFrame wire size must be exactly 48 bytes");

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

voltclear::VoltFrame make_base_frame() {
    voltclear::VoltFrame f{};
    f.version = voltclear::PROTOCOL_VERSION;
    f.type = voltclear::FrameType::TELEMETRY;
    f.priority_tier = voltclear::PriorityTier::LIFE_SAFETY;
    f.node_id = 0x1234;
    f.timestamp_us = 0x0102030405060708ULL;
    f.freq_mHz = 50000;
    f.power_delta_W = 123456;
    f.predicted_5s_W = -54321;
    f.price_tick = 0xCAFEBABEU;
    f.seq_nonce = 0x0000002AU;
    for (std::size_t i = 0; i < f.auth_tag.size(); ++i) {
        f.auth_tag[i] = static_cast<uint8_t>(0xA0U + i);
    }
    return f;
}

void test_wire_size_constant() {
    report("wire_size_is_48_bytes", voltclear::VOLT_FRAME_SIZE == 48);
}

void test_round_trip_all_types_and_tiers() {
    const std::array<voltclear::FrameType, 5> types = {
        voltclear::FrameType::TELEMETRY,
        voltclear::FrameType::BID,
        voltclear::FrameType::ASK,
        voltclear::FrameType::CLEAR,
        voltclear::FrameType::FAULT
    };
    const std::array<voltclear::PriorityTier, 4> tiers = {
        voltclear::PriorityTier::LIFE_SAFETY,
        voltclear::PriorityTier::ESSENTIAL,
        voltclear::PriorityTier::COMMERCIAL_RESIDENTIAL,
        voltclear::PriorityTier::DEFERRABLE
    };

    bool all_ok = true;
    for (const auto type : types) {
        for (const auto tier : tiers) {
            voltclear::VoltFrame original = make_base_frame();
            original.type = type;
            original.priority_tier = tier;
            original.node_id = static_cast<uint16_t>(
                (static_cast<uint16_t>(type) << 8) | static_cast<uint16_t>(tier));

            std::array<uint8_t, voltclear::VOLT_FRAME_SIZE> buf{};
            if (voltclear::serialize_frame(original, buf) != voltclear::FrameError::OK) {
                all_ok = false;
                break;
            }

            voltclear::VoltFrame decoded{};
            if (voltclear::deserialize_frame(buf.data(), buf.size(), decoded) != voltclear::FrameError::OK) {
                all_ok = false;
                break;
            }

            if (original != decoded) {
                all_ok = false;
                break;
            }
        }
    }

    report("round_trip_all_frame_types_and_priority_tiers", all_ok);
}

void test_golden_byte_vector() {
    voltclear::VoltFrame frame{};
    frame.version = 1;
    frame.type = voltclear::FrameType::ASK;                  // 0x3 -> byte 0 = 0x13
    frame.priority_tier = voltclear::PriorityTier::ESSENTIAL; // 0x1 -> byte 1 = 0x01
    frame.node_id = 0xBEEF;                                  // bytes 2..3
    frame.timestamp_us = 0x0123456789ABCDEFULL;              // bytes 4..11
    frame.freq_mHz = 49850;                                  // 0x0000C2BA -> bytes 12..15
    frame.power_delta_W = -250000;                           // 0xFFFC2F70 -> bytes 16..19
    frame.predicted_5s_W = 15000;                            // 0x00003A98 -> bytes 20..23
    frame.price_tick = 0x11223344U;                          // bytes 24..27
    frame.seq_nonce = 0x55667788U;                           // bytes 28..31
    frame.auth_tag = {
        0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77,
        0x88, 0x99, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF
    };                                                       // bytes 32..47

    const std::array<uint8_t, voltclear::VOLT_FRAME_SIZE> expected = {
        // Offset 0: version (1) << 4 | type (3)
        0x13,
        // Offset 1: priority_tier (1)
        0x01,
        // Offset 2..3: node_id (0xBEEF)
        0xBE, 0xEF,
        // Offset 4..11: timestamp_us (0x0123456789ABCDEF)
        0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF,
        // Offset 12..15: freq_mHz (49850 = 0x0000C2BA)
        0x00, 0x00, 0xC2, 0xBA,
        // Offset 16..19: power_delta_W (-250000 = 0xFFFC2F70)
        0xFF, 0xFC, 0x2F, 0x70,
        // Offset 20..23: predicted_5s_W (15000 = 0x00003A98)
        0x00, 0x00, 0x3A, 0x98,
        // Offset 24..27: price_tick (0x11223344)
        0x11, 0x22, 0x33, 0x44,
        // Offset 28..31: seq_nonce (0x55667788)
        0x55, 0x66, 0x77, 0x88,
        // Offset 32..47: auth_tag
        0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77,
        0x88, 0x99, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF
    };

    std::array<uint8_t, voltclear::VOLT_FRAME_SIZE> actual{};
    const auto err = voltclear::serialize_frame(frame, actual);
    report("golden_vector_serialize_ok", err == voltclear::FrameError::OK);

    bool bytes_match = true;
    std::string mismatch;
    for (std::size_t i = 0; i < voltclear::VOLT_FRAME_SIZE; ++i) {
        if (actual[i] != expected[i]) {
            bytes_match = false;
            mismatch = "mismatch at offset " + std::to_string(i);
            break;
        }
    }
    report("golden_vector_exact_big_endian_layout", bytes_match, mismatch);

    voltclear::VoltFrame decoded{};
    const auto derr = voltclear::deserialize_frame(expected.data(), expected.size(), decoded);
    report("golden_vector_deserialize_matches", derr == voltclear::FrameError::OK && decoded == frame);
}

void test_signed_int32_extremes() {
    struct SignedPair {
        int32_t power;
        int32_t predicted;
    };

    const std::array<SignedPair, 4> cases = {{
        {-250000, -1},
        {std::numeric_limits<int32_t>::min(), std::numeric_limits<int32_t>::max()},
        {std::numeric_limits<int32_t>::max(), std::numeric_limits<int32_t>::min()},
        {-1, 0}
    }};

    bool all_ok = true;
    for (const auto& c : cases) {
        voltclear::VoltFrame f = make_base_frame();
        f.power_delta_W = c.power;
        f.predicted_5s_W = c.predicted;

        std::array<uint8_t, voltclear::VOLT_FRAME_SIZE> buf{};
        voltclear::VoltFrame out{};

        if (voltclear::serialize_frame(f, buf) != voltclear::FrameError::OK ||
            voltclear::deserialize_frame(buf.data(), buf.size(), out) != voltclear::FrameError::OK ||
            out.power_delta_W != c.power ||
            out.predicted_5s_W != c.predicted) {
            all_ok = false;
            break;
        }
    }

    report("signed_int32_twos_complement_round_trip", all_ok);
}

void test_error_handling() {
    const voltclear::VoltFrame valid = make_base_frame();
    std::array<uint8_t, voltclear::VOLT_FRAME_SIZE> valid_buf{};
    report("setup_valid_buffer", voltclear::serialize_frame(valid, valid_buf) == voltclear::FrameError::OK);

    voltclear::VoltFrame out{};

    // Wrong buffer lengths: 47 and 49
    std::array<uint8_t, 47> short_buf{};
    std::array<uint8_t, 49> long_buf{};
    report("reject_buffer_len_47",
           voltclear::deserialize_frame(short_buf.data(), short_buf.size(), out) ==
               voltclear::FrameError::INVALID_BUFFER_SIZE);
    report("reject_buffer_len_49",
           voltclear::deserialize_frame(long_buf.data(), long_buf.size(), out) ==
               voltclear::FrameError::INVALID_BUFFER_SIZE);

    // Null pointer
    report("reject_null_pointer",
           voltclear::deserialize_frame(nullptr, voltclear::VOLT_FRAME_SIZE, out) ==
               voltclear::FrameError::INVALID_BUFFER_SIZE);

    // Bad version nibble (version 2)
    auto bad_ver_buf = valid_buf;
    bad_ver_buf[0] = static_cast<uint8_t>((2U << 4) | 0x1U);
    report("reject_bad_version_nibble_2",
           voltclear::deserialize_frame(bad_ver_buf.data(), bad_ver_buf.size(), out) ==
               voltclear::FrameError::UNSUPPORTED_VERSION);

    voltclear::VoltFrame bad_ver_frame = valid;
    bad_ver_frame.version = 2;
    std::array<uint8_t, voltclear::VOLT_FRAME_SIZE> scratch{};
    report("serialize_reject_bad_version_2",
           voltclear::serialize_frame(bad_ver_frame, scratch) ==
               voltclear::FrameError::UNSUPPORTED_VERSION);

    // Invalid frame types: 0x0 and 0xF
    auto bad_type_0 = valid_buf;
    bad_type_0[0] = static_cast<uint8_t>((1U << 4) | 0x0U);
    report("reject_invalid_frame_type_0x0",
           voltclear::deserialize_frame(bad_type_0.data(), bad_type_0.size(), out) ==
               voltclear::FrameError::INVALID_FRAME_TYPE);

    auto bad_type_f = valid_buf;
    bad_type_f[0] = static_cast<uint8_t>((1U << 4) | 0xFU);
    report("reject_invalid_frame_type_0xF",
           voltclear::deserialize_frame(bad_type_f.data(), bad_type_f.size(), out) ==
               voltclear::FrameError::INVALID_FRAME_TYPE);

    // Invalid priority tier: 4
    auto bad_tier_buf = valid_buf;
    bad_tier_buf[1] = 4;
    report("reject_invalid_priority_tier_4",
           voltclear::deserialize_frame(bad_tier_buf.data(), bad_tier_buf.size(), out) ==
               voltclear::FrameError::INVALID_PRIORITY_TIER);

    // Out-of-range frequency on TELEMETRY: 39999 and 60001
    voltclear::VoltFrame low_freq = valid;
    low_freq.freq_mHz = 39999;
    report("reject_telemetry_freq_39999",
           voltclear::serialize_frame(low_freq, scratch) ==
               voltclear::FrameError::FREQUENCY_OUT_OF_BOUNDS);

    voltclear::VoltFrame high_freq = valid;
    high_freq.freq_mHz = 60001;
    report("reject_telemetry_freq_60001",
           voltclear::serialize_frame(high_freq, scratch) ==
               voltclear::FrameError::FREQUENCY_OUT_OF_BOUNDS);

    // Allowed 0 mHz on FAULT frame
    voltclear::VoltFrame fault_zero_hz = valid;
    fault_zero_hz.type = voltclear::FrameType::FAULT;
    fault_zero_hz.freq_mHz = 0;
    report("allow_fault_freq_0_mHz",
           voltclear::serialize_frame(fault_zero_hz, scratch) == voltclear::FrameError::OK &&
               voltclear::deserialize_frame(scratch.data(), scratch.size(), out) ==
                   voltclear::FrameError::OK &&
               out == fault_zero_hz);

    // Disallowed non-zero out-of-bounds frequency on FAULT frame
    voltclear::VoltFrame fault_bad_hz = fault_zero_hz;
    fault_bad_hz.freq_mHz = 39999;
    report("reject_fault_freq_39999",
           voltclear::serialize_frame(fault_bad_hz, scratch) ==
               voltclear::FrameError::FREQUENCY_OUT_OF_BOUNDS);
}

}  // namespace

int main() {
    test_wire_size_constant();
    test_round_trip_all_types_and_tiers();
    test_golden_byte_vector();
    test_signed_int32_extremes();
    test_error_handling();

    std::cout << "\nSummary: " << g_passed << " passed, " << g_failed << " failed.\n";
    return (g_failed == 0) ? 0 : 1;
}
