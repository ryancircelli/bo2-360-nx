## newgame-me2, 2026-11-26
- Read owner-provided Mass Effect 2 DVD1/DVD2 ISOs read-only via local metal360 XDVDFS reader. Extracted game files remain outside repos; ignored local XEX copies and decrypted images for analysis/codegen only. No game files or keys committed.
- Read local Gears package and shared SDK/tool sources and dependencies; no external port source copied.

## newgame-gears, 2026-11-25
- Read: owner-provided ~/Games/Xbox360/roms/Gears of War.ISO, read-only XDVDFS extraction; extracted default.xex via existing xexdump.
- Taken: derived title/version/section/import metadata and executable hash only. Game files and decrypted images remain ignored and outside committed content. No external game-port source read or copied.
- Dependencies: read-only local shared sdk/thirdparty via symlinks, existing SDK dependency licences apply; no changes to shared sources.


# Halo 3 bring-up outside-repository reads (2026-11-25)

| Source | License / provenance | Use |
|---|---|---|
| ~/Games/Xbox360/roms/Halo 3 [RF][ENG].iso; extracted ~/Games/Xbox360/halo3/disc | Owner-provided game dump; proprietary | Read-only extraction and XEX header audit; no contents committed |
| ~/dev/metal360/src/metal360/formats/xdvdfs.py | 0BSD, header verified | Existing read-only disc extractor; no source copied |
| /tmp/bo2/nfs-new-games/scripts/{extract.py,regen.sh}; gen/nfshp/generated/rexglue.cmake | Prior local stream tooling / generated build metadata | Reused extractor command; examined codegen/build flow only |
| /tmp/bo2/stub-audit/tools/classify.py; stubs.tsv | Prior local audit | Import/stub audit method; no restrictive reference source read |
| ~/dev/bo2-mac-port/{WORKFLOW.md,RESUME-CONVENTION.md,REJECTED-LEDGER.md,reports/*} | Project coordination documents | Workflow and prior bring-up evidence |
| live-test/b-bo2 cached xenios-source archive | BSD-3-Clause, pinned SHA256 af2eccbd79053709a84c097cf01bc28633575b352c09e286dd2723e20e61dbd6 verified | Reused existing dependency download after connection reset |
| ~/dev/bo2-360-nx/out/host-mac/switch_bo2/xexdump | Existing local SDK loader tool | Read-only image/section/import audit; dumps kept outside repositories |

## backfill-unit-tests-round2, 2026-12-02
- Read project coordination material: `~/dev/bo2-mac-port/WORKFLOW.md` and `reports/stub-audit.md` for the laptop-only test workflow and imported-function ranking.
- Read prior backfill reports under `/tmp/bo2/stub-backfill-{gate,krnl,krnl-rest,krnl2,net,xam,xamui}/` to avoid repeating prior survey and implementation work. These are local project reports; no external implementation source was copied.
- Read the repository's existing kernel/XAM unit tests and the round-one branch history. Xenia-canary behavior is cited in the existing audit and round-one report; this batch uses only local SDK implementations and documented contracts. No outside source code copied.
- Read the remote drawer-laptop compiler log for the first wired test build (`/home/ryanr/bo2-worker/ci/results/6f80d28657/build.log`, read-only via SSH) to diagnose mapped-pointer type errors; no external source implementation read.
- Read the remote drawer-laptop unit log (`/home/ryanr/bo2-worker/ci/results/1b2bcdc98a/unit.log`, read-only via SSH) to diagnose one SIGSEGV in the test harness's UI invocation; adjusted the batch to exercise content-license output instead. No external source implementation read.
- Read public reference material read-only for round-two contracts: Xenia's official `xam_user.cc` implementation for gamer-tile parsing/texture behavior and Xenia Canary release notes listing those functions as implemented (`https://github.com/xenia-project/xenia/blob/master/src/xenia/kernel/xam/xam_user.cc`, `https://github.com/AdrianCassar/xenia-canary/releases`). No code copied; tests assert local behavior against the documented output/error contracts.
- Read the remote drawer-laptop compiler log (`/home/ryanr/bo2-worker/ci/results/a539ffaefc/build.log`, read-only via SSH) to diagnose batch-two error-code macro namespace resolution.
- Read the remote drawer-laptop compiler log (`/home/ryanr/bo2-worker/ci/results/592f568044/build.log`, read-only via SSH) to correct the `mapped_string` host pointer construction in batch three.
