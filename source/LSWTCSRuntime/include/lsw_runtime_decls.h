// LOTR (27 November 2026): runtime declarations that TCS kept in its hand-edited generated ppc_context.h (next to the
// guarded indirect call). The runtime's own files use them; the generated game code does not, so they live here and
// CMakeLists.txt force-includes this header into the runtime target only (changing ppc_context.h would rebuild every
// game unit). Text as in TCS's `source/Convert 360/LSWTCS/output/ppc_context.h`.
#pragma once
#include <csetjmp>
#include <cstdint>

struct PPCContext;

// RAM trace logger (kernel_stubs.cpp) — use INSTEAD of printf in recomp diagnostics
// to avoid perturbing the timing-fragile load race. Env-gated LSWTCS_TRACE=1.
extern "C" void dbg_ram(const char* fmt, ...);
extern "C" uint32_t dbg_tid();    // GetCurrentThreadId
extern "C" int      dbg_tinit();  // 1 if this thread ran apiThreadStartup per-thread init
extern "C" void     lswtcs_watch_guest(uint32_t guest_addr);  // arm HW write-watch (LSWTCS_CTXWATCH)
extern "C" volatile uint32_t g_dbg_ctx_addr;  // live compiler-context addr (set at CTXNEW) for alloc-aliasing check
void lswtcs_heaptest(struct PPCContext& ctx, uint8_t* base);  // gated free-list self-check (LSWTCS_HEAPTEST)
extern "C" uint32_t lswtcs_pool_alloc(uint32_t size);  // small-virtual-heap bypass alloc (0 = not handled)
extern "C" int      lswtcs_pool_free(uint32_t addr);   // returns 1 if addr was ours
extern "C" volatile int g_emit_fn;   // hang tracker — emit callees set on entry; timer logs it
// TCS shader-compile abort (its HLSL compiler's NORETURN assert handler): setjmp at the compile entry, longjmp out of
// the handler while a compile is active.
extern "C" jmp_buf       g_compile_jmp;    // set at compile entry
extern "C" volatile int  g_compile_active; // 1 while inside a shader compile (gates the longjmp)
extern "C" void          lswtcs_compile_abort(uint32_t code, uint32_t caller); // longjmp back to compile entry
extern "C" int           lswtcs_skip4801(); // 1 = treat empty operand-list as 0 operands (LSWTCS_SKIP4801, default on)
extern "C" void          lswtcs_dump_mem(uint32_t guest_addr, uint32_t len, const char* tag); // one-shot file dump
extern "C" uint32_t       lswtcs_fix_semantics(uint32_t src, uint32_t len, uint32_t* outlen); // inject input semantics (LSWTCS_SEMFIX)
extern "C" void           lswtcs_logresult(uint32_t ret, uint32_t errstr_guest); // printf compile result to h.log
extern "C" void           lswtcs_logassert(uint32_t key, uint32_t count, uint32_t table); // printf emit binding-lookup key
extern "C" void           lswtcs_logcmp(uint32_t key, uint32_t ent, uint32_t flags, uint32_t res); // printf per-entry compare
extern "C" int            lswtcs_pathb_compile(const char* hlsl, uint32_t len); // Path B: game HLSL -> D3D12 shader
extern "C" uint32_t       lswtcs_stub_source(uint32_t* outlen); // LSWTCS_STUBSRC: trivial source for the game's compiler
extern "C" void           lswtcs_fix_semtable(); // repair zeroed f4 fields in the D3D semantic table (TCS address)
