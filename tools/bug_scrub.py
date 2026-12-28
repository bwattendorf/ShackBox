#!/usr/bin/env python3
"""Validate and scrub a ShackBox bug-report bundle before it is shared.

A bug bundle is what the radio's one-click "send a bug report" button writes
to the SD card (docs/BUG_BUNDLE.md): a folder (or a .zip of it) holding the
console log, the settings file, the version/build line, a screenshot, a card
file listing, and the beta-bug report fields.

The radio is meant to keep secrets out of the bundle, but a human (or an
older build) can still leave a password, a Wi-Fi name, an IP, a Bluetooth
address, a serial number, a GPS position or a full grid square in it. Before
a tester attaches the bundle to a public GitHub issue, run this tool: it
checks the bundle has the files it should and a readable version line, and it
SCRUBS the private data, in place or into a new clean .zip. Callsigns are
kept (a callsign is public); a grid square is cut back to its first four
characters.

It reports WHAT it redacted, by category and count, and never the values.

This tool reads a bundle that came off someone's SD card: treat it as
untrusted data. Run it isolated:

    python3 -I tools/bug_scrub.py path/to/BUGnnnn            # dry run: just check
    python3 -I tools/bug_scrub.py --out clean.zip path/to/BUGnnnn
    python3 -I tools/bug_scrub.py --in-place path/to/BUGnnnn
    python3 -I tools/bug_scrub.py --out clean.zip path/to/BUG0001.zip

Standard library only. It never crashes on a malformed bundle: it reports the
problem and carries on with the rest.

Test: python3 tools/test_bug_scrub.py
"""

import argparse
import os
import re
import sys
import tempfile
import zipfile

# --- what a bundle holds (docs/BUG_BUNDLE.md) ---------------------------------

# Files the bundle should always carry; validation fails if one is missing.
REQUIRED = ("REPORT.TXT", "VERSION.TXT")

# Files the bundle may carry; their absence is fine.
OPTIONAL = ("INFO.TXT", "LOG.TXT", "SETTINGS.BIN", "CARDLIST.TXT",
            "SCREEN.BMP", "SCREEN.PNG")

# Files that must NEVER be shared. If one is in the bundle it is dropped
# whole (reported as a "dropped_file"), never redacted and kept: they are
# either all secret or of no use in a bug report. Matched by name, any case.
# LOCS.TXT: the places a ham transmits from, home first (firmware/src/app/log_locs.h).
FORBIDDEN_NAMES = ("WIFI.TXT", "HOTSPOT.TXT", "WINLINK.TXT", "LOCS.TXT", "LOOKUP.TXT")
# ...plus these name patterns: the EEPROM backups (EEPR705/706.BIN and the
# dated A/B<YYMMDD>.BIN copies), any Icom .DAT package, and any logbook
# certificate file (docs/LOGGING_DESIGN.md B5.7): the loaded .p12, the sealed
# private key (CONFIG\TQ8\*.SEA), its record (*.CRT), the certificate itself
# (*.DER, with the ham's name and e-mail) and a signed log made with it
# (LOGS\TQ8\*.TQ8: the certificate is in it too). A bug bundle that
# holds one is REFUSED (validate() fails), not just scrubbed, so a tester
# cannot attach a private key to a public issue by accident.
FORBIDDEN_PATTERNS = (
    re.compile(r"(?i)^EEPR\d{3}\.BIN$"),
    re.compile(r"(?i)^[AB]\d{6}\.BIN$"),
    re.compile(r"(?i)^.+\.DAT$"),
)
# The certificate file kinds (also forbidden; see is_cert_file).
CERT_PATTERNS = (
    re.compile(r"(?i)^.+\.P12$"),
    re.compile(r"(?i)^.+\.SEA$"),
    re.compile(r"(?i)^.+\.CRT$"),
    re.compile(r"(?i)^.+\.DER$"),
    re.compile(r"(?i)^.+\.TQ8$"),
)

# Extensions we treat as text (everything else is sniffed; see is_text_bytes).
TEXT_EXTS = (".TXT", ".CSV", ".JSN", ".JSON", ".LOG", ".MD", ".CFG", ".INI")

REDACTED = "[redacted]"

# --- the private-data patterns ------------------------------------------------
#
# Each category has a reason to go. We collect every concrete value we redact
# (never shown to the user) so a second "backstop" pass can sweep it out of
# every other file too, including binaries, where the same string might hide.

# Lines of the shape  KEY = VALUE  or  KEY: VALUE  whose key looks secret.
_SECRET_KEY = re.compile(
    r"(?i)(pass(?:word|wd)?|pwd|secret|api[_-]?key|apikey|token|auth)")
_SSID_KEY = re.compile(r"(?i)(?:\b|_)ssid\b")     # SSID, WIFI.TXT's SAVED_SSID
_SERIAL_KEY = re.compile(r"(?i)serial(?:\s*(?:no|number|#))?")
_GPS_KEY = re.compile(r"(?i)\b(?:lat|long?|latitude|longitude|position)\b")
_KV = re.compile(r"^(\s*[^=:]+?\s*[=:]\s*)(\S.*?)(\s*)$")

# Tokens, applied to the remaining text.
_MAC = re.compile(r"\b(?:[0-9A-Fa-f]{2}:){5}[0-9A-Fa-f]{2}\b")
_IPV6 = re.compile(r"\b(?:[0-9A-Fa-f]{1,4}:){7}[0-9A-Fa-f]{1,4}\b")
_IPV4 = re.compile(r"\b(?:(?:25[0-5]|2[0-4]\d|1?\d?\d)\.){3}"
                   r"(?:25[0-5]|2[0-4]\d|1?\d?\d)\b")
_USB_ID = re.compile(r"\b[0-9A-Fa-f]{4}:[0-9A-Fa-f]{4}\b")
_GPS_PAIR = re.compile(r"[-+]?\d{1,3}\.\d{4,}\s*,\s*[-+]?\d{1,3}\.\d{4,}")
# A Maidenhead grid of 6 or 8 characters. The first four (field + square,
# e.g. FN42) are coarse enough to keep; the rest pins a home down, so drop it.
_GRID = re.compile(r"\b([A-R]{2}\d{2})([a-x]{2}(?:\d{2})?)\b")
# A mention of a logbook certificate in a text listing (CARDLIST.TXT from an
# older build): the CONFIG\TQ8 folder or a .p12/.sea/.crt file name. The
# folder and files themselves are dropped; this clears a stray reference.
_CERTREF = re.compile(r"(?i)(?:[\\/][^\s\\/]*)*[\\/]?TQ8[\\/][^\s]*"
                      r"|\b[^\s\\/]+\.(?:P12|SEA|CRT|DER|TQ8)\b")

MIN_SWEEP = 4  # don't backstop-sweep values shorter than this (too noisy)


class Scrubber:
    """Redacts private data from text and remembers the concrete values so
    they can be swept out of every file. One instance per bundle."""

    def __init__(self):
        self.counts = {}            # category -> count
        self.seen = {}              # category -> set of concrete values (str)
        self._learning = False      # learn values without counting them

    def _hit(self, cat, value):
        if not self._learning:
            self.counts[cat] = self.counts.get(cat, 0) + 1
        if value and len(value) >= MIN_SWEEP:
            self.seen.setdefault(cat, set()).add(value)

    def learn_text(self, text):
        """Pull the concrete private values out of text WITHOUT redacting or
        counting. Used on a forbidden file before it is dropped, so the values
        it held (a Wi-Fi name, a password) can still be swept out of the files
        that are kept, where the same value might also appear."""
        self._learning = True
        try:
            self.scrub_text(text)
        finally:
            self._learning = False

    def scrub_text(self, text):
        """Return the text with private data redacted. Updates the counts and
        the set of seen values as a side effect."""
        out_lines = []
        for line in text.splitlines(keepends=True):
            nl = ""
            body = line
            if body.endswith("\r\n"):
                body, nl = body[:-2], "\r\n"
            elif body.endswith("\n"):
                body, nl = body[:-1], "\n"
            out_lines.append(self._scrub_line(body) + nl)
        return "".join(out_lines)

    def _scrub_line(self, body):
        # Key = value lines first: a secret/SSID/serial/position value goes
        # whole, whatever it looks like.
        m = _KV.match(body)
        if m:
            key, value, trail = m.group(1), m.group(2), m.group(3)
            keytext = key.rstrip(" =:\t")
            if _SECRET_KEY.search(keytext):
                self._hit("password", value)
                return key + REDACTED + trail
            if _SSID_KEY.search(keytext):
                self._hit("ssid", value)
                return key + REDACTED + trail
            if _SERIAL_KEY.search(keytext):
                self._hit("serial", value)
                return key + REDACTED + trail
            if _GPS_KEY.search(keytext):
                self._hit("gps", value)
                return key + REDACTED + trail
        # Then token patterns anywhere on the line.
        return self._scrub_tokens(body)

    def _scrub_tokens(self, s):
        def mac(mt):
            self._hit("mac", mt.group(0))
            return REDACTED

        def usb(mt):
            self._hit("usb_id", mt.group(0))
            return REDACTED

        def ipv6(mt):
            self._hit("ip", mt.group(0))
            return REDACTED

        def ipv4(mt):
            self._hit("ip", mt.group(0))
            return REDACTED

        def gpspair(mt):
            self._hit("gps", mt.group(0))
            return REDACTED

        def grid(mt):
            self._hit("grid", mt.group(2))   # drop only the fine part
            return mt.group(1)

        def certref(mt):
            self._hit("cert", mt.group(0))
            return REDACTED

        # MAC / Bluetooth addresses before USB ids (both use hex), IPv6 before
        # IPv4, then the coordinate pair, the grid suffix, and a certificate
        # path or file name in a listing.
        s = _MAC.sub(mac, s)
        s = _IPV6.sub(ipv6, s)
        s = _IPV4.sub(ipv4, s)
        s = _USB_ID.sub(usb, s)
        s = _GPS_PAIR.sub(gpspair, s)
        s = _GRID.sub(grid, s)
        s = _CERTREF.sub(certref, s)
        return s

    def sweep_bytes(self, data):
        """Backstop: replace any concrete value we have redacted elsewhere,
        wherever it still appears in these raw bytes (a text value that leaked
        into a binary, or an unparsed copy). Returns the cleaned bytes."""
        for cat, values in self.seen.items():
            for value in values:
                vb = value.encode("utf-8", "replace")
                if len(vb) < MIN_SWEEP:
                    continue
                if vb in data:
                    n = data.count(vb)
                    data = data.replace(vb, b"*" * len(vb))
                    self.counts[cat] = self.counts.get(cat, 0) + n
        return data


# --- file helpers -------------------------------------------------------------

def is_cert_file(name):
    """A logbook certificate file (.p12, .sea, .crt): its private key or
    record must never be in a shared bundle (docs/LOGGING_DESIGN.md B5.7)."""
    base = os.path.basename(name)
    return any(p.match(base) for p in CERT_PATTERNS)


def is_forbidden(name):
    base = os.path.basename(name).upper()
    if base in FORBIDDEN_NAMES:
        return True
    if any(p.match(base) for p in FORBIDDEN_PATTERNS):
        return True
    return is_cert_file(name)


def is_text_name(name):
    return os.path.splitext(name)[1].upper() in TEXT_EXTS


def is_text_bytes(data):
    """Best-effort text sniff for a file with an unknown extension."""
    if b"\x00" in data:
        return False
    try:
        data.decode("utf-8")
        return True
    except UnicodeDecodeError:
        return False


def read_bytes(path):
    with open(path, "rb") as f:
        return f.read()


# --- validation ---------------------------------------------------------------

_VERSION_TOKEN = re.compile(r"\d+\.\d+(?:\.\d+)?(?:[-+][0-9A-Za-z.]+)?")


def parse_version(version_text):
    """Return the first readable version token in VERSION.TXT (or INFO.TXT), or
    None. The line is 'the build / version line' the radio prints as the first
    line of its console `info` (e.g. 'ShackBox 0.5.0-beta.1 ...')."""
    for line in version_text.splitlines():
        line = line.strip()
        if not line:
            continue
        m = _VERSION_TOKEN.search(line)
        if m:
            return m.group(0)
        # A line that names ShackBox but has no number is still a version line,
        # but it is not parseable to a version: keep looking, then fail.
    return None


def validate(names, version_text):
    """names: the set of base file names present (upper-cased). Returns a dict
    with ok, missing, version, version_ok, notes."""
    present = {n.upper() for n in names}
    missing = [r for r in REQUIRED if r not in present]
    version = parse_version(version_text) if version_text is not None else None
    version_ok = version is not None
    notes = []
    if version_text is None and "VERSION.TXT" not in missing:
        notes.append("VERSION.TXT present but could not be read as text")
    forbidden = sorted(n for n in names if is_forbidden(n))
    certs = sorted(n for n in names if is_cert_file(n))
    # A certificate file in the bundle FAILS validation (not merely a scrub):
    # a private key must never reach a public issue.
    ok = (not missing) and version_ok and not certs
    return {
        "ok": ok,
        "missing": missing,
        "version": version,
        "version_ok": version_ok,
        "forbidden_present": forbidden,
        "cert_present": certs,
        "notes": notes,
    }


# --- scrub a directory in place -----------------------------------------------

def scrub_dir(root, scrub):
    """Walk root, drop forbidden files, redact text files. Returns the list of
    base names kept (for the sweep and the output). Two passes: redact text
    first (so every concrete secret is known), then sweep every kept file."""
    dropped = []
    kept = []   # (abspath, basename)
    for dirpath, _dirs, files in os.walk(root):
        for fn in files:
            ap = os.path.join(dirpath, fn)
            if is_forbidden(fn):
                # Learn the secrets this file held before dropping it, so the
                # sweep can clear the same values from the files we keep.
                try:
                    data = read_bytes(ap)
                    if is_text_name(fn) or is_text_bytes(data):
                        scrub.learn_text(data.decode("utf-8", "replace"))
                except OSError:
                    pass
                try:
                    os.remove(ap)
                except OSError as e:
                    scrub_note(scrub, "could not remove %s: %s" % (fn, e))
                dropped.append(fn)
                scrub._hit("dropped_file", None)
                continue
            kept.append((ap, fn))

    # Pass 1: redact the text files.
    for ap, fn in kept:
        try:
            data = read_bytes(ap)
        except OSError as e:
            scrub_note(scrub, "could not read %s: %s" % (fn, e))
            continue
        if is_text_name(fn) or is_text_bytes(data):
            try:
                text = data.decode("utf-8", "replace")
                new = scrub.scrub_text(text)
                if new != text:
                    with open(ap, "wb") as f:
                        f.write(new.encode("utf-8"))
            except OSError as e:
                scrub_note(scrub, "could not write %s: %s" % (fn, e))

    # Pass 2: backstop sweep over every kept file (text and binary).
    for ap, fn in kept:
        try:
            data = read_bytes(ap)
        except OSError:
            continue
        swept = scrub.sweep_bytes(data)
        if swept != data:
            try:
                with open(ap, "wb") as f:
                    f.write(swept)
            except OSError as e:
                scrub_note(scrub, "could not write %s: %s" % (fn, e))

    return [fn for _ap, fn in kept], dropped


def scrub_note(scrub, msg):
    scrub.counts.setdefault("_notes", [])
    if isinstance(scrub.counts["_notes"], list):
        scrub.counts["_notes"].append(msg)


# --- bundle extraction (safe) -------------------------------------------------

def extract_zip(zip_path, dest):
    """Extract a .zip into dest, refusing path-traversal members. Returns the
    list of base names, or raises BundleError on a bad archive."""
    try:
        zf = zipfile.ZipFile(zip_path)
    except (zipfile.BadZipFile, OSError) as e:
        raise BundleError("not a readable .zip: %s" % e)
    names = []
    with zf:
        for info in zf.infolist():
            if info.is_dir():
                continue
            member = info.filename
            # Flatten to the base name under dest; refuse anything that would
            # escape (absolute paths, .. segments, drive letters).
            norm = member.replace("\\", "/")
            parts = [p for p in norm.split("/") if p not in ("", ".")]
            if any(p == ".." for p in parts) or norm.startswith("/") \
                    or (len(member) > 1 and member[1] == ":"):
                raise BundleError("unsafe path in .zip: %r" % member)
            if not parts:
                continue
            rel = os.path.join(*parts)
            target = os.path.join(dest, rel)
            os.makedirs(os.path.dirname(target) or dest, exist_ok=True)
            try:
                with zf.open(info) as src, open(target, "wb") as dst:
                    dst.write(src.read())
            except (zipfile.BadZipFile, OSError) as e:
                raise BundleError("could not extract %r: %s" % (member, e))
            names.append(os.path.basename(target))
    return names


class BundleError(Exception):
    """A bundle that cannot be opened at all (not a crash)."""


def gather_names(root):
    names = []
    for _d, _subs, files in os.walk(root):
        names.extend(files)
    return names


def read_text_file(root, basename):
    """Read a named file from the bundle tree as text, or None."""
    for dirpath, _d, files in os.walk(root):
        for fn in files:
            if fn.upper() == basename.upper():
                try:
                    return read_bytes(os.path.join(dirpath, fn)).decode(
                        "utf-8", "replace")
                except OSError:
                    return None
    return None


# --- top-level operations -----------------------------------------------------

def process(bundle, out_zip=None, in_place=False):
    """Validate the bundle and, if out_zip or in_place is set, scrub it.
    Returns (validation dict, report dict). Never raises for a malformed
    bundle: it puts the problem in the report's 'error'."""
    report = {"error": None, "counts": {}, "dropped": [], "kept": [],
              "wrote": None}

    work = None
    cleanup = None
    try:
        if os.path.isdir(bundle):
            if in_place:
                work = bundle
            else:
                work = tempfile.mkdtemp(prefix="bugscrub-")
                cleanup = work
                copy_tree(bundle, work)
        elif os.path.isfile(bundle):
            work = tempfile.mkdtemp(prefix="bugscrub-")
            cleanup = work
            try:
                extract_zip(bundle, work)
            except BundleError as e:
                report["error"] = str(e)
                return {"ok": False, "missing": [], "version": None,
                        "version_ok": False, "forbidden_present": [],
                        "notes": ["bundle could not be opened"]}, report
        else:
            report["error"] = "no such bundle: %s" % bundle
            return {"ok": False, "missing": list(REQUIRED), "version": None,
                    "version_ok": False, "forbidden_present": [],
                    "notes": []}, report

        names = gather_names(work)
        version_text = read_text_file(work, "VERSION.TXT")
        if version_text is None:
            version_text = read_text_file(work, "INFO.TXT")
        result = validate(names, version_text)

        if out_zip or in_place:
            scrub = Scrubber()
            kept, dropped = scrub_dir(work, scrub)
            report["counts"] = {k: v for k, v in scrub.counts.items()
                                if k != "_notes"}
            report["notes"] = scrub.counts.get("_notes", [])
            report["dropped"] = dropped
            report["kept"] = sorted(kept)
            if out_zip:
                try:
                    write_zip(work, out_zip)
                    report["wrote"] = out_zip
                except OSError as e:
                    report["error"] = "could not write %s: %s" % (out_zip, e)
            elif in_place:
                report["wrote"] = bundle
        return result, report
    finally:
        if cleanup:
            rmtree_quiet(cleanup)


def copy_tree(src, dst):
    for dirpath, _d, files in os.walk(src):
        rel = os.path.relpath(dirpath, src)
        target_dir = os.path.join(dst, rel) if rel != "." else dst
        os.makedirs(target_dir, exist_ok=True)
        for fn in files:
            try:
                with open(os.path.join(dirpath, fn), "rb") as s, \
                        open(os.path.join(target_dir, fn), "wb") as d:
                    d.write(s.read())
            except OSError:
                pass


def write_zip(root, out_zip):
    with zipfile.ZipFile(out_zip, "w", zipfile.ZIP_DEFLATED) as zf:
        for dirpath, _d, files in os.walk(root):
            for fn in sorted(files):
                ap = os.path.join(dirpath, fn)
                rel = os.path.relpath(ap, root)
                zf.write(ap, rel.replace(os.sep, "/"))


def rmtree_quiet(path):
    for dirpath, dirs, files in os.walk(path, topdown=False):
        for fn in files:
            try:
                os.remove(os.path.join(dirpath, fn))
            except OSError:
                pass
        for dn in dirs:
            try:
                os.rmdir(os.path.join(dirpath, dn))
            except OSError:
                pass
    try:
        os.rmdir(path)
    except OSError:
        pass


# --- CLI ----------------------------------------------------------------------

def format_report(result, report):
    lines = []
    lines.append("Validation:")
    if result["version_ok"]:
        lines.append("  version line: %s" % result["version"])
    else:
        lines.append("  version line: NOT readable")
    if result["missing"]:
        lines.append("  missing required files: %s"
                     % ", ".join(result["missing"]))
    else:
        lines.append("  required files: all present")
    if result.get("cert_present"):
        lines.append("  A LOGBOOK CERTIFICATE FILE is in the bundle; NEVER "
                     "share it: %s" % ", ".join(result["cert_present"]))
    if result["forbidden_present"]:
        lines.append("  files that must not be shared, found: %s"
                     % ", ".join(sorted(result["forbidden_present"])))
    for n in result.get("notes", []):
        lines.append("  note: %s" % n)
    lines.append("  result: %s" % ("OK" if result["ok"] else "PROBLEMS"))

    if report["wrote"] or report["counts"] or report["dropped"]:
        lines.append("")
        lines.append("Scrub:")
        counts = report["counts"]
        labels = [
            ("password", "passwords/tokens"),
            ("ssid", "Wi-Fi network names"),
            ("ip", "IP addresses"),
            ("mac", "MAC/Bluetooth addresses"),
            ("usb_id", "USB IDs"),
            ("serial", "serial numbers"),
            ("gps", "GPS positions"),
            ("grid", "grid squares trimmed to 4 chars"),
            ("cert", "certificate references removed"),
            ("dropped_file", "files dropped (never shared)"),
        ]
        any_redacted = False
        for key, label in labels:
            if counts.get(key):
                lines.append("  %-32s %d" % (label + ":", counts[key]))
                any_redacted = True
        if not any_redacted:
            lines.append("  nothing needed redacting")
        if report["dropped"]:
            lines.append("  dropped: %s" % ", ".join(sorted(report["dropped"])))
        for n in report.get("notes", []):
            lines.append("  note: %s" % n)
        if report["wrote"]:
            lines.append("  wrote: %s" % report["wrote"])
    if report["error"]:
        lines.append("")
        lines.append("Error: %s" % report["error"])
    return "\n".join(lines)


def main(argv=None):
    p = argparse.ArgumentParser(
        description="Validate and scrub a ShackBox bug-report bundle.")
    p.add_argument("bundle", help="the bundle folder or .zip")
    g = p.add_mutually_exclusive_group()
    g.add_argument("--out", metavar="ZIP",
                   help="write a scrubbed copy to this .zip (the bundle is "
                        "left untouched)")
    g.add_argument("--in-place", action="store_true",
                   help="scrub the bundle folder in place")
    args = p.parse_args(argv)

    result, report = process(args.bundle, out_zip=args.out,
                             in_place=args.in_place)
    print(format_report(result, report))

    if report["error"]:
        return 1
    if not result["ok"]:
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
