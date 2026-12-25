#!/usr/bin/env python3
"""FM's tone squelch wired into src/drivers/radio.c (drivers/tone_sql.h,
the SHARC's dsp/tonesq.h). radio.c has no host build (hardware
throughout), so this reads the source; the gate's own timing is
tests/test_tone.c's. Checked:

  - file_word takes the reading from its own word, 2C 00 rr rr (type 2,
    tag C; bits 14..0), only from our DSP program (dsp_from_sd), and
    notes when; the S-meter's word (1C) no longer carries it, its bit 14
    and bits 7..0 being FM's noise squelch reading (#116);
  - squelch() runs the gate (tone_gate) in FM whatever the DSP program
    (with stock's no reading ever comes: TSQL / DTCS shut, OFF / TONE
    open), counts a reading older than TONE_STALE_MS as none, resets it
    in every other mode, and ANDs it into the audio's open after the
    noise squelch and the S-meter's: the tone can only keep the audio
    shut, never open it over the other two;
  - the 5C word goes out from tone_send(), called by radio_key_poll before
    key_words() (which clears key_resend: the word again after a mode
    change), and only as tone_word(): the burst bit only in FM, for at most
    TONE_BURST_MAX_MS, ending by itself;
  - tone_send and squelch ask for no transmission (no radio_tx_ask, no
    key_tx_want, no tx_guard call, no 58/69 word): the tone keys nothing;
  - on the SHARC (dsp/main.c), DCS's Golay table is made by tsq_start()
    before the frame loop: made at the first DTCS word it stalled the
    loop (the simulator saw ticks of two frames).

    python3 tools/test_tone_wiring.py [radio.c]

Prints "test_tone_wiring: N checks, M failed"; exit 1 on a failed check."""
import re
import sys
from pathlib import Path

root = Path(__file__).resolve().parent.parent / "src"
path = Path(sys.argv[1]) if len(sys.argv) > 1 else root / "drivers" / "radio.c"
checks = failed = 0


def ok(c, what):
    global checks, failed
    checks += 1
    if not c:
        failed += 1
        print("FAIL: " + what)


def strip_comments(s):
    s = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group(0).count("\n"), s, flags=re.S)
    return re.sub(r"//[^\n]*", "", s)


def body(s, name):
    """the body of function @name, from its brace to the matching one"""
    m = re.search(r"^[a-z][^\n;]*\b" + name + r"\s*\([^)]*\)\s*\{", s, flags=re.M)
    if not m:
        return ""
    i, depth = m.end() - 1, 0
    for j in range(i, len(s)):
        if s[j] == "{":
            depth += 1
        elif s[j] == "}":
            depth -= 1
            if depth == 0:
                return s[i:j + 1]
    return ""


src = strip_comments(path.read_text(errors="replace"))

fw = body(src, "file_word")
m = re.search(r"if\s*\(type\s*==\s*2\s*&&\s*\(w\s*>>\s*24\s*&\s*0xF\)\s*==\s*0xC\s*&&\s*dsp_from_sd\)\s*\{"
              r"\s*radio_tone_reading\s*=\s*\(int\)\(w\s*&\s*0x7FFF\)\s*;\s*tone_at\s*=\s*ticks\(\)\s*;\s*\}", fw)
ok(m, "file_word: the reading is bits 14..0 of our DSP's 2C word, with its time")
ok("radio.quiet = type == 1 && dsp_from_sd && (w & 0x4000) ? (int)(w & 0xFF) : -1;" in re.sub(r"\s+", " ", fw),
   "file_word: the S-meter word's bit 14 and bits 7..0 stay FM's noise squelch reading (#116)")
ok("0x7FFF" not in fw[fw.find("type == 1 || type == 9"):], "file_word: nothing of the tone read from the S-meter word")
ok(src.count("radio_tone_reading =") == 1, "file_word is the reading's one writer")

sq = body(src, "squelch")
ok(sq != "", "squelch() found")
g = re.search(r"if\s*\(radio\.mode\s*==\s*RADIO_FM\)\s*\{(.*?)radio_tone_open\s*=\s*tone_gate\(&tone_g,\s*&radio_tone,\s*r,\s*now_ms\);(?:(?!\}\s*else).)*\}"
              r"\s*else\s*\{\s*tone_gate_reset\(&tone_g\);\s*radio_tone_open\s*=\s*1;", sq[sq.find("tone_ms()"):], flags=re.S)
ok(g, "squelch: the gate in FM (whatever the DSP program), reset and open in every other mode")
ok(g and "dsp_from_sd" not in g.group(0), "squelch: the gate not skipped with stock's DSP program (TSQL stays shut)")
ok(g and re.search(r"int\s+r\s*=\s*age\s*<\s*TONE_STALE_MS\s*\*\s*TICKS_PER_MS\s*\?\s*radio_tone_reading\s*:\s*0\s*;", g.group(1)),
   "squelch: a reading older than TONE_STALE_MS counts as none")
ok(g and re.search(r"uint32_t\s+age\s*=\s*ticks\(\)\s*-\s*tone_at\s*;", g.group(1)), "squelch: the age from file_word's time")
i_fm, i_sm = sq.find("fm_sql_step("), sq.find("radio_smeter_scaled(")
i_g = sq.find("tone_gate(&tone_g")
ok(0 <= i_fm < i_g and 0 <= i_sm < i_g, "squelch: the tone after the noise squelch and the S-meter's tests")
ok(re.search(r"open\s*=\s*open\s*&&\s*radio_tone_open\s*;", sq),
   "squelch: the tone ANDed into the open (it can only keep the audio shut)")
i_and = sq.find("open = open && radio_tone_open")
i_cmd = sq.find("cmd(audio_word(open))")
ok(0 <= i_and < i_cmd, "squelch: the tone counted before the 01 word goes")
ok(not re.search(r"\bopen\s*=\s*1\s*;", sq[i_and:]), "squelch: nothing opens it again after the tone")

ts = body(src, "tone_send")
ok(ts != "", "tone_send() found")
ok(re.search(r"tone_word\(&radio_tone,\s*burst_on\s*&&\s*radio\.mode\s*==\s*RADIO_FM\)", ts),
   "tone_send: the word is tone_word(), the burst only in FM")
ok(re.search(r"if\s*\(b\s*>\s*TONE_BURST_MAX_MS\)\s*b\s*=\s*TONE_BURST_MAX_MS;", ts),
   "tone_send: the burst at most TONE_BURST_MAX_MS")
ok(re.search(r"\(int32_t\)\(now\s*-\s*burst_end\)\s*>=\s*0\)\)\s*\{\s*radio_tone_burst\s*=\s*b\s*=\s*0;", ts),
   "tone_send: the burst ends by itself when its time is up")
ok(re.search(r"if\s*\(key_resend\s*\|\|\s*w\s*!=\s*tone_sent\)", ts),
   "tone_send: on a change and after a mode change")
ok(len(re.findall(r"\bcmd\(", ts)) == 1 and "cmd(w)" in ts, "tone_send: one word, its own")
kp = body(src, "radio_key_poll")
i_t, i_k = kp.find("tone_send();"), kp.find("key_words(")
ok(0 <= i_t < i_k, "radio_key_poll: tone_send() before key_words() clears key_resend")
ok(src.count("tone_send();") == 1, "tone_send has one caller")
ok(not re.search(r"0x5C[0-9A-Fa-f]{6}", src), "radio.c spells no 5C word of its own (tone_sql.c builds it)")

# tone scan (#120): the decoder bit only by tone_word_scan, only while
# scanning in FM and not in DTCS; the scan fed from the gate's own reading
# in FM, stopped elsewhere; nothing about the gate changes; the console's
# command keys nothing and sets only the tone (cp_tune_tone)
ok(re.search(r"if\s*\(radio_tone_scan\s*&&\s*radio\.mode\s*==\s*RADIO_FM\s*&&\s*tone_scan_ok\(&radio_tone\)\)\s*"
             r"w\s*=\s*tone_word_scan\(w\);", ts), "tone_send: the scan's decoder bit only in FM, not in DTCS")
i_w, i_scan, i_cmd = ts.find("tone_word(&radio_tone"), ts.find("tone_word_scan(w)"), ts.find("cmd(w)")
ok(0 <= i_w < i_scan < i_cmd, "tone_send: the scan's bit added before the word is sent")
ok(re.search(r"if\s*\(radio_tone_scan\)\s*radio_tone_found\s*=\s*tone_scan_step\(&tone_sc,\s*r,\s*now_ms\);", sq),
   "squelch: the scan fed from the gate's reading (r), in FM")
g2 = sq[sq.find("tone_gate(&tone_g"):sq.find("tone_gate_reset(&tone_g)")]
ok("tone_scan_step(" in g2 and "radio_tone_open" not in g2[g2.find("tone_scan_step("):],
   "squelch: the scan after the gate, and it does not change the gate")
ok(re.search(r"tone_gate_reset\(&tone_g\);\s*radio_tone_open\s*=\s*1;\s*radio_tone_scan\s*=\s*0;", sq),
   "squelch: the scan stopped outside FM")
ok(len(re.findall(r"\bradio_tone_found\s*=[^=]", src)) == 2 and "radio_tone_found = -1;" in src and
   len(re.findall(r"\bradio_tone_found\s*=[^=]", sq)) == 1,
   "radio.c: the found tone set only in squelch() (and its -1 at the start)")
cmdsrc = strip_comments((root / "app" / "ui_cmd.c").read_text(errors="replace"))
sc = body(cmdsrc, "tone_scan_cmd")
ok(sc != "", "ui_cmd.c: tone_scan_cmd() found")
for bad in ("radio_tx_ask", "key_tx_want", "tx_guard", "radio_tx_on", "radio_tone_burst"):
    ok(bad not in sc, "tone_scan_cmd: nothing about transmitting (%s)" % bad)
ok(re.search(r"c\.ctcss\s*=\s*f;\s*if\s*\(cp_tune_tone\(&c, now\)\)\s*\{\s*return not_kept\(\"tone scan\"\);\s*\}", sc) and "c.mode" not in sc.replace("tone_mode_name(c.mode)", ""),
   "tone_scan_cmd: set takes the found tone only, the mode left as it is")
ok(re.search(r"if\s*\(radio\.mode\s*!=\s*RADIO_FM\)", sc) and "tone_scan_ok(&radio_tone)" in sc,
   "tone_scan_cmd: FM only, not in DTCS")

for name, b in (("tone_send", ts), ("squelch", sq)):
    for bad in ("radio_tx_ask", "key_tx_want", "tx_guard", "radio_tx_on", "0x58", "0x69"):
        ok(bad not in b, "%s: nothing about transmitting (%s)" % (name, bad))

dm = body(strip_comments((root / "dsp" / "main.c").read_text(errors="replace")), "main")
i_s, i_f = dm.find("tsq_start();"), dm.find("for (;;)")
ok(0 <= i_s < i_f, "dsp main: tsq_start() (DCS's Golay table) before the frame loop")

# the main screen's tag row in FM (ui/layout/main.jsonc, its "tag" font):
# the tone tag sits in AGC's place, SPLIT/DUP- after it, RIT/dTX at the
# right edge. Measured with the font's own advance widths, every tag text
# the tone can show: the short form (radio_ui.c, while SPLIT/DUP or RIT
# shows) ends before SPLIT/DUP's place and before the widest RIT text;
# the long form (alone on that side of the row) ends on the screen.
# (2026-12-24, integration: "TSQL 88.5" was printed over "DUP-".)
lay = strip_comments((root / "ui" / "layout" / "main.jsonc").read_text(errors="replace"))
def lay_x(bind):
    m = re.search(r'\{[^{}]*"x":\s*(-?\d+)[^{}]*"bind":\s*"%s"' % bind, lay)
    return int(m.group(1)) if m else None
tag_font = re.search(r'"tag":\s*\{\s*"font":\s*"(\w+)"', lay)
fsrc = (root / "ui" / "fonts" / ("%s.c" % (tag_font.group(1) if tag_font else "semi_14"))).read_text(errors="replace")
adv = {chr(int(u, 16)): int(w) / 16.0 for w, u in re.findall(r"adv_w = (\d+).*?/\* U\+([0-9A-F]{4}) \*/", fsrc)}
def width(s):
    return sum(adv.get(c, 99) for c in s)
tsrc = (root / "drivers" / "tone_sql.c").read_text(errors="replace")
def table(name):
    m = re.search(name + r"\[[^]]*\]\s*=\s*\{([^}]*)\}", tsrc)
    return [int(x, 0) if not re.fullmatch(r"0\d+", x) else int(x, 8) for x in re.findall(r"\b0?\d+\b", m.group(1))] if m else []
dhz, dcs = table("tone_ctcss_dhz"), table("tone_dcs_codes")
ok(len(dhz) == 50 and len(dcs) == 104 and len(adv) > 90, "tag row: the tone tables and the tag font read (%d, %d, %d)" % (len(dhz), len(dcs), len(adv)))
x_tone, x_split, x_rit = lay_x("tag_tone"), lay_x("tag_split"), lay_x("rit")
ok(None not in (x_tone, x_split, x_rit) and x_rit < 0, "tag row: tag_tone, tag_split and rit (right-aligned) found in main.jsonc")
if None not in (x_tone, x_split, x_rit) and dhz and dcs:
    right = 480 + x_rit
    tones = ["%d.%d" % (d // 10, d % 10) for d in dhz]
    short = ["T " + x for x in tones] + ["TSQL", "DTCS"]
    long_ = ["T " + x for x in tones] + ["TSQL " + x for x in tones] + \
            ["DTCS %03o%s" % (c, p) for c in dcs for p in "NR"]
    rits = ["%s %s9.99" % (w, s) for w in ("RIT", "dTX", "R+dTX") for s in "+-"]
    w_short, w_long = max(width(s) for s in short), max(width(s) for s in long_)
    w_rit = max(width(s) for s in rits)
    ok(x_tone + w_short <= x_split, "tag row: the short tone tag (%.0f px from %d) ends before SPLIT/DUP's place (%d)"
       % (w_short, x_tone, x_split))
    ok(x_tone + w_short <= right - w_rit, "tag row: the short tone tag ends before the widest RIT/dTX text (from %.0f)"
       % (right - w_rit))
    ok(x_tone + w_long <= right, "tag row: the long tone tag (%.0f px) ends on the screen (%d)" % (w_long, right))
    x_att = lay_x("tag_att")      # ATT on HF FM (10 m, 6 m): the tag before
    ok(x_att is not None and x_att + width("ATT") + 2 <= x_tone,
       "tag row: the tone tag starts after ATT's (%s + %.0f px)" % (x_att, width("ATT")))
ui = strip_comments((root / "app" / "radio_ui.c").read_text(errors="replace"))
tg = ui[ui.find("case B_TAG_TONE:"):]
tg = tg[:tg.find("break;")]
ok(re.search(r"if\s*\(split_place_text\(\)\[0\]\s*\|\|\s*offset_on\(\)\)\s*tone_tag_short\(&radio_tone,", tg) is not None,
   "radio_ui.c: the tone tag's short form while SPLIT/DUP's place or RIT shows")
sp = ui[ui.find("case B_TAG_PAMP:"):]
sp = sp[:sp.find("case B_TAG_TONE:")]
ok(re.search(r"default:\s*v->text\s*=\s*split_place_text\(\);", sp) is not None,
   "radio_ui.c: SPLIT/DUP's tag is the text the tone tag looks at (split_place_text)")

print("test_tone_wiring: %d checks, %d failed" % (checks, failed))
sys.exit(1 if failed else 0)
