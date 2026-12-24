// SHA-256 and HMAC (FIPS 180-4, RFC 2104)
#pragma once

#include <array>
#include <bit>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

using Digest = std::array<uint8_t, 32>;

class Sha256 {
public:
    Sha256& add(std::string_view data) {
        if (data.empty()) return *this;
        size_ += data.size();
        while (!data.empty()) {
            const size_t n = std::min(data.size(), sizeof(block_) - used_);
            std::memcpy(block_ + used_, data.data(), n);
            used_ += n;
            data.remove_prefix(n);
            if (used_ == sizeof(block_)) { transform(); used_ = 0; }
        }
        return *this;
    }

    Digest finish() {
        const uint64_t bits = size_ * 8;
        const char one = '\x80', zero = 0;
        add({&one, 1});
        while (used_ != 56) add({&zero, 1});
        for (int i = 0; i < 8; ++i) block_[56 + i] = static_cast<uint8_t>(bits >> (56 - 8 * i));
        transform();
        Digest out;
        for (size_t i = 0; i < 32; ++i) out[i] = static_cast<uint8_t>(h_[i / 4] >> (24 - 8 * (i % 4)));
        return out;
    }

private:
    void transform() {
        static constexpr uint32_t k[64] = {
            0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be,
            0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa,
            0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85,
            0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
            0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
            0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
        using std::rotr;
        uint32_t w[64];
        for (int i = 0; i < 16; ++i)
            w[i] = uint32_t{block_[4 * i]} << 24 | uint32_t{block_[4 * i + 1]} << 16 | uint32_t{block_[4 * i + 2]} << 8 | block_[4 * i + 3];
        for (int i = 16; i < 64; ++i)
            w[i] = w[i - 16] + (rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ w[i - 15] >> 3) + w[i - 7] +
                   (rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ w[i - 2] >> 10);
        auto [a, b, c, d, e, f, g, h] = h_;
        for (int i = 0; i < 64; ++i) {
            const uint32_t t1 = h + (rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25)) + ((e & f) ^ (~e & g)) + k[i] + w[i];
            const uint32_t t2 = (rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
            h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
        }
        const std::array<uint32_t, 8> add{a, b, c, d, e, f, g, h};
        for (size_t i = 0; i < 8; ++i) h_[i] += add[i];
    }

    std::array<uint32_t, 8> h_{0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    uint8_t block_[64];
    size_t used_{0};
    uint64_t size_{0};
};

inline std::string_view view(const Digest& d) { return {reinterpret_cast<const char*>(d.data()), d.size()}; }

// The key is prepared once, a frame then costs only its own data.
class Hmac {
public:
    explicit Hmac(std::string_view key = {}) {
        char pad[64] = {};
        if (key.size() > sizeof(pad)) std::memcpy(pad, Sha256().add(key).finish().data(), 32);
        else if (!key.empty()) std::memcpy(pad, key.data(), key.size());
        for (char& c : pad) c ^= 0x36;
        inner_.add({pad, sizeof(pad)});
        for (char& c : pad) c ^= 0x36 ^ 0x5c;
        outer_.add({pad, sizeof(pad)});
    }
    Digest operator()(std::string_view a, std::string_view b = {}, std::string_view c = {}) const {
        const Digest d = Sha256(inner_).add(a).add(b).add(c).finish();
        return Sha256(outer_).add(view(d)).finish();
    }

private:
    Sha256 inner_, outer_;
};

// Takes the same time for every wrong value.
inline bool same(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    unsigned char diff = 0;
    for (size_t i = 0; i < a.size(); ++i) diff |= static_cast<unsigned char>(a[i] ^ b[i]);
    return diff == 0;
}
