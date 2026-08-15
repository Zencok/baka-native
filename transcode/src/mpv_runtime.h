#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace baka::transcode {

struct MpvTranscodeOptions {
    std::string runtimeDirectory;
    std::string inputPath;
    std::string outputPath;
    std::string format;
    std::string encoder;
    std::string encoderOptions;
    std::uint32_t timeoutMs = 0;
};

std::optional<std::string> ProbeAudioCodecWithMpv(
    const std::string &runtimeDirectory,
    const std::string &inputPath,
    std::uint32_t timeoutMs,
    std::string &error);

bool TranscodeWithMpv(const MpvTranscodeOptions &options, std::string &error);

} // namespace baka::transcode
