#!/usr/bin/env python3
"""dv_capture.py -- record what a P25 or NXDN reflector sends, and read it.

Why: ShackBox plays a P25 reflector's calls from published descriptions,
but nobody has published where the voice is in an NXDN reflector's packets,
nor what some bytes of a P25 packet mean. A recording of real calls answers
both: `analyse` finds the numbers and prints the one line the firmware needs
(crates/hsnet/src/nxdn.rs LAYOUT, crates/hsnet/src/p25.rs SEND_PROVEN).

RECORD (listen only):

    python -I tools/dv_capture.py capture nxdn HOST --tg 65000 --call N0CALL
    python -I tools/dv_capture.py capture p25  HOST --call N0CALL

  - Linking shows the call sign you give to the reflector and to whoever
    looks at its page, as any hotspot's does. Use your own.
  - It sends the reflector's own link packet (the poll) every 5 seconds and
    the unlink at the end. Nothing else: no voice, ever.
  - It stops by itself: 10 minutes unless --minutes says otherwise (60 at
    most), Ctrl+C at any time, or when the reflector does not answer.
  - The file has each packet with its time. Your call sign and the
    reflector's address are not in it. The talkers' radio IDs are, as the
    reflector sends them to everyone.
  - Do not have the radio linked to the same reflector at the same time.

  A suitable reflector: a public one that is busy now (a call every minute
  or so), whose page does not ask for registration or forbid listeners.
  Pick it as you would for the radio: DV GW > SETUP > LIST has the
  published ones with address, port and (NXDN) the talk group. One with
  several different talkers in the recording is best.

READ:

    python -I tools/dv_capture.py analyse FILE

  Says what each byte does, tries every place the voice could be, checks
  each against chance, and prints the result: FOUND with the line for the
  firmware, or what is missing (most often: a longer recording). It reads
  only the file; no network.

Python 3 only, nothing to install. How the analysis works: a voice coder's
pitch and loudness change little from one 20 ms frame to the next while
someone talks. So the bits that ARE the pitch, read at the right place, give
a number that moves slowly; read anywhere else, or in shuffled order, they
jump about. The bit order inside a frame is that of our own vocoders
(firmware/src/vocoder/ambe_frame.c and imbe.h). Nothing here was taken from
any reflector's or hotspot's program.
"""

import argparse
import math
import operator
import os
import socket
import sys
import time

PORTS = {"p25": 41000, "nxdn": 41400}
POLL_S = 5.0                # as the radio's own link does
ANSWER_S = 30.0             # no answer for this long: give up
MAX_MINUTES = 60
MAX_BYTES = 40 * 1000 * 1000
MAGIC = "# dv_capture 1"

# --------------------------------------------------------------------------
# recording


def call10(text):
    call = text.strip().upper()
    if not 3 <= len(call) <= 10 or not all(c.isascii() and (c.isalnum() or c in "-/") for c in call):
        raise ValueError("not a call sign: %r" % text)
    if not (any(c.isdigit() for c in call) and any(c.isalpha() for c in call)):
        raise ValueError("not a call sign: %r" % text)
    return call.encode("ascii").ljust(10, b" ")


def poll_packet(net, call, tg):
    return bytes([0xF0]) + call if net == "p25" else b"NXDNP" + call + tg.to_bytes(2, "big")


def unlink_packet(net, call, tg):
    return bytes([0xF1]) if net == "p25" else b"NXDNU" + call + tg.to_bytes(2, "big")


def is_accept(net, data, poll):
    return data[:len(poll)] == poll


def is_link(net, data):
    """a link packet (ours or another's): never written to the file"""
    return data[:1] == b"\xf0" if net == "p25" else data[:5] in (b"NXDNP", b"NXDNU")


def talker(net, data):
    if net == "p25":
        return int.from_bytes(data[1:4], "big") if len(data) == 17 and data[0] == 0x66 else None
    return int.from_bytes(data[5:7], "big") if len(data) == 43 and data[:5] == b"NXDND" else None


def capture(net, host, port, call, tg, minutes, path, say=print, clock=time.monotonic):
    """record for @minutes; the number of packets written, or -1 no answer"""
    poll = poll_packet(net, call, tg)
    try:
        info = socket.getaddrinfo(host, port, type=socket.SOCK_DGRAM)[0]
    except OSError as e:
        say("The address %s can not be found: %s" % (host, e))
        return -1
    n = size = 0
    talkers = set()
    accepted = None
    with socket.socket(info[0], socket.SOCK_DGRAM) as s, open(path, "x", encoding="ascii", newline="\n") as f:
        s.connect(info[4])          # packets of nobody else are taken
        s.settimeout(0.25)
        f.write("%s %s tg %d started %s\n" % (MAGIC, net, tg, time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime())))
        t0 = clock()
        end = t0 + minutes * 60.0
        next_poll = t0
        next_say = t0 + 30.0
        try:
            while clock() < end and size < MAX_BYTES:
                t = clock()
                if t >= next_poll:
                    try:
                        s.send(poll)
                    except OSError:
                        pass
                    next_poll = t + POLL_S
                if t >= next_say:
                    next_say = t + 30.0
                    say("  %3d s: %d packets, %d talkers" % (t - t0, n, len(talkers)))
                if accepted is None and t - t0 > ANSWER_S:
                    say("The reflector does not answer (address, port%s right?)." %
                        (", talk group" if net == "nxdn" else ""))
                    break
                try:
                    data = s.recv(2048)
                except (socket.timeout, OSError):
                    continue        # nothing now, or "port unreachable"
                t = clock()
                if is_accept(net, data, poll):
                    if accepted is None:
                        accepted = t
                        say("Linked. Listening.")
                    continue
                if is_link(net, data) or not data:
                    continue
                line = "%d %s\n" % ((t - t0) * 1000, data.hex())
                f.write(line)
                size += len(line)
                n += 1
                who = talker(net, data)
                if who:
                    talkers.add(who)
        except KeyboardInterrupt:
            say("Stopped.")
        finally:
            for _ in range(2):      # (one may be lost)
                try:
                    s.send(unlink_packet(net, call, tg))
                except OSError:
                    pass
                time.sleep(0.05)
            f.write("# end %d packets\n" % n)
    say("Unlinked.")
    return n if accepted is not None else -1


# --------------------------------------------------------------------------
# reading a recording


def load(path):
    """(net, [(ms, bytes)])"""
    net, out = None, []
    with open(path, encoding="ascii", errors="replace") as f:
        first = f.readline().split()
        if " ".join(first[:3]) != MAGIC or len(first) < 4 or first[3] not in PORTS:
            raise ValueError("%s is not a dv_capture file" % path)
        net = first[3]
        for line in f:
            if line.startswith("#"):
                continue
            part = line.split()
            try:
                if len(part) == 2 and len(part[1]) <= 4096:
                    out.append((int(part[0]), bytes.fromhex(part[1])))
            except ValueError:
                continue            # a damaged line: left out
    return net, out


def median(v):
    v = sorted(v)
    return v[len(v) // 2] if v else 0


REV8 = bytes(int("{:08b}".format(i)[::-1], 2) for i in range(256))


def as_int(data, lsb):
    return int.from_bytes(data.translate(REV8) if lsb else data, "big")


def bits(value, total, first, n):
    return value >> (total - first - n) & ((1 << n) - 1)


def pick(value, total, places):
    r = 0
    for p in places:
        r = r << 1 | (value >> (total - 1 - p) & 1)
    return r


# where the pitch and the loudness are in a frame, top bit first
# (AMBE+2: vocoder/ambe_frame.c B_BITS b0, b2; IMBE: vocoder/imbe.h, b0 and
# the gain's top bits)
CODECS = {
    "ambe": {"bits": 49, "sets": ((0, 1, 2, 3, 37, 38, 39), (8, 9, 10, 11, 36)), "b0_max": 119},
    "imbe": {"bits": 88, "sets": ((0, 1, 2, 3, 4, 5, 85, 86), (6, 7, 8)), "b0_max": 207},
}
# the same AMBE+2 parameters one after the other (b0 7 bits, b1 5, b2 5 ...):
# another order a sender might use
CODECS["ambe-b"] = {"bits": 49, "sets": ((0, 1, 2, 3, 4, 5, 6), (12, 13, 14, 15, 16)), "b0_max": 119}


def smooth(pairs):
    """how much closer the values of each pair are than two values drawn at
    random from all of them would be, in standard errors; 0 when too few"""
    n = len(pairs)
    if n < 30:
        return 0.0
    hist = {}
    for a, b in pairs:
        hist[a] = hist.get(a, 0) + 1
        hist[b] = hist.get(b, 0) + 1
    total = 2.0 * n
    m = m2 = 0.0
    items = list(hist.items())
    for i, (x, cx) in enumerate(items):
        for y, cy in items[i + 1:]:
            w = 2.0 * cx * cy
            d = abs(x - y)
            m += w * d
            m2 += w * d * d
    m /= total * total
    var = m2 / (total * total) - m * m
    if var <= 0:
        return 0.0
    got = sum(abs(a - b) for a, b in pairs) / float(n)
    return (m - got) / math.sqrt(var / n)


def runs(packets, gap_ms):
    """the packets as lists without a gap longer than @gap_ms"""
    out, last = [], None
    for t, d in packets:
        if last is None or t - last > gap_ms:
            out.append([])
        out[-1].append(d)
        last = t
    return out


def score(run_ints, total, first, codec, step=1):
    """the pitch's and the loudness's smoothness at bit @first"""
    c = CODECS[codec]
    n = c["bits"]
    pairs = [[] for _ in c["sets"]]
    for r in run_ints:
        for a, b in zip(r, r[step:]):
            x, y = bits(a, total, first, n), bits(b, total, first, n)
            if x == y:
                continue            # the same frame again: silence, or padding
            px, py = pick(x, n, c["sets"][0]), pick(y, n, c["sets"][0])
            if px > c["b0_max"] or py > c["b0_max"]:
                continue            # not a voice frame's pitch
            pairs[0].append((px, py))
            for k, s in enumerate(c["sets"][1:], 1):
                pairs[k].append((pick(x, n, s), pick(y, n, s)))
    z = [smooth(p) for p in pairs]
    return sum(z) / math.sqrt(len(z)), len(pairs[0])


def byte_table(frames, say, skip=()):
    """what each byte does, for frames of one length"""
    n = len(frames)
    for i in range(len(frames[0])):
        if i in skip:
            continue
        hist = {}
        for f in frames:
            hist[f[i]] = hist.get(f[i], 0) + 1
        top = sorted(hist.items(), key=lambda kv: -kv[1])[:6]
        if len(hist) == 1:
            what = "always %02x" % top[0][0]
        elif len(hist) <= 16:
            what = "%d values: " % len(hist) + " ".join("%02x(%d%%)" % (v, 100 * c // n) for v, c in top)
        else:
            ent = -sum(c / n * math.log2(c / n) for c in hist.values())
            what = "%d values, %.1f bits of 8" % (len(hist), ent)
        say("    byte %2d: %s" % (i, what))


# --------------------------------------------------------------------------
# NXDN

NX_LEN = 43
NX_PAYLOAD = 10             # after the tag, the two IDs and the flags
Z_FOUND = 10.0              # standard errors: chance alone never gives this
Z_CLEAR = 4.0               # the best place ahead of the next by this: no doubt which (grows with the recording)


NEAR = 2                    # pitch steps from one frame to the next


ones = getattr(int, "bit_count", lambda v: bin(v).count("1"))   # (Python 3.9 and older)


class Pitch:
    """the pitch at one place in each packet, made for quick comparing: one
    bit a packet and value (@at), the same with the NEAR values too (@near),
    and how often each value comes"""

    def __init__(self, values, top):
        at, near = bytearray(16 * len(values)), bytearray(16 * len(values))
        self.n = max(1, len(values))
        self.hist, self.wide = [0] * 128, [0] * 128
        for i, v in enumerate(values):
            if v > top:
                continue            # no pitch (another kind of frame): no match
            v += NEAR
            at[16 * i + v // 8] = 1 << v % 8
            self.hist[v] += 1
            w = 16 * i + (v - NEAR) // 8
            run = ((2 << 2 * NEAR) - 1) << (v - NEAR) % 8
            near[w] = run & 255
            if run > 255:
                near[w + 1] = run >> 8
        for v in range(NEAR, 128 - NEAR):
            for w in range(v - NEAR, v + NEAR + 1):
                self.wide[w] += self.hist[v]
        self.at, self.near = int.from_bytes(at, "little"), int.from_bytes(near, "little")


def near_z(a, b):
    """how much more often than by chance the two are within NEAR of each
    other in the same packet, in standard errors"""
    hits = ones(a.at & b.near)
    p = sum(map(operator.mul, a.hist, b.wide)) / float(a.n * a.n)
    return (hits - a.n * p) / math.sqrt(a.n * p * (1 - p) + 1)


def nx_values(ints, first, codec, shift):
    """(the pitch at bit @first of each packet, that of each packet; or of
    the packet after it in the same call when @shift)"""
    c = CODECS[codec]
    a, b = [], []
    for r in ints:
        v = [pick(bits(x, NX_LEN * 8, first, 49), 49, c["sets"][0]) for x in r]
        a += v[:-1] if shift else v
        b += v[1:] if shift else v
    return Pitch(a, c["b0_max"]), Pitch(b, c["b0_max"])


def lively(voice_runs):
    """the calls without their silences: a packet mostly like the one before
    it (the same silence frame again and again) would make every place look
    like a steady pitch"""
    seen = [set() for _ in range(NX_LEN)]
    for r in voice_runs:
        for d in r:
            for i in range(NX_PAYLOAD, NX_LEN):
                seen[i].add(d[i])
    moving = [i for i in range(NX_PAYLOAD, NX_LEN) if len(seen[i]) > 1]
    out = []
    for r in voice_runs:
        out.append([])
        last = None
        for d in r:
            if last is not None and 2 * sum(d[i] == last[i] for i in moving) > len(moving):
                if out[-1]:
                    out.append([])
            else:
                out[-1].append(d)
            last = d
    return [r for r in out if r]


def nx_find(voice_runs, say):
    """The places of the 1 to 4 frames of a packet, in the order spoken: the
    set where the pitch goes on from each frame to the next, and from a
    packet's last to the next packet's first. Every place, both bit orders,
    both parameter orders are tried: [(strength, frames, weakest link, lsb,
    codec)], the best first."""
    places = range(NX_PAYLOAD * 8, NX_LEN * 8 - 49 + 1)
    some, n = [], 0
    for r in voice_runs:                # enough for a first look at every pair
        if n >= 400:
            break
        some.append(r[:400 - n])
        n += len(some[-1])
    found = []
    for lsb in (False, True):
        first_look = [[as_int(d, lsb) for d in r] for r in some]
        whole = [[as_int(d, lsb) for d in r] for r in voice_runs]
        for codec in ("ambe", "ambe-b"):
            seq = {f: nx_values(first_look, f, codec, False) for f in places}
            links = {(f, g): near_z(seq[f][0], seq[g][1]) for f in places for g in places if abs(f - g) >= 49}
            best = sorted(links.items(), key=lambda kv: -kv[1])[:300]
            follow = {}
            for (f, g), z in best:
                follow.setdefault(f, []).append(g)
            chains = {(f,) for f in places} | {fg for fg, _ in best}
            grown = [fg for fg, _ in best]
            for _ in range(2):          # to three and four frames
                grown = sorted({c + (g,) for c in grown for g in follow.get(c[-1], ())
                                if all(abs(g - x) >= 49 for x in c)},
                               key=lambda c: -sum(links[p] for p in zip(c, c[1:])))[:300]
                chains |= set(grown)
            # the ones worth it over the whole recording, with the step to the next packet
            rank = sorted(chains, key=lambda c: -(sum(links[p] for p in zip(c, c[1:])) / math.sqrt(len(c))))
            rank = rank[:120] + [(f,) for f in places]
            inside, across, memo = {}, {}, {}

            def link(f, g, shift):
                if (f, g, shift) not in memo:
                    cache = across if shift else inside
                    for x in (f, g):
                        if x not in cache:
                            cache[x] = nx_values(whole, x, codec, shift)
                    memo[f, g, shift] = near_z(cache[f][0], cache[g][1])
                return memo[f, g, shift]

            for c in set(rank):
                z = [link(f, g, False) for f, g in zip(c, c[1:])] + [link(c[-1], c[0], True)]
                found.append((sum(z) / math.sqrt(len(z)), c, min(z), lsb, codec))
    found.sort(reverse=True)
    return found


def nx_flag(packets, spoken, lsb, codec, say):
    """(byte, mask, value) that tells the packets with voice from the others:
    the fewest bits of a byte before the voice for which the pitch goes on
    in the packets with one value and in none of the others"""
    total = NX_LEN * 8
    c = CODECS[codec]
    good = []
    for d, e in zip(packets, packets if len(spoken) > 1 else packets[1:]):
        x, y = (pick(bits(as_int(q, lsb), total, at_bit, c["bits"]), c["bits"], c["sets"][0])
                for q, at_bit in ((d, spoken[0]), (e, spoken[min(1, len(spoken) - 1)])))
        good.append(x <= c["b0_max"] and y <= c["b0_max"] and abs(x - y) <= NEAR)
    masks = sorted((m for m in range(1, 256) if bin(m).count("1") <= 3), key=lambda m: (bin(m).count("1"), m))
    best = None
    for at in range(NX_PAYLOAD - 1, max(min(spoken) // 8, NX_PAYLOAD)):
        for mask in masks:
            if at == 9 and mask & 0x08:
                continue            # the end of the call: known, and no matter here
            n, hit = {}, {}
            for d, g in zip(packets, good):
                v = d[at] & mask
                n[v] = n.get(v, 0) + 1
                hit[v] = hit.get(v, 0) + g
            rate = {v: hit[v] / n[v] for v in n if n[v] >= 30}
            if len(rate) < 2:
                continue
            top = max(rate, key=rate.get)
            others = max(r for v, r in rate.items() if v != top)
            key = (rate[top] - others) / bin(mask).count("1") ** 0.25
            if rate[top] > 0.4 and others < 0.2 and (best is None or key > best[0]):
                best = (key, at, mask, top, rate[top], others)
    if not best:
        say("  no bit before the voice tells packets with voice from others: every one is taken as voice")
        return 9, 0, 0
    say("  voice when byte %d & %02x is %02x: the pitch goes on in %.0f%% of those, in %.0f%% of the others" % (
        best[1], best[2], best[3], 100 * best[4], 100 * best[5]))
    return best[1:4]


def analyse_nxdn(packets, say):
    data = [(t, d) for t, d in packets if len(d) == NX_LEN and d[:5] == b"NXDND"]
    say("NXDN: %d packets, %d of them data frames of %d bytes" % (len(packets), len(data), NX_LEN))
    lens = {}
    for _, d in packets:
        lens[len(d)] = lens.get(len(d), 0) + 1
    say("  lengths: " + ", ".join("%d bytes x%d" % kv for kv in sorted(lens.items())))
    if len(data) < 200:
        say("TOO SHORT: record until there are some minutes of talking.")
        return None
    rs = runs(data, 400)
    dts = [b[0] - a[0] for a, b in zip(data, data[1:]) if b[0] - a[0] <= 400]
    mean = sum(dts) / len(dts) if dts else 0
    say("  %d calls, a packet every %.0f ms: %.1f voice frames of 20 ms each" % (len(rs), mean, mean / 20.0))
    say("  talkers: %d; flags byte: %s" % (
        len({d[5:7] for _, d in data}),
        " ".join("%02x(x%d)" % (v, sum(d[9] == v for _, d in data)) for v in sorted({d[9] for _, d in data}))))
    say("  the bytes after the talk group:")
    byte_table([d for _, d in data], say, skip=range(9))
    talk = lively(rs)
    n = sum(map(len, talk))
    say("  %d of the packets are talking, the others silence" % n)
    if n < 100:
        say("TOO SHORT: record until there are some minutes of talking.")
        return None
    found = nx_find(talk, say)
    power, spoken, weakest, lsb, codec = found[0]
    if weakest < Z_FOUND:
        say("NOT FOUND: no place in the packet has a voice's pitch, going on from frame to frame (49 bits a")
        say("frame, in one piece). Either the recording has too little voice, or the frames are cut up in")
        say("another way: keep the file.")
        return None
    rival = next((f for f in found[1:] if set(f[1]) != set(spoken) or f[3] != lsb), (0.0, (), 0, 0, 0))
    param = next((f for f in found[1:] if f[1] == spoken and f[3] == lsb and f[4] != codec), (0.0, (), 0, 0, 0))
    turned = next((f for f in found[1:] if set(f[1]) == set(spoken) and f[3:] == (lsb, codec)), None)
    say("  voice at bits %s, spoken in that order (from the packet's start, a byte's %s bit first)" % (
        " ".join(str(f) for f in spoken), "bottom" if lsb else "top"))
    say("  the pitch goes on from each frame to the next: %.0f standard errors above chance at the weakest" % weakest)
    say("  strength %.0f; the next best other places %.0f (%s)%s" % (
        power, rival[0], " ".join(str(f) for f in rival[1]),
        "; the same places in another order %.0f" % turned[0] if turned else ""))
    say("  the bits inside a frame in our vocoder's order %.0f, parameter after parameter %.0f" % (
        (power, param[0]) if codec == "ambe" else (param[0], power)))
    if codec != "ambe":
        say("FOUND, BUT IN ANOTHER BIT ORDER: the parameters follow each other (b0, b1, b2 ...), which the")
        say("firmware's layout line can not say yet. Keep the file: the order must be added first.")
        return None
    expect = max(1, min(4, round(mean / 20.0)))
    at, mask, value = nx_flag([d for r in talk for d in r], spoken, lsb, codec, say)
    line = ("pub const LAYOUT: Option<Layout> = Some(Layout { frames: %d, bits: 49, lsb_first: %s, "
            "first_bit: [%s], flag_at: %d, flag_mask: 0x%02X, flag_value: 0x%02X });") % (
        len(spoken), "true" if lsb else "false",
        ", ".join(str(f) for f in (list(spoken) + [0, 0, 0])[:4]), at, mask, value)
    sure = len(spoken) == expect and power - max(rival[0], param[0]) > Z_CLEAR
    if sure:
        say("FOUND. The line for crates/hsnet/src/nxdn.rs (say in docs/PROVENANCE.md which recording gave it):")
    else:
        say("PROBABLY, NOT SURE (%d frames found, %d expected from the times; or the next best place is" %
            (len(spoken), expect))
        say("nearly as good). Record longer, with more talkers. The line would be:")
    say("  " + line)
    return {"first": spoken, "lsb": lsb, "flag": (at, mask, value), "line": line, "sure": sure}


# --------------------------------------------------------------------------
# P25

# as published (US 2017/0318132 A9; TAPR DCC 2016; docs/PROVENANCE.md):
# type -> (length, where the 11 voice bytes start)
P25_RECORDS = {}
for _i, _r in enumerate([(22, 10), (14, 1)] + [(17, 5)] * 6 + [(16, 4)] + [(22, 10), (14, 1)] + [(17, 5)] * 6 + [(16, 4)]):
    P25_RECORDS[0x62 + _i] = _r


def gf_mul(a, b):
    r = 0
    while b:
        if b & 1:
            r ^= a
        a <<= 1
        if a & 64:
            a ^= 0x43
        b >>= 1
    return r


def rs_parity(data, n):
    """P25's Reed-Solomon parity: @n 6-bit symbols after @data, as bytes"""
    g, root = [1], 1
    for _ in range(n):
        root = gf_mul(root, 2)
        g = [a ^ gf_mul(root, b) for a, b in zip(g + [0], [0] + g)]
    v, k = int.from_bytes(data, "big"), len(data) * 8 // 6
    par = [0] * n
    for i in range(k):
        fb = v >> (6 * (k - 1 - i)) & 63 ^ par[0]
        par = [p ^ gf_mul(fb, c) for p, c in zip(par[1:] + [0], g[1:])]
    out = 0
    for p in par:
        out = out << 6 | p
    return out.to_bytes(n * 6 // 8, "big")


def analyse_p25(packets, say):
    kinds = {}
    for _, d in packets:
        kinds.setdefault((d[0], len(d)), []).append(d)
    say("P25: %d packets" % len(packets))
    say("  first byte, length and count: " + ", ".join(
        "%02x/%d x%d" % (k[0], k[1], len(v)) for k, v in sorted(kinds.items())))
    right = sum(len(v) for k, v in kinds.items() if k[0] in P25_RECORDS and P25_RECORDS[k[0]][0] == k[1])
    voice = sum(len(v) for k, v in kinds.items() if k[0] in P25_RECORDS)
    say("  voice records (62 to 73): %d, of the published length: %d" % (voice, right))
    if voice < 300:
        say("TOO SHORT: record until there are some minutes of talking.")
        return None
    # the order of the records, and their times
    seq = same = 0
    dts = []
    for (ta, a), (tb, b) in zip(packets, packets[1:]):
        if a[0] in P25_RECORDS and b[0] in P25_RECORDS and tb - ta < 400:
            seq += 1
            same += b[0] == (0x62 if a[0] == 0x73 else a[0] + 1)
            dts.append(tb - ta)
    say("  each followed by the next one: %.1f%%; a record every %.1f ms" % (
        100.0 * same / max(1, seq), sum(dts) / max(1, len(dts))))
    # the voice: read as published, the pitch from frame to frame; and one byte off
    rs = runs([(t, d) for t, d in packets if d[0] in P25_RECORDS and len(d) == P25_RECORDS[d[0]][0]], 400)
    z = {}
    for off in range(-3, 4):
        ints = []
        for r in rs:
            out = []
            for d in r:
                at = P25_RECORDS[d[0]][1] + off
                f = d[max(at, 0):at + 11] if at >= 0 else b""
                if len(f) == 11:
                    out.append(int.from_bytes(f, "big"))
            ints.append(out)
        z[off] = score(ints, 88, 0, "imbe")
    say("  voice where it is published: %.0f standard errors above chance; elsewhere: %s" % (
        z[0][0], ", ".join("%+d byte %.0f" % (o, v[0]) for o, v in sorted(z.items()) if o)))
    ok_voice = right >= 0.99 * voice and z[0][0] >= Z_FOUND and all(z[0][0] > 1.2 * v[0] for o, v in z.items() if o)
    say("  RECEIVING: " + ("CONFIRMED, the published records are what this reflector sends." if ok_voice else
                           "NOT CONFIRMED: this reflector sends something else. Keep the file."))
    # what sending needs: the parities we would compute, and the bytes nobody explains
    lc = [0, 0]
    es = [0, 0]
    cur = {}
    for _, d in packets:
        if d[0] == 0x62 or d[0] == 0x6B:
            cur = {}
        if d[0] in P25_RECORDS and len(d) == 17:
            cur[d[0]] = d[1:4]
            if d[0] == 0x69 and all(k in cur for k in range(0x64, 0x6A)):
                lc[1] += 1
                lc[0] += rs_parity(b"".join(cur[k] for k in (0x64, 0x65, 0x66)), 12) == b"".join(
                    cur[k] for k in (0x67, 0x68, 0x69))
            if d[0] == 0x72 and all(k in cur for k in range(0x6D, 0x73)):
                es[1] += 1
                es[0] += rs_parity(b"".join(cur[k] for k in (0x6D, 0x6E, 0x6F, 0x70)), 8) == b"".join(
                    cur[k] for k in (0x71, 0x72))
    say("  the link control's parity as we would make it: %d of %d; the encryption sync's: %d of %d" % (*lc, *es))
    say("  the bytes that are neither voice nor explained, by record:")
    for ty, (n, at) in P25_RECORDS.items():
        fs = kinds.get((ty, n), [])
        known = set(range(1, 4)) if n == 17 else set()
        if fs:
            say("   %02x (x%d)" % (ty, len(fs)))
            byte_table(fs, say, skip=set(range(at, at + 11)) | known | {0})
    others = [(k, v) for k, v in sorted(kinds.items()) if k[0] not in P25_RECORDS]
    say("  the other packets (start, headers, end), one of each:")
    for (ty, n), v in others:
        say("   %02x/%d x%d: %s" % (ty, n, len(v), v[0].hex(" ")))
    ok_send = ok_voice and lc[1] > 10 and lc[0] >= 0.98 * lc[1] and es[1] > 10 and es[0] >= 0.98 * es[1]
    say("  SENDING: " + ("the parities are right; the unexplained bytes above must be held against what "
                         "crates/hsnet/src/p25.rs build() sends (0 differences: SEND_PROVEN may become true "
                         "after a parrot test)." if ok_send else "not shown by this recording."))
    return {"voice": ok_voice, "send": ok_send, "z": z}


def analyse(path, say=print):
    net, packets = load(path)
    packets = [(t, d) for t, d in packets if d]
    if not packets:
        say("No packets in the file.")
        return None
    say("%s: %s, %.1f minutes" % (os.path.basename(path), net.upper(), (packets[-1][0] - packets[0][0]) / 60000.0))
    return analyse_nxdn(packets, say) if net == "nxdn" else analyse_p25(packets, say)


# --------------------------------------------------------------------------


def main(argv):
    ap = argparse.ArgumentParser(description="Record what a P25 or NXDN reflector sends (listen only), and read it.",
                                 epilog="The whole story: the first lines of this file.")
    sub = ap.add_subparsers(dest="what", required=True)
    c = sub.add_parser("capture", help="link to a reflector and record what it sends")
    c.add_argument("net", choices=sorted(PORTS))
    c.add_argument("host", help="the reflector's address")
    c.add_argument("--call", required=True, help="YOUR call sign: the reflector and its page show it")
    c.add_argument("--port", type=int, help="41000 (p25) or 41400 (nxdn) unless the list says another")
    c.add_argument("--tg", type=int, help="the reflector's talk group (nxdn: required)")
    c.add_argument("--minutes", type=float, default=10.0, help="how long (10; %d at most)" % MAX_MINUTES)
    c.add_argument("--out", help="the file (default: named after the network and the time)")
    a = sub.add_parser("analyse", help="find the voice in a recording")
    a.add_argument("file")
    args = ap.parse_args(argv)
    if args.what == "analyse":
        try:
            return 0 if analyse(args.file) else 1
        except (OSError, ValueError) as e:
            print("dv_capture: %s" % e, file=sys.stderr)
            return 2
    try:
        call = call10(args.call)
    except ValueError as e:
        ap.error(str(e))
    if args.net == "nxdn" and args.tg is None:
        ap.error("nxdn needs --tg, the reflector's talk group: it ignores a link with another")
    tg = args.tg or 0
    port = args.port or PORTS[args.net]
    if not 0 <= tg <= 65535 or not 1 <= port <= 65535:
        ap.error("--tg is 0 to 65535, --port 1 to 65535")
    if not 0 < args.minutes <= MAX_MINUTES:
        ap.error("--minutes is up to %d" % MAX_MINUTES)
    out = args.out or time.strftime("dv_%s_%%Y%%m%%d_%%H%%M%%S.txt" % args.net)
    if os.path.exists(out):
        ap.error("%s is there already" % out)
    print("Linking to %s port %d as %s for up to %g minutes: listen only, nothing but the link" % (
        args.host, port, args.call.upper(), args.minutes))
    print("packets is sent. The reflector shows this call sign. Ctrl+C stops.")
    try:
        n = capture(args.net, args.host, port, call, tg, args.minutes, out)
    except OSError as e:
        print("dv_capture: %s" % e, file=sys.stderr)
        return 2
    if n < 0:
        return 1
    print("%d packets in %s" % (n, os.path.abspath(out)))
    print("Now: python -I tools/dv_capture.py analyse %s" % out)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
