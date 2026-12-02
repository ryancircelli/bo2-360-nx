// Bit-exact Xenon vmsum4fp128 for BO2 native helpers.
#pragma once

#include <rex/ppc/fpu.h>

namespace bo2zm::vmx {

inline simde__m128 Dot4(simde__m128 a, simde__m128 b) {
  return rex::ppc::simd::DotProduct4(a, b, true);
}

}  // namespace bo2zm::vmx
