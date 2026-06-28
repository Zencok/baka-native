#pragma once

#include <cstdint>
#include <cstddef>
#include <vector>

namespace qmc2 {

// TEA cipher (16 rounds, QQ custom double-IV CBC mode)
// Ported from Kotlin tcTeaDecrypt

constexpr int TEA_ROUNDS = 16;
constexpr uint32_t TEA_DELTA = 0x9e3779b9u;
constexpr int SALT_LEN = 2;
constexpr int ZERO_LEN = 7;
constexpr int FIXED_PADDING_LEN = 1 + SALT_LEN + ZERO_LEN; // 10

// Decrypt a TEA-encrypted buffer using QQ's custom double-IV CBC mode.
// Returns empty vector on failure.
std::vector<uint8_t> tcTeaDecrypt(const uint8_t* cipher, size_t cipherLen,
                                   const uint8_t* key16);

} // namespace qmc2
