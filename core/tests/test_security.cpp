#include "audit_ledger.hpp"
#include "frame_security.hpp"
#include "sha256.hpp"

#include <array>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <string>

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

voltclear::Key256 make_test_key(uint8_t seed) {
    voltclear::Key256 key{};
    for (std::size_t i = 0; i < key.size(); ++i) {
        key[i] = static_cast<uint8_t>(seed + i);
    }
    return key;
}

voltclear::VoltFrame make_sample_frame(uint16_t node_id, uint32_t seq_nonce) {
    voltclear::VoltFrame frame{};
    frame.version = voltclear::PROTOCOL_VERSION;
    frame.type = voltclear::FrameType::BID;
    frame.priority_tier = voltclear::PriorityTier::DEFERRABLE;
    frame.node_id = node_id;
    frame.timestamp_us = 1735382400123456ULL;
    frame.freq_mHz = 49920;
    frame.power_delta_W = -22000;
    frame.predicted_5s_W = -18000;
    frame.price_tick = 250;
    frame.seq_nonce = seq_nonce;
    return frame;
}

void test_sha256_fips_vectors() {
    const auto empty_digest = voltclear::crypto::sha256(nullptr, 0);
    const std::string empty_hex =
        voltclear::crypto::bytes_to_hex(empty_digest.data(), empty_digest.size());
    report("sha256_fips_empty_string",
           empty_hex == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855",
           empty_hex);

    const char* abc = "abc";
    const auto abc_digest = voltclear::crypto::sha256(
        reinterpret_cast<const uint8_t*>(abc), std::strlen(abc));
    const std::string abc_hex =
        voltclear::crypto::bytes_to_hex(abc_digest.data(), abc_digest.size());
    report("sha256_fips_abc",
           abc_hex == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
           abc_hex);
}

void test_hmac_sha256_rfc4231_vector() {
    const char* key = "Jefe";
    const char* data = "what do ya want for nothing?";
    const auto mac = voltclear::crypto::hmac_sha256(
        reinterpret_cast<const uint8_t*>(key),
        std::strlen(key),
        reinterpret_cast<const uint8_t*>(data),
        std::strlen(data));
    const std::string mac_hex = voltclear::crypto::bytes_to_hex(mac.data(), mac.size());
    report("hmac_sha256_rfc4231_case2",
           mac_hex == "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843",
           mac_hex);
}

void test_sign_verify_round_trip() {
    const auto key = make_test_key(0x10);
    voltclear::VoltFrame original = make_sample_frame(42, 1);
    std::array<uint8_t, voltclear::VOLT_FRAME_SIZE> wire{};

    const auto ser_err = voltclear::sign_and_serialize(original, key, wire);
    report("sign_and_serialize_ok", ser_err == voltclear::FrameError::OK);

    report("verify_wire_tag_ok", voltclear::verify_wire_tag(wire, key));

    voltclear::ReplayGuard guard;
    voltclear::VoltFrame decoded{};
    const auto auth_err = voltclear::authenticate_and_deserialize(
        wire.data(), wire.size(), key, guard, decoded);
    report("authenticate_and_deserialize_round_trip",
           auth_err == voltclear::AuthError::OK && decoded == original);
}

void test_tamper_and_wrong_key_detection() {
    const auto key = make_test_key(0x20);
    const auto wrong_key = make_test_key(0x99);
    voltclear::VoltFrame frame = make_sample_frame(7, 1);
    std::array<uint8_t, voltclear::VOLT_FRAME_SIZE> wire{};
    report("setup_signed_frame_for_tamper",
           voltclear::sign_and_serialize(frame, key, wire) == voltclear::FrameError::OK);

    // Flip 1 bit in power_delta_W (byte 19)
    {
        auto tampered = wire;
        tampered[19] ^= 0x01U;
        voltclear::ReplayGuard guard;
        voltclear::VoltFrame out{};
        const auto err = voltclear::authenticate_and_deserialize(
            tampered.data(), tampered.size(), key, guard, out);
        report("reject_tampered_power_delta_byte_19",
               err == voltclear::AuthError::AUTH_TAG_MISMATCH);
    }

    // Flip 1 bit in priority_tier (byte 1)
    {
        auto tampered = wire;
        tampered[1] ^= 0x01U;
        voltclear::ReplayGuard guard;
        voltclear::VoltFrame out{};
        const auto err = voltclear::authenticate_and_deserialize(
            tampered.data(), tampered.size(), key, guard, out);
        report("reject_tampered_priority_tier_byte_1",
               err == voltclear::AuthError::AUTH_TAG_MISMATCH);
    }

    // Flip 1 bit in auth_tag (byte 40)
    {
        auto tampered = wire;
        tampered[40] ^= 0x01U;
        voltclear::ReplayGuard guard;
        voltclear::VoltFrame out{};
        const auto err = voltclear::authenticate_and_deserialize(
            tampered.data(), tampered.size(), key, guard, out);
        report("reject_tampered_auth_tag_byte_40",
               err == voltclear::AuthError::AUTH_TAG_MISMATCH);
    }

    // Wrong key
    {
        voltclear::ReplayGuard guard;
        voltclear::VoltFrame out{};
        const auto err = voltclear::authenticate_and_deserialize(
            wire.data(), wire.size(), wrong_key, guard, out);
        report("reject_wrong_key",
               err == voltclear::AuthError::AUTH_TAG_MISMATCH);
    }
}

void test_replay_guard() {
    voltclear::ReplayGuard guard;

    // Monotonic sequence (1, 2, 3) passes
    report("replay_monotonic_1_2_3",
           guard.check_and_record(1, 1) == voltclear::AuthError::OK &&
               guard.check_and_record(1, 2) == voltclear::AuthError::OK &&
               guard.check_and_record(1, 3) == voltclear::AuthError::OK);

    // Exact duplicate (2 again) rejected
    report("replay_reject_duplicate_2",
           guard.check_and_record(1, 2) == voltclear::AuthError::REPLAY_DETECTED);

    // Minor out-of-order within window (1, 5, 3, 4) passes; duplicate 3 rejected
    voltclear::ReplayGuard ooo_guard;
    const bool ooo_ok =
        ooo_guard.check_and_record(10, 1) == voltclear::AuthError::OK &&
        ooo_guard.check_and_record(10, 5) == voltclear::AuthError::OK &&
        ooo_guard.check_and_record(10, 3) == voltclear::AuthError::OK &&
        ooo_guard.check_and_record(10, 4) == voltclear::AuthError::OK;
    report("replay_allow_out_of_order_1_5_3_4", ooo_ok);
    report("replay_reject_duplicate_3_after_ooo",
           ooo_guard.check_and_record(10, 3) == voltclear::AuthError::REPLAY_DETECTED);

    // Stale packet older than 64 behind max_seq (send 100, then send 35)
    voltclear::ReplayGuard stale_guard;
    const bool init_100 = stale_guard.check_and_record(20, 100) == voltclear::AuthError::OK;
    report("replay_reject_stale_seq_35_behind_100",
           init_100 && stale_guard.check_and_record(20, 35) == voltclear::AuthError::REPLAY_DETECTED);

    // Independent nodes (node 1 and node 2 both using seq 1)
    voltclear::ReplayGuard multi_node_guard;
    report("replay_independent_nodes_same_seq_1",
           multi_node_guard.check_and_record(1, 1) == voltclear::AuthError::OK &&
               multi_node_guard.check_and_record(2, 1) == voltclear::AuthError::OK);

    // Seq 0 invalid
    report("replay_reject_seq_zero",
           multi_node_guard.check_and_record(1, 0) == voltclear::AuthError::SEQUENCE_ZERO_INVALID);
}

void test_audit_ledger() {
    voltclear::AuditLedger ledger;
    ledger.append(1000, 101, voltclear::AuditAction::CLEAR_DISCHARGE, 0, 50000, 49950);
    ledger.append(1001, 202, voltclear::AuditAction::CLEAR_SHED, 3, -22000, 49910);
    ledger.append(1002, 303, voltclear::AuditAction::CLEAR_DISCHARGE, 1, 15000, 50005);
    ledger.append(1003, 404, voltclear::AuditAction::DROOP_FALLBACK, 2, -8000, 49700);
    ledger.append(1004, 505, voltclear::AuditAction::REJECTED_SPOOF, 0, -90000, 49500);

    std::size_t bad_idx = 999;
    report("audit_ledger_valid_chain_5_entries",
           ledger.size() == 5 && ledger.verify_chain(&bad_idx));

    // Tamper with power_delta_W by 1 Watt on entry index 2
    const int32_t original_power = ledger.entries()[2].power_delta_W;
    report("setup_tamper_entry_2_by_1W",
           ledger.tamper_entry_power_for_test(2, original_power + 1));

    bad_idx = 999;
    const bool valid_after_tamper = ledger.verify_chain(&bad_idx);
    report("audit_ledger_detects_tamper_at_index_2",
           !valid_after_tamper && bad_idx == 2,
           "bad_idx=" + std::to_string(bad_idx));
}

}  // namespace

int main() {
    test_sha256_fips_vectors();
    test_hmac_sha256_rfc4231_vector();
    test_sign_verify_round_trip();
    test_tamper_and_wrong_key_detection();
    test_replay_guard();
    test_audit_ledger();

    std::cout << "\nSummary: " << g_passed << " passed, " << g_failed << " failed.\n";
    return (g_failed == 0) ? 0 : 1;
}
