# Drawer laptop CPU jobs

`tools/mac/laptop-work` submits CPU-only tasks through the installed Mac `runq` remote worker. The worker uses the prepared checkout and caches under `~/bo2-worker/ci` on the drawer laptop; it does not build BO2 or launch a game. Each submitted job is capped at 900 seconds, returns its logs and JSON result to the Mac runq `done/<id>` directory, and records elapsed seconds.

```sh
tools/mac/laptop-work submit replay
tools/mac/laptop-work fetch JOB_ID
tools/mac/laptop-work submit shaders
tools/mac/laptop-work submit ctest
```

`replay` compares CPU refxenos draw target hashes to the laptop's saved goldens. A nonzero refxenos exit is retained as diagnostic evidence; matching draw hashes determine the comparison result because known unsupported formats can make the summary status nonzero on both platforms. `shaders` dumps shader binaries from the saved traces and translates them with `rexgpu-shadersweep`. `ctest` runs the prepared SDK build with two workers.

Install the laptop's nightly PPC canary once from the Mac:

```sh
tools/mac/laptop-work canary-install
```

This copies the existing `tools/run2.sh` and runner to the laptop and replaces the tagged crontab entry with a daily 02:00 local run. Results, per-run timing, XML test totals, and the failure-count delta against the preceding nightly live under `~/bo2-worker/ppc-canary/nightly-history/`; `latest` points to the newest report. The run is outside runq because the full canary takes about 112 minutes and should not be split into a timeout/requeue cycle.
