#!/usr/bin/env python3
"""An app is not the radio (docs/APP_PLATFORM.md "The portability rule"): a
card app's sources name no driver, register, FPGA word, RAM address or
other thing of this board. They ask the kit (apps/kit), so that a port to
another radio (the IC-7110) is the base radio and the kit, and the apps
go over as they are.

    python3 tools/app_port.py [SRC]     what is found, against the list of
                                        what is known; exit 1 if they differ
    python3 tools/app_port.py --list    what is found now, as the list has it

Checked: every .c and .h of apps/ but apps/kit's (the kit is this board's
part), EXTRA, sources of an app that are not in its folder, and what the
page apps link of app/ (apps/pages.mk). Refused in
them:
  - #include of a header of drivers/, board/, rtos/ or include/, but ALLOWED's
  - the names of NAMES (the radio's state and calls, RAM_*, a RAM or
    register address, a write to the settings, the transmit switch, limits,
    the Wi-Fi module, its settings, a server on the network)

tools/app_port_known.txt lists what an app still names and why; an entry
no longer true fails too, so the list only gets shorter.
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
KNOWN = Path(__file__).resolve().parent / "app_port_known.txt"

# sources of an app outside apps/ (app_go.c is ShackBox's tile, not the app's)
EXTRA = ["app/js8_dict.c", "app/js8_dict.h", "app/js8_rx.c", "app/js8_rx.h", "app/js8_tx.c", "app/js8_tx.h", "app/js8_ui.c", "app/js8_ui.h"]

# of drivers/, rtos/, include/: what is the same on every radio
ALLOWED = {
    "input.h", "keys.h", "dials.h",     # the kit's input events and their names
    "gps.h",                            # the position and the time, as data
    "ontime.h",                         # UTC for what must be on time, as data (the GPS's, or a PC's)
    "settings.h",                       # read (settings_get); a write is refused below
    "tx_guard.h",                       # the transmit gate, asked and never set
    "FreeRTOSConfig.h", "errors.h", "heap_room.h",
}                                       # and shackbox_*.h, the library's
NAMES = [
    ("radio state", r"\bradio\.[a-z]\w*|\bradio_(?:tx|key|tone|link)\.[a-z]\w*"),
    ("radio call", r"(?<!\.)\bradio_\w+"),     # those drivers/radio.h has (radio_names)
    ("scope or DSP call", r"\b(?:scope|dsp|fpga|sublink|rf|adc|eeprom|i2c)_\w+\s*\("),
    ("RAM address", r"\bRAM_[A-Z]\w*|\b0x2[0-9][0-9A-Fa-f]{6}[uUlL]*\b"),
    ("register address", r"\b0x(?:E8|FC|3F)[0-9A-Fa-f]{6}[uUlL]*\b"),
    ("settings write", r"\bsettings_(?:set|update|save|flush)\b"),
    ("transmit switch or limit", r"\btx_guard_(?:set\w*|test_fpga\w*|load_\w+|operator)\b|\btx_enable\w*"),
    # Wi-Fi is the kit's (kit_wifi.h): an app makes its connections, and
    # serves nothing, turns nothing on and writes no WIFI.TXT
    ("Wi-Fi module or its settings", r"\bwifi_\w+\s*\(|\bnwp_\w+\s*\(|\bsl_[A-Z]\w+\s*\("),
    ("server on the network", r"\b(?:netcon|web|tci|tci_server)_\w+\s*\("),
    ("pin or FPGA word", r"\bpin_set\b|\brf_dac\b|\brf_frame\b|\bFB\b"),
]


def strip(s):
    """comments and strings out, the lines kept"""
    def gone(m):
        return "\n" * m.group(0).count("\n") if m.group(0)[0] == "/" else '""'
    return re.sub(r'/\*.*?\*/|//[^\n]*|"(?:[^"\\\n]|\\.)*"', gone, s, flags=re.S)


def board_headers(src):
    out = set()
    for d in ("drivers", "board", "rtos", "include"):
        if (src / d).is_dir():
            out |= {p.name for p in (src / d).rglob("*.h")}
    return {h for h in out - ALLOWED if not h.startswith("shackbox_")}


def radio_names(src):
    """what drivers/radio.h declares: an app's own radio_mode is its own"""
    text = strip((src / "drivers" / "radio.h").read_text(errors="replace"))
    return set(re.findall(r"\bradio_\w+", text))


def page_sources(src):
    """app/'s files the page apps link (apps/pages.mk NAME_PAGE), and their headers"""
    mk = src / "apps" / "pages.mk"
    out = []
    for name in sorted(set(re.findall(r"\bapp/\w+\.c\b", mk.read_text()))) if mk.exists() else []:
        out += [src / name] + [h for h in [(src / name).with_suffix(".h")] if h.exists()]
    return out


def sources(src):
    files = [p for p in (src / "apps").rglob("*") if p.suffix in (".c", ".h") and p.is_file()]
    files = [p for p in files if p.relative_to(src).parts[1] != "kit"]
    return sorted(files) + [src / e for e in EXTRA if (src / e).exists()] + page_sources(src)


def scan_text(text, headers, radio=frozenset()):
    """what the source @text names that it may not: a sorted list"""
    found = set()
    for inc in re.findall(r'^[ \t]*#[ \t]*include[ \t]*[<"]([^>"]+)[>"]', re.sub(r"/\*.*?\*/", "", text, flags=re.S), re.M):
        name = inc.split("/")[-1]
        if name in headers:
            found.add("#include %s" % name)
    code = strip(re.sub(r"^[ \t]*#[ \t]*include[^\n]*", "", text, flags=re.M))
    own = set(re.findall(r"^static [^;{}()=]*?\b(\w+)\(", code, re.M))     # its own functions, whatever their names
    for what, rx in NAMES:
        found |= {re.sub(r"\s*\($", "", m.group(0)) for m in re.finditer(rx, code)
                  if (what != "radio call" or m.group(0) in radio) and
                  re.sub(r"\s*\($", "", m.group(0)) not in own}
    return sorted(found)


def scan(src):
    headers, radio = board_headers(src), radio_names(src)
    out = set()
    for p in sources(src):
        for what in scan_text(p.read_text(errors="replace"), headers, radio):
            out.add((p.relative_to(src).as_posix(), what))
    return out


def known(path=KNOWN):
    """the list: "FILE: NAME" a line, # comments"""
    out = set()
    if path.exists():
        for line in path.read_text().splitlines():
            line = line.split(" ;")[0].strip()
            if line and not line.startswith("#"):
                f, _, what = line.partition(": ")
                out.add((f, what))
    return out


def problems(found, listed):
    return (["%s: names %s: ask the kit (apps/kit/kit_radio.h)" % f for f in sorted(found - listed)] +
            ["%s: no longer names %s: take it off tools/app_port_known.txt" % f for f in sorted(listed - found)])


def main(argv):
    if argv[:1] == ["--list"]:
        for f, what in sorted(scan(ROOT / "src")):
            print("%s: %s" % (f, what))
        return 0
    src = Path(argv[0]) if argv else ROOT / "src"
    bad = problems(scan(src), known())
    for b in bad:
        print("app_port: " + b)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
