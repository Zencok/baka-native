#pragma once

#include <cstdint>
#include <cstddef>
#include <vector>
#include <string>

namespace qmc2 {

// Decrypt an EKey (base64 string) into raw key bytes.
// Returns empty vector on failure.
std::vector<uint8_t> decryptEKey(const std::string& base64Str);

} // namespace qmc2
