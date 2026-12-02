#!/usr/bin/env python3
"""Run one bounded, CPU-only validation task on the drawer laptop."""
from __future__ import annotations

import argparse
import json
import os
import pathlib
import re
import subprocess
import sys
import time
import xml.etree.ElementTree as ET

CI = pathlib.Path.home() / "bo2-worker/ci"
RESULT = pathlib.Path(os.environ.get("RUNQ_OUT", "."))


def run_task(name: str, argv: list[str], timeout: int = 840) -> dict:
    start = time.monotonic()
    log_path = RESULT / f"{name}.log"
    with log_path.open("w") as log:
        proc = subprocess.run(argv, stdout=log, stderr=subprocess.STDOUT, timeout=timeout)
    return {"task": name, "exit_code": proc.returncode,
            "elapsed_seconds": round(time.monotonic() - start, 3), "log": log_path.name}


def replay(args) -> int:
    ref = pathlib.Path(args.refxenos or CI / "ref-build/refxenos")
    traces = sorted(pathlib.Path(args.traces or CI / "traces").glob("*.xtr"))
    goldens = pathlib.Path(args.goldens or CI / "goldens")
    if not ref.is_file() or not traces:
        raise RuntimeError(f"missing refxenos ({ref}) or traces")
    rows = []
    t0 = time.monotonic()
    for trace in traces:
        out = RESULT / "replay" / trace.stem
        out.mkdir(parents=True, exist_ok=True)
        log_path = RESULT / f"replay-{trace.stem}.log"
        with log_path.open("w") as log:
            p = subprocess.run([str(ref), "replay", str(trace), "-o", str(out), "--rop", "edram", "--frame", "0"],
                               stdout=log, stderr=subprocess.STDOUT, timeout=840)
        actual = out / "draws.jsonl"
        golden = goldens / f"{trace.stem}.json"
        if not actual.is_file() or not golden.is_file():
            rows.append({"trace": trace.name, "replay_exit_code": p.returncode, "status": "FAIL", "reason": "draw hashes or golden missing"})
            continue
        observed = [json.loads(line) for line in actual.read_text().splitlines() if line.strip()]
        current = {str(x["draw"]): {t["target"]: t["hash"] for t in x.get("targets", [])} for x in observed}
        old = json.loads(golden.read_text())
        if isinstance(old, list):
            old = {str(x["draw"]): {t["target"]: t["hash"] for t in x.get("targets", [])} for x in old}
        mismatches = [k for k in (set(current) | set(old)) if current.get(k) != old.get(k)]
        rows.append({"trace": trace.name, "replay_exit_code": p.returncode, "status": "PASS" if not mismatches else "FAIL",
                     "draws": len(current), "mismatched_draws": len(mismatches), "first_mismatch": mismatches[0] if mismatches else None})
    result = {"task": "replay", "elapsed_seconds": round(time.monotonic() - t0, 3), "traces": rows,
              "status": "PASS" if rows and all(x["status"] == "PASS" for x in rows) else "FAIL"}
    (RESULT / "replay-result.json").write_text(json.dumps(result, indent=2) + "\n")
    print(json.dumps(result, indent=2))
    return result["status"] != "PASS"


def shaders(args) -> int:
    t0 = time.monotonic()
    ref = pathlib.Path(args.refxenos or CI / "ref-build/refxenos")
    traces = sorted(pathlib.Path(args.traces or CI / "traces").glob("*.xtr"))
    binary = pathlib.Path(args.shadersweep or CI / "repo/sdk/out/linux-amd64/rexgpu-shadersweep")
    dump = RESULT / "shader-inputs"
    dump.mkdir(parents=True, exist_ok=True)
    t0 = time.monotonic()
    for trace in traces:
        dest = dump / trace.stem
        with (RESULT / f"shader-dump-{trace.stem}.log").open("w") as log:
            subprocess.run([str(ref), "replay", str(trace), "-o", str(dest), "--rop", "edram", "--frame", "0", "--dump-shaders"],
                           stdout=log, stderr=subprocess.STDOUT, timeout=840, check=True)
    bins = sorted(dump.glob("*/*.bin"))
    if not binary.is_file() or not bins:
        raise RuntimeError(f"missing shadersweep ({binary}) or dumped shaders")
    proc = run_task("shaders", [str(binary), *map(str, bins)])
    result = {**proc, "elapsed_seconds": round(time.monotonic() - t0, 3), "shader_count": len(bins)}
    (RESULT / "shaders-result.json").write_text(json.dumps(result, indent=2) + "\n")
    print(json.dumps(result, indent=2))
    return proc["exit_code"]


def ctest(args) -> int:
    build = pathlib.Path(args.build or CI / "build")
    if not (build / "CTestTestfile.cmake").is_file():
        raise RuntimeError(f"no configured CTest build at {build}")
    task = run_task("ctest", ["ctest", "--test-dir", str(build), "--output-on-failure", "-j2", *args.ctest_arg])
    summary = (RESULT / "ctest.log").read_text(errors="replace")
    m = re.search(r"(\d+)% tests passed, (\d+) tests failed out of (\d+)", summary)
    task["summary"] = m.group(0) if m else "summary unavailable"
    (RESULT / "ctest-result.json").write_text(json.dumps(task, indent=2) + "\n")
    print(json.dumps(task, indent=2))
    return task["exit_code"]


def canary_report(args) -> int:
    root = pathlib.Path(args.canary_dir or pathlib.Path.home() / "bo2-worker/ppc-canary")
    result_dir = root / "results2"
    files = sorted(result_dir.glob("*.xml"))
    totals = {"tests": 0, "failures": 0, "errors": 0, "chunks": len(files)}
    chunk_rows = []
    for f in files:
        try:
            root_xml = ET.parse(f).getroot()
            vals = {k: int(root_xml.attrib.get(k, 0)) for k in ("tests", "failures", "errors")}
        except (ET.ParseError, OSError, ValueError):
            vals = {"tests": 0, "failures": 0, "errors": 1}
        for k in ("tests", "failures", "errors"):
            totals[k] += vals[k]
        chunk_rows.append({"file": f.name, **vals})
    summary = result_dir / "summary.txt"
    build_fails = sum(1 for line in summary.read_text(errors="replace").splitlines() if "BUILD_FAIL" in line) if summary.exists() else 0
    totals["errors"] += build_fails
    totals["build_failures"] = build_fails
    history = root / "nightly-history"
    history.mkdir(parents=True, exist_ok=True)
    previous = history / "last-counts.json"
    old = json.loads(previous.read_text()) if previous.exists() else None
    report = {"finished_at": time.strftime("%Y-%m-%dT%H:%M:%S%z"), **totals,
              "failure_count_delta": None if old is None else totals["failures"] + totals["errors"] - old["failures"] - old["errors"],
              "previous": old, "chunks": chunk_rows}
    (result_dir / "nightly-counts.json").write_text(json.dumps(report, indent=2) + "\n")
    previous.write_text(json.dumps({k: totals[k] for k in ("tests", "failures", "errors", "chunks")}, indent=2) + "\n")
    print(json.dumps(report, indent=2))
    return 0


def main() -> int:
    parser = argparse.ArgumentParser()
    sub = parser.add_subparsers(dest="task", required=True)
    for task in ("replay", "shaders"):
        p = sub.add_parser(task)
        p.add_argument("--refxenos")
        p.add_argument("--traces")
        if task == "shaders": p.add_argument("--shadersweep")
    p = sub.add_parser("ctest"); p.add_argument("--build"); p.add_argument("ctest_arg", nargs=argparse.REMAINDER)
    p = sub.add_parser("canary-report"); p.add_argument("--canary-dir")
    args = parser.parse_args()
    RESULT.mkdir(parents=True, exist_ok=True)
    try:
        return {"replay": replay, "shaders": shaders, "ctest": ctest, "canary-report": canary_report}[args.task](args)
    except (OSError, RuntimeError, subprocess.SubprocessError) as e:
        print(f"FAIL {args.task}: {e}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
