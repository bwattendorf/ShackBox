#!/usr/bin/env python3
"""tools/dv_capture.py: finds a voice hidden at any place of an NXDN-shaped
packet, says no when there is none, confirms or denies the published P25
records, and sends a reflector nothing but the link packets.

Everything is made here and stays on 127.0.0.1; the voice frames are those of
dv_capture_frames.txt (a made-up voice through our own encoders). The
layouts are drawn at random: none of them is claimed to be a real one.
"""
import hashlib
import importlib.util
import os
import random
import re
import socket
import subprocess
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
TOOL = os.path.join(HERE, "dv_capture.py")
LAB = os.path.join(os.path.dirname(HERE), "firmware", "tools", "dv_lab.py")
spec = importlib.util.spec_from_file_location("dv_capture", TOOL)
dc = importlib.util.module_from_spec(spec)
sys.dont_write_bytecode = True
spec.loader.exec_module(dc)

checks = failed = 0


def ok(cond, what):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("FAIL: " + what)


AMBE, IMBE = [], []
with open(os.path.join(HERE, "dv_capture_frames.txt")) as fp:
    for ln in fp:
        if not ln.startswith("#"):
            a, b = ln.split()
            AMBE.append(int(a, 16) >> 7)        # 49 bits
            IMBE.append(bytes.fromhex(b))
ok(len(AMBE) == 1000 and len(IMBE) == 1000, "the voice frames")


def put_bits(buf, first, n, value, lsb):
    for k in range(n):
        at = first + k
        if value >> (n - 1 - k) & 1:
            buf[at // 8] |= 1 << (at % 8) if lsb else 0x80 >> (at % 8)


def nxdn_file(path, first, rng, lsb=False, frames=AMBE, flag=None, extra=0.0, perm=None, pauses=False):
    """calls of ~3 s with the voice at the bits @first, in that spoken
    order; the free bits random; @flag (byte, mask, value) for the voice
    packets, other values in the @extra part without voice; @pauses: a third
    of each call is one and the same silence frame, the free bits still"""
    t, k, n = 0, 0, len(first)
    used = set()
    for f in first:
        used |= set(range(f, f + 49))
    with open(path, "w") as out:
        out.write("# dv_capture 1 nxdn tg 7 started x\n")
        while k + n <= len(frames):
            who = rng.randrange(1, 60000)
            still = rng.getrandbits(264)
            for i in range(40):
                pause = pauses and 12 <= i < 26
                voice = not (extra and rng.random() < extra)
                b = bytearray(43)
                b[0:5] = b"NXDND"
                b[5:7] = who.to_bytes(2, "big")
                b[7:9] = (7).to_bytes(2, "big")
                b[9] = 0x01 | (0x08 if i == 39 else 0)
                for at in range(80, 344):
                    if (not voice or at not in used) and (still >> (at - 80) & 1 if pause else rng.random() < 0.5):
                        b[at // 8] |= 1 << (at % 8) if lsb else 0x80 >> (at % 8)
                if voice and k + n <= len(frames):
                    for f in first:
                        v = 0x0F8112233445 if pause else frames[k]
                        if perm:
                            v = sum((v >> (48 - s) & 1) << (48 - d) for d, s in enumerate(perm))
                        put_bits(b, f, 49, v, lsb)
                        k += 1
                if flag:
                    at, mask, value = flag
                    free = rng.randrange(256) & ~mask & 0xFF
                    if at == 9:
                        free = b[9] & ~mask
                    b[at] = free | (value if voice else value ^ (mask & -mask))
                out.write("%d %s\n" % (t + rng.randrange(-15, 16), b.hex()))
                t += 80
            t += 2500


def quiet(path):
    lines = []
    r = dc.analyse(path, lines.append)
    return r, "\n".join(lines)


def t_nxdn(tmp):
    rng = random.Random(705)
    p = os.path.join(tmp, "n.txt")
    cases = [
        ("in one piece", [95, 144, 193, 242], False, None, 0.0),
        ("on bytes", [120, 176, 232, 288], False, None, 0.0),
        ("a byte's bottom bit first", [88, 144, 200, 256], True, None, 0.0),
        ("another order", [240, 113, 290, 170], False, None, 0.0),
        ("two frames", [131, 200], False, None, 0.0),
        ("with a flag", [130, 180, 230, 290], False, (10, 0x30, 0x10), 0.2),
        ("with a flag among the flags", [101, 158, 215, 272], False, (9, 0x20, 0x20), 0.2),
    ]
    for _ in range(3):                  # anywhere
        gaps = sorted(rng.randrange(0, 344 - 88 - 4 * 49) for _ in range(4))
        first = [88 + g + 49 * i for i, g in enumerate(gaps)]
        rng.shuffle(first)
        cases.append(("drawn: %s" % first, first, rng.random() < 0.5, None, 0.0))
    for what, first, lsb, flag, extra in cases:
        nxdn_file(p, first, rng, lsb, flag=flag, extra=extra)
        r, text = quiet(p)
        ok(r is not None and list(r["first"]) == first and r["lsb"] == lsb, "NXDN %s: %s\n%s" % (what, r, text))
        if r:
            ok(r["sure"] == (len(first) == 4), "NXDN %s: sure %s\n%s" % (what, r["sure"], text))
            ok("first_bit: [%s" % ", ".join(map(str, first)) in r["line"], "NXDN %s: the line %s" % (what, r["line"]))
            m = re.search(r"flag_at: (\d+), flag_mask: 0x(..), flag_value: 0x(..) ", r["line"])
            got = int(m.group(1)), int(m.group(2), 16), int(m.group(3), 16)
            if flag:
                # the mask may be any part of the true one that tells them apart
                ok(got[0] == flag[0] and got[1] & flag[1] & -flag[1] and got[1] & ~flag[1] == 0
                   and got[2] == flag[2] & got[1],
                   "NXDN %s: flag %s of %s\n%s" % (what, got, flag, text))
            else:
                ok(got[1:] == (0, 0), "NXDN %s: no flag, but %s" % (what, got))
    # nothing there, or its frames in no order: said, never a line
    first = [95, 144, 193, 242]
    noise = [rng.getrandbits(49) for _ in AMBE]
    mixed = AMBE[:]
    rng.shuffle(mixed)
    for what, frames in (("random bits", noise), ("a voice in no order", mixed)):
        nxdn_file(p, first, rng, frames=frames)
        r, text = quiet(p)
        ok(r is None and "NOT FOUND" in text and "LAYOUT" not in text, "NXDN %s: %s\n%s" % (what, r, text))
    nxdn_file(p, first, rng, frames=noise, pauses=True)
    r, text = quiet(p)
    ok(r is None and "LAYOUT" not in text, "NXDN random bits with silences: %s\n%s" % (r, text))
    nxdn_file(p, first, rng, pauses=True)
    r, text = quiet(p)
    ok(r is not None and list(r["first"]) == first and r["sure"], "NXDN a voice with silences: %s\n%s" % (r, text))
    # the same parameters written one after the other: seen, no line for it
    order = [0, 1, 2, 3, 37, 38, 39, 4, 5, 6, 7, 35, 8, 9, 10, 11, 36, 12, 13, 14, 15, 16, 17, 18, 19, 43, 20, 21,
             22, 23, 40, 41, 42, 24, 25, 26, 27, 44, 28, 29, 30, 45, 31, 32, 33, 46, 34, 47, 48]
    nxdn_file(p, first, rng, perm=order)
    r, text = quiet(p)
    ok(r is None and "ANOTHER BIT ORDER" in text, "NXDN parameters in sequence: %s\n%s" % (r, text))
    # too short
    nxdn_file(p, first, rng, frames=AMBE[:200])
    r, text = quiet(p)
    ok(r is None and "TOO SHORT" in text, "NXDN short")


def p25_stream(shift=0, bad_parity=False):
    recs, t, out = list(dc.P25_RECORDS.items()), 0, []
    lc = bytes([0, 0, 0, 0, 0, 7, 0x12, 0x34, 0x56])
    es = bytes([0] * 9 + [0x80, 0, 0])
    lp, ep = dc.rs_parity(lc, 12), dc.rs_parity(es, 8)
    if bad_parity:
        lp = bytes(9)
    plain = {0x64: lc[0:3], 0x65: lc[3:6], 0x66: lc[6:9], 0x67: lp[0:3], 0x68: lp[3:6], 0x69: lp[6:9],
             0x6D: es[0:3], 0x6E: es[3:6], 0x6F: es[6:9], 0x70: es[9:12], 0x71: ep[0:3], 0x72: ep[3:6]}
    for k, v in enumerate(IMBE):
        if k % 180 == 0:
            out.append((t, bytes([0, 2, 4, 0x0C, 0x0B, 0, 0, 0, 0, 0])))
        ty, (n, at) = recs[k % 18]
        r = bytearray(n)
        r[0] = ty
        r[1:4] = plain.get(ty, r[1:4])
        at = min(at + shift, n - 11)
        r[at:at + 11] = v
        out.append((t, bytes(r)))
        t += 20
        if k % 180 == 179:
            out.append((t, b"\x80"))
            t += 2000
    return out


def t_p25(tmp):
    p = os.path.join(tmp, "p.txt")

    def write(packets):
        with open(p, "w") as out:
            out.write("# dv_capture 1 p25 tg 0 started x\n")
            for t, d in packets:
                out.write("%d %s\n" % (t, d.hex()))

    # the encryption sync's parity the TAPR talk prints
    ok(dc.rs_parity(bytes([0] * 9 + [0x80, 0, 0]), 8) == bytes.fromhex("acb8a49bdc75"), "P25 the published parity")
    write(p25_stream())
    r, text = quiet(p)
    ok(r and r["voice"] and r["send"] and "CONFIRMED" in text, "P25 as published: %s\n%s" % (r, text))
    write(p25_stream(bad_parity=True))
    r, text = quiet(p)
    ok(r and r["voice"] and not r["send"], "P25 another parity: no word for sending")
    write(p25_stream(shift=1))
    r, text = quiet(p)
    ok(r and not r["voice"] and "NOT CONFIRMED" in text, "P25 a byte off is not confirmed\n" + text)
    write([(t, d + b"\0") for t, d in p25_stream()])
    r, text = quiet(p)
    ok(r and not r["voice"], "P25 other lengths are not confirmed")
    # damaged files: read past, or refused, never a traceback
    with open(p, "w") as out:
        out.write("# dv_capture 1 p25 tg 0 started x\n12 zz\nhello\n5 6\n7 80 9\n9 80\n")
    r, text = quiet(p)
    ok(r is None and "TOO SHORT" in text, "P25 damaged lines left out")
    with open(p, "w") as out:
        out.write("something else\n")
    x = subprocess.run([sys.executable, "-I", TOOL, "analyse", p], capture_output=True, text=True)
    ok(x.returncode == 2 and "not a dv_capture file" in x.stderr and "Traceback" not in x.stderr, "another file")


class Reflector(threading.Thread):
    """a reflector on 127.0.0.1 that notes everything it is sent"""

    def __init__(self, net, answer=True):
        super().__init__(daemon=True)
        self.net, self.answer, self.got = net, answer, []
        self.s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.s.bind(("127.0.0.1", 0))
        self.port = self.s.getsockname()[1]
        self.stop = False

    def run(self):
        self.s.settimeout(0.05)
        i = 0
        peer = None
        while not self.stop:
            try:
                d, peer = self.s.recvfrom(2048)
                self.got.append(d)
                if self.answer and (d[:1] == b"\xf0" or d[:5] == b"NXDNP"):
                    self.s.sendto(d, peer)
            except (socket.timeout, OSError):
                pass
            if self.answer and peer and self.got[-1][:1] != b"\xf1" and self.got[-1][:5] != b"NXDNU":
                i += 1
                self.s.sendto(bytes([0xF0]) + b"K1ABC     " if self.net == "p25" else b"NXDNPK1ABC     \0\7", peer)
                self.s.sendto(bytes([0x66, 0, 0, i]) + bytes(13) if self.net == "p25" else
                              b"NXDND" + bytes([0, i, 0, 7, 1]) + bytes(33), peer)


def t_capture(tmp):
    for net in ("p25", "nxdn"):
        r = Reflector(net)
        r.start()
        p = os.path.join(tmp, net + "_cap.txt")
        args = [sys.executable, "-I", TOOL, "capture", net, "127.0.0.1", "--port", str(r.port), "--call", "n0call",
                "--minutes", "0.1", "--out", p] + (["--tg", "7"] if net == "nxdn" else [])
        t0 = time.monotonic()
        x = subprocess.run(args, capture_output=True, text=True, timeout=60)
        took = time.monotonic() - t0
        time.sleep(0.2)
        r.stop = True
        r.join()
        ok(x.returncode == 0, "%s capture: %s%s" % (net, x.stdout, x.stderr))
        ok(5 < took < 20, "%s capture stops by itself (%.1f s)" % (net, took))
        call = b"N0CALL    "
        poll = b"\xf0" + call if net == "p25" else b"NXDNP" + call + b"\0\7"
        bye = b"\xf1" if net == "p25" else b"NXDNU" + call + b"\0\7"
        ok(set(r.got) == {poll, bye}, "%s: only the link packets are sent: %s" % (net, set(r.got)))
        ok(r.got.count(poll) == 2, "%s: a poll each 5 s: %d in 6 s" % (net, r.got.count(poll)))
        ok(r.got[-1] == bye, "%s: the unlink is the last" % net)
        got_net, packets = dc.load(p)
        ok(got_net == net and len(packets) > 20, "%s: %d packets in the file" % (net, len(packets)))
        with open(p) as f:
            text = f.read()
        ok("127.0.0.1" not in text and "N0CALL" not in text and call.hex() not in text and b"K1ABC".hex() not in text,
           "%s: no call sign, no address in the file" % net)
        ok(all(d[:1] == b"\x66" or d[:5] == b"NXDND" for _, d in packets), "%s: link packets are left out" % net)
        ok([t for t, _ in packets] == sorted(t for t, _ in packets), "%s: the times go up" % net)
        # never over another recording
        x = subprocess.run(args, capture_output=True, text=True, timeout=60)
        ok(x.returncode == 2 and "there already" in x.stderr, "%s: a file is not written over" % net)

    # no answer: gives up, and still says goodbye
    r = Reflector("p25", answer=False)
    r.start()
    old, dc.ANSWER_S = dc.ANSWER_S, 1.0
    said = []
    n = dc.capture("p25", "127.0.0.1", r.port, dc.call10("N0CALL"), 0, 1, os.path.join(tmp, "no.txt"), said.append)
    dc.ANSWER_S = old
    time.sleep(0.2)
    r.stop = True
    r.join()
    ok(n == -1 and "does not answer" in " ".join(said), "no answer is said")
    ok(r.got[-1] == b"\xf1", "no answer: unlinked all the same")

    # what it is asked for
    for bad in (["p25", "h"], ["p25", "h", "--call", "hello"], ["p25", "h", "--call", "123"],
                ["nxdn", "h", "--call", "N0CALL"], ["p25", "h", "--call", "N0CALL", "--minutes", "61"],
                ["nxdn", "h", "--call", "N0CALL", "--tg", "65536"], ["p25", "h", "--call", "N0CALLN0CALL"],
                ["dmr", "h", "--call", "N0CALL"]):
        x = subprocess.run([sys.executable, "-I", TOOL, "capture"] + bad, capture_output=True, text=True, timeout=30,
                           cwd=tmp)
        ok(x.returncode == 2 and "Traceback" not in x.stderr, "refused: %s" % " ".join(bad))


def t_lab(tmp):
    """with dv_lab.py as the reflector: a P25 call played, recorded, confirmed"""
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.bind(("127.0.0.1", 0))
        port = s.getsockname()[1]
    lab = subprocess.Popen([sys.executable, "-I", LAB, "--control", "0", "--quiet", "--net", "p25",
                            "--port", "p25=%d" % port], stdout=subprocess.PIPE, text=True)
    try:
        ctrl = int(lab.stdout.readline().split()[1])
        c = socket.create_connection(("127.0.0.1", ctrl), timeout=10)
        p = os.path.join(tmp, "lab.txt")
        x = subprocess.Popen([sys.executable, "-I", TOOL, "capture", "p25", "127.0.0.1", "--port", str(port), "--call",
                              "N0CALL", "--minutes", "0.2", "--out", p], stdout=subprocess.PIPE, text=True)
        f = c.makefile("r")
        for _ in range(100):
            c.sendall(b"LINKED p25\n")
            if f.readline().strip() == "1":
                break
            time.sleep(0.05)
        stream = [d for _, d in p25_stream()][:900]
        c.sendall(("PLAY p25 " + ";".join(d.hex() for d in stream) + " 10\n").encode())
        ok(f.readline().startswith("OK"), "the lab plays")
        x.wait(timeout=60)
        c.sendall(b"QUIT\n")
        c.close()
    finally:
        try:
            lab.wait(timeout=5)
        except subprocess.TimeoutExpired:
            lab.kill()
            lab.wait()
        lab.stdout.close()
    _, packets = dc.load(p)
    sent = hashlib.sha256(b"".join(stream)).hexdigest()
    ok(hashlib.sha256(b"".join(d for _, d in packets)).hexdigest() == sent, "every packet as the lab sent it (%d)" %
       len(packets))
    r, text = quiet(p)
    ok(r and r["voice"], "the lab's call confirmed\n" + text)


def main():
    with tempfile.TemporaryDirectory() as tmp:
        t_nxdn(tmp)
        t_p25(tmp)
        t_capture(tmp)
        t_lab(tmp)
    print("test_dv_capture %6d checks, %d failed" % (checks, failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
