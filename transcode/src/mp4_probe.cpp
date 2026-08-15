#include "mp4_probe.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>

namespace baka::transcode {
namespace {

struct Box {
    std::uint64_t start = 0;
    std::uint64_t size = 0;
    std::uint64_t headerSize = 0;
    std::string type;

    std::uint64_t PayloadStart() const {
        return start + headerSize;
    }

    std::uint64_t End() const {
        return start + size;
    }
};

class Mp4Reader {
public:
    explicit Mp4Reader(const std::string &filePath)
        : stream_(std::filesystem::u8path(filePath), std::ios::binary) {
        if (!stream_) {
            return;
        }
        stream_.seekg(0, std::ios::end);
        const auto end = stream_.tellg();
        if (end > 0) {
            size_ = static_cast<std::uint64_t>(end);
        }
    }

    bool IsOpen() const {
        return stream_.is_open() && size_ >= 8;
    }

    std::uint64_t Size() const {
        return size_;
    }

    bool Read(std::uint64_t offset, void *output, std::size_t length) {
        if (offset > size_ || length > size_ - offset) {
            return false;
        }
        stream_.clear();
        stream_.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
        stream_.read(static_cast<char *>(output), static_cast<std::streamsize>(length));
        return stream_.good() || stream_.gcount() == static_cast<std::streamsize>(length);
    }

    bool ReadU16(std::uint64_t offset, std::uint16_t &value) {
        std::array<unsigned char, 2> bytes{};
        if (!Read(offset, bytes.data(), bytes.size())) {
            return false;
        }
        value = static_cast<std::uint16_t>(
            (static_cast<std::uint16_t>(bytes[0]) << 8U)
            | static_cast<std::uint16_t>(bytes[1]));
        return true;
    }

    bool ReadU32(std::uint64_t offset, std::uint32_t &value) {
        std::array<unsigned char, 4> bytes{};
        if (!Read(offset, bytes.data(), bytes.size())) {
            return false;
        }
        value = (static_cast<std::uint32_t>(bytes[0]) << 24U)
            | (static_cast<std::uint32_t>(bytes[1]) << 16U)
            | (static_cast<std::uint32_t>(bytes[2]) << 8U)
            | static_cast<std::uint32_t>(bytes[3]);
        return true;
    }

    bool ReadU64(std::uint64_t offset, std::uint64_t &value) {
        std::array<unsigned char, 8> bytes{};
        if (!Read(offset, bytes.data(), bytes.size())) {
            return false;
        }
        value = 0;
        for (const auto byte : bytes) {
            value = (value << 8U) | static_cast<std::uint64_t>(byte);
        }
        return true;
    }

    bool ReadBox(std::uint64_t offset, std::uint64_t parentEnd, Box &box) {
        if (offset > parentEnd || parentEnd - offset < 8) {
            return false;
        }
        std::uint32_t size32 = 0;
        std::array<char, 4> type{};
        if (!ReadU32(offset, size32) || !Read(offset + 4, type.data(), type.size())) {
            return false;
        }

        box.start = offset;
        box.headerSize = 8;
        box.type.assign(type.data(), type.size());
        if (size32 == 1) {
            box.headerSize = 16;
            if (!ReadU64(offset + 8, box.size)) {
                return false;
            }
        } else if (size32 == 0) {
            box.size = parentEnd - offset;
        } else {
            box.size = size32;
        }

        return box.size >= box.headerSize
            && box.size <= parentEnd - offset;
    }

private:
    std::ifstream stream_;
    std::uint64_t size_ = 0;
};

std::optional<std::string> CodecForSampleEntry(const std::string &type) {
    if (type == "mp4a") {
        return "aac";
    }
    if (type == "alac") {
        return "alac";
    }
    if (type == "fLaC") {
        return "flac";
    }
    if (type == "Opus") {
        return "opus";
    }
    if (type == "ac-4") {
        return "ac4";
    }
    if (type == "ac-3") {
        return "ac3";
    }
    if (type == "ec-3") {
        return "eac3";
    }
    if (type == "mlpa") {
        return "truehd";
    }
    if (type == "dtsc" || type == "dtse" || type == "dtsh" || type == "dtsl") {
        return "dts";
    }
    if (type == ".mp3" || type == "mp3 ") {
        return "mp3";
    }
    if (
        type == "lpcm" || type == "sowt" || type == "twos"
        || type == "in24" || type == "in32" || type == "fl32" || type == "fl64"
    ) {
        return "pcm_s16le";
    }
    return std::nullopt;
}

std::optional<std::string> FindOriginalEncryptedFormat(
    Mp4Reader &reader,
    const Box &sampleEntry
) {
    // ISO audio sample entries use 28 bytes before their child boxes. Version
    // 1/2 entries append 16/36 bytes respectively.
    const auto payload = sampleEntry.PayloadStart();
    if (sampleEntry.End() - payload < 28) {
        return std::nullopt;
    }
    std::uint16_t version = 0;
    if (!reader.ReadU16(payload + 8, version)) {
        return std::nullopt;
    }
    std::uint64_t childOffset = payload + 28;
    if (version == 1) {
        childOffset += 16;
    } else if (version == 2) {
        childOffset += 36;
    }

    while (childOffset < sampleEntry.End()) {
        Box child;
        if (!reader.ReadBox(childOffset, sampleEntry.End(), child)) {
            break;
        }
        if (child.type == "sinf") {
            auto sinfOffset = child.PayloadStart();
            while (sinfOffset < child.End()) {
                Box sinfChild;
                if (!reader.ReadBox(sinfOffset, child.End(), sinfChild)) {
                    break;
                }
                if (sinfChild.type == "frma" && sinfChild.size >= sinfChild.headerSize + 4) {
                    std::array<char, 4> original{};
                    if (reader.Read(sinfChild.PayloadStart(), original.data(), original.size())) {
                        return CodecForSampleEntry(
                            std::string(original.data(), original.size()));
                    }
                }
                sinfOffset = sinfChild.End();
            }
        }
        childOffset = child.End();
    }
    return std::nullopt;
}

std::optional<std::string> ParseSampleDescription(Mp4Reader &reader, const Box &stsd) {
    const auto payload = stsd.PayloadStart();
    if (stsd.End() - payload < 8) {
        return std::nullopt;
    }
    std::uint32_t entryCount = 0;
    if (!reader.ReadU32(payload + 4, entryCount)) {
        return std::nullopt;
    }

    auto offset = payload + 8;
    for (std::uint32_t index = 0; index < entryCount && offset < stsd.End(); ++index) {
        Box entry;
        if (!reader.ReadBox(offset, stsd.End(), entry)) {
            break;
        }
        auto codec = CodecForSampleEntry(entry.type);
        if (codec.has_value()) {
            return codec;
        }
        if (entry.type == "enca") {
            codec = FindOriginalEncryptedFormat(reader, entry);
            if (codec.has_value()) {
                return codec;
            }
        }
        offset = entry.End();
    }
    return std::nullopt;
}

bool IsContainer(const std::string &type) {
    return type == "moov" || type == "trak" || type == "mdia"
        || type == "minf" || type == "stbl";
}

std::optional<std::string> SearchBoxes(
    Mp4Reader &reader,
    std::uint64_t start,
    std::uint64_t end,
    unsigned int depth
) {
    if (depth > 8) {
        return std::nullopt;
    }
    auto offset = start;
    while (offset < end) {
        Box box;
        if (!reader.ReadBox(offset, end, box)) {
            break;
        }
        if (box.type == "stsd") {
            const auto codec = ParseSampleDescription(reader, box);
            if (codec.has_value()) {
                return codec;
            }
        } else if (IsContainer(box.type)) {
            const auto codec = SearchBoxes(
                reader,
                box.PayloadStart(),
                box.End(),
                depth + 1);
            if (codec.has_value()) {
                return codec;
            }
        }
        offset = box.End();
    }
    return std::nullopt;
}

} // namespace

std::optional<std::string> ProbeMp4AudioCodec(const std::string &filePath) {
    Mp4Reader reader(filePath);
    if (!reader.IsOpen()) {
        return std::nullopt;
    }
    return SearchBoxes(reader, 0, reader.Size(), 0);
}

} // namespace baka::transcode
