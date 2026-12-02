#!/usr/bin/env bash
# Writes "Split Screen.app": pick a game and 2-8 copies, and it runs tools/mac/launch_instances.py on that game's
# installed app. The copies then meet in the game's own System Link menu.
#
#   tools/mac/make_split_screen_app.sh [OUT.app]      (default ~/Games/Launchers/Split Screen.app)
#
# The launcher script is copied into the app, so it does not depend on a checkout. Games are listed only when their
# app is installed beside it (~/Games/Launchers/<name>.app). Errors (a copy that died at start, speed runs that would
# be spoiled) show in a dialog; the full log is ~/Library/Logs/Split Screen.log.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="${1:-$HOME/Games/Launchers/Split Screen.app}"
# Games whose System Link works between copies on this Mac (two copies proven in one lobby).
GAMES='{"BO2 Zombies", "Halo 3"}'  # add Gears of War once two copies share a lobby
TMP="$(mktemp -d)"; trap 'rm -rf "$TMP"' EXIT
cat > "$TMP/main.applescript" <<EOF
on run
	set L to (POSIX path of (path to home folder)) & "Games/Launchers/"
	set avail to {}
	repeat with g in $GAMES
		try
			do shell script "test -d " & quoted form of (L & g & ".app")
			set end of avail to (g as text)
		end try
	end repeat
	if avail is {} then
		display dialog "No split-screen game is installed in " & L buttons {"OK"} default button 1 with icon stop
		return
	end if
	set g to choose from list avail with title "Split Screen" with prompt "Game (the copies meet in its System Link menu):" default items {item 1 of avail}
	if g is false then return
	set k to choose from list {"2", "3", "4", "5", "6", "7", "8"} with title "Split Screen" with prompt "How many copies?" default items {"2"}
	if k is false then return
	set py to POSIX path of (path to resource "launch_instances.py")
	set logf to (POSIX path of (path to home folder)) & "Library/Logs/Split Screen.log"
	set r to do shell script "/usr/bin/python3 " & quoted form of py & " " & (k as text) & " " & quoted form of (L & g & ".app") & " > " & quoted form of logf & " 2>&1 < /dev/null & sleep " & (2 * ((item 1 of k) as integer) + 2) & "; grep -m1 '^launch:' " & quoted form of logf & " || true"
	if r is not "" and r does not start with "launch: copies" then display dialog r buttons {"OK"} default button 1 with icon caution
end run
EOF
osacompile -o "$TMP/Split Screen.app" "$TMP/main.applescript"   # the .app name makes it an applet
cp "$HERE/launch_instances.py" "$TMP/Split Screen.app/Contents/Resources/"
codesign -f -s - "$TMP/Split Screen.app" 2>/dev/null   # re-seal after adding the script
rm -rf "$OUT"; mv "$TMP/Split Screen.app" "$OUT"
echo "wrote $OUT"
