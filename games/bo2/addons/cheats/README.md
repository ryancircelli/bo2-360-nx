# Black Ops II Zombies cheats (add-on)

One patch file in the Xenia Canary patch format (`415608C3 - ... .patch.toml`), written for this port; it matches
`default_mp.xex` with Title Update 18 (hash 5699D5C3866AD7DF). Every cheat is off until you turn it on.

**How to use:** in a match, open the Guide (Xbox button, or the keyboard/mouse Guide key), go to Game > Patches / Cheats,
and turn a cheat on or off. Changes apply at once and the choice is remembered for the next start. Cheats that hold a
value (god mode, points, speed, gravity, field of view) are written again every frame while on, so the game cannot
undo them; turning one off gives the game its own value back. High Jump, Unlimited Ammo and No Zombie Spawns change game code: they
work only in an app built with this folder (`patches_dir` in the manifest, or `tools/mac/pack_app.py --patches DIR` plus
the transplant step); in other builds the Guide shows them greyed out with the reason.
