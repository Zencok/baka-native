#pragma once

#include <cstdint>
#include <cstddef>
#include <vector>

namespace qmc2 {

class RC4 {
public:
    RC4(const uint8_t* key, size_t keyLen);

    // XOR-derive buf in place
    void derive(uint8_t* buf, size_t len);

private:
    uint8_t generate();

    size_t n_;
    std::vector<uint8_t> state_;
    size_t i_;
    size_t j_;
};

} // namespace qmc2
