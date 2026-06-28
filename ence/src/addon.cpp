/**
 * N-API addon entry point for the CENC (cenc-aes-ctr) streaming decryptor.
 *
 * Exports:
 *   createDecoder(ftypBuf, moovBuf, cekBuf, mdatFileOffset, mdatSize) → External
 *   getInfo(handle) → { ok, error, headerSize, mdatFileOffset, mdatPayloadSize, outputTotalSize }
 *   getHeader(handle) → Buffer        (plaintext [ftyp][moov][mdat header])
 *   decrypt(handle, mdatRelOffset, buffer) → void   (in-place)
 *   destroyDecoder(handle) → void
 */

#include <napi.h>

#include <memory>

#include "cenc_decoder.h"

// Wrapper enabling safe explicit + GC destruction (no double free).
struct DecoderHandle {
    std::unique_ptr<ence::CencDecoder> dec;
    explicit DecoderHandle(ence::CencDecoder* p) : dec(p) {}
};

static void DecoderHandleCleanup(Napi::Env /*env*/, DecoderHandle* handle) {
    delete handle;
}

static Napi::Value CreateDecoder(const Napi::CallbackInfo& info) {
    Napi::Env env = info.Env();

    if (info.Length() < 5 || !info[0].IsBuffer() || !info[1].IsBuffer() ||
        !info[2].IsBuffer() || !info[3].IsNumber() || !info[4].IsNumber()) {
        Napi::TypeError::New(env, "Expected (ftypBuf, moovBuf, cekBuf, mdatFileOffset, mdatSize)")
            .ThrowAsJavaScriptException();
        return env.Null();
    }

    auto ftyp = info[0].As<Napi::Buffer<uint8_t>>();
    auto moov = info[1].As<Napi::Buffer<uint8_t>>();
    auto cek = info[2].As<Napi::Buffer<uint8_t>>();
    if (cek.Length() < 16) {
        Napi::TypeError::New(env, "cek must be 16 bytes").ThrowAsJavaScriptException();
        return env.Null();
    }

    uint64_t mdatOff = static_cast<uint64_t>(info[3].As<Napi::Number>().DoubleValue());
    uint64_t mdatSize = static_cast<uint64_t>(info[4].As<Napi::Number>().DoubleValue());

    auto* dec = new ence::CencDecoder(
        ftyp.Data(), ftyp.Length(),
        moov.Data(), moov.Length(),
        cek.Data(), mdatOff, mdatSize);

    auto* handle = new DecoderHandle(dec);
    return Napi::External<DecoderHandle>::New(env, handle, DecoderHandleCleanup);
}

static DecoderHandle* unwrap(const Napi::CallbackInfo& info) {
    if (info.Length() < 1 || !info[0].IsExternal()) {
        return nullptr;
    }
    return info[0].As<Napi::External<DecoderHandle>>().Data();
}

static Napi::Value GetInfo(const Napi::CallbackInfo& info) {
    Napi::Env env = info.Env();
    auto* h = unwrap(info);
    if (!h || !h->dec) {
        Napi::Error::New(env, "invalid decoder handle").ThrowAsJavaScriptException();
        return env.Null();
    }
    const ence::CencDecoder& d = *h->dec;

    Napi::Object o = Napi::Object::New(env);
    o.Set("ok", Napi::Boolean::New(env, d.ok()));
    o.Set("error", Napi::String::New(env, d.error()));
    o.Set("headerSize", Napi::Number::New(env, static_cast<double>(d.headerSize())));
    o.Set("mdatFileOffset", Napi::Number::New(env, static_cast<double>(d.mdatFileOffset())));
    o.Set("mdatPayloadSize", Napi::Number::New(env, static_cast<double>(d.mdatPayloadSize())));
    o.Set("outputTotalSize", Napi::Number::New(env, static_cast<double>(d.outputTotalSize())));
    return o;
}

static Napi::Value GetHeader(const Napi::CallbackInfo& info) {
    Napi::Env env = info.Env();
    auto* h = unwrap(info);
    if (!h || !h->dec) {
        Napi::Error::New(env, "invalid decoder handle").ThrowAsJavaScriptException();
        return env.Null();
    }
    const std::vector<uint8_t>& hdr = h->dec->header();
    return Napi::Buffer<uint8_t>::Copy(env, hdr.data(), hdr.size());
}

static Napi::Value Decrypt(const Napi::CallbackInfo& info) {
    Napi::Env env = info.Env();
    if (info.Length() < 3 || !info[0].IsExternal() || !info[1].IsNumber() || !info[2].IsBuffer()) {
        Napi::TypeError::New(env, "Expected (handle, mdatRelOffset, buffer)")
            .ThrowAsJavaScriptException();
        return env.Undefined();
    }
    auto* h = info[0].As<Napi::External<DecoderHandle>>().Data();
    if (!h || !h->dec) {
        Napi::Error::New(env, "invalid decoder handle").ThrowAsJavaScriptException();
        return env.Undefined();
    }

    uint64_t off = static_cast<uint64_t>(info[1].As<Napi::Number>().DoubleValue());
    auto buf = info[2].As<Napi::Buffer<uint8_t>>();
    h->dec->decrypt(off, buf.Data(), buf.Length());
    return env.Undefined();
}

static Napi::Value DestroyDecoder(const Napi::CallbackInfo& info) {
    Napi::Env env = info.Env();
    auto* h = unwrap(info);
    if (h) {
        h->dec.reset();
    }
    return env.Undefined();
}

static Napi::Object Init(Napi::Env env, Napi::Object exports) {
    exports.Set("createDecoder", Napi::Function::New(env, CreateDecoder));
    exports.Set("getInfo", Napi::Function::New(env, GetInfo));
    exports.Set("getHeader", Napi::Function::New(env, GetHeader));
    exports.Set("decrypt", Napi::Function::New(env, Decrypt));
    exports.Set("destroyDecoder", Napi::Function::New(env, DestroyDecoder));
    return exports;
}

NODE_API_MODULE(ence, Init)
