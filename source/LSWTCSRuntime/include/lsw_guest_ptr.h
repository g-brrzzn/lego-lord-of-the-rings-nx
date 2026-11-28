// Copied from the TCS port (lswtcs-nx), source/LSWTCSRuntime/include/lsw_guest_ptr.h, on 27 November 2026.
// log135: guest pointer range checks.
//
// Runtime and hand-written patches in the generated game code accept guest pointers in 0x80000000 (or 0x82000000) to
// 0x94000000, where the image, the virtual heap and the physical blocks lie. log135 adds a range for virtual
// reservations the 512 MB cannot hold (LSW_VEXT_LO-LSW_VEXT_HI): address space whose memory the runtime maps only when
// the game commits pages, as on the console. workspace-tools/widen_guest_ptr_checks.py rewrites the checks to these
// helpers.
#pragma once
#include <stdint.h>

#define LSW_VEXT_LO 0x60000000u
#define LSW_VEXT_HI 0x70000000u

// LOTR (28 November 2026, run 6): the top of the accepted range. TCS's physical blocks never passed 0x94000000; LOTR's
// heap lies at 0x98011000-0x9EFF1000 (a 256 MB block, then its main heap), so every runtime check refused heap
// pointers. The 512 MB window maps 0x80000000-0xA0000000, so 0xA0000000 is safe.
#ifdef LSW_GAME_LOTR
#define LSW_GUEST_PTR_TOP 0xA0000000u
#else
#define LSW_GUEST_PTR_TOP 0x94000000u
#endif

static inline bool lsw_vext_ptr(uint32_t a) { return a - LSW_VEXT_LO < LSW_VEXT_HI - LSW_VEXT_LO; }
static inline bool lsw_gptr80(uint32_t a) { return a - 0x80000000u < LSW_GUEST_PTR_TOP - 0x80000000u || lsw_vext_ptr(a); }
static inline bool lsw_gptr82(uint32_t a) { return a - 0x82000000u < LSW_GUEST_PTR_TOP - 0x82000000u || lsw_vext_ptr(a); }
