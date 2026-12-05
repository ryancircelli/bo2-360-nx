"""Fake-state simulator for live-session lifetime accounting; never launches a game."""
import importlib.machinery
import importlib.util
import json
import os
from pathlib import Path
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
loader = importlib.machinery.SourceFileLoader('live_session_lifetime_test', str(HERE / 'live_session.py'))
spec = importlib.util.spec_from_loader(loader.name, loader)
live = importlib.util.module_from_spec(spec)
loader.exec_module(live)


class LiveLifetimeSimulation(unittest.TestCase):
    def test_paused_solo_time_does_not_consume_live_lifetime(self):
        with tempfile.TemporaryDirectory() as spool:
            Path(spool, 'state.json').write_text(json.dumps({
                'running': {'1204-live': {'paused_s': 2100}},
            }))
            paused = live.runq_paused_seconds('1204-live', spool)
            self.assertEqual(paused, 2100)
            # The old wall timer killed a 2700 s session here, after only 600 s of active time.
            active = live.live_active_elapsed(0, 0, paused, now=2700)
            self.assertEqual(active, 600)
            self.assertLess(active, 2700)
            self.assertGreater(live.live_active_elapsed(0, 0, paused, now=4801), 2700)

    def test_only_pause_time_after_ready_is_subtracted(self):
        self.assertEqual(live.live_active_elapsed(100, 900, 1200, now=1000), 600)


if __name__ == '__main__':
    unittest.main(verbosity=2)
