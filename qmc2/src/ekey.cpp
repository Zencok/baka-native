#include "ekey.h"
#include "tea.h"
#include <cmath>
#include <cstring>
#include <algorithm>

namespace qmc2 {

// --- Base64 decode ---

static const int B64_DECODE_TABLE[256] = {
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,62,-1,-1,-1,63,
    52,53,54,55,56,57,58,59,60,61,-1,-1,-1,-1,-1,-1,
    -1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9,10,11,12,13,14,
    15,16,17,18,19,20,21,22,23,24,25,-1,-1,-1,-1,-1,
    -1,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,
    41,42,43,44,45,46,47,48,49,50,51,-1,-1,-1,-1,-1,
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
};

static std::vector<uint8_t> base64Decode(const std::string& input) {
    std::vector<uint8_t> result;
    result.reserve((input.size() * 3) / 4);

    uint32_t accum = 0;
    int bits = 0;
    for (char c : input) {
        if (c == '=' || c == '\n' || c == '\r' || c == ' ') continue;
        int val = B64_DECODE_TABLE[static_cast<uint8_t>(c)];
        if (val < 0) continue;
        accum = (accum << 6) | static_cast<uint32_t>(val);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            result.push_back(static_cast<uint8_t>((accum >> bits) & 0xff));
        }
    }
    return result;
}

// --- Simple key generation ---

static std::vector<uint8_t> makeSimpleKey(int len) {
    std::vector<uint8_t> result(len);
    for (int i = 0; i < len; i++) {
        double value = 106.0 + i * 0.1;
        double t = std::tan(value);
        double scaled = std::fabs(t) * 100.0;
        result[i] = static_cast<uint8_t>(static_cast<int>(std::floor(scaled)) & 0xff);
    }
    return result;
}

// --- EKey constants ---

static const char* EKEY_V2_PREFIX = "UVFNdXNpYyBFbmNWMixLZXk6";

static const uint8_t EKEY_V2_KEY1[16] = {
    0x33, 0x38, 0x36, 0x5a, 0x4a, 0x59, 0x21, 0x40,
    0x23, 0x2a, 0x24, 0x25, 0x5e, 0x26, 0x29, 0x28,
};

static const uint8_t EKEY_V2_KEY2[16] = {
    0x2a, 0x2a, 0x23, 0x21, 0x28, 0x23, 0x24, 0x25,
    0x26, 0x5e, 0x61, 0x31, 0x63, 0x5a, 0x2c, 0x54,
};

// --- V1 / V2 decryption ---

static std::vector<uint8_t> decryptEKeyV1(const std::string& base64Str) {
    auto decoded = base64Decode(base64Str);
    if (decoded.size() < 12) return {};

    auto simpleKey = makeSimpleKey(8);

    uint8_t teaKey[16];
    for (int i = 0; i < 8; i++) {
        teaKey[i * 2]     = simpleKey[i];
        teaKey[i * 2 + 1] = decoded[i]; // header byte
    }

    auto recovered = tcTeaDecrypt(decoded.data() + 8, decoded.size() - 8, teaKey);
    if (recovered.empty()) return {};

    // Prepend header (first 8 bytes)
    std::vector<uint8_t> result;
    result.reserve(8 + recovered.size());
    result.insert(result.end(), decoded.begin(), decoded.begin() + 8);
    result.insert(result.end(), recovered.begin(), recovered.end());
    return result;
}

static std::vector<uint8_t> decryptEKeyV2(const std::string& base64Str) {
    std::string payload = base64Str;
    std::string prefix(EKEY_V2_PREFIX);
    if (payload.substr(0, prefix.size()) == prefix) {
        payload = payload.substr(prefix.size());
    }

    auto data = base64Decode(payload);
    if (data.empty()) return {};

    // First TEA layer
    data = tcTeaDecrypt(data.data(), data.size(), EKEY_V2_KEY1);
    if (data.empty()) return {};

    // Second TEA layer
    data = tcTeaDecrypt(data.data(), data.size(), EKEY_V2_KEY2);
    if (data.empty()) return {};

    // Trim trailing zeros
    size_t end = data.size();
    while (end > 0 && data[end - 1] == 0) end--;

    std::string trimmed(data.begin(), data.begin() + end);
    return decryptEKeyV1(trimmed);
}

std::vector<uint8_t> decryptEKey(const std::string& base64Str) {
    std::string prefix(EKEY_V2_PREFIX);
    if (base64Str.substr(0, prefix.size()) == prefix) {
        return decryptEKeyV2(base64Str);
    }
    return decryptEKeyV1(base64Str);
}

} // namespace qmc2
