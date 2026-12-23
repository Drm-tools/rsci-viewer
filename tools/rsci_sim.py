#!/usr/bin/env python3
"""Sends synthetic RSCI packets by UDP, to try the viewer without a receiver.

Everything it sends is simulated. It needs only the Python standard library and
shares no code with the viewer, so each checks the other's reading of the specs.

  rsci_sim.py                                   AF packets to 127.0.0.1:50000
  rsci_sim.py --pft --fec 3 --loss 5            fragments with FEC, 5 % lost
  rsci_sim.py --control-port 50001              obey commands sent to that port
  rsci_sim.py --mode E --host 239.1.2.3         DRM+ to a multicast group
"""
import argparse
import cmath
import math
import random
import socket
import struct
import time


# ---- checksums and FEC (TS 102 821) ----------------------------------------
def crc(data, width, poly):
    reg = (1 << width) - 1
    for byte in data:
        for i in range(7, -1, -1):
            feedback = (reg >> (width - 1)) ^ ((byte >> i) & 1)
            reg = (reg << 1) & ((1 << width) - 1)
            if feedback:
                reg ^= poly
    return reg ^ ((1 << width) - 1)


def crc16(data):
    return struct.pack(">H", crc(data, 16, 0x1021))


def gf_mul(a, b):
    r = 0
    while b:
        if b & 1:
            r ^= a
        a <<= 1
        if a & 0x100:
            a ^= 0x11D
        b >>= 1
    return r


def make_generator():
    g, root = [1], 1
    for _ in range(48):  # roots a^1 .. a^48
        root = gf_mul(root, 2)
        g = [x ^ gf_mul(y, root) for x, y in zip(g + [0], [0] + g)]
    return g


GENERATOR = make_generator()
TIMES = [[gf_mul(c, x) for c in GENERATOR[1:]] for x in range(256)]


def rs_parity(chunk):
    reg = [0] * 48
    for byte in chunk + bytes(207 - len(chunk)):  # zeros follow the data
        row = TIMES[byte ^ reg[0]]
        reg = [a ^ b for a, b in zip(reg[1:] + [0], row)]
    return bytes(reg)


# ---- framing (TS 102 821) --------------------------------------------------
def tag(name, value, bits=None):
    return name.encode() + struct.pack(">I", len(value) * 8 if bits is None else bits) + value


def af_packet(payload, seq):
    p = b"AF" + struct.pack(">IHBc", len(payload), seq & 0xFFFF, 0x90, b"T") + payload
    return p + crc16(p)


def pft_fragments(af, pseq, mtu, m):
    """m = number of lost fragments that can be recovered; 0 = no FEC."""
    if m == 0:
        size = mtu - 14
        parts = [af[i:i + size] for i in range(0, len(af), size)]
        rs_header = b""
    else:
        chunks = math.ceil(len(af) / 207)
        k = math.ceil(len(af) / chunks)
        pad = chunks * k - len(af)
        data = af + bytes(pad)
        block = b"".join(data[i * k:(i + 1) * k] + rs_parity(data[i * k:(i + 1) * k]) for i in range(chunks))
        size = min(chunks * 48 // (m + 1), mtu - 16)
        if size < 1:
            raise SystemExit("--fec is too large for this packet size")
        count = math.ceil(len(block) / size)
        block += bytes(count * size - len(block))
        parts = [block[i::count] for i in range(count)]
        rs_header = bytes([k, pad])
    out = []
    for i, part in enumerate(parts):
        head = b"PF" + struct.pack(">H", pseq & 0xFFFF) + i.to_bytes(3, "big") + len(parts).to_bytes(3, "big")
        head += struct.pack(">H", (0x8000 if m else 0) | len(part)) + rs_header
        out.append(head + crc16(head) + part)
    return out


# ---- DRM contents (ES 201 980) ---------------------------------------------
class Bits:
    def __init__(self):
        self.s = ""

    def add(self, value, width):
        self.s += format(value & ((1 << width) - 1), "0%db" % width)
        return self

    def bytes(self):
        assert len(self.s) % 8 == 0, len(self.s)
        return int(self.s, 2).to_bytes(len(self.s) // 8, "big")


SERVICES = [  # id, short id, language, data?, descriptor
    (0xE1C221, 0, 5, 0, 1),
    (0xE1C222, 1, 7, 1, 1),
]


def fac(frame, mode_e, occupancy):
    b = Bits().add(0, 1).add([0, 1, 1, 2][frame % 4] if mode_e else [0, 1, 2][frame % 3], 2)
    b.add(mode_e, 1).add(occupancy, 3).add(0, 1).add(0, 2).add(0, 1).add(0b0101, 4).add(0, 3)
    b.add(frame & 1 if mode_e else 0, 1).add(0, 1)
    for service in (SERVICES if mode_e else [SERVICES[frame % 5 == 4]]):
        ident, short, language, is_data, descriptor = service
        b.add(ident, 24).add(short, 2).add(0, 1).add(language, 4).add(is_data, 1).add(descriptor, 5).add(0, 1).add(0, 6)
    if mode_e:
        b.add(0, 4)
    data = b.bytes()
    return data + bytes([crc(data, 8, 0x1D)])


def entity(kind, nibble, body, version=0):
    return Bits().add(len(body), 7).add(version, 1).add(kind, 4).add(nibble, 4).bytes() + body


def multiplex_body(streams):
    return b"".join(Bits().add(a, 12).add(b, 12).bytes() for a, b in streams)


def sdc(superframe, size, streams):
    now = time.time()
    clock = time.gmtime(now)
    mjd = 40587 + int(now // 86400)
    when = Bits().add(mjd, 17).add(clock.tm_hour, 5).add(clock.tm_min, 6).add(0, 2).add(0, 1).add(2, 5)
    first, rest = int(when.s[:4], 2), Bits()
    rest.s = when.s[4:]
    groups = [
        [entity(1, 0 << 2, "Test Rádió".encode()), entity(9, 0, Bits().add(0, 2).add(1, 1).add(1, 2).add(3, 3).add(0, 8).bytes()),
         entity(8, first, rest.bytes())],
        [entity(1, 1 << 2, b"Journaline"), entity(12, 0, b"eng" + b"gb"),
         entity(5, 1 << 2 | 1, Bits().add(1, 1).add(1, 1).add(0, 2).add(0, 1).add(1, 3).add(45, 8).add(0, 5).add(0x44A, 11).bytes())],
        [entity(3, 0b1000, struct.pack(">HHH", 6095, 9545, 15275)), entity(12, 1 << 2, b"deu" + b"de"),
         entity(4, 1, Bits().add(0b1111100, 7).add(6 * 60, 11).add(180, 14).bytes())],
    ]
    body = entity(0, 0b0001, multiplex_body(streams))
    for e in groups[superframe % 3]:
        if len(body) + len(e) <= size:
            body += e
    data = b"\x01" + body + bytes(size - len(body))
    return data + crc16(data)


# ---- measurements (TS 102 349) ---------------------------------------------
def fixed(v):
    return struct.pack(">h", max(-32768, min(32767, round(v * 256))))


def half_db(v):
    return max(0, min(254, round(-2 * v)))


CARRIERS = {  # mode: symbols, repetition, step, k0, kmin, kmax, carrier spacing Hz, occupancy
    "A": (15, 5, 4, 2, -114, 114, 41.667, 3),
    "B": (15, 3, 2, 1, -103, 103, 46.875, 3),
    "C": (20, 2, 2, 1, -69, 69, 68.182, 3),
    "D": (24, 3, 1, 1, -44, 44, 107.143, 3),
    "E": (40, 4, 4, 2, -106, 106, 444.444, 0),
}


class Channel:
    """Two paths: the second one is delayed, and its phase turns slowly."""

    def __init__(self, mode_e):
        self.unit = 1e-6 if mode_e else 1e-3
        self.delay = 40.0 if mode_e else 1.4

    def update(self, t):
        self.t = t
        self.gain = 0.55 + 0.25 * math.sin(t / 7)
        self.phase = 2 * math.pi * 0.08 * t
        self.fade = 6 * math.sin(t / 11)
        self.snr = 24 + self.fade - 6 * self.gain + random.gauss(0, 0.3)
        self.synced = not 45 < t % 60 < 50  # a drop-out once a minute

    def response(self, hz):
        return 1 + self.gain * cmath.exp(1j * (self.phase - 2 * math.pi * hz * self.delay * self.unit))


def pilots(ch, mode):
    symbols, repeat, step, k0, kmin, kmax, spacing, _ = CARRIERS[mode]
    out = bytes([symbols, repeat, 0, 0])
    noise = 10 ** (-ch.snr / 20)
    for s in range(symbols):
        first = next(k for k in range(kmin, kmax + 1) if (k - k0 - step * (s % repeat)) % (step * repeat) == 0)
        cells = []
        for k in range(first, kmax + 1, step * repeat):
            if mode == "D" and k == 0:
                cells.append(0j)
            else:
                cells.append(ch.response(k * spacing) + complex(random.gauss(0, noise), random.gauss(0, noise)))
        peak = max(max(abs(c.real), abs(c.imag)) for c in cells)
        exponent = math.ceil(math.log2(peak * 1.001))
        out += struct.pack(">BBh", len(cells), first - kmin, exponent)
        for c in cells:
            out += struct.pack(">hh", round(c.real * 32767 / 2 ** exponent), round(c.imag * 32767 / 2 ** exponent))
    return out


def spectrum(ch, mode):
    mode_e = mode == "E"
    n, first, step, edge = (101, -50, 1500, 47800) if mode_e else (85, -42, 187.5, 4830)
    out = []
    for i in range(n):
        hz = (first + i) * step
        level = -35 + ch.fade + 20 * math.log10(max(0.02, abs(ch.response(hz)))) if abs(hz) <= edge else -200
        level = 10 * math.log10(10 ** (level / 10) + 10 ** (-7.2)) + random.gauss(0, 0.6)
        out.append(half_db(level))
    return bytes(out)


def impulse(ch):
    scale = 20.0 if ch.unit == 1e-6 else 1.0  # the times must stay below 128
    start, end, n = -2 * scale, 6 * scale, 200
    out = []
    for i in range(n):
        x = start + (end - start) * i / (n - 1)
        p = sum(a * a * math.exp(-((x - d) / (0.09 * scale)) ** 2) for a, d in ((1, 0), (ch.gain, ch.delay)))
        out.append(half_db(10 * math.log10(p + 10 ** -4.5 * random.uniform(0.3, 1.5))))
    return fixed(start) + fixed(end) + bytes(out)


REVISIONS = {  # *ptr of each published version of TS 102 349
    "3.0": (3, 0),  # V1.1.1
    "3.1": (3, 1),  # V1.2.1
    "3.2": (3, 2),  # V1.3.1
    "4.0": (4, 0),  # V3.1.1
    "5.0": (5, 0),  # V4.1.1, V4.1.2, V4.2.1
}


def angle(value, revision):
    """Degrees, minutes, fraction of a minute, as rgps wants them."""
    if value < 0 and revision < (3, 2):  # sign and magnitude: degree - minutes / 60
        degrees, rest = -int(-value), -value - int(-value)
    else:  # the minutes always add
        degrees = math.floor(value)
        rest = value - degrees
    steps = min(round(rest * 60 * 65536), 60 * 65536 - 1)
    return struct.pack(">hBH", degrees, steps >> 16, steps & 0xFFFF)


def statistics(name, frames, values):
    """values: (0-100 percentile, 101 mean or 102 standard deviation, encoded value)"""
    body = bytes([len(values)]) + struct.pack(">H", frames) + b"".join(bytes([s]) + v for s, v in values)
    return tag(name, body)


class Receiver:
    """The settings that RX_CTRL commands change."""

    def __init__(self, a):
        mode_e = a.mode == "E"
        self.frequency = 87500000 if mode_e else 6095000
        self.demodulation = b"drm+" if mode_e else b"drm_"
        self.bandwidth = 100 * 256 if mode_e else 10 * 256
        self.service = 0
        self.active = b"1"
        self.profile = a.profile

    def command(self, packet):
        size = struct.unpack(">I", packet[2:6])[0] if len(packet) >= 12 else -1
        if packet[:2] != b"AF" or len(packet) != size + 12 or crc16(packet[:-2]) != packet[-2:]:
            print("control: bad packet", packet.hex(" "))
            return
        pos = 10
        while pos + 8 <= len(packet) - 2:
            name, bits = packet[pos:pos + 4], struct.unpack(">I", packet[pos + 4:pos + 8])[0]
            value = packet[pos + 8:pos + 8 + (bits + 7) // 8]
            pos += 8 + len(value)
            print("control:", name.decode("latin1"), value.hex(" "), flush=True)
            if name == b"cfre":
                self.frequency = struct.unpack(">I", value)[0]
            elif name == b"cdmo":
                self.demodulation = value
            elif name in (b"cbws", b"cbwg"):
                filters = [int(k * 256) for k in (4.5, 5, 9, 10, 18, 20, 100)]
                wanted = struct.unpack(">h", value)[0]
                if name == b"cbws":
                    self.bandwidth = max([f for f in filters if f <= wanted], default=filters[0])
                else:
                    self.bandwidth = min([f for f in filters if f >= wanted], default=filters[-1])
            elif name == b"cser":
                self.service = value[0]
            elif name == b"cact":
                self.active = value
            elif name == b"cpro":
                self.profile = value[:1].decode("latin1")


def build(frame, t, ch, a, rx=None):
    rx = rx or Receiver(a)
    mode_e = a.mode == "E"
    occupancy = CARRIERS[a.mode][7]
    streams = [(0, 1155), (0, 90)]
    ok = ch.synced and rx.active == b"1" and rx.demodulation.startswith(b"drm")
    n = lambda name, value: tag(name, value if ok else b"")
    clock = time.time()
    c = time.gmtime(clock)
    revision = REVISIONS[a.revision]
    out = tag("*ptr", b"RSCI" + struct.pack(">HH", *revision))
    if revision == (3, 0) and rx.profile in "AD":
        out += tag("*ptr", b"DMDI" + struct.pack(">HH", 0, 0))
    out += tag("dlfc", struct.pack(">I", frame))
    out += tag("rpro", rx.profile.encode())
    out += tag("fmjd", struct.pack(">II", 40587 + int(clock // 86400), int(clock % 86400 * 10000)))
    out += tag("rinf", b"sim_010100000001") + tag("ract", rx.active)
    out += tag("rdmo", rx.demodulation) + tag("rfre", struct.pack(">I", rx.frequency))
    out += tag("rbw_", struct.pack(">H", rx.bandwidth)) + tag("rser", bytes([rx.service]))
    out += tag("rdbv", b"".join(fixed(38 + ch.fade - (0 if ok else 30) + random.gauss(0, 0.4)) for _ in range(4)))
    out += tag("rsta", bytes([0 if ok else 1] * 4))
    if revision >= (3, 2):
        out += tag("ralc", b"\xff")  # all eight commands
    if revision >= (4, 0):
        out += n("rsnr", fixed(ch.snr))
    out += n("rwmf", fixed(ch.snr - 0.8)) + n("rwmm", fixed(ch.snr - 1.6)) + n("rmer", fixed(ch.snr - 3))
    delay = ch.delay * (0.2 + ch.gain)
    out += n("rdel", b"".join(bytes([p]) + struct.pack(">H", round(delay * f * 256)) for p, f in ((90, 1), (95, 1.25), (99, 1.6))))
    out += n("rdop", struct.pack(">H", round((0.35 + 0.2 * math.sin(t / 5)) * 256)))
    if not mode_e or frame % 2 == 0:
        bad = [random.random() < max(0, (17 - ch.snr) / 12) for _ in range(a.audio_units)]
        flags = "".join(str(int(b)) for b in bad).ljust(40, "0")
        out += n("rafs", bytes([a.audio_units]) + int(flags, 2).to_bytes(5, "big"))
    out += n("robm", bytes(["ABCDE".index(a.mode)]))
    if rx.profile != "B":
        super_frame = 4 if mode_e else 3
        out += n("fac_", fac(frame, mode_e, occupancy)) + n("sdci", b"\x01" + multiplex_body(streams))
        out += tag("sdc_", sdc(frame // super_frame, 70, streams) if ok and frame % super_frame == 0 else b"")
    if rx.profile in "ADG":
        out += tag("rpsd", spectrum(ch, a.mode))
        if revision >= (3, 2):
            out += n("rpir", impulse(ch))
    if rx.profile in "AD":
        if revision >= (3, 2):
            hertz = struct.pack(">hB", 1000, 0x80)
            out += n("rnic", b"" if mode_e else hertz + fixed(6) + fixed(-20.5))
            out += n("rnip", b"" if mode_e else hertz + fixed(-9.5))
        out += tag("rgps", bytes([1, 9]) + angle(a.latitude, revision) + angle(a.longitude, revision)
                   + struct.pack(">hBBBBHBBHH", 110, 0, c.tm_hour, c.tm_min, c.tm_sec, c.tm_year, c.tm_mon, c.tm_mday, 0, 0xFFFF))
        if ok:
            for i, (x, y) in enumerate(streams):
                out += tag("str%d" % i, random.randbytes(x + y))
    if rx.profile == "G":
        three = lambda low, mean, high: [(0, low), (101, mean), (100, high)]
        out += statistics("xmer", 25, three(fixed(ch.snr - 6), fixed(ch.snr - 3), fixed(ch.snr - 1)))
        out += statistics("xdbv", 25, three(fixed(30), fixed(35.5), fixed(40)))
        out += statistics("xpsd", 25, three(*(spectrum(ch, a.mode) for _ in range(3))))
        out += tag("rsst", struct.pack(">HHHH", 25, 24, 23, 8)) + tag("rast", struct.pack(">HH", 250, 240))
    if rx.profile == "D":
        out += n("rpil", pilots(ch, a.mode))
    return out


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--host", default="127.0.0.1")
    p.add_argument("--interface", help="local address of the interface for multicast")
    p.add_argument("--port", type=int, default=50000)
    p.add_argument("--control-port", type=int, help="receive RX_CTRL commands on this port")
    p.add_argument("--mode", choices="ABCDE", default="B", help="robustness mode")
    p.add_argument("--profile", choices="ABCDG", default="D", help="RSCI profile")
    p.add_argument("--revision", choices=REVISIONS, default="5.0", help="RSCI revision")
    p.add_argument("--audio-units", type=int, default=10, help="audio units per super frame, up to 40")
    p.add_argument("--latitude", type=float, default=47.4917)
    p.add_argument("--longitude", type=float, default=19.0375)
    p.add_argument("--pft", action="store_true", help="send PFT fragments instead of whole AF packets")
    p.add_argument("--fec", type=int, default=0, metavar="M", help="with --pft: allow the loss of M fragments per packet")
    p.add_argument("--mtu", type=int, default=1400, help="largest fragment including its header")
    p.add_argument("--loss", type=float, default=0, metavar="PERCENT", help="drop this share of the datagrams")
    p.add_argument("--count", type=int, default=0, help="stop after this many frames")
    p.add_argument("--speed", type=float, default=1, help="send faster than real time")
    p.add_argument("--start", type=float, default=0, help="start time of the simulated channel in seconds")
    a = p.parse_args()

    if a.mode == "E" and REVISIONS[a.revision] < (4, 0):
        p.error("mode E needs --revision 4.0 or later")
    if a.profile == "G" and REVISIONS[a.revision] < (3, 2):
        p.error("profile G needs --revision 3.2 or later")
    if not 1 <= a.audio_units <= 40:
        p.error("--audio-units must be 1 to 40")
    if a.mtu < 64:
        p.error("--mtu must be at least 64")
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_TTL, 1)
    if a.interface:
        s.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_IF, socket.inet_aton(a.interface))
    rx = Receiver(a)
    control = None
    if a.control_port:
        control = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        control.bind(("", a.control_port))
        control.setblocking(False)
    period = 0.1 if a.mode == "E" else 0.4
    ch = Channel(a.mode == "E")
    begin = time.monotonic()
    frame = 0
    while not a.count or frame < a.count:
        while control:
            try:
                rx.command(control.recv(2048))
            except BlockingIOError:
                break
        ch.update(a.start + frame * period)
        if rx.profile == "0":  # output switched off
            frame += 1
            time.sleep(max(0, begin + frame * period / a.speed - time.monotonic()))
            continue
        packet = af_packet(build(frame, a.start + frame * period, ch, a, rx), frame)
        for datagram in (pft_fragments(packet, frame, a.mtu, a.fec) if a.pft else [packet]):
            if random.uniform(0, 100) >= a.loss:
                s.sendto(datagram, (a.host, a.port))
        frame += 1
        time.sleep(max(0, begin + frame * period / a.speed - time.monotonic()))


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        pass
