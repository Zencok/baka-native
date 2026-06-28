#pragma once

#include <cstdint>
#include <cstddef>
#include <vector>
#include <memory>

namespace qmc2 {

class QMC2Decoder {
public:
    explicit QMC2Decoder(const uint8_t* rawKey, size_t keyLen);
    ~QMC2Decoder() = default;

    // Decrypt buf in-place starting at the given file offset
    void decrypt(size_t offset, uint8_t* buf, size_t bufLen);

private:
    enum class Mode { MapL, RC4 };

    void decryptMapL(size_t startOffset, uint8_t* buf, size_t bufLen);
    void decryptRC4(size_t startOffset, uint8_t* buf, size_t bufLen);

    static std::vector<uint8_t> keyCompress(const uint8_t* longKey, size_t keyLen);
    static uint8_t qmc1Transform(const uint8_t* compressedKey, uint8_t value, size_t offset);
    static uint32_t calculateQMCHash(const uint8_t* key, size_t keyLen);
    static int64_t getSegmentKey(int64_t id, int seed, uint32_t hash);

    Mode mode_;
    std::vector<uint8_t> key_;           // raw key (RC4 mode)
    std::vector<uint8_t> compressedKey_; // compressed key (MapL mode)
    std::vector<uint8_t> keyStream_;     // pre-cached RC4 keystream
    uint32_t hash_;

    static constexpr size_t FIRST_SEGMENT_SIZE = 0x80;   // 128
    static constexpr size_t OTHER_SEGMENT_SIZE = 0x1400;  // 5120
    static constexpr size_t RC4_STREAM_CACHE_SIZE = 0x1400 + 512;
    static constexpr size_t V1_KEY_SIZE = 128;
    static constexpr size_t V1_OFFSET_BOUNDARY = 0x7fff;
    static constexpr size_t INDEX_OFFSET = 71214;
};

} // namespace qmc2
