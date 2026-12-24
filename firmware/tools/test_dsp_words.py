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
    0x5D: "rxopt_word",         # the receive options (dsp/rxopt.h; sent by drivers/rx_dsp.c)
    0x24: "nb_word",            # stock's NB settings word, ShackBox's blanker (dsp/nb.h)
    0x46: "nr_word",            # stock's NR level word, ShackBox's noise reduction (dsp/nr.h)
}
CWKEY_WORD = 0x64
# ours: the SHARC's receive options, 5D kk vv vv (dsp/rxopt.h, drivers/rx_dsp.h)
RXOPT_WORD = 0x5D
# upstream's numbers (va3bpf/Open705): free here, or taken by its handler
UPSTREAM = {}
REPLAY_WORD = 0x65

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

    # the transmit monitor (5D 03, dsp/mon.h): its sample is made once and
    # goes into the speaker codec's l and r alone; nothing the transmitter,
    # the USB codec or the web page gets ever names it
    code = re.sub(r"(?m)^\s*#[^\n]*", "", main_c)    # not the #include lines
    stmts = [re.sub(r"\s+", " ", s).strip() for s in re.findall(r"[^;{}]*\bmon\b[^;{}]*;", code)]
    allowed = [r"float a, side, d, l, r, mon;",
               r"mon = mon_frame\(\(float\)src_word\(\) \* \(src_gain\(\) / 2147483648\.0f\), "
               r"transmitting, phones, setup\.mode, loopback\);",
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
    radio_c = re.sub(r"\s+", " ", strip_comments((ROOT / "drivers/radio.c").read_text()))
    ok("radio.quiet = type == 1 && dsp_from_sd && (w & 0x4000) ? (int)(w & 0xFF) : -1;" in radio_c,
       "drivers/radio.c: the reading from our program only (bit 14)")
    sqb = re.sub(r"\s+", " ", body(strip_comments((ROOT / "drivers/radio.c").read_text()), "squelch"))
    ok(re.search(r"if \(radio\.mode == RADIO_FM\) \{.*open = fm_sql_step\(&fm_sq, radio\.sql, q,", sqb) is not None,
       "drivers/radio.c: squelch() asks fm_sql_step() in FM")
    ok("open = open && radio.smeter >= 0" in sqb, "drivers/radio.c: from 50 % the S-meter's test as well, not instead")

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

    print("test_dsp_words: %d checks, %d failed" % (checks, failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
