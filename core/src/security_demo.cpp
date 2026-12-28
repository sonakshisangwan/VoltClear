#include "audit_ledger.hpp"
#include "frame_security.hpp"
#include "sha256.hpp"

#include <array>
#include <iostream>

int main() {
    const voltclear::Key256 cluster_key = {
        0x4A, 0x7F, 0x19, 0xC2, 0x88, 0x51, 0x3D, 0xE6,
        0x0B, 0x94, 0x6E, 0x22, 0xF1, 0x5A, 0x83, 0x47,
        0x2C, 0xD0, 0x77, 0x14, 0x9E, 0x63, 0xB8, 0x05,
        0xCE, 0x31, 0x54, 0xAA, 0x79, 0x12, 0xDF, 0x60
    };

    voltclear::ReplayGuard guard;
    voltclear::AuditLedger ledger;

    // 1. Valid EV Charger packet -> sign, verify, accept, and log
    voltclear::VoltFrame ev_frame{};
    ev_frame.version = voltclear::PROTOCOL_VERSION;
    ev_frame.type = voltclear::FrameType::BID;
    ev_frame.priority_tier = voltclear::PriorityTier::DEFERRABLE;
    ev_frame.node_id = 4096;
    ev_frame.timestamp_us = 1735382400100000ULL;
    ev_frame.freq_mHz = 49940;
    ev_frame.power_delta_W = -22000;
    ev_frame.predicted_5s_W = -18000;
    ev_frame.price_tick = 125;
    ev_frame.seq_nonce = 1;

    std::array<uint8_t, voltclear::VOLT_FRAME_SIZE> ev_wire{};
    if (voltclear::sign_and_serialize(ev_frame, cluster_key, ev_wire) != voltclear::FrameError::OK) {
        std::cerr << "Failed to sign EV frame.\n";
        return 1;
    }

    voltclear::VoltFrame received{};
    const auto err1 = voltclear::authenticate_and_deserialize(
        ev_wire.data(), ev_wire.size(), cluster_key, guard, received);
    std::cout << "[EVENT 1] Valid EV Charger BID   -> "
              << voltclear::auth_error_to_string(err1) << '\n';
    if (err1 == voltclear::AuthError::OK) {
        ledger.append(received.timestamp_us,
                      received.node_id,
                      voltclear::AuditAction::CLEAR_SHED,
                      static_cast<uint8_t>(received.priority_tier),
                      received.power_delta_W,
                      received.freq_mHz);
    }

    // 2. Spoofed Hospital shed attack -> mutate priority_tier byte (offset 1) to LIFE_SAFETY (0)
    auto spoof_wire = ev_wire;
    spoof_wire[1] = static_cast<uint8_t>(voltclear::PriorityTier::LIFE_SAFETY);
    const auto err2 = voltclear::authenticate_and_deserialize(
        spoof_wire.data(), spoof_wire.size(), cluster_key, guard, received);
    std::cout << "[EVENT 2] Spoofed Hospital Shed  -> "
              << voltclear::auth_error_to_string(err2) << '\n';
    if (err2 == voltclear::AuthError::AUTH_TAG_MISMATCH) {
        ledger.append(1735382400200000ULL,
                      4096,
                      voltclear::AuditAction::REJECTED_SPOOF,
                      static_cast<uint8_t>(voltclear::PriorityTier::LIFE_SAFETY),
                      -22000,
                      49940);
    }

    // 3. Replay attack -> resend the exact earlier valid EV Charger frame
    const auto err3 = voltclear::authenticate_and_deserialize(
        ev_wire.data(), ev_wire.size(), cluster_key, guard, received);
    std::cout << "[EVENT 3] Replayed EV Charger    -> "
              << voltclear::auth_error_to_string(err3) << '\n';
    if (err3 == voltclear::AuthError::REPLAY_DETECTED) {
        ledger.append(1735382400300000ULL,
                      4096,
                      voltclear::AuditAction::REJECTED_REPLAY,
                      static_cast<uint8_t>(voltclear::PriorityTier::DEFERRABLE),
                      -22000,
                      49940);
    }

    // Print the SHA-256 hash chain
    std::cout << "\n=== Tamper-Evident Audit Ledger (" << ledger.size() << " entries) ===\n";
    for (const auto& entry : ledger.entries()) {
        std::cout << "Index " << entry.index
                  << " | Action: " << voltclear::audit_action_to_string(entry.action)
                  << " | Node: " << entry.node_id
                  << " | Tier: " << static_cast<unsigned int>(entry.priority_tier)
                  << " | Power: " << entry.power_delta_W << " W"
                  << " | Freq: " << entry.freq_mHz << " mHz\n"
                  << "  prev_hash : "
                  << voltclear::crypto::bytes_to_hex(entry.prev_hash.data(), entry.prev_hash.size())
                  << '\n'
                  << "  entry_hash: "
                  << voltclear::crypto::bytes_to_hex(entry.entry_hash.data(), entry.entry_hash.size())
                  << '\n';
    }

    std::size_t corrupted_idx = 0;
    const bool chain_ok = ledger.verify_chain(&corrupted_idx);
    std::cout << "\nverify_chain() == " << (chain_ok ? "PASS" : "FAIL");
    if (!chain_ok) {
        std::cout << " (corrupted index: " << corrupted_idx << ")";
    }
    std::cout << '\n';

    return chain_ok ? 0 : 1;
}
