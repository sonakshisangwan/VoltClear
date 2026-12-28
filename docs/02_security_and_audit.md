# Security & Tamper-Evident Audit (Module 2)

Pure C++17 implementation with zero external cryptographic dependencies, layered directly onto the unchanged 48-byte `VoltFrame` wire layout.

## Threat Model

| Threat | Attack Vector | Mitigation |
|---|---|---|
| **Spoofing / Payload Forgery** | Attacker modifies `priority_tier`, `power_delta_W`, or sends fabricated frames to shed a Hospital load. | Truncated 128-bit **HMAC-SHA256** (RFC 2104) computed over bytes `[0..31]` and stored in `auth_tag[32..47]`. Verified **before** deserialization using `constant_time_equal`. |
| **Replay Attack** | Attacker captures a valid signed frame and retransmits it later to force duplicate dispatch/shedding. | Per-`node_id` **64-packet sliding window** (`ReplayGuard`) tracking `max_seq` and a 64-bit bitmap. Rejects `seq_nonce == 0`, duplicates, and packets older than 64 behind `max_seq`, while tolerating minor out-of-order UDP delivery. |
| **Post-Hoc Billing Tampering** | Operator alters logged power deltas or events after clearing to manipulate settlement records. | Append-only **SHA-256 hash chain** (`AuditLedger`). Each entry commits to all fields (deterministic 60-byte Big-Endian preimage) plus `prev_hash` starting from a 32-byte zero genesis hash. `verify_chain()` pinpoints the first corrupted index. |

## 6-Question Judge Summary

1. **Why HMAC-SHA256 instead of raw SHA-256 or CRC?** CRC detects accidental noise, not adversaries; raw SHA-256 has no secret key. HMAC-SHA256 binds every frame header and payload byte to a shared 256-bit key.
2. **Why truncate to 128 bits?** `VoltFrame` reserves 16 bytes (`[32..47]`) to fit cleanly in a single 48-byte fixed wire frame. 128-bit MAC truncation provides $2^{128}$ forgery resistance per NIST SP 800-107 guidance.
3. **Why authenticate-then-deserialize?** Untrusted bytes are never parsed into fields or accepted into replay state unless the wire HMAC tag matches first.
4. **Why constant-time tag comparison?** Standard `memcmp` short-circuits on the first mismatching byte; bitwise accumulation prevents timing side channels.
5. **Why a 64-bit sliding replay window instead of `seq > last_seq`?** Autonomous microgrid UDP links can reorder adjacent packets; a 64-packet bitmap rejects all duplicates and stale replays while tolerating short reordering bursts.
6. **How is audit integrity verified offline?** Any auditor can replay `verify_chain()` from the zero genesis hash without network connectivity; altering even 1 Watt in any historical entry breaks both that entry's SHA-256 digest and every subsequent `prev_hash` link.
