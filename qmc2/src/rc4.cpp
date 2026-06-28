#include "rc4.h"

namespace qmc2 {

RC4::RC4(const uint8_t* key, size_t keyLen)
    : n_(keyLen), state_(keyLen), i_(0), j_(0) {
    for (size_t i = 0; i < n_; i++) {
        state_[i] = static_cast<uint8_t>(i & 0xff);
    }
    size_t j = 0;
    for (size_t i = 0; i < n_; i++) {
        j = (j + state_[i] + key[i % n_]) % n_;
        uint8_t tmp = state_[i];
        state_[i] = state_[j];
        state_[j] = tmp;
    }
}

uint8_t RC4::generate() {
    i_ = (i_ + 1) % n_;
    j_ = (j_ + state_[i_]) % n_;
    uint8_t tmp = state_[i_];
    state_[i_] = state_[j_];
    state_[j_] = tmp;
    size_t index = (static_cast<size_t>(state_[i_]) + state_[j_]) % n_;
    return state_[index];
}

void RC4::derive(uint8_t* buf, size_t len) {
    for (size_t k = 0; k < len; k++) {
        buf[k] ^= generate();
    }
}

} // namespace qmc2
