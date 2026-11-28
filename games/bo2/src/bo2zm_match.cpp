// See bo2zm_match.h. The addresses and layouts below were found for the old cheats (tag rejected/bo2-nx-cheats,
// bo2zm_cheats.cpp, which explains each one); this file keeps only what the match state and the test helpers use.

#include "bo2zm_match.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/system/xsocket.h>

#include "bo2zm_dvars.h"
#include "bo2zm_guest.h"
#include "bo2zm_mod_menu_sync.h"
#include "bo2zm_mode.h"
#include "bo2zm_preset.h"

REXCVAR_DEFINE_BOOL(bo2zm_test_god, false, "BO2", "Test helper: the primary local player takes no damage")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(bo2zm_test_all_god, false, "BO2", "Test helper: no local Zombies player takes damage")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(bo2zm_test_no_spawns, false, "BO2", "Test helper: no zombie spawns from start-up")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(bo2zm_first_visit_wait, false, "BO2",
                    "A map's first visit: while its graphics are prepared (FIRST VISIT - PREPARING GRAPHICS at the "
                    "top), a game this console runs for its own players only waits, its clock held almost still. "
                    "false (the default) = the game runs on and the graphics come in as they are ready");

namespace {

constexpr int kLocalPlayers = 4;
constexpr uint32_t kRadiusDamage = 0x823270B0;      // call only: radius damage
constexpr uint32_t kScriptGetString = 0x82543C28;   // call only: a script argument as text
constexpr uint32_t kClientFieldFind = 0x821A5BE0;   // call only: a client field by type and name
constexpr uint32_t kPlayerClientFields = 5;         // the player state's client field type
constexpr uint32_t kScriptFile = 0x8252EDC0;        // call only: a loaded script's header by name
constexpr uint32_t kScriptGetVariable = 0x82534430;  // call only
constexpr uint32_t kGEntities = 0x833D0640;
constexpr uint32_t kEntClient = 340;
constexpr uint32_t kPmPs = 0;
constexpr uint32_t kPsOrigin = 40;
constexpr uint32_t kPsVelocity = 52;
constexpr uint32_t kPsViewAngles = 504;
constexpr uint32_t kPsDeltaAngles = 152;
constexpr uint32_t kPsClientNum = 416;
constexpr uint32_t kModProjectileSplash = 6;
constexpr uint32_t kTlsClientFields = 6720;
constexpr uint32_t kServerClientFields = 0x8352C5F0;
constexpr const char* kZmScript = "maps/mp/zombies/_zm";
constexpr uint32_t kLevel = 0x83547A00;
constexpr int kSpawnableEntities = 1022;
constexpr uint32_t kLevelRoundsPlayed = 12176;
constexpr auto kRoundChangeTimeout = std::chrono::seconds(30);
constexpr auto kRoundCheckEvery = std::chrono::milliseconds(250);
constexpr uint32_t kScrVarPub = 0x840DF080;
constexpr uint32_t kScrLevelObject = 0x1C;
constexpr uint32_t kScrVarGlob = 0x840DEC80;
constexpr uint32_t kScrObjects = 0;
constexpr uint32_t kScrValues = 0x180;
constexpr uint32_t kScrFieldObjectTypes = 0x12;
constexpr uint8_t kScrInt = 7;
constexpr uint8_t kFixupFieldName = 1;
constexpr uint32_t kServerParentVariables = 24576;
constexpr auto kParentsReportEvery = std::chrono::seconds(60);
constexpr uint32_t kEntitySize = 796;
constexpr uint32_t kEntityCount = 1024;
constexpr uint32_t kEntActor = 344;
constexpr uint32_t kEntOrigin = 308;
constexpr uint32_t kEntHealth = 424;
constexpr float kKillDamage = 1000000.0f;
constexpr uint32_t kClientWeapon = 440;
constexpr uint32_t kCgArray = 0x82BBAE68;
constexpr uint32_t kCgSize = 0x87700;
constexpr uint32_t kCgViewOrigin = 0x4D8B8;
constexpr uint32_t kDvarCurrent = 0x18;
constexpr uint16_t kGamePortForPeers = 1000;

struct Vec3 {
  float x, y, z;
};

uint32_t Load32(const uint8_t* base, uint32_t address) {
  uint32_t v;
  std::memcpy(&v, base + address, 4);
  return __builtin_bswap32(v);
}
uint16_t Load16(const uint8_t* base, uint32_t address) {
  uint16_t v;
  std::memcpy(&v, base + address, 2);
  return __builtin_bswap16(v);
}
void Store32(uint8_t* base, uint32_t address, uint32_t value) {
  value = __builtin_bswap32(value);
  std::memcpy(base + address, &value, 4);
}
float LoadFloat(const uint8_t* base, uint32_t address) {
  const uint32_t bits = Load32(base, address);
  float v;
  std::memcpy(&v, &bits, 4);
  return v;
}
void StoreFloat(uint8_t* base, uint32_t address, float value) {
  uint32_t bits;
  std::memcpy(&bits, &value, 4);
  Store32(base, address, bits);
}
Vec3 LoadVec(const uint8_t* base, uint32_t address) {
  return {LoadFloat(base, address), LoadFloat(base, address + 4), LoadFloat(base, address + 8)};
}
void StoreVec(uint8_t* base, uint32_t address, const Vec3& v) {
  StoreFloat(base, address, v.x);
  StoreFloat(base, address + 4, v.y);
  StoreFloat(base, address + 8, v.z);
}
bool GuestRange(uint32_t pointer, uint32_t size) {
  return pointer >= 0x40000000u && uint64_t(pointer) + size <= 0x100000000ull;
}

// A local player in the match on this console's server, as the main frame last saw it.
struct Actor {
  int local = -1, controller = -1;
  uint32_t number = 0, entity = 0, client = 0, cg = 0;
  uint64_t epoch = 0;
  explicit operator bool() const { return local >= 0 && client != 0; }
  bool operator==(const Actor&) const = default;
};

std::mutex g_actors_mutex;
std::array<Actor, kLocalPlayers> g_actors;                   // g_actors_mutex
std::array<int, kLocalPlayers> g_controllers{-1, -1, -1, -1};  // g_actors_mutex
std::atomic<int> g_primary_local{0};
std::atomic<uint64_t> g_map_epoch{1};
std::atomic<bool> g_map_loading{false};
std::atomic<bool> g_in_match{false};
std::atomic<bool> g_stop_spawns{false};
std::atomic<int> g_round_shown{0};
std::atomic<int> g_parents_in_use{-1};

std::mutex g_script_mutex;
Actor g_kill_target;   // g_script_mutex
Actor g_round_target;  // g_script_mutex
int g_round_request = 0;  // g_script_mutex
std::atomic<bool> g_kill_zombies{false};
std::atomic<bool> g_round_waiting{false};
// Server thread only.
int g_pending_round = 0;
Actor g_pending_round_target;

Actor LocalActor(int local) {
  if (local < 0 || local >= kLocalPlayers) return {};
  std::lock_guard lock(g_actors_mutex);
  return g_actors[local];
}
Actor PrimaryActor() { return LocalActor(g_primary_local.load(std::memory_order_relaxed)); }

bool CurrentActor(const uint8_t* base, const Actor& actor) {
  if (!actor || actor.controller < 0 || actor.controller >= kLocalPlayers ||
      g_map_loading.load(std::memory_order_acquire) || actor.epoch != g_map_epoch.load(std::memory_order_acquire) ||
      actor != LocalActor(actor.local) || !GuestRange(actor.client, 22520) || !GuestRange(actor.cg, kCgSize))
    return false;
  return base[actor.entity + 251] && Load32(base, actor.entity + kEntClient) == actor.client &&
         Load32(base, actor.client + kPsClientNum) == actor.number;
}
uint32_t Client(const uint8_t* base) {
  const Actor actor = PrimaryActor();
  return CurrentActor(base, actor) ? actor.client : 0;
}

// sv_running and a client on the first player entity: this console's own server runs (not a joined System Link game).
bool LocalServerRunning(const uint8_t* base) {
  static std::optional<bo2zm::dvars::Dvar> running;
  if (!running) running = bo2zm::dvars::Find("sv_running");
  return (!running || base[running->pointer + kDvarCurrent] != 0) &&
         Load32(base, kGEntities + kEntClient) >= 0x82000000u;
}

// The four 20-byte local player manager records (controller, active bit) and each view's cg give the local players.
void UpdateActors(const uint8_t* base) {
  constexpr uint32_t manager = 0x837F6A28;
  constexpr uint32_t controller_used = 0x83E402C0;
  constexpr uint32_t runtime_active = 0x82C6FDC8;
  const bool server = LocalServerRunning(base);
  const uint64_t epoch = g_map_epoch.load(std::memory_order_acquire);
  const uint32_t count = Load32(base, 0x82C70F44);
  const uint32_t allocated = count <= kLocalPlayers ? count : 0;
  const uint32_t cg_array = Load32(base, kCgArray);
  std::array<Actor, kLocalPlayers> next{};
  std::array<int, kLocalPlayers> controllers{-1, -1, -1, -1};
  for (int local = 0; local < kLocalPlayers; ++local) {
    const uint32_t record = manager + uint32_t(local) * 20;
    const uint32_t controller = Load32(base, record + 8);
    if (Load32(base, record + 4) != uint32_t(local) || controller >= kLocalPlayers || !(Load32(base, record) & 1) ||
        !base[controller_used + controller * 172])
      continue;
    controllers[local] = int(controller);
    if (!server || g_map_loading.load(std::memory_order_acquire) || uint32_t(local) >= allocated ||
        !GuestRange(cg_array, allocated * kCgSize) || !(Load32(base, runtime_active + uint32_t(local) * 1112) & 1))
      continue;
    const uint32_t cg = cg_array + uint32_t(local) * kCgSize;
    const uint32_t number = Load32(base, cg);
    if (number >= kSpawnableEntities) continue;
    const uint32_t entity = kGEntities + number * kEntitySize;
    const uint32_t client = Load32(base, entity + kEntClient);
    if (!GuestRange(client, 22520) || !base[entity + 251] || Load32(base, client + kPsClientNum) != number) continue;
    next[local] = {local, int(controller), number, entity, client, cg, epoch};
  }
  const int primary = int32_t(Load32(base, 0x82976AC8));
  std::lock_guard lock(g_actors_mutex);
  if (epoch != g_map_epoch.load(std::memory_order_acquire) || g_map_loading.load(std::memory_order_acquire)) next = {};
  g_actors = next;
  g_controllers = controllers;
  g_primary_local.store(primary >= 0 && primary < kLocalPlayers && controllers[primary] >= 0 ? primary : -1,
                        std::memory_order_relaxed);
}

// The local actor a player state belongs to: the server's copy (client) or this console's prediction (cg + 0x480A8).
Actor ActorForPs(const uint8_t* base, uint32_t ps) {
  if (ps < 0x10000) return {};
  for (int local = 0; local < kLocalPlayers; ++local) {
    const Actor actor = LocalActor(local);
    if (actor && (ps == actor.client || ps == actor.cg + 0x480A8) &&
        Load32(base, ps + kPsClientNum) == actor.number && CurrentActor(base, actor))
      return actor;
  }
  return {};
}
Actor ActorForEntity(const uint8_t* base, uint32_t entity) {
  for (int local = 0; local < kLocalPlayers; ++local) {
    const Actor actor = LocalActor(local);
    if (actor && actor.entity == entity && CurrentActor(base, actor)) return actor;
  }
  return {};
}

// Points the thread's client field registry at the server's while game script code runs from here.
class ServerClientFields {
 public:
  ServerClientFields(const PPCContext& ctx, uint8_t* base) : base_(base) {
    const uint32_t block = Load32(base, ctx.r13.u32);
    if (block >= 0x10000) {
      slot_ = block + kTlsClientFields;
      before_ = Load32(base, slot_);
      Store32(base, slot_, kServerClientFields);
    }
  }
  ~ServerClientFields() {
    if (slot_) Store32(base_, slot_, before_);
  }
  ServerClientFields(const ServerClientFields&) = delete;
  ServerClientFields& operator=(const ServerClientFields&) = delete;

 private:
  uint8_t* base_;
  uint32_t slot_ = 0;
  uint32_t before_ = 0;
};

void RadiusDamage(PPCContext& ctx, uint8_t* base, const Vec3& at, uint32_t attacker, float damage, float radius,
                  uint32_t weapon) {
  const PPCContext saved = ctx;
  const uint32_t sp = (ctx.r1.u32 - 1024) & ~0xFu;
  const uint32_t origin = sp + 256;
  StoreVec(base, origin, at);
  Store32(base, sp + 80, 0);
  Store32(base, sp + 84, attacker);  // spared
  Store32(base, sp + 88, 0);
  Store32(base, sp + 92, kModProjectileSplash);
  Store32(base, sp + 96, 0);
  Store32(base, sp + 100, weapon);
  ctx.r1.u64 = sp;
  ctx.r3.u64 = origin;
  ctx.r4.u64 = attacker;
  ctx.r5.u64 = attacker;
  ctx.r10.u64 = 0;
  ctx.f1.f64 = damage;
  ctx.f2.f64 = damage;
  ctx.f3.f64 = radius;
  ctx.f4.f64 = 1.0;
  bo2zm::guest::Call<kRadiusDamage>(ctx, base);
  ctx = saved;
}

bool LiveZombie(const uint8_t* base, uint32_t entity) {
  return Load32(base, entity + kEntActor) != 0 && int32_t(Load32(base, entity + kEntHealth)) > 0;
}
int LiveZombies(const uint8_t* base) {
  int live = 0;
  for (uint32_t i = 1; i < kEntityCount; ++i) live += LiveZombie(base, kGEntities + i * kEntitySize);
  return live;
}
int KillAllZombies(PPCContext& ctx, uint8_t* base, const Actor& actor) {
  const uint32_t weapon = Load32(base, actor.client + kClientWeapon) & 0xFF;
  const ServerClientFields server(ctx, base);
  int killed = 0;
  for (uint32_t i = 1; i < kEntityCount; ++i) {
    const uint32_t entity = kGEntities + i * kEntitySize;
    if (!LiveZombie(base, entity)) continue;
    const Vec3 origin = LoadVec(base, entity + kEntOrigin);
    RadiusDamage(ctx, base, {origin.x, origin.y, origin.z + 30.0f}, actor.entity, kKillDamage, 40.0f,
                 weapon == 255 ? 0 : weapon);
    ++killed;
  }
  return killed;
}

void KillZombies(PPCContext& ctx, uint8_t* base) {
  if (!g_kill_zombies.load(std::memory_order_relaxed) || !g_kill_zombies.exchange(false)) [[likely]] return;
  Actor actor;
  {
    std::lock_guard lock(g_script_mutex);
    actor = g_kill_target;
  }
  if (!CurrentActor(base, actor)) {
    REXLOG_INFO("[match] kill all zombies: not in a match");
    return;
  }
  REXLOG_INFO("[match] kill all zombies: {} hit", KillAllZombies(ctx, base, actor));
}

// The id a script file links a field name to (0: not linked).
uint16_t LinkedFieldId(PPCContext& ctx, uint8_t* base, std::string_view file, std::string_view field) {
  const PPCContext saved = ctx;
  const uint32_t text = (ctx.r1.u32 - 1024) & ~0xFu;
  std::memcpy(base + text, file.data(), file.size());
  base[text + file.size()] = 0;
  ctx.r1.u64 = (text - 256) & ~0xFu;
  ctx.r3.u64 = 0;
  ctx.r4.u64 = text;
  ctx.r5.u64 = 1;
  ctx.r6.u64 = 1;
  bo2zm::guest::Call<kScriptFile>(ctx, base);
  const uint32_t header = ctx.r3.u32;
  ctx = saved;
  if (header < 0x40000000u) return 0;
  const uint32_t count = Load16(base, header + 0x32);
  uint32_t entry = header + Load32(base, header + 0x18);
  for (uint32_t i = 0; i < count && i < 0x4000; ++i) {
    const uint16_t string = Load16(base, entry);
    const uint8_t uses = base[entry + 2];
    const uint32_t name = header + string;
    if (base[entry + 3] == kFixupFieldName && uses > 0 &&
        std::memcmp(base + name, field.data(), field.size()) == 0 && base[name + field.size()] == 0) {
      const uint16_t id = Load16(base, header + Load32(base, entry + 4));
      return id != string ? id : 0;
    }
    entry += 4 + 4 * uint32_t(uses);
  }
  return 0;
}

// The value slot of level.<field> when it holds an int, or 0.
uint32_t LevelIntSlot(PPCContext& ctx, uint8_t* base, uint16_t field) {
  const uint32_t level = Load32(base, kScrVarPub + kScrLevelObject);
  const uint32_t objects = Load32(base, kScrVarGlob + kScrObjects);
  const uint32_t values = Load32(base, kScrVarGlob + kScrValues);
  if (field == 0 || level == 0 || objects < 0x40000000u || values < 0x40000000u ||
      (Load32(base, objects + level * 8 + 4) & 0x7F) > kScrFieldObjectTypes)
    return 0;
  const PPCContext saved = ctx;
  ctx.r1.u64 = (ctx.r1.u32 - 256) & ~0xFu;
  ctx.r3.u64 = 0;
  ctx.r4.u64 = level;
  ctx.r5.u64 = field;
  bo2zm::guest::Call<kScriptGetVariable>(ctx, base);
  const uint32_t variable = ctx.r3.u32 & 0xFFFF;
  ctx = saved;
  const uint32_t slot = values + variable * 16;
  return variable != 0 && base[slot + 6] == kScrInt ? slot : 0;
}

int ParentsInUse(const uint8_t* base) {
  const uint32_t table = Load32(base, kScrVarGlob + kScrObjects);
  if (table < 0x40000000u) return -1;
  uint32_t free = 0;
  for (uint32_t i = Load16(base, table + 2); i != 0 && free < kServerParentVariables;
       i = Load16(base, table + i * 8 + 2))
    ++free;
  return int(kServerParentVariables - free);
}

void ReportParents(const uint8_t* base) {
  using Clock = std::chrono::steady_clock;
  static Clock::time_point counted{};
  static Clock::time_point reported = Clock::now();
  static int peak = -1;
  const auto now = Clock::now();
  if (now - counted < std::chrono::seconds(1)) [[likely]] return;
  counted = now;
  const int in_use = ParentsInUse(base);
  g_parents_in_use.store(in_use, std::memory_order_relaxed);
  peak = std::max(peak, in_use);
  if (now - reported >= kParentsReportEvery) {
    reported = now;
    REXLOG_INFO("[match] script variables: {} of the server's {} parent variables in use, at most {} in the last "
                "minute", in_use, kServerParentVariables, peak);
    peak = -1;
  }
}

// GoToRound: kill every zombie, zombie_total 0 and round_number round - 1, so the game ends this round and starts
// `round`. Server thread. Also logs the game's round counter when it changes.
void KeepRoundRequest(PPCContext& ctx, uint8_t* base) {
  using Clock = std::chrono::steady_clock;
  static uint32_t shown_round = 0;
  static Clock::time_point checked_at{};
  static int waiting_for = 0;
  static int changing_to = 0;
  static Clock::time_point changed_at{};
  static uint64_t epoch = 0;
  if (epoch != g_map_epoch.load(std::memory_order_acquire)) {
    epoch = g_map_epoch.load(std::memory_order_relaxed);
    shown_round = 0;
    checked_at = changed_at = {};
    waiting_for = changing_to = 0;
  }
  if (g_round_waiting.exchange(false)) {
    std::lock_guard lock(g_script_mutex);
    g_pending_round = g_round_request;
    g_pending_round_target = g_round_target;
  }
  const uint32_t client = Client(base);
  const uint32_t counter = client ? Load32(base, kLevel + kLevelRoundsPlayed) : 0;
  g_round_shown.store(int(counter), std::memory_order_relaxed);
  if (counter != shown_round) {
    shown_round = counter;
    if (counter != 0) REXLOG_INFO("[match] the game is on round {}", counter);
  }
  if (changing_to != 0 && (!client || int(counter) == changing_to || Clock::now() - changed_at > kRoundChangeTimeout))
    changing_to = 0;
  if (g_pending_round != 0 && !CurrentActor(base, g_pending_round_target)) g_pending_round = 0;
  if (g_pending_round == 0) [[likely]] return;
  if (!client) {
    g_pending_round = waiting_for = 0;
    return;
  }
  const int round = g_pending_round;
  if (round == waiting_for && Clock::now() - checked_at < kRoundCheckEvery) return;
  checked_at = Clock::now();
  const auto wait = [&](const char* why) {
    if (waiting_for != round) {
      waiting_for = round;
      REXLOG_INFO("[match] round {}: {}", round, why);
    }
  };
  const auto drop = [&](const char* why) {
    REXLOG_INFO("[match] round {}: {}", round, why);
    g_pending_round = waiting_for = 0;
  };
  if (changing_to != 0) {
    if (round == changing_to) drop("already on its way");
    else wait("waiting for the round change under way");
    return;
  }
  const uint16_t round_field = LinkedFieldId(ctx, base, kZmScript, "round_number");
  const uint16_t total_field = LinkedFieldId(ctx, base, kZmScript, "zombie_total");
  const uint32_t round_now = LevelIntSlot(ctx, base, round_field);
  const uint32_t total_now = LevelIntSlot(ctx, base, total_field);
  if (!round_now || !total_now) {
    REXLOG_WARN("[match] round {}: level.round_number or level.zombie_total not found (field ids {:04X} {:04X})",
                round, round_field, total_field);
    g_pending_round = waiting_for = 0;
    return;
  }
  if (int32_t(Load32(base, round_now)) == round) {
    drop("already this round");
    return;
  }
  if (int32_t(Load32(base, total_now)) <= 0 && LiveZombies(base) == 0) {
    wait("between rounds; waiting for the next round to start");
    return;
  }
  g_pending_round = waiting_for = 0;
  const int parents_before = ParentsInUse(base);
  const int killed = KillAllZombies(ctx, base, g_pending_round_target);
  const uint32_t total_slot = LevelIntSlot(ctx, base, total_field);
  const uint32_t round_slot = LevelIntSlot(ctx, base, round_field);
  if (!total_slot || !round_slot) {
    REXLOG_WARN("[match] round {}: the level fields went away", round);
    return;
  }
  Store32(base, total_slot, 0);
  Store32(base, round_slot, uint32_t(round - 1));
  changing_to = round;
  changed_at = Clock::now();
  REXLOG_INFO("[match] round {}: {} zombies killed, zombie_total 0, round_number {} (parent script variables in use "
              "{} before the kills, {} after)", round, killed, round - 1, parents_before, ParentsInUse(base));
}

// A map's first visit on a slow GPU (bo2zm::preset::FirstVisitBuilding): with bo2zm_first_visit_wait, a game only
// this console's players are in holds timescale at 0.02 until the graphics are ready. Not with another console in the
// game (its players would wait too).
void SlowWhileBuilding(PPCContext& ctx, uint8_t* base) {
  static bool slowed = false;
  static std::string original;
  static int frames = 0;
  static std::optional<bo2zm::dvars::Dvar> timescale;
  bool slow = REXCVAR_GET(bo2zm_first_visit_wait) && bo2zm::preset::FirstVisitBuilding() &&
              g_in_match.load(std::memory_order_relaxed) && LocalServerRunning(base);
  if (slow) {
    uint32_t peer = 0;
    int64_t age = 0;
    if (rex::system::system_link::LastPeer(kGamePortForPeers, &peer, &age) && age < 5000) slow = false;
  }
  if (!slow && !slowed) [[likely]] return;
  if (!timescale && !(timescale = bo2zm::dvars::Find("timescale"))) return;
  // Held: checked four times a second, since a map load or a script may set it back.
  if (slow == slowed && (++frames < 15 || bo2zm::dvars::Matches(base, *timescale, "0.02"))) return;
  frames = 0;
  if (slow && !slowed) original = bo2zm::dvars::Text(base, *timescale);
  const std::string value = slow ? "0.02" : original;
  const uint32_t pointer = timescale->pointer;
  bo2zm::dvars::ExecuteIgnoringCheats(ctx, base, "set timescale " + value, {&pointer, 1});
  if (slow != slowed) {
    REXLOG_INFO("[match] first visit to the map: the game's clock {}",
                slow ? "held while its graphics are prepared" : "runs again");
  }
  slowed = slow;
}

std::mutex g_spot_mutex;
bo2zm::match::Spot g_spot{};  // g_spot_mutex
bool g_spot_valid = false;    // g_spot_mutex

void TakeSpot(const uint8_t* base) {
  const Actor actor = PrimaryActor();
  std::lock_guard lock(g_spot_mutex);
  g_spot_valid = actor.client != 0;
  if (!g_spot_valid) return;
  const Vec3 feet = LoadVec(base, actor.entity + kEntOrigin);
  const Vec3 camera = actor.cg ? LoadVec(base, actor.cg + kCgViewOrigin) : feet;
  const Vec3 angles = LoadVec(base, actor.client + kPsViewAngles);
  g_spot = {{feet.x, feet.y, feet.z}, {camera.x, camera.y, camera.z}, {angles.x, angles.y, angles.z}};
}

std::atomic<bool> g_hold{false};
std::mutex g_hold_mutex;
Actor g_hold_actor;         // g_hold_mutex
Vec3 g_hold_feet{};         // g_hold_mutex
float g_hold_pitch = 0.0f;  // g_hold_mutex
float g_hold_yaw = 0.0f;    // g_hold_mutex

}  // namespace

int bo2zm::match::LocalPlayerForController(int controller) {
  if (controller < 0 || controller >= kLocalPlayers) return -1;
  std::lock_guard lock(g_actors_mutex);
  for (int local = 0; local < kLocalPlayers; ++local)
    if (g_controllers[local] == controller) return local;
  return -1;
}
int bo2zm::match::PrimaryLocalPlayer() { return g_primary_local.load(std::memory_order_relaxed); }
bool bo2zm::match::IsPrimaryController(int controller) {
  const int local = LocalPlayerForController(controller);
  return local >= 0 && local == PrimaryLocalPlayer();
}

void bo2zm::match::BeginMapLoad() {
  g_map_loading.store(true, std::memory_order_release);
  g_map_epoch.fetch_add(1, std::memory_order_acq_rel);
  {
    std::lock_guard lock(g_actors_mutex);
    g_actors = {};
  }
  g_in_match.store(false, std::memory_order_relaxed);
  g_kill_zombies.store(false, std::memory_order_relaxed);
  g_round_waiting.store(false, std::memory_order_relaxed);
  ReleaseHold();
}
void bo2zm::match::EndMapLoad() { g_map_loading.store(false, std::memory_order_release); }

bool bo2zm::match::InMatch() {
  // A joined System Link game has no local players on this console's server: the client says it is in one.
  return !g_map_loading.load(std::memory_order_acquire) &&
         (g_in_match.load(std::memory_order_relaxed) || bo2zm::preset::ClientInGame());
}

void bo2zm::match::EveryFrame(PPCContext& ctx, uint8_t* base) {
  UpdateActors(base);
  const Actor primary = PrimaryActor();
  g_in_match.store(CurrentActor(base, primary), std::memory_order_relaxed);
  TakeSpot(base);
  // A joined System Link game runs no server here: the client being in the match ends the map load.
  if (g_map_loading.load(std::memory_order_acquire) && !primary && bo2zm::preset::ClientInGame() &&
      !LocalServerRunning(base))
    EndMapLoad();
  static bool no_spawns_applied = false;
  if (!no_spawns_applied && REXCVAR_GET(bo2zm_test_no_spawns)) {
    no_spawns_applied = true;
    SetStopSpawns(true);
  }
  bo2zm::mod_menu_sync::EveryFrame(base);
  SlowWhileBuilding(ctx, base);
}

bool bo2zm::match::LocalServer(const uint8_t* base) { return LocalServerRunning(base); }

int bo2zm::match::CurrentRound() { return g_round_shown.load(std::memory_order_relaxed); }

void bo2zm::match::GoToRound(int round) {
  if (!bo2zm::mode::IsZombies()) return;
  const Actor actor = PrimaryActor();
  if (!actor || g_map_loading.load(std::memory_order_acquire)) return;
  std::lock_guard lock(g_script_mutex);
  g_round_target = actor;
  g_round_request = std::clamp(round, 1, 255);
  g_round_waiting.store(true, std::memory_order_release);
}

void bo2zm::match::SetStopSpawns(bool on) { g_stop_spawns.store(on, std::memory_order_relaxed); }

bool bo2zm::match::PlayerSpot(Spot& out) {
  std::lock_guard lock(g_spot_mutex);
  out = g_spot;
  return g_spot_valid && !g_map_loading.load(std::memory_order_acquire);
}

void bo2zm::match::HoldAt(const float feet[3], float pitch, float yaw) {
  if (!bo2zm::mode::IsZombies()) return;
  const Actor actor = PrimaryActor();
  if (!actor) return;
  {
    std::lock_guard lock(g_hold_mutex);
    g_hold_actor = actor;
    g_hold_feet = {feet[0], feet[1], feet[2]};
    g_hold_pitch = pitch;
    g_hold_yaw = yaw;
  }
  g_hold.store(true, std::memory_order_relaxed);
}
void bo2zm::match::ReleaseHold() { g_hold.store(false, std::memory_order_relaxed); }

void bo2zm::match::KillZombiesNow() {
  if (!bo2zm::mode::IsZombies()) return;
  const Actor actor = PrimaryActor();
  if (!actor || g_map_loading.load(std::memory_order_acquire)) return;
  std::lock_guard lock(g_script_mutex);
  g_kill_target = actor;
  g_kill_zombies.store(true, std::memory_order_relaxed);
}

int bo2zm::match::ScriptParentsInUse() { return g_parents_in_use.load(std::memory_order_relaxed); }

// The server frame (sub_82336790, Server thread), then the test helpers that run game scripts.
REX_EXTERN(__imp__sub_82336790);
REX_HOOK_RAW(sub_82336790) {
  __imp__sub_82336790(ctx, base);
  if (!bo2zm::mode::IsZombies() || g_map_loading.load(std::memory_order_acquire)) return;
  KillZombies(ctx, base);
  KeepRoundRequest(ctx, base);
  ReportParents(base);
}

// The script method spawnactor: nothing while spawns are stopped.
REX_EXTERN(__imp__sub_823696B8);
REX_HOOK_RAW(sub_823696B8) {
  if (bo2zm::mode::IsZombies() && g_stop_spawns.load(std::memory_order_relaxed)) [[unlikely]] return;
  __imp__sub_823696B8(ctx, base);
}

// The script method setclientfieldtoplayer: skipped for a field the map never registered (the game would stop).
REX_EXTERN(__imp__sub_823743A8);
REX_HOOK_RAW(sub_823743A8) {
  if (!bo2zm::mode::IsZombies()) {
    __imp__sub_823743A8(ctx, base);
    return;
  }
  const PPCContext saved = ctx;
  ctx.r1.u64 = (ctx.r1.u32 - 256) & ~0xFu;
  ctx.r3.u64 = 0;
  ctx.r4.u64 = 1;  // the field name, the method's first argument
  bo2zm::guest::Call<kScriptGetString>(ctx, base);
  const uint32_t name = ctx.r3.u32;
  ctx.r3.u64 = kPlayerClientFields;
  ctx.r4.u64 = name;
  ctx.r5.u64 = 1;
  bo2zm::guest::Call<kClientFieldFind>(ctx, base);
  const uint32_t field = ctx.r3.u32;
  ctx = saved;
  if (field == 0) [[unlikely]] {
    static int logged = 0;
    if (logged < 5) {
      ++logged;
      REXLOG_INFO("[match] setclientfieldtoplayer: the map has no client field {}; skipped",
                  name >= 0x40000000u ? reinterpret_cast<const char*>(base + name) : "?");
    }
    return;
  }
  __imp__sub_823743A8(ctx, base);
}

// The game's damage function: test god mode (bo2zm_test_god: the primary local player, bo2zm_test_all_god: every
// local player) takes no damage.
REX_EXTERN(__imp__sub_82325CA8);
REX_HOOK_RAW(sub_82325CA8) {
  const bool all = REXCVAR_GET(bo2zm_test_all_god);
  if (!all && !REXCVAR_GET(bo2zm_test_god)) [[likely]] {
    __imp__sub_82325CA8(ctx, base);
    return;
  }
  const Actor actor = bo2zm::mode::IsZombies() ? ActorForEntity(base, ctx.r3.u32) : Actor{};
  if (actor && (all || actor.local == g_primary_local.load(std::memory_order_relaxed))) return;
  __imp__sub_82325CA8(ctx, base);
}

// The movement step: a held test spot puts the player back at the spot after the game's step, looking where the spot
// says (the view is the command's angles plus ps->delta_angles, so the delta takes the difference).
REX_EXTERN(__imp__sub_8269AE30);
REX_HOOK_RAW(sub_8269AE30) {
  if (!g_hold.load(std::memory_order_relaxed) || !bo2zm::mode::IsZombies()) [[likely]] {
    __imp__sub_8269AE30(ctx, base);
    return;
  }
  const uint32_t pm = ctx.r3.u32;
  const uint32_t ps = GuestRange(pm, 612) ? Load32(base, pm + kPmPs) : 0;
  __imp__sub_8269AE30(ctx, base);
  Actor held;
  Vec3 feet;
  float pitch, yaw;
  {
    std::lock_guard lock(g_hold_mutex);
    held = g_hold_actor;
    feet = g_hold_feet;
    pitch = g_hold_pitch;
    yaw = g_hold_yaw;
  }
  if (!ps || ActorForPs(base, ps) != held || !held) return;
  StoreVec(base, ps + kPsOrigin, feet);
  StoreVec(base, ps + kPsVelocity, {0.0f, 0.0f, 0.0f});
  const Vec3 view = LoadVec(base, ps + kPsViewAngles);
  const Vec3 delta = LoadVec(base, ps + kPsDeltaAngles);
  StoreVec(base, ps + kPsDeltaAngles, {delta.x + pitch - view.x, delta.y + yaw - view.y, delta.z});
  StoreVec(base, ps + kPsViewAngles, {pitch, yaw, view.z});
}
