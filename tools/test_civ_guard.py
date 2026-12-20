"""Tests for tools/civ_guard.py: python3 tools/test_civ_guard.py"""

import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import civ_guard as g  # noqa: E402

fails = 0


def check(cond, msg):
    global fails
    if not cond:
        fails += 1
        print("FAIL:", msg)


def frame(cmd, payload=b""):
    return bytes([0xFE, 0xFE, 0xA4, 0xE0, cmd]) + bytes(payload) + b"\xFD"


def refused(f):
    try:
        g.check_frame(f)
        return False
    except g.Forbidden:
        return True


# Every service sub D0..EF, with no data and with every data byte.
for sub in range(0xD0, 0xF0):
    check(refused(frame(0x1A, [sub])), "1A %02X" % sub)
    for d in range(0xFC):
        check(refused(frame(0x1A, [sub, d])), "1A %02X %02X" % (sub, d))
    check(g.forbidden(0x1A, [sub]).why == "Service", "why %02X" % sub)
# The block's edges.
for sub in list(range(0x00, 0xD0)) + list(range(0xF0, 0xFC)):
    r = g.forbidden(0x1A, [sub, 0])
    check(r is None or r.why != "Service", "1A %02X not service" % sub)
# Keying and protected settings.
for cmd, p in [(0x1C, [0, 1]), (0x1C, [1, 2]), (0x17, b"CQ"), (0x17, b""), (0x28, [0, 1]),
               (0x22, [0]), (0x16, [0x46, 1]), (0x24, [0, 0, 1]), (0x24, [1, 2]),
               (0x1E, [3]), (0x1A, [5, 1, 0x23, 1])]:
    check(refused(frame(cmd, p)), "%02X %r" % (cmd, p))
# Allowed.
for cmd, p in [(0x03, []), (0x04, []), (0x1C, [0]), (0x15, [2]), (0x19, [0]), (0x1A, [0, 0, 0, 0, 1]),
               (0x1A, [5, 1, 0x23]), (0x1E, [1])]:
    check(not refused(frame(cmd, p)), "allowed %02X %r" % (cmd, p))
# Not one frame.
for bad in [b"", frame(0x03)[:-1], frame(0x03) + frame(0x1A, [0xD0]), bytes([0xFE, 0xFE, 0xA4, 0xE0, 0x1A, 0xFC, 0xFD])]:
    check(refused(bad), "malformed %s" % bad.hex())
# First match wins: 24 00 xx is the power setting, not "undocumented".
check(g.forbidden(0x24, [0, 1]).why == "TxPowerSetting", "24 00 order")

if fails:
    print("test_civ_guard: %d failed" % fails)
    sys.exit(1)
print("test_civ_guard: ok")
