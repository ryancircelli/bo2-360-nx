#!/usr/bin/env python3
"""Bounded BO1 title/input diagnostic. Always run as a non-solo runq command."""
import argparse
import importlib.util
import json
import os
import re
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))


def load_module(name, filename):
    spec = importlib.util.spec_from_file_location(name, os.path.join(HERE, filename))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


gate = load_module('bo1_title_diag_gate', 'gate.py')
driving = load_module('bo1_title_diag_driving', 'driving.py')


def game_pid(game):
    ps = subprocess.run(['ps', '-axo', 'pid=,ppid=,command='], capture_output=True, text=True)
    rows = {}
    for line in ps.stdout.splitlines():
        parts = line.strip().split(None, 2)
        if len(parts) == 3 and parts[0].isdigit() and parts[1].isdigit():
            rows[int(parts[0])] = (int(parts[1]), parts[2])
    children, frontier = set(), {game.pid}
    while frontier:
        found = {p for p, (parent, _) in rows.items() if parent in frontier} - children
        children.update(found)
        frontier = found
    app = os.path.abspath(game.app)
    candidates = [(p, cmd) for p in children for _, cmd in [rows[p]]
                  if app in cmd and '/Contents/MacOS/bo1' in cmd]
    return candidates[0] if candidates else (game.pid, 'launcher fallback')


def sample(game, out, label):
    pid, command = game_pid(game)
    result = subprocess.run(['timeout', '20', 'sample', str(pid), '5'], capture_output=True, text=True)
    path = os.path.join(out, f'process-{label}.sample.txt')
    with open(path, 'w') as f:
        f.write(f'pid={pid} target={command} exit={result.returncode}\n')
        f.write(result.stdout)
        f.write(result.stderr)
    return path


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--app', required=True)
    p.add_argument('--out', required=True)
    p.add_argument('--route', required=True)
    p.add_argument('--seconds', type=int, default=840)
    a = p.parse_args()
    os.makedirs(a.out, exist_ok=True)
    game = gate.Game(a.app, a.out, 'bo1', route=a.route, seed=True,
                     env={'REX_LOG_LEVEL': 'trace', 'REX_INPUT_LOG_STATE': 'true'})
    events = []
    started = time.monotonic()
    sent_start = sampled_title = False
    next_capture = started
    next_diag_sample = 120
    index = 0
    try:
        if not game.wait_ready(240):
            raise RuntimeError('control channel did not become ready')
        while game.alive() and time.monotonic() - started < a.seconds:
            now = time.monotonic()
            elapsed = now - started
            if now >= next_capture:
                png, _ = game.shot(f'title-{index:03d}')
                words = driving.recognize(os.path.splitext(png)[0] + '.ppm') if png else []
                text = ' '.join(w['text'] for w in words)
                log = game.log_text()
                poll_lines = sum('XamInputGetState called' in line for line in log.splitlines())
                state_lines = sum('Input state:' in line for line in log.splitlines())
                frame_count = game.frames()
                pad = game.ctl('pad', 5)
                events.append(dict(at=round(elapsed, 2), text=text, frames=frame_count,
                                   xam_getstate_logged=poll_lines, input_state_lines=state_lines,
                                   pad=pad, image=png))
                print(json.dumps(events[-1]), flush=True)
                if re.search(r'press\s+start', text, re.I) and not sampled_title:
                    sampled_title = True
                    events.append(dict(at=round(time.monotonic()-started, 2), sample=sample(game, a.out, 'title')))
                    print(json.dumps(events[-1]), flush=True)
                if re.search(r'press\s+start', text, re.I) and not sent_start:
                    reply = game.ctl('press start 1000', 15)
                    sent_start = True
                    events.append(dict(at=round(time.monotonic()-started, 2), command='press start 1000', reply=reply))
                    print(json.dumps(events[-1]), flush=True)
                index += 1
                next_capture = now + 30
            if elapsed >= next_diag_sample:
                label = str(next_diag_sample)
                path = sample(game, a.out, label)
                events.append(dict(at=round(elapsed, 2), sample=path))
                print(json.dumps(events[-1]), flush=True)
                next_diag_sample += 180
            time.sleep(0.5)
    finally:
        log = game.log_text()
        summary = dict(seconds=round(time.monotonic()-started, 2), sent_start=sent_start,
                       poll_lines=sum('XamInputGetState called' in x for x in log.splitlines()),
                       input_state_lines=sum('Input state:' in x for x in log.splitlines()), events=events)
        with open(os.path.join(a.out, 'title-diag.json'), 'w') as f:
            json.dump(summary, f, indent=2)
        game.stop()
    return 0


if __name__ == '__main__':
    sys.exit(main())
