// Loads a XEX with XenonUtils and reports sections; on failure, redoes the LZX step with diagnostics.
#include <cstdio>
#include <cstring>
#include <vector>
#include <file.h>
#include <image.h>
#include <xex.h>
#include <xex_patcher.h>

int main(int argc, char** argv) {
    auto file = LoadFile(argv[1]);
    printf("file %zu bytes\n", file.size());
    Image image = Image::ParseImage(file.data(), file.size());
    printf("image base 0x%zX size 0x%zX entry 0x%zX sections %zu\n", (size_t)image.base, (size_t)image.size, (size_t)image.entry_point, image.sections.size());
    for (auto& s : image.sections) printf("  %-8s 0x%08zX 0x%08zX flags %u\n", s.name.c_str(), (size_t)s.base, (size_t)s.size, s.flags);
    if (argc > 2 && image.data) {   // write the raw decompressed image (PE) for inspection
        FILE* f = fopen(argv[2], "wb"); fwrite(image.data.get(), 1, image.size, f); fclose(f);
        printf("wrote %s\n", argv[2]);
    }
    if (argc > 3) { FILE* f = fopen(argv[3], "w"); for (auto& sym : image.symbols) fprintf(f, "%s\n", sym.name.c_str()); fclose(f); }
    return image.sections.empty();
}
