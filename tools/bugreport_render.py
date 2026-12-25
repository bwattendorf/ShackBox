#!/usr/bin/env python3
"""Turn a ShackBox one-file bug report into a readable report.

The radio's one-click bug report writes ONE already-redacted text file to the
SD card (the `bugreport` crate, docs/BUG_REPORT.md): a `SHACKBOX-BUGREPORT 1`
magic line, then `[VERSION]`, `[WHERE]`, `[SETTINGS]`, `[STARTLOG]`, `[LOG]`
and `[SCREENSHOT]` sections. The radio redacts every secret as it writes, so
unlike the folder bundle (docs/BUG_BUNDLE.md, tools/bug_scrub.py) this file is
safe to share as it is.

This tool reads that file and prints a tidy report: the version and where the
bug happened first, then the settings, then the start log and the tail of the
run log, then the screenshot reference. It is for reading a report someone
attached to an issue.

It also runs a light SANITY check for anything that still looks private (a
6/8-character grid, an IP, a MAC/Bluetooth address, a USB id, a key that looks
like a password). The radio strips these at the source, so a hit means the
file was not written by a current build (or was edited); the tool prints a
warning and still shows the report. It never prints a value it flags.

This reads a file that came off someone's SD card: treat it as untrusted.
Run it isolated:

    python3 -I tools/bugreport_render.py path/to/BUGRPT.TXT
    python3 -I tools/bugreport_render.py --check path/to/BUGRPT.TXT   # only the sanity check

Standard library only. It never crashes on a malformed file: it reports the
problem and shows what it can. Exit 0 = read and clean, 1 = tool/file error,
2 = read but the sanity check found something that looks private.
"""

import argparse
import re
import sys

MAGIC = "SHACKBOX-BUGREPORT"

# Section order for the readable report; unknown sections are shown after.
ORDER = ["VERSION", "WHERE", "SETTINGS", "STARTLOG", "LOG", "SCREENSHOT"]

# Sanity patterns (what a current build would already have removed).
GRID_RE = re.compile(r"\b[A-R]{2}[0-9]{2}[A-X]{2}([0-9]{2})?\b", re.I)
IPV4_RE = re.compile(r"\b(?:\d{1,3}\.){3}\d{1,3}\b")
MAC_RE = re.compile(r"\b(?:[0-9A-Fa-f]{2}:){5}[0-9A-Fa-f]{2}\b")
USB_RE = re.compile(r"\b[0-9A-Fa-f]{4}:[0-9A-Fa-f]{4}\b")
SECRET_KEY_RE = re.compile(
    r"(?i)\b(passw|pwd|psk|ssid|wifi|wlan|wpa|secret|token|api[ _-]?key|"
    r"serial|eeprom)\b"
)


def read_text(path):
    """The file's bytes as text (latin-1 never fails), or None on error."""
    try:
        with open(path, "rb") as f:
            data = f.read()
    except OSError as e:
        print("bugreport_render: cannot read %s: %s" % (path, e), file=sys.stderr)
        return None
    # The bundle is ASCII; decode forgivingly so junk cannot crash us.
    return data.decode("latin-1")


def parse(text):
    """Split into (magic_ok, [(section, [lines])...]). Lines keep no newline."""
    lines = text.splitlines()
    magic_ok = bool(lines) and lines[0].startswith(MAGIC)
    sections = []
    current = None
    body = []
    start = 1 if magic_ok else 0
    for line in lines[start:]:
        m = re.match(r"^\[([A-Z0-9_]+)\]$", line)
        if m:
            if current is not None:
                sections.append((current, body))
            current = m.group(1)
            body = []
        elif current is None:
            # Stray lines before the first section (keep under a pseudo head).
            if line.strip():
                if not sections or sections[-1][0] != "(preamble)":
                    sections.append(("(preamble)", []))
                sections[-1][1].append(line)
        else:
            body.append(line)
    if current is not None:
        sections.append((current, body))
    return magic_ok, sections


def sanity(sections):
    """Return a list of (category, count) for anything that looks private.

    Never returns the values themselves.
    """
    counts = {}

    def bump(cat):
        counts[cat] = counts.get(cat, 0) + 1

    for name, body in sections:
        for line in body:
            # A secret-looking key (the radio drops these lines whole).
            if SECRET_KEY_RE.search(line.split(":", 1)[0].split("=", 1)[0]):
                bump("secret-looking key")
            # A grid longer than four characters.
            if GRID_RE.search(line):
                bump("long grid")
            if MAC_RE.search(line):
                bump("MAC/Bluetooth address")
            elif IPV4_RE.search(line):
                # MAC first so it is not also counted as four numbers.
                bump("IPv4 address")
            if USB_RE.search(line) and not MAC_RE.search(line):
                bump("USB id")
    return sorted(counts.items())


def render(magic_ok, sections):
    """A readable report as one string."""
    out = []
    if not magic_ok:
        out.append("(warning: missing or wrong first line; "
                   "this may not be a ShackBox bug report)")
        out.append("")
    by_name = {}
    for name, body in sections:
        by_name.setdefault(name, []).extend(body)
    shown = set()
    titles = {
        "VERSION": "Version / build",
        "WHERE": "Where the bug happened",
        "SETTINGS": "Settings",
        "STARTLOG": "Start log",
        "LOG": "Run log (tail)",
        "SCREENSHOT": "Screenshot",
        "(preamble)": "Before the first section",
    }
    names = ORDER + [n for n in by_name if n not in ORDER]
    for name in names:
        if name not in by_name or name in shown:
            continue
        shown.add(name)
        body = [ln for ln in by_name[name] if ln.strip() != ""]
        title = titles.get(name, name)
        out.append("== %s ==" % title)
        if not body:
            out.append("  (none)")
        else:
            for ln in body:
                out.append("  " + ln)
        out.append("")
    return "\n".join(out).rstrip() + "\n"


def main(argv=None):
    ap = argparse.ArgumentParser(description="Render a ShackBox bug report.")
    ap.add_argument("path", help="the bug-report file (e.g. BUGRPT.TXT)")
    ap.add_argument("--check", action="store_true",
                    help="only run the sanity check; print no report")
    args = ap.parse_args(argv)

    text = read_text(args.path)
    if text is None:
        return 1

    magic_ok, sections = parse(text)
    hits = sanity(sections)

    if not args.check:
        sys.stdout.write(render(magic_ok, sections))

    if hits:
        print("", file=sys.stderr)
        print("bugreport_render: WARNING -- this file still contains things "
              "that look private:", file=sys.stderr)
        for cat, n in hits:
            print("  %s: %d" % (cat, n), file=sys.stderr)
        print("A current build strips these at the source, so this file was "
              "likely written by an old build or edited by hand. Do not share "
              "it until it is cleaned (see tools/bug_scrub.py).", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
