// The match state the rest of the port and the test harness need: which local players are in the match, the round,
// and the test helpers (go to a round, kill every zombie, stop spawns, hold the player at a spot, test god mode).
// Player-facing cheats are gone: they are game patch files now (the Guide's Patches / Cheats page). The old cheats
// live at the tag rejected/bo2-nx-cheats.

#pragma once

#include <cstdint>

#include <rex/ppc.h>

namespace bo2zm::match {

// The local player (0..3) a controller plays, or -1; the primary local player (the one the game's menus follow).
int LocalPlayerForController(int controller);
int PrimaryLocalPlayer();
bool IsPrimaryController(int controller);

// A map load: the actors are forgotten until the server's scripts start (EndMapLoad).
void BeginMapLoad();
void EndMapLoad();

// Main thread, every frame (bo2zm_autoexec.cpp).
void EveryFrame(PPCContext& ctx, uint8_t* base);
bool InMatch();
// This console's own server runs (not a match another console hosts).
bool LocalServer(const uint8_t* base);

// The game's round counter as of the last server frame (0 before the first round).
int CurrentRound();
// Ends the round under way so the next one is `round` (test helper). Any thread.
void GoToRound(int round);
// No zombie spawns while on (test helper).
void SetStopSpawns(bool on);

struct Spot {
  float feet[3];
  float camera[3];
  float angles[3];
};
bool PlayerSpot(Spot& out);
// Test spots (bo2zm_benchmark.cpp): until ReleaseHold the primary local player stands at `feet` looking at pitch and
// yaw (degrees) whatever the stick does. KillZombiesNow kills every zombie alive. Any thread.
void HoldAt(const float feet[3], float pitch, float yaw);
void ReleaseHold();
void KillZombiesNow();
// The server's parent script variables in use (about once a second), or -1.
int ScriptParentsInUse();

}  // namespace bo2zm::match
