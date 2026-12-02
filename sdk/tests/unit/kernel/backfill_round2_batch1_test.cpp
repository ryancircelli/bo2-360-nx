#include <array>
#include <filesystem>

#include <catch2/catch_test_macros.hpp>
#include <rex/memory/utils.h>
#include <rex/runtime.h>
#include <rex/system/xtypes.h>

namespace rex::kernel::xam {
u32 XGetAVPack_entry();
u32 XamUserGetOnlineCountryFromXUID_entry(u64);
u32 XamSessionCreateHandle_entry(mapped_u32);
u32 XamSessionRefObjByHandle_entry(u32, mapped_u32);
u32 XamTaskCloseHandle_entry(u32);
u32 XamEnableInactivityProcessing_entry(u32, u32);
u32 XamFree_entry(mapped_u32);
u32 XamShowMessageBoxUIEx_entry(u32, mapped_wstring, mapped_wstring, u32, mapped_u32, u32,
                                u32, u32, mapped_u32, mapped_void);
}  // namespace rex::kernel::xam

namespace rex::kernel::xboxkrnl {
u32 XAudioGetVoiceCategoryVolume_entry(u32, mapped_f32);
void VdGetSystemCommandBuffer_entry(mapped_void, mapped_void);
}  // namespace rex::kernel::xboxkrnl

using namespace rex;

TEST_CASE("Backfilled XAM user and session defaults follow their contracts", "[kernel][xam]") {
  using namespace rex::kernel::xam;

  CHECK(XGetAVPack_entry() == 6);  // VGA; games accept this as a supported video pack.
  CHECK(XamUserGetOnlineCountryFromXUID_entry(0) == 103);  // offline console default: US.
  CHECK(XamUserGetOnlineCountryFromXUID_entry(0x0009000000000001ull) == 103);

  be_u32 handle = 0;
  CHECK(XamSessionCreateHandle_entry(mapped_u32::from_host(&handle)) == X_ERROR_SUCCESS);
  CHECK(handle == 0xCAFEDEAD);
  be_u32 object = 0;
  CHECK(XamSessionRefObjByHandle_entry(handle, mapped_u32::from_host(&object)) == X_ERROR_SUCCESS);
  CHECK(object == 0xDEADF00D);
}

TEST_CASE("Backfilled task and inactivity APIs return success", "[kernel][xam]") {
  using namespace rex::kernel::xam;
  CHECK(XamTaskCloseHandle_entry(0x12345678) == X_STATUS_SUCCESS);
  CHECK(XamEnableInactivityProcessing_entry(0, 0) == X_ERROR_SUCCESS);
  CHECK(XamEnableInactivityProcessing_entry(0, 1) == X_ERROR_SUCCESS);
}

TEST_CASE("Backfilled audio volume getter initializes its output", "[kernel][audio]") {
  be_f32 volume = -99.0f;
  CHECK(rex::kernel::xboxkrnl::XAudioGetVoiceCategoryVolume_entry(
            0, mapped_f32::from_host(&volume)) == X_ERROR_SUCCESS);
  CHECK(float(volume) == 1.0f);
}

TEST_CASE("Backfilled system command buffer writes the console markers", "[kernel][video]") {
  std::array<uint8_t, 0x94> command{};
  be_u32 identifier = 0;
  rex::kernel::xboxkrnl::VdGetSystemCommandBuffer_entry(
      mapped_void::from_host(command.data()), mapped_void::from_host(&identifier));
  CHECK(memory::load_and_swap<uint32_t>(command.data()) == 0xBEEF0000);
  CHECK(identifier == 0xBEEF0001);
  for (size_t i = sizeof(uint32_t); i < command.size(); ++i) CHECK(command[i] == 0);
}

TEST_CASE("Message box Ex rejects an unavailable local user", "[kernel][xam][ui]") {
  CHECK(rex::kernel::xam::XamShowMessageBoxUIEx_entry(
            4, {}, {}, 0, {}, 0, 0, 0, {}, {}) == X_ERROR_NO_SUCH_USER);
}

TEST_CASE("XamFree releases a system heap allocation", "[kernel][xam]") {
  Runtime runtime(std::filesystem::current_path());
  RuntimeConfig config{};
  config.tool_mode = true;
  REQUIRE(runtime.Setup(std::move(config)) == X_STATUS_SUCCESS);
  uint32_t address = runtime.memory()->SystemHeapAlloc(32);
  REQUIRE(address != 0);
  CHECK(rex::kernel::xam::XamFree_entry(mapped_u32(nullptr, address)) == X_ERROR_SUCCESS);
  runtime.Shutdown();
}
