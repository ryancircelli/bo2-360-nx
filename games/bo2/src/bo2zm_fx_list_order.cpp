// The effect list's collector and reader order on Apple cores (kept when the neutral entity-scan native was deleted).
// The collector (sub_822F4650) ends with two plain stores and no barrier between them: the new first index
// ([list + 24]), then the reader count back to 0 ([list + 2096]). An Apple core can show another core the second one
// first (the 360's in-order cores never did): a reader then takes the list and still reads the old first index, so it
// walks the entities the collector has just freed and zero-filled, and the draw job (sub_822EAB50 from sub_822EAD08)
// reads [0 + 28]: the "read of guest 0x1C" fault. So a reader waits for any thread still inside the collector, whose
// stores are all visible once its count below is back down. tools/litmus/fx_list_store_order.cpp is the same code
// shape on its own: 1 reader in 230 collections saw the old index on an M-series core, none with this.
// Generated code must call these through sub_X: tools/direct_calls.py --check on the BO2 tree.
#include <atomic>

#include <rex/hook.h>

#include "bo2zm_game.h"

REX_EXTERN(__imp__sub_822E6B78);
REX_EXTERN(__imp__sub_822F4650);

namespace {
std::atomic<int> g_collectors{0};
}  // namespace

REX_HOOK_RAW(sub_822F4650) {
  g_collectors.fetch_add(1);
  __imp__sub_822F4650(ctx, base);
  g_collectors.fetch_sub(1);
}

// sub_822E6B78(world r3): one more reader of the list.
REX_HOOK_RAW(sub_822E6B78) {
  __imp__sub_822E6B78(ctx, base);
  while (g_collectors.load() != 0) [[unlikely]] {
  }
}
