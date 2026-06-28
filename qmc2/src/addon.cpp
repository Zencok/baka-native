/**
 * N-API addon entry point for QMC2 native decryption.
 *
 * Exports:
 *   decryptEKey(base64String) → Buffer | null
 *   createDecoder(rawKeyBuffer) → ExternalHandle
 *   decrypt(handle, offset, buffer) → void
 *   destroyDecoder(handle) → void
 */

#include <napi.h>
#include "ekey.h"
#include "qmc2.h"
#include <memory>

// Wrapper to allow safe explicit + GC destruction (no double-free)
struct DecoderHandle {
    std::unique_ptr<qmc2::QMC2Decoder> decoder;
    explicit DecoderHandle(qmc2::QMC2Decoder* p) : decoder(p) {}
};

// ---------------------------------------------------------------------------
// decryptEKey(base64String) → Buffer | null
// ---------------------------------------------------------------------------

static Napi::Value DecryptEKey(const Napi::CallbackInfo& info) {
    Napi::Env env = info.Env();

    if (info.Length() < 1 || !info[0].IsString()) {
        Napi::TypeError::New(env, "Expected string argument").ThrowAsJavaScriptException();
        return env.Null();
    }

    std::string base64Str = info[0].As<Napi::String>().Utf8Value();
    auto result = qmc2::decryptEKey(base64Str);

    if (result.empty()) {
        return env.Null();
    }

    auto buf = Napi::Buffer<uint8_t>::Copy(env, result.data(), result.size());
    return buf;
}

// ---------------------------------------------------------------------------
// GC destructor for DecoderHandle
// ---------------------------------------------------------------------------

static void DecoderHandleCleanup(Napi::Env /*env*/, DecoderHandle* handle) {
    delete handle;
}

// ---------------------------------------------------------------------------
// createDecoder(rawKeyBuffer) → External
// ---------------------------------------------------------------------------

static Napi::Value CreateDecoder(const Napi::CallbackInfo& info) {
    Napi::Env env = info.Env();

    if (info.Length() < 1 || !info[0].IsBuffer()) {
        Napi::TypeError::New(env, "Expected Buffer argument").ThrowAsJavaScriptException();
        return env.Null();
    }

    auto keyBuf = info[0].As<Napi::Buffer<uint8_t>>();
    const uint8_t* keyData = keyBuf.Data();
    size_t keyLen = keyBuf.Length();

    auto* handle = new DecoderHandle(new qmc2::QMC2Decoder(keyData, keyLen));

    return Napi::External<DecoderHandle>::New(env, handle, DecoderHandleCleanup);
}

// ---------------------------------------------------------------------------
// decrypt(handle, offset, buffer) → void
// ---------------------------------------------------------------------------

static Napi::Value Decrypt(const Napi::CallbackInfo& info) {
    Napi::Env env = info.Env();

    if (info.Length() < 3) {
        Napi::TypeError::New(env, "Expected 3 arguments: handle, offset, buffer").ThrowAsJavaScriptException();
        return env.Undefined();
    }

    if (!info[0].IsExternal()) {
        Napi::TypeError::New(env, "First argument must be a decoder handle").ThrowAsJavaScriptException();
        return env.Undefined();
    }

    if (!info[1].IsNumber()) {
        Napi::TypeError::New(env, "Second argument must be a number (offset)").ThrowAsJavaScriptException();
        return env.Undefined();
    }

    if (!info[2].IsBuffer()) {
        Napi::TypeError::New(env, "Third argument must be a Buffer").ThrowAsJavaScriptException();
        return env.Undefined();
    }

    auto* handle = info[0].As<Napi::External<DecoderHandle>>().Data();
    if (!handle || !handle->decoder) {
        Napi::Error::New(env, "Decoder handle is destroyed").ThrowAsJavaScriptException();
        return env.Undefined();
    }

    double offsetD = info[1].As<Napi::Number>().DoubleValue();
    size_t offset = static_cast<size_t>(offsetD);

    auto dataBuf = info[2].As<Napi::Buffer<uint8_t>>();
    uint8_t* data = dataBuf.Data();
    size_t dataLen = dataBuf.Length();

    // Decrypt in-place (zero-copy)
    handle->decoder->decrypt(offset, data, dataLen);

    return env.Undefined();
}

// ---------------------------------------------------------------------------
// destroyDecoder(handle) → void
// ---------------------------------------------------------------------------

static Napi::Value DestroyDecoder(const Napi::CallbackInfo& info) {
    Napi::Env env = info.Env();

    if (info.Length() < 1 || !info[0].IsExternal()) {
        Napi::TypeError::New(env, "Expected external handle argument").ThrowAsJavaScriptException();
        return env.Undefined();
    }

    auto* handle = info[0].As<Napi::External<DecoderHandle>>().Data();
    if (handle) {
        // Release the decoder; the DecoderHandle wrapper itself is freed by GC
        handle->decoder.reset();
    }

    return env.Undefined();
}

// ---------------------------------------------------------------------------
// Module init
// ---------------------------------------------------------------------------

static Napi::Object Init(Napi::Env env, Napi::Object exports) {
    exports.Set("decryptEKey", Napi::Function::New(env, DecryptEKey));
    exports.Set("createDecoder", Napi::Function::New(env, CreateDecoder));
    exports.Set("decrypt", Napi::Function::New(env, Decrypt));
    exports.Set("destroyDecoder", Napi::Function::New(env, DestroyDecoder));
    return exports;
}

NODE_API_MODULE(qmc2, Init)
