// BO2's memory copy and fill routines, as native code ([rexcrt] in games/bo2/overrides.toml).
//
// The codegen drops the recompiled bodies of the functions listed under [rexcrt] and calls rexcrt_<key> instead,
// from every direct call and from the dispatch table (so function pointers land here too). The addresses, and the
// evidence that each one is a plain memcpy/memmove/memset, are in games/bo2/overrides.toml:
//   bo2zm_memcpy   0x82916330  CRT memcpy (forward)            bo2zm_memmove 0x82916270  CRT memmove
//   bo2zm_memset   0x82916AE0  CRT memset                      bo2zm_xmemcpy 0x827D33F0  VMX memcpy (dcbzl)
//   bo2zm_xmemset  0x827D2EC0  VMX memset (dcbzl)              bo2zm_bigcopy 0x827D3290, bo2zm_bigcopy2 0x827D3340
//
// Why not the SDK's own rexcrt_memcpy/memset (kernel/crt/memory.cpp): those go through HostToGuestFunction, which
// sets r3 = host pointer - base. On PC, guest addresses from 0xE0000000 up sit 0x1000 further in host memory
// (PhysicalHostOffset), so a copy into that physical view would return dst + 0x1000, and MSVC callers may use
// memcpy's return value. Here r3 is left as it came in, which is dst: what every one of these routines returns.
// No other register is written: the 360 routines only clobber volatile registers, which no caller may rely on.
//
// All copies use memmove semantics. That is a superset of each 360 routine wherever its result was defined: the
// CRT memcpy only copies forwards (memmove's dst < src case), and the VMX copies clear destination lines with dcbzl
// before reading the source, so they never supported overlap at all.

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>

#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/system/xmemory.h>

#include "bo2zm_page_writes.h"
#if !defined(BO2_GAME_CAMPAIGN)
#include "bo2zm_mod_hud_fit.h"
#endif

namespace {

inline uint8_t* Host(uint8_t* base, uint32_t guest) {
  return rex::memory::GuestPtr<uint8_t*>(base, guest);
}

// The three physical views (A, C, E) are one memory: compare writes by physical address.
inline uint32_t Flat(uint32_t guest) { return guest >= 0xA0000000 ? guest & 0x1FFFFFFF : guest; }

// Fault hunting: BO2ZM_WATCH_WRITES=<hex guest address> logs every copy and fill here that touches the 12 bytes
// there: who wrote (lr), from where, and what landed. Town load fault: A676E300 (reports/theory-bo2-faults.md).
const uint32_t g_watch = [] {
  const char* text = std::getenv("BO2ZM_WATCH_WRITES");
  return text ? Flat(uint32_t(std::strtoul(text, nullptr, 16))) : 0;
}();

[[gnu::noinline]] void LogWatched(const char* what, PPCContext& ctx, uint8_t* base, uint32_t n) {
  const uint32_t dst = Flat(ctx.r3.u32);
  static std::atomic<int> lines{0};
  if (dst >= uint64_t(g_watch) + 12 || uint64_t(dst) + n <= g_watch || lines++ >= 200) return;
  // Read back through the writer's own view.
  const auto* now = reinterpret_cast<const rex::be<uint32_t>*>(Host(base, ctx.r3.u32 - dst + g_watch));
  REXLOG_INFO("[watch] {} dst {:08X} n {} src/value {:08X} lr {:08X}: now {:08X} {:08X} {:08X}", what, ctx.r3.u32, n,
              ctx.r4.u32, uint32_t(ctx.lr), uint32_t(now[0]), uint32_t(now[1]), uint32_t(now[2]));
#if !defined(BO2_GAME_CAMPAIGN)
  // A copy out of the zone loader's decompressed blocks (sub_822AD5D8: 0x8080-byte buffers from 0x82D93580, each
  // with compressed pointer, compressed size, bytes left, read offset and a busy byte from + 0x8020): its state too,
  // to tell a block read before its job finished (busy 1) from a block that was decompressed wrong.
  constexpr uint32_t kBlocks = 0x82D93580, kBlockSize = 0x8080;
  const uint32_t at = ctx.r4.u32 - kBlocks;
  if (what[0] == 'c' && at < 8 * kBlockSize) {
    const auto* state = reinterpret_cast<const rex::be<uint32_t>*>(Host(base, kBlocks + at / kBlockSize * kBlockSize + 0x8020));
    REXLOG_INFO("[watch]   from loader block {} + {:04X}: compressed {:08X} + {}, left {}, offset {:04X}, busy {}",
                at / kBlockSize, at % kBlockSize, uint32_t(state[0]), uint32_t(state[1]), uint32_t(state[2]),
                uint32_t(state[3]), uint32_t(state[4]) >> 24);
  }
#endif
}

// r3 = dst, r4 = src, r5 = byte count; returns dst in r3 (untouched).
// Copies and fills into physical memory are stamped for the renderer's vertex reuse (bo2zm_page_writes.h): the
// asset loader and the UP draws write vertex data this way.
inline void Move(PPCContext& ctx, uint8_t* base) {
  const uint32_t n = ctx.r5.u32;
  if (n != 0) [[likely]] {
#if !defined(BO2_GAME_CAMPAIGN)
    if ((n == 124 && bo2zm::mod_hud_fit::IsCopySite(uint32_t(ctx.lr))) ||
        (n == 10760 && (bo2zm::mod_hud_fit::IsUnknownPsCopySite(uint32_t(ctx.lr)) ||
                        bo2zm::mod_hud_fit::IsBulkPsCopySite(uint32_t(ctx.lr))))) [[unlikely]]
      bo2zm::mod_hud_fit::BeforeCopy(ctx, base);
#endif
    std::memmove(Host(base, ctx.r3.u32), Host(base, ctx.r4.u32), n);
#if !defined(BO2_GAME_CAMPAIGN)
    if (n == 124 && bo2zm::mod_hud_fit::IsCopySite(uint32_t(ctx.lr))) [[unlikely]]
      bo2zm::mod_hud_fit::AfterCopy(ctx, base);
#endif
    bo2zm::page_writes::MarkGuest(ctx.r3.u32, n);
    if (g_watch) [[unlikely]] LogWatched("copy", ctx, base, n);
  }
}

// r3 = dst, r4 = value (its low byte), r5 = byte count; returns dst in r3 (untouched).
inline void Fill(PPCContext& ctx, uint8_t* base) {
  const uint32_t n = ctx.r5.u32;
  if (n != 0) [[likely]] {
    std::memset(Host(base, ctx.r3.u32), int(ctx.r4.u32 & 0xFF), n);
    bo2zm::page_writes::MarkGuest(ctx.r3.u32, n);
    if (g_watch) [[unlikely]] LogWatched("fill", ctx, base, n);
  }
}

}  // namespace

extern "C" REX_FUNC(rexcrt_bo2zm_memcpy) { Move(ctx, base); }
extern "C" REX_FUNC(rexcrt_bo2zm_memmove) { Move(ctx, base); }
extern "C" REX_FUNC(rexcrt_bo2zm_xmemcpy) { Move(ctx, base); }
extern "C" REX_FUNC(rexcrt_bo2zm_bigcopy) { Move(ctx, base); }
extern "C" REX_FUNC(rexcrt_bo2zm_bigcopy2) { Move(ctx, base); }
extern "C" REX_FUNC(rexcrt_bo2zm_memset) { Fill(ctx, base); }
extern "C" REX_FUNC(rexcrt_bo2zm_xmemset) { Fill(ctx, base); }
