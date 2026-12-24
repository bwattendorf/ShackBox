#!/usr/bin/env python3
"""Tests for tools/bugreport_render.py: python3 tools/test_bugreport_render.py

Fake data only (a made-up Wi-Fi name and passwords, a made-up serial, a
made-up grid). W1BAW is the public callsign. Bundles are written to a
throwaway temp dir, never beside the tool.
"""
import contextlib
import io
import os
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bugreport_render as r  # noqa: E402

# A clean bundle, as a current radio build writes it (already redacted).
CLEAN = (
    "SHACKBOX-BUGREPORT 1\n"
    "[VERSION]\n"
    "ShackBox 0.6.0-beta.1 (APP 2026-12-22)\n"
    "Icom firmware: 1.40\n"
    "[WHERE]\n"
    "page: MENU > DIGITAL > NAVTEX\n"
    "grid: FN41\n"
    "[SETTINGS]\n"
    "Transmit: OFF\n"
    "KEYER macro 1: CQ CQ DE W1BAW\n"
    "[STARTLOG]\n"
    "rails on, flash id 9d 60 15\n"
    "Wi-Fi joined ***\n"
    "[LOG]\n"
    "entered *** at the prompt\n"
    "RSPI transfer timed out\n"
    "[SCREENSHOT]\n"
    "file: \\SHACKBOX\\BUGS\\BUG0001\\SCREEN.BMP\n"
)

# A dirty bundle, as an OLD build (or a hand edit) might leave it.
DIRTY = (
    "SHACKBOX-BUGREPORT 1\n"
    "[VERSION]\n"
    "SD serial: 31002233\n"
    "[WHERE]\n"
    "grid: FN41bp12\n"
    "[STARTLOG]\n"
    "Wi-Fi joined HOMENET ip 192.168.1.5\n"
    "bt addr 12:34:56:78:9a:bc\n"
)


def write(text):
    fd, path = tempfile.mkstemp(prefix="bugrpt-", suffix=".txt")
    with os.fdopen(fd, "w") as f:
        f.write(text)
    return path


def run(argv):
    """Run main(argv), returning (exit, stdout, stderr)."""
    out = io.StringIO()
    err = io.StringIO()
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
        code = r.main(argv)
    return code, out.getvalue(), err.getvalue()


def test_clean_renders_and_exits_zero():
    path = write(CLEAN)
    try:
        code, out, err = run([path])
    finally:
        os.remove(path)
    assert code == 0, (code, err)
    # Sections are titled and in order.
    assert "Version / build" in out
    assert "Where the bug happened" in out
    assert "Settings" in out
    assert "Start log" in out
    assert "Run log (tail)" in out
    assert "Screenshot" in out
    assert out.index("Version / build") < out.index("Settings") < out.index("Run log (tail)")
    # The useful content is shown.
    assert "ShackBox 0.6.0-beta.1" in out
    assert "page: MENU > DIGITAL > NAVTEX" in out
    assert "grid: FN41" in out
    assert "W1BAW" in out
    assert "RSPI transfer timed out" in out
    assert "SCREEN.BMP" in out
    # No sanity warning on a clean file.
    assert "WARNING" not in err


def test_dirty_is_flagged_without_leaking_values():
    path = write(DIRTY)
    try:
        code, out, err = run([path])
    finally:
        os.remove(path)
    assert code == 2, (code, err)
    assert "WARNING" in err
    # The categories are named...
    assert "long grid" in err
    assert "IPv4 address" in err or "MAC/Bluetooth address" in err
    assert "secret-looking key" in err  # "serial"/"wifi"
    # ...but no concrete private value is printed anywhere.
    for secret in ("31002233", "HOMENET", "192.168.1.5", "12:34:56:78:9a:bc", "FN41bp12"):
        assert secret not in err, secret
        # the renderer still SHOWS the bundle on stdout (it is the user's file),
        # but --check suppresses that; see the next test.


def test_check_only_suppresses_the_report():
    path = write(DIRTY)
    try:
        code, out, err = run(["--check", path])
    finally:
        os.remove(path)
    assert code == 2
    assert out == ""           # nothing rendered
    assert "WARNING" in err


def test_grid_four_is_clean_six_is_flagged():
    four = write("SHACKBOX-BUGREPORT 1\n[WHERE]\ngrid: FN41\n")
    six = write("SHACKBOX-BUGREPORT 1\n[WHERE]\ngrid: FN41bp\n")
    try:
        assert run([four])[0] == 0
        assert run([six])[0] == 2
    finally:
        os.remove(four)
        os.remove(six)


def test_callsign_is_not_flagged():
    path = write("SHACKBOX-BUGREPORT 1\n[SETTINGS]\ncall: W1BAW\n")
    try:
        code, out, err = run([path])
    finally:
        os.remove(path)
    assert code == 0, err
    assert "W1BAW" in out


def test_missing_magic_warns_but_still_renders():
    path = write("[VERSION]\nShackBox 0.6.0\n")
    try:
        code, out, err = run([path])
    finally:
        os.remove(path)
    assert code == 0
    assert "may not be a ShackBox bug report" in out
    assert "ShackBox 0.6.0" in out


def test_malformed_inputs_do_not_crash():
    # a file that does not exist
    code, out, err = run([os.path.join(tempfile.gettempdir(), "nope-bugrpt-xyz.txt")])
    assert code == 1
    # an empty file
    p = write("")
    try:
        assert run([p])[0] == 0
    finally:
        os.remove(p)
    # junk bytes (written as latin-1 so any byte is representable)
    fd, p = tempfile.mkstemp(prefix="bugrpt-")
    with os.fdopen(fd, "wb") as f:
        f.write(bytes(range(256)) * 4)
    try:
        code, out, err = run([p])     # must not raise
        assert code in (0, 2)
    finally:
        os.remove(p)
    # a stray preamble line before any section
    p = write("SHACKBOX-BUGREPORT 1\nloose line\n[LOG]\nx\n")
    try:
        code, out, err = run([p])
        assert code == 0
        assert "loose line" in out
    finally:
        os.remove(p)


def main():
    tests = [v for k, v in sorted(globals().items()) if k.startswith("test_")]
    for t in tests:
        t()
        print("ok", t.__name__)
    print("all %d passed" % len(tests))
    return 0


if __name__ == "__main__":
    sys.exit(main())
