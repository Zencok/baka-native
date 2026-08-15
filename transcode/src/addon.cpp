#include <napi.h>

#include "mp4_probe.h"
#include "mpv_runtime.h"

#include <cstdint>
#include <optional>
#include <string>
#include <utility>

namespace {

bool ReadString(
    const Napi::Object &object,
    const char *name,
    std::string &output,
    std::string &error,
    bool allowEmpty = false
) {
    if (!object.Has(name) || !object.Get(name).IsString()) {
        error = std::string(name) + " must be a string";
        return false;
    }
    output = object.Get(name).As<Napi::String>().Utf8Value();
    if (!allowEmpty && output.empty()) {
        error = std::string(name) + " must not be empty";
        return false;
    }
    return true;
}

bool ReadTimeout(
    const Napi::Object &object,
    std::uint32_t &output,
    std::string &error
) {
    if (!object.Has("timeoutMs") || !object.Get("timeoutMs").IsNumber()) {
        error = "timeoutMs must be a number";
        return false;
    }
    const double value = object.Get("timeoutMs").As<Napi::Number>().DoubleValue();
    if (value < 1 || value > 24.0 * 60.0 * 60.0 * 1000.0) {
        error = "timeoutMs is outside the accepted range";
        return false;
    }
    output = static_cast<std::uint32_t>(value);
    return true;
}

class ProbeWorker final : public Napi::AsyncWorker {
public:
    ProbeWorker(
        Napi::Env env,
        std::string runtimeDirectory,
        std::string inputPath,
        std::uint32_t timeoutMs
    )
        : Napi::AsyncWorker(env),
          deferred_(Napi::Promise::Deferred::New(env)),
          runtimeDirectory_(std::move(runtimeDirectory)),
          inputPath_(std::move(inputPath)),
          timeoutMs_(timeoutMs) {}

    Napi::Promise Promise() const {
        return deferred_.Promise();
    }

    void Execute() override {
        codec_ = baka::transcode::ProbeMp4AudioCodec(inputPath_);
        if (codec_.has_value()) {
            return;
        }
        codec_ = baka::transcode::ProbeAudioCodecWithMpv(
            runtimeDirectory_,
            inputPath_,
            timeoutMs_,
            error_);
        if (!codec_.has_value()) {
            SetError(error_.empty() ? "Unable to detect the audio codec" : error_);
        }
    }

    void OnOK() override {
        deferred_.Resolve(Napi::String::New(Env(), codec_.value()));
    }

    void OnError(const Napi::Error &error) override {
        deferred_.Reject(error.Value());
    }

private:
    Napi::Promise::Deferred deferred_;
    std::string runtimeDirectory_;
    std::string inputPath_;
    std::uint32_t timeoutMs_;
    std::optional<std::string> codec_;
    std::string error_;
};

class TranscodeWorker final : public Napi::AsyncWorker {
public:
    TranscodeWorker(Napi::Env env, baka::transcode::MpvTranscodeOptions options)
        : Napi::AsyncWorker(env),
          deferred_(Napi::Promise::Deferred::New(env)),
          options_(std::move(options)) {}

    Napi::Promise Promise() const {
        return deferred_.Promise();
    }

    void Execute() override {
        if (!baka::transcode::TranscodeWithMpv(options_, error_)) {
            SetError(error_.empty() ? "Native transcode failed" : error_);
        }
    }

    void OnOK() override {
        deferred_.Resolve(Env().Undefined());
    }

    void OnError(const Napi::Error &error) override {
        deferred_.Reject(error.Value());
    }

private:
    Napi::Promise::Deferred deferred_;
    baka::transcode::MpvTranscodeOptions options_;
    std::string error_;
};

Napi::Value ProbeMp4AudioCodec(const Napi::CallbackInfo &info) {
    Napi::Env env = info.Env();
    if (info.Length() < 1 || !info[0].IsString()) {
        Napi::TypeError::New(env, "probeMp4AudioCodec(filePath)")
            .ThrowAsJavaScriptException();
        return env.Null();
    }
    const auto codec = baka::transcode::ProbeMp4AudioCodec(
        info[0].As<Napi::String>().Utf8Value());
    return codec.has_value()
        ? Napi::String::New(env, codec.value())
        : env.Null();
}

Napi::Value ProbeAudioCodec(const Napi::CallbackInfo &info) {
    Napi::Env env = info.Env();
    if (info.Length() < 1 || !info[0].IsObject()) {
        Napi::TypeError::New(env, "probeAudioCodec(options)")
            .ThrowAsJavaScriptException();
        return env.Null();
    }
    const Napi::Object options = info[0].As<Napi::Object>();
    std::string runtimeDirectory;
    std::string inputPath;
    std::string error;
    std::uint32_t timeoutMs = 0;
    if (
        !ReadString(options, "runtimeDirectory", runtimeDirectory, error)
        || !ReadString(options, "inputPath", inputPath, error)
        || !ReadTimeout(options, timeoutMs, error)
    ) {
        Napi::TypeError::New(env, error).ThrowAsJavaScriptException();
        return env.Null();
    }

    auto *worker = new ProbeWorker(
        env,
        std::move(runtimeDirectory),
        std::move(inputPath),
        timeoutMs);
    const auto promise = worker->Promise();
    worker->Queue();
    return promise;
}

Napi::Value Transcode(const Napi::CallbackInfo &info) {
    Napi::Env env = info.Env();
    if (info.Length() < 1 || !info[0].IsObject()) {
        Napi::TypeError::New(env, "transcode(options)").ThrowAsJavaScriptException();
        return env.Null();
    }
    const Napi::Object input = info[0].As<Napi::Object>();
    baka::transcode::MpvTranscodeOptions options;
    std::string error;
    if (
        !ReadString(input, "runtimeDirectory", options.runtimeDirectory, error)
        || !ReadString(input, "inputPath", options.inputPath, error)
        || !ReadString(input, "outputPath", options.outputPath, error)
        || !ReadString(input, "format", options.format, error)
        || !ReadString(input, "encoder", options.encoder, error)
        || !ReadString(
            input,
            "encoderOptions",
            options.encoderOptions,
            error,
            true)
        || !ReadTimeout(input, options.timeoutMs, error)
    ) {
        Napi::TypeError::New(env, error).ThrowAsJavaScriptException();
        return env.Null();
    }

    auto *worker = new TranscodeWorker(env, std::move(options));
    const auto promise = worker->Promise();
    worker->Queue();
    return promise;
}

Napi::Object Init(Napi::Env env, Napi::Object exports) {
    exports.Set(
        "probeMp4AudioCodec",
        Napi::Function::New(env, ProbeMp4AudioCodec));
    exports.Set("probeAudioCodec", Napi::Function::New(env, ProbeAudioCodec));
    exports.Set("transcode", Napi::Function::New(env, Transcode));
    return exports;
}

} // namespace

NODE_API_MODULE(transcode, Init)
