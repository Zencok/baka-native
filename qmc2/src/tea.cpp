#include "tea.h"
#include <cstring>

namespace qmc2 {

static inline uint32_t readU32BE(const uint8_t* buf, size_t off) {
    return (static_cast<uint32_t>(buf[off]) << 24) |
           (static_cast<uint32_t>(buf[off + 1]) << 16) |
           (static_cast<uint32_t>(buf[off + 2]) << 8) |
           static_cast<uint32_t>(buf[off + 3]);
}

static inline void writeU32BE(uint8_t* buf, size_t off, uint32_t v) {
    buf[off]     = static_cast<uint8_t>((v >> 24) & 0xff);
    buf[off + 1] = static_cast<uint8_t>((v >> 16) & 0xff);
    buf[off + 2] = static_cast<uint8_t>((v >> 8) & 0xff);
    buf[off + 3] = static_cast<uint8_t>(v & 0xff);
}

static inline uint32_t ecbSingleRound(uint32_t value, uint32_t sum,
                                       uint32_t key1, uint32_t key2) {
    uint32_t left  = ((value << 4) + key1);
    uint32_t right = ((value >> 5) + key2);
    uint32_t mid   = (sum + value);
    return left ^ mid ^ right;
}

static void decryptBlock(uint32_t& y, uint32_t& z, const uint32_t keyWords[4]) {
    uint32_t sum = TEA_DELTA * TEA_ROUNDS;
    for (int round = 0; round < TEA_ROUNDS; round++) {
        uint32_t tmp1 = ecbSingleRound(y, sum, keyWords[2], keyWords[3]);
        z -= tmp1;
        uint32_t tmp0 = ecbSingleRound(z, sum, keyWords[0], keyWords[1]);
        y -= tmp0;
        sum -= TEA_DELTA;
    }
}

std::vector<uint8_t> tcTeaDecrypt(const uint8_t* cipher, size_t cipherLen,
                                   const uint8_t* key16) {
    if (cipherLen % 8 != 0 || cipherLen < FIXED_PADDING_LEN) {
        return {};
    }

    uint32_t keyWords[4] = {
        readU32BE(key16, 0),
        readU32BE(key16, 4),
        readU32BE(key16, 8),
        readU32BE(key16, 12),
    };

    std::vector<uint8_t> plain(cipherLen);

    uint32_t iv1Hi = 0, iv1Lo = 0;
    uint32_t iv2Hi = 0, iv2Lo = 0;

    for (size_t off = 0; off < cipherLen; off += 8) {
        uint32_t cHi = readU32BE(cipher, off);
        uint32_t cLo = readU32BE(cipher, off + 4);
        uint32_t xHi = cHi ^ iv2Hi;
        uint32_t xLo = cLo ^ iv2Lo;

        uint32_t dHi = xHi, dLo = xLo;
        decryptBlock(dHi, dLo, keyWords);

        uint32_t pHi = dHi ^ iv1Hi;
        uint32_t pLo = dLo ^ iv1Lo;
        writeU32BE(plain.data(), off, pHi);
        writeU32BE(plain.data(), off + 4, pLo);

        iv1Hi = cHi;
        iv1Lo = cLo;
        iv2Hi = dHi;
        iv2Lo = dLo;
    }

    int padSize = plain[0] & 0x07;
    size_t start = 1 + padSize + SALT_LEN;
    size_t end = cipherLen - ZERO_LEN;

    // Verify zero tail
    for (size_t i = end; i < plain.size(); i++) {
        if (plain[i] != 0) return {};
    }
    if (end <= start) return {};

    return std::vector<uint8_t>(plain.begin() + start, plain.begin() + end);
}

} // namespace qmc2
