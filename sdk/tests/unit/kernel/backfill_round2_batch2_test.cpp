#include <array>

#include <catch2/catch_test_macros.hpp>
#include <rex/ppc/context.h>
#include <rex/system/xtypes.h>

namespace rex::kernel::xam {
u32 NetDll_XNetQosListen_entry(u32, mapped_void, mapped_void, u32, u32, u32);
u32 XamParseGamerTileKey_entry(mapped_u32, mapped_u32, mapped_u32, mapped_u32);
u32 XamReadTileToTexture_entry(u32, u32, u64, u32, mapped_void, u32, u32, u32);
u32 XamContentOpenFile_entry(u32, mapped_string, mapped_string, u32, mapped_u32, mapped_u32,
                             mapped_void);
u32 XamUserGetCachedUserFlags_entry(u32);
void XamGetActiveDashAppInfo_entry(mapped_void);
u32 XamProfileCreateEnumerator_entry(u32, mapped_u32);
}  // namespace rex::kernel::xam

namespace rex::kernel::xboxkrnl {
u32 RtlUpcaseUnicodeChar_entry(u32);
u32 RtlDowncaseUnicodeChar_entry(u32);
}  // namespace rex::kernel::xboxkrnl

extern "C" void __imp__XamProfileEnumerate(PPCContext&, uint8_t*);

using namespace rex;

TEST_CASE("XNet QoS listen accepts offline lobby setup", "[kernel][network]") {
  CHECK(rex::kernel::xam::NetDll_XNetQosListen_entry(1, {}, {}, 0, 0, 0) == X_ERROR_SUCCESS);
}

TEST_CASE("Gamer tile parser initializes each result word", "[kernel][xam][profile]") {
  using namespace rex;
  be_u32 key = 0x12345678;
  be_u32 title_id = 0;
  be_u32 image_id = 0;
  be_u32 flags = 0;
  CHECK(rex::kernel::xam::XamParseGamerTileKey_entry(
            mapped_u32::from_host(&key), mapped_u32::from_host(&title_id),
            mapped_u32::from_host(&image_id), mapped_u32::from_host(&flags)) == X_ERROR_SUCCESS);
  CHECK(title_id == 0xC0DE0001);
  CHECK(image_id == 0xC0DE0002);
  CHECK(flags == 0xC0DE0003);
}

TEST_CASE("Tile texture reads reject a zero tile and fill valid offline tiles", "[kernel][xam]") {
  using namespace rex;
  std::array<uint8_t, 16> pixels{};
  CHECK(rex::kernel::xam::XamReadTileToTexture_entry(
            0, 0, 0, 0, mapped_void::from_host(pixels.data()), 4, 4, 0) ==
        X_ERROR_INVALID_PARAMETER);
  CHECK(rex::kernel::xam::XamReadTileToTexture_entry(
            0, 0, 1, 0, mapped_void::from_host(pixels.data()), 4, 4, 0) == X_ERROR_SUCCESS);
  for (uint8_t pixel : pixels) CHECK(pixel == 0xFF);
}

TEST_CASE("Offline content file open reports missing files", "[kernel][xam][content]") {
  CHECK(rex::kernel::xam::XamContentOpenFile_entry(0, {}, {}, 0, {}, {}, {}) ==
        X_ERROR_FILE_NOT_FOUND);
}

TEST_CASE("Unicode character helpers map ASCII case and mask to one code unit", "[kernel][rtl]") {
  using rex::kernel::xboxkrnl::RtlDowncaseUnicodeChar_entry;
  using rex::kernel::xboxkrnl::RtlUpcaseUnicodeChar_entry;
  CHECK(RtlUpcaseUnicodeChar_entry('a') == 'A');
  CHECK(RtlUpcaseUnicodeChar_entry(0x10061) == 'A');
  CHECK(RtlDowncaseUnicodeChar_entry('Z') == 'z');
  CHECK(RtlDowncaseUnicodeChar_entry(0x1005A) == 'z');
}

TEST_CASE("Offline profile cache has no user flags", "[kernel][xam][profile]") {
  CHECK(rex::kernel::xam::XamUserGetCachedUserFlags_entry(0) == 0);
  CHECK(rex::kernel::xam::XamUserGetCachedUserFlags_entry(3) == 0);
}

TEST_CASE("Active dashboard info is an empty three word record", "[kernel][xam]") {
  std::array<uint32_t, 3> info{0xAAAAAAAA, 0xBBBBBBBB, 0xCCCCCCCC};
  rex::kernel::xam::XamGetActiveDashAppInfo_entry(mapped_void::from_host(info.data()));
  CHECK((info == std::array<uint32_t, 3>{0, 0, 0}));
  rex::kernel::xam::XamGetActiveDashAppInfo_entry({});
}

TEST_CASE("Profile enumerator rejects a missing output handle", "[kernel][xam][profile]") {
  CHECK(rex::kernel::xam::XamProfileCreateEnumerator_entry(0, {}) == X_ERROR_INVALID_PARAMETER);
}

TEST_CASE("Profile enumeration reports no more files", "[kernel][xam][profile]") {
  PPCContext context{};
  __imp__XamProfileEnumerate(context, nullptr);
  CHECK(context.r3.u32 == 0x80070012);
}
