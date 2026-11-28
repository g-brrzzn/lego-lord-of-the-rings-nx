// Disassembles ranges of the raw image (private/image.bin, loaded at 0x82000000) with XenonRecomp's own disassembler.
// Usage: dis_probe <image.bin> <addr hex> <count>            one range
//        dis_probe <image.bin> -                              ranges "addr count" read from stdin, one per line
// Output: "ADDR  WORD  mnemonic operands", one instruction per line; a blank line between ranges.
#include <disasm.h>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <vector>

static std::vector<uint8_t> img;
static const uint32_t kBase = 0x82000000;

static void dump(uint32_t addr, uint32_t count)
{
    for (uint32_t i = 0; i < count; i++, addr += 4)
    {
        if (addr < kBase || addr + 4 > kBase + img.size())
            break;
        const uint8_t* p = img.data() + (addr - kBase);
        uint32_t w = (uint32_t(p[0]) << 24) | (p[1] << 16) | (p[2] << 8) | p[3];
        ppc_insn insn;
        ppc::Disassemble(p, 4, addr, insn);
        std::printf("%08X  %08X  %s %s\n", addr, w, insn.opcode ? insn.opcode->name : "?", insn.op_str);
    }
    std::printf("\n");
}

int main(int argc, char** argv)
{
    if (argc < 3)
        return std::printf("usage: dis_probe <image.bin> <addr hex> <count> | -\n"), 1;
    FILE* f = std::fopen(argv[1], "rb");
    if (!f)
        return 1;
    std::fseek(f, 0, SEEK_END);
    img.resize(std::ftell(f));
    std::fseek(f, 0, SEEK_SET);
    std::fread(img.data(), 1, img.size(), f);
    std::fclose(f);
    if (argv[2][0] == '-')
    {
        unsigned a, n;
        while (std::scanf("%x %u", &a, &n) == 2)
            dump(a, n);
    }
    else if (argc >= 4)
        dump(std::strtoul(argv[2], nullptr, 16), std::strtoul(argv[3], nullptr, 10));
    return 0;
}
