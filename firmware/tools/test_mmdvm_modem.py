#!/usr/bin/env python3
"""Whole-chain host test for the MMDVM modem.

Builds the `mmdvm-modem-sim` tool (the modem side, `crates/mmdvmmodem`) and
drives it with the Python Pi-host stand-in (`mmdvm_pi_stub.py`), as a Pi
would over USB: the generic handshake, the receive path, the transmit lock,
and the three robustness cases the task names — garbage bytes, a frame split
over many reads, and a cable pulled mid-call.

Nothing keys a radio and no call signs appear; the voice/data frames are
opaque bytes with recognisable patterns. Prints `N checks, M failed`; exits
non-zero if any failed.

    python3 firmware/tools/test_mmdvm_modem.py
"""

import os
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, HERE)

import mmdvm_pi_stub as pi  # noqa: E402

CHECKS = 0
FAILED = 0


def check(cond, what):
    global CHECKS, FAILED
    CHECKS += 1
    if not cond:
        FAILED += 1
        print("  FAIL:", what)


def pat(n, seed):
    return bytes([(seed + i) * 7 + 0x11 & 0xFF for i in range(n)])


def build_sim():
    """Build the sim and return its path, or None if the build failed."""
    binary = os.path.join(ROOT, "target", "release", "mmdvm-modem-sim")
    try:
        r = subprocess.run(
            ["cargo", "build", "--release", "-p", "mmdvm-modem-sim"],
            cwd=ROOT,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
        )
    except FileNotFoundError:
        print("  FAIL: cargo not found to build the sim")
        return None
    if r.returncode != 0:
        print("  FAIL: sim did not build:")
        print(r.stdout.decode(errors="replace"))
        return None
    if not os.path.exists(binary):
        print("  FAIL: sim binary missing after build:", binary)
        return None
    return binary


def enable_all(host):
    host.send(pi.set_config(0, pi.M_DSTAR | pi.M_DMR | pi.M_YSF, 10, pi.ST_IDLE, 128, 128))
    return host.read_frame()


def scenario_handshake(binary):
    proc, host = pi.spawn_modem(binary)
    try:
        host.send(pi.get_version())
        ver = pi.parse_version(host.read_frame())
        check(ver is not None, "got a version reply")
        if ver:
            check(ver["proto"] == 0x01, "protocol version is 0x01")
            check(b"ShackBox" in ver["text"], "version text names ShackBox")

        ack = pi.parse_ack(enable_all(host))
        check(ack is not None and ack["cmd"] == pi.SET_CONFIG, "Set Config is ACKed")

        host.send(pi.get_status())
        st = pi.parse_status(host.read_frame())
        check(st is not None, "got a status reply")
        if st:
            check(st["enabled_modes"] == 0x07, "all three modes enabled")
            check(st["dstar_buf"] > 0 and st["ysf_buf"] > 0, "enabled modes advertise buffers")
            check(st["flags"] & 0x01 == 0, "not transmitting after config")

        host.send(pi.set_mode(pi.ST_DSTAR))
        ack = pi.parse_ack(host.read_frame())
        check(ack is not None and ack["cmd"] == pi.SET_MODE, "Set Mode is ACKed")
    finally:
        host.close_stdin()
        proc.wait(timeout=5)


def scenario_receive_path(binary):
    proc, host = pi.spawn_modem(binary)
    try:
        enable_all(host)
        # Inject a received DMR burst; expect it back as a DMR data frame.
        burst = pat(33, 5)
        host.send(pi.inject_rx_dmr(0x80 | 0x20, burst))  # slot 2, voice sync
        f = host.read_frame()
        check(f is not None and pi.frame_type(f) == pi.DMR_DATA, "received DMR forwarded")
        if f:
            p = pi.payload(f)
            check(p is not None and p[0] == (0x80 | 0x20), "DMR control preserved")
            check(p is not None and bytes(p[1:]) == burst, "DMR burst bytes preserved")

        # A received YSF frame.
        ydata = pat(120, 9)
        host.send(pi.inject_rx_ysf(ydata))
        f = host.read_frame()
        check(f is not None and pi.frame_type(f) == pi.YSF_DATA, "received YSF forwarded")
        check(f is not None and bytes(pi.payload(f)) == ydata, "YSF bytes preserved")

        # A received D-STAR header and lost.
        hdr = pat(41, 2)
        host.send(pi.inject_rx_dstar_header(hdr))
        f = host.read_frame()
        check(f is not None and pi.frame_type(f) == pi.DSTAR_HEADER, "received D-STAR header")
        host.send(pi.inject_rx_dstar_lost())
        f = host.read_frame()
        check(f is not None and pi.frame_type(f) == pi.DSTAR_LOST, "received D-STAR lost")
    finally:
        host.close_stdin()
        proc.wait(timeout=5)


def scenario_receive_disabled_mode(binary):
    # Only D-STAR enabled; a received DMR burst must not be forwarded.
    proc, host = pi.spawn_modem(binary, modes=pi.M_DSTAR)
    try:
        host.send(pi.set_config(0, pi.M_DSTAR, 10, pi.ST_IDLE, 128, 128))
        host.read_frame()  # the ACK
        host.send(pi.inject_rx_dmr(0, pat(33, 1)))
        f = host.read_frame(timeout=0.4)
        check(f is None, "DMR not forwarded when the mode is disabled")
    finally:
        host.close_stdin()
        proc.wait(timeout=5)


def scenario_transmit_lock(binary):
    proc, host = pi.spawn_modem(binary)
    try:
        enable_all(host)
        # Transmit enable is off at start: a DMR start must not key.
        host.send(pi.dmr_tx_start())
        resp = host.read_frame(timeout=0.4)
        check(resp is None, "no reply to a transmit start while locked")
        host.send(pi.get_status())
        st = pi.parse_status(host.read_frame())
        check(st is not None and st["flags"] & 0x01 == 0, "still not transmitting while locked")

        # Turn the modem's transmit enable on (test control), then start.
        host.send(pi.inject_enable_tx(True))
        host.send(pi.dmr_tx_start())
        host.send(pi.get_status())
        st = pi.parse_status(host.read_frame())
        check(st is not None and st["flags"] & 0x01 == 1, "transmitting once enabled")

        # End of transmission drops it.
        host.send(pi.dmr_set_eot(0))
        host.send(pi.get_status())
        st = pi.parse_status(host.read_frame())
        check(st is not None and st["flags"] & 0x01 == 0, "EOT ends the transmission")
    finally:
        host.close_stdin()
        proc.wait(timeout=5)


def scenario_transmit_wrong_mode(binary):
    # DMR not enabled, transmit enabled: a DMR frame is NAKed WrongMode.
    proc, host = pi.spawn_modem(binary, modes=pi.M_DSTAR)
    try:
        host.send(pi.set_config(0, pi.M_DSTAR, 10, pi.ST_IDLE, 128, 128))
        host.read_frame()  # ACK
        host.send(pi.inject_enable_tx(True))
        host.send(pi.dmr_data(0, pat(33, 1)))
        nak = pi.parse_nak(host.read_frame())
        check(nak is not None, "a disabled-mode transmit frame is NAKed")
        if nak:
            check(nak["cmd"] == pi.DMR_DATA, "the NAK names the DMR data command")
            check(nak["reason"] == 2, "the NAK reason is Wrong Mode")
    finally:
        host.close_stdin()
        proc.wait(timeout=5)


def scenario_garbage_resync(binary):
    proc, host = pi.spawn_modem(binary)
    try:
        # Leading garbage, then a real command.
        host.send_bytes([0x00, 0x11, 0x22, 0x7E, 0xAB])
        host.send(pi.get_version())
        ver = pi.parse_version(host.read_frame())
        check(ver is not None, "resynced after garbage and answered")
        # Garbage between two commands.
        host.send_bytes([0xFF] * 7)
        host.send(pi.get_status())
        st = pi.parse_status(host.read_frame())
        check(st is not None, "resynced again between commands")
    finally:
        host.close_stdin()
        proc.wait(timeout=5)


def scenario_split_frame(binary):
    proc, host = pi.spawn_modem(binary)
    try:
        frame = pi.get_status()
        for b in frame:
            host.send_bytes([b])
            time.sleep(0.001)
        st = pi.parse_status(host.read_frame())
        check(st is not None, "a frame split one byte at a time still parses")
    finally:
        host.close_stdin()
        proc.wait(timeout=5)


def scenario_cable_pulled(binary):
    proc, host = pi.spawn_modem(binary)
    try:
        # Send a partial frame (header, no payload), then pull the cable.
        host.send_bytes([pi.FRAME_START, 15, pi.DSTAR_DATA, 0x01, 0x02])
        host.close_stdin()
        rc = proc.wait(timeout=5)
        check(rc == 0, "modem exits cleanly when the cable is pulled mid-frame")
    except subprocess.TimeoutExpired:
        proc.kill()
        check(False, "modem hung when the cable was pulled mid-frame")


def main():
    binary = build_sim()
    if binary is None:
        print("test_mmdvm_modem: 1 checks, 1 failed")
        return 1
    scenario_handshake(binary)
    scenario_receive_path(binary)
    scenario_receive_disabled_mode(binary)
    scenario_transmit_lock(binary)
    scenario_transmit_wrong_mode(binary)
    scenario_garbage_resync(binary)
    scenario_split_frame(binary)
    scenario_cable_pulled(binary)
    print("test_mmdvm_modem: %d checks, %d failed" % (CHECKS, FAILED))
    return 1 if FAILED else 0


if __name__ == "__main__":
    sys.exit(main())
