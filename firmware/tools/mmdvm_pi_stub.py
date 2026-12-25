#!/usr/bin/env python3
"""A stand-in for the Pi host side of the MMDVM serial link.

This is the *host* half of the link that `crates/mmdvmmodem` (and the
`mmdvm-modem-sim` tool that wraps it) is the *modem* half of. It builds and
parses the frames a hotspot host would send and receive over USB, written in
our own code from the published MMDVM Specification (20150922); see
docs/MMDVM_MODEM_RESEARCH.md. No GPL source was read.

Used by firmware/tools/test_mmdvm_modem.py to drive the whole chain on a PC:
this side writes host->modem frames to the sim's stdin and reads modem->host
frames from its stdout, so the framing, the generic handshake and the
receive path can be exercised end to end without a radio.

The `0xF0` frame type here is a TEST-ONLY convention the sim understands to
inject pretend-received traffic or flip the modem's transmit enable; it is
not part of the MMDVM protocol.
"""

import select
import subprocess

FRAME_START = 0xE0

# Opcodes (the "type" byte).
GET_VERSION = 0x00
GET_STATUS = 0x01
SET_CONFIG = 0x02
SET_MODE = 0x03
CAL = 0x08
DSTAR_HEADER = 0x10
DSTAR_DATA = 0x11
DSTAR_LOST = 0x12
DSTAR_EOT = 0x13
DMR_DATA = 0x18
DMR_SET_EOT = 0x19
DMR_CACH_SHORT_LC = 0x1A
DMR_IDLE = 0x1B
DMR_TX_START = 0x1C
DMR_LOST = 0x1D
YSF_DATA = 0x20
YSF_SET_EOT = 0x21
YSF_LOST = 0x22
OP_ACK = 0x70
OP_NAK = 0x7F

# Test-only inject frame type (NOT MMDVM).
INJECT = 0xF0

# Mode states.
ST_IDLE = 0
ST_DSTAR = 1
ST_DMR = 2
ST_YSF = 3
ST_CAL = 99

# Mode-enable / enabled-modes bits.
M_DSTAR = 0x01
M_DMR = 0x02
M_YSF = 0x04


def build(ty, payload=b""):
    """Build a whole frame: 0xE0, length (whole frame), type, payload."""
    payload = bytes(payload)
    total = 3 + len(payload)
    if total > 255:
        raise ValueError("frame too long for a one-byte length")
    return bytes([FRAME_START, total, ty]) + payload


def frame_type(frame):
    return frame[2] if len(frame) >= 3 else None


def payload(frame):
    if len(frame) < 2:
        return None
    length = frame[1]
    if length < 3 or len(frame) < length:
        return None
    return frame[3:length]


# ---- Host -> modem command builders ----


def get_version():
    return build(GET_VERSION)


def get_status():
    return build(GET_STATUS)


def set_config(invert, mode_enable, tx_delay_ms, init_state, rx_level, tx_level):
    return build(
        SET_CONFIG,
        [invert, mode_enable, tx_delay_ms, init_state, rx_level, tx_level],
    )


def set_mode(state):
    return build(SET_MODE, [state])


def cal_tx(on):
    return build(CAL, [1 if on else 0])


def dstar_header(data41):
    return build(DSTAR_HEADER, data41)


def dstar_data(data12):
    return build(DSTAR_DATA, data12)


def dstar_eot():
    return build(DSTAR_EOT)


def dmr_data(control, burst33):
    return build(DMR_DATA, bytes([control]) + bytes(burst33))


def dmr_set_eot(control):
    return build(DMR_SET_EOT, [control])


def dmr_tx_start():
    return build(DMR_TX_START)


def ysf_data(data120):
    return build(YSF_DATA, data120)


def ysf_set_eot():
    return build(YSF_SET_EOT)


# ---- Test-only inject builders (0xF0) ----


def inject_enable_tx(on):
    return build(INJECT, [0x01, 1 if on else 0])


def inject_rx_dstar_header(data41):
    return build(INJECT, bytes([0x10]) + bytes(data41))


def inject_rx_dstar_data(data12):
    return build(INJECT, bytes([0x11]) + bytes(data12))


def inject_rx_dstar_lost():
    return build(INJECT, [0x12])


def inject_rx_dstar_eot():
    return build(INJECT, [0x13])


def inject_rx_dmr(control, burst33):
    return build(INJECT, bytes([0x18, control]) + bytes(burst33))


def inject_rx_dmr_lost(control):
    return build(INJECT, [0x1D, control])


def inject_rx_ysf(data120):
    return build(INJECT, bytes([0x20]) + bytes(data120))


def inject_rx_ysf_lost():
    return build(INJECT, [0x22])


# ---- Reply parsers ----


def parse_status(frame):
    """Return a dict for a Get Status reply, or None if it is not one."""
    if frame_type(frame) != GET_STATUS:
        return None
    p = payload(frame)
    if p is None or len(p) != 7:
        return None
    return {
        "enabled_modes": p[0],
        "state": p[1],
        "flags": p[2],
        "dstar_buf": p[3],
        "dmr_slot1_buf": p[4],
        "dmr_slot2_buf": p[5],
        "ysf_buf": p[6],
    }


def parse_version(frame):
    if frame_type(frame) != GET_VERSION:
        return None
    p = payload(frame)
    if p is None or len(p) < 1:
        return None
    return {"proto": p[0], "text": bytes(p[1:])}


def parse_ack(frame):
    if frame_type(frame) != OP_ACK:
        return None
    p = payload(frame)
    if p is None or len(p) != 1:
        return None
    return {"cmd": p[0]}


def parse_nak(frame):
    if frame_type(frame) != OP_NAK:
        return None
    p = payload(frame)
    if p is None or len(p) != 2:
        return None
    return {"cmd": p[0], "reason": p[1]}


class Pi:
    """Drives a modem subprocess (the `mmdvm-modem-sim` tool) as a Pi would.

    Writes whole frames to the modem's stdin; reads whole frames from its
    stdout, one byte at a time with a timeout, resynchronising on the frame
    start so stray bytes never wedge the reader.
    """

    def __init__(self, proc):
        self.proc = proc

    def send(self, frame):
        self.proc.stdin.write(frame)
        self.proc.stdin.flush()

    def send_bytes(self, data):
        """Send raw bytes (for garbage/split-frame tests)."""
        self.proc.stdin.write(bytes(data))
        self.proc.stdin.flush()

    def close_stdin(self):
        try:
            self.proc.stdin.close()
        except (BrokenPipeError, ValueError):
            pass

    def _read_byte(self, deadline_fd, timeout):
        r, _, _ = select.select([deadline_fd], [], [], timeout)
        if not r:
            return None
        b = self.proc.stdout.read(1)
        if not b:
            return None
        return b[0]

    def read_frame(self, timeout=1.0):
        """Read one whole frame, or None on timeout/EOF. Leading noise is
        dropped (the reader resyncs on 0xE0)."""
        fd = self.proc.stdout
        # Find the frame start.
        start = None
        while True:
            b = self._read_byte(fd, timeout)
            if b is None:
                return None
            if b == FRAME_START:
                start = b
                break
        length = self._read_byte(fd, timeout)
        if length is None or length < 3:
            return None
        rest = bytearray()
        while len(rest) < length - 2:
            b = self._read_byte(fd, timeout)
            if b is None:
                return None
            rest.append(b)
        return bytes([FRAME_START, length]) + bytes(rest)


def spawn_modem(binary, modes=0x07, version="ShackBox MMDVM test"):
    """Start the modem sim and return (proc, Pi)."""
    proc = subprocess.Popen(
        [binary, "--modes", "0x%02x" % modes, "--version", version],
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        bufsize=0,
    )
    return proc, Pi(proc)
