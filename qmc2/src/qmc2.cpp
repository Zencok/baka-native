#include "qmc2.h"
#include "rc4.h"
#include <cmath>
#include <cstring>
#include <algorithm>

namespace qmc2 {

// --- Static helpers ---

uint32_t QMC2Decoder::calculateQMCHash(const uint8_t* key, size_t keyLen) {
    uint32_t hash = 1;
    for (size_t i = 0; i < keyLen; i++) {
        uint32_t v = key[i] & 0xff;
        if (v == 0) continue;
        // Use uint64_t to avoid overflow before truncating to 32-bit
        uint64_t next64 = static_cast<uint64_t>(hash) * v;
        uint32_t next = static_cast<uint32_t>(next64 & 0xffffffffULL);
        if (next == 0 || next <= hash) break;
        hash = next;
    }
    return hash;
}

int64_t QMC2Decoder::getSegmentKey(int64_t id, int seed, uint32_t hash) {
    if (seed == 0) return 0;
    double denominator = static_cast<double>((id + 1) * seed);
    double result = (static_cast<double>(hash) / denominator) * 100.0;
    return static_cast<int64_t>(std::floor(result));
}

std::vector<uint8_t> QMC2Decoder::keyCompress(const uint8_t* longKey, size_t keyLen) {
    if (keyLen == 0) return {};
    std::vector<uint8_t> result(V1_KEY_SIZE);
    for (size_t i = 0; i < V1_KEY_SIZE; i++) {
        size_t index = (i * i + INDEX_OFFSET) % keyLen;
        uint8_t k = longKey[index];
        int shift = static_cast<int>((index + 4) % 8);
        uint8_t leftShift  = static_cast<uint8_t>((k << shift) & 0xff);
        uint8_t rightShift = static_cast<uint8_t>((k >> shift) & 0xff);
        result[i] = leftShift | rightShift;
    }
    return result;
}

uint8_t QMC2Decoder::qmc1Transform(const uint8_t* compressedKey, uint8_t value, size_t offset) {
    size_t off = offset;
    if (off > V1_OFFSET_BOUNDARY) off %= V1_OFFSET_BOUNDARY;
    return value ^ compressedKey[off % V1_KEY_SIZE];
}

// --- Constructor ---

QMC2Decoder::QMC2Decoder(const uint8_t* rawKey, size_t keyLen)
    : hash_(0) {
    if (keyLen <= 300) {
        mode_ = Mode::MapL;
        compressedKey_ = keyCompress(rawKey, keyLen);
    } else {
        mode_ = Mode::RC4;
        key_.assign(rawKey, rawKey + keyLen);
        hash_ = calculateQMCHash(rawKey, keyLen);

        // Pre-cache RC4 keystream
        keyStream_.resize(RC4_STREAM_CACHE_SIZE, 0);
        RC4 rc4(rawKey, keyLen);
        rc4.derive(keyStream_.data(), RC4_STREAM_CACHE_SIZE);
    }
}

// --- Decrypt entry point ---

void QMC2Decoder::decrypt(size_t offset, uint8_t* buf, size_t bufLen) {
    if (mode_ == Mode::MapL) {
        decryptMapL(offset, buf, bufLen);
    } else {
        decryptRC4(offset, buf, bufLen);
    }
}

// --- MapL mode ---

void QMC2Decoder::decryptMapL(size_t startOffset, uint8_t* buf, size_t bufLen) {
    const uint8_t* ck = compressedKey_.data();
    for (size_t i = 0; i < bufLen; i++) {
        buf[i] = qmc1Transform(ck, buf[i], startOffset + i);
    }
}

// --- RC4 mode ---

void QMC2Decoder::decryptRC4(size_t startOffset, uint8_t* buf, size_t bufLen) {
    const uint8_t* k = key_.data();
    const uint8_t* ks = keyStream_.data();
    size_t n = key_.size();
    uint32_t hash = hash_;
    size_t offset = startOffset;
    size_t position = 0;

    // Process first 128 bytes (header region)
    auto processFirst = [&](uint8_t* data, size_t dataLen, size_t off) {
        for (size_t i = 0; i < dataLen; i++) {
            size_t current = off + i;
            int seed = k[current % n];
            int64_t idx = getSegmentKey(static_cast<int64_t>(current), seed, hash);
            // Handle negative modulo like Kotlin
            int64_t mod = idx % static_cast<int64_t>(n);
            if (mod < 0) mod += static_cast<int64_t>(n);
            size_t keyIdx = static_cast<size_t>(mod);
            data[i] ^= k[keyIdx];
        }
    };

    // Process other segments using cached keystream
    auto processOther = [&](uint8_t* data, size_t dataLen, size_t off) {
        int64_t id = static_cast<int64_t>(off / OTHER_SEGMENT_SIZE);
        size_t blockOffset = off % OTHER_SEGMENT_SIZE;
        int seed = k[static_cast<size_t>(id % static_cast<int64_t>(n))];
        size_t skip = static_cast<size_t>(getSegmentKey(id, seed, hash) & 0x1ff);
        for (size_t i = 0; i < dataLen; i++) {
            size_t streamIdx = skip + blockOffset + i;
            if (streamIdx < keyStream_.size()) {
                data[i] ^= ks[streamIdx];
            }
        }
    };

    // Process first 128 bytes
    if (offset < FIRST_SEGMENT_SIZE) {
        size_t len = std::min(FIRST_SEGMENT_SIZE - offset, bufLen);
        if (len > 0) {
            processFirst(buf + position, len, offset);
            position += len;
            offset += len;
        }
    }

    // Align to segment boundary
    if (offset >= FIRST_SEGMENT_SIZE && offset % OTHER_SEGMENT_SIZE != 0) {
        size_t excess = offset % OTHER_SEGMENT_SIZE;
        size_t alignment = std::min(OTHER_SEGMENT_SIZE - excess, bufLen - position);
        if (alignment > 0) {
            processOther(buf + position, alignment, offset);
            position += alignment;
            offset += alignment;
        }
    }

    // Process remaining full segments
    while (position < bufLen) {
        size_t segment = std::min(OTHER_SEGMENT_SIZE, bufLen - position);
        processOther(buf + position, segment, offset);
        position += segment;
        offset += segment;
    }
}

} // namespace qmc2
