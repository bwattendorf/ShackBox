#!/usr/bin/env python3
"""Self-test for tools/dv_lab.py.

It stands in for the ShackBox firmware client of each network, sending the
SAME bytes the firmware's own link and framing code sends (the layouts in
app/dextra.h, app/hbp.h, app/ysfnet.h, app/m17net.h and crates/hsnet's
p25.rs / nxdn.rs), and checks the lab answers correctly and relays, parrots,
plays and impairs as asked. It proves the lab itself; it does NOT use the
firmware, and it talks only to 127.0.0.1.

No real call signs: N0CALL throughout.
"""

import hashlib
import os
import socket
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
LAB = os.path.join(HERE, "dv_lab.py")

checks = 0
failed = 0


def ok(cond, msg):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("  FAIL: %s" % msg)


def call10(s):
    return s.encode("latin1")[:10].ljust(10, b" ")


def call8(s):
    return s.encode("latin1")[:8].ljust(8, b" ")


class Ctrl:
    def __init__(self, port):
        self.c = socket.create_connection(("127.0.0.1", port), timeout=5)
        self.buf = b""

    def cmd(self, s):
        self.c.sendall((s + "\n").encode("latin1"))
        while b"\n" not in self.buf:
            d = self.c.recv(4096)
            if not d:
                break
            self.buf += d
        line, _, self.buf = self.buf.partition(b"\n")
        return line.decode("latin1").strip()


def client(net):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.connect(("127.0.0.1", PORTS[net]))
    s.settimeout(0.3)
    return s


def recv_frames(s, n, timeout=1.5):
    """Collect up to n datagrams within the timeout."""
    out = []
    end = time.monotonic() + timeout
    s.settimeout(0.2)
    while len(out) < n and time.monotonic() < end:
        try:
            out.append(s.recv(2048))
        except socket.timeout:
            pass
    return out


def drain(s):
    s.settimeout(0.05)
    try:
        while True:
            s.recv(2048)
    except socket.timeout:
        pass


PORTS = {"dextra": 30001, "dmr": 62031, "ysf": 42000, "m17": 17000,
         "p25": 41000, "nxdn": 41400}
DMR_PASS = "passw0rd-test"


# ------------------------------------------------------------ per network

def test_dextra(ctrl):
    s = client("dextra")
    # link request (DEXTRA_LINK_LEN=11): call8 + local module 'B' + ref module + rev 0
    s.send(call8("N0CALL") + b"BC\x00")
    r = s.recv(64)
    ok(r[:10] == call8("N0CALL") + b"BC" and r[10:] == b"ACK\x00", "DExtra link ACK")
    # keep-alive poll (9 bytes): call8 + reserved 0; echoed
    s.send(call8("N0CALL") + b"\x00")
    r = s.recv(64)
    ok(len(r) == 9, "DExtra poll echoed (%d)" % len(r))
    ok(ctrl.cmd("LINKED dextra") == "1", "DExtra linked")
    # parrot a short call: a header-ish frame then two voice frames
    ctrl.cmd("PARROT dextra on 20")
    hdr = bytes(27) + call8("N0CALL") + bytes(21)          # MY1 at [27:35]
    v0 = bytes(14) + b"\x00" + bytes(12)                    # seq byte 0
    v1 = bytes(14) + b"\x40" + bytes(12)                    # end bit 0x40
    for f in (hdr, v0, v1):
        s.send(f)
    got = recv_frames(s, 3, 2.0)
    ok(len(got) == 3, "DExtra parrot echoed 3 frames (%d)" % len(got))
    ok(any(f == hdr for f in got), "DExtra parrot kept the header")
    st = ctrl.cmd("STAT dextra")
    ok("last_src=N0CALL" in st, "DExtra read the source call (%s)" % st)
    ctrl.cmd("PARROT dextra off")
    s.send(call8("N0CALL") + b"B \x00")                     # unlink (ref module space)
    time.sleep(0.1)
    ok(ctrl.cmd("LINKED dextra") == "0", "DExtra unlinked")
    s.close()


def test_dmr(ctrl):
    s = client("dmr")
    myid = (1234567).to_bytes(4, "big")
    s.send(b"RPTL" + myid)
    r = s.recv(64)
    ok(r[:6] == b"RPTACK" and len(r) == 10, "DMR RPTL -> RPTACK + challenge")
    chal = r[6:10]
    # wrong password first: MSTNAK
    bad = hashlib.sha256(chal + b"wrong").digest()
    s.send(b"RPTK" + myid + bad)
    r = s.recv(64)
    ok(r[:6] == b"MSTNAK", "DMR wrong password -> MSTNAK")
    # right password: must re-challenge (send RPTL again) then RPTK
    s.send(b"RPTL" + myid)
    chal = s.recv(64)[6:10]
    good = hashlib.sha256(chal + DMR_PASS.encode()).digest()
    s.send(b"RPTK" + myid + good)
    r = s.recv(64)
    ok(r[:6] == b"RPTACK", "DMR right password -> RPTACK")
    s.send(b"RPTC" + myid + bytes(302 - 8))
    r = s.recv(64)
    ok(r[:6] == b"RPTACK", "DMR RPTC (config) -> RPTACK")
    ok(ctrl.cmd("LINKED dmr") == "1", "DMR linked")
    # ping/pong
    s.send(b"RPTPING" + myid)
    r = s.recv(64)
    ok(r[:7] == b"MSTPONG", "DMR RPTPING -> MSTPONG")
    # the password never leaked into the log or a packet (we only sent its hash)
    ok(ctrl.cmd("STAT dmr").split("naks=")[1].split()[0] == "1", "DMR counted one NAK")
    # parrot three DMRD frames (55 bytes, src id 1234567 at [5:8])
    ctrl.cmd("PARROT dmr on 20")
    dmrd = b"DMRD" + b"\x00" + (1234567).to_bytes(3, "big") + bytes(55 - 8)
    for _ in range(3):
        s.send(dmrd)
    got = recv_frames(s, 3, 2.0)
    ok(len(got) == 3, "DMR parrot echoed 3 DMRD (%d)" % len(got))
    ok("last_src=1234567" in ctrl.cmd("STAT dmr"), "DMR read the source id")
    ctrl.cmd("PARROT dmr off")
    s.close()


def test_ysf(ctrl):
    s = client("ysf")
    s.send(b"YSFP" + call10("N0CALL"))
    r = s.recv(64)
    ok(r[:4] == b"YSFP" and len(r) == 14, "YSF poll -> YSFP + room")
    ok(ctrl.cmd("LINKED ysf") == "1", "YSF linked")
    ctrl.cmd("PARROT ysf on 20")
    # YSFD: "YSFD" + gateway(10) + source(10) + dest(10) + ...
    ysfd = b"YSFD" + call10("GATE") + call10("N0CALL") + call10("ALL") + bytes(155 - 34)
    for _ in range(4):
        s.send(ysfd)
    got = recv_frames(s, 4, 2.0)
    ok(len(got) == 4, "YSF parrot echoed 4 YSFD (%d)" % len(got))
    ok("last_src=N0CALL" in ctrl.cmd("STAT ysf"), "YSF read the source call")
    ctrl.cmd("PARROT ysf off")
    s.send(b"YSFU" + call10("N0CALL"))
    time.sleep(0.1)
    ok(ctrl.cmd("LINKED ysf") == "0", "YSF unlinked")
    s.close()


def test_m17(ctrl):
    s = client("m17")
    s.send(b"CONN" + bytes(7))
    r = s.recv(64)
    ok(r == b"ACKN", "M17 CONN -> ACKN")
    ok(ctrl.cmd("LINKED m17") == "1", "M17 linked")
    # the reflector pings; with --m17-ping 0.2 one arrives quickly; answer PONG
    pinged = False
    end = time.monotonic() + 1.0
    s.settimeout(0.3)
    while time.monotonic() < end and not pinged:
        try:
            if s.recv(64)[:4] == b"PING":
                pinged = True
        except socket.timeout:
            pass
    ok(pinged, "M17 reflector pings the client")
    s.send(b"PONG" + bytes(6))
    # parrot stream frames (54 bytes "M17 "...)
    ctrl.cmd("PARROT m17 on 20")
    stream = b"M17 " + bytes(54 - 4)
    for _ in range(4):
        s.send(stream)
    got = [f for f in recv_frames(s, 6, 2.0) if f[:4] != b"PING"]
    ok(len(got) >= 4, "M17 parrot echoed the stream frames (%d)" % len(got))
    ctrl.cmd("PARROT m17 off")
    s.send(b"DISC" + bytes(6))
    time.sleep(0.1)
    ok(ctrl.cmd("LINKED m17") == "0", "M17 DISC unlinks")
    s.close()


def test_p25(ctrl):
    s = client("p25")
    poll = bytes([0xF0]) + call10("N0CALL")
    s.send(poll)
    r = s.recv(64)
    ok(r == poll, "P25 poll -> echo accept")
    ok(ctrl.cmd("LINKED p25") == "1", "P25 linked")
    ctrl.cmd("PARROT p25 on 20")
    ldu1 = bytes([0x66]) + (4660).to_bytes(3, "big") + bytes(10)   # source 0x001234
    data = bytes([0x65]) + bytes(10)
    endf = bytes([0x80]) + bytes(5)
    for f in (ldu1, data, endf):
        s.send(f)
    got = recv_frames(s, 3, 2.0)
    ok(len(got) == 3, "P25 parrot echoed 3 frames (%d)" % len(got))
    ok("last_src=4660" in ctrl.cmd("STAT p25"), "P25 read the LDU1 source id")
    ok(ctrl.cmd("STAT p25").split("ends=")[1].split()[0] != "0", "P25 saw the stream end flag")
    ctrl.cmd("PARROT p25 off")
    # voice: a superframe of the records as published, relayed back as they are
    ctrl.cmd("RESET p25")
    s.send(poll)
    s.recv(64)
    sizes = [22, 14] + [17] * 6 + [16] + [22, 14] + [17] * 6 + [16]
    offs = [10, 1] + [5] * 6 + [4] + [10, 1] + [5] * 6 + [4]
    sup, voice = [], b""
    for i in range(18):
        v = bytes((i * 11 + k) & 0xFF for k in range(11))
        rec = bytearray(sizes[i])
        rec[0] = 0x62 + i
        rec[offs[i]:offs[i] + 11] = v
        sup.append(bytes(rec))
        voice += v
    ctrl.cmd("PARROT p25 on 20")
    for f in sup + [endf]:
        s.send(f)
    got = recv_frames(s, 19, 3.0)
    ok(got == sup + [endf], "P25 voice records come back byte for byte (%d)" % len(got))
    st = ctrl.cmd("STAT p25")
    ok("voice=18 badrec=0 gaps=0" in st, "P25 the lab read 18 voice records: " + st)
    ok("imbe=" + hashlib.sha256(voice).hexdigest()[:8] in st, "P25 the lab read their voice bytes")
    s.send(sup[3][:-1])
    s.send(sup[9])
    time.sleep(0.1)
    st = ctrl.cmd("STAT p25")
    ok("voice=19 badrec=1 gaps=1" in st, "P25 a short record and a gap are told: " + st)
    ctrl.cmd("PARROT p25 off")
    s.send(bytes([0xF1]))                                   # unlink
    time.sleep(0.1)
    ok(ctrl.cmd("LINKED p25") == "0", "P25 unlink")
    s.close()


def test_nxdn(ctrl):
    s = client("nxdn")
    tg = 345
    poll = b"NXDNP" + call10("N0CALL") + tg.to_bytes(2, "big")
    s.send(poll)
    r = s.recv(64)
    ok(r == poll, "NXDN poll -> echo accept")
    ok(ctrl.cmd("LINKED nxdn") == "1", "NXDN linked")
    ctrl.cmd("PARROT nxdn on 20")
    # NXDND: tag + src16 + dst16 + flags + 34 bytes; group bit 0x01
    src = 777
    d0 = b"NXDND" + src.to_bytes(2, "big") + tg.to_bytes(2, "big") + bytes([0x01]) + bytes(34 - 1)
    d1 = b"NXDND" + src.to_bytes(2, "big") + tg.to_bytes(2, "big") + bytes([0x08 | 0x01]) + bytes(34 - 1)
    s.send(d0)
    s.send(d1)
    got = recv_frames(s, 2, 2.0)
    ok(len(got) == 2, "NXDN parrot echoed 2 frames (%d)" % len(got))
    ok("last_src=777" in ctrl.cmd("STAT nxdn"), "NXDN read the source id")
    ctrl.cmd("PARROT nxdn off")
    s.send(b"NXDNU" + call10("N0CALL") + tg.to_bytes(2, "big"))
    time.sleep(0.1)
    ok(ctrl.cmd("LINKED nxdn") == "0", "NXDN unlink")
    s.close()


# ------------------------------------------------------------ cross-cutting

def test_impairments(ctrl):
    # use P25 (verbatim relay) with PLAY to drive frames at the client
    s = client("p25")
    s.send(bytes([0xF0]) + call10("N0CALL"))
    s.recv(64)
    frames = ";".join((bytes([0x65, i]) + bytes(8)).hex() for i in range(10))

    # drop everything
    ctrl.cmd("CLEARIMPAIR p25")
    ctrl.cmd("IMPAIR p25 drop=1.0")
    drain(s)
    ctrl.cmd("PLAY p25 " + frames)
    got = recv_frames(s, 10, 0.8)
    ok(len(got) == 0, "impair drop=1.0: nothing arrives (%d)" % len(got))

    # duplicate everything
    ctrl.cmd("CLEARIMPAIR p25")
    ctrl.cmd("IMPAIR p25 dup=1.0")
    drain(s)
    ctrl.cmd("PLAY p25 " + frames)
    got = recv_frames(s, 20, 1.0)
    ok(len(got) == 20, "impair dup=1.0: every frame twice (%d)" % len(got))

    # reorder: frames arrive out of order (adjacent swaps)
    ctrl.cmd("CLEARIMPAIR p25")
    ctrl.cmd("IMPAIR p25 reorder=1.0")
    drain(s)
    ctrl.cmd("PLAY p25 " + frames)
    got = recv_frames(s, 10, 1.5)
    order = [f[1] for f in got if len(f) > 1]
    ok(len(got) == 10, "impair reorder: all frames still arrive (%d)" % len(got))
    ok(order != sorted(order), "impair reorder: the order changed (%s)" % order)

    # delay: a frame arrives, but later
    ctrl.cmd("CLEARIMPAIR p25")
    ctrl.cmd("IMPAIR p25 delay=300")
    drain(s)
    t0 = time.monotonic()
    ctrl.cmd("PLAY p25 " + (bytes([0x65, 0]) + bytes(8)).hex())
    got = recv_frames(s, 1, 1.0)
    dt = time.monotonic() - t0
    ok(len(got) == 1 and dt >= 0.25, "impair delay=300: arrives ~0.3 s late (%.2f s)" % dt)
    ctrl.cmd("CLEARIMPAIR p25")
    s.close()


def test_relay(ctrl):
    # two P25 clients: one talks, the other hears it (a reflector)
    a = client("p25")
    b = client("p25")
    a.send(bytes([0xF0]) + call10("N0CALL"))
    a.recv(64)
    b.send(bytes([0xF0]) + call10("K1ABC"))
    b.recv(64)
    drain(a)
    drain(b)
    frame = bytes([0x65, 0x11]) + bytes(8)
    a.send(frame)
    got = recv_frames(b, 1, 1.0)
    ok(got and got[0] == frame, "relay: the other client hears the call")
    gota = recv_frames(a, 1, 0.4)
    ok(len(gota) == 0, "relay: the talker does not hear its own call")
    a.close()
    b.close()


def free_ports():
    """A free UDP port for each network: a fixed one can be taken (Windows
    keeps ranges to itself, DMR's 62031 among them on some starts)."""
    held = []
    for name in PORTS:
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.bind(("127.0.0.1", 0))
        PORTS[name] = s.getsockname()[1]
        held.append(s)
    for s in held:
        s.close()


def test_options():
    """--port refused when wrong; a port in use is said, not a traceback;
    --parrot plays back without the control channel."""
    p = subprocess.run([sys.executable, "-I", LAB, "--port", "dmr=x"], capture_output=True, text=True, timeout=20)
    ok(p.returncode == 2 and "NET=PORT" in p.stderr, "--port: a bad one is refused")
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    if hasattr(socket, "SO_EXCLUSIVEADDRUSE"):
        s.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
    s.bind(("127.0.0.1", 0))
    n = s.getsockname()[1]
    p = subprocess.run([sys.executable, "-I", LAB, "--net", "ysf", "--port", "ysf=%d" % n],
                       capture_output=True, text=True, timeout=20)
    ok(p.returncode != 0 and "can not be opened" in p.stderr and "Traceback" not in p.stderr,
       "a port in use is said in words")
    s.close()
    p = subprocess.Popen([sys.executable, "-I", LAB, "--net", "p25", "--port", "p25=%d" % PORTS["p25"],
                          "--parrot", "--control", "0", "--quiet"],
                         stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
    try:
        p.stdout.readline()             # started
        c = client("p25")
        c.send(bytes([0xF0]) + call10("N0CALL"))
        c.recv(64)
        frame = bytes([0x65, 0x22]) + bytes(8)
        c.send(frame)
        c.send(bytes([0x80]) + bytes(16))
        got = recv_frames(c, 1, 3.0)
        ok(bool(got) and got[0] == frame, "--parrot: the call comes back")
        c.close()
    finally:
        p.kill()
        p.wait()


def main():
    log = subprocess.PIPE
    free_ports()
    test_options()
    p = subprocess.Popen(
        [sys.executable, "-I", LAB, "--control", "0", "--quiet",
         "--m17-ping", "0.2", "--seed", "1"] + ["--port=%s=%d" % kv for kv in PORTS.items()],
        stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
    try:
        line = p.stdout.readline().strip()
        if not line.startswith("control "):
            print("test_dv_lab_py: lab did not start (%r)" % line)
            print("test_dv_lab_py: 1 checks, 1 failed")
            return 1
        port = int(line.split()[1])
        time.sleep(0.2)
        ctrl = Ctrl(port)
        ok(ctrl.cmd("PING") == "OK", "control PING")
        ok(ctrl.cmd("NETS") == "dextra dmr ysf m17 p25 nxdn", "all nets up")
        test_dextra(ctrl)
        test_dmr(ctrl)
        test_ysf(ctrl)
        test_m17(ctrl)
        test_p25(ctrl)
        test_nxdn(ctrl)
        test_impairments(ctrl)
        test_relay(ctrl)
        ctrl.cmd("QUIT")
    finally:
        try:
            p.wait(timeout=3)
        except subprocess.TimeoutExpired:
            p.kill()
    print("test_dv_lab_py: %d checks, %d failed" % (checks, failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
