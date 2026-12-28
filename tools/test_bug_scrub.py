#!/usr/bin/env python3
"""Tests for tools/bug_scrub.py: python3 tools/test_bug_scrub.py

The fixture bundle is built here, in a throwaway temp directory, with FAKE
private data only (no real secrets, call sign W1BAW is public and kept). It is
never written next to the tool's own code.
"""

import os
import sys
import tempfile
import zipfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bug_scrub as b  # noqa: E402

fails = 0


def check(cond, msg):
    global fails
    if not cond:
        fails += 1
        print("FAIL:", msg)


# The FAKE private data. If any of these strings survives a scrub, the tool
# failed. (All invented; the IPs are RFC1918/private, the call sign is public.)
FAKE_WIFI_PW = "hunter2secretpw"
FAKE_SAVED_PW = "cabin-madeup-pw"
FAKE_SAVED_SSID = "MadeUpCabinNet"
FAKE_CONSOLE_PW = "letmein12345"
FAKE_DMR_PW = "dmrpass98765"
FAKE_API_KEY = "ABCDEF0123456789apikey"
FAKE_SSID = "HOMENET"
FAKE_IP1 = "10.0.1.42"
FAKE_IP2 = "192.168.4.7"
FAKE_MAC = "12:34:56:78:9a:bc"
FAKE_USB = "1234:abcd"
FAKE_SERIAL = "03001234"
FAKE_LAT = "41.823456"
FAKE_LON = "-71.412345"
FAKE_GRID6 = "FN41bp"
CALLSIGN = "W1BAW"
GRID4 = "FN41"

SECRETS = [FAKE_SAVED_PW, FAKE_SAVED_SSID, FAKE_WIFI_PW, FAKE_CONSOLE_PW, FAKE_DMR_PW, FAKE_API_KEY, FAKE_SSID,
           FAKE_IP1, FAKE_IP2, FAKE_MAC, FAKE_USB, FAKE_SERIAL,
           FAKE_LAT, FAKE_LON, FAKE_GRID6]


def build_fixture(root, include_forbidden=True):
    """Write a full, realistic bundle into root."""
    def w(name, text):
        with open(os.path.join(root, name), "w", newline="") as f:
            f.write(text)

    w("VERSION.TXT",
      "ShackBox 0.5.0-beta.1 (APP 2026-12-22)\r\n"
      "Icom 1.40 E, region US\r\n"
      "DSP 715e28f5, FPGA stock\r\n"
      "Serial: %s\r\n" % FAKE_SERIAL)

    w("REPORT.TXT",
      "Radio model: E (export)\r\n"
      "Icom firmware version: 1.40\r\n"
      "Mode/band/frequency: USB 40 m 7.074 MHz\r\n"
      "Page/screen: MENU > DIGITAL > NAVTEX\r\n"
      "Steps to reproduce:\r\n"
      "  1. open NAVTEX\r\n"
      "  2. wait\r\n"
      "What you expected: messages appear\r\n"
      "What happened: radio returned to BOOT\r\n"
      "Call sign: %s\r\n"
      "My grid: %s\r\n" % (CALLSIGN, FAKE_GRID6))

    w("INFO.TXT",
      "ShackBox 0.5.0-beta.1\r\n"
      "USB address 4, 100 requests\r\n"
      "found as ic705.local at %s and %s\r\n"
      "BT module paired: %s\r\n"
      "USB id %s\r\n"
      "last GPS fix: %s, %s\r\n"
      % (FAKE_IP1, FAKE_IP2, FAKE_MAC, FAKE_USB, FAKE_LAT, FAKE_LON))

    w("LOG.TXT",
      "I 00012 start\r\n"
      "I 00033 a saved one, " + FAKE_SAVED_SSID + " with " + FAKE_SAVED_PW + "\r\n"
      "I 00034 wifi join %s\r\n"
      "W 00099 heard %s on 40 m\r\n"   # a callsign in the log: must survive
      "I 00120 my grid %s\r\n"
      % (FAKE_IP1, CALLSIGN, FAKE_GRID6))

    w("CARDLIST.TXT",
      "IC-705/APP.BIN 1698496\r\n"
      "IC-705/BOOT.BIN 262144\r\n"
      "SHACKBOX/LOGS/CONTEST.TXT 4096\r\n")

    # A binary file with a leaked secret in it (the settings blob), to prove
    # the backstop sweep reaches binaries.
    blob = (b"\x00\x01SETTINGS\x00" + FAKE_CONSOLE_PW.encode() +
            b"\x00\xff" + FAKE_SSID.encode() + b"\x00")
    with open(os.path.join(root, "SETTINGS.BIN"), "wb") as f:
        f.write(blob)

    # A screenshot (not really a BMP, just bytes; no secret).
    with open(os.path.join(root, "SCREEN.BMP"), "wb") as f:
        f.write(b"BM" + b"\x00" * 64)

    if include_forbidden:
        # These must be dropped whole, never shared.
        w("WIFI.TXT",
          "WLAN=ON\r\nSSID=%s\r\nPASSWORD=%s\r\n"
          "NAME=IC705\r\nCONSOLE_PASSWORD=%s\r\n"
          "SAVED_SSID=%s\r\nSAVED_PASSWORD=%s\r\n"
          % (FAKE_SSID, FAKE_WIFI_PW, FAKE_CONSOLE_PW, FAKE_SAVED_SSID, FAKE_SAVED_PW))
        w("HOTSPOT.TXT", "DMR_PASSWORD=%s\r\n" % FAKE_DMR_PW)
        w("LOOKUP.TXT", "QRZ_USER=%s\r\nQRZ_PASSWORD=%s\r\nHAMQTH_PASSWORD=%s\r\n"
          % (CALLSIGN, FAKE_API_KEY, FAKE_DMR_PW))
        w("EEPR705.BIN", "")
        w("A261222.BIN", "")
        # a key=value secret in a kept text file (Winlink settings copied in)
        w("NOTES.TXT",
          "api_key=%s\r\n"
          "console_password = %s\r\n"
          "dmr password: %s\r\n"
          % (FAKE_API_KEY, FAKE_CONSOLE_PW, FAKE_DMR_PW))


def read_all_bytes(root):
    """Concatenate every file left in root (for the 'no secret remains' check)."""
    out = b""
    for dirpath, _d, files in os.walk(root):
        for fn in files:
            with open(os.path.join(dirpath, fn), "rb") as f:
                out += b"\n--%s--\n" % fn.encode() + f.read()
    return out


def test_scrub_removes_all_secrets():
    work = tempfile.mkdtemp(prefix="bugtest-")
    try:
        build_fixture(work)
        result, report = b.process(work, in_place=True)

        blob = read_all_bytes(work)
        for s in SECRETS:
            check(s.encode() not in blob,
                  "secret still present after scrub: %s" % s)

        # The call sign and the 4-char grid prefix survive.
        check(CALLSIGN.encode() in blob, "call sign was wrongly removed")
        check(GRID4.encode() in blob, "4-char grid prefix was wrongly removed")

        # Forbidden files are gone.
        names = {n.upper() for n in b.gather_names(work)}
        for gone in ("WIFI.TXT", "HOTSPOT.TXT", "LOOKUP.TXT", "EEPR705.BIN", "A261222.BIN"):
            check(gone not in names, "forbidden file not dropped: %s" % gone)

        # Kept files are still there.
        for keep in ("VERSION.TXT", "REPORT.TXT", "LOG.TXT", "SETTINGS.BIN"):
            check(keep in names, "kept file went missing: %s" % keep)

        check(result["ok"], "a complete bundle should validate OK")
        check(result["version"] == "0.5.0-beta.1",
              "version parsed wrong: %r" % result["version"])
    finally:
        b.rmtree_quiet(work)


def test_report_counts():
    work = tempfile.mkdtemp(prefix="bugtest-")
    try:
        build_fixture(work)
        _result, report = b.process(work, in_place=True)
        c = report["counts"]
        # 5 forbidden files dropped: WIFI, HOTSPOT, LOOKUP, EEPR705, A261222.
        check(c.get("dropped_file") == 5,
              "dropped_file count wrong: %r" % c.get("dropped_file"))
        # The SSID appears as SSID= only in the dropped WIFI.TXT, but its value
        # is learned before that file is dropped and then swept out of the
        # SETTINGS.BIN copy, so it is counted at least once.
        check(c.get("ssid", 0) >= 1, "SSID not redacted: %r" % c.get("ssid"))
        check(c.get("password", 0) >= 1, "no passwords redacted: %r" % c)
        check(c.get("ip", 0) >= 2, "IPs not all redacted: %r" % c.get("ip"))
        check(c.get("mac", 0) >= 1, "MAC/BT not redacted")
        check(c.get("usb_id", 0) >= 1, "USB id not redacted")
        check(c.get("serial", 0) >= 1, "serial not redacted")
        check(c.get("gps", 0) >= 1, "GPS not redacted")
        check(c.get("grid", 0) >= 1, "grid not trimmed")
        # The report must not contain any secret value.
        text = b.format_report(_result, report)
        for s in SECRETS:
            check(s not in text, "report leaked a value: %s" % s)
    finally:
        b.rmtree_quiet(work)


def test_ssid_in_kept_file_is_swept_from_binary():
    """If a kept text file carries SSID=, the value is learned and swept out of
    the binary too (the realistic worst case)."""
    work = tempfile.mkdtemp(prefix="bugtest-")
    try:
        os.makedirs(work, exist_ok=True)
        with open(os.path.join(work, "VERSION.TXT"), "w", newline="") as f:
            f.write("ShackBox 0.5.0-beta.1\r\n")
        with open(os.path.join(work, "REPORT.TXT"), "w", newline="") as f:
            f.write("SSID=%s\r\ncall %s\r\n" % (FAKE_SSID, CALLSIGN))
        with open(os.path.join(work, "SETTINGS.BIN"), "wb") as f:
            f.write(b"\x00" + FAKE_SSID.encode() + b"\x00")
        b.process(work, in_place=True)
        blob = read_all_bytes(work)
        check(FAKE_SSID.encode() not in blob,
              "SSID leaked into binary was not swept")
        check(CALLSIGN.encode() in blob, "call sign wrongly removed")
    finally:
        b.rmtree_quiet(work)


def test_out_zip_leaves_original_untouched():
    work = tempfile.mkdtemp(prefix="bugtest-")
    outdir = tempfile.mkdtemp(prefix="bugout-")
    out_zip = os.path.join(outdir, "clean.zip")
    try:
        build_fixture(work)
        _result, report = b.process(work, out_zip=out_zip)
        check(os.path.isfile(out_zip), "out zip was not written")
        # original still has the forbidden files and the raw secret
        orig = read_all_bytes(work)
        check(FAKE_WIFI_PW.encode() in orig,
              "original bundle should be left untouched by --out")
        # the zip must be clean
        with zipfile.ZipFile(out_zip) as zf:
            zblob = b""
            names = set()
            for info in zf.infolist():
                names.add(os.path.basename(info.filename).upper())
                zblob += zf.read(info)
        for s in SECRETS:
            check(s.encode() not in zblob,
                  "secret present in --out zip: %s" % s)
        check("WIFI.TXT" not in names, "forbidden file present in --out zip")
    finally:
        b.rmtree_quiet(work)
        b.rmtree_quiet(outdir)


def test_zip_input():
    work = tempfile.mkdtemp(prefix="bugtest-")
    outdir = tempfile.mkdtemp(prefix="bugout-")
    in_zip = os.path.join(outdir, "BUG0001.zip")
    out_zip = os.path.join(outdir, "clean.zip")
    try:
        build_fixture(work)
        with zipfile.ZipFile(in_zip, "w") as zf:
            for fn in b.gather_names(work):
                zf.write(os.path.join(work, fn), "BUG0001/" + fn)
        result, report = b.process(in_zip, out_zip=out_zip)
        check(result["ok"], "zip bundle should validate OK")
        with zipfile.ZipFile(out_zip) as zf:
            zblob = b"".join(zf.read(i) for i in zf.infolist())
        for s in SECRETS:
            check(s.encode() not in zblob, "secret in scrubbed zip: %s" % s)
    finally:
        b.rmtree_quiet(work)
        b.rmtree_quiet(outdir)


def test_malformed_bundles_do_not_crash():
    # 1. A path that does not exist.
    result, report = b.process("/no/such/bundle/here", in_place=False)
    check(not result["ok"], "missing bundle should not validate")
    check(report["error"] is not None, "missing bundle should report an error")

    # 2. A file that is not a zip.
    outdir = tempfile.mkdtemp(prefix="bugbad-")
    try:
        bad = os.path.join(outdir, "notazip.zip")
        with open(bad, "wb") as f:
            f.write(b"this is not a zip file at all \x00\x01")
        result, report = b.process(bad, in_place=False)
        check(report["error"] is not None, "bad zip should report an error")
        check(not result["ok"], "bad zip should not validate")

        # 3. An empty directory (no required files).
        empty = tempfile.mkdtemp(prefix="bugempty-")
        result, report = b.process(empty, in_place=False)
        check(not result["ok"], "empty bundle should not validate")
        check(set(result["missing"]) == set(b.REQUIRED),
              "empty bundle should miss all required files")
        b.rmtree_quiet(empty)

        # 4. A bundle with a VERSION.TXT that has no version number.
        nov = tempfile.mkdtemp(prefix="bugnov-")
        with open(os.path.join(nov, "VERSION.TXT"), "w") as f:
            f.write("ShackBox (no number here)\n")
        with open(os.path.join(nov, "REPORT.TXT"), "w") as f:
            f.write("steps\n")
        result, report = b.process(nov, in_place=True)
        check(not result["version_ok"],
              "a version line with no number should not be version_ok")
        check(not result["ok"], "unparseable version should fail validation")
        b.rmtree_quiet(nov)

        # 5. A zip with a path-traversal member is refused, not written out.
        slip = os.path.join(outdir, "slip.zip")
        with zipfile.ZipFile(slip, "w") as zf:
            zf.writestr("../evil.txt", "x")
        result, report = b.process(slip, in_place=False)
        check(report["error"] is not None, "zip-slip should be refused")
        check(not os.path.exists(os.path.join(outdir, "evil.txt")),
              "zip-slip wrote a file outside the bundle!")
    finally:
        b.rmtree_quiet(outdir)


def test_grid_trim_keeps_four():
    sc = b.Scrubber()
    out = sc.scrub_text("grid FN41bp and MM00aa33 here, call W1BAW\n")
    check("FN41" in out and "FN41bp" not in out, "6-char grid not trimmed")
    check("MM00" in out and "MM00aa33" not in out, "8-char grid not trimmed")
    check("W1BAW" in out, "call sign wrongly touched by grid rule")


def test_version_parser():
    check(b.parse_version("ShackBox 0.5.0-beta.1 (APP ...)") == "0.5.0-beta.1",
          "version parse 1")
    check(b.parse_version("ShackBox 0.7\n") == "0.7", "version parse 2")
    check(b.parse_version("no version at all") is None, "version parse none")
    check(b.parse_version("") is None, "version parse empty")


FAKE_KEY_BYTES = b"FAKE-SEALED-PRIVATE-KEY-DO-NOT-SHARE-0123456789"


def test_cert_files_fail_and_drop():
    """A bundle with a logbook certificate file is REFUSED and the files are
    dropped; a card listing's references to them are redacted."""
    with tempfile.TemporaryDirectory() as d:
        build_fixture(d, include_forbidden=False)
        # the loaded file, the sealed key, its record, in the bundle by mistake
        with open(os.path.join(d, "K1ABC.P12"), "wb") as f:
            f.write(FAKE_KEY_BYTES)
        with open(os.path.join(d, "C1.SEA"), "wb") as f:
            f.write(FAKE_KEY_BYTES)
        with open(os.path.join(d, "C1.CRT"), "wb") as f:
            f.write(b"a made-up cert record")
        # a card listing that still names the folder and the files
        with open(os.path.join(d, "CARDLIST.TXT"), "w", newline="") as f:
            f.write("\\SHACKBOX\\CONFIG\\TQ8\\C1.SEA  2048\r\n"
                    "\\SHACKBOX\\CONFIG\\TQ8\\C1.CRT  900\r\n"
                    "\\IC-705\\K1ABC.P12  1982\r\n"
                    "\\SHACKBOX\\LOGS\\LOG.TXT  40000\r\n")

        # dry run: refused, the files named
        result, _ = b.process(d)
        check(not result["ok"], "a bundle with a certificate file must be refused")
        check(set(result.get("cert_present", [])) == {"K1ABC.P12", "C1.SEA", "C1.CRT"},
              "cert_present lists the three files: %r" % result.get("cert_present"))

        # scrub: the files are dropped, the listing references removed, the key gone
        with tempfile.TemporaryDirectory() as out:
            zp = os.path.join(out, "clean.zip")
            result, report = b.process(d, out_zip=zp)
            check(not result["ok"], "still refused after a scrub")
            zf = zipfile.ZipFile(zp)
            names = set(os.path.basename(n) for n in zf.namelist())
            for gone in ("K1ABC.P12", "C1.SEA", "C1.CRT"):
                check(gone not in names, "certificate file not dropped: %s" % gone)
            check("CARDLIST.TXT" in names, "the card listing itself is kept")
            cardlist = zf.read([n for n in zf.namelist()
                                if n.upper().endswith("CARDLIST.TXT")][0])
            check(b"TQ8" not in cardlist, "the TQ8 folder reference is removed")
            check(b".P12" not in cardlist.upper() and b".SEA" not in cardlist.upper(),
                  "the cert file references are removed from the listing")
            check(b"LOG.TXT" in cardlist, "an ordinary listing line is kept")
            for n in zf.namelist():
                check(FAKE_KEY_BYTES not in zf.read(n),
                      "the sealed key bytes survived in %s" % n)



def test_places_are_dropped():
    """LOG SEND's LOCS.TXT is where the operator lives: dropped whole."""
    with tempfile.TemporaryDirectory() as d:
        build_fixture(d, include_forbidden=False)
        with open(os.path.join(d, "LOCS.TXT"), "w") as f:
            f.write("LOC Home\nGRID FN42ab\nSTATE MA\nCNTY Madeupshire\n")
        zp = os.path.join(d, "clean.zip")
        b.process(d, out_zip=zp)
        zf = zipfile.ZipFile(zp)
        for n in zf.namelist():
            check(os.path.basename(n).upper() != "LOCS.TXT", "LOCS.TXT is dropped")
            check(b"Madeupshire" not in zf.read(n), "the county survived in %s" % n)


def main():
    test_places_are_dropped()
    test_cert_files_fail_and_drop()
    test_scrub_removes_all_secrets()
    test_report_counts()
    test_ssid_in_kept_file_is_swept_from_binary()
    test_out_zip_leaves_original_untouched()
    test_zip_input()
    test_malformed_bundles_do_not_crash()
    test_grid_trim_keeps_four()
    test_version_parser()
    if fails:
        print("\n%d check(s) FAILED" % fails)
        return 1
    print("all bug_scrub tests passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
