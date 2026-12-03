"""SDK pad route environment compatibility."""
import tempfile
from pathlib import Path
import os
import unittest

from gate import route_env


class RouteEnvironment(unittest.TestCase):
    def test_scripted_driver_uses_v011_settings_and_legacy_alias(self):
        with tempfile.TemporaryDirectory() as root:
            route = Path(root, 'route.route')
            route.write_text('players = 1\npad1 = 1-2:a\n')
            env = route_env(str(route))
            script = os.path.abspath(route)
            self.assertEqual(env['REX_HID_VIRTUAL_PAD_SCRIPT'], script)
            self.assertEqual(env['REX_HID_SCRIPT_FILE'], script)
            self.assertEqual(env['REX_HID_DRIVERS'], 'sdl3,script')

    def test_conditional_route_uses_idle_pad_sidecar(self):
        with tempfile.TemporaryDirectory() as root:
            route = Path(root, 'route.json')
            route.write_text('{"format":"gameplay-route-v1","game":"bo1"}')
            env = route_env(str(route))
            script = os.path.abspath(Path(__file__).parent / 'routes' / 'live-pad.route')
            self.assertEqual(env['REX_HID_VIRTUAL_PAD_SCRIPT'], script)
            self.assertEqual(env['REX_HID_SCRIPT_FILE'], script)
            self.assertEqual(env['REX_HID_DRIVERS'], 'sdl3,script')


if __name__ == '__main__':
    unittest.main()
