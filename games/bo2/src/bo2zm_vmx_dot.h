// Xenon vmsum4fp128 for BO2 native helpers. This is the ARM path from the engine's
// VmxDot implementation, kept local so the external package builds against v0.11.
#pragma once

#include <cmath>
#include <cstdint>

#include <rex/ppc/context.h>
#include <rex/ppc/fpu.h>
#include <simde/x86/sse.h>

#if defined(__aarch64__) || defined(_M_ARM64)
#include <arm_neon.h>
#endif

namespace bo2zm::vmx {

#if defined(__aarch64__) || defined(_M_ARM64)
inline simde__m128 Dot4Neon(simde__m128 a, simde__m128 b, bool flush_in_software) {
  const uint32x4_t exponent = vdupq_n_u32(0x7F800000u), sign = vdupq_n_u32(0x80000000u);
  uint32x4_t ab = vreinterpretq_u32_f32(simde__m128_to_neon_f32(a));
  uint32x4_t bb = vreinterpretq_u32_f32(simde__m128_to_neon_f32(b));
  if (flush_in_software) {
    ab = vandq_u32(ab, vorrq_u32(vtstq_u32(ab, exponent), sign));
    bb = vandq_u32(bb, vorrq_u32(vtstq_u32(bb, exponent), sign));
  }
  const float32x4_t af = vreinterpretq_f32_u32(ab), bf = vreinterpretq_f32_u32(bb);
  // Host lane 3-i is guest element i: low={p3,p2}, high={p1,p0}.
  const float64x2_t lo = vmulq_f64(vcvt_f64_f32(vget_low_f32(af)), vcvt_f64_f32(vget_low_f32(bf)));
  const float64x2_t hi = vmulq_f64(vcvt_high_f64_f32(af), vcvt_high_f64_f32(bf));
  const float64x2_t pairs = vaddq_f64(hi, lo);
  const float64x2_t sum = vpaddq_f64(pairs, pairs);
  uint32x2_t bits = vreinterpret_u32_f32(vcvt_f32_f64(sum));
  if (flush_in_software)
    bits = vand_u32(bits, vorr_u32(vtst_u32(bits, vget_low_u32(exponent)), vget_low_u32(sign)));
  if ((~vget_lane_u32(bits, 0) & 0x7F800000u) == 0 && !std::isinf(vgetq_lane_f64(sum, 0)))
    bits = vset_lane_u32(0x7FC00000u, bits, 0);
  return simde__m128_from_neon_f32(vreinterpretq_f32_u32(vdupq_lane_u32(bits, 0)));
}
#endif

inline simde__m128 Dot4(simde__m128 a, simde__m128 b) {
#if defined(__aarch64__) || defined(_M_ARM64)
  const bool flush_in_software = (rex::ppc::FPSCRPlatform::GetCSR() & rex::ppc::FPSCRPlatform::kFlushMask) == 0;
  return Dot4Neon(a, b, flush_in_software);
#else
  return rex::ppc::simd::DotProduct4(a, b, true);
#endif
}

}  // namespace bo2zm::vmx
