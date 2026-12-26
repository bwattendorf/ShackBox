#!/usr/bin/env python3
"""dv_lab.py -- a private digital-voice test network for a ham's own LAN.

It stands in for the reflectors and masters the ShackBox hotspot (DV GW)
and Network Terminal link to, so the whole chain can be proven before a
real reflector or a real radio is used:

  * D-STAR DExtra  (UDP 30001)
  * DMR Homebrew   (UDP 62031)
  * YSF reflector  (UDP 42000)
  * M17 reflector  (UDP 17000)
  * P25 reflector  (UDP 41000)
  * NXDN reflector (UDP 41400)

It binds to 127.0.0.1 unless an address is given, it contacts no other
server, and it never prints a password.

For each network it can: accept a link; relay a call between linked
clients (a reflector); record what a client sends to a capture file; play a
recorded (or made-up) call to a linked client; echo a call back after it
ends (parrot); and drop, delay, duplicate and reorder the packets it sends
on request.

A lab built from the SAME published documents as the ShackBox firmware
(docs/PROVENANCE.md, docs/HS_NETWORKS.md: the Vexillum reference pages and
the N6JET ports guide, and the firmware's own MIT wire code) proves the
CHAIN -- the firmware's link, framing, relay, transcode and Network
Terminal code against a correct peer. It does NOT prove that any real
public reflector or master will accept ShackBox: that still needs a bench
check against a live server.

Nothing here is read from or copied out of any GPL reflector or gateway
source (MMDVMHost, the G4KLX clients/reflectors, Pi-Star, WPSD, xlxd,
OP25, DSD): the byte layouts come from the public references above and from
ShackBox's own firmware, which was written to them.

No real call signs: the examples use N0CALL.

Usage:
    python3 -I tools/dv_lab.py [--addr 127.0.0.1] [--control 0]
        [--net dmr --net ysf ...]   (default: every network)
        [--log FILE] [--quiet]
        [--dmr-pass-file FILE]      (the DMR password; never printed)
        [--room "TEST ROOM"]        (the YSF room name the poll answers)

The control channel (a line-based TCP server on 127.0.0.1, port chosen with
--control, 0 picks a free port and prints it as "control <port>") lets a
test or a person drive the lab; see CONTROL_HELP below.
"""

import argparse
import hashlib
import heapq
import os
import random
import selectors
import socket
import sys
import time

# --------------------------------------------------------------------------
# Ports and tags, from docs/HS_NETWORKS.md and the firmware's own headers
# (app/dextra.h, app/hbp.h, app/ysfnet.h, app/m17net.h, crates/hsnet p25/nxdn).

PORTS = {
    "dextra": 30001,
    "dmr": 62031,
    "ysf": 42000,
    "m17": 17000,
    "p25": 41000,
    "nxdn": 41400,
}
NET_NAMES = list(PORTS)

# DExtra
DEXTRA_LINK_LEN = 11
DEXTRA_REPLY_LEN = 14
DEXTRA_POLL_LEN = 9
# DMR Homebrew
HBP_RPTL_LEN = 8
HBP_RPTK_LEN = 40
HBP_RPTC_LEN = 302
HBP_PING_LEN = 11
HBP_RPTCL_LEN = 9
HBP_DMRD_LEN = 55
HBP_DMRD_MIN = 53
# YSF
YSFN_POLL_LEN = 14
YSFN_DATA_LEN = 155
YSFN_CALL = 10
# M17
M17N_CONN_LEN = 11
M17N_CALL_LEN = 10
M17N_STREAM_LEN = 54
M17N_PING_S = 5.0
# P25
P25_POLL = 0xF0
P25_UNLINK = 0xF1
P25_POLL_LEN = 11
P25_STREAM_END = 0x80
P25_LDU1 = 0x66
P25_MAX_FRAME = 200
# The voice records of a superframe, 0x62..0x73: length, and where the 11
# IMBE bytes start (US 2017/0318132 A9 Table I and FIG. 4; the TAPR DCC 2016
# talk on P25 linking; docs/PROVENANCE.md). Written out here on its own,
# not taken from the firmware, so that the two are checked by each other.
P25_RECORDS = {
    0x62: (22, 10), 0x63: (14, 1), 0x64: (17, 5), 0x65: (17, 5), 0x66: (17, 5), 0x67: (17, 5),
    0x68: (17, 5), 0x69: (17, 5), 0x6A: (16, 4), 0x6B: (22, 10), 0x6C: (14, 1), 0x6D: (17, 5),
    0x6E: (17, 5), 0x6F: (17, 5), 0x70: (17, 5), 0x71: (17, 5), 0x72: (17, 5), 0x73: (16, 4),
}
# NXDN
NXDN_POLL = b"NXDNP"
NXDN_UNLINK = b"NXDNU"
NXDN_DATA = b"NXDND"
NXDN_POLL_LEN = 17
NXDN_DATA_LEN = 43
NXDN_FLAG_END = 0x08

STREAM_GAP_S = 0.2       # no frame for this long: a call has ended (parrot/log)

CONTROL_HELP = """\
dv_lab control commands (one per line; the reply is one line):
  PING                                  -> OK
  NETS                                  -> the enabled networks
  DMRPASS <password>                    -> OK   (sets the DMR password; never logged)
  ROOM <net> <text>                     -> OK   (the YSF room the poll answers)
  IMPAIR <net> [drop=F] [dup=F] [reorder=F] [delay=MS]  -> OK
  CLEARIMPAIR <net>                     -> OK
  PARROT <net> on|off [gap_ms]          -> OK
  RELAY <net> on|off                    -> OK   (relay to other linked clients; default on)
  PLAY <net> f0;f1;f2;... [gap_ms]      -> OK   (frames as ';'-joined hex, to the linked client)
  PLAYFILE <net> PATH [gap_ms]          -> OK
  RECORD <net> PATH|off                 -> OK
  LINKED <net>                          -> 1 or 0
  CLIENTS <net>                         -> the linked client addresses
  STAT <net>                            -> key=val ...
  STATALL                               -> net:key=val ... for every net
  RESET <net>                           -> OK   (counters and client state)
  WAITLINK <net> <seconds>              -> 1 (linked within the time) or 0
  QUIT                                  -> OK (the lab exits)
"""


def now():
    return time.monotonic()


class Impair:
    """Drop/dup/reorder/delay applied to what the lab sends to a client."""

    def __init__(self):
        self.drop = 0.0
        self.dup = 0.0
        self.reorder = 0.0
        self.delay = 0.0        # seconds
        self.held = None        # one frame held back for reordering

    def clear(self):
        self.__init__()


class Net:
    """One test network: its socket, its linked clients, its behaviour."""

    def __init__(self, lab, name):
        self.lab = lab
        self.name = name
        self.port = PORTS[name]
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 1 << 20)
        self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        try:
            self.sock.bind((lab.addr, self.port))
        except OSError as err:
            sys.exit("dv_lab: %s: UDP port %d can not be opened (%s). Windows keeps some ports to "
                     "itself: give another, e.g. --port %s=%d, and the same PORT in DV GW's SETUP."
                     % (name.upper(), self.port, err.strerror or err, name, 42062 if name == "dmr" else self.port + 100))
        self.sock.setblocking(False)
        self.clients = {}       # addr -> last_seen
        self.impair = Impair()
        self.relay = True
        self.parrot = False
        self.parrot_gap = 0.5
        self.parrot_buf = []    # frames of the current call, for parrot
        self.parrot_from = None
        self.record_fp = None
        self.last_frame_at = 0.0
        self.in_call = False
        # counters
        self.logins = 0
        self.naks = 0
        self.frames_in = 0
        self.frames_out = 0
        self.dropped = 0
        self.duped = 0
        self.reordered = 0
        self.ends = 0
        self.last_src = ""
        # M17 ping schedule
        self.m17_next_ping = 0.0

    def bound_port(self):
        return self.sock.getsockname()[1]

    # ---- logging -------------------------------------------------------
    def log(self, msg):
        self.lab.log("%s: %s" % (self.name.upper(), msg))

    # ---- sending, through the impairment layer -------------------------
    def send_raw(self, addr, data):
        try:
            self.sock.sendto(data, addr)
        except OSError:
            pass

    def send_frame(self, addr, data):
        """A voice/data frame to a client, with impairments applied."""
        im = self.impair
        if im.drop and random.random() < im.drop:
            self.dropped += 1
            return
        n = 1
        if im.dup and random.random() < im.dup:
            n = 2
            self.duped += 1
        # reorder: hold this one back, release the previous held one first
        if im.reorder and random.random() < im.reorder and im.held is None:
            im.held = (addr, data, n)
            self.reordered += 1
            return
        self._emit(addr, data, n)
        if im.held is not None:
            h = im.held
            im.held = None
            self._emit(h[0], h[1], h[2])

    def _emit(self, addr, data, n):
        for _ in range(n):
            if self.impair.delay > 0:
                self.lab.schedule(self.impair.delay, lambda a=addr, d=data: self._out(a, d))
            else:
                self._out(addr, data)

    def _out(self, addr, data):
        self.send_raw(addr, data)
        self.frames_out += 1

    # ---- the main entry: a datagram arrived ----------------------------
    def on_datagram(self, data, addr):
        self.clients_touch(addr)
        handled = self.handle_control(data, addr)
        if handled:
            return
        # not a control packet: a voice/data frame
        self.frames_in += 1
        if not self.in_call:
            self.in_call = True
            self.parrot_buf = []
            self.parrot_from = addr
            self.log("call started from %s" % (addr[1],))
        self.last_frame_at = now()
        if self.record_fp:
            self.record_fp.write(data.hex() + "\n")
            self.record_fp.flush()
        if self.parrot:
            self.parrot_buf.append(data)
        self.note_src(data)
        if self.is_end(data):
            self.end_call()
        if self.relay:
            for c in list(self.clients):
                if c != addr:
                    self.send_frame(c, data)

    def end_call(self):
        if not self.in_call:
            return
        self.in_call = False
        self.ends += 1
        self.log("call ended (%d frames in this call)" % len(self.parrot_buf)
                 if self.parrot else "call ended")
        if self.parrot and self.parrot_buf and self.parrot_from:
            frames = list(self.parrot_buf)
            dest = self.parrot_from
            self.log("parrot: replaying %d frames to %s" % (len(frames), dest[1]))
            self.play_frames(dest, frames, self.parrot_gap)
        self.parrot_buf = []

    def tick(self, t):
        # a call with no frame for a while has ended (gap-based)
        if self.in_call and t - self.last_frame_at > STREAM_GAP_S:
            self.end_call()
        # M17: the reflector pings each linked client every 5 s
        if self.name == "m17" and self.clients and t >= self.m17_next_ping:
            self.m17_next_ping = t + self.lab.m17_ping
            for c in list(self.clients):
                self.send_raw(c, b"PING" + b"\x00" * 6)

    # ---- helpers -------------------------------------------------------
    def clients_touch(self, addr):
        self.clients[addr] = now()

    def play_frames(self, addr, frames, gap_s):
        """Send a list of frame datagrams to a client, gap_s apart, through
        the impairment layer (so loss/dup/reorder can be exercised)."""
        d = 0.0
        for f in frames:
            self.lab.schedule(d, lambda a=addr, fr=f: self.send_frame(a, fr))
            d += gap_s if gap_s > 0 else 0.02

    def linked(self):
        return bool(self.clients)

    def note_src(self, data):
        pass

    def is_end(self, data):
        return False

    def handle_control(self, data, addr):
        """True if the datagram was a link/keepalive control packet (and
        answered); False if it is a voice/data frame to relay."""
        return False

    def reset(self):
        self.clients = {}
        self.parrot_buf = []
        self.parrot_from = None
        self.in_call = False
        self.logins = self.naks = 0
        self.frames_in = self.frames_out = 0
        self.dropped = self.duped = self.reordered = self.ends = 0
        self.last_src = ""

    def stat(self):
        return ("linked=%d clients=%d logins=%d naks=%d in=%d out=%d "
                "dropped=%d duped=%d reordered=%d ends=%d last_src=%s") % (
            1 if self.linked() else 0, len(self.clients), self.logins, self.naks,
            self.frames_in, self.frames_out, self.dropped, self.duped,
            self.reordered, self.ends, self.last_src or "-")


# --------------------------------------------------------------------------
# Per-network handshakes.

class DExtraNet(Net):
    def handle_control(self, data, addr):
        n = len(data)
        if n == DEXTRA_LINK_LEN:
            mod = data[9:10]
            if mod == b" ":
                self.log("unlink from %s" % (addr[1],))
                self.clients.pop(addr, None)
            else:
                self.logins += 1
                reply = bytes(data[:10]) + b"ACK\x00"      # DEXTRA_REPLY_LEN
                self.send_raw(addr, reply)
                self.log("link request module %s from %s: ACK" % (mod.decode("latin1"), addr[1]))
            return True
        if n == DEXTRA_POLL_LEN:
            self.send_raw(addr, data)                       # echo the poll
            return True
        return False

    def is_end(self, data):
        # DSVT voice frame: the stream-end bit is 0x40 in the sequence byte.
        return len(data) >= 15 and (data[14] & 0x40) != 0

    def note_src(self, data):
        # DSVT header carries MY1 at bytes 27..34 (8 bytes), as dextra_parse reads.
        if len(data) >= 35:
            s = bytes(data[27:35]).decode("latin1").strip()
            if s:
                self.last_src = s


class DmrNet(Net):
    def __init__(self, lab, name):
        super().__init__(lab, name)
        self.rptr_id = {}        # addr -> repeater id
        self.chal = {}           # addr -> challenge bytes

    def handle_control(self, data, addr):
        n = len(data)
        if n == HBP_RPTL_LEN and data[:4] == b"RPTL":
            self.rptr_id[addr] = data[4:8]
            c = os.urandom(4)
            self.chal[addr] = c
            self.send_raw(addr, b"RPTACK" + c)
            self.log("RPTL id %d from %s: challenge sent"
                     % (int.from_bytes(data[4:8], "big"), addr[1]))
            return True
        if n == HBP_RPTK_LEN and data[:4] == b"RPTK":
            c = self.chal.get(addr, b"")
            want = hashlib.sha256(c + self.lab.dmr_pass.encode("latin1")).digest()
            if bytes(data[8:40]) == want:
                self.send_raw(addr, b"RPTACK" + data[4:8])
                self.log("RPTK from %s: auth OK" % (addr[1],))
            else:
                self.naks += 1
                self.send_raw(addr, b"MSTNAK" + data[4:8])
                self.log("RPTK from %s: auth FAILED (MSTNAK)" % (addr[1],))
            return True
        if n == HBP_RPTC_LEN and data[:4] == b"RPTC":
            self.logins += 1
            self.send_raw(addr, b"RPTACK" + data[4:8])
            self.log("RPTC (config) from %s: linked" % (addr[1],))
            return True
        if n > HBP_RPTL_LEN and data[:4] == b"RPTO":
            self.send_raw(addr, b"RPTACK" + data[4:8])
            self.log("RPTO (options) from %s: ack" % (addr[1],))
            return True
        if n == HBP_PING_LEN and data[:7] == b"RPTPING":
            self.send_raw(addr, b"MSTPONG" + data[7:11])
            return True
        if n == HBP_RPTCL_LEN and data[:5] == b"RPTCL":
            self.log("RPTCL (close) from %s" % (addr[1],))
            self.clients.pop(addr, None)
            return True
        return False

    def is_end(self, data):
        # a DMRD frame type 2 (data sync) with the LC terminator; we use the
        # gap-based end for parrot. Only log DMRD frames here.
        return False

    def note_src(self, data):
        if len(data) >= HBP_DMRD_MIN and data[:4] == b"DMRD":
            self.last_src = str(int.from_bytes(data[5:8], "big"))  # DMRD source id

    def reset(self):
        super().reset()
        self.rptr_id = {}
        self.chal = {}


class YsfNet(Net):
    def handle_control(self, data, addr):
        n = len(data)
        if n == YSFN_POLL_LEN and data[:4] == b"YSFP":
            self.logins += 1
            room = self.lab.room.encode("latin1")[:10].ljust(10, b" ")
            self.send_raw(addr, b"YSFP" + room)
            self.log("YSFP poll from %s: linked (room %r)" % (addr[1], self.lab.room))
            return True
        if n == YSFN_POLL_LEN and data[:4] == b"YSFU":
            self.log("YSFU unlink from %s" % (addr[1],))
            self.clients.pop(addr, None)
            return True
        return False

    def note_src(self, data):
        # YSFD: "YSFD" + gateway(10) + source(10) + dest(10) + ...
        if len(data) >= 44 and data[:4] == b"YSFD":
            s = bytes(data[14:24]).decode("latin1").strip()
            if s:
                self.last_src = s


class M17Net(Net):
    def handle_control(self, data, addr):
        n = len(data)
        if n == M17N_CONN_LEN and data[:4] == b"CONN":
            self.logins += 1
            self.send_raw(addr, b"ACKN")
            self.m17_next_ping = now() + self.lab.m17_ping
            self.log("CONN from %s: ACKN (linked)" % (addr[1],))
            return True
        if n == M17N_CALL_LEN and data[:4] == b"PONG":
            return True                                     # keep-alive answer
        if (n == M17N_CALL_LEN or n == 4) and data[:4] == b"DISC":
            self.log("DISC from %s" % (addr[1],))
            self.clients.pop(addr, None)
            self.send_raw(addr, b"DISC")
            return True
        return False

    def is_end(self, data):
        # The stream packet's frame number has its top bit set on the last
        # one (M17N_LAST = 0x8000); the lab uses the gap-based end instead,
        # which needs no byte-offset assumption, so this stays simple.
        return False


class P25Net(Net):
    def __init__(self, lab, name):
        super().__init__(lab, name)
        self.voice_reset()

    def voice_reset(self):
        self.voice = 0           # voice records of the right shape
        self.bad = 0             # 0x62..0x73 of another length
        self.gaps = 0            # records not in the superframe's order
        self.next = None
        self.imbe = hashlib.sha256()     # over the voice bytes, in order

    def handle_control(self, data, addr):
        n = len(data)
        if n >= P25_POLL_LEN and data[0] == P25_POLL:
            self.logins += 1
            self.send_raw(addr, bytes(data[:P25_POLL_LEN]))  # echo accept
            self.log("poll from %s: accept" % (addr[1],))
            return True
        if n == 1 and data[0] == P25_UNLINK:
            self.log("unlink from %s" % (addr[1],))
            self.clients.pop(addr, None)
            return True
        if n > P25_MAX_FRAME:
            return True                                     # too big: dropped
        return False

    def is_end(self, data):
        return len(data) >= 1 and data[0] == P25_STREAM_END

    def note_src(self, data):
        if len(data) >= 4 and data[0] == P25_LDU1:
            self.last_src = str((data[1] << 16) | (data[2] << 8) | data[3])
        rec = P25_RECORDS.get(data[0]) if data else None
        if rec is None:
            return
        if len(data) != rec[0]:
            self.bad += 1
            return
        self.voice += 1
        self.imbe.update(data[rec[1]:rec[1] + 11])
        if self.next is not None and data[0] != self.next:
            self.gaps += 1
        self.next = 0x62 if data[0] == 0x73 else data[0] + 1

    def reset(self):
        super().reset()
        self.voice_reset()

    def stat(self):
        return super().stat() + " voice=%d badrec=%d gaps=%d imbe=%s" % (
            self.voice, self.bad, self.gaps, self.imbe.hexdigest()[:8])


class NxdnNet(Net):
    def __init__(self, lab, name):
        super().__init__(lab, name)
        self.tg = {}             # addr -> talkgroup

    def handle_control(self, data, addr):
        n = len(data)
        if n == NXDN_POLL_LEN and data[:5] == NXDN_POLL:
            self.logins += 1
            self.tg[addr] = int.from_bytes(data[15:17], "big")
            self.send_raw(addr, bytes(data))                # echo accept
            self.log("poll from %s tg %d: accept" % (addr[1], self.tg[addr]))
            return True
        if n == NXDN_POLL_LEN and data[:5] == NXDN_UNLINK:
            self.log("unlink from %s" % (addr[1],))
            self.clients.pop(addr, None)
            return True
        return False

    def is_end(self, data):
        return (len(data) == NXDN_DATA_LEN and data[:5] == NXDN_DATA
                and (data[9] & NXDN_FLAG_END) != 0)

    def note_src(self, data):
        if len(data) == NXDN_DATA_LEN and data[:5] == NXDN_DATA:
            self.last_src = str(int.from_bytes(data[5:7], "big"))

    def reset(self):
        super().reset()
        self.tg = {}


NET_CLASS = {
    "dextra": DExtraNet,
    "dmr": DmrNet,
    "ysf": YsfNet,
    "m17": M17Net,
    "p25": P25Net,
    "nxdn": NxdnNet,
}


# --------------------------------------------------------------------------

class Lab:
    def __init__(self, addr, nets, log_fp, quiet, dmr_pass, room, m17_ping=M17N_PING_S):
        self.addr = addr
        self.log_fp = log_fp
        self.quiet = quiet
        self.dmr_pass = dmr_pass          # never logged
        self.room = room
        self.m17_ping = m17_ping
        self.exit_with_parent = False
        self.sel = selectors.DefaultSelector()
        self.timers = []                  # heap of (due, seq, fn)
        self.seq = 0
        self.running = True
        self.nets = {}
        for name in nets:
            net = NET_CLASS[name](self, name)
            self.nets[name] = net
            self.sel.register(net.sock, selectors.EVENT_READ, ("net", net))
            self.log("%s listening on %s:%d" % (name.upper(), addr, net.bound_port()))

    def log(self, msg):
        if self.quiet and self.log_fp is None:
            return
        line = "%.3f %s" % (now(), msg)
        if self.log_fp:
            self.log_fp.write(line + "\n")
            self.log_fp.flush()
        if not self.quiet:
            print(line, file=sys.stderr, flush=True)

    def schedule(self, delay, fn):
        self.seq += 1
        heapq.heappush(self.timers, (now() + delay, self.seq, fn))

    # ---- control channel ----------------------------------------------
    def start_control(self, port):
        srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        srv.bind(("127.0.0.1", port))   # this computer only, whatever --addr is
        srv.listen(4)
        srv.setblocking(False)
        self.ctrl_srv = srv
        self.sel.register(srv, selectors.EVENT_READ, ("ctrl_accept", None))
        p = srv.getsockname()[1]
        print("control %d" % p, flush=True)
        self.log("control on %s:%d" % (self.addr, p))

    def ctrl_accept(self):
        try:
            conn, _ = self.ctrl_srv.accept()
        except OSError:
            return
        conn.setblocking(False)
        self.sel.register(conn, selectors.EVENT_READ, ("ctrl_conn", bytearray()))

    def ctrl_read(self, conn, buf):
        try:
            data = conn.recv(4096)
        except (BlockingIOError, OSError):
            return
        if not data:
            self.sel.unregister(conn)
            conn.close()
            return
        buf.extend(data)
        while b"\n" in buf:
            line, _, rest = buf.partition(b"\n")
            del buf[:]
            buf.extend(rest)
            reply = self.ctrl_command(line.decode("latin1").strip())
            try:
                conn.sendall((reply + "\n").encode("latin1"))
            except OSError:
                pass

    def ctrl_command(self, line):
        if not line:
            return "OK"
        parts = line.split()
        cmd = parts[0].upper()
        try:
            if cmd == "PING":
                return "OK"
            if cmd == "HELP":
                return CONTROL_HELP.replace("\n", " | ")
            if cmd == "NETS":
                return " ".join(self.nets)
            if cmd == "DMRPASS":
                self.dmr_pass = line.split(None, 1)[1] if len(parts) > 1 else ""
                return "OK"              # never echo the password
            if cmd == "ROOM":
                self.room = line.split(None, 2)[2]
                return "OK"
            if cmd == "QUIT":
                self.running = False
                return "OK"
            if cmd == "STATALL":
                return " ; ".join("%s %s" % (n, self.nets[n].stat()) for n in self.nets)
            net = self.nets.get(parts[1]) if len(parts) > 1 else None
            if net is None:
                return "ERR no such net"
            if cmd == "LINKED":
                return "1" if net.linked() else "0"
            if cmd == "CLIENTS":
                return " ".join("%s:%d" % a for a in net.clients) or "-"
            if cmd == "STAT":
                return net.stat()
            if cmd == "RESET":
                net.reset()
                return "OK"
            if cmd == "RELAY":
                net.relay = parts[2].lower() == "on"
                return "OK"
            if cmd == "CLEARIMPAIR":
                net.impair.clear()
                return "OK"
            if cmd == "IMPAIR":
                for kv in parts[2:]:
                    k, _, v = kv.partition("=")
                    if k == "drop":
                        net.impair.drop = float(v)
                    elif k == "dup":
                        net.impair.dup = float(v)
                    elif k == "reorder":
                        net.impair.reorder = float(v)
                    elif k == "delay":
                        net.impair.delay = float(v) / 1000.0
                return "OK"
            if cmd == "PARROT":
                net.parrot = parts[2].lower() == "on"
                if len(parts) > 3:
                    net.parrot_gap = float(parts[3]) / 1000.0
                return "OK"
            if cmd == "RECORD":
                if parts[2].lower() == "off":
                    if net.record_fp:
                        net.record_fp.close()
                        net.record_fp = None
                    return "OK"
                net.record_fp = open(parts[2], "w")
                return "OK"
            if cmd == "PLAY":
                if not net.clients:
                    return "ERR no client linked"
                frames = [bytes.fromhex(h) for h in parts[2].split(";") if h]
                gap = float(parts[3]) / 1000.0 if len(parts) > 3 else 0.02
                for c in list(net.clients):
                    net.play_frames(c, frames, gap)
                return "OK %d" % len(frames)
            if cmd == "PLAYFILE":
                if not net.clients:
                    return "ERR no client linked"
                gap = float(parts[3]) / 1000.0 if len(parts) > 3 else 0.02
                with open(parts[2]) as f:
                    frames = [bytes.fromhex(x.strip()) for x in f if x.strip()]
                for c in list(net.clients):
                    net.play_frames(c, frames, gap)
                return "OK %d" % len(frames)
            if cmd == "WAITLINK":
                deadline = now() + float(parts[2])
                while now() < deadline:
                    self.pump(0.02)
                    if net.linked():
                        return "1"
                return "1" if net.linked() else "0"
        except (IndexError, ValueError) as e:
            return "ERR %s" % e
        return "ERR unknown command"

    # ---- the main loop -------------------------------------------------
    def pump(self, timeout):
        # fire due timers
        t = now()
        while self.timers and self.timers[0][0] <= t:
            _, _, fn = heapq.heappop(self.timers)
            fn()
        for net in self.nets.values():
            net.tick(t)
        # wait for I/O, but no longer than the next timer
        wait = timeout
        if self.timers:
            wait = min(wait, max(0.0, self.timers[0][0] - now()))
        for key, _ in self.sel.select(wait):
            kind, obj = key.data
            if kind == "net":
                self.drain(obj)
            elif kind == "ctrl_accept":
                self.ctrl_accept()
            elif kind == "ctrl_conn":
                self.ctrl_read(key.fileobj, obj)

    def drain(self, net):
        while True:
            try:
                data, addr = net.sock.recvfrom(2048)
            except (BlockingIOError, OSError):
                break
            net.on_datagram(data, addr)

    def run(self):
        while self.running:
            self.pump(0.05)
            if self.exit_with_parent and os.getppid() == 1:
                self.log("parent gone; exiting")
                self.running = False


def main(argv):
    ap = argparse.ArgumentParser(description="a private DV test network (dv_lab)")
    ap.add_argument("--addr", default="127.0.0.1")
    ap.add_argument("--net", action="append", choices=NET_NAMES,
                    help="a network to run (repeatable; default all)")
    ap.add_argument("--port", action="append", default=[], metavar="NET=PORT",
                    help="another UDP port for a network, e.g. dmr=42062 (repeatable)")
    ap.add_argument("--parrot", action="store_true",
                    help="every network plays a call back after it ends")
    ap.add_argument("--control", type=int, default=None,
                    help="control TCP port (0 picks a free one and prints it)")
    ap.add_argument("--log", default=None, help="also write the log to this file")
    ap.add_argument("--quiet", action="store_true", help="no log to stderr")
    ap.add_argument("--dmr-pass-file", default=None,
                    help="file with the DMR password on its first line (never printed)")
    ap.add_argument("--room", default="TEST ROOM", help="the YSF room the poll answers")
    ap.add_argument("--m17-ping", type=float, default=M17N_PING_S,
                    help="seconds between the M17 reflector's pings (default 5)")
    ap.add_argument("--exit-with-parent", action="store_true",
                    help="exit if the launching process dies (for the test harness)")
    ap.add_argument("--seed", type=int, default=None, help="random seed (impairments)")
    args = ap.parse_args(argv)

    if args.seed is not None:
        random.seed(args.seed)
    dmr_pass = "passw0rd-test"
    if args.dmr_pass_file:
        with open(args.dmr_pass_file) as f:
            dmr_pass = f.readline().rstrip("\n")
    nets = args.net or NET_NAMES
    for p in args.port:
        name, _, n = p.partition("=")
        if name not in PORTS or not n.isdigit() or not 0 < int(n) < 65536:
            ap.error("--port %s: NET=PORT, NET one of %s" % (p, ", ".join(PORTS)))
        PORTS[name] = int(n)
    log_fp = open(args.log, "w") if args.log else None
    lab = Lab(args.addr, nets, log_fp, args.quiet, dmr_pass, args.room, args.m17_ping)
    lab.exit_with_parent = args.exit_with_parent
    for net in lab.nets.values():
        net.parrot = args.parrot
    if args.control is not None:
        lab.start_control(args.control)
    try:
        lab.run()
    except KeyboardInterrupt:
        pass
    finally:
        lab.log("shutting down")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
