"""Gate kit self-test: log-check regex and the game table. No game, OCR or runq needed: `gate.py selftest`."""
import importlib.util
import os
from pathlib import Path
import unittest

HERE = Path(__file__).parent


def load(name):
    spec = importlib.util.spec_from_file_location(name, HERE / (name + '.py'))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


gate, driving = load('gate'), load('driving')


BIND_FAIL = (
    '[2026-11-30 23:04:58.991] [error] [core] [t88241417] [Com_Error] type 0 fmt "Failed to bind socket, error %d.\\n" args 0x1f\n'
    '[2026-11-30 23:04:58.991] [info] [core] [t1] [relaunch] exec /x/BO2 Zombies.app/Contents/MacOS/bo2zm\n')


class OpenGate(unittest.TestCase):
    def test_bo2_bind_socket_run_with_two_frames_fails(self):
        bad = gate.open_problems(BIND_FAIL * 2, 2)   # the 11-30 BO2 open that printed PASS
        self.assertEqual(len(bad), 3, bad)
        self.assertIn('only 2 frames', bad[0])
        self.assertIn('Failed to bind socket', bad[1])
        self.assertIn('2 self-relaunches', bad[2])

    def test_each_check_fires_alone(self):
        self.assertEqual(len(gate.open_problems('', 5)), 1)
        self.assertEqual(len(gate.open_problems(BIND_FAIL, 900)), 1)
        self.assertEqual(len(gate.open_problems('[relaunch] exec a\n' * 3, 900)), 1)

    def test_healthy_run_passes(self):
        self.assertEqual(gate.open_problems('[info] [core] [relaunch] mode: Zombies\n[relaunch] exec once\n', 1207), [])
        self.assertEqual(gate.open_problems('', None), [])   # no frame csv: unchanged, not a new failure


class LogCheck(unittest.TestCase):
    def test_zero_counters_are_not_failures(self):
        for line in ('drawconsts=7108/11071 verify_mismatch=0 bindless_miss=0', 'verify mismatches 0', 'MISMATCH=0'):
            self.assertIsNone(gate.CRASH.search(line), line)

    def test_real_failures_are_caught(self):
        for line in ('native: MISMATCH at 82A63B88', 'verify_mismatch=3', 'Guest access violation', 'lost wake'):
            self.assertTrue(gate.CRASH.search(line), line)

    def test_gate_line_names_the_check_that_fired(self):
        text = '[a] ok\n[2026-11-24 23:41:11.040] [warning] [core] [t1] [native_audio] biquad: MISMATCH at 82A6\n[b] ok\n'
        hit = gate.log_hit(gate.CRASH.search(text))
        self.assertIn('native_audio', hit)
        self.assertNotIn('[b] ok', hit)


class RunDir(unittest.TestCase):
    def test_same_second_gates_get_different_dirs(self):
        import tempfile
        from unittest import mock
        with tempfile.TemporaryDirectory() as d, mock.patch.object(gate, 'RUNS', d), \
                mock.patch.object(gate.time, 'strftime', return_value='1127-070645'), mock.patch.object(gate.os, 'getpid', return_value=1):
            a, b = gate.default_out('fh1', 'drive'), gate.default_out('fh1', 'drive')   # a second gate of the same pid/second takes the -1 suffix
            self.assertNotEqual(a, b)
            self.assertTrue(os.path.isdir(a) and os.path.isdir(b))

    def test_two_fake_gates_in_one_second_do_not_share_a_control_channel(self):
        import tempfile, subprocess, sys
        code = ('import sys,importlib.util as u;s=u.spec_from_file_location("gate",sys.argv[1]);m=u.module_from_spec(s);s.loader.exec_module(m);'
                'import os;m.RUNS=sys.argv[2];print(m.default_out("fh1","drive"))')
        with tempfile.TemporaryDirectory() as d:
            ps = [subprocess.Popen([sys.executable, '-I', '-c', code, str(HERE / 'gate.py'), d], stdout=subprocess.PIPE, text=True) for _ in range(2)]
            outs = [p.communicate()[0].strip() for p in ps]
            self.assertEqual(len(set(outs)), 2, outs)

    def test_reused_dir_fails_loud(self):
        import tempfile
        with tempfile.TemporaryDirectory() as d:
            os.makedirs(os.path.join(d, 'control'))
            open(os.path.join(d, 'control', 'pid.txt'), 'w').write('1')
            with self.assertRaises(SystemExit):
                gate.Game('/x.app', d, 'bo2')


class Launch(unittest.TestCase):
    def test_canonical_minimized_and_mute_names_are_set(self):
        src = (HERE / 'gate.py').read_text()
        for name in ('REX_UI_SDL_START_MINIMIZED', 'REX_UI_FULLSCREEN', 'REX_APU_MUTE'):
            self.assertIn("'" + name + "'", src)


class HeadlessMarker(unittest.TestCase):
    def test_marker_found_only_when_present(self):
        import tempfile
        for body, want in ((b'xx headless_active yy', True), (b'nothing', False)):
            with tempfile.TemporaryDirectory() as d:
                os.makedirs(d + '/Contents/MacOS')
                open(d + '/Contents/MacOS/lib', 'wb').write(body)
                self.assertEqual(gate.has_headless(d), want)


class CodeManifest(unittest.TestCase):
    def test_identical_app_payloads_have_equal_manifests(self):
        import tempfile, json
        with tempfile.TemporaryDirectory() as d:
            apps = [os.path.join(d, n + '.app') for n in ('a', 'b')]
            for app in apps:
                root = os.path.join(app, 'Contents', 'MacOS')
                os.makedirs(root)
                with open(os.path.join(root, 'game'), 'wb') as f:
                    f.write(b'fake executable payload')
            self.assertEqual(gate.code_manifest(apps[0]), gate.code_manifest(apps[1]))
            out = os.path.join(d, 'out')
            gate.write_code_manifest(apps[0], out)
            with open(os.path.join(out, 'code.json')) as f:
                self.assertEqual(json.load(f), gate.code_manifest(apps[0]))

    def test_changed_payload_changes_manifest(self):
        import tempfile
        with tempfile.TemporaryDirectory() as d:
            root = os.path.join(d, 'game.app', 'Contents', 'MacOS')
            os.makedirs(root)
            path = os.path.join(root, 'game')
            with open(path, 'wb') as f:
                f.write(b'first build')
            before = gate.code_manifest(os.path.join(d, 'game.app'))
            with open(path, 'wb') as f:
                f.write(b'different build')
            self.assertNotEqual(before, gate.code_manifest(os.path.join(d, 'game.app')))

    def test_absolute_unwritten_savepoint_path_stays_absolute(self):
        import tempfile
        with tempfile.TemporaryDirectory() as d:
            target = os.path.join(d, 'fresh.sp')
            self.assertEqual(gate.savepoint_path('fallout3', target), target)


class GameTable(unittest.TestCase):
    def test_every_gate_game_has_a_gameplay_rule(self):
        self.assertEqual(sorted(set(gate.GAMES) - set(driving.GAMES)), [], 'drive would fail closed for these: add a rule')

    def test_drive_routes_exist(self):
        for game, g in gate.GAMES.items():
            if g['drive']:
                self.assertTrue(any((HERE / 'routes' / (g['drive'] + '.route')).exists() for _ in [0])
                                or game in ('bo2', 'halo3', 'fallout3'), f'{game}: no routes/{g["drive"]}.route')

    def test_eleven_games(self):
        self.assertEqual(len(gate.GAMES), 11)


if __name__ == '__main__':
    unittest.main()


class AllGate(unittest.TestCase):
    """`all` (queue-job-combining): two launches in one job, three result files; a dying drive keeps boot + guide."""
    def run_all(self, drive_dies):
        import argparse, contextlib, io, tempfile
        d = tempfile.mkdtemp()
        dirs = [os.path.join(d, g) for g in gate.ALL_GATES]
        seen = []
        def fake_inner(b):
            seen.append((b.gate, b.out, b.route, getattr(b, 'boot_first', None) and b.boot_first.gate))
            if b.gate == 'guide':
                gate.out_line('PASS', 'boot', b.game, 'x', b.boot_first.out, b.boot_first.out)
            if b.gate == 'drive' and drive_dies:
                raise SystemExit('game died')
            return gate.out_line('PASS', b.gate, b.game, 'x', b.out, b.out)
        a = argparse.Namespace(game='bo2', gate='all', route='town4', at=5, env=[], sub=','.join(dirs))
        old, gate.run_inner = gate.run_inner, fake_inner
        try:
            with contextlib.redirect_stdout(io.StringIO()):
                rc = gate.all_inner(a)
        finally:
            gate.run_inner = old
        lines = {g: open(os.path.join(p, 'gate.txt')).read().split()[0] for g, p in zip(gate.ALL_GATES, dirs)}
        return rc, seen, lines

    def test_two_launches_three_results(self):
        rc, seen, lines = self.run_all(False)
        self.assertEqual(rc, 0)
        self.assertEqual([(s[0], s[2], s[3]) for s in seen], [('guide', None, 'boot'), ('drive', 'town4', None)])
        self.assertEqual(lines, dict(boot='PASS', guide='PASS', drive='PASS'))

    def test_dead_drive_keeps_boot_and_guide(self):
        rc, _, lines = self.run_all(True)
        self.assertEqual(rc, 1)
        self.assertEqual(lines, dict(boot='PASS', guide='PASS', drive='FAIL'))


class LoadsGate(unittest.TestCase):
    """`loads` (queue-job-combining): one line per load; a crash in load 2 FAILs 2, and load 3 is 'not run'."""
    def test_per_load_lines(self):
        import argparse, contextlib, io, tempfile
        d = tempfile.mkdtemp()
        class FakeGame:
            out, log, i, alive_ = d, '', 0, True
            def wait_ready(self, t): return True
            def alive(self): return self.alive_
            def log_text(self): return self.log
            def wait_log(self, needle, t, start=0): return needle in self.log[start:]
            def ctl(self, text, timeout=30):
                if text == 'cmd map_restart':
                    self.i += 1
                    self.log += 'player in a match\n' + ('] [error] Guest access violation at 1\n' if self.i == 1 else '')
                    if self.i == 1: self.alive_ = False
                return 'ok'
            def shot(self, name):
                p = os.path.join(d, name); open(p, 'w').write(name); return p, (50, 50)
            def stop(self): pass
        G = FakeGame(); G.log = 'player in a match\n'
        a = argparse.Namespace(game='bo2', gate='loads', out=d, reps=3, until='player in a match', reload='cmd map_restart',
                               savepoint=None, rewind=False, save_at=None, secs=0, ready_timeout=1)
        with contextlib.redirect_stdout(io.StringIO()):
            rc = gate.g_loads(a, G)
        got = open(os.path.join(d, 'loads.txt')).read().splitlines()
        self.assertEqual(rc, 1)
        self.assertEqual([l.split()[0] for l in got], ['PASS', 'FAIL', 'FAIL'])
        self.assertIn('not run', got[2])
        self.assertIn('2 of 3 loads failed', open(os.path.join(d, 'gate.txt')).read())
