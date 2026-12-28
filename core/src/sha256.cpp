#include "sha256.hpp"

#include <cstring>
#include <iomanip>
#include <sstream>

namespace voltclear::crypto {
namespace {

constexpr std::array<uint32_t, 64> K = {
    0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U,
    0x3956c25bU, 0x59f111f1U, 0x923f82a4U, 0xab1c5ed5U,
    0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U,
    0x72be5d74U, 0x80deb1feU, 0x9bdc06a7U, 0xc19bf174U,
    0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU,
    0x2de92c6fU, 0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU,
    0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U,
    0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U,
    0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU, 0x53380d13U,
    0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U,
    0xa2bfe8a1U, 0xa81a664bU, 0xc24b8b70U, 0xc76c51a3U,
    0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U,
    0x19a4c116U, 0x1e376c08U, 0x2748774cU, 0x34b0bcb5U,
    0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
    0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U,
    0x90befffaU, 0xa4506cebU, 0xbef9a3f7U, 0xc67178f2U
};

constexpr uint32_t rotr(uint32_t x, uint32_t n) noexcept {
    return (x >> n) | (x << (32U - n));
}

constexpr uint32_t ch(uint32_t x, uint32_t y, uint32_t z) noexcept {
    return (x & y) ^ (~x & z);
}

constexpr uint32_t maj(uint32_t x, uint32_t y, uint32_t z) noexcept {
    return (x & y) ^ (x & z) ^ (y & z);
}

constexpr uint32_t big_sigma0(uint32_t x) noexcept {
    return rotr(x, 2U) ^ rotr(x, 13U) ^ rotr(x, 22U);
}

constexpr uint32_t big_sigma1(uint32_t x) noexcept {
    return rotr(x, 6U) ^ rotr(x, 11U) ^ rotr(x, 25U);
}

constexpr uint32_t small_sigma0(uint32_t x) noexcept {
    return rotr(x, 7U) ^ rotr(x, 18U) ^ (x >> 3U);
}

constexpr uint32_t small_sigma1(uint32_t x) noexcept {
    return rotr(x, 17U) ^ rotr(x, 19U) ^ (x >> 10U);
}

constexpr uint32_t read_be32(const uint8_t* p) noexcept {
    return (static_cast<uint32_t>(p[0]) << 24U) |
           (static_cast<uint32_t>(p[1]) << 16U) |
           (static_cast<uint32_t>(p[2]) << 8U) |
           static_cast<uint32_t>(p[3]);
}

constexpr void write_be32(uint8_t* p, uint32_t v) noexcept {
    p[0] = static_cast<uint8_t>((v >> 24U) & 0xFFU);
    p[1] = static_cast<uint8_t>((v >> 16U) & 0xFFU);
    p[2] = static_cast<uint8_t>((v >> 8U) & 0xFFU);
    p[3] = static_cast<uint8_t>(v & 0xFFU);
}

constexpr void write_be64(uint8_t* p, uint64_t v) noexcept {
    p[0] = static_cast<uint8_t>((v >> 56U) & 0xFFU);
    p[1] = static_cast<uint8_t>((v >> 48U) & 0xFFU);
    p[2] = static_cast<uint8_t>((v >> 40U) & 0xFFU);
    p[3] = static_cast<uint8_t>((v >> 32U) & 0xFFU);
    p[4] = static_cast<uint8_t>((v >> 24U) & 0xFFU);
    p[5] = static_cast<uint8_t>((v >> 16U) & 0xFFU);
    p[6] = static_cast<uint8_t>((v >> 8U) & 0xFFU);
    p[7] = static_cast<uint8_t>(v & 0xFFU);
}

void wipe_bytes(uint8_t* ptr, std::size_t len) noexcept {
    volatile uint8_t* vptr = ptr;
    for (std::size_t i = 0; i < len; ++i) {
        vptr[i] = 0U;
    }
}

class Sha256State {
public:
    Sha256State() noexcept
        : state_{
              0x6a09e667U, 0xbb67ae85U, 0x3c6ef372U, 0xa54ff53aU,
              0x510e527fU, 0x9b05688cU, 0x1f83d9abU, 0x5be0cd19U
          },
          bit_count_(0),
          buf_len_(0),
          buffer_{} {}

    void update(const uint8_t* data, std::size_t len) noexcept {
        if (data == nullptr || len == 0) {
            return;
        }
        bit_count_ += static_cast<uint64_t>(len) * 8ULL;

        std::size_t offset = 0;
        if (buf_len_ > 0) {
            const std::size_t space = SHA256_BLOCK_SIZE - buf_len_;
            const std::size_t take = (len < space) ? len : space;
            std::memcpy(buffer_.data() + buf_len_, data, take);
            buf_len_ += take;
            offset += take;
            if (buf_len_ == SHA256_BLOCK_SIZE) {
                compress(buffer_.data());
                buf_len_ = 0;
            }
        }

        while (offset + SHA256_BLOCK_SIZE <= len) {
            compress(data + offset);
            offset += SHA256_BLOCK_SIZE;
        }

        if (offset < len) {
            const std::size_t rem = len - offset;
            std::memcpy(buffer_.data(), data + offset, rem);
            buf_len_ = rem;
        }
    }

    std::array<uint8_t, SHA256_DIGEST_SIZE> finalize() noexcept {
        buffer_[buf_len_++] = 0x80U;
        if (buf_len_ > 56) {
            while (buf_len_ < SHA256_BLOCK_SIZE) {
                buffer_[buf_len_++] = 0x00U;
            }
            compress(buffer_.data());
            buf_len_ = 0;
        }

        while (buf_len_ < 56) {
            buffer_[buf_len_++] = 0x00U;
        }
        write_be64(buffer_.data() + 56, bit_count_);
        compress(buffer_.data());

        std::array<uint8_t, SHA256_DIGEST_SIZE> digest{};
        for (std::size_t i = 0; i < 8; ++i) {
            write_be32(digest.data() + (i * 4), state_[i]);
        }

        wipe_bytes(buffer_.data(), buffer_.size());
        return digest;
    }

private:
    void compress(const uint8_t* block) noexcept {
        std::array<uint32_t, 64> w{};
        for (std::size_t i = 0; i < 16; ++i) {
            w[i] = read_be32(block + (i * 4));
        }
        for (std::size_t i = 16; i < 64; ++i) {
            w[i] = small_sigma1(w[i - 2]) + w[i - 7] + small_sigma0(w[i - 15]) + w[i - 16];
        }

        uint32_t a = state_[0];
        uint32_t b = state_[1];
        uint32_t c = state_[2];
        uint32_t d = state_[3];
        uint32_t e = state_[4];
        uint32_t f = state_[5];
        uint32_t g = state_[6];
        uint32_t h = state_[7];

        for (std::size_t i = 0; i < 64; ++i) {
            const uint32_t t1 = h + big_sigma1(e) + ch(e, f, g) + K[i] + w[i];
            const uint32_t t2 = big_sigma0(a) + maj(a, b, c);
            h = g;
            g = f;
            f = e;
            e = d + t1;
            d = c;
            c = b;
            b = a;
            a = t1 + t2;
        }

        state_[0] += a;
        state_[1] += b;
        state_[2] += c;
        state_[3] += d;
        state_[4] += e;
        state_[5] += f;
        state_[6] += g;
        state_[7] += h;
    }

    std::array<uint32_t, 8> state_;
    uint64_t bit_count_;
    std::size_t buf_len_;
    std::array<uint8_t, SHA256_BLOCK_SIZE> buffer_;
};

}  // namespace

std::array<uint8_t, SHA256_DIGEST_SIZE> sha256(
    const uint8_t* data,
    std::size_t len) noexcept {
    Sha256State ctx;
    ctx.update(data, len);
    return ctx.finalize();
}

std::array<uint8_t, SHA256_DIGEST_SIZE> hmac_sha256(
    const uint8_t* key,
    std::size_t key_len,
    const uint8_t* data,
    std::size_t data_len) noexcept {
    std::array<uint8_t, SHA256_BLOCK_SIZE> k_block{};
    if (key != nullptr && key_len > 0) {
        if (key_len > SHA256_BLOCK_SIZE) {
            const auto hashed_key = sha256(key, key_len);
            std::memcpy(k_block.data(), hashed_key.data(), hashed_key.size());
        } else {
            std::memcpy(k_block.data(), key, key_len);
        }
    }

    std::array<uint8_t, SHA256_BLOCK_SIZE> ipad{};
    std::array<uint8_t, SHA256_BLOCK_SIZE> opad{};
    for (std::size_t i = 0; i < SHA256_BLOCK_SIZE; ++i) {
        ipad[i] = static_cast<uint8_t>(k_block[i] ^ 0x36U);
        opad[i] = static_cast<uint8_t>(k_block[i] ^ 0x5CU);
    }

    Sha256State inner;
    inner.update(ipad.data(), ipad.size());
    inner.update(data, data_len);
    auto inner_digest = inner.finalize();

    Sha256State outer;
    outer.update(opad.data(), opad.size());
    outer.update(inner_digest.data(), inner_digest.size());
    auto result = outer.finalize();

    wipe_bytes(k_block.data(), k_block.size());
    wipe_bytes(ipad.data(), ipad.size());
    wipe_bytes(opad.data(), opad.size());
    wipe_bytes(inner_digest.data(), inner_digest.size());

    return result;
}

bool constant_time_equal(
    const uint8_t* a,
    const uint8_t* b,
    std::size_t len) noexcept {
    if (len == 0) {
        return true;
    }
    if (a == nullptr || b == nullptr) {
        return false;
    }
    volatile uint8_t diff = 0U;
    for (std::size_t i = 0; i < len; ++i) {
        diff = static_cast<uint8_t>(diff | static_cast<uint8_t>(a[i] ^ b[i]));
    }
    return diff == 0U;
}

std::string bytes_to_hex(const uint8_t* data, std::size_t len) {
    if (data == nullptr || len == 0) {
        return {};
    }
    std::ostringstream oss;
    oss << std::hex << std::setfill('0');
    for (std::size_t i = 0; i < len; ++i) {
        oss << std::setw(2) << static_cast<unsigned int>(data[i]);
    }
    return oss.str();
}

}  // namespace voltclear::crypto
