import importlib.util
import importlib.machinery
import signal
import sys
import unittest
from unittest.mock import patch

loader = importlib.machinery.SourceFileLoader('runq_games_cap_t', sys.argv.pop(1) if len(sys.argv) > 1 else 'runq')
q = importlib.util.module_from_spec(importlib.util.spec_from_loader(loader.name, loader))
loader.exec_module(q)


class GameCap(unittest.TestCase):
    def test_process_count_is_per_job_tree(self):
        procs = [
            {'pid': 10, 'ppid': 1, 'exe': 'runq-job', 'command': 'runq-job'},
            {'pid': 11, 'ppid': 10, 'exe': 'sh', 'command': 'sh -c game'},
            {'pid': 12, 'ppid': 11, 'exe': 'bo2zm', 'command': '/tmp/bo2zm', 'state': 'S'},
            {'pid': 13, 'ppid': 10, 'exe': 'ac1', 'command': '/tmp/ac1', 'state': 'S'},
            {'pid': 20, 'ppid': 1, 'exe': 'bo2zm', 'command': '/tmp/external-bo2zm', 'state': 'S'},
            {'pid': 21, 'ppid': 10, 'exe': 'bo2zm', 'command': '/tmp/zombie', 'state': 'Z'},
        ]
        with patch.object(q, 'is_game_proc', side_effect=lambda p: p['exe'] in ('bo2zm', 'ac1', 'Need for Speed Hot Pursuit')):
            self.assertEqual(q.job_game_pids(procs, 10), [12, 13])

    def test_admission_uses_declared_weight(self):
        self.assertEqual(q.game_reservation({'id': 'old-job'}), 1)
        self.assertEqual(q.game_reservation({'id': 'multi', 'games': 3}), 3)
        self.assertTrue(q.game_slots_admit(1, 3, 4))
        self.assertFalse(q.game_slots_admit(2, 3, 4))
        self.assertFalse(q.game_slots_admit(0, 5, 4))

    def test_live_overflow_charges_observed_games(self):
        procs = [{'pid': 10, 'ppid': 1, 'exe': 'runq-job', 'command': 'runq-job'}]
        procs.extend({'pid': pid, 'ppid': 10, 'exe': 'bo2zm', 'command': '/tmp/bo2zm', 'state': 'R'}
                     for pid in (101, 102, 103, 104))
        job = {'job': {'id': 'multi'}, 'proc': type('P', (), {'pid': 10})()}
        self.assertEqual(q.game_slot_usage([job], procs), 4)
        self.assertEqual(q.game_overflow_pids([job], procs, 3), [(104, 'multi')])
        reserved = {'job': {'id': 'declared', 'games': 3}, 'proc': type('P', (), {'pid': 10})()}
        self.assertEqual(q.game_slot_usage([reserved], procs[:1]), 3)

    def test_undeclared_copies_are_sigstopped(self):
        sent = []
        procs = [{'pid': 10, 'ppid': 1, 'exe': 'runq-job', 'command': 'runq-job'}]
        procs.extend({'pid': pid, 'ppid': 10, 'exe': 'bo2zm', 'command': '/tmp/bo2zm', 'state': 'R'}
                     for pid in (11, 12, 13, 14))
        job = {'job': {'id': 'multi'}, 'proc': type('P', (), {'pid': 10})()}
        stopped = q.stop_game_overflow([job], procs, 2, kill=lambda pid, sig: sent.append((pid, sig)))
        self.assertEqual(stopped, [(14, 'multi'), (13, 'multi')])
        self.assertEqual(sent, [(14, signal.SIGSTOP), (13, signal.SIGSTOP)])


if __name__ == '__main__':
    unittest.main()
