#!/bin/bash
# Many save-point bench runs (A and B interleaved) in ONE solo runq job, one after another. Submit:
#   runq submit --class bench --solo --timing --app A.app --timeout SECS --name N --out OUT -- \
#     <worktree>/tools/gates/bench-pack.sh <worktree>/tools/gates/gate.py --inner bench GAME --savepoint NAME '{OUT}' '{APP}' \
#     "a1|GAME|-|" "b1|GAME|/abs/B.app|" "a2|GAME|-|" ...
# SPEC = "name|game|app|extra gate.py args"; app '-' = the job's {APP} (A). Each run lands in OUT/<name> with its own
# result.json, so: abverdict.py --bench --a OUT/a1 OUT/a2 ... --b OUT/b1 OUT/b2 ...
# (the leading "gate.py --inner bench GAME --savepoint NAME" words are only there so runq sees a bench job; they are skipped)
G=$1 OUT=$7 JAPP=$8; shift 8
for spec in "$@"; do
  IFS='|' read -r n gm app args <<< "$spec"
  [ "$app" = - ] && app=$JAPP
  echo "== $(date +%T) $n"
  python3 -I "$G" --inner bench "$gm" --out "$OUT/$n" --app "$app" $args
done
