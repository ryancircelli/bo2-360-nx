#!/usr/bin/env bash
set -euo pipefail
HERE=$(cd -- "$(dirname -- "$0")" && pwd)
W=$HOME/bo2-worker/ppc-canary
H=$W/nightly-history
mkdir -p "$H"
exec 9>"$H/nightly.lock"
flock -n 9 || { echo "another PPC canary is running"; exit 0; }
stamp=$(date +%Y%m%d-%H%M%S)
out=$H/$stamp
mkdir -p "$out"
start=$(date +%s)
if [ -d "$W/results2" ]; then mv "$W/results2" "$out/previous-results2"; fi
mkdir -p "$W/results2"
set +e
bash "$HERE/run2.sh" -O0 500 all >"$out/run.log" 2>&1
rc=$?
set -e
cp -a "$W/results2/." "$out/results2/"
python3 "$HERE/../moves_replay_worker.py" canary-report --canary-dir "$W" >"$out/counts.json"
end=$(date +%s)
printf '{"started_at":"%s","elapsed_seconds":%s,"run_exit_code":%s,"report":"%s/counts.json"}\n' \
  "$(date -d "@$start" --iso-8601=seconds)" "$((end-start))" "$rc" "$out" >"$out/timing.json"
ln -sfn "$out" "$H/latest"
exit "$rc"
