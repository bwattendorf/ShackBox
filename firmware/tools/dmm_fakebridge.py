#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""A stand-in for the DMM bridge (docs/DMM.md): serves the DMM1 protocol
on TCP with made-up, changing readings, so MENU > TOOLS > DMM can be
tried with the radio on Wi-Fi and no meter or ESP32.

The radio sends "R\\n"; each one gets one line back, and the connection
stays open for the next (the radio may also connect anew each time):

    DMM1 seq=<n> ok=1 meter=FAKE fn=VDC val=12.613 unit=V flags=AUTO
    DMM1 seq=<n> ok=0 why=no-meter

Usage:
    python3 tools/dmm_fakebridge.py                 # 0.0.0.0:7060, a 12 V battery
    python3 tools/dmm_fakebridge.py --port 7061
    python3 tools/dmm_fakebridge.py --mode cycle    # VDC, ohms, mA, Hz, OL, no meter in turn
    python3 tools/dmm_fakebridge.py --mode ramp     # 10.0 V to 15.0 V and back: crosses alarm limits
    python3 tools/dmm_fakebridge.py --mode nometer
    python3 tools/dmm_fakebridge.py --bad 10        # every 10th answer a broken line

Then put the PC's address in \\IC-705\\DMM.TXT on the radio's card:
    HOST=192.168.1.50
    PORT=7060
Python 3.7 or later, standard library only. Ctrl+C stops it.
"""
import argparse
import math
import random
import socket
import socketserver
import threading
import time

START = time.monotonic()


def seq_now():
    """the meter's reading number: a real one updates about twice a second"""
    return int((time.monotonic() - START) * 2)


def battery(t):
    v = 12.6 + 0.35 * math.sin(t / 20.0) + random.uniform(-0.004, 0.004)
    return "fn=VDC val=%.3f unit=V flags=AUTO" % v


def ramp(t):
    x = (t / 60.0) % 2.0                # one minute up, one down
    v = 10.0 + 5.0 * (x if x < 1.0 else 2.0 - x)
    return "fn=VDC val=%.3f unit=V flags=AUTO" % v


CYCLE = [
    lambda t: battery(t),
    lambda t: "fn=VDC val=%.1f unit=mV flags=AUTO" % (450 + 30 * math.sin(t)),
    lambda t: "fn=OHM val=%.3f unit=kohm flags=AUTO" % (4.7 + random.uniform(-0.01, 0.01)),
    lambda t: "fn=OHM val=OL unit=Mohm flags=AUTO",
    lambda t: "fn=ADC val=%.2f unit=mA flags=HOLD" % (-120.5 + random.uniform(-0.5, 0.5)),
    lambda t: "fn=HZ val=%.4f unit=MHz flags=-" % (7.074 + random.uniform(-0.0001, 0.0001)),
    lambda t: "fn=TEMPC val=%.1f unit=C flags=LOWBAT" % (21.5 + math.sin(t / 7.0)),
    None,                               # no meter
]


def reading(mode):
    t = time.monotonic() - START
    head = "DMM1 seq=%d" % seq_now()
    if mode == "nometer":
        return head + " ok=0 why=no-meter"
    if mode == "ramp":
        return head + " ok=1 meter=FAKE " + ramp(t)
    if mode == "cycle":
        f = CYCLE[int(t / 15) % len(CYCLE)]     # 15 s each
        if f is None:
            return head + " ok=0 why=no-meter"
        return head + " ok=1 meter=FAKE " + f(t)
    return head + " ok=1 meter=FAKE " + battery(t)


class Handler(socketserver.StreamRequestHandler):
    def handle(self):
        peer = "%s:%d" % self.client_address
        n = 0
        self.request.settimeout(30)
        try:
            while True:
                line = self.rfile.readline(64)
                if not line:
                    break
                if line.strip() != b"R":
                    continue            # only "R" is a question
                n += 1
                text = reading(self.server.mode)
                end = b"\n"
                if self.server.bad and n % self.server.bad == 0:
                    kind = random.randrange(3)
                    if kind == 0:
                        text, end = text[:20], b""          # cut short: no newline
                    elif kind == 1:
                        text = "HELLO " + text              # not a DMM1 line
                    else:
                        text = text + " pad=" + "x" * 120   # too long
                out = text.encode("ascii") + end
                self.wfile.write(out)
                self.wfile.flush()
                if self.server.verbose:
                    print(peer, text)
        except (socket.timeout, ConnectionError):
            pass


class Server(socketserver.ThreadingTCPServer):
    allow_reuse_address = True
    daemon_threads = True


def main():
    ap = argparse.ArgumentParser(description="A fake DMM bridge (DMM1 protocol) for testing the radio's DMM page.")
    ap.add_argument("--host", default="0.0.0.0", help="address to listen on (default all)")
    ap.add_argument("--port", type=int, default=7060, help="TCP port (default 7060)")
    ap.add_argument("--mode", choices=["battery", "ramp", "cycle", "nometer"], default="battery")
    ap.add_argument("--bad", type=int, default=0, metavar="N", help="every Nth answer a broken line")
    ap.add_argument("-v", "--verbose", action="store_true", help="print each answer")
    a = ap.parse_args()
    srv = Server((a.host, a.port), Handler)
    srv.mode, srv.bad, srv.verbose = a.mode, a.bad, a.verbose
    print("fake DMM bridge on %s:%d, mode %s (Ctrl+C stops)" % (a.host, a.port, a.mode))
    t = threading.Thread(target=srv.serve_forever, daemon=True)
    t.start()
    try:
        while t.is_alive():
            t.join(1)
    except KeyboardInterrupt:
        pass
    srv.shutdown()


if __name__ == "__main__":
    main()
