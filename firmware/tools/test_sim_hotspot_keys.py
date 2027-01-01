#!/usr/bin/env python3
"""MENU > DV > DV GW's REFL, MOD and HOST keys for each network (issue #105), in
the screen simulator.

    python3 tools/test_sim_hotspot_keys.py [OUTDIR]

They always opened the D-STAR editor, also with the hotspot on YSF, DMR,
M17, P25 or NXDN. For each network, on a card of its own with a directory
(DVDIR.BIN) of the made-up samples, src/build/sim/shackbox-sim (make -C src
sim) runs scripts, and the console's "hotspot" says after each what the
network is set to, then (NET tapped round to DExtra) what D-STAR is:
  - look: REFL and HOST opened, then EXIT: nothing changed;
  - MOD twice: D-STAR's module two on for DExtra only;
  - REFL's first row picked (YSF, M17, P25, NXDN): that network's server is
    one of its own kind's, D-STAR's fields as they were;
  - DMR's talk group typed: that alone;
  - LINK stays off and RF TX off in all.
The pages have no text cut off, covered or off the screen, in English and
in Japanese. The shots stay in OUTDIR (default a temporary folder).
"""
import pathlib
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib

REPO = pathlib.Path(__file__).resolve().parent.parent
SIM = REPO / "src" / "build" / "sim" / "shackbox-sim"
SAMPLES = REPO.parent / "tools" / "dvdir_samples"
JA = REPO / "src" / "ui" / "lang" / "ja.txt"
FONT = REPO / "src" / "third_party" / "lvgl" / "demos" / "multilang" / "assets" / "fonts" / "NotoSansSC-Medium.otf"
SIZE, LANG_AT, LANG_CARD = 972, 933, 0x5A
# rtos/settings.h: name, offset, bytes (tests/test_settings.c checks the hsx_ ones)
FIELDS = {"hsx_net": (464, 1), "hsx_port": (0, 2), "hsx_tg": (472, 4), "hsx_host": (480, 40), "hsx_mod": (522, 1),
          "hs_ref": (0, 7), "hs_mod": (0, 1), "hs_host": (0, 40), "hsx_rf_tx": (0, 1), "hsx_relay": (0, 1)}
NETS = {"DEXTRA": 0, "DMR": 1, "YSF": 2, "M17": 3, "P25": 5, "NXDN": 6}

checks = failed = 0


def ok(cond, what):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("FAIL: " + what)


def offsets():
    """the fields' places, from the compiler"""
    names = ", ".join("(unsigned)offsetof(struct settings, %s)" % f for f in FIELDS)
    src = '#include <stdio.h>\n#include <stddef.h>\n#include "settings.h"\nint main(void) { printf("%s\\n", %s); ' \
          'return 0; }\n' % (" ".join(["%u"] * len(FIELDS)), names)
    with tempfile.TemporaryDirectory() as d:
        exe = pathlib.Path(d) / "off"
        subprocess.run(["gcc", "-x", "c", "-", "-w",
                        *("-I" + str(REPO / "src" / d) for d in ("rtos", "lib", "fs", "app", "drivers", "modes", "include")),
                        "-o", str(exe)], input=src, text=True, check=True)
        at = [int(x) for x in subprocess.run([str(exe)], capture_output=True, text=True, check=True).stdout.split()]
    for (name, (want, n)), a in zip(FIELDS.items(), at):
        ok(not want or want == a, "%s at %d" % (name, a))
        FIELDS[name] = (a, n)


# x, y of the page's keys, a list's first row, the typing keyboards' OK
REFL, MOD, HOST, SETUP, NET = (426, 108), (426, 146), (426, 184), (426, 222), (120, 80)
TAPS = {"DEXTRA": 0, "DMR": 5, "YSF": 4, "M17": 3, "P25": 2, "NXDN": 1}        # NET round to DExtra


def touch(at):
    return "ui touch %d %d\nwait 300\n" % at


def make_card(net, ja, dvdir):
    d = pathlib.Path(tempfile.mkdtemp(prefix="sim_hsk_"))
    (d / "IC-705").mkdir()
    (d / "SHACKBOX" / "CONFIG").mkdir(parents=True)
    shutil.copy(dvdir, d / "SHACKBOX" / "CONFIG" / "DVDIR.BIN")
    s = bytearray(SIZE)
    put = {"hsx_net": bytes([NETS[net]]), "hsx_host": b"old.example.net", "hs_ref": b"XRF012", "hs_mod": b"C",
           "hs_host": b"dstar.example.net", "hsx_mod": b"D", "hsx_tg": struct.pack("<I", 91)}
    for name, v in put.items():
        s[FIELDS[name][0]:FIELDS[name][0] + len(v)] = v
    s[133:139] = b"N0CALL"
    if ja:
        s[LANG_AT] = LANG_CARD
        shutil.copy(JA, d / "IC-705" / "LANG.TXT")
        r = subprocess.run([sys.executable, str(REPO / "tools" / "lang_font.py"), str(FONT), str(JA),
                            str(d / "IC-705" / "LANG.FNT")], capture_output=True, text=True)
        ok(r.returncode == 0, "the Japanese font (%s)" % (r.stdout + r.stderr).strip()[-300:])
    (d / "IC-705" / "SETTINGS.BIN").write_bytes(b"IC705SET" + struct.pack("<HHII", 3, SIZE, 1, zlib.crc32(s)) + s)
    return d


def run(card, net, script, out):
    """@script on the page, then what "hotspot" says: the page's result, (its
    network's reflector or talk group and server, D-STAR's reflector, module and host)"""
    out.mkdir(parents=True, exist_ok=True)
    f = card / "script.txt"
    f.write_text("ui open HOTSPOT\nwait 600\n" + script + "wait 1500\nhotspot\nwait 200\n" + touch(SETUP) +
                 touch(NET) * TAPS[net] + "ui key EXIT\nwait 1500\nhotspot\nwait 200\n")
    r = subprocess.run([str(SIM), "-v", "-c", str(card), "-o", str(out), str(f)], capture_output=True, text=True,
                       errors="replace", timeout=300)
    ok(r.returncode == 0, "the script ran (%s)" % r.stderr.strip()[-300:])
    said = re.findall(r"^hotspot: LINK (\w+), \w+; (.*) via (\S+)", r.stderr, re.M)
    ok(len(said) == 2 and all(x[0] == "off" for x in said), "LINK is off after it: %s" % said)
    ok(r.stderr.count("net -> RF: RF TX off") == 2, "RF TX is off after it")
    return r, tuple((x[1].strip(), x[2]) for x in said)


def faults(r, what):
    """the pages' faults, those under an opaque panel over the page left out (as test_sim_fit.py)"""
    page, lines = "", {}
    for line in r.stdout.splitlines():
        if line.startswith("page "):
            page = line[5:]
            lines[page] = []
        elif line.startswith("fit: ") and not re.match(r"fit: \d+ faults", line):
            lines[page].append(line)
    ok(len(lines) >= 1, "%s: pages looked at" % what)
    for page, got in lines.items():
        under = {i for i, x in enumerate(got) if x == 'fit:   by 0,45-479,267 ""' and i
                 and got[i - 1].startswith("fit: covered ")}
        rest = [x for i, x in enumerate(got) if i not in under and i + 1 not in under]
        ok(not rest, "%s, %s:%s" % (what, page, "".join("\n  " + x for x in rest)))


def shot(name):
    return "echo page %s\nfit\nshot %s.png\n" % (name, name)


LISTED = ("YSF", "M17", "P25", "NXDN")


def main():
    if not SIM.exists():
        ok(False, "the simulator is not built (%s): make -C src sim" % SIM)
        return 1
    top = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else tempfile.mkdtemp(prefix="sim_hsk_shots_"))
    offsets()
    tmp = pathlib.Path(tempfile.mkdtemp(prefix="sim_hsk_dir_"))
    dvdir = tmp / "DVDIR.BIN"
    r = subprocess.run([sys.executable, str(REPO.parent / "tools" / "dvdir_fetch.py"), "--dir", str(SAMPLES), "-o",
                        str(dvdir), "--built-unix", "1798243200"], capture_output=True, text=True)
    ok(r.returncode == 0, "the directory of made-up samples (%s)" % (r.stdout + r.stderr)[-300:])
    entries = [dvdir.read_bytes()[16 + i:16 + i + 132] for i in range(0, len(dvdir.read_bytes()) - 20, 132)]
    kind = {"YSF": 2, "M17": 3, "P25": 4, "NXDN": 5}

    for net in NETS:
        for ja in (0, 1):
            tag = "%s_%s" % ("ja" if ja else "en", net.lower())
            card = make_card(net, ja, dvdir)
            _, before = run(card, net, "", top)
            ok(before[1] == ("XRF012 C", "dstar.example.net"), "%s: D-STAR's fields to begin with: %s" % (tag, before))
            r, after = run(card, net, shot(tag + "_0_page") + touch(REFL) + "wait 400\n" + shot(tag + "_1_refl") +
                           "ui key EXIT\nwait 300\n" + touch(HOST) + shot(tag + "_2_host") +
                           "ui key EXIT\nwait 300\n", top)
            faults(r, tag)
            ok(after == before, "%s: only looked at, nothing changed: %s, was %s" % (tag, after, before))
            r, after = run(card, net, touch(MOD) + shot(tag + "_3_mod") + touch(MOD), top)
            faults(r, tag)
            want = before
            if net == "DEXTRA":
                want = (("XRF012 E", before[0][1]), ("XRF012 E", before[1][1]))
            # (M17's own module is on its key, the _3_mod shot; "hotspot" has it once it links)
            ok(after == want, "%s: MOD twice: %s, wanted %s" % (tag, after, want))
            if net in LISTED:
                r, after = run(card, net, touch(REFL) + "wait 600\nui touch 200 79\nwait 500\n" +
                               shot(tag + "_4_picked") + "ui key EXIT\nwait 400\n" + shot(tag + "_5_after"), top)
                faults(r, tag)
                mine = [e for e in entries if e[0] == kind[net] and after[0][1].encode() + b"\0" in e]
                ok(after[0][1] != before[0][1] and len(mine) == 1,
                   "%s: REFL's first row picked: its server is a %s one: %s" % (tag, net, after))
                ok(after[1] == before[1], "%s: D-STAR's fields as they were: %s" % (tag, after))
            if net == "DMR":            # 91 there: a 7 after it, OK
                r, after = run(card, net, touch(REFL) + "ui touch 316 127\nwait 200\nui touch 405 250\nwait 500\n" +
                               shot(tag + "_4_typed"), top)
                faults(r, tag)
                ok(after == before, "%s: a talk group typed: server and D-STAR's as they were: %s" % (tag, after))
            shutil.rmtree(card)
    shutil.rmtree(tmp)
    print("shots in %s" % top)
    print("test_sim_hotspot_keys: %d checks, %d failed" % (checks, failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
