// LOTR (27 November 2026): checks this repo's LZX decoder (lsw_lzx.cpp, used on the console) against libmspack's, as
// XenonRecomp links it (XenonUtils' lzxDecompress), on the LZX stream of a real default.xex:
//   1. lsw_lzx::decompress and libmspack on the same stream (gathered here independently of the runtime);
//   2. the runtime's whole path, lsw_xex::build_image (decrypt, gather, decompress), against the same libmspack output.
// A PC test tool only: the LGPL code is linked here, never into the NRO. (private/image.bin, written by XenonUtils'
// loader, differs from both in 2,794 bytes: its import table and thunks, which XenonUtils rewrites after loading.)
// Usage: lzx_oracle <default.xex>      Build and run: tools/lzx_check.cmd
#define _CRT_SECURE_NO_WARNINGS
#include "lsw_lzx.h"
#include "lsw_xex_image.h"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <vector>

extern "C" {
#include "aes.h"
}
int lzxDecompress(const void* lzxData, size_t lzxLength, void* dst, size_t dstLength, uint32_t windowSize, void* windowData,
                  size_t windowDataLength);   // XenonUtils/xex_patcher.cpp (libmspack)

static uint32_t be32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }

struct TinyAes : lsw_xex::Decryptor {
    AES_ctx ctx{};
    void start(const uint8_t key[16]) override { const uint8_t iv[16] = {}; AES_init_ctx_iv(&ctx, key, iv); }
    void decrypt(uint8_t* data, size_t size) override { AES_CBC_decrypt_buffer(&ctx, data, size); }
};

int main(int argc, char** argv) {
    const char* path = argc > 1 ? argv[1] : "private/default.xex";
    std::vector<uint8_t> xex;
    if (FILE* f = std::fopen(path, "rb")) {
        std::fseek(f, 0, SEEK_END);
        xex.resize(std::ftell(f));
        std::fseek(f, 0, SEEK_SET);
        std::fread(xex.data(), 1, xex.size(), f);
        std::fclose(f);
    }
    const std::vector<uint8_t> original = xex;
    lsw_xex::Info info;
    if (xex.empty() || lsw_xex::parse(xex.data(), xex.size(), &info) || info.compression != 2)
        return std::printf("not an LZX XEX: %s\n", path), 2;
    // decrypt the payload (same steps as lsw_xex::build_image)
    uint8_t* payload = xex.data() + info.header_size;
    const size_t payload_size = xex.size() - info.header_size;
    if (info.encryption == 1) {
        uint8_t session[16], iv[16] = {};
        std::memcpy(session, info.session_key_encrypted, 16);
        AES_ctx c;
        AES_init_ctx_iv(&c, lsw_xex::kRetailKey, iv);
        AES_CBC_decrypt_buffer(&c, session, 16);
        AES_init_ctx_iv(&c, session, iv);
        AES_CBC_decrypt_buffer(&c, payload, payload_size);
    }
    // gather the chunks into one stream (the file format header is optional header 0x3FF)
    uint32_t ff = 0;
    for (uint32_t i = 0, n = be32(xex.data() + 0x14); i < n; ++i)
        if (be32(xex.data() + 0x18 + i * 8) == 0x3FF) ff = be32(xex.data() + 0x1C + i * 8);
    const uint32_t window = be32(xex.data() + ff + 8);
    std::vector<uint8_t> stream;
    for (uint32_t block = be32(xex.data() + ff + 12), at = 0; block; ) {
        const uint32_t next = be32(payload + at);
        for (size_t p = at + 24;;) {
            const size_t chunk = size_t(payload[p]) << 8 | payload[p + 1];
            p += 2;
            if (!chunk) break;
            stream.insert(stream.end(), payload + p, payload + p + chunk);
            p += chunk;
        }
        at += block;
        block = next;
    }
    std::vector<uint8_t> a(info.image_size), b(info.image_size);
    auto t0 = std::chrono::steady_clock::now();
    const char* e = lsw_lzx::decompress(stream.data(), stream.size(), a.data(), a.size(), window);
    auto t1 = std::chrono::steady_clock::now();
    const int r = lzxDecompress(stream.data(), stream.size(), b.data(), b.size(), window, nullptr, 0);
    auto t2 = std::chrono::steady_clock::now();
    size_t diffs = 0;
    for (size_t i = 0; i < a.size(); ++i) diffs += a[i] != b[i];
    std::printf("stream %zu bytes, window 0x%X, image 0x%X bytes\n", stream.size(), window, info.image_size);
    std::printf("lsw_lzx: %s, %.0f ms; libmspack: %s, %.0f ms; %zu bytes differ\n", e ? e : "ok",
                std::chrono::duration<double, std::milli>(t1 - t0).count(), r ? "error" : "ok",
                std::chrono::duration<double, std::milli>(t2 - t1).count(), diffs);
    // 2. the runtime's path on a fresh copy
    std::vector<uint8_t> copy = original, c(info.image_size);
    TinyAes aes;
    auto t3 = std::chrono::steady_clock::now();
    const char* e2 = lsw_xex::build_image(copy.data(), copy.size(), info, c.data(), c.size(), aes);
    auto t4 = std::chrono::steady_clock::now();
    size_t diffs2 = 0;
    for (size_t i = 0; i < c.size(); ++i) diffs2 += c[i] != b[i];
    std::printf("lsw_xex::build_image: %s, %.0f ms (with AES); %zu bytes differ from libmspack\n", e2 ? e2 : "ok",
                std::chrono::duration<double, std::milli>(t4 - t3).count(), diffs2);
    return (e || r || diffs || e2 || diffs2) ? 1 : 0;
}
