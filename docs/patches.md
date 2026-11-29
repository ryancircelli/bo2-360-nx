# Game patches and cheats

The runtime loads patch files in the [Xenia Canary game-patches](https://github.com/xenia-canary/game-patches) format,
unchanged: `<TITLEID> - <name>.patch.toml`, with `title_id`, `hash` (XXH3-64 of the game's module) and `[[patch]]`
entries holding `[[patch.be8/be16/be32/be64/f32/f64/string/u16string/array]]` writes. Patches are add-ons: the engine
ships none.

## Where files are read from

1. `<app>/Contents/Resources/patches/` — packs built into the app (`tools/mac/pack_app.py --patches DIR`, repeatable).
2. `<user data>/patches/` — files the player drops in.
3. The `patches_dir` cvar.

Every patch is off unless its file says `is_enabled = true`. In the Guide, Game > **Patches / Cheats** lists each patch
for the running game and toggles it live; the choice is saved per title and module hash in `<user data>/patches/enabled/`.
`apply_patches = false` turns the whole loader off.

## Data patches and code patches

- **Data patches** write game memory (settings, player state). They toggle live. While on, the value is written again
  every frame if the game changed it; turning it off gives back the game's own latest value.
- **Code patches** write into game code. A recompiled game cannot change its code at run time, so these are built in:
  put the pack folder in the manifest's `patches_dir` (or, for a tree you don't regenerate, run codegen with it into a
  scratch tree and copy the switches with `tools/transplant_code_patches.py PATCHED_TREE TARGET_TREE`, target unpatched).
  Each built-in patch still toggles live from the Guide. In a build without it the Guide greys it out with the reason.

A file for another version of the game (hash mismatch) is listed greyed out, never applied.

## Add-on packs in this repo

`games/<game>/addons/<pack>/` holds packs we wrote ourselves, e.g. `games/bo2/addons/cheats`. Files from the community
game-patches collection have no licence and are not bundled; players may add them to `<user data>/patches/` themselves.

## Testing

`runq live exec NAME gamepatch [list] | on N | off N` toggles patches and `peek ADDR [N]` reads guest memory in a
live session. Unit tests: `sdk/tests/unit/system/game_patches_test.cpp`.
