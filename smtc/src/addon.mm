#include <napi.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>

#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>
#import <MediaPlayer/MediaPlayer.h>

namespace {

struct MediaEvent {
    std::string action;
    double value = -1;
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

NSString* ToNSString(const std::string& value) {
    return [[NSString alloc] initWithBytes:value.data()
                                    length:value.size()
                                  encoding:NSUTF8StringEncoding] ?: @"";
}

class MediaSession final {
public:
    bool IsSupported() const noexcept {
        return true;
    }

    void Initialize(Napi::Env env, const Napi::Function& callback) {
        Dispose();
        {
            std::lock_guard<std::mutex> lock(callbackMutex_);
            callback_ = std::make_unique<Napi::ThreadSafeFunction>(
                Napi::ThreadSafeFunction::New(
                    env,
                    callback,
                    "BakaMusic Now Playing",
                    0,
                    1));
        }

        @autoreleasepool {
            commandCenter_ = [MPRemoteCommandCenter sharedCommandCenter];
            MediaSession* session = this;
            playTarget_ = [commandCenter_.playCommand addTargetWithHandler:
                ^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent*) {
                    session->playbackActive_.store(true);
                    session->Emit("play");
                    return MPRemoteCommandHandlerStatusSuccess;
                }];
            pauseTarget_ = [commandCenter_.pauseCommand addTargetWithHandler:
                ^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent*) {
                    session->playbackActive_.store(false);
                    session->Emit("pause");
                    return MPRemoteCommandHandlerStatusSuccess;
                }];
            stopTarget_ = [commandCenter_.stopCommand addTargetWithHandler:
                ^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent*) {
                    session->playbackActive_.store(false);
                    session->Emit("stop");
                    return MPRemoteCommandHandlerStatusSuccess;
                }];
            toggleTarget_ = [commandCenter_.togglePlayPauseCommand addTargetWithHandler:
                ^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent*) {
                    const bool wasActive = session->playbackActive_.exchange(
                        !session->playbackActive_.load());
                    session->Emit(wasActive ? "pause" : "play");
                    return MPRemoteCommandHandlerStatusSuccess;
                }];
            nextTarget_ = [commandCenter_.nextTrackCommand addTargetWithHandler:
                ^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent*) {
                    session->Emit("next");
                    return MPRemoteCommandHandlerStatusSuccess;
                }];
            previousTarget_ = [commandCenter_.previousTrackCommand addTargetWithHandler:
                ^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent*) {
                    session->Emit("previous");
                    return MPRemoteCommandHandlerStatusSuccess;
                }];
            seekTarget_ = [commandCenter_.changePlaybackPositionCommand addTargetWithHandler:
                ^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent* event) {
                    auto* positionEvent = (MPChangePlaybackPositionCommandEvent*)event;
                    session->Emit("seek", positionEvent.positionTime);
                    return MPRemoteCommandHandlerStatusSuccess;
                }];
            rateTarget_ = [commandCenter_.changePlaybackRateCommand addTargetWithHandler:
                ^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent* event) {
                    auto* rateEvent = (MPChangePlaybackRateCommandEvent*)event;
                    session->Emit("rate", rateEvent.playbackRate);
                    return MPRemoteCommandHandlerStatusSuccess;
                }];
            commandCenter_.changePlaybackRateCommand.supportedPlaybackRates = @[
                @0.5, @0.75, @1.0, @1.25, @1.5, @2.0
            ];
            SetCommandsEnabled(false, false, false, false);
        }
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
        const double position = std::max(0.0, ReadFiniteNumber(value, "position", 0));
        const double duration = std::max(0.0, ReadFiniteNumber(value, "duration", 0));
        const double playbackRate = std::clamp(
            ReadFiniteNumber(value, "playbackRate", 1),
            0.25,
            4.0);
        const bool nextEnabled = ReadBoolean(value, "nextEnabled", false);
        const bool previousEnabled = ReadBoolean(value, "previousEnabled", false);
        const bool updateMetadata = ReadBoolean(value, "updateMetadata", true);
        playbackActive_.store(state == "playing" || state == "buffering");

        @autoreleasepool {
            SetCommandsEnabled(true, nextEnabled, previousEnabled, duration > 0);
            MPNowPlayingInfoCenter* center = [MPNowPlayingInfoCenter defaultCenter];
            NSMutableDictionary<NSString*, id>* info = updateMetadata
                ? [NSMutableDictionary dictionary]
                : [center.nowPlayingInfo mutableCopy] ?: [NSMutableDictionary dictionary];
            if (updateMetadata) {
                info[MPMediaItemPropertyTitle] = ToNSString(title);
                info[MPMediaItemPropertyArtist] = ToNSString(artist);
                info[MPMediaItemPropertyAlbumTitle] = ToNSString(album);
                info[MPNowPlayingInfoPropertyExternalContentIdentifier] = ToNSString(appMediaId);
                info[MPNowPlayingInfoPropertyMediaType] = @(
                    mediaType == "video"
                        ? MPNowPlayingInfoMediaTypeVideo
                        : MPNowPlayingInfoMediaTypeAudio);
                if (!artwork.empty()) {
                    LoadArtwork(artwork, appMediaId, ++metadataGeneration_);
                } else {
                    ++metadataGeneration_;
                }
            }
            info[MPMediaItemPropertyPlaybackDuration] = @(duration);
            info[MPNowPlayingInfoPropertyElapsedPlaybackTime] = @(
                duration > 0 ? std::min(position, duration) : position);
            info[MPNowPlayingInfoPropertyDefaultPlaybackRate] = @(playbackRate);
            info[MPNowPlayingInfoPropertyPlaybackRate] = @(
                state == "playing" ? playbackRate : 0);
            center.nowPlayingInfo = info;
            if (state == "playing") {
                center.playbackState = MPNowPlayingPlaybackStatePlaying;
            } else if (state == "paused") {
                center.playbackState = MPNowPlayingPlaybackStatePaused;
            } else if (state == "buffering") {
                center.playbackState = MPNowPlayingPlaybackStateInterrupted;
            } else {
                center.playbackState = MPNowPlayingPlaybackStateStopped;
            }
        }
    }

    void Clear() {
        if (!initialized_) return;
        ++metadataGeneration_;
        playbackActive_.store(false);
        @autoreleasepool {
            MPNowPlayingInfoCenter* center = [MPNowPlayingInfoCenter defaultCenter];
            center.nowPlayingInfo = nil;
            center.playbackState = MPNowPlayingPlaybackStateStopped;
            SetCommandsEnabled(false, false, false, false);
        }
    }

    void Dispose() noexcept {
        ++metadataGeneration_;
        if (commandCenter_) {
            @autoreleasepool {
                RemoveTarget(commandCenter_.playCommand, playTarget_);
                RemoveTarget(commandCenter_.pauseCommand, pauseTarget_);
                RemoveTarget(commandCenter_.stopCommand, stopTarget_);
                RemoveTarget(commandCenter_.togglePlayPauseCommand, toggleTarget_);
                RemoveTarget(commandCenter_.nextTrackCommand, nextTarget_);
                RemoveTarget(commandCenter_.previousTrackCommand, previousTarget_);
                RemoveTarget(commandCenter_.changePlaybackPositionCommand, seekTarget_);
                RemoveTarget(commandCenter_.changePlaybackRateCommand, rateTarget_);
                if (initialized_) Clear();
            }
        }
        initialized_ = false;
        commandCenter_ = nil;
        playTarget_ = nil;
        pauseTarget_ = nil;
        stopTarget_ = nil;
        toggleTarget_ = nil;
        nextTarget_ = nil;
        previousTarget_ = nil;
        seekTarget_ = nil;
        rateTarget_ = nil;
        std::lock_guard<std::mutex> lock(callbackMutex_);
        if (callback_) {
            callback_->Release();
            callback_.reset();
        }
    }

private:
    void EnsureInitialized() const {
        if (!initialized_ || !commandCenter_) {
            throw std::runtime_error("macOS Now Playing is not initialized");
        }
    }

    void SetCommandsEnabled(
        bool active,
        bool nextEnabled,
        bool previousEnabled,
        bool seekEnabled) {
        commandCenter_.playCommand.enabled = active;
        commandCenter_.pauseCommand.enabled = active;
        commandCenter_.stopCommand.enabled = active;
        commandCenter_.togglePlayPauseCommand.enabled = active;
        commandCenter_.nextTrackCommand.enabled = active && nextEnabled;
        commandCenter_.previousTrackCommand.enabled = active && previousEnabled;
        commandCenter_.changePlaybackPositionCommand.enabled = active && seekEnabled;
        commandCenter_.changePlaybackRateCommand.enabled = active;
    }

    void RemoveTarget(MPRemoteCommand* command, id target) {
        if (command && target) [command removeTarget:target];
    }

    void LoadArtwork(
        const std::string& artwork,
        const std::string& appMediaId,
        uint64_t generation) {
        NSURL* url = [NSURL URLWithString:ToNSString(artwork)];
        if (!url) return;
        NSString* expectedMediaId = ToNSString(appMediaId);
        [[[NSURLSession sharedSession] dataTaskWithURL:url
            completionHandler:^(NSData* data, NSURLResponse*, NSError*) {
                if (!data || generation != metadataGeneration_.load()) return;
                NSImage* image = [[NSImage alloc] initWithData:data];
                if (!image) return;
                dispatch_async(dispatch_get_main_queue(), ^{
                    if (generation != metadataGeneration_.load()) return;
                    MPNowPlayingInfoCenter* center = [MPNowPlayingInfoCenter defaultCenter];
                    NSMutableDictionary<NSString*, id>* info =
                        [center.nowPlayingInfo mutableCopy];
                    if (!info || ![
                        info[MPNowPlayingInfoPropertyExternalContentIdentifier]
                        isEqualToString:expectedMediaId
                    ]) {
                        return;
                    }
                    MPMediaItemArtwork* mediaArtwork = [[MPMediaItemArtwork alloc]
                        initWithBoundsSize:image.size
                        requestHandler:^NSImage* (CGSize) {
                            return image;
                        }];
                    info[MPMediaItemPropertyArtwork] = mediaArtwork;
                    center.nowPlayingInfo = info;
                });
            }] resume];
    }

    void Emit(const std::string& action, double value = -1) {
        auto* event = new MediaEvent{action, value};
        std::lock_guard<std::mutex> lock(callbackMutex_);
        if (!callback_) {
            delete event;
            return;
        }
        const napi_status status = callback_->NonBlockingCall(
            event,
            [](Napi::Env env, Napi::Function callback, MediaEvent* value) {
                Napi::Object eventObject = Napi::Object::New(env);
                eventObject.Set("action", value->action);
                if (value->value >= 0) {
                    if (value->action == "seek") {
                        eventObject.Set("position", value->value);
                    } else if (value->action == "rate") {
                        eventObject.Set("rate", value->value);
                    }
                }
                callback.Call({eventObject});
                delete value;
            });
        if (status != napi_ok) delete event;
    }

    bool initialized_ = false;
    std::atomic<uint64_t> metadataGeneration_{0};
    std::atomic<bool> playbackActive_{false};
    __strong MPRemoteCommandCenter* commandCenter_ = nil;
    __strong id playTarget_ = nil;
    __strong id pauseTarget_ = nil;
    __strong id stopTarget_ = nil;
    __strong id toggleTarget_ = nil;
    __strong id nextTarget_ = nil;
    __strong id previousTarget_ = nil;
    __strong id seekTarget_ = nil;
    __strong id rateTarget_ = nil;
    std::mutex callbackMutex_;
    std::unique_ptr<Napi::ThreadSafeFunction> callback_;
};

MediaSession session;

Napi::Value IsSupported(const Napi::CallbackInfo& info) {
    return Napi::Boolean::New(info.Env(), session.IsSupported());
}

Napi::Value Initialize(const Napi::CallbackInfo& info) {
    Napi::Env env = info.Env();
    if (info.Length() < 2 || !info[1].IsFunction()) {
        Napi::TypeError::New(env, "Expected window handle and callback")
            .ThrowAsJavaScriptException();
        return env.Undefined();
    }
    try {
        session.Initialize(env, info[1].As<Napi::Function>());
    } catch (const std::exception& error) {
        Napi::Error::New(env, error.what()).ThrowAsJavaScriptException();
    }
    return env.Undefined();
}

Napi::Value Update(const Napi::CallbackInfo& info) {
    Napi::Env env = info.Env();
    if (info.Length() < 1 || !info[0].IsObject()) {
        Napi::TypeError::New(env, "Expected media controls update object")
            .ThrowAsJavaScriptException();
        return env.Undefined();
    }
    try {
        session.Update(info[0].As<Napi::Object>());
    } catch (const std::exception& error) {
        Napi::Error::New(env, error.what()).ThrowAsJavaScriptException();
    }
    return env.Undefined();
}

Napi::Value Clear(const Napi::CallbackInfo& info) {
    session.Clear();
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
