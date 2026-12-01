import importlib.util, importlib.machinery, sys, unittest, time
from unittest.mock import patch
loader = importlib.machinery.SourceFileLoader('runq_cap_t', sys.argv.pop(1) if len(sys.argv) > 1 else 'runq')
q = importlib.util.module_from_spec(importlib.util.spec_from_loader(loader.name, loader)); loader.exec_module(q)


class LivePauseCap(unittest.TestCase):
    def sync(self, cmd):
        """A lane job paused 99999 s (far past lane_pause_max_s) while the window is solo; returns (job, lane_resume calls)."""
        d = object.__new__(q.Daemon); d.log = lambda *a: None
        d.phase = {'phase': 'solo'}
        v = {'lane': True, 'killing': False, 'lane_pids': [1], 'lane_t': time.time(), 'paused_s': 99999.0,
             'job': {'cmd': cmd}, 'proc': type('X', (), {'pid': 1})()}
        d.jobs = {'j': v}
        resumed = []
        d.lane_resume = lambda jid, vv: resumed.append(jid)
        with patch.object(q, 'cfg', lambda: {'lane_pause_max_s': 1800}):
            d.lane_sync()
        return v, resumed

    def test_live_session_stays_in_lane_past_cap(self):
        v, resumed = self.sync(['python3', '/x/live_session.py'])
        self.assertTrue(v['lane']); self.assertEqual(resumed, [])

    def test_ordinary_lane_job_still_demoted(self):
        v, resumed = self.sync(['sleep', '9'])
        self.assertFalse(v['lane']); self.assertEqual(resumed, ['j'])


class OrdWindowIdle(unittest.TestCase):
    # 11-30 runq-ord-window-idle: an empty ordinary window with solos waiting hands over at once when no ordinary job is admissible
    def test_empty_machine_no_admissible_ord_hands_over(self):
        ph, now = q.new_phase('ord', 1000.0), 1001.0
        solo = [{'id': 's'}]
        self.assertEqual(q.phase_step(ph, now, solo, [], True, False, {})['phase'], 'solo')
        self.assertEqual(q.phase_step(ph, now, solo, [{'id': 'o'}], True, False, {})['phase'], 'ord')


if __name__ == '__main__':
    unittest.main()
