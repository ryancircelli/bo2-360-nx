// Xenon vmsum4fp128 arithmetic for the BO2 native helpers.
#pragma once

#include <cmath>
#include <cstdint>
#include <cstring>

#include <simde/x86/sse.h>

namespace bo2zm::vmx {

// Guest lanes are exposed to the host in reverse order. Xenon multiplies in double precision,
// adds in guest order (0+2)+(1+3), then rounds once to float. Finite overflow becomes QNaN;
// denormal inputs and results flush to signed zero, matching VSCR.NJ.
inline simde__m128 Dot4(simde__m128 a, simde__m128 b) {
  alignas(16) float av[4], bv[4];
  simde_mm_store_ps(av, a);
  simde_mm_store_ps(bv, b);
  double products[4]{};
  for (int lane = 0; lane < 4; ++lane) {
    uint32_t ab, bb;
    std::memcpy(&ab, &av[3 - lane], sizeof(ab));
    std::memcpy(&bb, &bv[3 - lane], sizeof(bb));
    if ((ab & 0x7F800000u) == 0) ab &= 0x80000000u;
    if ((bb & 0x7F800000u) == 0) bb &= 0x80000000u;
    float af, bf;
    std::memcpy(&af, &ab, sizeof(af));
    std::memcpy(&bf, &bb, sizeof(bf));
    products[lane] = double(af) * double(bf);
  }
  const double sum = (products[0] + products[2]) + (products[1] + products[3]);
  const float rounded = static_cast<float>(sum);
  uint32_t bits;
  std::memcpy(&bits, &rounded, sizeof(bits));
  if (std::isnan(rounded) || (std::isinf(rounded) && !std::isinf(sum))) {
    bits = 0x7FC00000u;
  } else if ((bits & 0x7F800000u) == 0) {
    bits &= 0x80000000u;
  }
  float broadcast;
  std::memcpy(&broadcast, &bits, sizeof(broadcast));
  return simde_mm_set1_ps(broadcast);
}

}  // namespace bo2zm::vmx
