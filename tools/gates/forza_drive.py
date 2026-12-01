"""Closed-loop race driver for Forza Horizon 1 (fh1_recomp, origin/main f347510f builds and later until the exe moves).

Reads the player car and the race route from guest memory with the live `peek` command and steers along the route
(pure pursuit) with a curvature speed limit. Works for any FH1 race: the route is the game's own race path.

Guest layout (found 12-01 from save-point diffs, reports/fh1-soak-autodrive.md):
  u32 [PLAYER_PTR] -> car object C (only in some boots; else find_player scans a save point, see there):  C+0x590 pos xyz1, +0x5a0 forward, +0x5b0 right, +0x5c0 velocity (m/s),
                                     +0x5d0 [speed m/s, race distance m (negative on the grid), ?, race length m]
  u32 [ROUTE_PTR] -> R; u32 [R+0x70] -> header H 'OWTM': u32 H+0x10 point count, u32 H+0x18 -> points, 48 bytes each,
                                     xyz floats first, ~2 m apart, start to past the finish.
Stick +X turns toward the right vector; trigger r = throttle, l = brake/reverse.
"""
import math
import os
import re
import struct
import time
import uuid

PLAYER_PTR = 0x83486460   # shortcut: static addresses of this exe; a rebuild that moves .data needs a re-find (scratch find_car/chain scripts)
ROUTE_PTR = 0x834867d8


class Mem:
    """Guest memory and pad input through a Game's control folder; several requests per round trip."""

    def __init__(self, G):
        self.G = G

    def many(self, cmds, timeout=10):
        stems = []
        for c in cmds:
            s = uuid.uuid4().hex
            tmp = os.path.join(self.G.control, s + '.tmp')
            open(tmp, 'w').write(c + '\n')
            os.replace(tmp, os.path.join(self.G.control, s + '.req'))
            stems.append(s)
        out = [None] * len(stems)
        end = time.monotonic() + timeout
        while time.monotonic() < end and None in out:
            for i, s in enumerate(stems):
                p = os.path.join(self.G.control, s + '.reply')
                if out[i] is None and os.path.exists(p):
                    out[i] = open(p).read().strip()
                    os.unlink(p)
            if None in out:
                if not self.G.alive():
                    break
                time.sleep(0.01)
        return [o or '' for o in out]

    @staticmethod
    def hexbytes(reply):
        return bytes.fromhex(reply[3:]) if reply.startswith('ok ') else None

    def peek(self, addr, n):
        return self.hexbytes(self.many([f'peek {addr:x} {n}'])[0])

    def u32(self, addr):
        b = self.peek(addr, 4)
        return struct.unpack('>I', b)[0] if b else None


def parse_car(b):
    f = struct.unpack('>20f', b[:80])
    return dict(pos=f[0:3], fwd=f[4:7], right=f[8:11], vel=f[12:15], speed=f[16], dist=f[17], length=f[19])


class Route:
    def __init__(self, mem):
        r = mem.u32(ROUTE_PTR)
        h = mem.u32(r + 0x70) if r else None
        hdr = mem.peek(h, 0x1c) if h else None
        if not hdr or hdr[:4] != b'OWTM':
            raise RuntimeError(f'no OWTM route header (route ptr {r and hex(r)}, header {h and hex(h)})')
        self.count, self.data = struct.unpack('>I', hdr[0x10:0x14])[0], struct.unpack('>I', hdr[0x18:0x1c])[0]
        self.mem, self.pts = mem, []

    def cmds(self, upto):
        """Peeks for the points up to index upto (5 per peek, at most 4 per tick so a control tick stays short)."""
        upto, out, i = min(upto, self.count), [], len(self.pts)
        while i < upto and len(out) < 4:
            n = min(5, self.count - i)
            out.append(f'peek {self.data + 48 * i:x} {48 * n - 36}')
            i += n
        return out

    def take(self, replies):
        for rep in replies:
            b = Mem.hexbytes(rep)
            if b is None:
                raise RuntimeError('route peek failed: ' + rep[:80])
            for k in range(0, len(b) - 8, 48):
                self.pts.append(struct.unpack_from('>3f', b, k))

    def fill(self, upto):
        while len(self.pts) < min(upto, self.count):
            self.take(self.mem.many(self.cmds(upto)))


def wrap(a):
    return (a + math.pi) % (2 * math.pi) - math.pi


def scan_cars(path):
    """Car state blocks in a REXSP2 save point (sdk/src/system/savepoint_file.cpp) by layout: pos xyz 1.0, unit forward and
    right vectors, race distance <= race length. -> (cars [(addr, dist, length)], u32 reader). Plain Python, ~1 s."""
    import mmap
    with open(path, 'rb') as fh:
        mm = mmap.mmap(fh.fileno(), 0, access=mmap.ACCESS_READ)
    if not mm[:6] == b'REXSP2':
        raise RuntimeError(f'{path} is not a save point')
    p = 8 + 4 + 16 + 4
    n, = struct.unpack_from('<I', mm, p); p += 4
    for _ in range(n):
        p += 4 + struct.unpack_from('<I', mm, p)[0]
    n, = struct.unpack_from('<I', mm, p); p += 4
    for _ in range(n):
        p += 16 + 8 * struct.unpack_from('<IIII', mm, p)[3]
    n, = struct.unpack_from('<I', mm, p); p += 4
    regs = []
    for _ in range(n):
        space, base, size, _prot = struct.unpack_from('<IIII', mm, p); p += 16
        regs.append((space, base, size, p)); p += size
    regs = [r for r in regs if r[0] == 0]
    cars = []
    for _, base, size, off in regs:
        if base >= 0x80000000:
            continue
        i = mm.find(b'\x3f\x80\x00\x00', off, off + size)
        while i >= 0:
            e = i - 12
            if (e - off) % 4 == 0 and off <= e and e + 80 <= off + size:
                f = struct.unpack_from('>20f', mm, e)
                if (abs(f[4] ** 2 + f[5] ** 2 + f[6] ** 2 - 1) < 2e-3 and abs(f[8] ** 2 + f[9] ** 2 + f[10] ** 2 - 1) < 2e-3
                        and 100 < f[19] < 1e5 and -1000 < f[17] <= f[19] and any(f[0:3])):
                    cars.append((base + e - off, f[17], f[19]))
            i = mm.find(b'\x3f\x80\x00\x00', i + 4, off + size)

    def u32(a):
        for _, base, size, off in regs:
            if base <= a < base + size - 3:
                return struct.unpack_from('>I', mm, off + a - base)[0]
    return cars, u32


def pick_player(cars, u32):
    """Each race car's block (state - 0x110) holds the player's state - 0x10 at +0x88: the state most race cars (same race
    length) point at is the player. -> player state address (pos) or None."""
    length = {a: round(l, 1) for a, _d, l in cars}
    votes = {}
    for a in length:
        q = (u32(a - 0x110 + 0x88) or 0) + 0x10
        if length.get(q) == length[a]:
            votes[q] = votes.get(q, 0) + 1
    best = max(votes, key=votes.get, default=None)
    return best if best and votes[best] >= 3 else None


def find_player(G, log=print):
    """Write a save point of the running race and find the player's car state in it (the static pointer is boot-dependent)."""
    path = os.path.join(G.out, 'race-start.sp')
    log('find player: save point', G.ctl(f'savepoint file {path}', 180))
    cars, u32 = scan_cars(path)
    a = pick_player(cars, u32)
    log('find player:', len(cars), 'car-like blocks ->', a and hex(a))
    return a


class Driver:
    """step() once per tick; returns the state dict it acted on."""
    A_LAT, A_BRAKE, V_MAX = 6.0, 5.0, 42.0   # m/s^2, m/s^2, m/s: conservative so the RWD loaner stays off the rail

    def __init__(self, G, log=print, car_addr=None):
        self.mem, self.log = Mem(G), log
        self.ptr = car_addr - 0x590 if car_addr else self.mem.u32(PLAYER_PTR)
        car = parse_car(self.mem.peek(self.ptr + 0x590, 80)) if self.ptr else None
        if not car or abs(math.hypot(*car['fwd']) - 1) > 0.05:
            raise RuntimeError(f'player car pointer {self.ptr and hex(self.ptr)} does not look like a car: {car}')
        self.route = Route(self.mem)
        self.route.fill(150)
        self.car = car
        self.idx, self.sent, self.stuck_since, self.reverse_until = None, {}, None, 0
        self.log('driver', hex(self.ptr), 'route', self.route.count, 'points at', hex(self.route.data), 'car', car)

    def nearest(self, x, z):
        pts = self.route.pts
        lo, hi = (0, len(pts)) if self.idx is None else (max(0, self.idx - 30), min(len(pts), self.idx + 80))
        return min(range(lo, hi), key=lambda i: (pts[i][0] - x) ** 2 + (pts[i][2] - z) ** 2)

    def target_speed(self, i, v):
        """Lowest speed the route ahead allows, braking included (heading change over 20 m windows)."""
        pts, vt = self.route.pts, self.V_MAX
        horizon = int((20 + v * v / (2 * self.A_BRAKE)) / 2) + 10
        for k in range(i, min(i + horizon, len(pts) - 11), 3):
            a, b, c = pts[k], pts[k + 5], pts[k + 10]
            h1, h2 = math.atan2(b[2] - a[2], b[0] - a[0]), math.atan2(c[2] - b[2], c[0] - b[0])
            dth = abs(wrap(h2 - h1))
            if dth < 1e-3:
                continue
            seg = math.hypot(c[0] - a[0], c[2] - a[2]) / 2 or 1
            vc = math.sqrt(self.A_LAT * seg / dth)
            s = 2.0 * (k - i)
            vt = min(vt, math.sqrt(vc * vc + 2 * self.A_BRAKE * s))
        return max(vt, 8.0)

    def send(self, cmds):
        """Only the commands whose value changed ('stick l', 'trigger r', 'trigger l' keep their last value)."""
        new = [c for c in cmds if self.sent.get(' '.join(c.split()[:2])) != c]
        self.sent.update((' '.join(c.split()[:2]), c) for c in new)
        return new

    def step(self):
        """One control tick = one round trip: this tick's pad commands, route points still missing, and the car state
        the next tick acts on."""
        now, car = time.monotonic(), self.car
        (x, _, z), v = car['pos'], car['speed']
        self.idx = i = self.nearest(x, z)
        pts = self.route.pts
        look = max(8.0, min(35.0, 6 + 0.55 * v))
        j = i
        while j < len(pts) - 1 and (pts[j][0] - x) ** 2 + (pts[j][2] - z) ** 2 < look * look:
            j += 1
        dx, dz = pts[j][0] - x, pts[j][2] - z
        fx, fz = car['fwd'][0], car['fwd'][2]
        rx, rz = car['right'][0], car['right'][2]
        alpha = math.atan2(dx * rx + dz * rz, dx * fx + dz * fz)
        steer = max(-1.0, min(1.0, 1.3 * alpha))
        vt = self.target_speed(i, v)
        thr, brk, err = 0.0, 0.0, vt - v
        if err > 3:
            thr = 1.0
        elif err > 0:
            thr = 0.4 + 0.2 * err
        elif err < -2:
            brk = min(1.0, -err / 6)
        # RWD on a low-grip launch: full throttle at walking pace or with lock on is a burnout or a spin
        vx, vz = car['vel'][0], car['vel'][2]
        slip = abs(math.atan2(vx * rx + vz * rz, vx * fx + vz * fz)) if v > 3 else 0.0
        thr = min(thr, 0.45 + v / 25) * (1 - 0.6 * abs(steer))
        if slip > 0.25 or abs(alpha) > 0.8:
            thr = min(thr, 0.25)
        # stuck on a rail or a wall: back off with the wheel turned the other way, then go again
        if thr > 0 and v < 1.5 and now > self.reverse_until:
            self.stuck_since = self.stuck_since or now
            if now - self.stuck_since > 3:
                self.reverse_until, self.stuck_since = now + 2.5, None
                self.log('stuck at', round(car['dist']), 'reversing')
        else:
            self.stuck_since = None
        if now < self.reverse_until:
            thr, brk, steer = 0.0, 1.0, -steer
        cmds = self.send([f'stick l {round(steer, 2)} 0', f'trigger r {round(thr, 2)}', f'trigger l {round(brk, 2)}'])
        fill = self.route.cmds(i + 250) if len(pts) < min(i + 250, self.route.count) else []
        reps = self.mem.many(cmds + fill + [f'peek {self.ptr + 0x590:x} 80'])
        self.route.take(reps[len(cmds):len(cmds) + len(fill)])
        b = Mem.hexbytes(reps[-1])
        if b:
            self.car = parse_car(b)
        return dict(car, idx=i, alpha=round(alpha, 3), slip=round(slip, 2), steer=round(steer, 2), vt=round(vt, 1),
                    thr=round(thr, 2), brk=round(brk, 2))

    def release(self):
        self.mem.many(['stick l off', 'trigger r off', 'trigger l off'])


def drive_race(G, log=print, timeout=900, tick=0.02, timescale=None, trace=None):
    """Drive until the race distance reaches the race length; timescale < 1 slows the guest so a slow control channel
    keeps up. trace = path, one line per tick. -> dict(finished, dist, length, secs, max_speed, ticks_per_s, reversals)."""
    end, car_addr = time.monotonic() + 90, None
    while True:   # the race HUD can show a few seconds before the car state and route are filled in
        try:
            d = Driver(G, log, car_addr)
            break
        except RuntimeError as e:
            if time.monotonic() > end or not G.alive():
                raise
            log('waiting for car/route:', str(e)[:80])
            if 'car' in str(e) and not car_addr and time.monotonic() > end - 80:
                car_addr = find_player(G, log) or car_addr   # static pointer stale for 10 s: find the car in a save point
            time.sleep(2)
    if timescale:
        log('timescale', G.ctl(f'timescale {timescale}'))
    tr = open(trace, 'a', buffering=1) if trace else None
    t0 = time.monotonic()
    last_log, best, top, car, n, rev = 0, -1e9, 0.0, None, 0, 0
    frozen, same_since, prev = False, time.monotonic(), None
    while time.monotonic() - t0 < timeout and G.alive():
        was = d.reverse_until
        car = d.step()
        # a running race never repeats the car state exactly (the clock, physics jitter): 45 s identical = the game froze
        key = (car['pos'], car['vel'])
        same_since = same_since if key == prev else time.monotonic()
        prev = key
        if time.monotonic() - same_since > 45:
            frozen = True
            log('FROZEN: car state identical for 45 s at', round(car['dist'], 1), 'm')
            break
        n, rev = n + 1, rev + (d.reverse_until != was)
        best, top = max(best, car['dist']), max(top, car['speed'])
        if tr:
            tr.write(' '.join(str(round(v, 3)) for v in (time.monotonic() - t0, car['pos'][0], car['pos'][2], car['speed'], car['dist'],
                                                         car['idx'], car['alpha'], car['slip'], car['steer'], car['thr'], car['brk'])) + '\n')
        if time.monotonic() - last_log > 5:
            last_log = time.monotonic()
            log('drive', {k: (round(v, 1) if isinstance(v, float) else v) for k, v in car.items() if k not in ('fwd', 'right', 'vel', 'pos')})
        if car['length'] > 0 and car['dist'] >= car['length']:
            break
        time.sleep(tick)
    d.release()
    if timescale:
        G.ctl('timescale 1')
    secs = time.monotonic() - t0
    fin = bool(car) and car['length'] > 0 and car['dist'] >= car['length']
    return dict(finished=fin, dist=round(best, 1), length=car and round(car['length'], 1), secs=round(secs, 1),
                max_speed=round(top, 1), ticks_per_s=round(n / max(secs, 1e-6), 1), reversals=rev, frozen=frozen)


# Menu path from the soak seed (seeds/fh1: resumes in the world at the G-Shock Super Sprint sign) into the race:
# title -> single player -> sign (x) -> event card -> car select -> START RACE menu -> grid. (regex on OCR text, button)
ENTRY = [
    (r'START RACE', 'a', 'start-race-menu'),
    (r'CAR SELECT', 'a', 'car-select'),
    (r'ENTER EVENT|FESTIVAL RACE', 'a', 'event-card'),
    (r'SIGN UP|SIGN ME UP|SUPER SPRINT', 'x', 'sign'),
    (r'SINGLE PLAYER', 'a', 'single-player'),
    (r'PRESS START', 'start', 'title'),
]


def enter_race(G, recognize, log=print, timeout=900, rules=ENTRY):
    """Press through the menus by OCR until the race HUD (PLACE + PROGRESS) shows. -> list of milestones seen, or None."""
    end, n, seen, last, same = time.monotonic() + timeout, 0, [], None, 0
    while time.monotonic() < end and G.alive():
        n += 1
        png, _ = G.shot(f'enter-{n:04d}')
        text = ' '.join(w['text'] for w in recognize(png)) if png else ''
        if re.search(r'PLACE', text) and re.search(r'PROGRESS', text) and 'START RACE' not in text:
            log('race HUD', png)
            return seen + ['race']
        rule = next((r for r in rules if re.search(r[0], text, re.I)), None)
        if rule:
            log('menu', rule[2], G.ctl(f'press {rule[1]}'))
            seen.append(rule[2])
            time.sleep(3)
        else:   # a screen that waits for A (loading tips end with one)
            same = same + 1 if text == last else 0
            if same >= 10 and text:
                G.ctl('press a')
                same = 0
            time.sleep(2)
        last = text
    return None
