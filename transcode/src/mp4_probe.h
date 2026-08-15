#pragma once

#include <optional>
#include <string>

namespace baka::transcode {

// Reads only the ISO-BMFF box index. Audio payload bytes are never decoded.
std::optional<std::string> ProbeMp4AudioCodec(const std::string &filePath);

} // namespace baka::transcode
