#include <array>
#include <string>

#include <catch2/catch_test_macros.hpp>
#include <rex/system/xtypes.h>

namespace rex::kernel::xboxkrnl {
u32 XeKeysConsoleSignatureVerification_entry(mapped_void, mapped_void, mapped_void);
u32 XeKeysConsolePrivateKeySign_entry(mapped_void, mapped_void);
u32 XeKeysGetConsoleID_entry(mapped_void, mapped_void);
void XeCryptRandom_entry(mapped_void, u32);
}  // namespace rex::kernel::xboxkrnl

namespace rex::kernel::xam {
u32 XamNuiIsDeviceReady_entry();
u32 XamNuiIsChatMicEnabled_entry();
u32 XamNuiHudIsEnabled_entry();
u32 XamNuiHudGetInitializeFlags_entry();
u32 XamNuiCameraGetTiltControllerType_entry();
u64 XamNuiHudGetEngagedTrackingID_entry();
}  // namespace rex::kernel::xam

using namespace rex;

TEST_CASE("Console signature verification keeps the configured no-key-vault result", "[kernel][crypto]") {
  CHECK(rex::kernel::xboxkrnl::XeKeysConsoleSignatureVerification_entry({}, {}, {}) == 1);
}

TEST_CASE("Console private-key signing writes the fixed offline certificate", "[kernel][crypto]") {
  std::array<uint8_t, 0x1A8> cert;
  cert.fill(0xAA);
  std::array<uint8_t, 32> hash{};
  CHECK(rex::kernel::xboxkrnl::XeKeysConsolePrivateKeySign_entry(
            mapped_void::from_host(hash.data()), mapped_void::from_host(cert.data())) == 1);
  CHECK(cert[0] == 0);
  CHECK(cert[1] == 0);
  CHECK((std::array<uint8_t, 5>{cert[2], cert[3], cert[4], cert[5], cert[6]} ==
         std::array<uint8_t, 5>{0x93, 0x01, 0x64, 0xE6, 0x07}));
  CHECK(cert[27] == 2);
  CHECK((std::array<uint8_t, 8>{cert[28], cert[29], cert[30], cert[31], cert[32], cert[33],
                                cert[34], cert[35]} ==
         std::array<uint8_t, 8>{2, 0, 0, 5, 1, 1, 2, 2}));
  for (size_t i = 36; i < cert.size(); ++i) CHECK(cert[i] == 0);
}

TEST_CASE("Console ID returns the configured five-byte and hexadecimal values", "[kernel][crypto]") {
  std::array<uint8_t, 5> raw{};
  std::array<char, 12> hex{};
  CHECK(rex::kernel::xboxkrnl::XeKeysGetConsoleID_entry(
            mapped_void::from_host(raw.data()), mapped_void::from_host(hex.data())) ==
        X_STATUS_SUCCESS);
  CHECK((raw == std::array<uint8_t, 5>{0x93, 0x01, 0x64, 0xE6, 0x07}));
  CHECK(std::string(hex.begin(), hex.end()) == "245149100000");
}

TEST_CASE("Offline cryptographic random placeholder writes only the requested bytes", "[kernel][crypto]") {
  std::array<uint8_t, 12> bytes;
  bytes.fill(0xAA);
  rex::kernel::xboxkrnl::XeCryptRandom_entry(mapped_void::from_host(bytes.data()), 8);
  for (size_t i = 0; i < 8; ++i) CHECK(bytes[i] == 0xFD);
  for (size_t i = 8; i < bytes.size(); ++i) CHECK(bytes[i] == 0xAA);
}

TEST_CASE("NUI readiness accessors report the absent sensor", "[kernel][nui]") {
  using namespace rex::kernel::xam;
  CHECK(XamNuiIsDeviceReady_entry() == 0);
  CHECK(XamNuiIsChatMicEnabled_entry() == 0);
  CHECK(XamNuiHudIsEnabled_entry() == 0);
  CHECK(XamNuiHudGetInitializeFlags_entry() == 0);
  CHECK(XamNuiCameraGetTiltControllerType_entry() == 0);
  CHECK(XamNuiHudGetEngagedTrackingID_entry() == 0);
}
