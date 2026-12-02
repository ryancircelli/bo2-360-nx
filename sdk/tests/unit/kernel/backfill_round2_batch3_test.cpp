#include <array>
#include <cstring>

#include <catch2/catch_test_macros.hpp>
#include <rex/system/xtypes.h>

namespace rex::kernel::xam {
void NetDll_XNetInAddrToString_entry(u32, u32, mapped_string, u32);
u32 NetDll_XNetDnsLookup_entry(u32, mapped_string, u32, mapped_u32);
u32 NetDll_XNetQosServiceLookup_entry(u32, u32, u32, mapped_u32);
u32 XamUserCreateStatsEnumerator_entry(u32, u32, u64, u32, u32, mapped_void, mapped_u32,
                                       mapped_u32);
u32 XamShowSigninUIp_entry(u32, u32, u32);
u32 XamWriteGamerTile_entry(u32, u32, u32, u32, u32, u32);
}  // namespace rex::kernel::xam

namespace rex::kernel::xboxkrnl {
u32 MmMapIoSpace_entry(u32, mapped_void, u32, u32);
u32 IoDismountVolumeByFileHandle_entry(u32);
u32 StfsCreateDevice_entry(mapped_void, u32, mapped_u32);
u32 StfsControlDevice_entry(mapped_void, u32, mapped_void, u32, mapped_void, u32);
}  // namespace rex::kernel::xboxkrnl

using namespace rex;

TEST_CASE("XNet IN_ADDR formatting preserves the console byte order", "[kernel][network]") {
  std::array<char, 16> text{};
  rex::kernel::xam::NetDll_XNetInAddrToString_entry(
      1, 0xC0A80102, mapped_string::from_host(text.data()), text.size());
  CHECK(std::strcmp(text.data(), "192.168.1.2") == 0);

  std::array<char, 5> short_text{};
  rex::kernel::xam::NetDll_XNetInAddrToString_entry(
      1, 0xC0A80102, mapped_string::from_host(short_text.data()), short_text.size());
  CHECK(short_text.back() == '\0');
}

TEST_CASE("Offline DNS lookup and QoS lookup tolerate omitted output handles", "[kernel][network]") {
  CHECK(rex::kernel::xam::NetDll_XNetDnsLookup_entry(1, {}, 0, {}) == X_ERROR_SUCCESS);
  CHECK(rex::kernel::xam::NetDll_XNetQosServiceLookup_entry(1, 0, 0, {}) == X_ERROR_SUCCESS);
}

TEST_CASE("Stats enumerator validates the row count before using kernel state", "[kernel][xam]") {
  CHECK(rex::kernel::xam::XamUserCreateStatsEnumerator_entry(0, 0, 0, 0, 1, {}, {}, {}) ==
        X_ERROR_INVALID_PARAMETER);
}

TEST_CASE("Signin UI variant rejects unsupported pane counts before dispatch", "[kernel][xam][ui]") {
  CHECK(rex::kernel::xam::XamShowSigninUIp_entry(0, 3, 0) == X_ERROR_INVALID_PARAMETER);
}

TEST_CASE("Gamer tile writes complete synchronously without an overlapped request", "[kernel][xam]") {
  CHECK(rex::kernel::xam::XamWriteGamerTile_entry(0, 0, 0, 0, 0, 0) == X_ERROR_SUCCESS);
}

TEST_CASE("XMA I/O mapping preserves the guest physical address", "[kernel][memory]") {
  CHECK(rex::kernel::xboxkrnl::MmMapIoSpace_entry(2, mapped_void(nullptr, 0x12345000), 0x40,
                                                  0x404) == 0x12345000);
}

TEST_CASE("Backfilled STFS volume operations report success", "[kernel][stfs]") {
  using namespace rex::kernel::xboxkrnl;
  CHECK(IoDismountVolumeByFileHandle_entry(0x1234) == X_STATUS_SUCCESS);
  CHECK(StfsCreateDevice_entry({}, 0, {}) == X_STATUS_SUCCESS);
  CHECK(StfsControlDevice_entry({}, 0x222000, {}, 0, {}, 0) == X_STATUS_SUCCESS);
}
