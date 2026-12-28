#ifndef VOLTCLEAR_SHA256_HPP
#define VOLTCLEAR_SHA256_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace voltclear::crypto {

constexpr std::size_t SHA256_DIGEST_SIZE = 32;
constexpr std::size_t SHA256_BLOCK_SIZE = 64;

std::array<uint8_t, SHA256_DIGEST_SIZE> sha256(
    const uint8_t* data,
    std::size_t len) noexcept;

std::array<uint8_t, SHA256_DIGEST_SIZE> hmac_sha256(
    const uint8_t* key,
    std::size_t key_len,
    const uint8_t* data,
    std::size_t data_len) noexcept;

bool constant_time_equal(
    const uint8_t* a,
    const uint8_t* b,
    std::size_t len) noexcept;

std::string bytes_to_hex(const uint8_t* data, std::size_t len);

}  // namespace voltclear::crypto

#endif  // VOLTCLEAR_SHA256_HPP
