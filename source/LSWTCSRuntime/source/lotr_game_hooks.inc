// LOTR (28 November 2026): diagnostic hooks on LEGO The Lord of the Rings guest functions. Included at the end of
// kernel_stubs.cpp (after lotr_kernel_imports.inc), LOTR builds only. Each wraps the guest function and calls it
// unchanged; they only print. Addresses are LOTR's (generated code, private/gen/output_nv).

extern "C" PPC_FUNC(__imp__sub_82432C90);
extern "C" PPC_FUNC(__imp__sub_82CFB8B0);

// sub_82432C90: the game allocator's out-of-memory report (r3 heap, r4 requested bytes, r5 "From" name). It formats
// "** Out of memory **\nRequested = %s\nLargest Fragment = %s\nFree Bytes = %s\nFrom: %s" (0x82043068) into a local
// buffer that the retail build never prints. Run 6/7: suspected cause of null buffers (UNVERIFIED).
PPC_FUNC(sub_82432C90) {
    static int n = 0;
    if (n++ < 20) {
        const uint32_t name = ctx.r5.u32;
        char nm[64] = "?";
        if (lotr_gp(name)) { int i = 0; for (; i < 63; ++i) { const char c = (char)PPC_LOAD_U8(name + i); if (!c) break; nm[i] = c; } nm[i] = 0; }
        printf("[GAMEOOM] heap 0x%08X requested %u bytes from \"%s\" lr 0x%08X\n", ctx.r3.u32, ctx.r4.u32, nm, (uint32_t)ctx.lr);
        fflush(stdout);
    }
    __imp__sub_82432C90(ctx, base);
}

// sub_82CFB8B0: XDK texture tiling routine called by the texture loader sub_82544FB0 (name UNVERIFIED; 10 arguments,
// r3-r10 and two on the stack). Run 7 faulted in the memcpy below it writing near guest 0x00100000.
PPC_FUNC(sub_82CFB8B0) {
    static int n = 0;
    if (n++ < 24) {
        printf("[XGTILE] #%d r3=%08X r4=%08X r5=%08X r6=%08X r7=%08X r8=%08X r9=%08X r10=%08X sp+84=%08X sp+92=%08X lr=%08X\n",
               n, ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, ctx.r8.u32, ctx.r9.u32, ctx.r10.u32,
               PPC_LOAD_U32(ctx.r1.u32 + 84), PPC_LOAD_U32(ctx.r1.u32 + 92), (uint32_t)ctx.lr);
        fflush(stdout);
    }
    __imp__sub_82CFB8B0(ctx, base);
}

// sub_82C865A0: the XDK memset (r3 destination, r4 byte, r5 count; returns r3 unchanged). Run 20 (evidence: the inflate's
// code-length table had 0 where the stream's "repeat previous length" code 16 had to write 8 three times, so every
// later Huffman code was wrong and the decoded texture header read "FFl " instead of "DDS "): the generated function
// ends at the `bdzlr-` that finishes the 1-3 trailing bytes, and the next two instructions (`stb r4,1(r6); bdzlr-` and
// `stb r4,2(r6); blr` = sub_82C86630 / sub_82C86638, generated as separate functions) are never reached, so a count with
// a remainder of 2 or 3 bytes wrote only the first of them. XenonRecomp emits no fall-through into the next function
// after a conditional return. A native memset has the same result for every count.
PPC_FUNC(sub_82C865A0) {
    const uint32_t dst = ctx.r3.u32, n = ctx.r5.u32;
    if (n) lsw_guest::fill(lsw_host(dst), (int)ctx.r4.u8, n);
}
