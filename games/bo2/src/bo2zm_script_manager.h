// Script selection is persistent; VM changes take effect after restarting the map.
#pragma once
#include <filesystem>
#include <string>
#include <string_view>
#include <rex/ppc.h>

namespace bo2zm::scripts {
void Boot();
std::filesystem::path Root();
std::string Selected();
bool LegacySizes();
void Configured(std::string_view mod);
void Rejected(std::string_view reason);
void SkippedMap(std::string_view maps);
void EveryFrame(PPCContext& ctx, uint8_t* base);
}  // namespace bo2zm::scripts
