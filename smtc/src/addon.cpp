#include <napi.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>

#ifdef _WIN32
#include <windows.h>
#include <roapi.h>
#include <SystemMediaTransportControlsInterop.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Media.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/base.h>
#endif

namespace {

struct SmtcEvent {
    std::string action;
    double position = -1;
};

std::string ReadString(const Napi::Object& object, const char* name) {
    const Napi::Value value = object.Get(name);
    return value.IsString() ? value.As<Napi::String>().Utf8Value() : std::string();
}

double ReadFiniteNumber(const Napi::Object& object, const char* name, double fallback) {
    const Napi::Value value = object.Get(name);
    if (!value.IsNumber()) {
        return fallback;
    }
    const double number = value.As<Napi::Number>().DoubleValue();
    return std::isfinite(number) ? number : fallback;
}

bool ReadBoolean(const Napi::Object& object, const char* name, bool fallback) {
    const Napi::Value value = object.Get(name);
    return value.IsBoolean() ? value.As<Napi::Boolean>().Value() : fallback;
}

#ifdef _WIN32

using winrt::Windows::Foundation::TimeSpan;
using winrt::Windows::Foundation::Uri;
using winrt::Windows::Media::MediaPlaybackStatus;
using winrt::Windows::Media::MediaPlaybackType;
using winrt::Windows::Media::PlaybackPositionChangeRequestedEventArgs;
using winrt::Windows::Media::SystemMediaTransportControls;
using winrt::Windows::Media::SystemMediaTransportControlsButton;
using winrt::Windows::Media::SystemMediaTransportControlsButtonPressedEventArgs;
using winrt::Windows::Media::SystemMediaTransportControlsTimelineProperties;
using winrt::Windows::Storage::Streams::RandomAccessStreamReference;

TimeSpan SecondsToTimeSpan(double seconds) {
    constexpr double kTicksPerSecond = 10'000'000.0;
    const double safeSeconds = std::max(0.0, std::min(seconds, 7.0 * 24.0 * 3600.0));
    return TimeSpan{static_cast<int64_t>(std::llround(safeSeconds * kTicksPerSecond))};
}

class SmtcSession final {
public:
    bool IsSupported() const noexcept {
        return true;
    }

    void Initialize(HWND window, Napi::Env env, const Napi::Function& callback) {
        Dispose();

        const HRESULT initResult = RoInitialize(RO_INIT_MULTITHREADED);
        if (SUCCEEDED(initResult)) {
            roInitialized_ = true;
        } else if (initResult != RPC_E_CHANGED_MODE) {
            winrt::check_hresult(initResult);
        }

        auto interop = winrt::get_activation_factory<
            SystemMediaTransportControls,
            ISystemMediaTransportControlsInterop>();
        SystemMediaTransportControls controls{nullptr};
        winrt::check_hresult(interop->GetForWindow(
            window,
            winrt::guid_of<SystemMediaTransportControls>(),
            winrt::put_abi(controls)));

        {
            std::lock_guard<std::mutex> lock(callbackMutex_);
            callback_ = std::make_unique<Napi::ThreadSafeFunction>(
                Napi::ThreadSafeFunction::New(env, callback, "BakaMusic SMTC", 0, 1));
        }

        controls_ = controls;
        controls_.IsEnabled(false);
        controls_.IsPlayEnabled(true);
        controls_.IsPauseEnabled(true);
        controls_.IsStopEnabled(false);
        controls_.IsNextEnabled(false);
        controls_.IsPreviousEnabled(false);
        controls_.IsFastForwardEnabled(false);
        controls_.IsRewindEnabled(false);

        buttonToken_ = controls_.ButtonPressed(
            [this](
                const SystemMediaTransportControls&,
                const SystemMediaTransportControlsButtonPressedEventArgs& args) {
                switch (args.Button()) {
                    case SystemMediaTransportControlsButton::Play:
                        Emit("play");
                        break;
                    case SystemMediaTransportControlsButton::Pause:
                        Emit("pause");
                        break;
                    case SystemMediaTransportControlsButton::Next:
                        Emit("next");
                        break;
                    case SystemMediaTransportControlsButton::Previous:
                        Emit("previous");
                        break;
                    default:
                        break;
                }
            });
        positionToken_ = controls_.PlaybackPositionChangeRequested(
            [this](
                const SystemMediaTransportControls&,
                const PlaybackPositionChangeRequestedEventArgs& args) {
                const double position = static_cast<double>(
                    args.RequestedPlaybackPosition().count()) / 10'000'000.0;
                Emit("seek", position);
            });
        initialized_ = true;
    }

    void Update(const Napi::Object& value) {
        EnsureInitialized();

        const std::string title = ReadString(value, "title");
        const std::string artist = ReadString(value, "artist");
        const std::string album = ReadString(value, "album");
        const std::string artwork = ReadString(value, "artwork");
        const std::string appMediaId = ReadString(value, "appMediaId");
        const std::string mediaType = ReadString(value, "mediaType");
        const std::string state = ReadString(value, "state");
        const double position = ReadFiniteNumber(value, "position", 0);
        const double duration = ReadFiniteNumber(value, "duration", 0);
        const double playbackRate = ReadFiniteNumber(value, "playbackRate", 1);
        const bool nextEnabled = ReadBoolean(value, "nextEnabled", false);
        const bool previousEnabled = ReadBoolean(value, "previousEnabled", false);
        const bool updateMetadata = ReadBoolean(value, "updateMetadata", true);

        controls_.IsNextEnabled(nextEnabled);
        controls_.IsPreviousEnabled(previousEnabled);
        if (updateMetadata) {
            auto updater = controls_.DisplayUpdater();
            updater.ClearAll();
            updater.AppMediaId(winrt::to_hstring(appMediaId));
            if (mediaType == "video") {
                updater.Type(MediaPlaybackType::Video);
                auto video = updater.VideoProperties();
                video.Title(winrt::to_hstring(title));
                video.Subtitle(winrt::to_hstring(artist));
            } else {
                updater.Type(MediaPlaybackType::Music);
                auto music = updater.MusicProperties();
                music.Title(winrt::to_hstring(title));
                music.Artist(winrt::to_hstring(artist));
                music.AlbumTitle(winrt::to_hstring(album));
            }
            if (!artwork.empty()) {
                try {
                    updater.Thumbnail(RandomAccessStreamReference::CreateFromUri(
                        Uri(winrt::to_hstring(artwork))));
                } catch (...) {
                    updater.Thumbnail(nullptr);
                }
            }
            updater.Update();
        }

        controls_.PlaybackRate(std::max(0.25, std::min(playbackRate, 4.0)));
        const double timelineDuration = std::max(0.0, duration);
        SystemMediaTransportControlsTimelineProperties timeline;
        timeline.StartTime(SecondsToTimeSpan(0));
        timeline.MinSeekTime(SecondsToTimeSpan(0));
        timeline.Position(SecondsToTimeSpan(std::min(position, timelineDuration)));
        timeline.MaxSeekTime(SecondsToTimeSpan(timelineDuration));
        timeline.EndTime(SecondsToTimeSpan(timelineDuration));
        controls_.UpdateTimelineProperties(timeline);

        if (state == "playing") {
            controls_.PlaybackStatus(MediaPlaybackStatus::Playing);
        } else if (state == "paused") {
            controls_.PlaybackStatus(MediaPlaybackStatus::Paused);
        } else if (state == "buffering") {
            controls_.PlaybackStatus(MediaPlaybackStatus::Changing);
        } else if (state == "error") {
            controls_.PlaybackStatus(MediaPlaybackStatus::Stopped);
        } else {
            controls_.PlaybackStatus(MediaPlaybackStatus::Closed);
        }
        controls_.IsEnabled(true);
    }

    void Clear() {
        if (!initialized_) {
            return;
        }
        controls_.PlaybackStatus(MediaPlaybackStatus::Closed);
        auto updater = controls_.DisplayUpdater();
        updater.ClearAll();
        updater.Update();
        controls_.IsEnabled(false);
    }

    void Dispose() noexcept {
        if (initialized_) {
            try {
                controls_.ButtonPressed(buttonToken_);
                controls_.PlaybackPositionChangeRequested(positionToken_);
                Clear();
            } catch (...) {
            }
        }
        initialized_ = false;
        controls_ = nullptr;

        {
            std::lock_guard<std::mutex> lock(callbackMutex_);
            if (callback_) {
                callback_->Release();
                callback_.reset();
            }
        }
        if (roInitialized_) {
            RoUninitialize();
            roInitialized_ = false;
        }
    }

private:
    void EnsureInitialized() const {
        if (!initialized_ || !controls_) {
            throw std::runtime_error("SMTC is not initialized");
        }
    }

    void Emit(const std::string& action, double position = -1) {
        auto* event = new SmtcEvent{action, position};
        std::lock_guard<std::mutex> lock(callbackMutex_);
        if (!callback_) {
            delete event;
            return;
        }
        const napi_status status = callback_->NonBlockingCall(
            event,
            [](Napi::Env env, Napi::Function callback, SmtcEvent* value) {
                Napi::Object eventObject = Napi::Object::New(env);
                eventObject.Set("action", value->action);
                if (value->position >= 0) {
                    eventObject.Set("position", value->position);
                }
                callback.Call({eventObject});
                delete value;
            });
        if (status != napi_ok) {
            delete event;
        }
    }

    bool initialized_ = false;
    bool roInitialized_ = false;
    SystemMediaTransportControls controls_{nullptr};
    winrt::event_token buttonToken_{};
    winrt::event_token positionToken_{};
    std::mutex callbackMutex_;
    std::unique_ptr<Napi::ThreadSafeFunction> callback_;
};

#else

class SmtcSession final {
public:
    bool IsSupported() const noexcept {
        return false;
    }
    void Dispose() noexcept {
    }
};

#endif

SmtcSession session;

Napi::Value IsSupported(const Napi::CallbackInfo& info) {
    return Napi::Boolean::New(info.Env(), session.IsSupported());
}

Napi::Value Initialize(const Napi::CallbackInfo& info) {
    Napi::Env env = info.Env();
#ifdef _WIN32
    if (info.Length() < 2 || !info[0].IsBuffer() || !info[1].IsFunction()) {
        Napi::TypeError::New(env, "Expected window handle Buffer and callback")
            .ThrowAsJavaScriptException();
        return env.Undefined();
    }
    const auto handle = info[0].As<Napi::Buffer<uint8_t>>();
    if (handle.Length() < sizeof(uintptr_t)) {
        Napi::RangeError::New(env, "Window handle Buffer is too small")
            .ThrowAsJavaScriptException();
        return env.Undefined();
    }
    uintptr_t rawWindow = 0;
    std::memcpy(&rawWindow, handle.Data(), sizeof(rawWindow));
    if (rawWindow == 0) {
        Napi::RangeError::New(env, "Window handle is null").ThrowAsJavaScriptException();
        return env.Undefined();
    }
    try {
        session.Initialize(
            reinterpret_cast<HWND>(rawWindow),
            env,
            info[1].As<Napi::Function>());
    } catch (const winrt::hresult_error& error) {
        Napi::Error::New(env, winrt::to_string(error.message())).ThrowAsJavaScriptException();
    } catch (const std::exception& error) {
        Napi::Error::New(env, error.what()).ThrowAsJavaScriptException();
    }
#else
    (void)info;
#endif
    return env.Undefined();
}

Napi::Value Update(const Napi::CallbackInfo& info) {
    Napi::Env env = info.Env();
#ifdef _WIN32
    if (info.Length() < 1 || !info[0].IsObject()) {
        Napi::TypeError::New(env, "Expected SMTC update object").ThrowAsJavaScriptException();
        return env.Undefined();
    }
    try {
        session.Update(info[0].As<Napi::Object>());
    } catch (const winrt::hresult_error& error) {
        Napi::Error::New(env, winrt::to_string(error.message())).ThrowAsJavaScriptException();
    } catch (const std::exception& error) {
        Napi::Error::New(env, error.what()).ThrowAsJavaScriptException();
    }
#else
    (void)info;
#endif
    return env.Undefined();
}

Napi::Value Clear(const Napi::CallbackInfo& info) {
#ifdef _WIN32
    try {
        session.Clear();
    } catch (const winrt::hresult_error& error) {
        Napi::Error::New(info.Env(), winrt::to_string(error.message()))
            .ThrowAsJavaScriptException();
    }
#endif
    return info.Env().Undefined();
}

Napi::Value Dispose(const Napi::CallbackInfo& info) {
    session.Dispose();
    return info.Env().Undefined();
}

void Cleanup(void*) {
    session.Dispose();
}

Napi::Object Init(Napi::Env env, Napi::Object exports) {
    exports.Set("isSupported", Napi::Function::New(env, IsSupported));
    exports.Set("initialize", Napi::Function::New(env, Initialize));
    exports.Set("update", Napi::Function::New(env, Update));
    exports.Set("clear", Napi::Function::New(env, Clear));
    exports.Set("dispose", Napi::Function::New(env, Dispose));
    napi_add_env_cleanup_hook(env, Cleanup, nullptr);
    return exports;
}

}  // namespace

NODE_API_MODULE(smtc, Init)
