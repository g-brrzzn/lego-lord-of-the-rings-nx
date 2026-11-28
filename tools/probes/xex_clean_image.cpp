// Writes the clean loaded image of a default.xex with the runtime's own builder (lsw_xex::build_image: AES + none,
// basic or LZX compression), before any import resolution. For PC analysis (kernel variable ordinals, function matching).
// Usage: xex_clean_image <default.xex> <out image>
// Build: see tools/probes/README.md (link lsw_xex_image.cpp, lsw_lzx.cpp and tiny-AES-c's aes.c).
#define _CRT_SECURE_NO_WARNINGS
#include "lsw_xex_image.h"

#include <cstdio>
#include <vector>

extern "C" {
#include "aes.h"
}

struct TinyAes : lsw_xex::Decryptor {
    AES_ctx ctx{};
    void start(const uint8_t key[16]) override { const uint8_t iv[16] = {}; AES_init_ctx_iv(&ctx, key, iv); }
    void decrypt(uint8_t* data, size_t size) override { AES_CBC_decrypt_buffer(&ctx, data, size); }
};

int main(int argc, char** argv) {
    if (argc < 3) return std::printf("usage: xex_clean_image <default.xex> <out image>\n"), 2;
    std::vector<uint8_t> xex;
    if (FILE* f = std::fopen(argv[1], "rb")) {
        std::fseek(f, 0, SEEK_END);
        xex.resize(std::ftell(f));
        std::fseek(f, 0, SEEK_SET);
        std::fread(xex.data(), 1, xex.size(), f);
        std::fclose(f);
    }
    lsw_xex::Info info;
    if (const char* e = lsw_xex::parse(xex.data(), xex.size(), &info)) return std::printf("parse: %s\n", e), 1;
    std::vector<uint8_t> image(info.image_size);
    TinyAes aes;
    if (const char* e = lsw_xex::build_image(xex.data(), xex.size(), info, image.data(), image.size(), aes))
        return std::printf("build: %s\n", e), 1;
    FILE* o = std::fopen(argv[2], "wb");
    if (!o) return 1;
    std::fwrite(image.data(), 1, image.size(), o);
    std::fclose(o);
    std::printf("image 0x%X bytes at 0x%08X (compression %u), header 0x%X bytes\n", info.image_size, info.load_address,
                info.compression, info.header_size);
    return 0;
}
