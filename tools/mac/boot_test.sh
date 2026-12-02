#!/bin/bash
# Boot and performance test for the packed app (or a bare executable). Adapted from peggle1-nx tools/win/boot_test.ps1.
#
#   boot_test.sh --app "Black Ops II.app" [--route routes/town_benchmark.route] [--out DIR]
#                [--reps N] [--pads sdk|game] [--port-offset N] [--reference ref.mp4] [--baseline perf.tsv] [--video] [--open] [--keep-running]
#   boot_test.sh --exe path/to/bo2zm --data DIR ...      (no app: runs the executable with the data folder)
#
# Muted, started minimized, with window activation suppressed so the run does not take focus. The route (routes/*.route)
# sets duration and REX_ cvars (scripted input via BO2ZM_TEST_BUTTONS[_P2.._P4]). Results land in --out
# (default /tmp/bo2-boot-test/<route>-<time>/): game.log, perf.tsv, summary.txt, run.mp4, compare.json.
# Pads: sdk (default) drives the route's scripts through the SDK's scripted pads (REX_HID_VIRTUAL_PAD_SCRIPT=<route>) and does
# NOT export BO2ZM_TEST_BUTTONS*, so no player gets two pads; game uses the game's own test pads instead.
# Every route also gets BO2ZM_TEST_EXIT_ON_ERROR=true (an in-game error restarts the game under the same PID otherwise);
# the run fails on that exit, on a "[relaunch] restarting" line (unless the route says allow_relaunch = true) and on
# the error patterns in CHECK_PATTERNS below.
# Exit: 0 pass, 1 regression, compare or log-check failure, 2 setup error, 3 the game crashed or never produced frames.
set -uo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
app=""; exe=""; data=""; route="$here/routes/smoke.route"; out=""; ref=""; base=""; video=0; useopen=0; keep=0; pads=sdk; strict=0; portoff=${BO2_NET_PORT_OFFSET:-}; reps=${BENCH_REPS:-}
while [ $# -gt 0 ]; do case "$1" in
  --app) app="$2"; shift 2;; --exe) exe="$2"; shift 2;; --data) data="$2"; shift 2;; --route) route="$2"; shift 2;;
  --out) out="$2"; shift 2;; --reference) ref="$2"; shift 2;; --baseline) base="$2"; shift 2;;
  --video) video=1; shift;; --open) useopen=1; shift;; --keep-running) keep=1; shift;; --pads) pads="$2"; shift 2;; --strict) strict=1; shift;; --port-offset) portoff="$2"; shift 2;; --reps) reps="$2"; shift 2;;
  *) echo "unknown option $1" >&2; exit 2;; esac; done
[ -f "$route" ] || { [ -f "$here/routes/$route.route" ] && route="$here/routes/$route.route"; }
[ -f "$route" ] || { [ -f "$here/routes/$route.route.timed" ] && route="$here/routes/$route.route.timed"; }
[ -f "$route" ] || { echo "no route file: $route" >&2; exit 2; }
[ -n "$app$exe" ] || { echo "--app or --exe is required" >&2; exit 2; }
launcher="Black Ops II"; gamebinary=bo2zm; envprefix=BO2
if [ -n "$app" ]; then
  plist="$app/Contents/Info.plist"
  launcher=$(/usr/libexec/PlistBuddy -c 'Print :CFBundleExecutable' "$plist")
  gamebinary=$(/usr/libexec/PlistBuddy -c 'Print :RexGameExecutable' "$plist" 2>/dev/null || echo bo2zm)
  envprefix=$(/usr/libexec/PlistBuddy -c 'Print :RexEnvPrefix' "$plist" 2>/dev/null || echo BO2)
fi

# Event routes (wait_log steps) need an SDK with the wait_log step. Look for the string in the binary and its dylibs;
# without it (or with --pads game) the route's .timed twin is used, when it has one.
_xd="$([ -n "$exe" ] && dirname "$exe" || echo "$app/Contents/MacOS")"
_bin="$([ -n "$exe" ] && echo "$exe" || ls "$app/Contents/MacOS/$gamebinary" 2>/dev/null)"
if grep -q '^BO2ZM_TEST_BUTTONS.*wait_log' "$route" 2>/dev/null; then
  if [ "$pads" = sdk ] && grep -l 'wait_log' ${_bin:+"$_bin"} "$_xd"/*.dylib 2>/dev/null | grep -q .; then
    echo "wait_log: supported by this build, using the event route $(basename "$route")"
  elif [ -f "$route.timed" ]; then
    echo "wait_log: NOT supported by this build (or --pads game), using $(basename "$route").timed"; route="$route.timed"
  else
    echo "wait_log: NOT supported by this build and $(basename "$route") has no .timed twin" >&2; exit 2
  fi
fi
rname="$(basename "$route" .timed)"; rname="$(basename "$rname" .route)"
[ -n "$out" ] || out="/tmp/bo2-boot-test/$rname-$(date +%Y%m%d-%H%M%S)"
mkdir -p "$out/support" "$out/logs" "$out/captures"
[ -z "$ref" ] && [ -n "$video" ] || true
grep -q '^PLACEHOLDER *= *true' "$route" && echo "note: $rname is a placeholder route, its input script is empty"

# ---- route -> environment ----
duration=60; players=1; quad=0; envs=(); allow_relaunch=0; scripted=0; bench=0
CHECK_PATTERNS='unregistered function|MISMATCH|lost wake'
# known defects of the 23:37 build, logged on every run: counted and printed, they fail the run only with --strict
KNOWN_PATTERNS='not in the library'
# allowed only where they are harmless, any other occurrence fails the run (see the check below):
#  - "QueueUserCallback: signal delivery failed" once shutdown has begun (pthread_kill of guest threads that have
#    already exited): after "Window closing" / "Title terminated", or in the block of them that ends the log
#  - one MoltenVK "does not support disabling primitive restart" (Vulkan fallback, at its first strip pipeline)
while IFS= read -r line; do
  line="${line%%#*}"; [[ "$line" == *=* ]] || continue
  k="$(echo "${line%%=*}" | tr -d ' ')"; v="$(echo "${line#*=}" | sed 's/^ *//;s/ *$//')"
  [[ "$k" =~ ^(REX_)?BO2ZM_BENCHMARK$ && "$v" == true ]] && bench=1
  case "$k" in duration_s) duration="$v";; players) players="$v";; compare_quadrants) [ "$v" = true ] && quad=1;;
    allow_relaunch) [ "$v" = true ] && allow_relaunch=1;;
    PLACEHOLDER) ;;
    BO2ZM_TEST_BUTTONS*) [ -n "$v" ] && scripted=1; [ "$pads" = game ] && [ -n "$v" ] && envs+=("${k#REX_}=$v");;
    BO2ZM_*|AUDIO_*|REX_*) [ -n "$v" ] && envs+=("${k#REX_}=$v");; esac
done < "$route"
# --reps N (or BENCH_REPS=N, e.g. runq --env BENCH_REPS=3): N bench windows after ONE boot (SDK bench_rounds rewinds the
# scene each window); one '[bench] json' line per window, abverdict --bench --rounds reads them (queue-job-combining)
[ -n "$reps" ] && envs+=(BENCH_ROUNDS="$reps")
envs+=(LOG_LEVEL=info BO2ZM_TEST_EXIT_ON_ERROR=true AUDIO_MUTE=true WINDOW_START_MINIMIZED=true BO2ZM_PERF_LOG="$out/perf.tsv" BO2ZM_CAPTURE_EVERY_S=${CAPTURE_EVERY_S:-15} BO2ZM_CAPTURE_MAX=${CAPTURE_MAX:-60})
[ "$video" = 1 ] && envs+=(BO2ZM_VIDEO_RGBA="$out/capture.rgba")   # hook for the build agent, see docs/mac/README.md
fullenv=(); for e in "${envs[@]}"; do fullenv+=("REX_$e"); done
# v0.11 SDKs read the pad script from hid.script.file with the script driver selected; older ones from REX_HID_VIRTUAL_PAD_SCRIPT.
[ "$pads" = sdk ] && [ "$scripted" = 1 ] && { _ps="$(cd "$(dirname "$route")" && pwd)/$(basename "$route")"; fullenv+=(REX_HID_VIRTUAL_PAD_SCRIPT="$_ps" REX_HID_DRIVERS=sdl3,script REX_HID_SCRIPT_FILE="$_ps"); }
[ -n "$portoff" ] && fullenv+=(REX_NET_SYSTEM_PORT_OFFSET="$portoff")   # explicit offset; otherwise a free one is picked below. other instances bind UDP 31000/31001; each test run uses its own ports
fullenv+=(REX_UI_SDL_START_MINIMIZED=true REX_UI_FULLSCREEN=false REX_APU_MUTE=true   # v0.11 canonical names; the old aliases are ignored there
          SDL_WINDOW_ACTIVATE_WHEN_SHOWN=0 SDL_WINDOW_ACTIVATE_WHEN_RAISED=0 SDL_HINT_MAC_BACKGROUND_APP=1
          MVK_CONFIG_FAST_MATH_ENABLED=0 BO2_NO_DIALOG=1 BO2_SUPPORT_DIR="$out/support" BO2_LOG_DIR="$out/logs"
          METAL360_SUPPORT_DIR="$out/support" METAL360_LOG_DIR="$out/logs"   # metal360 apps' launcher
          BO2ZM_ROUTE="$rname" BO2ZM_PLAYERS="$players")   # the perf log's route and players header lines
fullenv+=("${envprefix}_NO_DIALOG=1" "${envprefix}_SUPPORT_DIR=$out/support" "${envprefix}_LOG_DIR=$out/logs")
[ -n "$data" ] && fullenv+=("${envprefix}_DATA=$data")
# Another copy of the game on the default ports makes the socket bind fail, and the game then reboots itself over and
# over (an empty perf log). Unless the caller or the route chose one, pick an offset whose UDP ports (offset + 1000 and
# + 1001) are free.
if [ -z "$portoff" ] && [ -z "${REX_NET_SYSTEM_PORT_OFFSET:-}" ] && [[ " ${envs[*]} " != *" NET_SYSTEM_PORT_OFFSET="* ]]; then
  port_offset=50000
  while lsof -nP -iUDP:$((port_offset + 1000)) >/dev/null 2>&1 || lsof -nP -iUDP:$((port_offset + 1001)) >/dev/null 2>&1; do
    port_offset=$((port_offset + 1000))
    [ "$port_offset" -le 63000 ] || { echo "no free port offset between 50000 and 63000" >&2; exit 2; }
  done
  fullenv+=(REX_NET_SYSTEM_PORT_OFFSET="$port_offset")
  echo "port offset $port_offset (UDP $((port_offset + 1000)), $((port_offset + 1001)))"
fi

# ---- stop leftovers ----
pat="${app:-$exe}"; pat="$(cd "$(dirname "$pat")" && pwd -P)/$(basename "$pat")"; [ -n "$app" ] && pat="$pat/Contents/MacOS/$gamebinary"
# PIDs whose command is exactly the game binary (never kill by name or pattern).
game_pids() { local p c; for p in $(pgrep -f "$pat" 2>/dev/null); do c="$(ps -o command= -p "$p" 2>/dev/null)"; { [ "$c" = "$pat" ] || [[ "$c" == "$pat "* ]]; } && echo "$p"; done; }
kill_game() { local sig="$1" p; for p in $(game_pids); do kill "$sig" "$p" 2>/dev/null; done; }
if [ -n "$(game_pids)" ]; then echo "stopping a leftover instance"; kill_game -TERM; sleep 2; kill_game -KILL; fi

# the game writes captures/ next to the executable (bo2zm_capture_every_s); start clean, collect afterwards
exedir="$([ -n "$exe" ] && dirname "$exe" || echo "$app/Contents/MacOS")"; rm -rf "$exedir/captures"
# ---- launch ----
echo "route $rname, ${duration}s, out $out"
start=$(date +%s)
perl -MTime::HiRes=time -e 'printf "%.3f\n", time' > "$out/launch_time.txt"   # the scene timeline's zero
if [ -n "$app" ] && [ "$useopen" = 1 ]; then
  oargs=(); for e in "${fullenv[@]}"; do oargs+=(--env "$e"); done
  open -g -j -n "${oargs[@]}" "$app" || { echo "open failed" >&2; exit 2; }
  sleep 3; pid="$(pgrep -f "$app/Contents/MacOS/$gamebinary" | head -1)"
elif [ -n "$app" ]; then
  env "${fullenv[@]}" "$app/Contents/MacOS/$launcher" >"$out/stdout.txt" 2>&1 & pid=$!
else
  args=(); [ -n "$data" ] && args=(--game_data_root="$data/game" --update_data_root="$data/update")
  env "${fullenv[@]}" "$exe" ${args[@]+"${args[@]}"} --user_data_root="$out/support" --log_file="$out/logs/bo2zm.log" >"$out/stdout.txt" 2>&1 & pid=$!
fi
[ -n "${pid:-}" ] || { echo "the game did not start" >&2; exit 3; }
# wait for the run: the duration, or an early exit
crashed=0; early=0; ended=0
mkdir -p "$out/shots"
# END_ON_LOG: end the run (as a pass) once the game log has END_ON_LOG_COUNT (default 1) lines containing this
# text, END_GRACE_S (default 2) seconds later; short scenes end on their last capture instead of the full duration.
# END_ON_CMD: each time the game logs a new capture, run this command; exit 0 ends the run the same way.
# A benchmark route measures up to its own summary line; the rest of duration_s (~70 s on town4) produces nothing the
# result uses (perf_summary windows to the last segment, runq reads that), so end on that line unless the caller set
# END_ON_LOG or asked for the full route (BOOT_TEST_FULL_ROUTE=1).
if [ "$bench" = 1 ] && [ -z "${END_ON_LOG:-}" ] && [ "${BOOT_TEST_FULL_ROUTE:-0}" != 1 ]; then END_ON_LOG=' FPS average, median'; fi
ncap=0
for ((i = 0; i < duration; i++)); do
  sleep 1
  if [ -n "${END_ON_CMD:-}" ]; then
    elog="$(ls -t "$out"/logs/*.log 2>/dev/null | head -1)"
    n=0; [ -n "$elog" ] && n="$(grep -cF -- '[capture] /' "$elog" 2>/dev/null)"; n="${n:-0}"
    if [ "$n" -gt "$ncap" ]; then
      ncap=$n
      if /bin/sh -c "$END_ON_CMD" >>"$out/end_on_cmd.txt" 2>&1; then
        sleep "${END_GRACE_S:-2}"; ended=1; echo "ended on END_ON_CMD after $n captures at ${i} s"; break
      fi
    fi
  fi
  if [ -n "${END_ON_LOG:-}" ]; then
    elog="$(ls -t "$out"/logs/*.log 2>/dev/null | head -1)"
    if [ -n "$elog" ] && [ "$(grep -cF -- "$END_ON_LOG" "$elog")" -ge "${END_ON_LOG_COUNT:-1}" ]; then
      sleep "${END_GRACE_S:-2}"; ended=1; echo "ended on the log line \"$END_ON_LOG\" at ${i} s"; break
    fi
  fi
  # OFF by default (owner rule: no desktop capture; this grabs the whole screen). BOOT_TEST_DESKTOP_SHOTS=1 turns it on: a screenshot every SHOT_EVERY_S seconds (default 20) and one just before the end; needs Screen Recording permission
  if [ "${BOOT_TEST_DESKTOP_SHOTS:-0}" = 1 ] && { [ $((i % ${SHOT_EVERY_S:-20})) = 5 ] || [ "$i" = "$((duration - 2))" ]; }; then screencapture -x -t jpg "$out/shots/t$(printf %04d $i).jpg" 2>/dev/null; fi
  if ! kill -0 "$pid" 2>/dev/null && ! pgrep -f "$pat" >/dev/null 2>&1; then
    [ "$i" -lt "$((duration - 5))" ] && crashed=1
    early=1; break
  fi
done
if [ "$keep" = 0 ]; then
  kill_game -TERM; for _ in 1 2 3 4 5 6 7 8 9 10; do [ -z "$(game_pids)" ] && break; sleep 1; done
  kill_game -KILL
fi
# builds since early November write captures under the log dir (BO2_LOG_DIR/captures), older ones next to the exe
for c in "$exedir/captures" "$out/logs/captures"; do
  [ -d "$c" ] && cp -R "$c/." "$out/captures/"
done
echo "captures: $(ls "$out/captures" | grep -c '\.png$') png in $out/captures"
log="$(ls -t "$out"/logs/*.log 2>/dev/null | head -1)"; [ -n "$log" ] && cp "$log" "$out/game.log"
for r in ~/Library/Logs/DiagnosticReports/*bo2zm* ~/Library/Logs/DiagnosticReports/*Black*Ops*; do
  [ -f "$r" ] || continue
  if [ "$(stat -f %m "$r")" -ge "$start" ]; then cp "$r" "$out/"; echo "crash report: $(basename "$r")"; crashed=1; fi
done
# the game exits with EXIT_FAILURE on an in-game error (BO2ZM_TEST_EXIT_ON_ERROR); the shell sees that status
if [ "$early" = 1 ] && [ "$useopen" = 0 ]; then
  wait "$pid" 2>/dev/null; gs=$?   # status of a game that ended by itself: 1 = EXIT_FAILURE, 128+n = killed by a signal
  [ "$gs" != 0 ] && { echo "the game ended by itself with status $gs (1 = in-game error, 134/139 = crash)"; crashed=1; }
fi
logfail=0
if [ -f "$out/game.log" ]; then
  if [ "$allow_relaunch" = 0 ] && grep -q '\[relaunch\] restarting' "$out/game.log"; then echo "FAIL: the game relaunched itself"; logfail=1; fi
  # STUB lines for the sign-in calls fail a run (join test plan, splitscreen-signin.md)
  if grep -E 'XamUserGetAgeGroup|XamUserGetMembershipTier' "$out/game.log" | grep -q 'STUB'; then echo "FAIL: STUB line for XamUserGetAgeGroup/XamUserGetMembershipTier"; logfail=1; fi
  # event check: pads run on a clock from process start, so say when a join landed before its event
  t0="$(head -1 "$out/game.log" | sed -n 's/^\[[0-9-]* \([0-9:]*\)\..*/\1/p')"
  tl="$(grep -m1 'Local lobby open' "$out/game.log" | sed -n 's/^\[[0-9-]* \([0-9:]*\)\..*/\1/p')"
  if [ -n "$t0" ] && [ -n "$tl" ]; then
    sec() { IFS=: read -r h m x <<<"$1"; echo $((10#$h*3600+10#$m*60+10#$x)); }
    lobby_s=$(( $(sec "$tl") - $(sec "$t0") ))
    first_join="$(grep -E '^BO2ZM_TEST_BUTTONS_P[2-4]' "$route" | sed -E 's/^[^=]*= *//; s/:.*//; s/-.*//' | sort -n | head -1)"
    echo "event: Local lobby open at ${lobby_s} s on the script clock (log start to lobby)"
    grep -q wait_log "$route" && first_join=""   # event routes wait for the lobby themselves
    [ -n "$first_join" ] && [ "$first_join" -le "$lobby_s" ] && echo "WARN: first join at ${first_join} s is not after the lobby opened (${lobby_s} s): raise the join times in the route"
  fi
  grep -q '\[benchmark\] [0-9]* frames in' "$out/game.log" && echo "route reached its end: benchmark summary written"
  known="$(grep -Ec "$KNOWN_PATTERNS" "$out/game.log")"
  if [ "${known:-0}" -gt 0 ]; then echo "known defects: $known log lines ($KNOWN_PATTERNS)"; [ "$strict" = 1 ] && logfail=1; fi
  early_signals="$(awk '/Window closing|Title terminated/ { down = 1 }
    /signal delivery failed/ { if (!down) pending++; next }
    { early += pending; pending = 0 } END { print early + 0 }' "$out/game.log")"
  if [ "$early_signals" -gt 0 ]; then echo "FAIL: $early_signals 'signal delivery failed' lines before shutdown"; logfail=1; fi
  restarts="$(grep -c 'does not support disabling primitive restart' "$out/game.log")"
  if [ "${restarts:-0}" -gt 1 ]; then echo "FAIL: $restarts MoltenVK primitive restart warnings (one is expected on the Vulkan fallback)"; logfail=1; fi
  # "verify mismatches 0" is an info line of the Metal plugin, not an error
  hits="$(grep -E "$CHECK_PATTERNS" "$out/game.log" | grep -Evic "mismatches 0")"
  if [ "${hits:-0}" -gt 0 ]; then echo "FAIL: $hits log lines match: $CHECK_PATTERNS"; grep -E "$CHECK_PATTERNS" "$out/game.log" | grep -Evi "mismatches 0" | sort | uniq -c | sort -rn | head -5; logfail=1; fi
fi

# ---- results ----
rc=0
if [ "$crashed" = 1 ]; then echo "the game ended early or crashed"; rc=3; fi
[ "$logfail" = 1 ] && [ "$rc" = 0 ] && rc=1
if [ -f "$out/perf.tsv" ]; then
  sargs=("$out/perf.tsv" --json "$out/summary.json"); [ -n "$base" ] && sargs+=(--baseline "$base")
  python3 -I "$here/perf_summary.py" "${sargs[@]}" | tee "$out/summary.txt"; s=${PIPESTATUS[0]}
  [ "$s" = 1 ] && [ "$rc" = 0 ] && rc=1; [ "$s" = 2 ] && [ "$rc" = 0 ] && rc=3
elif [ -f "$out/game.log" ] && grep -q '\[benchmark\]' "$out/game.log"; then
  python3 -I "$here/perf_summary.py" "$out/game.log" | tee "$out/summary.txt"
else
  echo "no perf log and no [benchmark] line: the build does not emit them yet (docs/mac/perf-log-format.md)"; [ "$rc" = 0 ] && rc=3
fi
if [ -f "$out/capture.rgba" ]; then
  "$here/make_video.sh" "$out/capture.rgba" "$out/run.mp4" && rm -f "$out/capture.rgba"
  if [ -n "$ref" ] && [ -f "$out/run.mp4" ]; then
    cargs=("$out/run.mp4" "$ref" --json "$out/compare.json"); [ "$quad" = 1 ] && cargs+=(--quadrants)
    python3 -I "$here/compare_video.py" "${cargs[@]}" || { [ "$rc" = 0 ] && rc=1; }
  fi
else
  [ "$quad" = 1 ] && echo "quadrant comparison: NOT MEASURED (no video; the game lacks the bo2zm_video_rgba setting or --video was not given)"
  [ -n "$ref" ] && echo "reference comparison: NOT MEASURED (no capture)"
  [ -f "$out/perf.tsv" ] || echo "perf log: NOT MEASURED (the game lacks the bo2zm_perf_log setting; only the [benchmark] line is used)"
  [ -n "$ref$quad" ] && [ "$ref$quad" != "0" ] && echo "not_measured: video" >> "$out/summary.txt"
fi
echo "result: exit $rc  ($out)"; exit $rc
