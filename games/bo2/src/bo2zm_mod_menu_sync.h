// System Link mod menu tables between consoles (bo2zm_mod_menu_sync.cpp).

#pragma once

#include <cstdint>

namespace bo2zm::mod_menu_sync {

// Main thread, every frame (bo2zm::match::EveryFrame).
void EveryFrame(uint8_t* base);

}  // namespace bo2zm::mod_menu_sync
