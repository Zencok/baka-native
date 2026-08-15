#include "mpv_runtime.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace baka::transcode {
namespace {

struct mpv_handle;

struct MpvEvent {
    int eventId;
    int error;
    std::uint64_t replyUserdata;
    void *data;
};

struct MpvEventEndFile {
    int reason;
    int error;
    std::int64_t playlistEntryId;
    std::int64_t playlistInsertId;
    int playlistInsertNumEntries;
};

constexpr int kMpvEventNone = 0;
constexpr int kMpvEventShutdown = 1;
constexpr int kMpvEventEndFile = 7;
constexpr int kMpvEventFileLoaded = 8;
constexpr int kMpvEndFileReasonEof = 0;
constexpr double kEventPollSeconds = 0.2;

#ifdef _WIN32
using LibraryHandle = HMODULE;

std::wstring Utf8ToWide(const std::string &utf8) {
    if (utf8.empty()) {
        return {};
    }
    const int size = MultiByteToWideChar(
        CP_UTF8,
        MB_ERR_INVALID_CHARS,
        utf8.data(),
        static_cast<int>(utf8.size()),
        nullptr,
        0);
    if (size <= 0) {
        return {};
    }
    std::wstring wide(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(
        CP_UTF8,
        MB_ERR_INVALID_CHARS,
        utf8.data(),
        static_cast<int>(utf8.size()),
        wide.data(),
        size);
    return wide;
}

LibraryHandle OpenLibrary(const std::filesystem::path &libraryPath) {
    return LoadLibraryW(libraryPath.c_str());
}

void *FindSymbol(LibraryHandle library, const char *name) {
    return reinterpret_cast<void *>(GetProcAddress(library, name));
}
#else
using LibraryHandle = void *;

LibraryHandle OpenLibrary(const std::filesystem::path &libraryPath) {
    return dlopen(libraryPath.c_str(), RTLD_NOW | RTLD_LOCAL);
}

void *FindSymbol(LibraryHandle library, const char *name) {
    return dlsym(library, name);
}
#endif

struct MpvApi {
    using Create = mpv_handle *(*)();
    using Initialize = int (*)(mpv_handle *);
    using TerminateDestroy = void (*)(mpv_handle *);
    using ErrorString = const char *(*)(int);
    using SetOptionString = int (*)(mpv_handle *, const char *, const char *);
    using GetPropertyString = char *(*)(mpv_handle *, const char *);
    using Free = void (*)(void *);
    using Command = int (*)(mpv_handle *, const char *const *);
    using RequestLogMessages = int (*)(mpv_handle *, const char *);
    using WaitEvent = MpvEvent *(*)(mpv_handle *, double);

    LibraryHandle library = nullptr;
    Create create = nullptr;
    Initialize initialize = nullptr;
    TerminateDestroy terminateDestroy = nullptr;
    ErrorString errorString = nullptr;
    SetOptionString setOptionString = nullptr;
    GetPropertyString getPropertyString = nullptr;
    Free free = nullptr;
    Command command = nullptr;
    RequestLogMessages requestLogMessages = nullptr;
    WaitEvent waitEvent = nullptr;
};

std::mutex gApiMutex;
MpvApi gApi;
std::string gLoadedRuntimeDirectory;

template<typename T>
bool LoadFunction(
    LibraryHandle library,
    const char *name,
    T &function,
    std::string &error
) {
    function = reinterpret_cast<T>(FindSymbol(library, name));
    if (function) {
        return true;
    }
    error = std::string("libmpv is missing export ") + name;
    return false;
}

std::filesystem::path LibraryPath(const std::string &runtimeDirectory) {
    const auto root = std::filesystem::u8path(runtimeDirectory);
#ifdef _WIN32
    return root / L"libmpv-2.dll";
#elif defined(__APPLE__)
    return root / "lib" / "libmpv.2.dylib";
#else
    return root / "lib" / "libmpv.so.2";
#endif
}

MpvApi *LoadApi(const std::string &runtimeDirectory, std::string &error) {
    std::lock_guard<std::mutex> lock(gApiMutex);
    if (gApi.library) {
        if (gLoadedRuntimeDirectory != runtimeDirectory) {
            error = "libmpv is already loaded from another runtime directory";
            return nullptr;
        }
        return &gApi;
    }

    const auto libraryPath = LibraryPath(runtimeDirectory);
    const auto library = OpenLibrary(libraryPath);
    if (!library) {
        error = "failed to load libmpv from " + libraryPath.u8string();
        return nullptr;
    }

    MpvApi candidate;
    candidate.library = library;
    if (
        !LoadFunction(library, "mpv_create", candidate.create, error)
        || !LoadFunction(library, "mpv_initialize", candidate.initialize, error)
        || !LoadFunction(
            library,
            "mpv_terminate_destroy",
            candidate.terminateDestroy,
            error)
        || !LoadFunction(library, "mpv_error_string", candidate.errorString, error)
        || !LoadFunction(
            library,
            "mpv_set_option_string",
            candidate.setOptionString,
            error)
        || !LoadFunction(
            library,
            "mpv_get_property_string",
            candidate.getPropertyString,
            error)
        || !LoadFunction(library, "mpv_free", candidate.free, error)
        || !LoadFunction(library, "mpv_command", candidate.command, error)
        || !LoadFunction(
            library,
            "mpv_request_log_messages",
            candidate.requestLogMessages,
            error)
        || !LoadFunction(library, "mpv_wait_event", candidate.waitEvent, error)
    ) {
        return nullptr;
    }

    gApi = candidate;
    gLoadedRuntimeDirectory = runtimeDirectory;
    return &gApi;
}

std::string MpvError(MpvApi &api, int code, const std::string &context) {
    const char *message = api.errorString(code);
    return context + ": " + (message ? message : "unknown libmpv error");
}

bool SetOption(
    MpvApi &api,
    mpv_handle *handle,
    const std::string &name,
    const std::string &value,
    std::string &error
) {
    const int code = api.setOptionString(handle, name.c_str(), value.c_str());
    if (code >= 0) {
        return true;
    }
    error = MpvError(api, code, "libmpv option " + name + "=" + value);
    return false;
}

bool SetBaseOptions(MpvApi &api, mpv_handle *handle, std::string &error) {
    static const std::vector<std::pair<std::string, std::string>> options = {
        {"config", "no"},
        {"load-scripts", "no"},
        {"terminal", "no"},
        {"input-default-bindings", "no"},
        {"input-vo-keyboard", "no"},
        {"osc", "no"},
        {"video", "no"},
        {"audio-display", "no"},
        {"autoload-files", "no"},
    };
    for (const auto &option : options) {
        if (!SetOption(api, handle, option.first, option.second, error)) {
            return false;
        }
    }
    return true;
}

class MpvHandleGuard {
public:
    MpvHandleGuard(MpvApi &api, mpv_handle *handle)
        : api_(api), handle_(handle) {}

    ~MpvHandleGuard() {
        if (handle_) {
            api_.terminateDestroy(handle_);
        }
    }

private:
    MpvApi &api_;
    mpv_handle *handle_;
};

bool InitializeAndLoad(
    MpvApi &api,
    mpv_handle *handle,
    const std::string &inputPath,
    std::string &error
) {
    const int initializeCode = api.initialize(handle);
    if (initializeCode < 0) {
        error = MpvError(api, initializeCode, "libmpv initialization failed");
        return false;
    }
    api.requestLogMessages(handle, "error");
    const char *command[] = {"loadfile", inputPath.c_str(), "replace", nullptr};
    const int loadCode = api.command(handle, command);
    if (loadCode < 0) {
        error = MpvError(api, loadCode, "libmpv could not open the file");
        return false;
    }
    return true;
}

bool TimedOut(
    const std::chrono::steady_clock::time_point &started,
    std::uint32_t timeoutMs
) {
    return std::chrono::steady_clock::now() - started
        > std::chrono::milliseconds(timeoutMs);
}

} // namespace

std::optional<std::string> ProbeAudioCodecWithMpv(
    const std::string &runtimeDirectory,
    const std::string &inputPath,
    std::uint32_t timeoutMs,
    std::string &error
) {
    MpvApi *api = LoadApi(runtimeDirectory, error);
    if (!api) {
        return std::nullopt;
    }
    mpv_handle *handle = api->create();
    if (!handle) {
        error = "libmpv instance could not be created";
        return std::nullopt;
    }
    MpvHandleGuard guard(*api, handle);
    if (
        !SetBaseOptions(*api, handle, error)
        || !SetOption(*api, handle, "pause", "yes", error)
        || !SetOption(*api, handle, "ao", "null", error)
        || !SetOption(*api, handle, "vo", "null", error)
        || !InitializeAndLoad(*api, handle, inputPath, error)
    ) {
        return std::nullopt;
    }

    const auto started = std::chrono::steady_clock::now();
    for (;;) {
        if (TimedOut(started, timeoutMs)) {
            error = "libmpv probe timed out";
            return std::nullopt;
        }
        MpvEvent *event = api->waitEvent(handle, kEventPollSeconds);
        if (!event || event->eventId == kMpvEventNone) {
            continue;
        }
        if (event->eventId == kMpvEventFileLoaded) {
            char *value = api->getPropertyString(handle, "audio-codec-name");
            if (!value || !*value) {
                if (value) {
                    api->free(value);
                }
                error = "libmpv did not report an audio codec";
                return std::nullopt;
            }
            std::string codec(value);
            api->free(value);
            return codec;
        }
        if (event->eventId == kMpvEventEndFile) {
            const auto *endFile = static_cast<MpvEventEndFile *>(event->data);
            const int code = endFile ? endFile->error : event->error;
            error = MpvError(*api, code, "libmpv probe ended before file load");
            return std::nullopt;
        }
        if (event->eventId == kMpvEventShutdown) {
            error = "libmpv shut down during probe";
            return std::nullopt;
        }
    }
}

bool TranscodeWithMpv(const MpvTranscodeOptions &options, std::string &error) {
    MpvApi *api = LoadApi(options.runtimeDirectory, error);
    if (!api) {
        return false;
    }
    mpv_handle *handle = api->create();
    if (!handle) {
        error = "libmpv instance could not be created";
        return false;
    }
    MpvHandleGuard guard(*api, handle);
    if (
        !SetBaseOptions(*api, handle, error)
        || !SetOption(*api, handle, "o", options.outputPath, error)
        || !SetOption(*api, handle, "of", options.format, error)
        || !SetOption(*api, handle, "oac", options.encoder, error)
        || !SetOption(*api, handle, "ocopy-metadata", "yes", error)
    ) {
        return false;
    }
    if (
        !options.encoderOptions.empty()
        && !SetOption(*api, handle, "oacopts", options.encoderOptions, error)
    ) {
        return false;
    }
    if (!InitializeAndLoad(*api, handle, options.inputPath, error)) {
        return false;
    }

    const auto started = std::chrono::steady_clock::now();
    for (;;) {
        if (TimedOut(started, options.timeoutMs)) {
            error = "libmpv transcode timed out";
            return false;
        }
        MpvEvent *event = api->waitEvent(handle, kEventPollSeconds);
        if (!event || event->eventId == kMpvEventNone) {
            continue;
        }
        if (event->eventId == kMpvEventEndFile) {
            const auto *endFile = static_cast<MpvEventEndFile *>(event->data);
            if (
                endFile
                && endFile->reason == kMpvEndFileReasonEof
                && endFile->error == 0
            ) {
                return true;
            }
            const int code = endFile ? endFile->error : event->error;
            error = MpvError(*api, code, "libmpv transcode ended early");
            return false;
        }
        if (event->eventId == kMpvEventShutdown) {
            error = "libmpv shut down during transcode";
            return false;
        }
    }
}

} // namespace baka::transcode
