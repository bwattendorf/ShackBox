#!/usr/bin/env python3
"""The layout of pages found faulty on the radio, in the screen simulator
(docs/SIMULATOR.md): sim/scripts/fit_pages.txt opens each and runs the
script's "fit" (src/sim/fit.c): no key may lie partly off the screen, no
text may be covered by a box drawn over it.

The code plug's channel and messages (sim/scripts/cp_channel.txt,
src/sim/cp_texts.c) with "fit text" too, no text cut off, in English and in
Japanese: a card made here with a channel to come back to and no code plug, and
for Japanese src/ui/lang/ja.txt with a font made from LVGL's own copy of
Noto Sans SC (its letters as wide as Noto Sans JP's).

    python3 tools/test_sim_fit.py [OUT]

Needs the simulator (python3 build.py --sim, or make -C src sim); without
it, it says so and counts that as one failed check, as a test that did
not run is not a pass. MENU > DIGITAL > TUNER
in each state (sim/scripts/tuner.txt) the same way. The shots are left in OUT (default a temporary
folder). Prints "test_sim_fit: N checks, M failed" as the host tests do;
exit status 1 on a failure.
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
SCRIPT = REPO / "sim" / "scripts" / "fit_pages.txt"

FT8_CALL_AT, DMR_ID_AT, HSX_NET_AT, HSX_HOST_AT, HSX_PASS_AT = 133, 296, 464, 480, 524       # test_settings.c checks them
LINKS_SCRIPT = REPO / "sim" / "scripts" / "hotspot_links.txt"
CP_SCRIPT = REPO / "sim" / "scripts" / "cp_channel.txt"
TUNER_SCRIPT = REPO / "sim" / "scripts" / "tuner.txt"
JA = REPO / "src" / "ui" / "lang" / "ja.txt"
FONT = REPO / "src/third_party/lvgl/demos/multilang/assets/fonts/NotoSansSC-Medium.otf"
LANG_AT, LANG_CARD = 933, 0x5A          # src/rtos/settings.h lang_card, LANG_SAVED_CARD
CP_CRC_AT, CP_CH_AT = 924, 928          # ... cp_crc, cp_ch
SETTINGS_SIZE = 972

checks = failed = 0


def ok(cond, what):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("FAIL: " + what)


def pages(out):
    """{page: (faults, [fault lines])} from the simulator's output"""
    found, page = {}, None
    for line in out.splitlines():
        m = re.match(r"page (\S+)$", line)
        if m:
            page = m.group(1)
            found[page] = (None, [])
            continue
        m = re.match(r"fit: (\d+) faults$", line)
        if m and page:
            found[page] = (int(m.group(1)), found[page][1])
        elif line.startswith("fit: ") and page:
            found[page][1].append(line)
    return found


def cp_card(ja, ch=60000, put=()):
    """a card's folder: on channel @ch (0 none) at the last switch-off, Japanese chosen (@ja),
    and @put's settings bytes ((offset, bytes), ...)"""
    d = pathlib.Path(tempfile.mkdtemp(prefix="sim_cp_"))
    (d / "IC-705").mkdir()
    s = bytearray(SETTINGS_SIZE)
    if ch:
        struct.pack_into("<I", s, CP_CRC_AT, 0x12345678)
        struct.pack_into("<H", s, CP_CH_AT, ch)
    for at, b in put:
        s[at:at + len(b)] = b
    if ja:
        s[LANG_AT] = LANG_CARD
    (d / "IC-705" / "SETTINGS.BIN").write_bytes(
        b"IC705SET" + struct.pack("<HHII", 3, len(s), 1, zlib.crc32(s)) + s)
    if ja:
        shutil.copy(JA, d / "IC-705" / "LANG.TXT")
        r = subprocess.run([sys.executable, str(REPO / "tools" / "lang_font.py"), str(FONT), str(JA),
                            str(d / "IC-705" / "LANG.FNT")], capture_output=True, text=True)
        ok(r.returncode == 0, "the Japanese font (%s)" % (r.stdout + r.stderr).strip()[-300:])
    return d


def cp_texts(out_dir):
    """the code plug's messages, all of them readable, in both languages"""
    n_notes = {}
    for lang in ("en", "ja"):
        card = cp_card(lang == "ja")
        text = (JA if lang == "ja" else JA.with_name("en.txt")).read_text(encoding="utf-8")
        none = re.search(r"^CP_NOTE=(.*)$", text, re.M).group(1)
        r = subprocess.run([str(SIM), "-c", str(card), "-o", "%s/cp_%s" % (out_dir, lang), str(CP_SCRIPT)],
                           capture_output=True, text=True, timeout=600)
        shutil.rmtree(card)
        ok(r.returncode == 0, "cp_channel.txt ran, %s (%s)" % (lang, r.stderr.strip()[-300:]))
        ok("cptexts: %s\n" % none in r.stdout, "the messages are in %s" % lang)
        found = pages(r.stdout)
        want = re.findall(r"^echo page (\S+)", CP_SCRIPT.read_text(), re.M)
        ok(len(want) >= 7 and all(p in found for p in want), "cp_channel.txt's pages, %s" % lang)
        n_notes[lang] = sum(p.startswith("cp:") for p in found)
        for p, (n, lines) in found.items():
            ok(n == 0, "%s, %s: %s faults%s" % (p, lang, n, "".join("\n  " + x for x in lines)))
    ok(n_notes["en"] >= 50 and n_notes["en"] == n_notes["ja"], "every message shown (%s)" % n_notes)


def hotspot_links(out_dir):
    """DV GW > SETUP > LINKS (docs/HOTSPOT_AUTO.md) with three networks, one
    line of them bad, in both languages"""
    # the page's fonts have no LV_SYMBOL_ glyphs (a box is drawn): only the
    # keyboard's keys, in LVGL's own font, may use them
    src = (REPO / "src" / "app" / "hotspot_ui.c").read_text(encoding="utf-8")
    ok(re.search(r"lv_(?:snprintf|label_set_text)\([^;]*LV_SYMBOL_", src) is None,
       "hotspot_ui.c: no LV_SYMBOL_ glyph in a text of the page")
    for lang in ("en", "ja"):
        card = cp_card(lang == "ja", 0, ((FT8_CALL_AT, b"N0CALL"), (DMR_ID_AT, struct.pack("<I", 1234567)),
                                         (HSX_NET_AT, b"\x01"), (HSX_HOST_AT, b"one.example.net"),
                                         (HSX_PASS_AT, b"not-shown-1")))
        (card / "SHACKBOX" / "CONFIG").mkdir(parents=True)
        (card / "SHACKBOX" / "CONFIG" / "HOTSPOT.TXT").write_text(
            "NET2=DMR,tgif.example.net,TG=16776415,PREFIX=3100000,DEFAULT\r\n"
            "NET3=YSF,ysf.example.net,42000,WHAT\r\nDMR_PASSWORD=not-shown\r\n")
        r = subprocess.run([str(SIM), "-c", str(card), "-o", "%s/links_%s" % (out_dir, lang), str(LINKS_SCRIPT)],
                           capture_output=True, text=True, timeout=600)
        shutil.rmtree(card)
        ok(r.returncode == 0, "hotspot_links.txt ran, %s (%s)" % (lang, r.stderr.strip()[-300:]))
        ok("not-shown" not in r.stdout + r.stderr, "the password not printed, %s" % lang)
        found = pages(r.stdout)
        for p in re.findall(r"^echo page (\S+)", LINKS_SCRIPT.read_text(), re.M):
            n, lines = found.get(p, (None, []))
            # SETUP's panel (the whole page's size, opaque) lies over the page
            # it was opened from: a text under all of it is not a fault
            under = [i for i, x in enumerate(lines) if x == 'fit:   by 0,45-479,267 ""' and i
                     and lines[i - 1].startswith("fit: covered ")]
            rest = [x for i, x in enumerate(lines) if i not in under and i + 1 not in under]
            ok(n is not None and n == len(under) and not rest,
               "%s, %s: %s faults%s" % (p, lang, n, "".join("\n  " + x for x in rest)))


def tuner(out_dir):
    """MENU > DIGITAL > TUNER (docs/TUNER_ATU10.md) in every state, no text cut
    off, in both languages"""
    for lang in ("en", "ja"):
        card = cp_card(lang == "ja", 0)
        r = subprocess.run([str(SIM), "-c", str(card), "-o", "%s/tuner_%s" % (out_dir, lang), str(TUNER_SCRIPT)],
                           capture_output=True, text=True, timeout=600)
        shutil.rmtree(card)
        ok(r.returncode == 0, "tuner.txt ran, %s (%s)" % (lang, r.stderr.strip()[-300:]))
        found = pages(r.stdout)
        want = re.findall(r"^echo page (\S+)", TUNER_SCRIPT.read_text(), re.M)
        ok(len(want) >= 20, "tuner.txt shows every state")
        for p in want:
            n, lines = found.get(p, (None, []))
            ok(n == 0, "%s, %s: %s faults%s" % (p, lang, n, "".join("\n  " + x for x in lines)))


def main():
    if not SIM.exists():
        ok(False, "the simulator is not built (%s): make -C src sim" % SIM)
        print("test_sim_fit: %d checks, %d failed" % (checks, failed))
        return 1
    out_dir = sys.argv[1] if len(sys.argv) > 1 else tempfile.mkdtemp(prefix="sim_fit_")
    r = subprocess.run([str(SIM), "-o", out_dir, str(SCRIPT)], capture_output=True, text=True, timeout=600)
    ok(r.returncode == 0, "the script ran (%s)" % r.stderr.strip()[-300:])
    want = re.findall(r"^echo page (\S+)", SCRIPT.read_text(), re.M)
    found = pages(r.stdout)
    ok(len(want) >= 1, "the script names its pages")
    for p in want:
        n, lines = found.get(p, (None, []))
        ok(n is not None, "%s: checked" % p)
        ok(n == 0, "%s: %s faults%s" % (p, n, "".join("\n  " + x for x in lines)))
    cp_texts(out_dir)
    hotspot_links(out_dir)
    tuner(out_dir)
    # the check itself: what it reports is parsed (a made-up output)
    ok(pages("page cp:LOST:note\nfit: cut off 1,2-3,4 \"x\"\nfit: 1 faults\n") ==
       {"cp:LOST:note": (1, ['fit: cut off 1,2-3,4 "x"'])}, "a text cut off read")
    sample = "page a\nfit: off screen 1,2-3,300 \"\"\nfit: 1 faults\npage b\nfit: 0 faults\n"
    ok(pages(sample) == {"a": (1, ['fit: off screen 1,2-3,300 ""']), "b": (0, [])}, "the output read")
    print("shots in %s" % out_dir)
    print("test_sim_fit: %d checks, %d failed" % (checks, failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
