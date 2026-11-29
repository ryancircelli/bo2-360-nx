// System Link mod menu tables (bo2zm_mod_hud_wire.h): a console that joined another's match asks the host for its
// players' mod menu tables (type 8, every 2 s) and the host sends each table (type 9) to the consoles that asked in the
// last 6 s, when it changes and every second while it holds entries. Zombies and Multiplayer alike. The datagrams go
// on a UDP port of the runtime's own next to the game's: BO2's 1002 moved by net_system_port_offset (31002 by default).
// The header (magic "BZCS", version 2) is the one the old System Link cheat sync used (tag rejected/bo2-nx-cheats),
// so builds with and without it still read each other's menu tables.
// Message header: magic (u32), version (u8), type (u8), count (u8), aux (u8), sequence (u32), then the body.
// The receiver checks the size, magic, version, type, counts, characters and every value's range before using any of
// it.

#include "bo2zm_mod_menu_sync.h"


#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include <fmt/format.h>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/system/kernel_state.h>
#include <rex/system/online_link.h>
#include <rex/system/xsocket.h>
#include "bo2zm_match.h"
#include "bo2zm_mod_hud_fit.h"
#include "bo2zm_mod_hud_wire.h"
#include "bo2zm_preset.h"

using Clock = std::chrono::steady_clock;

REXCVAR_DECLARE(bool, bo2zm_mod_hud_fit);
REXCVAR_DEFINE_BOOL(bo2zm_cheat_sync_trace, false, "BO2", "Log every mod menu sync datagram and state change");

namespace {

namespace link = rex::system::system_link;

constexpr uint32_t kMagic = 0x425A4353;  // "BZCS"
constexpr uint8_t kVersion = 2;
enum : uint8_t { kMenuAsk = 8, kMenus = 9 };
constexpr size_t kHeader = 12;
constexpr size_t kMaxDatagram = 1400;
constexpr uint16_t kGamePort = 1000;  // BO2's game socket (the server's and the client's)
constexpr uint16_t kSidePort = 1002;  // ours, moved like the game's (link::HostPort)
constexpr auto kPeerFresh = std::chrono::milliseconds(5000);  // a game peer heard from this recently is live
constexpr int kHostPollEvery = 4;
constexpr int kJoinPollEvery = 2;

bool Trace() { return REXCVAR_GET(bo2zm_cheat_sync_trace); }

std::string Ip(uint32_t ip) {
  return fmt::format("{}.{}.{}.{}", ip >> 24, (ip >> 16) & 0xFF, (ip >> 8) & 0xFF, ip & 0xFF);
}

void Put16(uint8_t* at, uint16_t v) {
  at[0] = uint8_t(v >> 8);
  at[1] = uint8_t(v);
}
void Put32(uint8_t* at, uint32_t v) {
  for (int i = 0; i < 4; ++i) at[i] = uint8_t(v >> (24 - 8 * i));
}
void Put64(uint8_t* at, uint64_t v) {
  for (int i = 0; i < 8; ++i) at[i] = uint8_t(v >> (56 - 8 * i));
}
uint16_t Get16(const uint8_t* at) { return uint16_t(at[0] << 8 | at[1]); }
uint32_t Get32(const uint8_t* at) {
  return uint32_t(at[0]) << 24 | uint32_t(at[1]) << 16 | uint32_t(at[2]) << 8 | at[3];
}
uint64_t Get64(const uint8_t* at) { return uint64_t(Get32(at)) << 32 | Get32(at + 4); }

// A message being built.
struct Message {
  std::array<uint8_t, kMaxDatagram> bytes{};
  size_t size = kHeader;
  Message(uint8_t type, uint8_t count, uint8_t aux, uint32_t sequence) {
    Put32(bytes.data(), kMagic);
    bytes[4] = kVersion;
    bytes[5] = type;
    bytes[6] = count;
    bytes[7] = aux;
    Put32(bytes.data() + 8, sequence);
  }
  bool Room(size_t more) const { return size + more <= bytes.size(); }
  void U8(uint8_t v) { bytes[size++] = v; }
  void U16(uint16_t v) { Put16(bytes.data() + size, v); size += 2; }
  void U32(uint32_t v) { Put32(bytes.data() + size, v); size += 4; }
  void U64(uint64_t v) { Put64(bytes.data() + size, v); size += 8; }
  void Text(std::string_view text) { std::memcpy(bytes.data() + size, text.data(), text.size()); size += text.size(); }
};
// The side socket, opened the first time it is needed and kept.
int64_t Socket() {
  static int64_t socket = -1;
  static bool tried = false;
  if (!tried) {
    tried = true;
    bool bound = false;
    const uint16_t port = link::HostPort(kSidePort);
    socket = link::OpenSideSocket(port, &bound);
    REXLOG_INFO("[mod menu sync] side socket on port {}: {}", port,
                socket < 0 ? "not available" : bound ? "open" : "open, sending only (the port is taken)");
  }
  return socket;
}

int Send(uint32_t ip, uint16_t port, const Message& message) {
  const int64_t socket = Socket();
  return socket < 0 ? -1 : link::SideSend(socket, ip, port, message.bytes.data(), uint32_t(message.size));
}

// A received datagram whose header is ours: its type, count, aux and sequence, the body after the header.
struct Received {
  uint8_t type = 0, count = 0, aux = 0;
  uint32_t sequence = 0;
  const uint8_t* body = nullptr;
  size_t body_size = 0;
  uint32_t ip = 0;
  uint16_t port = 0;
};

bool Receive(std::array<uint8_t, 2048>& buffer, Received& out) {
  const int64_t socket = Socket();
  if (socket < 0) return false;
  for (;;) {
    const int got = link::SideReceive(socket, buffer.data(), uint32_t(buffer.size()), &out.ip, &out.port);
    if (got < 0) return false;
    const size_t size = size_t(got);
    if (size < kHeader || Get32(buffer.data()) != kMagic) {
      if (Trace()) REXLOG_INFO("[mod menu sync] ignored a {}-byte datagram from {}:{} (not ours)", size, Ip(out.ip), out.port);
      continue;
    }
    if (buffer[4] != kVersion) {
      static int logged = 0;
      if (logged++ < 3) {
        REXLOG_WARN("[mod menu sync] {} sends version {} messages (this build reads {}); ignored", Ip(out.ip), buffer[4],
                    kVersion);
      }
      continue;
    }
    out.type = buffer[5];
    out.count = buffer[6];
    out.aux = buffer[7];
    out.sequence = Get32(buffer.data() + 8);
    out.body = buffer.data() + kHeader;
    out.body_size = size - kHeader;
    return true;
  }
}

// ---- Mod menus (bo2zm_mod_hud_wire.h), both sides; Zombies and Multiplayer ----

namespace wire = bo2zm::mod_hud_wire;
constexpr auto kMenuAskEvery = std::chrono::milliseconds(2000);
constexpr auto kMenuPeerFresh = std::chrono::milliseconds(6000);
constexpr auto kMenuEvery = std::chrono::milliseconds(1000);
constexpr size_t kMaxTables = 32;

// The host: the consoles that asked for the menus, and what each player's table was when last sent.
struct MenuPeer {
  uint32_t ip = 0;
  uint16_t port = 0;
  Clock::time_point heard{};
};
std::array<MenuPeer, 8> g_menu_peers;
struct MenuSent {
  bool used = false;
  uint16_t client = 0;
  uint32_t revision = 0;
  Clock::time_point at{};
  int empty_sends = 0;
};
std::array<MenuSent, kMaxTables> g_menu_sent;

void MenuAsked(const Received& in) {
  if (in.aux != wire::kFormat || in.body_size != 0) return;  // another format: that console cannot read these tables
  const auto now = Clock::now();
  MenuPeer* slot = nullptr;
  for (auto& peer : g_menu_peers) if (peer.ip == in.ip && peer.port == in.port) slot = &peer;
  if (!slot) {
    slot = &g_menu_peers[0];
    for (auto& peer : g_menu_peers) if (!peer.ip || peer.heard < slot->heard) slot = &peer;
    if (slot->ip) REXLOG_WARN("[mod menu sync] mod menus: too many consoles ask; {} is dropped", Ip(slot->ip));
    REXLOG_INFO("[mod menu sync] mod menus: {}:{} fits the host's menus; sending it the players' tables", Ip(in.ip),
                in.port);
    *slot = {in.ip, in.port, now};
  }
  slot->heard = now;
}

// Each player's table to every console that asked recently: when it changes, every second while it has entries, and
// an emptied one once more a second later.
void MenuPush() {
  const auto now = Clock::now();
  int peers = 0;
  for (auto& peer : g_menu_peers) {
    if (peer.ip && now - peer.heard > kMenuPeerFresh) {
      REXLOG_INFO("[mod menu sync] mod menus: {} stopped asking", Ip(peer.ip));
      peer = {};
    }
    peers += peer.ip != 0;
  }
  if (!peers) return;
  static std::array<wire::Table, kMaxTables> tables;  // 38 KB, off the stack; only the main frame comes here
  const size_t count = bo2zm::mod_hud_fit::HostTables(tables.data(), tables.size());
  for (size_t i = 0; i < count; ++i) {
    const auto& table = tables[i];
    MenuSent* sent = nullptr;
    for (auto& entry : g_menu_sent) if (entry.used && entry.client == table.client) sent = &entry;
    if (!sent) {
      for (auto& entry : g_menu_sent) if (!entry.used) { sent = &entry; break; }
      if (!sent) continue;
      *sent = {true, table.client, table.revision - 1, {}, 0};
    }
    const bool changed = sent->revision != table.revision;
    if (!changed && (now - sent->at < kMenuEvery || (!table.count && sent->empty_sends >= 2))) continue;
    Message message(kMenus, table.count, wire::kFormat, table.revision);
    if (!message.Room(wire::kBodyHeader + size_t(table.count) * wire::kEntryBytes)) continue;
    const size_t size = wire::Encode(table, message.bytes.data() + message.size);
    if (!size) continue;
    message.size += size;
    for (const auto& peer : g_menu_peers)
      if (peer.ip) Send(peer.ip, peer.port, message);
    sent->empty_sends = table.count ? 0 : changed ? 1 : sent->empty_sends + 1;
    sent->revision = table.revision;
    sent->at = now;
    if (Trace()) {
      REXLOG_INFO("[mod menu sync] mod menus: player {} table {} ({} elements) to {} console(s)", table.client,
                  table.revision, table.count, peers);
    }
  }
}

void MenuHostStop() {
  g_menu_peers = {};
  g_menu_sent = {};
}

// The console that joined: where its tables come from, and when it last asked.
uint32_t g_menu_host = 0;
Clock::time_point g_menu_asked{};
bool g_menu_joined = false;

// Where a joiner's ask goes: the live game peer (the host), a code-joined game's address, else the LAN's broadcast.
uint32_t Destination(bool broadcast, bool& sent_broadcast) {
  uint32_t to = 0;
  int64_t age = 0;
  if (broadcast || !(link::LastPeer(kGamePort, &to, &age) && age < kPeerFresh.count())) to = 0;
  if (!to) to = rex::system::online::Target();
  sent_broadcast = to == 0;
  if (!to) {
    uint32_t ip = 0, mask = 0;
    if (!link::LanAddress(&ip, &mask) || !mask) {
      REXLOG_WARN("[mod menu sync] no LAN address: nothing is sent");
      return 0;
    }
    to = ip | ~mask;
  }
  return to;
}

void MenuAsk() {
  if (!REXCVAR_GET(bo2zm_mod_hud_fit)) return;
  g_menu_joined = true;
  const auto now = Clock::now();
  if (g_menu_asked != Clock::time_point{} && now - g_menu_asked < kMenuAskEvery) return;
  g_menu_asked = now;
  bool broadcast = false;
  const uint32_t to = g_menu_host ? g_menu_host : Destination(false, broadcast);
  if (!to) return;
  Message message(kMenuAsk, 0, wire::kFormat, 0);
  const int sent = Send(to, link::HostPort(kSidePort), message);
  if (Trace() || sent < 0) {
    REXLOG_INFO("[mod menu sync] mod menus: asked {}{}{}", Ip(to), broadcast ? " (the LAN's broadcast)" : "",
                sent < 0 ? " -- the send failed" : "");
  }
}

void MenuReceived(const Received& in) {
  if (!REXCVAR_GET(bo2zm_mod_hud_fit)) return;
  wire::Table table;
  if (!wire::Decode(in.aux, in.count, in.sequence, in.body, in.body_size, table)) {
    static int logged = 0;
    if (logged++ < 3) {
      REXLOG_WARN("[mod menu sync] mod menus: ignored a table from {} (format {}, {} entries, {} bytes)", Ip(in.ip),
                  in.aux, in.count, in.body_size);
    }
    return;
  }
  if (g_menu_host != in.ip) {
    REXLOG_INFO("[mod menu sync] mod menus: tables from {}", Ip(in.ip));
    g_menu_host = in.ip;
  }
  bo2zm::mod_hud_fit::StoreJoinedTable(table);
}

void MenuLeave() {
  if (!g_menu_joined) return;
  g_menu_joined = false;
  g_menu_host = 0;
  g_menu_asked = {};
  bo2zm::mod_hud_fit::ResetJoinedTables();
}
// The host is the console whose server
// runs while another console talks to its game port; a console in a match without its own server joined it.
void MenusOnly(const uint8_t* base) {
  static int frames = 0;
  static bool polling = false;
  const bool hosting = bo2zm::match::LocalServer(base);
  const bool joined = !hosting && bo2zm::preset::ClientInGame();
  if (!joined) MenuLeave();
  if (hosting) {
    uint32_t peer = 0;
    int64_t age = 0;
    if (!(link::LastPeer(kGamePort, &peer, &age) && age < kPeerFresh.count())) {
      if (polling) {
        polling = false;
        MenuHostStop();
      }
      return;
    }
    if (++frames < kHostPollEvery) return;
    frames = 0;
    if (Socket() < 0) return;
    std::array<uint8_t, 2048> buffer{};
    Received in;
    if (!polling) {
      polling = true;  // whatever waited belongs to an earlier match
      while (Receive(buffer, in)) {}
      return;
    }
    while (Receive(buffer, in)) {
      if (in.type == kMenuAsk) MenuAsked(in);
    }
    MenuPush();
    return;
  }
  if (polling) {
    polling = false;
    MenuHostStop();
  }
  if (!joined || !REXCVAR_GET(bo2zm_mod_hud_fit)) return;
  if (++frames >= kJoinPollEvery) {
    frames = 0;
    std::array<uint8_t, 2048> buffer{};
    Received in;
    while (Receive(buffer, in)) {
      if (in.type == kMenus) MenuReceived(in);
    }
  }
  MenuAsk();
}

}  // namespace

void bo2zm::mod_menu_sync::EveryFrame(uint8_t* base) {
  if (base) MenusOnly(base);
}
