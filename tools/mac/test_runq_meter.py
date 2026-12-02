import importlib.util, importlib.machinery, signal, sys, unittest
from pathlib import Path
from unittest.mock import patch
loader = importlib.machinery.SourceFileLoader('runq_meter_t', sys.argv.pop(1) if len(sys.argv) > 1 else 'runq')
q = importlib.util.module_from_spec(importlib.util.spec_from_loader(loader.name, loader)); loader.exec_module(q)


def P(pid, ppid, cpu, el=1, exe='bo2zm'):
    return {'pid': pid, 'ppid': ppid, 'state': 'S', 'exe': exe, 'cpu_s': cpu, 'elapsed_s': el, 'command': exe}


class Meter(unittest.TestCase):
    def run_ticks(self, snaps, host_busy):
        """snaps: per-tick process lists; host_busy: cores busy per 1 s tick. Returns the meter summary."""
        d = object.__new__(q.Daemon); d.c = {}; d.protected_pids = set(); d.log = lambda *a: None
        j = {'proc': type('X', (), {'pid': 1})(), 'job': {'id': 'x'}}
        clock = iter(range(0, 1000)); busy = iter([None] + host_busy)
        with patch.object(q.time, 'monotonic', lambda: float(next(clock))), patch.object(q, 'host_cpu_ticks', lambda: 0), \
                patch.object(q, 'busy_cores', lambda a, b, dt: next(busy)), patch.object(q, 'read_gauges', lambda: {}), \
                patch.object(q, 'is_freezable_heavy', lambda p: False):
            for s in snaps:
                q.PROCESS_SNAPSHOT = s
                d.meter_tick(j)
        return j['meter']['obj'].summary()

    def test_relaunched_children_are_game_cpu(self):
        # the game burns 3 cores in a child that is relaunched every tick (new pid each time); nothing else runs
        snaps = [[P(1, 0, 0)]] + [[P(1, 0, 0), P(100 + i, 1, 3.0, el=1)] for i in range(10)]
        s = self.run_ticks(snaps, [3.0] * 10)
        self.assertAlmostEqual(s['outside_cpu_s'], 0, delta=0.5)
        self.assertAlmostEqual(s['game_cpu_s'], 30, delta=1)

    def test_lagging_snapshot_not_lost(self):
        # snapshot lags one tick: tick1 shows nothing for the game, tick2 shows both seconds
        snaps = [[P(1, 0, 0), P(2, 1, 0)], [P(1, 0, 0), P(2, 1, 0)], [P(1, 0, 0), P(2, 1, 2.0)]]
        s = self.run_ticks(snaps, [1.0, 1.0])
        self.assertAlmostEqual(s['outside_cpu_s'], 0, delta=0.01)

    def test_real_outside_still_counted(self):
        snaps = [[P(1, 0, 0), P(9, 0, 0, exe='mds')]] + [[P(1, 0, 0), P(9, 0, 2.0 * i, exe='mds')] for i in range(1, 6)]
        s = self.run_ticks(snaps, [2.0] * 5)
        self.assertAlmostEqual(s['outside_cpu_s'], 10, delta=0.1)

    def test_daemon_helper_cpu_not_outside(self):
        # ps/sysctl children of the daemon die between snapshots; their rusage (run_tool) is not outside load
        snaps = [[P(1, 0, 0)]] * 6
        cpu = iter(range(0, 100))
        orig = q.TOOL_CPU_S[0]
        def ticks_with_tool():
            q.TOOL_CPU_S[0] += 0.5
        with patch.object(q, 'process_descendants', lambda *a: set()):
            d = object.__new__(q.Daemon); d.c = {}; d.protected_pids = set(); d.log = lambda *a: None
            j = {'proc': type('X', (), {'pid': 1})(), 'job': {'id': 'x'}}
            clock = iter(range(0, 1000)); busy = iter([None] + [0.5] * 5)
            with patch.object(q.time, 'monotonic', lambda: float(next(clock))), patch.object(q, 'host_cpu_ticks', lambda: 0), \
                    patch.object(q, 'busy_cores', lambda a, b, dt: next(busy)), patch.object(q, 'read_gauges', lambda: {}), \
                    patch.object(q, 'is_freezable_heavy', lambda p: False):
                for s in snaps:
                    q.PROCESS_SNAPSHOT = s
                    ticks_with_tool()
                    d.meter_tick(j)
            self.assertAlmostEqual(j['meter']['obj'].summary()['outside_cpu_s'], 0, delta=0.1)
        q.TOOL_CPU_S[0] = orig

    def test_bundle_name(self):
        cmd = '/x/BO2 Fix2.app/Contents/MacOS/bo2zm --arg'
        with patch.object(q.subprocess, 'run', lambda *a, **k: type('R', (), {'stdout': f'  5 1 S 1:00 0:01.00 {cmd}\n'})()):
            q.compiler_processes()
        self.assertEqual(q.PROCESS_SNAPSHOT[0]['exe'], 'bo2zm')

    def test_per_job_game_accounting_and_overflow_stop(self):
        procs = [P(10, 1, 0, exe='runq-job'), P(11, 10, 0), P(12, 10, 0), P(13, 10, 0),
                 P(14, 1, 0), P(15, 10, 0)]
        procs[-1]['state'] = 'Z'
        self.assertEqual(q.job_game_pids(procs, 10), [11, 12, 13])
        job = {'job': {'id': 'copies'}, 'proc': type('P', (), {'pid': 10})()}
        self.assertEqual(q.game_slot_usage([job], procs), 3)
        self.assertEqual(q.game_overflow_pids([job], procs, 2), [(13, 'copies')])
        sent = []
        stopped = q.stop_game_overflow([job], procs, 2, kill=lambda pid, sig: sent.append((pid, sig)))
        self.assertEqual(stopped, [(13, 'copies')])
        self.assertEqual(sent, [(13, signal.SIGSTOP)])
        declared = {'job': {'id': 'declared', 'games': 3}, 'proc': type('P', (), {'pid': 20})()}
        self.assertEqual(q.game_slot_usage([declared], procs), 3)


if __name__ == '__main__':
    unittest.main()
