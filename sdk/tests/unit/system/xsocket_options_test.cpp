#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <cstring>

#include <rex/system/xsocket.h>

#if REX_PLATFORM_WIN32
#include <WinSock2.h>
#else
#include <sys/socket.h>
#endif

using rex::system::XSocket;

TEST_CASE("XSocket converts guest integer socket options to host byte order", "[xsocket]") {
  XSocket socket(nullptr);
  REQUIRE(socket.Initialize(XSocket::X_AF_INET, XSocket::X_SOCK_DGRAM, XSocket::X_IPPROTO_UDP) == 0);

  // Guest memory contains big-endian 0x00020000, the 128 KiB Gears requests.
  uint8_t guest_value[4] = {0x00, 0x02, 0x00, 0x00};
  REQUIRE(socket.SetOption(0xFFFF, 0x1002, guest_value, sizeof(guest_value)) == 0);

  int native_value = 0;
  socklen_t native_len = sizeof(native_value);
  REQUIRE(getsockopt(socket.native_handle(), SOL_SOCKET, SO_RCVBUF, &native_value, &native_len) == 0);
  CHECK(native_value >= 0x20000);

  uint8_t returned_value[4] = {};
  uint32_t returned_len = sizeof(returned_value);
  REQUIRE(socket.GetOption(0xFFFF, 0x1002, returned_value, &returned_len) == 0);
  CHECK(returned_len == sizeof(returned_value));
  CHECK(std::memcmp(returned_value, guest_value, sizeof(guest_value)) == 0);
}
