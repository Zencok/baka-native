/**
 * N-API binding for TagLib (version from linked library) — unified audio tag read/write.
 *
 * Exports:
 *   readTags(filePath, options?) → object
 *   writeTags(filePath, tags) → void
 *   taglibVersion → string (e.g. "2.3.1")
 */

#include <napi.h>

#include <taglib.h>
#include <fileref.h>
#include <tfile.h>
#include <tpropertymap.h>
#include <tvariant.h>
#include <mpegfile.h>
#include <id3v2tag.h>
#include <flacfile.h>
#include <flacproperties.h>
#include <mp4file.h>
#include <mp4properties.h>
#include <dsfproperties.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <sstream>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {

#ifdef _WIN32
std::wstring Utf8ToWide(const std::string &utf8) {
    if (utf8.empty()) {
        return std::wstring();
    }
    const int size = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (size <= 0) {
        return std::wstring();
    }
    std::wstring wide(static_cast<size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), wide.data(), size);
    return wide;
}
#endif

TagLib::FileRef OpenFileRef(const std::string &path, bool readAudioProperties) {
#ifdef _WIN32
    const std::wstring wide = Utf8ToWide(path);
    if (wide.empty()) {
        return TagLib::FileRef();
    }
    return TagLib::FileRef(
        wide.c_str(),
        readAudioProperties,
        TagLib::AudioProperties::Average);
#else
    return TagLib::FileRef(
        path.c_str(),
        readAudioProperties,
        TagLib::AudioProperties::Average);
#endif
}

std::string ToUtf8(const TagLib::String &value) {
    return value.to8Bit(true);
}

std::string FirstProperty(const TagLib::PropertyMap &map, const char *key) {
    const auto it = map.find(key);
    if (it == map.end() || it->second.isEmpty()) {
        return {};
    }
    return ToUtf8(it->second.front());
}

std::string JoinProperty(const TagLib::PropertyMap &map, const char *key, const char *sep = ", ") {
    const auto it = map.find(key);
    if (it == map.end() || it->second.isEmpty()) {
        return {};
    }
    std::string out;
    for (const auto &part : it->second) {
        if (!out.empty()) {
            out += sep;
        }
        out += ToUtf8(part);
    }
    return out;
}

void SetOrErase(TagLib::PropertyMap &map, const char *key, const std::string &value) {
    if (value.empty()) {
        map.erase(key);
        return;
    }
    map.replace(key, TagLib::String(value, TagLib::String::UTF8));
}

std::string GuessMimeFromBytes(const TagLib::ByteVector &data) {
    if (data.size() >= 3
        && static_cast<unsigned char>(data[0]) == 0xff
        && static_cast<unsigned char>(data[1]) == 0xd8
        && static_cast<unsigned char>(data[2]) == 0xff) {
        return "image/jpeg";
    }
    if (data.size() >= 8
        && static_cast<unsigned char>(data[0]) == 0x89
        && data[1] == 'P'
        && data[2] == 'N'
        && data[3] == 'G') {
        return "image/png";
    }
    if (data.size() >= 12
        && data.startsWith("RIFF")
        && data.mid(8, 4) == "WEBP") {
        return "image/webp";
    }
    if (data.size() >= 6 && (data.startsWith("GIF87a") || data.startsWith("GIF89a"))) {
        return "image/gif";
    }
    if (data.size() >= 2 && data[0] == 'B' && data[1] == 'M') {
        return "image/bmp";
    }
    return "application/octet-stream";
}

std::string ExtensionOf(const std::string &path) {
    const auto pos = path.find_last_of('.');
    if (pos == std::string::npos) {
        return {};
    }
    std::string ext = path.substr(pos);
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return ext;
}

int BitsPerSample(TagLib::AudioProperties *props, TagLib::File *file) {
    if (!props) {
        return 0;
    }
    if (auto *flac = dynamic_cast<TagLib::FLAC::Properties *>(props)) {
        return flac->bitsPerSample();
    }
    if (auto *mp4 = dynamic_cast<TagLib::MP4::Properties *>(props)) {
        return mp4->bitsPerSample();
    }
    if (auto *dsf = dynamic_cast<TagLib::DSF::Properties *>(props)) {
        return dsf->bitsPerSample();
    }
    (void)file;
    return 0;
}

bool IsLikelyLossless(const std::string &ext, TagLib::File *file, int bitsPerSample) {
    if (bitsPerSample > 0) {
        // Presence of bits-per-sample often indicates PCM/lossless families.
        if (ext == ".flac" || ext == ".wav" || ext == ".wave" || ext == ".aiff"
            || ext == ".aif" || ext == ".ape" || ext == ".wv" || ext == ".dsf"
            || ext == ".dff" || ext == ".tak") {
            return true;
        }
    }
    if (ext == ".flac" || ext == ".wav" || ext == ".wave" || ext == ".aiff"
        || ext == ".aif" || ext == ".ape" || ext == ".wv" || ext == ".dsf"
        || ext == ".dff" || ext == ".tak" || ext == ".alac") {
        return true;
    }
    if (auto *mp4 = dynamic_cast<TagLib::MP4::File *>(file)) {
        if (auto *props = dynamic_cast<TagLib::MP4::Properties *>(mp4->audioProperties())) {
            // 1 == ALAC in TagLib::MP4::Properties::Codec
            return props->codec() == TagLib::MP4::Properties::ALAC;
        }
    }
    return false;
}

std::string ContainerFor(const std::string &ext, TagLib::File *file) {
    if (dynamic_cast<TagLib::MPEG::File *>(file)) {
        return "MPEG";
    }
    if (dynamic_cast<TagLib::MP4::File *>(file)) {
        return "MP4";
    }
    if (dynamic_cast<TagLib::FLAC::File *>(file)) {
        return "FLAC";
    }
    if (!ext.empty() && ext[0] == '.') {
        return ext.substr(1);
    }
    return {};
}

std::string CodecFor(const std::string &ext, TagLib::File *file, bool lossless) {
    if (auto *mp4 = dynamic_cast<TagLib::MP4::File *>(file)) {
        if (auto *props = dynamic_cast<TagLib::MP4::Properties *>(mp4->audioProperties())) {
            switch (props->codec()) {
            case TagLib::MP4::Properties::AAC:
                return "AAC";
            case TagLib::MP4::Properties::ALAC:
                return "ALAC";
            default:
                break;
            }
        }
        return lossless ? "ALAC" : "AAC";
    }
    if (dynamic_cast<TagLib::MPEG::File *>(file)) {
        return "MP3";
    }
    if (dynamic_cast<TagLib::FLAC::File *>(file)) {
        return "FLAC";
    }
    if (ext == ".opus") {
        return "Opus";
    }
    if (ext == ".ogg") {
        return "Vorbis";
    }
    if (ext == ".wma") {
        return "WMA";
    }
    if (!ext.empty() && ext[0] == '.') {
        std::string codec = ext.substr(1);
        std::transform(codec.begin(), codec.end(), codec.begin(), [](unsigned char ch) {
            return static_cast<char>(std::toupper(ch));
        });
        return codec;
    }
    return {};
}

bool SaveFile(TagLib::FileRef &ref, const std::string &ext) {
    TagLib::File *file = ref.file();
    if (!file) {
        return false;
    }
    if (auto *mpeg = dynamic_cast<TagLib::MPEG::File *>(file)) {
        // Match previous app behaviour: prefer ID3v2.3 for broad player support.
        if (auto *id3 = mpeg->ID3v2Tag(true)) {
            id3->removeFrames("SYLT");
        }
        return mpeg->save(
            TagLib::MPEG::File::AllTags,
            TagLib::File::StripOthers,
            TagLib::ID3v2::v3);
    }
    (void)ext;
    return ref.save();
}

Napi::Object BuildPictureObject(Napi::Env env, const TagLib::VariantMap &picture) {
    Napi::Object out = Napi::Object::New(env);
    std::string mime = "application/octet-stream";
    TagLib::ByteVector data;

    for (const auto &entry : picture) {
        const std::string key = ToUtf8(entry.first);
        const TagLib::Variant &value = entry.second;
        if (key == "data" && value.type() == TagLib::Variant::ByteVector) {
            data = value.value<TagLib::ByteVector>();
        } else if (key == "mimeType" && value.type() == TagLib::Variant::String) {
            mime = ToUtf8(value.value<TagLib::String>());
        } else if (key == "description" && value.type() == TagLib::Variant::String) {
            out.Set("description", Napi::String::New(env, ToUtf8(value.value<TagLib::String>())));
        } else if (key == "pictureType" && value.type() == TagLib::Variant::String) {
            out.Set("pictureType", Napi::String::New(env, ToUtf8(value.value<TagLib::String>())));
        }
    }

    if (mime.empty() || mime == "application/octet-stream") {
        mime = GuessMimeFromBytes(data);
    }
    out.Set("format", Napi::String::New(env, mime));
    if (!data.isEmpty()) {
        out.Set(
            "data",
            Napi::Buffer<uint8_t>::Copy(
                env,
                reinterpret_cast<const uint8_t *>(data.data()),
                data.size()));
    } else {
        out.Set("data", Napi::Buffer<uint8_t>::New(env, 0));
    }
    return out;
}

Napi::Value ReadTags(const Napi::CallbackInfo &info) {
    Napi::Env env = info.Env();
    if (info.Length() < 1 || !info[0].IsString()) {
        Napi::TypeError::New(env, "readTags(filePath, options?)").ThrowAsJavaScriptException();
        return env.Null();
    }

    const std::string filePath = info[0].As<Napi::String>().Utf8Value();
    bool skipCovers = false;
    bool readAudio = true;
    if (info.Length() >= 2 && info[1].IsObject()) {
        Napi::Object options = info[1].As<Napi::Object>();
        if (options.Has("skipCovers") && options.Get("skipCovers").IsBoolean()) {
            skipCovers = options.Get("skipCovers").As<Napi::Boolean>().Value();
        }
        if (options.Has("duration") && options.Get("duration").IsBoolean()) {
            // Keep music-metadata-compatible naming: duration:false skips audio props.
            readAudio = options.Get("duration").As<Napi::Boolean>().Value();
        }
    }

    try {
        TagLib::FileRef ref = OpenFileRef(filePath, readAudio);
        if (ref.isNull() || !ref.file()) {
            Napi::Error::New(env, "Failed to open media file").ThrowAsJavaScriptException();
            return env.Null();
        }

        const TagLib::PropertyMap map = ref.properties();
        Napi::Object result = Napi::Object::New(env);

        const std::string title = FirstProperty(map, "TITLE");
        const std::string artist = JoinProperty(map, "ARTIST");
        const std::string album = FirstProperty(map, "ALBUM");
        const std::string albumArtist = JoinProperty(map, "ALBUMARTIST");
        const std::string lyrics = FirstProperty(map, "LYRICS");

        if (!title.empty()) {
            result.Set("title", title);
        }
        if (!artist.empty()) {
            result.Set("artist", artist);
        }
        if (!album.empty()) {
            result.Set("album", album);
        }
        if (!albumArtist.empty()) {
            result.Set("albumArtist", albumArtist);
        }
        if (!lyrics.empty()) {
            result.Set("lyrics", lyrics);
        }

        const std::string ext = ExtensionOf(filePath);
        TagLib::File *file = ref.file();
        result.Set("container", ContainerFor(ext, file));

        if (readAudio && ref.audioProperties()) {
            TagLib::AudioProperties *props = ref.audioProperties();
            const int lengthMs = props->lengthInMilliseconds();
            if (lengthMs > 0) {
                result.Set("duration", static_cast<double>(lengthMs) / 1000.0);
            }
            // TagLib reports bitrate in kb/s; expose bits/s for existing quality mapping.
            if (props->bitrate() > 0) {
                result.Set("bitrate", props->bitrate() * 1000);
            }
            if (props->sampleRate() > 0) {
                result.Set("sampleRate", props->sampleRate());
            }
            if (props->channels() > 0) {
                result.Set("channels", props->channels());
            }
            const int bps = BitsPerSample(props, file);
            if (bps > 0) {
                result.Set("bitsPerSample", bps);
            }
            const bool lossless = IsLikelyLossless(ext, file, bps);
            result.Set("lossless", lossless);
            const std::string codec = CodecFor(ext, file, lossless);
            if (!codec.empty()) {
                result.Set("codec", codec);
            }
        }

        if (!skipCovers) {
            Napi::Array pictures = Napi::Array::New(env);
            uint32_t index = 0;
            for (const auto &picture : ref.complexProperties("PICTURE")) {
                pictures.Set(index++, BuildPictureObject(env, picture));
            }
            if (index > 0) {
                result.Set("pictures", pictures);
            }
        }

        return result;
    } catch (const std::exception &error) {
        Napi::Error::New(env, error.what()).ThrowAsJavaScriptException();
        return env.Null();
    } catch (...) {
        Napi::Error::New(env, "Unknown TagLib read error").ThrowAsJavaScriptException();
        return env.Null();
    }
}

TagLib::ByteVector ReadFileBytes(const std::string &path) {
#ifdef _WIN32
    const std::wstring wide = Utf8ToWide(path);
    FILE *handle = _wfopen(wide.c_str(), L"rb");
#else
    FILE *handle = std::fopen(path.c_str(), "rb");
#endif
    if (!handle) {
        return {};
    }
    if (std::fseek(handle, 0, SEEK_END) != 0) {
        std::fclose(handle);
        return {};
    }
    const long size = std::ftell(handle);
    if (size < 0) {
        std::fclose(handle);
        return {};
    }
    if (std::fseek(handle, 0, SEEK_SET) != 0) {
        std::fclose(handle);
        return {};
    }
    TagLib::ByteVector data(static_cast<unsigned int>(size));
    if (size > 0) {
        const size_t read = std::fread(data.data(), 1, static_cast<size_t>(size), handle);
        data.resize(static_cast<unsigned int>(read));
    }
    std::fclose(handle);
    return data;
}

Napi::Value WriteTags(const Napi::CallbackInfo &info) {
    Napi::Env env = info.Env();
    if (info.Length() < 2 || !info[0].IsString() || !info[1].IsObject()) {
        Napi::TypeError::New(env, "writeTags(filePath, tags)").ThrowAsJavaScriptException();
        return env.Null();
    }

    const std::string filePath = info[0].As<Napi::String>().Utf8Value();
    Napi::Object tags = info[1].As<Napi::Object>();

    try {
        TagLib::FileRef ref = OpenFileRef(filePath, false);
        if (ref.isNull() || !ref.file()) {
            Napi::Error::New(env, "Failed to open media file for writing").ThrowAsJavaScriptException();
            return env.Null();
        }

        TagLib::PropertyMap map = ref.properties();

        if (tags.Has("title") && tags.Get("title").IsString()) {
            SetOrErase(map, "TITLE", tags.Get("title").As<Napi::String>().Utf8Value());
        }
        if (tags.Has("artist") && tags.Get("artist").IsString()) {
            SetOrErase(map, "ARTIST", tags.Get("artist").As<Napi::String>().Utf8Value());
        }
        if (tags.Has("album") && tags.Get("album").IsString()) {
            SetOrErase(map, "ALBUM", tags.Get("album").As<Napi::String>().Utf8Value());
        }
        if (tags.Has("albumArtist") && tags.Get("albumArtist").IsString()) {
            SetOrErase(map, "ALBUMARTIST", tags.Get("albumArtist").As<Napi::String>().Utf8Value());
        }
        if (tags.Has("lyrics")) {
            if (tags.Get("lyrics").IsNull() || tags.Get("lyrics").IsUndefined()) {
                map.erase("LYRICS");
            } else if (tags.Get("lyrics").IsString()) {
                // Replace USLT/LYRICS; SYLT cleared on MPEG save path.
                const std::string lyrics = tags.Get("lyrics").As<Napi::String>().Utf8Value();
                SetOrErase(map, "LYRICS", lyrics);
                if (auto *mpeg = dynamic_cast<TagLib::MPEG::File *>(ref.file())) {
                    if (auto *id3 = mpeg->ID3v2Tag(true)) {
                        id3->removeFrames("SYLT");
                        id3->removeFrames("USLT");
                    }
                }
            }
        }

        const TagLib::PropertyMap rejected = ref.setProperties(map);
        (void)rejected;

        if (tags.Has("clearPictures") && tags.Get("clearPictures").IsBoolean()
            && tags.Get("clearPictures").As<Napi::Boolean>().Value()) {
            ref.setComplexProperties("PICTURE", {});
        }

        if (tags.Has("pictures") && tags.Get("pictures").IsArray()) {
            Napi::Array pictures = tags.Get("pictures").As<Napi::Array>();
            TagLib::List<TagLib::VariantMap> values;
            for (uint32_t i = 0; i < pictures.Length(); i++) {
                Napi::Value itemValue = pictures.Get(i);
                if (!itemValue.IsObject()) {
                    continue;
                }
                Napi::Object item = itemValue.As<Napi::Object>();
                TagLib::ByteVector data;
                std::string mime;

                if (item.Has("path") && item.Get("path").IsString()) {
                    const std::string picturePath = item.Get("path").As<Napi::String>().Utf8Value();
                    data = ReadFileBytes(picturePath);
                    mime = GuessMimeFromBytes(data);
                } else if (item.Has("data") && item.Get("data").IsBuffer()) {
                    Napi::Buffer<uint8_t> buffer = item.Get("data").As<Napi::Buffer<uint8_t>>();
                    data.setData(
                        reinterpret_cast<const char *>(buffer.Data()),
                        static_cast<unsigned int>(buffer.Length()));
                    if (item.Has("mimeType") && item.Get("mimeType").IsString()) {
                        mime = item.Get("mimeType").As<Napi::String>().Utf8Value();
                    } else {
                        mime = GuessMimeFromBytes(data);
                    }
                }

                if (data.isEmpty()) {
                    continue;
                }
                if (mime.empty()) {
                    mime = "image/jpeg";
                }

                TagLib::VariantMap picture;
                picture.insert("data", data);
                picture.insert("mimeType", TagLib::String(mime, TagLib::String::UTF8));
                picture.insert("pictureType", TagLib::String("Front Cover"));
                picture.insert("description", TagLib::String("Cover"));
                values.append(picture);
            }
            if (!values.isEmpty()) {
                ref.setComplexProperties("PICTURE", values);
            }
        }

        const std::string ext = ExtensionOf(filePath);
        // WAV: keep previous app behaviour of not forcing a rewrite when no
        // supported tag container is present; TagLib can still attach Info tags.
        if (ext == ".wav" || ext == ".wave") {
            // Intentionally still save: native TagLib handles WAV better than
            // the previous JS library which skipped save entirely.
        }

        if (!SaveFile(ref, ext)) {
            Napi::Error::New(env, "TagLib failed to save tags").ThrowAsJavaScriptException();
            return env.Null();
        }
        return env.Undefined();
    } catch (const std::exception &error) {
        Napi::Error::New(env, error.what()).ThrowAsJavaScriptException();
        return env.Null();
    } catch (...) {
        Napi::Error::New(env, "Unknown TagLib write error").ThrowAsJavaScriptException();
        return env.Null();
    }
}

std::string LinkedTaglibVersion() {
    std::ostringstream out;
    out << TAGLIB_MAJOR_VERSION << "." << TAGLIB_MINOR_VERSION;
    if (TAGLIB_PATCH_VERSION != 0) {
        out << "." << TAGLIB_PATCH_VERSION;
    }
    return out.str();
}

Napi::Object Init(Napi::Env env, Napi::Object exports) {
    exports.Set("readTags", Napi::Function::New(env, ReadTags));
    exports.Set("writeTags", Napi::Function::New(env, WriteTags));
    exports.Set("taglibVersion", Napi::String::New(env, LinkedTaglibVersion()));
    return exports;
}

} // namespace

NODE_API_MODULE(taglib, Init)
