#include "volt_frame.hpp"

#include <array>
#include <iostream>

namespace {

void dump_and_verify(const char* label, const voltclear::VoltFrame& frame) {
    std::array<uint8_t, voltclear::VOLT_FRAME_SIZE> wire{};
    const voltclear::FrameError ser_err = voltclear::serialize_frame(frame, wire);
    if (ser_err != voltclear::FrameError::OK) {
        std::cerr << label << ": serialize failed with "
                  << voltclear::frame_error_to_string(ser_err) << '\n';
        return;
    }

    voltclear::VoltFrame round_trip{};
    const voltclear::FrameError deser_err =
        voltclear::deserialize_frame(wire.data(), wire.size(), round_trip);
    if (deser_err != voltclear::FrameError::OK) {
        std::cerr << label << ": deserialize failed with "
                  << voltclear::frame_error_to_string(deser_err) << '\n';
        return;
    }

    std::cout << "=== " << label << " ===\n"
              << voltclear::format_frame_summary(frame) << '\n'
              << "Wire (48 B)    : " << voltclear::to_hex_string(wire) << '\n'
              << "Round-trip     : " << (round_trip == frame ? "OK" : "MISMATCH")
              << "\n\n";
}

}  // namespace

int main() {
    voltclear::VoltFrame hospital{};
    hospital.version = voltclear::PROTOCOL_VERSION;
    hospital.type = voltclear::FrameType::TELEMETRY;
    hospital.priority_tier = voltclear::PriorityTier::LIFE_SAFETY;
    hospital.node_id = 101;
    hospital.timestamp_us = 1735382400123456ULL;
    hospital.freq_mHz = 49850;
    hospital.power_delta_W = -45000;
    hospital.predicted_5s_W = -47200;
    hospital.price_tick = 1000;
    hospital.seq_nonce = 42;
    hospital.auth_tag = {
        0xDE, 0xAD, 0xBE, 0xEF, 0x01, 0x02, 0x03, 0x04,
        0x05, 0x06, 0x07, 0x08, 0xCA, 0xFE, 0xBA, 0xBE
    };

    voltclear::VoltFrame ev_charger{};
    ev_charger.version = voltclear::PROTOCOL_VERSION;
    ev_charger.type = voltclear::FrameType::BID;
    ev_charger.priority_tier = voltclear::PriorityTier::DEFERRABLE;
    ev_charger.node_id = 4096;
    ev_charger.timestamp_us = 1735382400654321ULL;
    ev_charger.freq_mHz = 50012;
    ev_charger.power_delta_W = -22000;
    ev_charger.predicted_5s_W = -18000;
    ev_charger.price_tick = 125;
    ev_charger.seq_nonce = 7;
    ev_charger.auth_tag = {
        0x10, 0x20, 0x30, 0x40, 0x50, 0x60, 0x70, 0x80,
        0x90, 0xA0, 0xB0, 0xC0, 0xD0, 0xE0, 0xF0, 0x01
    };

    dump_and_verify("Tier-0 Hospital TELEMETRY (49.850 Hz)", hospital);
    dump_and_verify("Tier-3 EV Charger BID (-22000 W)", ev_charger);

    return 0;
}
