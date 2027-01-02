#!/usr/bin/env python3
"""The ARM -> SHARC command words: one meaning for each word number.

Our SHARC program (src/dsp/main.c) takes a word from the ARM by its top
byte: command() first, then receiver_word() for the rest. Two handlers for
one number cannot both work (the first one wins, the other is dead), and a
number taken by two features is how instant replay and upstream's ALC both
came to use 0x6F (va3bpf/Open705 bf75c78). This checks:

  - every top byte command() and receiver_word() test for appears once in
    all (the two together are one table);
  - none of them is a word the status code takes first (status.c:
    E0000000 versions, DB debugging);
  - the words with a fixed owner go where they should: 6A COMP and 6F
    the ALC's peak (upstream's numbers), REPLAY_WORD instant replay (ours);
  - the ARM sends each of them from the one place that owns it (radio.c),
    with the number the SHARC takes it by;
  - REPLAY_WORD is none of the words the stock firmware sends at start
    (drivers/dsp.c startup_words) nor one upstream's SHARC program takes;
  - FM's speech high-pass (nfm_voice) reaches the speaker and headset
    alone, not the PC's USB slot or the ARM's feed;
  - FM's noise squelch (#116): the SHARC's reading goes out in the
    S-meter's word only from the FM machine while receiving, the
    squelch fades the audio (sqramp.h) before every output takes it, no
    hard cut; radio.c reads bit 14 and bits 7..0 from our program only
    and asks fm_sql_step() in FM.

Prints "test_dsp_words: N checks, M failed"; exit 1 on a failure.
"""
import pathlib
import re
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent / "src"

# word number -> the SHARC handler that must take it (dsp/main.c)
OWNERS = {
    0x6A: "tx_comp",            # COMP (upstream's, bf75c78)
    0x6F: "tx_peak",            # the ALC's peak (upstream's, bf75c78)
    0x68: "keyer_config",       # the CW keyer's settings (upstream's, 9bd89ef)
    0x69: "keyer_paddle",       # the paddle (upstream's, 9bd89ef)
    0x65: "replay_word",        # instant replay (ours; off 0x6F, then off 0x69 for the keyer)
}
# ours, sent through a macro (drivers/cw_key.h), so only the SHARC's side
# is checked here: the keyer memories' runs (off 0x71, upstream's PBT word)
SHARC_ONLY = {
    0x64: "cwkey_word",
    0x5A: "link_wide_word",     # the digital modes' channel 20 kHz wide, for AIS (dsp/armlink.h, #256; sent by drivers/radio.c)
    0x5D: "rxopt_word",         # the receive options (dsp/rxopt.h; sent by drivers/rx_dsp.c)
    0x24: "nb_word",            # stock's NB settings word, ShackBox's blanker (dsp/nb.h)
    0x46: "nr_word",            # stock's NR level word, ShackBox's noise reduction (dsp/nr.h)
    0x5C: "tsq_word",           # FM's CTCSS / DCS / 1750 Hz burst (dsp/tonesq.h; sent by drivers/radio.c tone_send)
}
CWKEY_WORD = 0x64
# ours: the SHARC's receive options, 5D kk vv vv (dsp/rxopt.h, drivers/rx_dsp.h)
RXOPT_WORD = 0x5D
# upstream's numbers (va3bpf/Open705): free here, or taken by its handler
UPSTREAM = {}
REPLAY_WORD = 0x65
# ShackBox's: FM's tone squelch, 5C cc cc cc (dsp/tonesq.h)
TSQ_WORD = 0x5C
# ours: VOX's levels on or off, 5B 00 00 0e (dsp/voxlvl.h, #118)
VOX_WORD = 0x5B

checks = failed = 0


def ok(cond, what):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("FAIL: " + what)


def strip_comments(s):
    s = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group(0).count("\n"), s, flags=re.S)
    return re.sub(r"//[^\n]*", "", s)


def body(src, name):
    m = re.search(r"\b%s\s*\([^;{]*\)\s*\{" % re.escape(name), src)
    if not m:
        return ""
    i, depth = m.end(), 1
    while depth and i < len(src):
        depth += {"{": 1, "}": -1}.get(src[i], 0)
        i += 1
    return src[m.end():i - 1]


def tops(code):
    """the top bytes a function's body tests for, with what each calls"""
    out = []
    for m in re.finditer(r"top\s*==\s*0x([0-9A-Fa-f]{2})", code):
        rest = code[m.end():m.end() + 200]
        call = re.search(r"([A-Za-z_]\w*)\s*\(", rest)
        out.append((int(m.group(1), 16), call.group(1) if call else ""))
    return out


def main():
    main_c = strip_comments((ROOT / "dsp/main.c").read_text())
    cmd = tops(body(main_c, "command"))
    rxw = tops(body(main_c, "receiver_word"))
    ok(len(cmd) > 10 and len(rxw) >= 5, "dsp/main.c: command() and receiver_word() found")
    seen = {}
    for n, call in cmd + rxw:
        ok(n not in seen, "dsp/main.c: word %02X taken twice (%s, %s)" % (n, seen.get(n), call))
        seen.setdefault(n, call)
    for n in (0xE0, 0xDB, 0x80):
        ok(n not in seen, "dsp/main.c: word %02X is the status code's (status.c)" % n)
    for n, want in OWNERS.items():
        ok(seen.get(n) == want, "dsp/main.c: word %02X goes to %s (it goes to %s)" % (n, want, seen.get(n)))
    for n, want in UPSTREAM.items():
        ok(seen.get(n) in (None, want), "dsp/main.c: upstream's word %02X goes to %s" % (n, seen.get(n)))
    for n, want in SHARC_ONLY.items():
        ok(seen.get(n) == want, "dsp/main.c: word %02X goes to %s (it goes to %s)" % (n, want, seen.get(n)))
    for n, call in seen.items():
        if call in SHARC_ONLY.values():
            ok(SHARC_ONLY.get(n) == call, "dsp/main.c: %s takes word %02X, not its own" % (call, n))
    cwh = strip_comments((ROOT / "drivers/cw_key.h").read_text())
    for m in re.finditer(r"0x([0-9A-Fa-f]{2})[0-9A-Fa-f]{6}u", cwh):
        ok(int(m.group(1), 16) == CWKEY_WORD, "drivers/cw_key.h: a word %s, not %02X" % (m.group(0), CWKEY_WORD))
    # the receive options: both sides name the same number, and only
    # drivers/rx_dsp.c makes the word (no cmd(0x5D...) anywhere)
    rxh = strip_comments((ROOT / "dsp/rxopt.h").read_text())
    m = re.search(r"#define\s+RXOPT_WORD\s+0x([0-9A-Fa-f]{2})", rxh)
    ok(m is not None and int(m.group(1), 16) == RXOPT_WORD, "dsp/rxopt.h: RXOPT_WORD is %02X" % RXOPT_WORD)
    arm = strip_comments((ROOT / "drivers/rx_dsp.h").read_text())
    m = re.search(r"#define\s+RX_DSP_WORD\s+0x([0-9A-Fa-f]{2})u", arm)
    ok(m is not None and int(m.group(1), 16) == RXOPT_WORD, "drivers/rx_dsp.h: RX_DSP_WORD is %02X" % RXOPT_WORD)
    for n, call in seen.items():
        if call in OWNERS.values():
            ok(OWNERS.get(n) == call, "dsp/main.c: %s takes word %02X, not its own" % (call, n))

    # the ARM's side: who sends 6A, 6F and the replay word
    senders = {n: [] for n in OWNERS}
    for p in sorted(ROOT.rglob("*.c")):
        if "tests" in p.parts or "sim" in p.parts or "third_party" in p.parts or "dsp" in p.parts:
            continue
        s = strip_comments(p.read_text(errors="replace"))
        for m in re.finditer(r"\bcmd\(\s*0x([0-9A-Fa-f]{2})[0-9A-Fa-f]{6}", s):
            n = int(m.group(1), 16)
            ok(n != RXOPT_WORD, "%s sends the receive options' word itself (drivers/rx_dsp.c makes it)" % p.name)
            # NB's and NR's settings (stock's 24 and 46 words) come from
            # the user's settings through drivers/rx_dsp.c, never a fixed one
            ok(n not in (0x24, 0x46), "%s sends a fixed %s word (drivers/rx_dsp.c makes it from the settings)"
               % (p.name, m.group(0)[4:]))
            if n in senders:
                senders[n].append(p.relative_to(ROOT).as_posix())
    for n in OWNERS:
        ok(senders[n] == ["drivers/radio.c"],
           "word %02X sent from radio.c alone (sent from %s)" % (n, senders[n] or "nowhere"))
    radio = strip_comments((ROOT / "drivers/radio.c").read_text())
    rep = body(radio, "radio_replay_audio")
    ok(re.search(r"cmd\(\s*0x%02X000000" % REPLAY_WORD, rep) is not None,
       "radio.c radio_replay_audio(): the replay word %02X" % REPLAY_WORD)
    ok(re.search(r"cmd\(\s*0x6F", rep) is None, "radio.c radio_replay_audio(): not 6F (the ALC's)")

    # the stock firmware's start-up words, and upstream's SHARC program
    dsp_c = strip_comments((ROOT / "drivers/dsp.c").read_text())
    start = re.search(r"startup_words\[\]\s*=\s*\{(.*?)\};", dsp_c, re.S)
    stock = {int(w, 16) >> 24 for w in re.findall(r"0x([0-9A-Fa-f]{8})", start.group(1))} if start else set()
    ok(len(stock) > 20, "drivers/dsp.c: startup_words found")
    ok(REPLAY_WORD not in stock, "the replay word %02X is one stock sends at start" % REPLAY_WORD)
    ok(RXOPT_WORD not in stock, "the receive options' word %02X is one stock sends at start" % RXOPT_WORD)
    ok(TSQ_WORD not in stock, "the tone squelch's word %02X is one stock sends at start" % TSQ_WORD)
    tsh = strip_comments((ROOT / "dsp/tonesq.h").read_text())
    m = re.search(r"#define\s+TSQ_WORD\s+0x([0-9A-Fa-f]{2})", tsh)
    ok(m is not None and int(m.group(1), 16) == TSQ_WORD, "dsp/tonesq.h: TSQ_WORD is %02X" % TSQ_WORD)

    # the transmit monitor (5D 03, dsp/mon.h): its sample is made once and
    # goes into the speaker codec's l and r alone; nothing the transmitter,
    # the USB codec or the web page gets ever names it
    code = re.sub(r"(?m)^\s*#[^\n]*", "", main_c)    # not the #include lines
    stmts = [re.sub(r"\s+", " ", s).strip() for s in re.findall(r"[^;{}]*\bmon\b[^;{}]*;", code)]
    allowed = [r"float a, side, d, l, r, mon;",
               r"mon = mon_frame\(\(float\)src_word\(\) \* \(src_gain\(\) / 2147483648\.0f\), "
               r"transmitting, phones \|\| tx_src == TXSRC_ARM, setup\.mode, loopback\);",
               r"l \+= mon;", r"r \+= mon;"]
    ok(len(stmts) == 4 and all(any(re.fullmatch(a, s) for a in allowed) for s in stmts),
       "dsp/main.c: the monitor's sample only made and added to l and r (%s)" % stmts)
    ok(main_c.count("mon_frame(") == 1, "dsp/main.c: mon_frame() called once")
    for s in re.findall(r"[^;{}]*(?:tx_frame\(|buf_x\[|buf_o\[|link_audio\()[^;{}]*;", main_c):
        ok(re.search(r"\bmon", s) is None, "dsp/main.c: the monitor reaches %s" % re.sub(r"\s+", " ", s).strip())

    # FM's speech high-pass (ShackBox, dsp/nfm.c nfm_voice, 2026-12-23):
    # called once, in FM and FM-N alone, after the ARM's feed (link_audio:
    # APRS, the decoders, the web page) took the audio; the PC's USB slot
    # keeps the machine's audio (tests/test_nfm_voice.c has the filter)
    flat = re.sub(r"\s+", " ", main_c)
    at = flat.find("nfm_voice(")
    ok(flat.count("nfm_voice(") == 1, "dsp/main.c: nfm_voice() called once")
    ok(re.search(r"if \(\(setup\.mode == RX_FM \|\| setup\.mode == RX_FMN\) && !side_test\) "
                 r"l = r = v = nfm_voice\(a\);", flat) is not None,
       "dsp/main.c: nfm_voice() only in FM and FM-N, into the speaker's v, l and r")
    ok(0 <= flat.find("link_audio(l, r,") < at, "dsp/main.c: the ARM's feed taken before nfm_voice()")
    ok("buf_o[wr + 1] = to_word(a);" in flat, "dsp/main.c: the PC's USB slot keeps the machine's audio")
    ok(re.search(r"buf_o\[wr\] = to_word\(audio_out & 2 \? clamp\(v \*", flat) is not None,
       "dsp/main.c: the headset gets the high-passed v")
    # FM's noise squelch (ShackBox, #116; tests/test_fm_sql.c has the
    # reading and the decision)
    ok(re.search(r"status_quiet\(rx == &rx_nfm && !transmitting && !loopback \? nfm_quiet\(\) : -1\);",
                 flat) is not None, "dsp/main.c: the noise reading only from rx_nfm, receiving")
    sq = flat.find("g_sq = sq_ramp(g_sq, squelch_open);")
    ok(sq >= 0 and flat.find("a *= g_sq; d *= g_sq;") > sq, "dsp/main.c: the squelch fades a and d (sqramp.h)")
    ok(0 <= sq < flat.find("link_audio(l, r,") and sq < flat.find("buf_o[wr + 1] = to_word(a);"),
       "dsp/main.c: the fade before the ARM's feed and the PC's slot")
    ok(re.search(r"if \(!squelch_open\) a = d = 0\.0f;", flat) is None, "dsp/main.c: no hard cut at the squelch")
    status_c = re.sub(r"\s+", " ", strip_comments((ROOT / "dsp/status.c").read_text()))
    ok("(quiet >= 0 ? 0x4000 | (quiet & 0xFF) : 0)" in status_c,
       "dsp/status.c: the reading in bits 7..0 with bit 14, in the S-meter's word")
    # AM's carrier reading (#288; tests/test_am_sql.c): the same byte, told
    # apart by bit 13, never both, so an ARM program from before it takes
    # nothing for FM's
    ok("status_carrier(rx == &rx_am && !transmitting && !loopback ? am_carrier() : -1);" in flat,
       "dsp/main.c: the carrier reading only from rx_am, receiving")
    ok("(carrier >= 0 && quiet < 0 ? 0x2000 | (carrier & 0xFF) : 0)" in status_c,
       "dsp/status.c: the carrier reading with bit 13, bit 14 clear")
    # FM's tone squelch reading (integ 2026-12-23): NOT in the S-meter's
    # word (whose bit 14 and bits 7..0 are #116's) but its own type-2 word
    # 2C 00 rr rr, only while a decoder is on, only in place of an S-meter
    # answer; type 2 ends a frame on the ARM (drivers/dsp.c), and stock's
    # type 2 is the COMP meter with tag 0 (DSP.md), so tag C is never stock's
    ok("tsq_reading()" not in status_c, "dsp/status.c: the tone reading kept out of the S-meter's word (#116's bits)")
    tsc = re.sub(r"\s+", " ", strip_comments((ROOT / "dsp/tonesq.h").read_text()))
    m = re.search(r"#define TSQ_READING_WORD 0x([0-9A-Fa-f]{8})", tsc)
    rw = int(m.group(1), 16) if m else 0
    ok(rw >> 28 == 2 and (rw >> 24 & 0xF) not in (0, 0xA) and rw & 0xFFFFFF == 0,
       "dsp/tonesq.h: the reading's word is type 2, a tag of its own (not stock's 0, not VOX's A): %08X" % rw)
    dsp_c = strip_comments((ROOT / "drivers/dsp.c").read_text())
    ok(re.search(r"t == 2\b", body(dsp_c, "dsp_frame_ends")) is not None, "drivers/dsp.c: type 2 ends a frame")
    order = [status_c.find(s) for s in ("keyer_hold() >= 0", "tx_comp_meter() >= 0", "tsq_poll(&f[0])", "f[0] = 0x1C000000")]
    ok(all(x >= 0 for x in order) and order == sorted(order),
       "dsp/status.c: BK-IN's, COMP's, then the tone reading, then the S-meter's: %s" % order)
    tq = strip_comments((ROOT / "dsp/tonesq.c").read_text())
    ok(re.search(r"if \(!rx_on\) \{\s*n = 0;\s*return 0;\s*\}", body(tq, "tsq_poll")) is not None,
       "dsp/tonesq.c: tsq_poll() answers nothing with no decoder on (stock's answers as before)")
    nfm_c = re.sub(r"\s+", " ", strip_comments((ROOT / "dsp/nfm.c").read_text()))
    ok(0 <= nfm_c.find("tsq_rx(v);") < nfm_c.find("v = lp_run(&lp_a, v);")
       and nfm_c.find("pb = b;") < nfm_c.find("tsq_rx(v);"),
       "dsp/nfm.c: the tone decoders take the discriminator itself, before the audio low-pass and de-emphasis")
    ok("tsq_" not in flat[flat.find("nfm_voice("):], "dsp/main.c: nothing of the tone squelch after nfm_voice()'s high-pass")
    radio_c = re.sub(r"\s+", " ", strip_comments((ROOT / "drivers/radio.c").read_text()))
    ok("radio.quiet = type == 1 && dsp_from_sd && (w & 0x4000) ? (int)(w & 0xFF) : -1;" in radio_c,
       "drivers/radio.c: the reading from our program only (bit 14)")
    sqb = re.sub(r"\s+", " ", body(strip_comments((ROOT / "drivers/radio.c").read_text()), "squelch"))
    ok(re.search(r"if \(radio\.mode == RADIO_FM\) \{.*open = fm_sql_step\(&fm_sq, radio\.sql, q,", sqb) is not None,
       "drivers/radio.c: squelch() asks fm_sql_step() in FM")
    # AM's (#288): from our program only, bit 13 alone; and what waits for a
    # clear channel goes by the S-meter as before it, a carrier on top
    ok("radio.carrier = type == 1 && dsp_from_sd && (w & 0x6000) == 0x2000 ? am_sql_quiet((int)(w & 0xFF)) : -1;" in radio_c,
       "drivers/radio.c: AM's reading from our program only (bit 13)")
    ok(re.search(r"\} else if \(radio\.mode == RADIO_AM\) \{ quiet = radio\.carrier; "
                 r"open = am_sql_step\(&fm_sq, radio\.sql, quiet,[^;]*; "
                 r"carrier = am_sql_step\(&fm_ch, FM_BUSY_SQL, quiet,[^;]*; \}", sqb) is not None,
       "drivers/radio.c: squelch() asks am_sql_step() in AM")
    ok(re.search(r"int s_over = 1;", sqb) is not None and len(re.findall(r"\bs_over = ", sqb)) == 2
       and re.search(r"if \(radio\.sql >= 127 && radio\.mode < RADIO_DV\) \{ int t = \(radio\.sql - 127\) \* 16383 >> 7; "
                     r"s_over = radio\.smeter >= 0 && radio_smeter_scaled\(radio\.smeter\) > t;", sqb) is not None
       and sqb.count("radio.channel_busy =") == 1
       and "radio.channel_busy = radio.mode == RADIO_AM ? am_sql_busy(s_over, quiet, carrier) "
           ": fm_sql_busy(quiet, carrier, radio.sql, open);" in sqb,
       "drivers/radio.c: AM's channel busy by the S-meter as before (always under 50 %), or a carrier")
    # the glue round it: no reading of the channel or the mode before, and
    # the scans and their pages asking for the mode's own
    ok("static inline int radio_sql_reading(int mode) { return mode == RADIO_FM ? radio.quiet "
       ": mode == RADIO_AM ? radio.carrier : -1; }"
       in re.sub(r"\s+", " ", strip_comments((ROOT / "drivers/radio.h").read_text())),
       "drivers/radio.h: radio_sql_reading() is FM's reading in FM, AM's in AM, none in the rest")
    ok("l.quiet = radio_sql_reading(radio.mode);" in re.sub(r"\s+", " ", body(strip_comments(
        (ROOT / "drivers/radio.c").read_text()), "look_read")),
       "drivers/radio.c: look_read() dates the reading of the mode it is in")
    ok(re.search(r"if \(radio\.hz != sq_hz \|\| radio\.mode != sq_mode\) \{ fm_sql_reset\(&fm_sq\); "
                 r"fm_sql_reset\(&fm_ch\); sq_hz = radio\.hz; sq_mode = radio\.mode; \}", sqb) is not None
       and 0 <= sqb.find("fm_sql_reset(&fm_ch);") < sqb.find("fm_sql_step("),
       "drivers/radio.c: a retune or a new mode starts both squelch states anew, before they are asked")
    for fn in ("radio_init", "radio_restart"):
        ok("radio.quiet = radio.carrier = -1;" in re.sub(r"\s+", " ", body(strip_comments(
            (ROOT / "drivers/radio.c").read_text()), fn)), "drivers/radio.c: %s() forgets both readings" % fn)
    for name, call in (("scan_ui.c", "scan_look_sql_open(tuned_mode(), radio.sql, radio_sql_reading(tuned_mode()))"),
                       ("scanner_ui.c", "scan_look_sql_open(radio.mode, radio.sql, radio_sql_reading(radio.mode))"),
                       ("scan_cmd.c", "scan_look_sql_open(mode, radio.sql, radio_sql_reading(mode))")):
        text = re.sub(r"\s+", " ", strip_comments((ROOT / "app" / name).read_text()))
        ok(call in text and text.count("scan_look_sql_open(") == 1 and "radio.quiet" not in text,
           "app/%s: SQL open on everything asked with the mode's own reading" % name)
    ok("open = open && radio.smeter >= 0" in sqb, "drivers/radio.c: from 50 % the S-meter's test as well, not instead")

    # VOX's levels (ShackBox, #118; tests/test_vox_lvl.c has the levels):
    # both sides name 5B; measured once a frame from the microphone's slot
    # as it comes and the speaker's sound, changing nothing; answered in
    # status.c after the version and the debug answers, before the rest
    vh = strip_comments((ROOT / "dsp/voxlvl.h").read_text())
    m = re.search(r"#define\s+VOX_LVL_WORD\s+0x([0-9A-Fa-f]{2})", vh)
    ok(m is not None and int(m.group(1), 16) == VOX_WORD, "dsp/voxlvl.h: VOX_LVL_WORD is %02X" % VOX_WORD)
    ok(seen.get(VOX_WORD) == "vox_lvl_word", "dsp/main.c: word %02X goes to vox_lvl_word" % VOX_WORD)
    ok(VOX_WORD not in stock, "VOX's word %02X is one stock sends at start" % VOX_WORD)
    ok(flat.count("vox_lvl_frame(") == 1 and
       "vox_lvl_frame((float)buf_m[mic_at + 1] * (1.0f / 2147483648.0f), audio_out & 1 ? l * speaker_gain : 0.0f);"
       in flat, "dsp/main.c: vox_lvl_frame() once, the mic's slot and the speaker's sound")
    ok(0 <= flat.find("if (!phones) l = 0.5f * (l + r);") < flat.find("vox_lvl_frame(") < flat.find("buf_s[wr] ="),
       "dsp/main.c: VOX's speaker level from what the speaker plays")
    st = re.sub(r"\s+", " ", body(strip_comments((ROOT / "dsp/status.c").read_text()), "status_command"))
    ok(0 <= st.find("} else if (dbg_left) {") < st.find("} else if (vox_lvl_poll(&f[0])) { arm_send(f, 1);")
       < st.find("} else if (keyer_hold() >= 0) {"),
       "dsp/status.c: VOX's answer after the version and debug answers, before BK-IN, COMP and the S-meter")

    up = None
    for ref in ("upclone/develop", "up/develop"):
        try:
            up = subprocess.run(["git", "show", ref + ":src/dsp/main.c"], cwd=ROOT,
                                capture_output=True, text=True).stdout
        except OSError:
            up = None
        if up:
            break
    if up:                              # only where upstream's tree was fetched
        up_tops = {n for n, _ in tops(strip_comments(up))}
        ok(REPLAY_WORD not in up_tops, "the replay word %02X is taken by upstream's SHARC program" % REPLAY_WORD)
        ok(CWKEY_WORD not in up_tops, "the keyer memories' word %02X is taken by upstream's SHARC program" % CWKEY_WORD)
        ok(RXOPT_WORD not in up_tops, "the receive options' word %02X is taken by upstream's SHARC program" % RXOPT_WORD)
        ok(TSQ_WORD not in up_tops, "the tone squelch's word %02X is taken by upstream's SHARC program" % TSQ_WORD)

    print("test_dsp_words: %d checks, %d failed" % (checks, failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
