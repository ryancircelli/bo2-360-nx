import math, struct, unittest
import forza_drive as fd


class FakeMem:
    def __init__(self, car):
        self.car, self.cmds = car, []

    def peek(self, addr, n):
        return self.car

    def many(self, cmds):
        self.cmds += cmds
        return ['ok'] * len(cmds)


def car_bytes(pos, fwd, right, speed):
    return struct.pack('>20f', *pos, 1, *fwd, 0, *right, 0, *(speed * c for c in fwd), 0, speed, 10, 0, 5000)


def driver(pts, car):
    d = fd.Driver.__new__(fd.Driver)
    d.mem, d.log, d.ptr = FakeMem(car), lambda *a: None, 0x40000000
    d.route = type('R', (), dict(pts=pts, count=len(pts), cmds=lambda self, n: [], take=lambda self, r: None))()
    d.car = fd.parse_car(car) if car else None
    d.idx, d.sent, d.stuck_since, d.reverse_until = None, {}, None, 0
    return d


class DriverTest(unittest.TestCase):
    def test_parse(self):
        c = fd.parse_car(car_bytes((1, 2, 3), (1, 0, 0), (0, 0, -1), 20))
        self.assertEqual((c['pos'], c['speed'], c['dist'], c['length']), ((1, 2, 3), 20, 10, 5000))

    def test_steers_toward_route_on_the_right(self):
        # facing +x with right = -z (the game's frame); the road lies 5 m to the right
        pts = [(2.0 * i, 0, -5.0) for i in range(200)]
        s = driver(pts, car_bytes((0, 0, 0), (1, 0, 0), (0, 0, -1), 10)).step()
        self.assertGreater(s['steer'], 0.2)
        pts = [(2.0 * i, 0, 5.0) for i in range(200)]
        self.assertLess(driver(pts, car_bytes((0, 0, 0), (1, 0, 0), (0, 0, -1), 10)).step()['steer'], -0.2)

    def test_slows_for_a_hairpin(self):
        straight = [(2.0 * i, 0, 0) for i in range(200)]
        hair = [(2.0 * i, 0, 0) for i in range(40)] + [(80 + 10 * math.sin(a / 10), 0, 10 - 10 * math.cos(a / 10)) for a in range(1, 32)]
        hair += [(80 - 2.0 * i, 0, 20) for i in range(100)]
        self.assertEqual(driver(straight, b'').target_speed(0, 30), fd.Driver.V_MAX)
        self.assertLess(driver(hair, b'').target_speed(20, 30), 25)

    def test_only_changed_commands_are_sent(self):
        d = driver([], b'')
        self.assertEqual(d.send(['stick l 0.1 0', 'trigger r 1']), ['stick l 0.1 0', 'trigger r 1'])
        self.assertEqual(d.send(['stick l 0.1 0', 'trigger r 0.5']), ['trigger r 0.5'])

    def test_pick_player_is_the_car_the_others_point_at(self):
        race = [0x1000, 0x1200, 0x1400, 0x1600]   # player 0x1400; one decoy with another race length
        cars = [(a, 0, 5479.6) for a in race] + [(0x3000, 0, 2619.0)]
        mem = {a - 0x110 + 0x88: 0x1400 - 0x10 for a in race}
        mem[0x3000 - 0x110 + 0x88] = 0x3000 - 0x10
        self.assertEqual(fd.pick_player(cars, mem.get), 0x1400)
        self.assertIsNone(fd.pick_player(cars[:2], mem.get))   # too few votes


if __name__ == '__main__':
    unittest.main()
