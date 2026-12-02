#include <catch2/catch_test_macros.hpp>
#include <rex/system/xtypes.h>

namespace rex::kernel::xam {
u32 XamVoiceCreate_entry(u32 user_index, u32 max_attached_packets, mapped_u32 out_voice_ptr);
}

TEST_CASE("XamVoiceCreate denies unavailable voice and clears the output", "[kernel][voice]") {
  using namespace rex;
  uint32_t voice = 0xDEADBEEF;
  const auto out_voice = mapped_u32::from_host(&voice);

  CHECK(kernel::xam::XamVoiceCreate_entry(0, 0xF, out_voice) == X_ERROR_ACCESS_DENIED);
  CHECK(voice == 0);

  voice = 0xDEADBEEF;
  CHECK(kernel::xam::XamVoiceCreate_entry(1, 0xF, out_voice) == X_ERROR_ACCESS_DENIED);
  CHECK(voice == 0);
}
