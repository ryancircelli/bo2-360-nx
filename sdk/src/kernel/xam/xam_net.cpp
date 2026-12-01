/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2022 Ben Vanik. All rights reserved.                             *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 *
 * @modified    Tom Clay, 2026 - Adapted for ReXGlue runtime
 */

// Disable warnings about unused parameters for kernel functions
#pragma GCC diagnostic ignored "-Wunused-parameter"

#include "net_socket.h"
#include "xhttp_url.h"

#include <algorithm>
#include <climits>
#include <atomic>
#include <cerrno>
#include <cstring>
#include <mutex>
#include <random>
#include <set>

#if REX_PLATFORM_MAC
#include <sys/select.h>
#endif

#include <rex/chrono/clock.h>
#include <rex/cvar.h>
#include <rex/kernel/xam/module.h>
#include <rex/kernel/xam/private.h>
#include <rex/kernel/xboxkrnl/error.h>
#include <rex/kernel/xboxkrnl/threading.h>
#include <rex/logging.h>
#include <cstdio>
#include <rex/hook.h>
#include <rex/types.h>
#include <rex/string.h>
#include <rex/system/format.h>
#include <rex/system/kernel_state.h>
#include <rex/system/online_link.h>
#include <rex/system/xevent.h>
#include <rex/system/xsocket.h>
#include <rex/system/xthread.h>
#include <rex/system/xtypes.h>

#if REX_PLATFORM_WIN32
// NOTE: must be included last as it expects windows.h to already be included.
#define _WINSOCK_DEPRECATED_NO_WARNINGS  // inet_addr
#include <winsock2.h>                    // NOLINT(build/include_order)
#elif REX_PLATFORM_LINUX || REX_PLATFORM_MAC
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/ip.h>
#include <sys/socket.h>
#endif

REXCVAR_DECLARE(bool, net_online_trace);
REXCVAR_DECLARE(bool, net_system_link_trace);

namespace rex {
namespace kernel {
namespace xam {
using namespace rex::system;
using namespace rex::system::xam;

// https://github.com/G91/TitanOffLine/blob/1e692d9bb9dfac386d08045ccdadf4ae3227bb5e/xkelib/xam/xamNet.h
enum {
  XNCALLER_INVALID = 0x0,
  XNCALLER_TITLE = 0x1,
  XNCALLER_SYSAPP = 0x2,
  XNCALLER_XBDM = 0x3,
  XNCALLER_TEST = 0x4,
  NUM_XNCALLER_TYPES = 0x4,
};

// https://github.com/pmrowla/hl2sdk-csgo/blob/master/common/xbox/xboxstubs.h
typedef struct {
  // FYI: IN_ADDR should be in network-byte order.
  in_addr ina;                    // IP address (zero if not static/DHCP)
  in_addr inaOnline;              // Online IP address (zero if not online)
  rex::be<uint16_t> wPortOnline;  // Online port
  uint8_t abEnet[6];              // Ethernet MAC address
  uint8_t abOnline[20];           // Online identification
} XNADDR;

typedef struct {
  rex::be<int32_t> status;
  rex::be<uint32_t> cina;
  in_addr aina[8];
} XNDNS;

typedef struct {
  uint8_t flags;
  uint8_t reserved;
  rex::be<uint16_t> probes_xmit;
  rex::be<uint16_t> probes_recv;
  rex::be<uint16_t> data_len;
  rex::be<uint32_t> data_ptr;
  rex::be<uint16_t> rtt_min_in_msecs;
  rex::be<uint16_t> rtt_med_in_msecs;
  rex::be<uint32_t> up_bits_per_sec;
  rex::be<uint32_t> down_bits_per_sec;
} XNQOSINFO;

typedef struct {
  rex::be<uint32_t> count;
  rex::be<uint32_t> count_pending;
  XNQOSINFO info[1];
} XNQOS;

struct Xsockaddr_t {
  rex::be<uint16_t> sa_family;
  char sa_data[14];
};

struct X_WSADATA {
  rex::be<uint16_t> version;
  rex::be<uint16_t> version_high;
  char description[256 + 1];
  char system_status[128 + 1];
  rex::be<uint16_t> max_sockets;
  rex::be<uint16_t> max_udpdg;
  rex::be<uint32_t> vendor_info_ptr;
};

void LoadSockaddr(const uint8_t* ptr, sockaddr* out_addr) {
  out_addr->sa_family = memory::load_and_swap<uint16_t>(ptr + 0);
  switch (out_addr->sa_family) {
    case AF_INET: {
      auto in_addr = reinterpret_cast<sockaddr_in*>(out_addr);
      in_addr->sin_port = memory::load_and_swap<uint16_t>(ptr + 2);
      // Maybe? Depends on type.
      in_addr->sin_addr.s_addr = *(uint32_t*)(ptr + 4);
      break;
    }
    default:
      assert_unhandled_case(out_addr->sa_family);
      break;
  }
}

void StoreSockaddr(const sockaddr& addr, uint8_t* ptr) {
  switch (addr.sa_family) {
    case AF_UNSPEC:
      std::memset(ptr, 0, sizeof(addr));
      break;
    case AF_INET: {
      auto& in_addr = reinterpret_cast<const sockaddr_in&>(addr);
      memory::store_and_swap<uint16_t>(ptr + 0, in_addr.sin_family);
      memory::store_and_swap<uint16_t>(ptr + 2, in_addr.sin_port);
      // Maybe? Depends on type.
      memory::store_and_swap<uint32_t>(ptr + 4, in_addr.sin_addr.s_addr);
      break;
    }
    default:
      assert_unhandled_case(addr.sa_family);
      break;
  }
}

// https://github.com/joolswills/mameox/blob/master/MAMEoX/Sources/xbox_Network.cpp#L136
struct XNetStartupParams {
  uint8_t cfgSizeOfStruct;
  uint8_t cfgFlags;
  uint8_t cfgSockMaxDgramSockets;
  uint8_t cfgSockMaxStreamSockets;
  uint8_t cfgSockDefaultRecvBufsizeInK;
  uint8_t cfgSockDefaultSendBufsizeInK;
  uint8_t cfgKeyRegMax;
  uint8_t cfgSecRegMax;
  uint8_t cfgQosDataLimitDiv4;
  uint8_t cfgQosProbeTimeoutInSeconds;
  uint8_t cfgQosProbeRetries;
  uint8_t cfgQosSrvMaxSimultaneousResponses;
  uint8_t cfgQosPairWaitTimeInSeconds;
};

XNetStartupParams xnet_startup_params = {};

u32 NetDll_XNetStartup_entry(u32 caller, ppc_ptr_t<XNetStartupParams> params);
u32 NetDll_XNetStartupEx_entry(u32 caller, ppc_ptr_t<XNetStartupParams> params, u32 /*requested*/) {
  return NetDll_XNetStartup_entry(caller, params);
}

u32 NetDll_XNetStartup_entry(u32 caller, ppc_ptr_t<XNetStartupParams> params) {
  if (params) {
    assert_true(params->cfgSizeOfStruct == sizeof(XNetStartupParams));
    std::memcpy(&xnet_startup_params, params, sizeof(XNetStartupParams));
  }

  auto xam = REX_KERNEL_STATE()->GetKernelModule<XamModule>("xam.xex");

  /*
  if (!xam->xnet()) {
    auto xnet = new XNet(REX_KERNEL_STATE());
    xnet->Initialize();

    xam->set_xnet(xnet);
  }
  */

  return 0;
}

u32 NetDll_XNetCleanup_entry(u32 caller, mapped_void params) {
  auto xam = REX_KERNEL_STATE()->GetKernelModule<XamModule>("xam.xex");
  // auto xnet = xam->xnet();
  // xam->set_xnet(nullptr);

  // TODO: Shut down and delete.
  // delete xnet;

  return 0;
}

u32 NetDll_XNetGetOpt_entry(u32 one, u32 option_id, mapped_void buffer_ptr,
                            mapped_u32 buffer_size) {
  assert_true(one == 1);
  switch (option_id) {
    case 1:
      if (*buffer_size < sizeof(XNetStartupParams)) {
        *buffer_size = sizeof(XNetStartupParams);
        return 0x2738;  // WSAEMSGSIZE
      }
      std::memcpy(buffer_ptr, &xnet_startup_params, sizeof(XNetStartupParams));
      return 0;
    default:
      REXKRNL_ERROR("NetDll_XNetGetOpt: option {} unimplemented", option_id);
      return 0x2726;  // WSAEINVAL
  }
}

u32 NetDll_XNetRandom_entry(u32 caller, mapped_void buffer, u32 length) {
  // Match the credited Xenia reference's null/empty-buffer handling. Random
  // nonces must differ across peers and calls; a fixed fill breaks that contract.
  if (!buffer || !length) return 0;
  std::random_device random;
  auto* bytes = buffer.as<uint8_t*>();
  for (u32 offset = 0; offset < length;) {
    const uint32_t value = random();
    const u32 count = std::min(length - offset, u32(sizeof(value)));
    std::memcpy(bytes + offset, &value, count);
    offset += count;
  }
  return 0;
}

// Report the host socket error to the guest as a WinSock code.
// Off Windows the SDK reported 0, so a non-blocking recvfrom() with no data
// (EAGAIN) reached BO2 as "UNKNOWN ERROR" instead of WSAEWOULDBLOCK and the
// game dropped out of its menus on the Switch.
// receiving: recv/recvfrom. On the Switch an errno this table does not know
// is reported as "no data yet" for those (offline nothing ever arrives, and
// BO2 drops out on any other error); the raw value is logged once.
static uint32_t LastSocketErrorCode(const char* call, bool receiving = false) {
#if REX_PLATFORM_WIN32
  return WSAGetLastError();
#else
  uint32_t wsa = 10022;  // WSAEINVAL
  switch (errno) {
    case EAGAIN:
#if EWOULDBLOCK != EAGAIN
    case EWOULDBLOCK:
#endif
      wsa = 10035;  // WSAEWOULDBLOCK
      break;
    case EINPROGRESS: wsa = 10036; break;
    case EALREADY: wsa = 10037; break;
    case ENOTSOCK: wsa = 10038; break;
    case EMSGSIZE: wsa = 10040; break;
    case EADDRINUSE: wsa = 10048; break;
    case EADDRNOTAVAIL: wsa = 10049; break;
    case ENETDOWN: wsa = 10050; break;
    case ENETUNREACH: wsa = 10051; break;
    case ECONNABORTED: wsa = 10053; break;
    case ECONNRESET: wsa = 10054; break;
    case ENOBUFS: wsa = 10055; break;
    case EISCONN: wsa = 10056; break;
    case ENOTCONN: wsa = 10057; break;
    case ETIMEDOUT: wsa = 10060; break;
    case ECONNREFUSED: wsa = 10061; break;
    case EHOSTUNREACH: wsa = 10065; break;
    case EACCES: wsa = 10013; break;
    default: {
#if REX_PLATFORM_SWITCH
      if (receiving) {
        wsa = 10035;  // WSAEWOULDBLOCK
      }
#endif
      break;
    }
  }
#if REX_PLATFORM_SWITCH
  // The network going away is "no data yet" for recv/recvfrom too. BO2's receive loop (sub_824E1A40)
  // accepts only WSAEWOULDBLOCK and drops the match on anything else ("Failed to recvfrom() socket"), then relaunches
  // the title. After the Switch wakes from sleep the interface is down and every poll of the bound socket fails with
  // ENETDOWN; offline nothing arrives on it anyway. Sends keep their code: the game only counts them as
  // failed.
  if (receiving) {
    switch (wsa) {
      case 10050:  // WSAENETDOWN
      case 10051:  // WSAENETUNREACH
      case 10053:  // WSAECONNABORTED
      case 10054:  // WSAECONNRESET
      case 10057:  // WSAENOTCONN
      case 10060:  // WSAETIMEDOUT
      case 10061:  // WSAECONNREFUSED
      case 10065:  // WSAEHOSTUNREACH
        wsa = 10035;  // WSAEWOULDBLOCK
        break;
      default:
        break;
    }
  }
#endif
  // Log real failures (not "no data yet") with the call name. The
  // first 32, then one in 1000: BO2 polls its sockets every frame.
  if (wsa != 10035 || errno != EAGAIN) {
    static std::atomic<uint32_t> logged{0};
    const uint32_t n = logged.fetch_add(1, std::memory_order_relaxed);
    if (n < 32 || n % 1000 == 0) {
      const int e = errno;
      REXKRNL_WARN("{} failed: errno {} ({}) -> WSA {} (#{})", call, e, std::strerror(e), wsa, n + 1);
    }
  }
  return wsa;
#endif
}

static void SetLastSocketError(const char* call, bool receiving = false) {
  XThread::SetLastError(LastSocketErrorCode(call, receiving));
}

u32 NetDll_WSAStartup_entry(u32 caller, u16 version, ppc_ptr_t<X_WSADATA> data_ptr) {
// TODO(benvanik): abstraction layer needed.
#if REX_PLATFORM_WIN32
  WSADATA wsaData;
  ZeroMemory(&wsaData, sizeof(WSADATA));
  int ret = WSAStartup(version, &wsaData);

  auto data_out = REX_KERNEL_MEMORY()->TranslateVirtual(data_ptr.guest_address());

  if (data_ptr) {
    data_ptr->version = wsaData.wVersion;
    data_ptr->version_high = wsaData.wHighVersion;
    std::memcpy(&data_ptr->description, wsaData.szDescription, 0x100);
    std::memcpy(&data_ptr->system_status, wsaData.szSystemStatus, 0x80);
    data_ptr->max_sockets = wsaData.iMaxSockets;
    data_ptr->max_udpdg = wsaData.iMaxUdpDg;

    // Some games (5841099F) want this value round-tripped - they'll compare if
    // it changes and bugcheck if it does.
    uint32_t vendor_ptr = memory::load_and_swap<uint32_t>(data_out + 0x190);
    memory::store_and_swap<uint32_t>(data_out + 0x190, vendor_ptr);
  }
#else
  int ret = 0;
  if (data_ptr) {
    // Guess these values!
    data_ptr->version = version;
    data_ptr->description[0] = '\0';
    data_ptr->system_status[0] = '\0';
    data_ptr->max_sockets = 100;
    data_ptr->max_udpdg = 1024;
  }
#endif

  // DEBUG
  /*
  auto xam = REX_KERNEL_STATE()->GetKernelModule<XamModule>("xam.xex");
  if (!xam->xnet()) {
    auto xnet = new XNet(REX_KERNEL_STATE());
    xnet->Initialize();

    xam->set_xnet(xnet);
  }
  */

  return ret;
}

// The Ex variants take one extra trailing argument (a version request); shortcut: ignored, behaves as the plain call.
u32 NetDll_WSAStartupEx_entry(u32 caller, u16 version, ppc_ptr_t<X_WSADATA> data_ptr, u32 /*requested*/) {
  return NetDll_WSAStartup_entry(caller, version, data_ptr);
}

u32 NetDll_WSACleanup_entry(u32 caller) {
  // This does nothing. Xenia needs WSA running.
  return 0;
}

u32 NetDll_WSAGetLastError_entry() {
  return XThread::GetLastError();
}

namespace {
uint32_t SocketFailure(uint32_t error) {
  XThread::SetLastError(error);
  return ~0u;
}

// Cap lengths to the signed count accepted by the native socket APIs.
bool BufferSize(ppc_ptr_t<XWSABUF> buffers, uint32_t count, uint32_t* size) {
  if (!buffers || !count || count > 1024) return false;
  uint64_t total = 0;
  for (uint32_t i = 0; i < count; ++i) {
    if (buffers[i].len && !buffers[i].buf_ptr) return false;
    total += buffers[i].len;
    if (total > INT_MAX) return false;
  }
  *size = uint32_t(total);
  return true;
}

void CompleteSocket(ppc_ptr_t<XWSAOVERLAPPED> overlapped,
                    const object_ref<XEvent>& event, uint32_t error, uint32_t bytes) {
  if (!overlapped) return;
  overlapped->internal_high = bytes;
  std::atomic_ref(overlapped->internal).store(rex::be<uint32_t>(error), std::memory_order_release);
  if (event) event->Set(0, false);
}

struct SocketBuffer {
  uint8_t* data;
  uint32_t size;
};

u32 ReceiveBuffers(u32 socket_handle, ppc_ptr_t<XWSABUF> buffers, u32 count,
                   mapped_u32 bytes, mapped_u32 flags,
                   ppc_ptr_t<XSOCKADDR_IN> from, mapped_u32 fromlen,
                   ppc_ptr_t<XWSAOVERLAPPED> overlapped, mapped_void callback,
                   bool datagram) {
  auto socket = REX_KERNEL_OBJECTS()->LookupObject<XSocket>(socket_handle);
  if (!socket) return SocketFailure(10038);
  uint32_t size;
  if (!BufferSize(buffers, count, &size) || !flags || (!bytes && !overlapped) ||
      (from && (!fromlen || *fromlen < sizeof(XSOCKADDR_IN)))) return SocketFailure(10014);
  // Alertable completion needs four guest arguments; the existing APC adapter has three.
  if (callback) return SocketFailure(10045);  // WSAEOPNOTSUPP
  if (overlapped && socket->ReceivePending()) return SocketFailure(10035);
  datagram = datagram || socket->is_datagram();
  const uint32_t input_flags = *flags;
  if (input_flags & ~3u) return SocketFailure(10045);  // OOB / PEEK only
  int native_flags = (input_flags & 1 ? MSG_OOB : 0) | (input_flags & 2 ? MSG_PEEK : 0);
#if defined(MSG_DONTWAIT)
  if (overlapped) native_flags |= MSG_DONTWAIT;
#else
  // A cancellable, per-call nonblocking receive is not available on this backend yet.
  if (overlapped) return SocketFailure(10045);
#endif
  // Copy descriptors now: the caller may reuse its WSABUF array after posting.
  std::vector<SocketBuffer> destinations;
  auto memory = REX_KERNEL_MEMORY();
  for (uint32_t i = 0; i < count; ++i)
    destinations.push_back({memory->TranslateVirtual(buffers[i].buf_ptr), buffers[i].len});
  auto event = overlapped ? REX_KERNEL_OBJECTS()->LookupObject<XEvent>(overlapped->event_handle)
                          : object_ref<XEvent>{};
  // One host receive preserves datagram boundaries across all guest buffers.
  auto transfer = [socket_ptr = socket.get(), destinations = std::move(destinations), size,
                   native_flags, from, fromlen, overlapped, event, datagram]
                  (bool cancelled, uint32_t* transferred, uint32_t* error) {
    *transferred = 0;
    if (cancelled) {
      *error = 995;  // WSA_OPERATION_ABORTED
      CompleteSocket(overlapped, event, *error, 0);
      return true;
    }
    std::vector<uint8_t> storage(datagram ? std::max(size, 65536u) : size);
    N_XSOCKADDR_IN address{};
    uint32_t length = sizeof(address);
    const int result = datagram
        ? socket_ptr->RecvFrom(storage.data(), uint32_t(storage.size()), native_flags, &address, &length)
        : socket_ptr->Recv(storage.data(), size, native_flags);
    if (result < 0) {
      *error = LastSocketErrorCode("WSARecv");
      return false;
    }
    *error = 0;
    *transferred = uint32_t(result);
    uint32_t offset = 0;
    for (const auto& buffer : destinations) {
      const uint32_t n = std::min(buffer.size, std::min(size, uint32_t(result)) - offset);
      if (n) std::memcpy(buffer.data, storage.data() + offset, n);
      offset += n;
    }
    if (from) {
      from->sin_family = address.sin_family;
      from->sin_port = address.sin_port;
      from->sin_addr = address.sin_addr;
      std::memset(from->x_sin_zero, 0, sizeof(from->x_sin_zero));
      *fromlen = sizeof(XSOCKADDR_IN);
    }
    if (uint32_t(result) > size) {
      *error = 10040;  // WSAEMSGSIZE: consume one datagram, retain only the prefix
      return false;
    }
    CompleteSocket(overlapped, event, 0, uint32_t(result));
    return true;
  };
  uint32_t transferred, error;
  if (transfer(false, &transferred, &error)) {
    if (bytes) *bytes = transferred;
    *flags = 0;
    return 0;
  }
  if (!overlapped || error != 10035) return SocketFailure(error);
  overlapped->internal_high = 0;
  std::atomic_ref(overlapped->internal).store(rex::be<uint32_t>(996), std::memory_order_release);  // WSA_IO_INCOMPLETE, queried by WSAGetOverlappedResult
  if (event) event->Reset();
  if (!socket->StartReceive([transfer = std::move(transfer), overlapped, event](bool cancel) {
        uint32_t n, error;
        if (transfer(cancel, &n, &error)) return true;
        if (error == 10035) return false;
        CompleteSocket(overlapped, event, error, 0);
        return true;
      })) return SocketFailure(10035);
  return SocketFailure(997);  // WSA_IO_PENDING
}
}  // namespace

u32 NetDll_WSARecvFrom_entry(u32 caller, u32 socket_handle, ppc_ptr_t<XWSABUF> buffers,
                             u32 count, mapped_u32 bytes, mapped_u32 flags,
                             ppc_ptr_t<XSOCKADDR_IN> from, mapped_u32 fromlen,
                             ppc_ptr_t<XWSAOVERLAPPED> overlapped, mapped_void callback) {
  return ReceiveBuffers(socket_handle, buffers, count, bytes, flags, from, fromlen,
                        overlapped, callback, true);
}

u32 NetDll_WSARecv_entry(u32 caller, u32 socket_handle, ppc_ptr_t<XWSABUF> buffers,
                         u32 count, mapped_u32 bytes, mapped_u32 flags,
                         ppc_ptr_t<XWSAOVERLAPPED> overlapped, mapped_void callback) {
  return ReceiveBuffers(socket_handle, buffers, count, bytes, flags, nullptr, nullptr,
                        overlapped, callback, false);
}

u32 NetDll_WSASendTo_entry(u32 caller, u32 socket_handle, ppc_ptr_t<XWSABUF> buffers,
                           u32 count, mapped_u32 bytes, u32 flags,
                           ppc_ptr_t<XSOCKADDR_IN> to, u32 tolen,
                           ppc_ptr_t<XWSAOVERLAPPED> overlapped, mapped_void callback) {
  auto socket = REX_KERNEL_OBJECTS()->LookupObject<XSocket>(socket_handle);
  if (!socket) return SocketFailure(10038);
  uint32_t size;
  if (!BufferSize(buffers, count, &size) || (!bytes && !overlapped) ||
      (to && tolen < sizeof(XSOCKADDR_IN))) return SocketFailure(10014);
  if (callback || (flags & ~5u)) return SocketFailure(10045);
  const int native_flags = (flags & 1 ? MSG_OOB : 0) | (flags & 4 ? MSG_DONTROUTE : 0);
  std::vector<uint8_t> storage(size);
  uint32_t offset = 0;
  for (uint32_t i = 0; i < count; ++i) {
    if (buffers[i].len)
      std::memcpy(storage.data() + offset,
                  REX_KERNEL_MEMORY()->TranslateVirtual(buffers[i].buf_ptr), buffers[i].len);
    offset += buffers[i].len;
  }
  int result;
  if (to) {
    N_XSOCKADDR_IN address(to);
    result = socket->SendTo(storage.data(), size, native_flags, &address, sizeof(address));
  } else {
    result = socket->Send(storage.data(), size, native_flags);
  }
  if (result < 0) {
    SetLastSocketError("WSASendTo");
    return ~0u;
  }
  if (bytes) *bytes = uint32_t(result);
  auto event = overlapped ? REX_KERNEL_OBJECTS()->LookupObject<XEvent>(overlapped->event_handle)
                          : object_ref<XEvent>{};
  CompleteSocket(overlapped, event, 0, uint32_t(result));
  return 0;
}

u32 NetDll_WSASend_entry(u32 caller, u32 socket_handle, ppc_ptr_t<XWSABUF> buffers,
                         u32 count, mapped_u32 bytes, u32 flags,
                         ppc_ptr_t<XWSAOVERLAPPED> overlapped, mapped_void callback) {
  return NetDll_WSASendTo_entry(caller, socket_handle, buffers, count, bytes, flags,
                               nullptr, 0, overlapped, callback);
}

u32 NetDll_WSAWaitForMultipleEvents_entry(u32 num_events, mapped_u32 events, u32 wait_all,
                                          u32 timeout, u32 alertable) {
  if (num_events > 64) {
    XThread::SetLastError(87);  // ERROR_INVALID_PARAMETER
    return ~0u;
  }

  // WSA takes milliseconds; the kernel wait takes 100 ns ticks, negative = relative.
  uint64_t timeout_wait = uint64_t(-int64_t(uint32_t(timeout)) * 10000);

  X_STATUS result = 0;
  do {
    result = xboxkrnl::xeNtWaitForMultipleObjectsEx(num_events, events, wait_all, 1, alertable,
                                                    timeout != -1 ? &timeout_wait : nullptr);
  } while (result == X_STATUS_ALERTED);

  if (XFAILED(result)) {
    uint32_t error = xboxkrnl::xeRtlNtStatusToDosError(result);
    XThread::SetLastError(error);
    return ~0u;
  }
  // WSA_WAIT_EVENT_0 + index, WSA_WAIT_TIMEOUT (0x102) and WSA_WAIT_IO_COMPLETION (0xC0) share the status values.
  return result;
}

u32 NetDll_WSACreateEvent_entry() {
  XEvent* ev = new XEvent(REX_KERNEL_STATE());
  ev->Initialize(true, false);
  return ev->handle();
}

u32 NetDll_WSACloseEvent_entry(u32 event_handle) {
  X_STATUS result = REX_KERNEL_OBJECTS()->ReleaseHandle(event_handle);
  if (XFAILED(result)) {
    uint32_t error = xboxkrnl::xeRtlNtStatusToDosError(result);
    XThread::SetLastError(error);
    return 0;
  }
  return 1;
}

u32 NetDll_WSAResetEvent_entry(u32 event_handle) {
  X_STATUS result = xboxkrnl::xeNtClearEvent(event_handle);
  if (XFAILED(result)) {
    uint32_t error = xboxkrnl::xeRtlNtStatusToDosError(result);
    XThread::SetLastError(error);
    return 0;
  }
  return 1;
}

u32 NetDll_WSASetEvent_entry(u32 event_handle) {
  X_STATUS result = xboxkrnl::xeNtSetEvent(event_handle, nullptr);
  if (XFAILED(result)) {
    uint32_t error = xboxkrnl::xeRtlNtStatusToDosError(result);
    XThread::SetLastError(error);
    return 0;
  }
  return 1;
}

struct XnAddrStatus {
  // Address acquisition is not yet complete
  static const uint32_t XNET_GET_XNADDR_PENDING = 0x00000000;
  // XNet is uninitialized or no debugger found
  static const uint32_t XNET_GET_XNADDR_NONE = 0x00000001;
  // Host has ethernet address (no IP address)
  static const uint32_t XNET_GET_XNADDR_ETHERNET = 0x00000002;
  // Host has statically assigned IP address
  static const uint32_t XNET_GET_XNADDR_STATIC = 0x00000004;
  // Host has DHCP assigned IP address
  static const uint32_t XNET_GET_XNADDR_DHCP = 0x00000008;
  // Host has PPPoE assigned IP address
  static const uint32_t XNET_GET_XNADDR_PPPOE = 0x00000010;
  // Host has one or more gateways configured
  static const uint32_t XNET_GET_XNADDR_GATEWAY = 0x00000020;
  // Host has one or more DNS servers configured
  static const uint32_t XNET_GET_XNADDR_DNS = 0x00000040;
  // Host is currently connected to online service
  static const uint32_t XNET_GET_XNADDR_ONLINE = 0x00000080;
  // Network configuration requires troubleshooting
  static const uint32_t XNET_GET_XNADDR_TROUBLESHOOT = 0x00008000;
};

u32 NetDll_XNetGetTitleXnAddr_entry(u32 caller, ppc_ptr_t<XNADDR> addr_ptr) {
  // On a LAN: the console's address, which system link peers find and connect to (MakeXnAddr: the same XNADDR on
  // every peer for the same address). Online play: the public address, which consoles on the internet reach and
  // which they derive from this console's datagrams in turn.
  uint32_t title_ip = 0;
  if (system_link::TitleAddress(&title_ip)) {
    static std::atomic<uint32_t> shown{0};
    if (shown.exchange(title_ip, std::memory_order_relaxed) != title_ip) {
      REXSYS_INFO("System link: this console's XNADDR carries {}.{}.{}.{} ({})", title_ip >> 24,
                  (title_ip >> 16) & 0xFF, (title_ip >> 8) & 0xFF, title_ip & 0xFF,
                  rex::system::online::PublicAddress() ? "online: the public address" : "the LAN address");
    }
    system_link::MakeOwnXnAddr(title_ip, reinterpret_cast<uint8_t*>(addr_ptr.host_address()));
    return XnAddrStatus::XNET_GET_XNADDR_ETHERNET | XnAddrStatus::XNET_GET_XNADDR_STATIC |
           XnAddrStatus::XNET_GET_XNADDR_GATEWAY | XnAddrStatus::XNET_GET_XNADDR_DNS;
  }
  // No network: a loopback address.
  addr_ptr->ina.s_addr = htonl(INADDR_LOOPBACK);
  addr_ptr->inaOnline.s_addr = 0;
  addr_ptr->wPortOnline = 0;

  // TODO(gibbed): A proper mac address.
  // RakNet's 360 version appears to depend on abEnet to create "random" 64-bit
  // numbers. A zero value will cause RakPeer::Startup to fail. This causes
  // 58411436 to crash on startup.
  // The 360-specific code is scrubbed from the RakNet repo, but there's still
  // traces of what it's doing which match the game code.
  // https://github.com/facebookarchive/RakNet/blob/master/Source/RakPeer.cpp#L382
  // https://github.com/facebookarchive/RakNet/blob/master/Source/RakPeer.cpp#L4527
  // https://github.com/facebookarchive/RakNet/blob/master/Source/RakPeer.cpp#L4467
  // "Mac address is a poor solution because you can't have multiple connections
  // from the same system"
  std::memset(addr_ptr->abEnet, 0xCC, 6);

  std::memset(addr_ptr->abOnline, 0, 20);

  return XnAddrStatus::XNET_GET_XNADDR_STATIC;
}

// XNetCreateKey(caller, XNKID* key_id, XNKEY* key): fills the 8-byte id and 16-byte key with random bytes.
u32 NetDll_XNetCreateKey_entry(u32 caller, mapped_void key_id, mapped_void key) {
  if (!key_id || !key) return 0x2726;  // WSAEINVAL
  NetDll_XNetRandom_entry(caller, key_id, 8);
  // XNKID type lives in ab[0]'s high bits; 0 = system link, matching xgi_app session ids.
  key_id.as<uint8_t*>()[0] = 0;
  NetDll_XNetRandom_entry(caller, key, 16);
  return 0;
}

u32 NetDll_XNetGetDebugXnAddr_entry(u32 caller, ppc_ptr_t<XNADDR> addr_ptr) {
  addr_ptr.Zero();

  // XNET_GET_XNADDR_NONE causes caller to gracefully return.
  return XnAddrStatus::XNET_GET_XNADDR_NONE;
}

u32 NetDll_XNetXnAddrToMachineId_entry(u32 caller, ppc_ptr_t<XNADDR> addr_ptr, mapped_u32 id_ptr) {
  // Tell the caller we're not signed in to live (non-zero ret)
  return 1;
}

void NetDll_XNetInAddrToString_entry(u32 caller, u32 in_addr, mapped_string string_out,
                                     u32 string_size) {
  // The IN_ADDR is the guest's big-endian dotted-quad value (a.b.c.d = 0xAABBCCDD).
  char text[16];
  std::snprintf(text, sizeof(text), "%u.%u.%u.%u", (in_addr >> 24) & 0xFF, (in_addr >> 16) & 0xFF,
                (in_addr >> 8) & 0xFF, in_addr & 0xFF);
  rex::string::copy_truncating(string_out, text, string_size);
}

// This converts a XNet address to an IN_ADDR. The IN_ADDR is used for
// subsequent socket calls (like a handle to a XNet address). System link: the peer's own LAN address (ina), which
// the title then sends to directly. 0 = done.
// Online play: this console's own XNADDR carries its public address, which it reaches at its LAN address.
u32 NetDll_XNetXnAddrToInAddr_entry(u32 caller, ppc_ptr_t<XNADDR> xn_addr, mapped_void xid,
                                    mapped_void in_addr) {
  if (!xn_addr || !in_addr) return 0x2726;  // WSAEINVAL
  // Online, an XNADDR tagged by another console (MakeOwnXnAddr) gives the address this console knows it by.
  const uint32_t ip = rex::system::online::PublicAddress()
                          ? system_link::XnAddrToTitleIp(reinterpret_cast<const uint8_t*>(xn_addr.host_address()))
                          : 0;
  uint8_t* out = reinterpret_cast<uint8_t*>(in_addr.host_address());
  if (ip) {
    for (int i = 0; i < 4; ++i) out[i] = uint8_t(ip >> (24 - 8 * i));
  } else {
    std::memcpy(out, &xn_addr->ina, 4);
  }
  const uint32_t public_ip = rex::system::online::PublicAddress();
  uint32_t lan_ip = 0;
  if (public_ip && ip == public_ip && system_link::LanAddress(&lan_ip)) {
    for (int i = 0; i < 4; ++i) out[i] = uint8_t(lan_ip >> (24 - 8 * i));
  }
  if (public_ip && REXCVAR_GET(net_online_trace)) {
    static std::atomic<int> logged{0};
    if (logged.fetch_add(1, std::memory_order_relaxed) < 40) {
      REXSYS_INFO("[online] XNetXnAddrToInAddr {}.{}.{}.{}{}", ip >> 24, (ip >> 16) & 0xFF, (ip >> 8) & 0xFF, ip & 0xFF,
                  ip == public_ip ? " (this console: its LAN address)" : "");
    }
  }
  return 0;
}

// Does the reverse of the above: the XNADDR of the console at that address (MakeXnAddr), this console's own for
// loopback, broadcast and its own address. The key id is left zero.
u32 NetDll_XNetInAddrToXnAddr_entry(u32 caller, u32 in_addr, ppc_ptr_t<XNADDR> xn_addr,
                                    mapped_void xid) {
  if (xid) std::memset(xid.host_address(), 0, 8);
  if (!xn_addr) return 0;
  uint32_t title_ip = 0;
  const bool lan = system_link::TitleAddress(&title_ip);
  uint32_t ip = in_addr;
  uint8_t* out = reinterpret_cast<uint8_t*>(xn_addr.host_address());
  if (ip == INADDR_LOOPBACK || ip == 0xFFFFFFFFu || ip == 0 || system_link::IsSelf(ip)) {
    ip = lan ? title_ip : INADDR_LOOPBACK;
    system_link::MakeOwnXnAddr(ip, out);
  } else {
    system_link::MakeTitleXnAddr(ip, out);
  }
  if (rex::system::online::PublicAddress() && REXCVAR_GET(net_online_trace)) {
    static std::atomic<int> logged{0};
    if (logged.fetch_add(1, std::memory_order_relaxed) < 40) {
      REXSYS_INFO("[online] XNetInAddrToXnAddr {}.{}.{}.{} -> XNADDR of {}.{}.{}.{}", in_addr >> 24,
                  (in_addr >> 16) & 0xFF, (in_addr >> 8) & 0xFF, in_addr & 0xFF, ip >> 24, (ip >> 16) & 0xFF,
                  (ip >> 8) & 0xFF, ip & 0xFF);
    }
  }
  return 0;
}

// https://www.google.com/patents/WO2008112448A1?cl=en
// Reserves a port for use by system link
static std::atomic<uint16_t> g_system_link_port{0x0C02};  // default 3074, network order as the guest passes it
u32 NetDll_XNetSetSystemLinkPort_entry(u32 caller, u32 port) {
  g_system_link_port = uint16_t(port);
  return 1;
}

// https://github.com/ILOVEPIE/Cxbx-Reloaded/blob/master/src/CxbxKrnl/EmuXOnline.h#L39
struct XEthernetStatus {
  static const uint32_t XNET_ETHERNET_LINK_ACTIVE = 0x01;
  static const uint32_t XNET_ETHERNET_LINK_100MBPS = 0x02;
  static const uint32_t XNET_ETHERNET_LINK_10MBPS = 0x04;
  static const uint32_t XNET_ETHERNET_LINK_FULL_DUPLEX = 0x08;
  static const uint32_t XNET_ETHERNET_LINK_HALF_DUPLEX = 0x10;
};

// Up whenever the console has a LAN address: the title's System Link menu checks it, and play stops without it.
u32 NetDll_XNetGetEthernetLinkStatus_entry(u32 caller) {
  if (!system_link::LanAddress(nullptr)) return 0;
  return XEthernetStatus::XNET_ETHERNET_LINK_ACTIVE | XEthernetStatus::XNET_ETHERNET_LINK_100MBPS |
         XEthernetStatus::XNET_ETHERNET_LINK_FULL_DUPLEX;
}

// System link peers talk over plain UDP, so there is no secure association to make: connecting succeeds at once,
// and every peer reads as connected (XNET_CONNECT_STATUS_CONNECTED). Keys need no registering.
u32 NetDll_XNetConnect_entry(u32 caller, u32 in_addr) {
  return 0;
}

u32 NetDll_XNetGetConnectStatus_entry(u32 caller, u32 in_addr) {
  return 2;
}

// Registered key ids (8 bytes each), tracked only so XNetReplaceKey can tell registered from unknown.
static std::mutex g_key_mutex;
static std::set<uint64_t> g_registered_keys;
static uint64_t KeyId(mapped_void id) { uint64_t v; std::memcpy(&v, id.host_address(), 8); return v; }

u32 NetDll_XNetRegisterKey_entry(u32 caller, mapped_void xnkid, mapped_void xnkey) {
  if (xnkid) { std::lock_guard l(g_key_mutex); g_registered_keys.insert(KeyId(xnkid)); }
  return 0;
}

u32 NetDll_XNetUnregisterKey_entry(u32 caller, mapped_void xnkid) {
  if (xnkid) { std::lock_guard l(g_key_mutex); g_registered_keys.erase(KeyId(xnkid)); }
  return 0;
}

// XNetReplaceKey(unregister_id, replace_id): swap a registered id for another; WSAEINVAL if not registered.
u32 NetDll_XNetReplaceKey_entry(u32 caller, mapped_void unreg, mapped_void repl) {
  if (!unreg || !repl) return 10022;
  std::lock_guard l(g_key_mutex);
  if (!g_registered_keys.erase(KeyId(unreg))) return 10022;
  g_registered_keys.insert(KeyId(repl));
  return 0;
}

// Offline: no XNet services. 10050 (WSAENETDOWN) with zeroed outputs.
u32 NetDll_XNetServerToInAddr_entry(u32 caller, u32 server, u32 service, mapped_u32 out) {
  if (out) *out = 0;
  return 10050;
}
u32 NetDll_XNetTsAddrToInAddr_entry(u32 caller, u32 ts, u32 service, mapped_void xnkid, mapped_u32 out) {
  if (out) *out = 0;
  return 10050;
}
// XNetInAddrToServer(ina, IN_ADDR* pina): the out is one 4-byte IN_ADDR, not an XNADDR.
u32 NetDll_XNetInAddrToServer_entry(u32 caller, u32 ina, mapped_u32 out) {
  if (out) *out = 0;
  return 10050;
}
u32 NetDll_XNetQosGetListenStats_entry(u32 caller, mapped_void xnkid, mapped_void stats) {
  if (stats) {
    uint32_t size;
    std::memcpy(&size, stats.host_address(), 4);
    size = rex::byte_swap(size);
    if (size >= 4 && size <= 0x100) std::memset(stats.host_address(), 0, size);
  }
  return 10050;
}

u32 NetDll_XNetUnregisterInAddr_entry(u32 caller, u32 in_addr) {
  return 0;
}

u32 NetDll_XNetDnsLookup_entry(u32 caller, mapped_string host, u32 event_handle, mapped_u32 pdns) {
  // TODO(gibbed): actually implement this
  if (pdns) {
    auto dns_guest = REX_KERNEL_MEMORY()->SystemHeapAlloc(sizeof(XNDNS));
    auto dns = REX_KERNEL_MEMORY()->TranslateVirtual<XNDNS*>(dns_guest);
    dns->status = 1;  // non-zero = error
    *pdns = dns_guest;
  }
  if (event_handle) {
    auto ev = REX_KERNEL_OBJECTS()->LookupObject<XEvent>(event_handle);
    assert_not_null(ev);
    ev->Set(0, false);
  }
  return 0;
}

u32 NetDll_XNetDnsRelease_entry(u32 caller, ppc_ptr_t<XNDNS> dns) {
  if (!dns) {
    return X_STATUS_INVALID_PARAMETER;
  }
  REX_KERNEL_MEMORY()->SystemHeapFree(dns.guest_address());
  return 0;
}

u32 NetDll_XNetQosServiceLookup_entry(u32 caller, u32 flags, u32 event_handle, mapped_u32 pqos) {
  // Set pqos as some games will try accessing it despite non-successful result
  if (pqos) {
    auto qos_guest = REX_KERNEL_MEMORY()->SystemHeapAlloc(sizeof(XNQOS));
    auto qos = REX_KERNEL_MEMORY()->TranslateVirtual<XNQOS*>(qos_guest);
    qos->count = qos->count_pending = 0;
    *pqos = qos_guest;
  }
  if (event_handle) {
    auto ev = REX_KERNEL_OBJECTS()->LookupObject<XEvent>(event_handle);
    assert_not_null(ev);
    ev->Set(0, false);
  }
  return 0;
}

u32 NetDll_XNetQosRelease_entry(u32 caller, ppc_ptr_t<XNQOS> qos) {
  if (!qos) {
    return X_STATUS_INVALID_PARAMETER;
  }
  REX_KERNEL_MEMORY()->SystemHeapFree(qos.guest_address());
  return 0;
}

u32 NetDll_XNetQosListen_entry(u32 caller, mapped_void id, mapped_void data, u32 data_size, u32 r7,
                               u32 flags) {
  // Succeed, as Xenia Canary Netplay does. Offline there is no
  // one to answer QoS probes for, and BO2's local lobby treats a failure here
  // as fatal ("Error starting QOS listen on server. party presence session").
  REXKRNL_DEBUG("XNetQosListen(data_size {}, bits_per_sec {}, flags {:08X})", data_size, r7, flags);
  return X_ERROR_SUCCESS;
}

u32 NetDll_inet_addr_entry(mapped_string addr_ptr) {
  if (!addr_ptr) {
    return -1;
  }

  uint32_t addr = inet_addr(addr_ptr);
  // https://docs.microsoft.com/en-us/windows/win32/api/winsock2/nf-winsock2-inet_addr#return-value
  // Based on console research it seems like x360 uses old version of inet_addr
  // In case of empty string it return 0 instead of -1
  if (addr == -1 && !addr_ptr.value().length()) {
    return 0;
  }

  return rex::byte_swap(addr);
}

u32 NetDll_socket_entry(u32 caller, u32 af, u32 type, u32 protocol) {
  XSocket* socket = new XSocket(REX_KERNEL_STATE());
  X_STATUS result =
      socket->Initialize(XSocket::AddressFamily((uint32_t)af), XSocket::Type((uint32_t)type),
                         XSocket::Protocol((uint32_t)protocol));

  if (XFAILED(result)) {
    socket->Release();

    uint32_t error = xboxkrnl::xeRtlNtStatusToDosError(result);
    XThread::SetLastError(error);
    return -1;
  }

  return socket->handle();
}

u32 NetDll_closesocket_entry(u32 caller, u32 socket_handle) {
  auto socket = REX_KERNEL_OBJECTS()->LookupObject<XSocket>(socket_handle);
  if (!socket) {
    // WSAENOTSOCK
    XThread::SetLastError(0x2736);
    return -1;
  }

  // TODO: Absolutely delete this object. It is no longer valid after calling
  // closesocket.
  socket->Close();
  socket->ReleaseHandle();
  return 0;
}

i32 NetDll_shutdown_entry(u32 caller, u32 socket_handle, i32 how) {
  auto socket = REX_KERNEL_OBJECTS()->LookupObject<XSocket>(socket_handle);
  if (!socket) {
    // WSAENOTSOCK
    XThread::SetLastError(0x2736);
    return -1;
  }

  auto ret = socket->Shutdown(how);
  if (ret == -1) {
    SetLastSocketError("shutdown");
  }
  return ret;
}

u32 NetDll_setsockopt_entry(u32 caller, u32 socket_handle, u32 level, u32 optname,
                            mapped_void optval_ptr, u32 optlen) {
  auto socket = REX_KERNEL_OBJECTS()->LookupObject<XSocket>(socket_handle);
  if (!socket) {
    // WSAENOTSOCK
    XThread::SetLastError(0x2736);
    return -1;
  }

  X_STATUS status = socket->SetOption(level, optname, optval_ptr, optlen);
  return XSUCCEEDED(status) ? 0 : -1;
}

u32 NetDll_getsockname_entry(u32 caller, u32 socket_handle, ppc_ptr_t<XSOCKADDR_IN> name_ptr,
                             mapped_u32 namelen_ptr) {
  auto socket = REX_KERNEL_OBJECTS()->LookupObject<XSocket>(socket_handle);
  if (!socket) {
    XThread::SetLastError(0x2736);  // WSAENOTSOCK
    return -1;
  }
  if (!name_ptr || !namelen_ptr || *namelen_ptr < sizeof(XSOCKADDR_IN)) {
    XThread::SetLastError(0x271E);  // WSAEFAULT
    return -1;
  }
  if (XFAILED(socket->GetName(name_ptr))) {
    XThread::SetLastError(0x2726);  // WSAEINVAL
    return -1;
  }
  *namelen_ptr = sizeof(XSOCKADDR_IN);
  return 0;
}

u32 NetDll_getpeername_entry(u32 caller, u32 socket_handle,
                            ppc_ptr_t<XSOCKADDR_IN> name, mapped_u32 length) {
  auto socket = REX_KERNEL_OBJECTS()->LookupObject<XSocket>(socket_handle);
  if (!socket) return SocketFailure(10038);
  if (!name || !length || *length < sizeof(XSOCKADDR_IN)) return SocketFailure(10014);
  if (XFAILED(socket->GetPeerName(name))) {
    SetLastSocketError("getpeername");
    return ~0u;
  }
  *length = sizeof(XSOCKADDR_IN);
  return 0;
}

u32 NetDll_WSACancelOverlappedIO_entry(u32 caller, u32 socket_handle) {
  auto socket = REX_KERNEL_OBJECTS()->LookupObject<XSocket>(socket_handle);
  if (!socket) {
    XThread::SetLastError(0x2736);  // WSAENOTSOCK
    return -1;
  }
  socket->CancelReceive();
  return 0;
}

u32 NetDll_WSAGetOverlappedResult_entry(u32 caller, u32 socket_handle,
                                        ppc_ptr_t<XWSAOVERLAPPED> overlapped,
                                        mapped_u32 bytes_transferred, u32 wait,
                                        mapped_u32 flags_ptr) {
  if (!overlapped) {
    XThread::SetLastError(0x2726);  // WSAEINVAL
    return 0;
  }
  if (!REX_KERNEL_OBJECTS()->LookupObject<XSocket>(socket_handle)) {
    XThread::SetLastError(10038);
    return 0;
  }
  if (wait && std::atomic_ref(overlapped->internal).load(std::memory_order_acquire).get() == 996) {
    auto event = REX_KERNEL_OBJECTS()->LookupObject<XEvent>(overlapped->event_handle);
    if (!event) {
      XThread::SetLastError(10022);  // waiting without an event is not supported yet
      return 0;
    }
    event->Wait(0, 0, 0, nullptr);
  }
  const uint32_t status = std::atomic_ref(overlapped->internal).load(std::memory_order_acquire);
  if (status == 996) {
    XThread::SetLastError(status);
    return 0;
  }
  if (bytes_transferred) *bytes_transferred = overlapped->internal_high;
  if (flags_ptr) *flags_ptr = 0;
  if (status) {
    XThread::SetLastError(status);
    return 0;
  }
  return 1;
}

u32 NetDll_getsockopt_entry(u32 caller, u32 socket_handle, u32 level, u32 optname,
                            mapped_void optval_ptr, mapped_u32 optlen_ptr) {
  auto socket = REX_KERNEL_OBJECTS()->LookupObject<XSocket>(socket_handle);
  if (!socket) {
    // WSAENOTSOCK
    XThread::SetLastError(0x2736);
    return -1;
  }

  uint32_t len = *optlen_ptr;
  X_STATUS status = socket->GetOption(level, optname, optval_ptr, &len);
  if (XFAILED(status)) {
    return -1;
  }
  *optlen_ptr = len;
  return 0;
}

u32 NetDll_ioctlsocket_entry(u32 caller, u32 socket_handle, u32 cmd, mapped_void arg_ptr) {
  auto socket = REX_KERNEL_OBJECTS()->LookupObject<XSocket>(socket_handle);
  if (!socket) {
    // WSAENOTSOCK
    XThread::SetLastError(0x2736);
    return -1;
  }

  X_STATUS status = socket->IOControl(cmd, arg_ptr);
  if (XFAILED(status)) {
    XThread::SetLastError(xboxkrnl::xeRtlNtStatusToDosError(status));
    return -1;
  }

  // TODO
  return 0;
}

u32 NetDll_bind_entry(u32 caller, u32 socket_handle, ppc_ptr_t<XSOCKADDR_IN> name, u32 namelen) {
  auto socket = REX_KERNEL_OBJECTS()->LookupObject<XSocket>(socket_handle);
  if (!socket) {
    // WSAENOTSOCK
    XThread::SetLastError(0x2736);
    return -1;
  }

  N_XSOCKADDR_IN native_name(name);
  X_STATUS status = socket->Bind(&native_name, namelen);
  if (XFAILED(status)) {
    XThread::SetLastError(xboxkrnl::xeRtlNtStatusToDosError(status));
    return -1;
  }

  return 0;
}

u32 NetDll_connect_entry(u32 caller, u32 socket_handle, ppc_ptr_t<XSOCKADDR> name, u32 namelen) {
  auto socket = REX_KERNEL_OBJECTS()->LookupObject<XSocket>(socket_handle);
  if (!socket) {
    // WSAENOTSOCK
    XThread::SetLastError(0x2736);
    return -1;
  }

  N_XSOCKADDR native_name(name);
  X_STATUS status = socket->Connect(&native_name, namelen);
  if (XFAILED(status)) {
    XThread::SetLastError(xboxkrnl::xeRtlNtStatusToDosError(status));
    return -1;
  }

  return 0;
}

u32 NetDll_listen_entry(u32 caller, u32 socket_handle, i32 backlog) {
  auto socket = REX_KERNEL_OBJECTS()->LookupObject<XSocket>(socket_handle);
  if (!socket) {
    // WSAENOTSOCK
    XThread::SetLastError(0x2736);
    return -1;
  }

  X_STATUS status = socket->Listen(backlog);
  if (XFAILED(status)) {
    XThread::SetLastError(xboxkrnl::xeRtlNtStatusToDosError(status));
    return -1;
  }

  return 0;
}

u32 NetDll_accept_entry(u32 caller, u32 socket_handle, ppc_ptr_t<XSOCKADDR> addr_ptr,
                        mapped_u32 addrlen_ptr) {
  if (!addr_ptr) {
    // WSAEFAULT
    XThread::SetLastError(0x271E);
    return -1;
  }

  auto socket = REX_KERNEL_OBJECTS()->LookupObject<XSocket>(socket_handle);
  if (!socket) {
    // WSAENOTSOCK
    XThread::SetLastError(0x2736);
    return -1;
  }

  N_XSOCKADDR native_addr(addr_ptr);
  int native_len = *addrlen_ptr;
  auto new_socket = socket->Accept(&native_addr, &native_len);
  if (new_socket) {
    addr_ptr->address_family = native_addr.address_family;
    std::memcpy(addr_ptr->sa_data, native_addr.sa_data, *addrlen_ptr - 2);
    *addrlen_ptr = native_len;

    return new_socket->handle();
  } else {
    return -1;
  }
}

struct x_fd_set {
  rex::be<uint32_t> fd_count;
  rex::be<uint32_t> fd_array[64];
};

struct host_set {
  uint32_t count;
  object_ref<XSocket> sockets[64];

  void Load(const x_fd_set* guest_set) {
    assert_true(guest_set->fd_count < 64);
    this->count = guest_set->fd_count;
    for (uint32_t i = 0; i < this->count; ++i) {
      auto socket_handle = static_cast<X_HANDLE>(guest_set->fd_array[i]);
      if (socket_handle == -1) {
        this->count = i;
        break;
      }
      // Convert from Xenia -> native
      auto socket = REX_KERNEL_OBJECTS()->LookupObject<XSocket>(socket_handle);
      assert_not_null(socket);
      this->sockets[i] = socket;
    }
  }

  void Store(x_fd_set* guest_set) {
    guest_set->fd_count = 0;
    for (uint32_t i = 0; i < this->count; ++i) {
      auto socket = this->sockets[i];
      guest_set->fd_array[guest_set->fd_count++] = socket->handle();
    }
  }

  void Store(fd_set* native_set) {
    FD_ZERO(native_set);
    for (uint32_t i = 0; i < this->count; ++i) {
      FD_SET(this->sockets[i]->native_handle(), native_set);
    }
  }

  void UpdateFrom(fd_set* native_set) {
    uint32_t new_count = 0;
    for (uint32_t i = 0; i < this->count; ++i) {
      auto socket = this->sockets[i];
      if (FD_ISSET(socket->native_handle(), native_set)) {
        this->sockets[new_count++] = socket;
      }
    }
    this->count = new_count;
  }
};

i32 NetDll_select_entry(i32 caller, i32 nfds, ppc_ptr_t<x_fd_set> readfds,
                        ppc_ptr_t<x_fd_set> writefds, ppc_ptr_t<x_fd_set> exceptfds,
                        mapped_void timeout_ptr) {
  host_set host_readfds = {};
  fd_set native_readfds = {};
  if (readfds) {
    host_readfds.Load(readfds);
    host_readfds.Store(&native_readfds);
  }
  host_set host_writefds = {};
  fd_set native_writefds = {};
  if (writefds) {
    host_writefds.Load(writefds);
    host_writefds.Store(&native_writefds);
  }
  host_set host_exceptfds = {};
  fd_set native_exceptfds = {};
  if (exceptfds) {
    host_exceptfds.Load(exceptfds);
    host_exceptfds.Store(&native_exceptfds);
  }
  timeval* timeout_in = nullptr;
  timeval timeout;
  if (timeout_ptr) {
    timeout = {static_cast<int32_t>(timeout_ptr.as_array<int32_t>()[0]),
               static_cast<int32_t>(timeout_ptr.as_array<int32_t>()[1])};
    chrono::Clock::ScaleGuestDurationTimeval(reinterpret_cast<int32_t*>(&timeout.tv_sec),
                                             reinterpret_cast<int32_t*>(&timeout.tv_usec));
    timeout_in = &timeout;
  }
  int ret = select(nfds, readfds ? &native_readfds : nullptr, writefds ? &native_writefds : nullptr,
                   exceptfds ? &native_exceptfds : nullptr, timeout_in);
  if (readfds) {
    host_readfds.UpdateFrom(&native_readfds);
    host_readfds.Store(readfds);
  }
  if (writefds) {
    host_writefds.UpdateFrom(&native_writefds);
    host_writefds.Store(writefds);
  }
  if (exceptfds) {
    host_exceptfds.UpdateFrom(&native_exceptfds);
    host_exceptfds.Store(exceptfds);
  }

  // TODO(gibbed): modify ret to be what's actually copied to the guest fd_sets?
  return ret;
}

u32 NetDll_recv_entry(u32 caller, u32 socket_handle, mapped_void buf_ptr, u32 buf_len, u32 flags) {
  auto socket = REX_KERNEL_OBJECTS()->LookupObject<XSocket>(socket_handle);
  if (!socket) {
    // WSAENOTSOCK
    XThread::SetLastError(0x2736);
    return -1;
  }

  int ret = socket->Recv(buf_ptr, buf_len, flags);
  if (ret == -1) {
    SetLastSocketError("recv", true);
  }
  return ret;
}

u32 NetDll_recvfrom_entry(u32 caller, u32 socket_handle, mapped_void buf_ptr, u32 buf_len,
                          u32 flags, ppc_ptr_t<XSOCKADDR_IN> from_ptr, mapped_u32 fromlen_ptr) {
  auto socket = REX_KERNEL_OBJECTS()->LookupObject<XSocket>(socket_handle);
  if (!socket) {
    // WSAENOTSOCK
    XThread::SetLastError(0x2736);
    return -1;
  }

  N_XSOCKADDR_IN native_from;
  if (from_ptr) {
    native_from = *from_ptr;
  }
  uint32_t native_fromlen = fromlen_ptr ? fromlen_ptr.value() : 0;
  int ret =
      socket->RecvFrom(buf_ptr, buf_len, flags, &native_from, fromlen_ptr ? &native_fromlen : 0);

  if (from_ptr) {
    from_ptr->sin_family = native_from.sin_family;
    from_ptr->sin_port = native_from.sin_port;
    from_ptr->sin_addr = native_from.sin_addr;
    std::memset(from_ptr->x_sin_zero, 0, sizeof(from_ptr->x_sin_zero));
  }
  if (fromlen_ptr) {
    *fromlen_ptr = native_fromlen;
  }

  if (ret == -1) {
    SetLastSocketError("recvfrom", true);
  }

  return ret;
}

u32 NetDll_send_entry(u32 caller, u32 socket_handle, mapped_void buf_ptr, u32 buf_len, u32 flags) {
  auto socket = REX_KERNEL_OBJECTS()->LookupObject<XSocket>(socket_handle);
  if (!socket) {
    // WSAENOTSOCK
    XThread::SetLastError(0x2736);
    return -1;
  }

  int ret = socket->Send(buf_ptr, buf_len, flags);
  if (ret == -1) {
    SetLastSocketError("send");
  }
  return ret;
}

u32 NetDll_sendto_entry(u32 caller, u32 socket_handle, mapped_void buf_ptr, u32 buf_len, u32 flags,
                        ppc_ptr_t<XSOCKADDR_IN> to_ptr, u32 to_len) {
  auto socket = REX_KERNEL_OBJECTS()->LookupObject<XSocket>(socket_handle);
  if (!socket) {
    // WSAENOTSOCK
    XThread::SetLastError(0x2736);
    return -1;
  }

  N_XSOCKADDR_IN native_to(to_ptr);
  int ret = socket->SendTo(buf_ptr, buf_len, flags, &native_to, to_len);
  if (ret == -1) {
    SetLastSocketError("sendto");
  }
  return ret;
}

u32 NetDll___WSAFDIsSet_entry(u32 socket_handle, ppc_ptr_t<x_fd_set> fd_set) {
  const uint8_t max_fd_count = std::min((uint32_t)fd_set->fd_count, uint32_t(64));
  for (uint8_t i = 0; i < max_fd_count; i++) {
    if (fd_set->fd_array[i] == socket_handle) {
      return 1;
    }
  }
  return 0;
}

void NetDll_WSASetLastError_entry(u32 error_code) {
  XThread::SetLastError(error_code);
}

}  // namespace xam
}  // namespace kernel
}  // namespace rex

REX_EXPORT(__imp__NetDll_XNetStartup, rex::kernel::xam::NetDll_XNetStartup_entry)
REX_EXPORT(__imp__NetDll_XNetCleanup, rex::kernel::xam::NetDll_XNetCleanup_entry)
REX_EXPORT(__imp__NetDll_XNetGetOpt, rex::kernel::xam::NetDll_XNetGetOpt_entry)
REX_EXPORT(__imp__NetDll_XNetRandom, rex::kernel::xam::NetDll_XNetRandom_entry)
REX_EXPORT(__imp__NetDll_WSAStartup, rex::kernel::xam::NetDll_WSAStartup_entry)
REX_EXPORT(__imp__NetDll_WSACleanup, rex::kernel::xam::NetDll_WSACleanup_entry)
REX_EXPORT(__imp__NetDll_WSAGetLastError, rex::kernel::xam::NetDll_WSAGetLastError_entry)
REX_EXPORT(__imp__NetDll_WSARecvFrom, rex::kernel::xam::NetDll_WSARecvFrom_entry)
REX_EXPORT(__imp__NetDll_WSASendTo, rex::kernel::xam::NetDll_WSASendTo_entry)
REX_EXPORT(__imp__NetDll_WSAWaitForMultipleEvents,
           rex::kernel::xam::NetDll_WSAWaitForMultipleEvents_entry)
REX_EXPORT(__imp__NetDll_WSACreateEvent, rex::kernel::xam::NetDll_WSACreateEvent_entry)
REX_EXPORT(__imp__NetDll_WSACloseEvent, rex::kernel::xam::NetDll_WSACloseEvent_entry)
REX_EXPORT(__imp__NetDll_WSAResetEvent, rex::kernel::xam::NetDll_WSAResetEvent_entry)
REX_EXPORT(__imp__NetDll_WSASetEvent, rex::kernel::xam::NetDll_WSASetEvent_entry)
REX_EXPORT(__imp__NetDll_XNetGetTitleXnAddr, rex::kernel::xam::NetDll_XNetGetTitleXnAddr_entry)
REX_EXPORT(__imp__NetDll_XNetGetDebugXnAddr, rex::kernel::xam::NetDll_XNetGetDebugXnAddr_entry)
REX_EXPORT(__imp__NetDll_XNetXnAddrToMachineId,
           rex::kernel::xam::NetDll_XNetXnAddrToMachineId_entry)
REX_EXPORT(__imp__NetDll_XNetInAddrToString, rex::kernel::xam::NetDll_XNetInAddrToString_entry)
REX_EXPORT(__imp__NetDll_XNetXnAddrToInAddr, rex::kernel::xam::NetDll_XNetXnAddrToInAddr_entry)
REX_EXPORT(__imp__NetDll_XNetInAddrToXnAddr, rex::kernel::xam::NetDll_XNetInAddrToXnAddr_entry)
REX_EXPORT(__imp__NetDll_XNetSetSystemLinkPort,
           rex::kernel::xam::NetDll_XNetSetSystemLinkPort_entry)
REX_EXPORT(__imp__NetDll_XNetGetEthernetLinkStatus,
           rex::kernel::xam::NetDll_XNetGetEthernetLinkStatus_entry)
REX_EXPORT(__imp__NetDll_XNetDnsLookup, rex::kernel::xam::NetDll_XNetDnsLookup_entry)
REX_EXPORT(__imp__NetDll_XNetDnsRelease, rex::kernel::xam::NetDll_XNetDnsRelease_entry)
REX_EXPORT(__imp__NetDll_XNetQosServiceLookup, rex::kernel::xam::NetDll_XNetQosServiceLookup_entry)
REX_EXPORT(__imp__NetDll_XNetQosRelease, rex::kernel::xam::NetDll_XNetQosRelease_entry)
REX_EXPORT(__imp__NetDll_XNetQosListen, rex::kernel::xam::NetDll_XNetQosListen_entry)
REX_EXPORT(__imp__NetDll_inet_addr, rex::kernel::xam::NetDll_inet_addr_entry)
REX_EXPORT(__imp__NetDll_socket, rex::kernel::xam::NetDll_socket_entry)
REX_EXPORT(__imp__NetDll_closesocket, rex::kernel::xam::NetDll_closesocket_entry)
REX_EXPORT(__imp__NetDll_shutdown, rex::kernel::xam::NetDll_shutdown_entry)
REX_EXPORT(__imp__NetDll_setsockopt, rex::kernel::xam::NetDll_setsockopt_entry)
REX_EXPORT(__imp__NetDll_getsockname, rex::kernel::xam::NetDll_getsockname_entry)
REX_EXPORT(__imp__NetDll_WSACancelOverlappedIO, rex::kernel::xam::NetDll_WSACancelOverlappedIO_entry)
REX_EXPORT(__imp__NetDll_WSAGetOverlappedResult, rex::kernel::xam::NetDll_WSAGetOverlappedResult_entry)
REX_EXPORT(__imp__NetDll_getsockopt, rex::kernel::xam::NetDll_getsockopt_entry)
REX_EXPORT(__imp__NetDll_ioctlsocket, rex::kernel::xam::NetDll_ioctlsocket_entry)
REX_EXPORT(__imp__NetDll_bind, rex::kernel::xam::NetDll_bind_entry)
REX_EXPORT(__imp__NetDll_connect, rex::kernel::xam::NetDll_connect_entry)
REX_EXPORT(__imp__NetDll_listen, rex::kernel::xam::NetDll_listen_entry)
REX_EXPORT(__imp__NetDll_accept, rex::kernel::xam::NetDll_accept_entry)
REX_EXPORT(__imp__NetDll_select, rex::kernel::xam::NetDll_select_entry)
REX_EXPORT(__imp__NetDll_recv, rex::kernel::xam::NetDll_recv_entry)
REX_EXPORT(__imp__NetDll_recvfrom, rex::kernel::xam::NetDll_recvfrom_entry)
REX_EXPORT(__imp__NetDll_send, rex::kernel::xam::NetDll_send_entry)
REX_EXPORT(__imp__NetDll_sendto, rex::kernel::xam::NetDll_sendto_entry)
REX_EXPORT(__imp__NetDll___WSAFDIsSet, rex::kernel::xam::NetDll___WSAFDIsSet_entry)
REX_EXPORT(__imp__NetDll_WSASetLastError, rex::kernel::xam::NetDll_WSASetLastError_entry)

REX_EXPORT_STUB_RETURN(__imp__NetDll_UpnpActionCalculateWorkBufferSize, 0xffffffff);
REX_EXPORT_STUB_RETURN(__imp__NetDll_UpnpActionCreate, 0xffffffff);
REX_EXPORT_STUB_RETURN(__imp__NetDll_UpnpActionGetResults, 0xffffffff);
REX_EXPORT_STUB_RETURN(__imp__NetDll_UpnpCleanup, 0x0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_UpnpCloseHandle, 0x0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_UpnpDescribeCreate, 0xffffffff);
REX_EXPORT_STUB_RETURN(__imp__NetDll_UpnpDescribeGetResults, 0xffffffff);
REX_EXPORT_STUB_RETURN(__imp__NetDll_UpnpDoWork, 0xffffffff);
REX_EXPORT_STUB_RETURN(__imp__NetDll_UpnpEventCreate, 0xffffffff);
REX_EXPORT_STUB_RETURN(__imp__NetDll_UpnpEventGetCurrentState, 0xffffffff);
REX_EXPORT_STUB_RETURN(__imp__NetDll_UpnpEventUnsubscribe, 0xffffffff);
REX_EXPORT_STUB_RETURN(__imp__NetDll_UpnpSearchCreate, 0xffffffff);
REX_EXPORT_STUB_RETURN(__imp__NetDll_UpnpSearchGetDevices, 0xffffffff);
REX_EXPORT_STUB_RETURN(__imp__NetDll_UpnpStartup, 0x0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_WSAEventSelect, 0xFFFFFFFF);
REX_EXPORT(__imp__NetDll_WSARecv, rex::kernel::xam::NetDll_WSARecv_entry)
REX_EXPORT(__imp__NetDll_WSASend, rex::kernel::xam::NetDll_WSASend_entry)
REX_EXPORT(__imp__NetDll_WSAStartupEx, rex::kernel::xam::NetDll_WSAStartupEx_entry)
REX_EXPORT_STUB_RETURN(__imp__NetDll_XHttpCloseHandle, 0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XHttpDoWork, 0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XHttpGetPerfCounters, 0x0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XHttpOpenRequestUsingMemory, 0x0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XHttpQueryAuthSchemes, 0x0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XHttpQueryOption, 0x0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XHttpResetPerfCounters, 0x0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XHttpSetCredentials, 0x0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XHttpSetOption, 1);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XHttpSetStatusCallback, 0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XHttpShutdown, 0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XHttpStartup, 1);
REX_EXPORT(__imp__NetDll_XNetConnect, rex::kernel::xam::NetDll_XNetConnect_entry)
REX_EXPORT(__imp__NetDll_XNetCreateKey, rex::kernel::xam::NetDll_XNetCreateKey_entry)
REX_EXPORT_STUB_RETURN(__imp__NetDll_XNetDnsReverseLookup, 0x2af9);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XNetDnsReverseRelease, 0x0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XNetGetBroadcastVersionStatus, 0);
REX_EXPORT(__imp__NetDll_XNetGetConnectStatus, rex::kernel::xam::NetDll_XNetGetConnectStatus_entry)
REX_EXPORT(__imp__NetDll_XNetInAddrToServer, rex::kernel::xam::NetDll_XNetInAddrToServer_entry)
REX_EXPORT(__imp__NetDll_XNetQosGetListenStats, rex::kernel::xam::NetDll_XNetQosGetListenStats_entry)
// XNetQosLookup(caller, cxna, apxna, apxnkid, apxnkey, cina, aina, adwServiceId, cProbes, dwBitsPerSec, dwFlags,
// hEvent, ppxnqos): 13 arguments, the last five on the stack. Every target answers at once as contacted, 1 ms away and
// fast, with no listen data: System Link peers are on the LAN or another copy on this Mac. A stub left *ppxnqos unset
// and never signalled the event, so Gears' joiner sat on Loading after picking the host's match.
REX_HOOK_RAW(__imp__NetDll_XNetQosLookup) {
  rex::system::format::StackArgList args(ctx, base, 1);
  const uint32_t cxna = args.get32();
  for (int i = 0; i < 3; ++i) args.get32();  // apxna, apxnkid, apxnkey
  const uint32_t cina = args.get32();
  for (int i = 0; i < 2; ++i) args.get32();  // aina, adwServiceId
  const uint32_t probes = args.get32();
  args.get32();  // dwBitsPerSec
  args.get32();  // dwFlags
  const uint32_t event_handle = args.get32();
  const uint32_t ppxnqos = args.get32();
  using rex::kernel::xam::XNQOS;
  using rex::kernel::xam::XNQOSINFO;
  const uint32_t n = std::min<uint32_t>(cxna + cina, 64);
  if (ppxnqos) {
    const uint32_t size = uint32_t(sizeof(XNQOS) + (n ? n - 1 : 0) * sizeof(XNQOSINFO));
    const uint32_t qos_guest = REX_KERNEL_MEMORY()->SystemHeapAlloc(size);
    auto* qos = REX_KERNEL_MEMORY()->TranslateVirtual<XNQOS*>(qos_guest);
    std::memset(qos, 0, size);
    qos->count = n;
    qos->count_pending = 0;
    for (uint32_t i = 0; i < n; ++i) {
      auto& info = qos->info[i];
      info.flags = 0x01 | 0x02;  // XNET_XNQOSINFO_COMPLETE | XNET_XNQOSINFO_TARGET_CONTACTED
      info.probes_xmit = info.probes_recv = uint16_t(probes ? probes : 1);
      info.rtt_min_in_msecs = info.rtt_med_in_msecs = 1;
      info.up_bits_per_sec = info.down_bits_per_sec = 100000000;
    }
    *REX_KERNEL_MEMORY()->TranslateVirtual<rex::be<uint32_t>*>(ppxnqos) = qos_guest;
  }
  if (event_handle) {
    if (auto ev = REX_KERNEL_OBJECTS()->LookupObject<rex::system::XEvent>(event_handle)) ev->Set(0, false);
  }
  if (REXCVAR_GET(net_system_link_trace)) {
    REXSYS_INFO("[system link] XNetQosLookup: {} XNADDR + {} address targets answered at once", cxna, cina);
  }
  ctx.r3.u64 = 0;
}
REX_EXPORT(__imp__NetDll_XNetRegisterKey, rex::kernel::xam::NetDll_XNetRegisterKey_entry)
REX_EXPORT(__imp__NetDll_XNetReplaceKey, rex::kernel::xam::NetDll_XNetReplaceKey_entry)
REX_EXPORT(__imp__NetDll_XNetServerToInAddr, rex::kernel::xam::NetDll_XNetServerToInAddr_entry)
REX_EXPORT_STUB_RETURN(__imp__NetDll_XNetSetOpt, 0);
REX_EXPORT(__imp__NetDll_XNetStartupEx, rex::kernel::xam::NetDll_XNetStartupEx_entry)
REX_EXPORT(__imp__NetDll_XNetTsAddrToInAddr, rex::kernel::xam::NetDll_XNetTsAddrToInAddr_entry)
REX_EXPORT(__imp__NetDll_XNetUnregisterInAddr, rex::kernel::xam::NetDll_XNetUnregisterInAddr_entry)
REX_EXPORT(__imp__NetDll_XNetUnregisterKey, rex::kernel::xam::NetDll_XNetUnregisterKey_entry)
REX_EXPORT_STUB_RETURN(__imp__NetDll_XmlDownloadContinue, 0x80004005);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XmlDownloadGetParseTime, 0x0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XmlDownloadGetReceivedDataSize, 0x0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XmlDownloadStart, 0x80004005);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XmlDownloadStop, 0x80004005);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XnpCapture, 0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XnpConfig, 0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XnpConfigUPnP, 0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XnpConfigUPnPPortAndExternalAddr, 0x0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XnpEthernetInterceptRecv, 0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XnpEthernetInterceptSetCallbacks, 0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XnpEthernetInterceptSetExtendedReceiveCallback, 0x0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XnpEthernetInterceptXmit, 0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XnpEthernetInterceptXmitAsIp, 0x0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XnpGetActiveSocketList, 0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XnpGetConfigStatus, 0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XnpGetKeyList, 0x0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XnpGetQosLookupList, 0x0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XnpGetSecAssocList, 0x0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XnpGetVlanXboxName, 0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XnpLoadConfigParams, 0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XnpLoadMachineAccount, 0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XnpLogonClearChallenge, 0x0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XnpLogonClearQEvent, 0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XnpLogonGetChallenge, 0x0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XnpLogonGetQFlags, 0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XnpLogonGetQVals, 0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XnpLogonGetStatus, 0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XnpLogonSetChallengeResponse, 0x0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XnpLogonSetPState, 0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XnpLogonSetQEvent, 0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XnpLogonSetQFlags, 0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XnpLogonSetQVals, 0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XnpNoteSystemTime, 0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XnpPersistTitleState, 0x0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XnpQosHistoryGetAggregateMeasurement, 0x0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XnpQosHistoryGetEntries, 0x0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XnpQosHistoryLoad, 0x0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XnpQosHistorySaveMeasurements, 0x0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XnpRegisterKeyForCallerType, 0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XnpReplaceKeyForCallerType, 0x0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XnpSaveConfigParams, 0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XnpSaveMachineAccount, 0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XnpSetVlanXboxName, 0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XnpToolIpProxyInject, 0x0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XnpToolSetCallbacks, 0x0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XnpUnregisterKeyForCallerType, 0);
REX_EXPORT_STUB_RETURN(__imp__NetDll_XnpUpdateConfigParams, 0x0);
REX_EXPORT(__imp__NetDll_getpeername, rex::kernel::xam::NetDll_getpeername_entry)

// XNetGetSystemLinkPort: report the default system-link port (3074, big-endian) when none was set.
// XNetGetXnAddrPlatform: platform 0 (retail console).
namespace rex::kernel::xam {
u32 NetDll_XNetGetSystemLinkPort_entry(u32 caller, mapped_u16 port) {
  if (port) *port = g_system_link_port.load();
  return 0;
}
u32 NetDll_XNetGetXnAddrPlatform_entry(u32 caller, u32 xnaddr, mapped_u32 platform) {
  if (platform) *platform = 0;
  return 0;
}
}  // namespace rex::kernel::xam
REX_EXPORT(__imp__NetDll_XNetGetSystemLinkPort, rex::kernel::xam::NetDll_XNetGetSystemLinkPort_entry)
REX_EXPORT(__imp__NetDll_XNetGetXnAddrPlatform, rex::kernel::xam::NetDll_XNetGetXnAddrPlatform_entry)

// ---- XHttp URL helpers (WinHttpCrackUrl / WinHttpCreateUrl behaviour, 32-bit guest URL_COMPONENTS) ----
namespace rex::kernel::xam {
namespace {
constexpr uint32_t kHttpInvalidUrl = 12005, kInsufficientBuffer = 122;
// URL_COMPONENTS field offsets: size, scheme(ptr,len), nScheme, host(ptr,len), port(u16), user, pass, path, extra.
constexpr uint32_t kOffScheme = 4, kOffNScheme = 12, kOffHost = 16, kOffPort = 24, kOffUser = 28,
                   kOffPass = 36, kOffPath = 44, kOffExtra = 52;

uint32_t RdU32(uint8_t* base, uint32_t off) {
  return rex::byte_swap(*reinterpret_cast<uint32_t*>(base + off));
}
void WrU32(uint8_t* base, uint32_t off, uint32_t v) {
  *reinterpret_cast<uint32_t*>(base + off) = rex::byte_swap(v);
}
template <typename C>
std::string ReadStr(uint32_t guest, uint32_t len) {
  std::string out;
  if (!guest) return out;
  auto* p = REX_KERNEL_MEMORY()->TranslateVirtual<C*>(guest);
  for (uint32_t i = 0; (len ? i < len : true); ++i) {
    C c = p[i];
    if constexpr (sizeof(C) == 2) c = rex::byte_swap(c);
    if (!len && !c) break;
    out.push_back(char(c));
  }
  return out;
}
// Fill one component per WinHttpCrackUrl: buffer given -> copy (NUL-terminated); no buffer but a
// non-zero length -> point into the source URL; neither -> untouched.
template <typename C>
bool CrackField(uint8_t* comps, uint32_t off, std::string_view url, UrlSpan sp, uint32_t url_guest) {
  uint32_t ptr = RdU32(comps, off), cap = RdU32(comps, off + 4);
  if (ptr) {
    if (cap < sp.len + 1) {
      WrU32(comps, off + 4, sp.len + 1);
      return false;
    }
    auto* d = REX_KERNEL_MEMORY()->TranslateVirtual<C*>(ptr);
    for (uint32_t i = 0; i < sp.len; ++i) {
      C c = C(uint8_t(url[sp.off + i]));
      if constexpr (sizeof(C) == 2) c = rex::byte_swap(c);
      d[i] = c;
    }
    d[sp.len] = 0;
    WrU32(comps, off + 4, sp.len);
  } else if (cap) {
    WrU32(comps, off, url_guest + sp.off * sizeof(C));
    WrU32(comps, off + 4, sp.len);
  }
  return true;
}
template <typename C>
u32 CrackImpl(u32 url_guest, u32 len, u32 comps_guest) {
  if (!url_guest || !comps_guest) {
    XThread::SetLastError(87);
    return 0;
  }
  std::string url = ReadStr<C>(url_guest, len);
  UrlParts p;
  if (!ParseUrl(url, p)) {
    XThread::SetLastError(kHttpInvalidUrl);
    return 0;
  }
  auto* c = REX_KERNEL_MEMORY()->TranslateVirtual<uint8_t*>(comps_guest);
  bool ok = CrackField<C>(c, kOffScheme, url, p.scheme, url_guest) &&
            CrackField<C>(c, kOffHost, url, p.host, url_guest) &&
            CrackField<C>(c, kOffUser, url, p.user, url_guest) &&
            CrackField<C>(c, kOffPass, url, p.pass, url_guest) &&
            CrackField<C>(c, kOffPath, url, p.path, url_guest) &&
            CrackField<C>(c, kOffExtra, url, p.extra, url_guest);
  if (!ok) {
    XThread::SetLastError(kInsufficientBuffer);
    return 0;
  }
  WrU32(c, kOffNScheme, p.scheme_id);
  *reinterpret_cast<uint16_t*>(c + kOffPort) = rex::byte_swap(p.port);
  return 1;
}
template <typename C>
u32 CreateImpl(u32 comps_guest, u32 out_guest, u32 len_guest) {
  if (!comps_guest || !len_guest) {
    XThread::SetLastError(87);
    return 0;
  }
  auto* c = REX_KERNEL_MEMORY()->TranslateVirtual<uint8_t*>(comps_guest);
  auto field = [&](uint32_t off) { return ReadStr<C>(RdU32(c, off), RdU32(c, off + 4)); };
  uint16_t port = rex::byte_swap(*reinterpret_cast<uint16_t*>(c + kOffPort));
  std::string url = BuildUrl(RdU32(c, kOffNScheme), field(kOffScheme), field(kOffHost), port,
                             field(kOffUser), field(kOffPass), field(kOffPath), field(kOffExtra));
  auto* plen = REX_KERNEL_MEMORY()->TranslateVirtual<uint32_t*>(len_guest);
  uint32_t cap = rex::byte_swap(*plen);
  if (!out_guest || cap < url.size() + 1) {
    *plen = rex::byte_swap(uint32_t(url.size() + 1));
    XThread::SetLastError(kInsufficientBuffer);
    return 0;
  }
  auto* d = REX_KERNEL_MEMORY()->TranslateVirtual<C*>(out_guest);
  for (size_t i = 0; i < url.size(); ++i) {
    C ch = C(uint8_t(url[i]));
    if constexpr (sizeof(C) == 2) ch = rex::byte_swap(ch);
    d[i] = ch;
  }
  d[url.size()] = 0;
  *plen = rex::byte_swap(uint32_t(url.size()));
  return 1;
}
}  // namespace
u32 NetDll_XHttpCrackUrl_entry(u32 caller, u32 url, u32 len, u32 flags, u32 comps) {
  return CrackImpl<char>(url, len, comps);
}
u32 NetDll_XHttpCrackUrlW_entry(u32 caller, u32 url, u32 len, u32 flags, u32 comps) {
  return CrackImpl<char16_t>(url, len, comps);
}
u32 NetDll_XHttpCreateUrl_entry(u32 caller, u32 comps, u32 flags, u32 out, u32 len) {
  return CreateImpl<char>(comps, out, len);
}
u32 NetDll_XHttpCreateUrlW_entry(u32 caller, u32 comps, u32 flags, u32 out, u32 len) {
  return CreateImpl<char16_t>(comps, out, len);
}
}  // namespace rex::kernel::xam
REX_EXPORT(__imp__NetDll_XHttpCrackUrl, rex::kernel::xam::NetDll_XHttpCrackUrl_entry)
REX_EXPORT(__imp__NetDll_XHttpCrackUrlW, rex::kernel::xam::NetDll_XHttpCrackUrlW_entry)
REX_EXPORT(__imp__NetDll_XHttpCreateUrl, rex::kernel::xam::NetDll_XHttpCreateUrl_entry)
REX_EXPORT(__imp__NetDll_XHttpCreateUrlW, rex::kernel::xam::NetDll_XHttpCreateUrlW_entry)

// XHttp offline: there is no HTTP session layer (the games' servers are gone), so requests refuse cleanly with
// ERROR_WINHTTP_NAME_NOT_RESOLVED (12007) as the last error.
namespace rex::kernel::xam {
u32 XHttpRefuse() { XThread::SetLastError(12007); return 0; }
u32 NetDll_XHttpOpen_entry() { return XHttpRefuse(); }
u32 NetDll_XHttpConnect_entry() { return XHttpRefuse(); }
u32 NetDll_XHttpOpenRequest_entry() { return XHttpRefuse(); }
u32 NetDll_XHttpSendRequest_entry() { return XHttpRefuse(); }
u32 NetDll_XHttpReceiveResponse_entry() { return XHttpRefuse(); }
u32 NetDll_XHttpQueryHeaders_entry() { return XHttpRefuse(); }
u32 NetDll_XHttpReadData_entry() { return XHttpRefuse(); }
u32 NetDll_XHttpWriteData_entry() { return XHttpRefuse(); }
}  // namespace rex::kernel::xam
REX_EXPORT(__imp__NetDll_XHttpOpen, rex::kernel::xam::NetDll_XHttpOpen_entry)
REX_EXPORT(__imp__NetDll_XHttpConnect, rex::kernel::xam::NetDll_XHttpConnect_entry)
REX_EXPORT(__imp__NetDll_XHttpOpenRequest, rex::kernel::xam::NetDll_XHttpOpenRequest_entry)
REX_EXPORT(__imp__NetDll_XHttpSendRequest, rex::kernel::xam::NetDll_XHttpSendRequest_entry)
REX_EXPORT(__imp__NetDll_XHttpReceiveResponse, rex::kernel::xam::NetDll_XHttpReceiveResponse_entry)
REX_EXPORT(__imp__NetDll_XHttpQueryHeaders, rex::kernel::xam::NetDll_XHttpQueryHeaders_entry)
REX_EXPORT(__imp__NetDll_XHttpReadData, rex::kernel::xam::NetDll_XHttpReadData_entry)
REX_EXPORT(__imp__NetDll_XHttpWriteData, rex::kernel::xam::NetDll_XHttpWriteData_entry)
