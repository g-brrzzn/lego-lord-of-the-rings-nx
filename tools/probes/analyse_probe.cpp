// Replays XenonRecomp's Recompiler::Analyse function discovery (pdata, bl targets, linear sweep with invalid words skipped)
// and reports any step that does not advance (a size-0 function or symbol), which loops forever in XenonRecomp.
#include <cstdio>
#include <cstring>
#include <set>
#include <map>
#include <file.h>
#include <image.h>
#include <xbox.h>
#include <ppc.h>
#include "function.h"

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    FILE* last = nullptr;
    auto file = LoadFile(argv[1]);
    Image image = Image::ParseImage(file.data(), file.size());
    std::map<size_t, size_t> syms;   // address -> size (functions only)
    for (auto& s : image.symbols) if (s.type == Symbol_Function) syms[s.address] = s.size;
    auto& pdata = *image.Find(".pdata");
    size_t count = pdata.size / sizeof(IMAGE_CE_RUNTIME_FUNCTION);
    auto* pf = (IMAGE_CE_RUNTIME_FUNCTION*)pdata.data;
    size_t zero_pdata = 0;
    for (size_t i = 0; i < count; i++) {
        auto fn = pf[i];
        fn.BeginAddress = ByteSwap(fn.BeginAddress);
        fn.Data = ByteSwap(fn.Data);
        if (!syms.count(fn.BeginAddress)) {
            syms[fn.BeginAddress] = fn.FunctionLength * 4;
            if (fn.FunctionLength == 0) { if (zero_pdata++ < 10) printf("pdata entry with length 0 at %08zX\n", (size_t)fn.BeginAddress); }
        }
    }
    printf("pdata: %zu entries, %zu with length 0\n", count, zero_pdata);
    for (const auto& section : image.sections) {
        if (!(section.flags & SectionFlags_Code)) continue;
        size_t base = section.base;
        uint8_t* data = section.data;
        uint8_t* dataEnd = section.data + section.size;
        size_t bl_added = 0, bl_zero = 0;
        while (data < dataEnd) {
            uint32_t insn = ByteSwap(*(uint32_t*)data);
            if (PPC_OP(insn) == PPC_OP_B && PPC_BL(insn)) {
                size_t address = base + (data - section.data) + PPC_BI(insn);
                if (address >= section.base && address < section.base + section.size && !syms.count(address)) {
                    { FILE* f = fopen("last_addr.txt", "w"); fprintf(f, "bl %zX", address); fclose(f); }
                    auto fn = Function::Analyze(section.data + address - section.base, section.base + section.size - address, address);
                    syms[fn.base] = fn.size; bl_added++;
                    if (fn.size == 0 && bl_zero++ < 10) printf("bl target analysed to size 0 at %08zX\n", address);
                }
            }
            data += 4;
        }
        printf("%s: %zu bl targets added, %zu of size 0\n", section.name.c_str(), bl_added, bl_zero);
        data = section.data;
        size_t sweep = 0, steps = 0;
        while (data < dataEnd) {
            if (++steps > 50000000) { printf("too many steps\n"); break; }
            { uint32_t w = ByteSwap(*(uint32_t*)data); size_t skip = w == 0 ? 4 : (w == 0x82C86118u || w == 0x82D77FE0u) ? 8 : 0;
              if (skip) { base += skip; data += skip; continue; } }
            auto it = syms.find(base);
            if (it != syms.end()) {
                if (it->second == 0) { printf("STUCK: symbol of size 0 at %08zX (word %08X)\n", base, ByteSwap(*(uint32_t*)data)); return 1; }
                base += it->second; data += it->second;
            } else {
                { FILE* f = fopen("last_addr.txt", "w"); fprintf(f, "sweep %zX", base); fclose(f); }
                auto fn = Function::Analyze(data, dataEnd - data, base);
                if (fn.size == 0) { printf("STUCK: sweep analysed size 0 at %08zX (word %08X)\n", base, ByteSwap(*(uint32_t*)data)); return 1; }
                syms[fn.base] = fn.size; sweep++;
                base += fn.size; data += fn.size;
            }
        }
        printf("%s: sweep added %zu functions; total %zu\n", section.name.c_str(), sweep, syms.size());
    }
    return 0;
}
