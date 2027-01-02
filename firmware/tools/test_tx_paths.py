#!/usr/bin/env python3
"""The transmit-path audit, as a test: every way the firmware can key the
transmitter goes through tx_guard, and SET > Function > Transmit is
checked in the transmit code itself (Bruce, 2026-12-16).

    python3 tools/test_tx_paths.py [SRC]

Reads the sources (SRC, default src/ next to this folder); builds and runs
nothing. tests/test_tx_enable.c tests tx_guard's answers; this checks that
the code that keys asks it, and that nothing else keys:

  - the transmitter is keyed only in drivers/radio.c tx_on() (TRAS,
    SCTXS, the sub-CPU's transmit), and tx_on() is called once, in
    tx_poll(), only after tx_guard_may_key() said TXG_OK;
  - tx_poll() refuses with Transmit OFF before any other check, and cuts
    a transmission when it is turned OFF; tx_on() checks it before the
    PA's bias;
  - the drive DAC is written only from tx_guard's ceiling (tx_drive_of
    -> tx_guard_drive_target, tx_guard_slew), or 0;
  - nothing outside radio.c asks for transmit but through radio_tx_ask()
    (a bare radio_want_tx write may only stop);
  - the console's raw writes (mw, dsp w/dac/f40/f24, tx sub/subcmd) ask
    tx_guard_raw_ok, "go" is USB only, and "tx on" is USB only;
  - the menu rows only set the value;
  - the receive-only FOX app (apps/fox) and the GPS track logger
    (app/track_*) name no transmit entry point;
  - the repeater directory (app/rptdir_*) names no transmit entry point
    and tunes by radio_request() only (no shift, no tone);
  - MENU > MAPS > WEATHER (apps/weather/wx*) names no transmit entry point and
    no network call: it reads the card's cache and fetches nothing;
  - MENU > FIELD > POTA's activator library (shackbox_pota.h) is
    called from app/pota_card.c alone, which names no transmit, tuning,
    setting or network call (the log, the count, the park file only);
  - the one-tap presets (app/preset*, and app/cfg_file.* that reads their
    file) name no transmit entry point; a preset tunes by radio_request()
    and the filter only, and writes no setting (the transmit switch, the
    power cap, RF POWER are out of its reach);
  - the first-run setup wizard (app/setup_wiz.*, app/setup_ui.*) names
    no keying, Transmit-switch or power name; of the band plan's only the
    read-outs and the screen's narrowing, tx_guard_set_region in
    setup_wiz.c alone and only with @local 0 (never wider);
  - voice memories (app/vmem*) play to the speaker only: no keying
    entry point, no transmit audio (radio_tx.on read only);
  - the APRS receiver and notices (app/aprs_rx.*, app/aprs_note.*) name
    no transmit entry point, and the APRS page (app/aprs_ui.*) only the
    beacon's (aprs_tx.h: one beacon per BEACON press, on gen_tx); a
    frequency heard is tuned by radio_request() only on a touch (QSY), and
    a message to my call is never answered;
  - the receive-only ACARS app (apps/acars: the airband, where nothing
    may transmit) names no transmit entry point, and tunes by
    kit_rx_tune() only, as every page app (apps/pages.mk);
  - MENU > FIELD > EMERGENCY (app/emg*, docs/EMERGENCY_MODE.md) is
    receive and logging only: its files name no transmit entry point, the
    power cap or the transmit switch; it tunes by radio_request() only, in
    emg_ui.c tune() (a net) and emg_ui_closed() (the radio put back); the
    one setting it changes is its own Emergency Key, from SET > Function;
  - the receive-only POCSAG page (app/pocsag_*: pagers, on the FM channel tuned or DAPNET) names no transmit
    entry point; it tunes by radio_request() only, on the digital modes'
    receive path (RADIO_DMR), and only after its decoder and listener are
    started (so every keying is already refused); closing it puts the
    radio back before the listener is let go;
  - the receive-only AIS page (app/ais_*: ships, on 161.975 or 162.025 MHz) names no transmit
    entry point; it tunes by radio_request() only, on the digital modes'
    receive path (RADIO_DMR), and only after its decoder and listener are
    started (so every keying is already refused); closing it puts the
    radio back before the listener is let go;
  - the receive-only dPMR page (app/dpmr_*: SET > DV MODES > dPMR, on the frequency found or dPMR446) names no transmit
    entry point; it tunes by radio_request() only, on the digital modes'
    receive path (RADIO_NXDN48), and only after its decoder and listener are
    started (so every keying is already refused); closing it puts the
    radio back before the listener is let go;
  - MENU > FIELD > FIELD DAY (app/fd_net.*, app/fd_ui.*) and its UDP
    broadcasts (wifi/udp_bcast.*) name no transmit entry point and never
    tune: they read the radio's frequency and mode to log them;
  - MENU > RADIO > MEMORY's CHIRP.CSV import and export (app/chirp_csv.c,
    app/chirp_file.c, the page's CHIRP panel) never key, tune, or touch
    the transmit switch, the power cap, the band limits or the settings:
    an imported channel is only memory_put();
  - SCAN > SCANNER (app/scanner*.c, docs/SCANNER.md) is receive only: its
    sources name no transmit entry point and no setting, and tune only
    by radio_request() in scanner_ui_poll(); the one setting it changes
    is its own groups and lockouts (settings.h scan_*): settings_set()
    once, in scanner_ui.c keep(), on a settings_get() copy changed only
    by scanner.c scanner_saved_store(), which writes scan_* alone;
  - SAT.BIN (apps/sat, docs/SAT.md) keys nothing: its sources name no
    transmit entry point, no split and no setting but settings_get();
    TRACK tunes only by kit_rx_tune(), once, in sat_trk.c chosen(), after
    kit_rx_can(); its uplink only by apps/kit/kit_uplink.c, which is
    locked, holds everything while no uplink is on, and keys nothing;
  - CI-V on the USB cable (app/civ*.c, docs/CIV.md) is receive only: its
    sources name no transmit entry point (but civ.c reading radio_tx.on)
    and no setting but the AF/RF-SQL knob's three levels (writes from the PC never change the transmit switch,
    the power cap or the band limits), tune only by radio_request() in
    civ.c after radio_mode_ok(); USB's DTR and RTS reach no radio code;
    its menu rows only set the value;
  - USB audio (app/usb_audio.c, app/uac_rate.c, docs/USB_AUDIO.md) is
    receive audio to the PC only: its sources name no transmit entry
    point, modulator or playback path, tune nothing and write no setting;
    usb.c gives it an isochronous IN pipe only, never read; the
    descriptors' audio function has one endpoint, IN, and one terminal
    each way (the receiver in, USB streaming out to the PC);
  - MENU > FIELD > CONTEST (app/contest*, docs/CONTEST.md) logs only:
    its sources name no transmit entry point (no keyer, no CW or voice
    memories), no setting but settings_get(), and never tune: the band
    and mode are read from the radio, not set;
  - Open705's test FPGA (TXG_TEST_FPGA) refuses every keying after
    Transmit OFF, until allowed on the screen only: not at power-on, not
    kept over tx_guard_init or a new start on it, not while keyed, and
    set before the radio runs on it;
  - instant replay (app/replay.c, docs/REPLAY.md) plays through the
    receive path only: it names no transmit entry point, is refused and
    ended while transmitting, and its 69 word is sent by radio.c alone
    (voice memories, app/vmem.c, play the same way under the same rules);
    the SHARC never plays it while transmitting;
  - ISB (drivers/ssb_rx.c, docs/DSB_ISB.md) is receive only:
    tx_guard_may_key() refuses LSB and USB while it is chosen
    (TXG_RX_ONLY), after Transmit OFF, the region hold and the test FPGA
    and before the latches and the band plan, for every source; the
    choice sets the refusal before it is made and clears it only after
    SSB or DSB is, and only ssb_rx.c (and tx_guard_init) sets it. DSB
    transmits (#115): while it is chosen tx_guard counts LSB and USB both
    sides of the carrier (tx_guard_emission) and refuses their data modes
    (TXG_DSB_DATA, right after TXG_RX_ONLY); ssb_rx.c sets that before
    DSB is chosen and clears it only after SSB or ISB is, and only
    ssb_rx.c (and tx_guard_init) sets it; the
    choice is not taken while keyed; tx_poll() cuts a transmission in LSB
    or USB once it is set; only radio.c's filter_words() sends their
    words, through ssb_rx.c's; ssb_rx.c names no transmit entry point,
    and the SHARC's transmitter has no case for ISB's codes (DSB's is
    USB's modulator with Q = 0 before the limiter, #115).
  - receive-only pages' discriminator listener (app/voc_cmd.c
    voc_link_listen, modes.h struct dv_listen; POCSAG, AIS, dPMR):
    setting one refuses every keying (tx_guard_set_rx_page, TXG_RX_PAGE)
    before the listener is set and allows it only after it is let go,
    and only voc_link_listen sets that refusal; tx_guard_may_key()
    refuses for every source after Transmit OFF, the hold, the test FPGA
    and DSB/ISB and before the latches; tx_poll() cuts a transmission
    once it is set; while a listener is set the vocoders' task runs no
    mode's transmitter (listen_run() names no tx_start, tx_sample or
    play_tx_put, drops the transmit audio, and link_run() returns after
    it before any mode is chosen).
  - MENU > DV > DR (app/dr*.c, docs/DR.md) keys nothing: its sources
    name no transmit entry point and set no transmit setting; D-STAR is
    keyed by the PTT as before (tx_poll, tx_guard). The route it keeps goes
    into the header (modes/dstar.c dstar_tx_start, dr_fields), and a
    repeater route is refused before keying in D-STAR
    (menu_ui_tx_missing -> dr_ui_tx_missing -> dr_tx_block), after the
    Transmit OFF check.
  - MENU > CW > CW MEM (app/kmem*.c, docs/KEYER.md): the CW keyer's
    memories. Only kmem_send() may ask for a transmission: Transmit OFF
    first, then by cw_key_send() once (CW's one way out, checked below:
    Transmit OFF first there too, radio_tx_ask(CW_KEY_ASK_S, TXG_SRC_CW)
    only) and nothing else; only kmem_send() calls cw_key_send(). The
    other keyer files name no transmit entry point.
  - MENU > TOOLS > TUNER (app/tuner*.c, docs/TUNER_ATU10.md): the carrier
    is tuner_run.c's alone, behind the same lock; the page itself keys
    nothing: TUNER_BENCH_OPEN is 0, a constant of the build that no console
    command and no compiler option opens; its sources name no transmit entry
    point, and nothing outside tuner.c reads tuner_want().
  - the web page's PTT (app/web_ptt.c, wifi/web.c /ptt/*, docs/WEB_PTT.md)
    keys only by radio_tx_ask(WEB_PTT_ASK_S, TXG_SRC_WEB) in
    web_ptt_poll(), only when the gate (which has a key only with SET >
    Function > Web PTT ON and a console password) says so and the page
    let go since it was last stopped; it stops (radio_tx_ask(0, ...)) when
    the gate drops, the server stops, the setting or password changes, and
    from the gui task when the Wi-Fi task stops polling; its requests come
    after the console password check; TXG_SRC_WEB is named nowhere else
    but tx_guard, and is automatic; the menu row only sets the value.
  - CW keyed per element (drivers/cw_key.c, docs/HF_TX.md): CW text goes
    out by cw_key_send() only, which checks Transmit before it queues or
    asks, and asks by radio_tx_ask(CW_KEY_ASK_S, TXG_SRC_CW) only; the
    keyer (sbx_cw_*) is run by cw_key.c alone; radio.c takes the text
    with CW's request in tx_poll() (another's request drops it), turns the SHARC's CW gate on only
    just before tx_on() on the way that keys (why == TXG_OK), sends the
    keyer's runs only while keyed and not cut, cuts on a stuck key, and
    turns the gate off only after tx_off(); the SHARC's key can be down
    only while its transmit bit is on.

Prints "test_tx_paths: N checks, M failed" as the C tests do (src/Makefile).
"""
import re
import sys
from pathlib import Path

checks = failed = 0


def ok(cond, what):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("FAIL: " + what)


def strip_comments(s):
    s = re.sub(r"/\*.*?\*/", lambda m: " " * len(m.group(0)), s, flags=re.S)
    return re.sub(r"//[^\n]*", "", s)


def body(src, name):
    """the body of C function @name in @src (comments gone), '' if none"""
    m = re.search(r"^[a-z][^\n;]*\b" + re.escape(name) + r"\([^;{]*\)\s*\{", src, flags=re.M)
    if not m:
        return ""
    i, depth = m.end() - 1, 0
    for j in range(i, len(src)):
        if src[j] == "{":
            depth += 1
        elif src[j] == "}":
            depth -= 1
            if depth == 0:
                return src[i:j + 1]
    return ""


def branch(src, start_pat):
    """the block that follows the first match of @start_pat (up to its '{'): its text"""
    m = re.search(start_pat, src)
    if not m:
        return ""
    i = src.find("{", m.end() - 1)
    depth = 0
    for j in range(i, len(src)):
        if src[j] == "{":
            depth += 1
        elif src[j] == "}":
            depth -= 1
            if depth == 0:
                return src[i:j + 1]
    return ""


def main():
    root = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parent.parent / "src"
    # the ARM's sources: not the SHARC's program (src/dsp, which keys
    # nothing of its own: the ARM's words and TRAS do), the build's copies,
    # the tests or the borrowed code
    files = {p: strip_comments(p.read_text(errors="replace"))
             for p in root.rglob("*.c")
             if not {"third_party", "tests", "build", "dsp"} & set(p.relative_to(root).parts[:-1])}
    files = {p: s for p, s in files.items() if p.relative_to(root).as_posix() != "drivers/rf.c"}
    radio = strip_comments((root / "drivers/radio.c").read_text())
    guard = strip_comments((root / "drivers/tx_guard.c").read_text())

    # -- a new key-up is counted when all that is said of it is set: who sees
    #    the count (voc_cmd.c's modulator, another task) then sees its source
    keyed = re.search(r"if\s*\(on\)\s*\{(.*?)\}", body(guard, "tx_guard_keyed"), flags=re.S)
    said = [x.strip() for x in keyed.group(1).split(";") if x.strip()] if keyed else []
    ok(len(said) > 2 and said[-1] == "keyups_n++" and "__asm__" in said[-2] and
       any(x.startswith("au.keyed_src =") for x in said[:-2]), "tx_guard_keyed: the key-up counted last, after its source")

    # -- the keying itself: only in tx_on()
    tx_on = body(radio, "tx_on")
    ok(tx_on != "", "radio.c has tx_on()")
    keying = [r"pin_set\(5,\s*P5_TRAS,\s*1\)", r"pin_set\(4,\s*P4_SCTXS,\s*1\)", r"sub_tx\s*=\s*1\s*;",
              r"pin_set\(5,\s*P5_TRAS,\s*[^0)]"]
    for pat in keying[:3]:
        ok(len(re.findall(pat, radio)) == 1 and re.search(pat, tx_on),
           "radio.c: %s only in tx_on()" % pat)
    for p, s in files.items():
        if p.name in ("radio.c",) or "sim" in p.parts:
            continue
        for pat in keying:
            ok(not re.search(pat, s), "%s keys the transmitter (%s) outside radio.c tx_on()" % (p.relative_to(root), pat))
        ok(not re.search(r"\bP5_TRAS\b|\bP4_SCTXS\b", s), "%s names the T/R lines" % p.relative_to(root))

    # -- tx_on() called once, in tx_poll(), after TXG_OK
    calls = [m.start() for m in re.finditer(r"\btx_on\(\)\s*;", radio)]
    ok(len(calls) == 1, "tx_on() called exactly once in radio.c (found %d)" % len(calls))
    tx_poll = body(radio, "tx_poll")
    ok(re.search(r"\btx_on\(\)\s*;", tx_poll) is not None, "tx_on() is called from tx_poll()")
    # -- the time-out timer's clocks: every one tx_poll() keeps is set from its
    # own `now` (taken once at its top), never a later ticks(): a later one
    # made `now - tot_at` wrap in the same poll and the time-out cut every
    # key-up at once (seen on the radio, int15)
    for clk in ("tot_at", "radio_tx.t0", "radio_tx.until"):
        sets = re.findall(r"\b%s\s*=\s*([^;]+);" % re.escape(clk), tx_poll)
        ok(sets != [] and all(re.search(r"\bnow\b", v) and "ticks(" not in v for v in sets),
           "tx_poll(): %s set from its own now only: %s" % (clk, sets))
    # -- BK-IN and the time-out timer: a cut BK-IN transmission is not keyed
    # again while the paddle is held. tx_guard_ptt() clears the TOT latch
    # whenever the mic/BT PTT is up, and radio_key_poll asks again while the
    # paddle is held unless key_refused: a held or stuck paddle re-keyed
    # about 10 ms after every TOT cut, for ever (review 2026-12-19)
    end = tx_poll[tx_poll.find("radio_tx_end = 0;"):]
    m = re.search(r"if\s*\(\s*by_key\s*&&\s*tx_cut\s*\)\s*key_refused\s*=\s*1\s*;", end)
    ok(m is not None and m.start() < end.find("tx_cut = 0;"),
       "tx_poll(): a BK-IN transmission cut (by_key && tx_cut) sets key_refused before tx_cut is cleared")
    # -- a refused PTT key-up leaves no by_ptt behind: else an automatic
    # request taken while the PTT is still held was judged as TXG_SRC_MIC
    # (no ask_max, no automatic budget) and held open by tx_open = by_ptt
    # (review 2026-12-19)
    ok(re.search(r"if\s*\(\s*by_ptt\s*&&\s*!radio_tx\.on\s*\)\s*\{[^}]*\bby_ptt\s*=\s*0\s*;", tx_poll) is not None,
       "tx_poll(): by_ptt cleared when nothing is keyed (a refused PTT key-up)")
    for p, s in files.items():
        if p.name != "radio.c":
            ok(not re.search(r"\btx_on\(\)", s), "%s calls tx_on()" % p.relative_to(root))
    m = re.search(r"if\s*\(([^{]*)\)\s*\{[^{}]*?(?:\{[^{}]*\}[^{}]*?)*\btx_on\(\)\s*;", tx_poll, flags=re.S)
    cond = m.group(1) if m else ""
    ok("why == TXG_OK" in cond, "tx_on() only under \"why == TXG_OK\" (got: %s)" % cond.strip())
    # why comes from tx_guard_may_key on the way that keys
    ok(re.search(r"why\s*=\s*tx_guard_may_key\(", tx_poll) is not None, "tx_poll() asks tx_guard_may_key()")
    # every assignment of why in tx_poll: TXG_OK at the start, a refusal, or tx_guard_may_key's answer
    for a in re.findall(r"\bwhy\s*=\s*([^;=][^;]*);", tx_poll):
        a = a.strip()
        ok(a.startswith("TXG_") or a.startswith("tx_guard_may_key(") or
           a in ("tx_guard_freq_src(tx_guard_keyed_src(), radio_tx.hz, radio.mode, tx_digital)",
                 "tx_guard_keyed_seg(radio_tx.hz, radio.mode, tx_digital)"),
           "tx_poll(): why = %s" % a)
    ok(len(re.findall(r"\bwhy\s*=\s*TXG_OK\b", tx_poll)) == 1 and "int why = TXG_OK" in tx_poll,
       "tx_poll(): why is TXG_OK only where it starts, before the checks")
    # -- dTX / SPLIT (#119; duplex extends radio_tx_freq): every check before
    # keying is made on the TRANSMIT frequency radio_tx_freq() gives, never
    # on the receive one (radio.hz, or the receiver's with RIT); the radio
    # is retuned there before tx_on() when it is elsewhere and tuned back
    # once the transmitter is off. Before this, with RIT on, the
    # transmitter went out where the receiver was (shown + RIT), and
    # tx_guard judged the frequency shown.
    txf = body(radio, "radio_tx_freq")
    ok("txfreq_plan(" in txf, "radio_tx_freq(): the transmit frequency from txfreq_plan()")
    # integ (2026-12-23): duplex's frequency is txfreq_plan's base, SPLIT
    # replaces it (the duplex plan then reads simplex), RIT is passed only
    # as the shared dTX offset
    ok(0 <= txf.find("duplex_plan(src, radio.mode, radio.hz, radio_rx_hz(radio.hz), d);") < txf.find("txfreq_plan(")
       and "txfreq_plan(src, radio.mode, radio.hz, d->tx_hz, radio.rit, hz)" in txf,
       "radio_tx_freq(): duplex_plan() first, its tx_hz txfreq_plan()'s base")
    ok(re.search(r"if \(txfreq_split\(\) && txfreq_src_ok\(src\)\) \{[^}]*d->tx_hz = radio\.hz;[^}]*d->dir = DUP_SIMPLEX;", txf)
       is not None, "radio_tx_freq(): SPLIT in force for the source: the duplex offset not applied (SPLIT replaces the base)")
    ok(len(re.findall(r"\bradio_tx_freq\(", tx_poll)) == 1, "tx_poll(): radio_tx_freq() asked once, at the key-up")
    asks = re.findall(r"tx_guard_may_key\(([^;]*?)\)\s*;", tx_poll, flags=re.S)
    ok(asks != [] and all(re.split(r",", a)[-3].strip() == "tx_hz" for a in asks),
       "tx_poll(): tx_guard_may_key() asked about tx_hz, the transmit frequency, each time: %s" % asks)
    ok(re.search(r"radio_tx_path_at\(\s*tx_hz\s*\)", tx_poll) is not None and
       not re.search(r"radio_tx_path_at\(\s*radio\.hz\s*\)", tx_poll),
       "tx_poll(): the transmit path checked at tx_hz")
    ok(len(re.findall(r"int why = tx_guard_freq_src\(tx_guard_keyed_src\(\), radio_tx\.hz, radio\.mode, tx_digital\);\s*"
                      r"if \(why == TXG_OK\)\s*why = tx_guard_keyed_seg\(radio_tx\.hz, radio\.mode, tx_digital\);\s*"
                      r"if \(why != TXG_OK && !tx_cut\) \{[^}]*tx_cut = 1;", tx_poll)) == 1 and
       not re.search(r"tx_guard_freq(?:_src)?\([^;]*\bradio\.hz\s*,", tx_poll),
       "tx_poll(): while keyed, the band plan, then the US segments, checked at radio_tx.hz (the frequency keyed), for the source that keyed")
    ok(re.search(r"radio_tx\.hz\s*=\s*tx_hz\s*;", tx_poll) is not None, "tx_poll(): radio_tx.hz is the transmit frequency")
    retune = tx_poll.find("tx_retune(")
    ok(retune > 0 and retune < tx_poll.find("tx_on();") and
       re.search(r"tx_hz\s*!=\s*radio_rx_hz\(\s*radio\.hz\s*\)", tx_poll[:retune + 20]) is not None,
       "tx_poll(): retuned to tx_hz (tx_retune) before tx_on() when the receiver is elsewhere")
    # integ (2026-12-23): ONE retune, duplex's (the DSP's 13 word and the
    # LO, the lock wait, UNLK read; never another band record), for every
    # key-up whose TX frequency is not the receiver's; it was set_at() on
    # xitbcl, so the pattern moved with the code
    rt = body(radio, "tx_retune")
    ok("cmd(0x13000000 | (hz / 100 & 0xFFFFFF));" in rt and "sub_hz = route.sub_hz;" in rt
       and not re.search(r"radio\.hz\s*=", rt),
       "tx_retune(): the DSP's word and the LO to the transmit frequency, the shown one kept")
    keyed = tx_poll[tx_poll.find("tx_retune("):tx_poll.find("tx_on();")]
    ok(re.search(r"\btx_moved\s*=\s*tx_hz\s*!=\s*radio_rx_hz\(radio\.hz\)\s*;", keyed) is not None,
       "tx_poll(): tx_moved set before tx_on() when it transmits elsewhere than the receiver")
    after = tx_poll[tx_poll.find("tx_off();"):]
    m = re.search(r"if\s*\(\s*tx_moved\s*\)\s*\{[^}]*tx_moved\s*=\s*0\s*;[^}]*rx_retune\(\s*radio_rx_hz\(\s*radio\.hz\s*\)\s*\)", after)
    ok(m is not None, "tx_poll(): after tx_off(), back to the receive frequency (RIT included) when it moved")
    rr0 = body(radio, "rx_retune")
    ok("radio_set(radio.hz, m);" in rr0 and "m = rx_mode_back >= 0 ? rx_mode_back : radio.mode;" in rr0, "rx_retune(): the whole receiver tuned again if its route is gone")
    ok("radio_rx_hz(shown)" in body(radio, "radio_set"), "radio_set(): the receiver where RIT puts it")
    # -- dTX / SPLIT on the radio's screen (#119): saved dTX and SPLIT read
    # at every start (main.c, the app kit, the simulator), each change on
    # the screen saved; the screen only sets them (tx_poll keys)
    for rel, fn in (("app/main.c", None), ("apps/kit/app_kit.c", "card_ready"), ("sim/sim_main.c", None)):
        src = strip_comments((root / rel).read_text(encoding="utf-8"))
        ok(re.search(r"\btxfreq_load\(&s\)\s*;", body(src, fn) if fn else src) is not None,
           "%s: dTX and SPLIT read from the settings at start (txfreq_load)" % rel)
        # and the FM/DV shift: without it an app started with Transmit
        # carried ON sent on the band's default shift, not the operator's
        dup = re.search(r"\bduplex_load\(&s\)\s*;", body(src, fn) if fn else src)
        ok(dup is not None, "%s: DUP, Auto Repeater and the offsets read from the settings at start (duplex_load)" % rel)
        if fn:
            b = body(src, fn)
            ok(0 <= b.find("tx_guard_load_region(") < b.find("duplex_load(") < b.find("dsp_files_load("),
               "%s: the shift after the region, before the radio may start (dsp_files_load)" % rel)
    # the US licence class (#280): a card app is its own program with its
    # own tx_guard, so it takes the class over at its start too; without
    # it Technician and General narrowed nothing inside an app
    for rel, fn in (("app/main.c", None), ("apps/kit/app_kit.c", "card_ready")):
        src = strip_comments((root / rel).read_text(encoding="utf-8"))
        b = body(src, fn) if fn else src
        ok(0 <= b.find("tx_guard_load_region(s.tx_region);") < b.find("tx_guard_set_class(s.us_class);"),
           "%s: the US licence class read from the settings at start, after the band plan (tx_guard_set_class)" % rel)
    # FM's tone, in both radio tasks before the radio is tuned
    # the ARM's sound (gen_tx's AUDIO carriers) needs play_poll() in the loop that
    # runs gen_tx_poll(): without it the line stops after 170 ms and the mode with
    # it (PSK, ARDOP and XARA in rc.3). In the kit's own loop, for every card app
    for rel in ("app/main.c", "apps/kit/app_kit.c"):
        s2 = strip_comments((root / rel).read_text(errors="replace"))
        ok(re.search(r"\bplay_poll\(\);(?:(?!for \(;;\)).)*?\bgen_tx_poll\(\);", s2, re.S) is not None,
           "%s: play_poll() runs before gen_tx_poll() in the radio loop" % rel)
    for rel in ("app/main.c", "apps/kit/app_kit.c"):
        b = body(strip_comments((root / rel).read_text(encoding="utf-8")), "dsp_task")
        ok(0 <= b.find("tone_cfg_load(&radio_tone, s.tone_mode, s.tone_ctcss, s.tone_dcs, s.tone_dcs_inv);") < b.find("radio_set("),
           "%s: FM's tone read from the settings before the radio is tuned (tone_cfg_load)" % rel)
    rui2 = strip_comments((root / "app/radio_ui.c").read_text(encoding="utf-8"))
    keep = body(rui2, "txfreq_keep")
    ok("txfreq_store(&s)" in keep and "settings_set(&s)" in keep, "radio_ui.c txfreq_keep(): dTX and SPLIT saved")
    upd = body(rui2, "radio_ui_update")
    m = re.search(r"txfreq_set_dtx\(!txfreq_dtx\(\)\);\s*txfreq_keep\(\);", upd)
    ok(m is not None, "radio_ui_update(): RIT/dTX held 1 s turns dTX on/off and saves it")
    tap = body(rui2, "func_tapped")
    ok(re.search(r"txfreq_split_from\(tuned\(\)\);\s*txfreq_set_split\(func_state\[i\]\);\s*txfreq_keep\(\);", tap)
       is not None, "func_tapped(): SPLIT on starts the other VFO in this band, then saved")
    for fn in ("txfreq_keep", "key_rit", "func_tapped"):
        ok(not re.search(r"radio_tx_ask|radio_want_tx|tx_guard_may_key|tx_guard_set_enabled|tx_on\(",
                         body(rui2, fn)), "radio_ui.c %s(): sets dTX/SPLIT only, keys nothing" % fn)
    # -- XFC (#119): held, the receiver on the transmit frequency the
    # operator's PTT would use (radio_tx_freq), back once let go; receive
    # only, from the screen's key alone
    xp = body(radio, "xfc_poll")
    ok(re.search(r"radio_tx_freq\(TXG_SRC_MIC,\s*&t,\s*0\)\s*==\s*TXF_OK", xp) is not None and
       "set_at(radio.hz, t, radio.mode)" in xp and "radio_set(radio.hz, radio.mode)" in xp,
       "radio.c xfc_poll(): held, the receiver at radio_tx_freq's; let go, back to the receive frequency")
    ok(not re.search(r"radio_tx_ask|radio_want_tx|tx_guard_may_key|tx_guard_keyed|tx_on\(|tx_retune\(", xp),
       "radio.c xfc_poll(): receive only, keys nothing")
    ok(re.search(r"if \(!radio\.rx \|\| radio_tx\.on\)\s*return;", xp) is not None,
       "radio.c xfc_poll(): never retunes while keyed (set_at would move the transmitter)")
    # -- Busy Lockout (#121): radio.c tells tx_guard the channel's state
    # before any key-up is asked about; only the loaders and the menu row
    # set the setting; nothing else says busy
    tp = body(radio, "tx_poll")
    b = tp.find("tx_guard_set_busy(")
    ok(b >= 0 and b < tp.find("tx_guard_may_key("),
       "radio.c tx_poll(): the channel's busy state given to tx_guard before the key-up is asked about")
    ok(re.search(r"tx_guard_set_busy\(!radio_tx\.on && radio\.rx &&\s*\(RADIO_MODE_DV\(radio\.mode\) \? "
                 r"call_rx_on_air\(\)\s*: radio\.squelch_open \|\| \(radio\.mode == RADIO_FM && air_heard\)\)\)", tp) is not None
       and re.search(r"\bair_heard = open && carrier;\s*tone_shut = open && !radio_tone_open;", body(radio, "squelch")) is not None
       and len(re.findall(r"\bair_heard = ", radio)) == 1,
       "radio.c tx_poll(): busy = FM's squelch open or a carrier with another tone (#308), DV's call coming in on the "
       "air (not the one of a network's the hotspot is to relay), not while keyed")
    # after our own transmission channel_busy stays 1 until the receiver has
    # been read again, back on the channel (#308)
    sq = body(radio, "squelch")
    ok(re.search(r"if \(own_wait\(\)\) \{\s*fm_sql_reset\(&fm_ch\);\s*return;\s*\}\s*radio\.channel_busy = ", sq) is not None
       and re.search(r"if \(!radio\.rx \|\| radio_tx\.on\) \{\s*rx_look\.known = 0;\s*chan_own_step\(&own_tx, 1, 0, -1\);\s*\}", radio) is not None
       and re.search(r"return chan_own_step\(&own_tx, 0, reading, look_now\.there_ms\);", body(radio, "own_wait")) is not None
       and len(re.findall(r"\bchan_own_step\(", radio)) == 2,
       "radio.c squelch(): nothing said of the channel from a reading of before our own transmission")
    for p, s in files.items():
        rel = p.relative_to(root).as_posix()
        if rel not in ("drivers/radio.c", "drivers/tx_guard.c"):
            ok(not re.search(r"\btx_guard_set_busy\(", s), "%s says the channel is busy (radio.c only)" % rel)
        if rel not in ("drivers/tx_guard.c", "app/main.c", "apps/kit/app_kit.c", "sim/sim_main.c", "app/menu_ui.c"):
            ok(not re.search(r"\btx_guard_set_bcl\(", s), "%s sets Busy Lockout (the settings and its menu row only)" % rel)
    for rel in ("app/main.c", "apps/kit/app_kit.c", "sim/sim_main.c"):
        ok("tx_guard_set_bcl(tx_guard_bcl_of(s.bcl_on));" in strip_comments((root / rel).read_text(encoding="utf-8")),
           "%s: Busy Lockout read from the settings at start, OFF unless saved ON" % rel)
    ok("xfc_poll();" in body(radio, "radio_poll"), "radio_poll(): XFC followed while receiving")
    kx = body(rui2, "key_xfc")
    ok("radio_want_xfc = xfc_held" in kx and not re.search(r"radio_tx_ask|radio_want_tx|no_transmit|tx_guard", kx),
       "radio_ui.c key_xfc(): only the XFC request (receive only), no longer refused as a transmit key")
    for p, s in files.items():
        rel = p.relative_to(root).as_posix()
        if rel not in ("drivers/radio.c", "app/radio_ui.c") and "sim" not in p.parts:
            ok(not re.search(r"\bradio_want_xfc\b", s), "%s sets XFC (the screen's key only)" % rel)

    # -- Transmit OFF in the transmit code itself
    chain = tx_poll[tx_poll.find("if (want >= 0)"):]
    first_if = re.search(r"if\s*\(([^{]*)\)\s*\{", chain[chain.find("{") + 1:])
    ok(first_if is not None and "!tx_guard_enabled()" in first_if.group(1),
       "tx_poll(): Transmit OFF is the first check before keying")
    ok(re.search(r"if\s*\(\s*!tx_guard_enabled\(\)\s*&&\s*!tx_cut\s*\)\s*\{[^}]*tx_cut\s*=\s*1", tx_poll) is not None,
       "tx_poll(): Transmit turned OFF cuts a transmission")
    bias = tx_on.find("tx_bias_of(")
    ok(bias > 0 and "!tx_guard_enabled()" in tx_on[:bias], "tx_on(): Transmit OFF checked before the PA's bias")
    # the questions every key-up is asked, for every source, are key_why's:
    # tx_guard_may_key asks it first and only adds refusals (an automatic
    # source's own); the screen's TX mark asks the same for the hand mic
    may_key = body(guard, "key_why")
    mky = body(guard, "tx_guard_may_key")
    ok(re.match(r"\{?\s*int state, why = key_why\(src, hz, mode, digital, cp\.id, &state\);\s*"
                r"if \(state && TXG_SRC_AUTOMATIC\(src\)\) \{\s*int own = sweep_src\(src\) \? sweep_check\(src\)\s*"
                r": src == TXG_SRC_TUNE && !tn\.open \? TXG_LOCKED : auto_check\(src, hz, mode\);\s*"
                r"if \(own != TXG_OK\)\s*why = own;\s*\}\s*if \(why != TXG_OK\) \{", mky.strip()) is not None
       and re.findall(r"\bwhy = [^;]*;", mky) == ["why = key_why(src, hz, mode, digital, cp.id, &state);", "why = own;"]
       and mky.count("return") == 1 and "return why;" in mky,
       "tx_guard_may_key(): key_why's answer, and an automatic source's own refusal; nothing turns a no into a yes")
    ok(not re.search(r"note_set|refused|take_touch|auto_|sweep_|\b(?:au|st|sw|cp)\.\w+(?:\[\w+\])?\s*(?:=(?!=)|\+\+|--|[-+|&]=)", may_key)
       and re.findall(r"\*state = [^;]*;", may_key) == ["*state = why == TXG_OK;"]
       and 0 <= may_key.find("held_since_start(") < may_key.find("*state =") < may_key.find("tx_guard_freq_src("),
       "key_why(): looks, changes nothing; the state first, then the place")
    ok(re.fullmatch(r"\{?\s*int state;\s*return key_why\(TXG_SRC_MIC, hz, mode, digital, id, &state\);\s*\}?", body(guard, "tx_guard_ptt_why").strip())
       is not None and len(re.findall(r"\bkey_why\(", guard)) == 3, "tx_guard_ptt_why(): the hand mic's key_why, nothing else")
    # the US plan's segments by emission (tx_guard_seg_why, #266): key_why
    # asks it only of a key-up the band plan and the class already allow, so
    # it can only refuse; it looks and changes nothing; only a test can put
    # it to sleep; gen_tx's pre-checks ask it the same way
    seg = body(guard, "tx_guard_seg_why")
    ok(re.search(r"why = tx_guard_freq_src\(src, hz, mode, digital\);\s*if \(why == TXG_OK\)\s*"
                 r"why = tx_guard_seg_why\(src, hz, mode, digital\);", may_key) is not None
       and len(re.findall(r"\btx_guard_seg_why\(", guard)) == 3,
       "key_why(): the US plan's segments asked only of a key-up the band plan and the class allow")
    # ... and of the transmission on the air (#283), by tx_poll alone, for
    # the source that keyed; "not known" is held from the grant, so MOD
    # Input put back at MIC meanwhile does not cut the PC's sound
    squash = lambda s: re.sub(r"\s+", " ", s).strip("{} ")
    ok(squash(body(guard, "tx_guard_keyed_seg"))
       == "if (!st.keyed || au.keyed_any) return TXG_OK; return tx_guard_seg_why(au.keyed_src, hz, mode, digital);"
       and squash(body(guard, "grant")) == "au.granted = src; au.any = seg_sends(src, mode, digital) == E_ANY;"
       and len(re.findall(r"\bgrant\(", guard)) == 2 and "grant(src, mode, digital);" in mky
       and len(re.findall(r"\bau\.keyed_any = (?!=)", guard)) == 2
       and re.search(r"au\.keyed_src = au\.granted;\s*au\.keyed_any = au\.any;", body(guard, "tx_guard_keyed")) is not None,
       "tx_guard_keyed_seg(): the source and the \"not known\" of the key-up that was granted")
    ok(sorted(p.relative_to(root).as_posix() for p, s in files.items() if re.search(r"\btx_guard_keyed_seg\(", s))
       == ["drivers/radio.c", "drivers/tx_guard.c"], "tx_guard_keyed_seg(): asked by tx_poll only")
    ok(sorted(set(re.findall(r"\breturn ([^;]*);", seg)))
       == ["TXG_OK", "cw ? TXG_SEG_CW : (k & (E_IMAGE | E_DATA)) == E_IMAGE ? TXG_SEG_IMAGE : k & E_VOICE ? TXG_SEG_VOICE : TXG_SEG_DATA",
           "k & E_CW || (!(k & E_IMAGE) && src != TXG_SRC_RTTY) ? TXG_OK : TXG_60M_MODE"]
       and 0 <= seg.find("if (m60_rules(hz))") < seg.find("region != TXG_REGION_US")
       and 0 <= seg.find("region != TXG_REGION_US") < seg.find("tx_guard_emission(")
       and not re.search(r"note_set|refused|take_touch|auto_|sweep_|\+\+|--|\b[a-z_]+(?:\.\w+)*\s*(?:=(?!=)|[-+&]=)", re.sub(
           r"\b(?:unsigned k|elo|ehi|met)\s*=(?!=)|int met = 0, cw = 0|\bcw \|=|\bi = 0|\bi\+\+", "", seg)),
       "tx_guard_seg_why(): the US plan, and 60 m in Canada's; TXG_OK or one of its five refusals; looks, changes nothing")
    seg_users = sorted(p.relative_to(root).as_posix() for p in list(root.rglob("*.[ch]")) + list(root.rglob("*.mk"))
                       + [root / "Makefile"] if p.is_file() and "TX_GUARD_SEG_TEST" in p.read_text(errors="replace"))
    ok(re.search(r"#ifdef TX_GUARD_SEG_TEST\s*static int seg_asleep;\s*#else\s*#define seg_asleep 0\s*#endif", guard) is not None
       and seg_users == ["drivers/tx_guard.c", "tests/test_tx_seg.c"] and not re.search(r"\bseg_asleep\s*=(?!=)", guard),
       "tx_guard.c: the segments' rule asleep only in its own test (TX_GUARD_SEG_TEST): %s" % seg_users)
    seg_gt = strip_comments((root / "app/gen_tx.c").read_text())
    ok(len(re.findall(r"why = tx_guard_freq_src\(m->src, hz, mode, m->carrier == GEN_TX_FREQ\);\s*if \(why == TXG_OK\)\s*"
                      r"why = tx_guard_seg_why\(m->src, hz, mode, m->carrier == GEN_TX_FREQ\);\s*"
                      r"if \(why != TXG_OK\)\s*return why;", seg_gt)) == 2
       and len(re.findall(r"\btx_guard_seg_why\(", seg_gt)) == 2,
       "gen_tx_check(), gen_tx_start(): the segments asked for the mode's own source, after the band plan, a refusal returned")
    # SPLIT, dTX and DUP (#284): both checks turn the dial into where the
    # key-up would transmit, by radio.c's own radio_tx_freq(), before the
    # band plan is asked; they read only, and tx_poll judges again
    go = body(seg_gt, "goes_out")
    ok(len(re.findall(r"return TXG_NO_MODE;\s*why = goes_out\(m->src, &hz, &mode\);\s*if \(why != TXG_OK\)\s*return why;\s*"
                      r"why = tx_guard_freq_src\(", seg_gt)) == 2 and len(re.findall(r"\bgoes_out\(", seg_gt)) == 3,
       "gen_tx_check(), gen_tx_start(): the band plan asked about the transmit frequency, not the dial")
    ok(re.search(r"if \(radio_tx_freq\(src, &tx, &dup\) != TXF_OK\)\s*return TXG_TX_FREQ;\s*"
                 r"if \(dup\.dir != DUP_SIMPLEX && \(!dup\.ok \|\| radio_band_of\(tx\) != radio\.band\)\)\s*return TXG_OUT_OF_BAND;\s*"
                 r"\*mode = txfreq_tx_mode\(\*mode, \*hz, tx\);\s*\*hz = tx;\s*return TXG_OK;", go) is not None,
       "goes_out(): radio_tx_freq(), tx_poll's refusals of the frequency, the mode sent in")
    # the test of it plays radio_tx_freq(): word for word radio.c's (no RIT there)
    squeeze = lambda s: re.sub(r"\s+", " ", s)
    ok(squeeze(body(radio, "radio_tx_freq")).replace("radio_rx_hz(radio.hz)", "radio.hz")
       == squeeze(body(strip_comments((root / "tests/test_gen_tx_split.c").read_text()), "radio_tx_freq")),
       "tests/test_gen_tx_split.c: its radio_tx_freq() is radio.c's")
    seg_askers = sorted(p.relative_to(root).as_posix() for p, s in files.items() if re.search(r"\btx_guard_seg_why\(", s))
    ok(seg_askers == ["app/gen_tx.c", "drivers/tx_guard.c"], "tx_guard_seg_why(): asked by key_why and gen_tx only: %s" % seg_askers)
    # the licence class by what the source sends (#281). tx_guard_freq is
    # tx_guard_freq_src with no source, so nothing that asks without one
    # changed; data_by_sound names the sources whose DATA goes out as sound
    # on the voice path (GEN_TX_AUDIO), and those alone: one missing here is
    # refused where a Technician may send data, one too many lets through
    # what the class check took for voice
    ok(re.fullmatch(r"\{?\s*return tx_guard_freq_src\(-1, hz, mode, digital\);\s*\}?", body(guard, "tx_guard_freq").strip()) is not None,
       "tx_guard_freq(): tx_guard_freq_src() with no source, nothing else")
    dbs = body(guard, "data_by_sound")
    ok(re.fullmatch(r"\{?\s*unsigned k;\s*if \(digital \|\| dsb \|\| \(mode != RADIO_LSB && mode != RADIO_USB\)\)\s*return 0;\s*"
                    r"if \((?:src != TXG_SRC_\w+(?: && )?)+\)\s*return 0;\s*k = seg_sends\(src, mode, digital\);\s*"
                    r"return k & E_DATA && !\(k & E_VOICE\);\s*\}?", dbs.strip()) is not None
       and len(re.findall(r"\bdata_by_sound\(", guard)) == 3 and "data_by_sound(" in body(guard, "class_ok"),
       "data_by_sound(): SSB, named sources, and the table says data; asked by class_ok() alone")
    by_sound = {s for f in files.values() for m in re.findall(r"struct gen_tx_mode \w+ = \{(.*?)\n\};", f, flags=re.S)
                if ".carrier = GEN_TX_AUDIO" in m for s in re.findall(r"\.src\s*=\s*(TXG_SRC_\w+)", m)}
    sends = dict(re.findall(r"\[(TXG_SRC_\w+)\] = ([^,]*),", guard[guard.find("src_sends[TXG_SRC_N] = {"):guard.find("mod_in_ptt_src")]))
    named = re.findall(r"src != (TXG_SRC_\w+)", dbs)
    ok(len(by_sound) >= 5 and sorted(named) == sorted(s for s in by_sound if "E_DATA" in sends.get(s, "")),
       "data_by_sound(): the GEN_TX_AUDIO sources that send data: %s, %s" % (sorted(named), sorted(by_sound)))
    ok(re.search(r"int why\s*=\s*!tx_enabled\s*\?\s*TXG_TX_OFF", may_key) is not None,
       "tx_guard_may_key(): Transmit OFF before every other check, for every source")
    ok(re.search(r"tx_enabled\s*=\s*0\s*;", body(guard, "tx_guard_init")) is not None,
       "tx_guard_init(): Transmit OFF")
    ok(re.search(r"static volatile int tx_enabled\s*;", guard) is not None, "tx_guard.c: OFF at power-on (0)")
    ok(re.search(r"static volatile int max_pct\s*=\s*TX_GUARD_MAX_POWER_DEFAULT\s*;", guard) is not None,
       "tx_guard.c: Max TX Power's default (TX_GUARD_MAX_POWER_DEFAULT) at power-on")

    # -- the drive DAC only from the ceiling
    drive_writes = re.findall(r"rf_dac\(RF_DAC1,\s*0,\s*([^)]*)\)", radio)
    ok(len(drive_writes) >= 1, "radio.c writes the drive DAC")
    for v in drive_writes:
        ok(v.strip() in ("radio_tx.drive", "d", "0"), "radio.c: the drive DAC written from %s" % v.strip())
    ok("tx_guard_drive_target(" in body(radio, "tx_drive_of"), "tx_drive_of() goes through tx_guard_drive_target()")
    ok(re.search(r"radio_tx\.drive\s*=\s*min\s*<\s*to\s*\?\s*min\s*:\s*to", tx_on) is not None,
       "tx_on(): the first drive is the lower of MIN and tx_drive_of()")
    ok(re.search(r"tx_guard_swr_fast_at\(gamma_of\(radio\.band, f, r\), f, tx_guard_refl_full\(r\)\)", body(radio, "radio_tx_swr_fast")) is not None,
       "the interrupt gives tx_guard_swr_fast_at the measured |G| and whether REFL is full")
    ok(re.search(r"int radio_tx_gamma\(int band, int forl, int refl\)\s*\{\s*return tx_guard_gamma_refl\(gamma_of\(band, forl, refl\), refl\);", radio) is not None,
       "every SWR goes through tx_guard_gamma_refl (a REFL at its end is over 5:1)")
    ok(re.search(r"tx_guard_slew\(radio_tx\.drive,\s*tx_drive_of\(", tx_poll) is not None,
       "tx_poll(): the drive steps toward tx_drive_of()")
    target = body(guard, "tx_guard_drive_target")
    now = body(guard, "tx_guard_ceiling_now")
    ok("tx_guard_ceiling_now()" in target and "tx_guard_ceiling()" in body(guard, "tx_guard_power"),
       "tx_guard: the drive held at tx_guard_ceiling_now(), RF POWER at tx_guard_ceiling()")
    ok(re.search(r"int m = tx_guard_ceiling\(\), h = tx_guard_hotspot_power_of\(hotspot_pct\);\s*"
                 r"int c = m630_cap\(\);\s*"
                 r"if \(m630_keyed && m > c\)\s*m = c;\s*(?:/\*.*?\*/)?\s*"
                 r"if \(tx_guard_tune_keyed\(\) && m > tn\.pct\)\s*m = tn\.pct;\s*(?:/\*.*?\*/)?\s*"
                 r"return tx_guard_keyed_src\(\) == TXG_SRC_HOTSPOT && m > h \? h : m;", now) is not None,
       "tx_guard_ceiling_now() is tx_guard_ceiling(), lower only, for the hotspot, 630 m and a tuner's carrier")
    ok(re.search(r"tx_guard_keyed\(1\);[^;]*LOGI\(\"TX on: [^;]*tx_drive_of\(", tx_poll) is not None,
       "tx_poll(): the drive logged is the one of who keyed")
    ok(re.search(r"if \(!transmitting \|\| keyup != tx_guard_keyups\(\) \|\|[^{]*\{\s*keyup = tx_guard_keyups\(\);",
                 (root / "app" / "voc_cmd.c").read_text(encoding="utf-8")) is not None,
       "voc_cmd.c: a new key-up starts the modulator and chooses its voice again")
    ok(re.search(r"tx_guard_keyed\(1\);.*?\btx_on\(\);", tx_poll, re.S) is not None,
       "tx_poll(): the guard knows who keys before tx_on() sets the first drive")
    for p, s in files.items():
        if p.name in ("radio.c", "dsp_cmd.c") or "sim" in p.parts:
            continue
        ok(not re.search(r"\brf_dac\(|\brf_frame\(", s), "%s writes the RF DACs or frames" % p.relative_to(root))

    # -- asking for transmit: radio_tx_ask, or a bare write that stops
    for p, s in files.items():
        if p.name == "radio.c" or "sim" in p.parts:
            continue
        for v in re.findall(r"\bradio_want_tx\s*=\s*([^;]*);", s):
            ok(v.strip() == "0", "%s: radio_want_tx = %s (only radio_tx_ask may ask)" % (p.relative_to(root), v.strip()))
    ask = body(radio, "radio_tx_ask")
    ok("radio_want_tx = seconds" in ask and "want_src = src" in ask, "radio_tx_ask() only records the request")
    ok(re.search(r"if \(!by_ptt && (?:!by_key && )?(?:!by_vox && )?want > tx_guard_ask_max\(asked_src\)\)\s*want = tx_guard_ask_max\(asked_src\);",
                 tx_poll) is not None and not re.search(r"want > 30", tx_poll),
       "tx_poll(): a request held to tx_guard_ask_max() of its source (30 s; WSPR its own)")
    take = body(radio, "take_ask")
    ok(take != "" and "take_ask(&asked_src)" in tx_poll, "the request is taken in tx_poll()")

    # -- the console
    debug = strip_comments((root / "remote/debug.c").read_text())
    dsp = strip_comments((root / "remote/dsp_cmd.c").read_text())
    ok("tx_guard_raw_ok(remote_local())" in body(debug, "cmd_mw"), "mw asks tx_guard_raw_ok")
    ok("tx_guard_raw_why(remote_local())" in body(debug, "cmd_mw") and "tx_guard_raw_why(remote_local())" in body(dsp, "raw_hw_ok"),
       "a raw word refused: the reason is tx_guard's")
    mw = body(debug, "cmd_mw")
    ok(mw.find("tx_guard_raw_ok") < mw.find("REG8("), "mw asks before it writes")
    go = body(debug, "cmd_go")
    ok(go.find("remote_local()") >= 0 and go.find("remote_local()") < go.find("cache_code_written"), "go: USB only")
    ok("tx_guard_raw_ok(remote_local())" in body(dsp, "raw_hw_ok"), "raw_hw_ok asks tx_guard_raw_ok")
    # -- "fpga try" and "fpga stock" reconfigure the FPGA: never while keyed
    # (radio_poll ignores radio_hold while radio_tx.on; review 2026-12-19)
    fp = body(dsp, "cmd_fpga")
    for what, call in (("try", "fpga_test_config("), ("stock", "fpga_test_stock(")):
        at = fp.find(call)
        chk = fp.rfind("if (radio_tx.on)", 0, at)
        hold = fp.rfind("radio_hold = 1;", 0, chk)
        ok(at > 0 and chk > 0 and hold >= 0, "fpga %s: held, then refused while radio_tx.on, before %s" % (what, call))
    for start, what in ((r'same_text\(c, "w"\) && argc > 1\)', "dsp w"),
                        (r'same_text\(c, "dac"\) && argc == 4\)', "dsp dac"),
                        (r'same_text\(c, "f40"\)', "dsp f40/f24"),
                        (r'same_text\(argv\[0\], "subcmd"\)\)', "tx subcmd"),
                        (r'argc == 3 && same_text\(argv\[0\], "sub"\)\)', "tx sub")):
        b = branch(dsp, start)
        ok(b != "" and "raw_hw_ok(" in b, "%s asks raw_hw_ok" % what)
        if b:
            raw = re.search(r"\b(rf_dac|rf_frame|dsp_word|radio_sub_cmd\s*=|radio_sub_val\s*=)", b)
            ok(raw is None or b.find("raw_hw_ok(") < raw.start(), "%s asks before it writes" % what)
    ok(re.search(r'"on",\s*"unlock"', guard) is not None, "tx_guard_console_ok: \"on\" (tx on) USB only")
    ok("tx_guard_console_ok(argv[0], remote_local())" in body(dsp, "cmd_tx"), "cmd_tx asks tx_guard_console_ok")

    # -- the menu rows only set the value
    menu = strip_comments((root / "app/menu_ui.c").read_text())
    fo = body(menu, "func_open")
    for case in ("F_TRANSMIT", "F_TX_MAX", "F_TX_BATT"):
        m = re.search(r"case " + case + r":(.*?)break;", fo, flags=re.S)
        text = m.group(1) if m else ""
        ok(m is not None, "menu: %s chosen does something" % case)
        ok(not re.search(r"radio_tx_ask|radio_want_tx|tx_guard_may_key|rf_dac|tx_on", text),
           "menu: %s only sets the value" % case)
    ok("tx_enable_load(&s)" in strip_comments((root / "app/main.c").read_text()),
       "main.c: the saved Transmit and Max TX Power go to tx_guard at start")

    # -- MENU > FIELD > POTA is receive and logging only: a touch on a
    # spot tunes by radio_request() and nothing in its files keys (phase 1;
    # docs/POTA_SOTA.md). Its files must be there, so the check cannot pass
    # by their being gone.
    pota = sorted(p for p in files if p.relative_to(root).as_posix().startswith("app/pota"))
    ok(len(pota) >= 5, "POTA's files found (app/pota*.c)")
    for p in pota:
        ok(not re.search(r"radio_tx_ask|radio_want_tx|tx_guard_may_key|tx_guard_keyed|tx_guard_ptt|"
                         r"radio_tx_audio|rf_dac|tx_on\b|ptt", files[p]),
           "%s: no transmit path (receive and logging only)" % p.relative_to(root))
    tune = body(files.get(root / "app/pota_tune.c", ""), "pota_tune_to")
    ok("radio_request(hz, mode)" in tune, "pota_tune_to(): tunes by radio_request() only")
    # the activator library (shackbox_pota.h: the log, the count, the dupe
    # check, the park file) is called from pota_card.c alone, which names
    # no tx_guard call, no tuning, no setting and no network; the page's
    # park-to-park entry and park names only fill the log
    pc = strip_comments(files.get(root / "app/pota_card.c", ""))
    ok(re.search(r"\bsbx_pota_log\(", pc) is not None and re.search(r"\bsbx_pota_park_find\(", pc) is not None,
       "pota_card.c: the activator library logs and finds parks")
    ok(not re.search(r"\btx_guard\w*|radio_request|radio_want_\w+|\bsettings_set\(|\bwifi_\w+|\bhttp_\w+|"
                     r"\bnet_\w+|\bsock\w*\(", pc),
       "pota_card.c: no transmit, tuning, setting or network call")
    for p, s_ in files.items():
        rel = p.relative_to(root).as_posix()
        if rel != "app/pota_card.c" and "sim" not in p.parts:
            ok(not re.search(r"\bsbx_pota_", s_), "%s calls the POTA library (pota_card.c only)" % rel)
    pu = strip_comments(files.get(root / "app/pota_ui.c", ""))
    ok(len(re.findall(r"\bradio_request\(|\bpota_tune_to\(", pu)) == 1,
       "pota_ui.c: tunes only on a spot's touch (pota_tune_to, once)")
    ok(not re.search(r"\btx_guard\w*|radio_tx_\w+", body(pu, "their_done") + body(pu, "draw_parks")),
       "pota_ui.c: park to park and the park names name no transmit path")
    # -- receive-only pages: MENU > FIELD > FOX (the hound's side) names
    # no transmit entry point at all: no identifier with "tx" or "ptt" in
    # it (radio_tx_ask, radio_want_tx, tx_guard_*, play_tx_*, ft8_tx_*,
    # the PTT), and no T/R line or RF DAC
    for name in ("apps/pocsag/pocsag_msg.c", "apps/pocsag/pocsag_rx.c", "apps/pocsag/pocsag_ui.c",
                 "apps/pocsag/pocsag_msg.h", "apps/pocsag/pocsag_rx.h", "apps/pocsag/pocsag_ui.h", "apps/ais/ais_msg.c", "apps/ais/ais_rx.c",
                 "apps/ais/ais_ui.c", "apps/ais/ais_msg.h", "apps/ais/ais_rx.h", "apps/ais/ais_ui.h", "apps/dpmr/dpmr_rx.c",
                 "apps/dpmr/dpmr_ui.c", "apps/dpmr/dpmr_rx.h", "apps/dpmr/dpmr_ui.h", "app/track_log.c", "app/track_card.c",
                 "app/track_log.h", "app/track_card.h", "app/rptdir.c", "app/rptdir.h", "app/rptdir_file.c",
                 "app/rptdir_file.h", "app/rptdir_ui.c", "app/rptdir_ui.h", "app/rptlist.c", "app/rptlist.h",
                 "app/preset.c", "app/preset.h", "app/preset_ui.c", "app/preset_ui.h", "app/cfg_file.c",
                 "app/cfg_file.h",
                 "apps/weather/wx.c", "apps/weather/wx.h", "apps/weather/wx_ui.c", "apps/weather/wx_ui.h",
                 "app/lookup_view.c", "app/lookup_view.h", "app/stn_look.c", "app/stn_look.h", "app/stn_card.c",
                 "app/stn_card.h", "app/stn_cp.c", "app/stn_text.c", "app/stn_text.h", "app/stn_ui.c", "app/stn_ui.h", "app/stn_touch.c",
                 "app/stn_touch.h", "app/stn_heard.c", "app/stn_heard.h", "app/stn_offer.c", "app/stn_offer.h",
                 "apps/kit/kit_station.c", "apps/kit/kit_station.h",
                 "app/fd_net.c", "app/fd_net.h", "app/fd_ui.c", "app/fd_ui.h", "wifi/udp_bcast.c",
                 "wifi/udp_bcast.h",
                 "apps/rxkit/rx_feed.c",
                 "apps/rxkit/rx_feed.h",
                 "apps/rxkit/rx_ui.c",
                 "apps/rxkit/rx_ui.h",
                 "apps/cwskim/skim_run.c",
                 "apps/cwskim/skim_run.h",
                 "apps/cwskim/cwskim_app.c",
                 "apps/wefax/wefax_run.c",
                 "apps/wefax/wefax_run.h",
                 "apps/wefax/wefax_app.c",
                 "apps/weak/weak_run.c",
                 "apps/weak/weak_run.h",
                 "apps/weak/weak_kit.c",
                 "apps/rxkit/rx_clock.c",
                 "apps/rxkit/rx_clock.h",
                 "lib/launch.c", "app/app_cmd.c", "app/app_cmd.h", "apps/kit/kit_launch.c"):
        p = root / name
        ok(p.exists(), "%s is there" % name)
        if not p.exists():
            continue
        s = strip_comments(p.read_text(errors="replace"))
        s = re.sub(r'"(?:[^"\\\n]|\\.)*"', '""', s)        # not the texts it shows
        bad = sorted({n for n in re.findall(r"\b[A-Za-z_]\w*\b", s) if re.search(r"tx|ptt", n, flags=re.I)})
        ok(not bad, "%s (receive only) names transmit: %s" % (name, ", ".join(bad)))
        ok(not re.search(r"\b(rf_dac|rf_frame|pin_set|tx_on)\s*\(", s), "%s keys or drives the transmitter" % name)
    # the code plug channel in the launch block: its bytes and nothing else.
    # It can only refuse a key-up in the app (cp_kit.c, below)
    lcp = strip_comments((root / "lib/launch_cp.c").read_text())
    ok(re.findall(r'#\s*include\s*"([^"]+)"', lcp) == ["launch.h"]
       and set(re.findall(r"\b([A-Za-z_]\w*)\s*\(", lcp)) <= {"put32", "get32", "launch_cp_put", "launch_cp_get", "if"},
       "launch_cp.c: packs and unpacks the channel, calls nothing")

    # -- the online update (app/update*, app/upd_*): it never keys, never
    # turns Transmit on and never sets the band plan or the power; it only
    # reads whether the radio is keyed or Transmit is ON, to refuse
    for name in ("app/update.c", "app/update_cmd.c", "app/upd_sweep.c", "app/upd_net.c", "app/upd_run.c",
                 "app/upd_view.c", "app/upd_ui.c"):
        p = root / name
        ok(p.exists(), "%s is there" % name)
        if not p.exists():
            continue
        s = strip_comments(p.read_text(errors="replace"))
        s = re.sub(r'"(?:[^"\\\n]|\\.)*"', '""', s)        # not the texts it shows
        ok(not re.search(r"\b(rf_dac|rf_frame|pin_set|tx_guard_set\w*|tx_enable\w*|radio_set_power\w*|"
                         r"\w*_key_down|\w*ptt\w*)\s*\(", s, flags=re.I),
           "%s (online update) keys, drives or enables the transmitter" % name)
        ok(not re.search(r"\b(radio_tx|tx_guard_enabled)\b[^;]*[^=!<>]=[^=]", s),
           "%s (online update) only reads the transmit state" % name)

    # -- the first-run setup wizard (app/setup_wiz.*, app/setup_ui.*): it
    # never keys, never turns Transmit on, never touches Max TX Power or RF
    # POWER, and never widens the band plan. The only transmit names it may
    # use are the band plan's read-outs and the screen's narrowing (the same
    # as SET > Function > TX Band Plan's); tx_guard_set_region only in
    # setup_wiz.c and only with @local 0 (the screen's: narrowing only, as
    # tx_guard decides); no power, keying or Transmit-switch name at all
    setup_ok = re.compile(r"tx_guard_(region|region_may|region_saved|region_name|radio_jp|radio_plan|"
                          r"set_region|plan_within)|tx_region|TXG_REGION_\w+|STR_MENU_TX_BAND_PLAN_NOT")
    for name in ("app/setup_wiz.c", "app/setup_wiz.h", "app/setup_ui.c", "app/setup_ui.h"):
        p = root / name
        ok(p.exists(), "%s is there" % name)
        if not p.exists():
            continue
        s = strip_comments(p.read_text(errors="replace"))
        s = re.sub(r'"(?:[^"\\\n]|\\.)*"', '""', s)        # not the texts it shows
        bad = sorted({n for n in re.findall(r"\b[A-Za-z_]\w*\b", s)
                      if re.search(r"tx|ptt", n, flags=re.I) and not setup_ok.fullmatch(n)})
        ok(not bad, "%s (setup wizard) names transmit: %s" % (name, ", ".join(bad)))
        ok(not re.search(r"\b\w*(power|pct)\w*\b", s, flags=re.I), "%s (setup wizard) names the power" % name)
        ok(not re.search(r"\b(rf_dac|rf_frame|pin_set|tx_on)\s*\(", s), "%s keys or drives the transmitter" % name)
        sets = re.findall(r"\btx_guard_set_region\s*\(([^()]*)\)", s)
        if name == "app/setup_wiz.c":
            ok(len(sets) == 1, "setup_wiz.c: one tx_guard_set_region call (the NARROWER key)")
        else:
            ok(not sets and "tx_guard_set_region" not in s, "%s: no tx_guard_set_region (setup_wiz.c only)" % name)
        for a in sets:
            ok(re.fullmatch(r"\s*\w+\s*,\s*0\s*", a) is not None,
               "%s: tx_guard_set_region(%s) is the screen's (@local 0: never wider)" % (name, a.strip()))

    # -- Network Terminal mode (docs/NET_TERMINAL.md): while it has the
    # PTT, a PTT edge goes to the network and never keys. tx_poll() asks
    # ptt_route() before the PTT's key-up and drops an edge Terminal took;
    # Terminal's own files (app/nt*) name no keying entry point (they may
    # read radio_tx.on and turn the DSP's microphone probe on and off)
    i_route = tx_poll.find("ptt_route(")
    i_key = tx_poll.find("if ((ptt == 1 || rpt_key) && want < 0")
    ok(0 <= i_route < i_key, "tx_poll(): ptt_route() before the PTT's key-up")

    ok(re.search(r"==\s*PTTR_NET\)\s*\{[^}]*\bptt\s*=\s*-1\s*;", tx_poll) is not None,
       "tx_poll(): an edge Terminal took is dropped (ptt = -1)")
    nt_files = sorted((root / "app").glob("nt*.[ch]"))
    ok({"nt_core.c", "nt_tx.c", "nt_mic.c", "nt_enc.c", "nt.c"} <= {q.name for q in nt_files},
       "Terminal's files are there")
    for q in nt_files:
        s = strip_comments(q.read_text(errors="replace"))
        s = re.sub(r'"(?:[^"\\\n]|\\.)*"', '""', s)
        ok(not re.search(r"\b(radio_tx_ask|radio_want_tx|tx_guard_may_key|tx_guard_keyed|tx_on|play_tx_put|"
                         r"play_audio_put|radio_tx_hold|radio_tx_end|radio_tx_digital|radio_tx_audio_\w+|gen_tx_\w+|"
                         r"rf_dac|pin_set|dv_send_\w+)\b", s),
           "%s (Network Terminal) names a transmit entry point" % q.relative_to(root))

    # -- the repeater directory (app/rptdir_*) tunes to a repeater's
    # output by radio_request() only, never radio_want_hz/mode, and sets
    # its shift and tone (#263) as MEMORY's tune_to() does: refused while
    # transmitting, off a code plug channel first, by mem_extra_apply()
    # alone: checked above that it names nothing that transmits
    rd = strip_comments((root / "app/rptdir_ui.c").read_text(errors="replace"))
    ok("radio_request(hz, mode)" in rd, "rptdir_ui.c: tunes by radio_request()")
    at = [body(rd, "listen").find(w) for w in ("if (mem_extra_busy())", "cp_tune_leave(", "radio_request(", "mem_extra_apply(")]
    ok(-1 not in at and at == sorted(at), "rptdir_ui.c listen(): the shift refused while transmitting, then off a "
       "code plug channel, tuned, and the shift and tone last (%s)" % at)
    ok(len(re.findall(r"\bmem_extra_apply\(", rd)) == 1, "rptdir_ui.c: a shift is set in listen() only")
    ok(not re.search(r"\b(duplex_|txfreq_|settings_(put|update|set)|radio_tone)\w*\s*[(.=]", rd),
       "rptdir_ui.c: no shift, tone or setting but by mem_extra_apply()")
    for name in ("app/rptdir.c", "app/rptdir_file.c", "app/rptdir_ui.c", "app/rptlist.c"):
        s2 = strip_comments((root / name).read_text(errors="replace"))
        ok(not re.search(r"\bradio_want_(hz|mode)\s*=", s2), "%s tunes behind radio_request()" % name)
        ok(not re.search(r"\bradio_(set|send|civ)\w*\s*\(", s2), "%s drives the radio directly" % name)
    # -- the one-tap presets (app/preset*): a preset tunes by radio_request()
    # and the FILTER's radio_want_filter only, and changes no setting: the
    # transmit switch, the power cap and RF POWER are out of its reach (and
    # it names nothing that transmits: checked above)
    pu = strip_comments((root / "app/preset_ui.c").read_text(errors="replace"))
    ok("radio_request" in pu and "radio_want_filter = f" in pu, "preset_ui.c: tunes by radio_request() and the filter")
    for name in ("app/preset.c", "app/preset_ui.c"):
        s2 = strip_comments((root / name).read_text(errors="replace"))
        ok(not re.search(r"\bradio_want_(hz|mode|rf_gain|volume)\s*=", s2), "%s tunes behind radio_request()" % name)
        ok(not re.search(r"\bradio_(set|send|civ)\w*\s*\(", s2), "%s drives the radio directly" % name)
        ok(not re.search(r"\bsettings_(put|store|set|save)\w*\s*\(|\b\w*(power|transmit)\w*\s*=", s2, flags=re.I),
           "%s writes a setting, the power or the transmit switch" % name)

    # -- MENU > MAPS > WEATHER (apps/weather/wx*): no network call of its own (the
    # fetch is apps/weather/wx_fetch.c, over tcp_stream), no answer fed to the
    # library here, and no card write but its own cache record: since #103
    # (2026-12-23) wx_ui.c hands WEATHER.BIN to cfg_file_write, that file
    # only; wx.c writes nothing
    for name in ("apps/weather/wx.c", "apps/weather/wx_ui.c"):
        s2 = strip_comments((root / name).read_text(errors="replace"))
        ok(not re.search(r"\b(http_\w+|netcon_\w+|sl_\w+|socket|connect|web_\w+|wifi_(send|connect|join)\w*"
                         r"|sbx_wx_done|fat_write\w*)\s*\(", s2),
           "%s fetches nothing and writes no card file directly" % name)
    s2 = strip_comments((root / "apps/weather/wx.c").read_text(errors="replace"))
    ok(not re.search(r"\b(sbx_wx_cache_save|cfg_file_write)\w*\s*\(", s2), "apps/weather/wx.c writes nothing")
    s2 = strip_comments((root / "apps/weather/wx_ui.c").read_text(errors="replace"))
    writes = re.findall(r"\bcfg_file_write\s*\(\s*(\w+)", s2)
    ok(writes == ["SDF_WEATHER"], "apps/weather/wx_ui.c writes WEATHER.BIN only (%s)" % writes)
    # -- the station page and its look-up (app/stn_*, app/lookup_view.c,
    # docs/LOOKUPS.md): the card only. No network call, no login or lookup
    # request built, no credential, nothing written to the card, no setting,
    # never tunes (and names nothing that transmits: checked above). On the
    # FT8 page a row held opens it, and that row's release answers nothing:
    # on_row() returns on f.held before reply(), pick_row() (the held
    # row's) marks it held first and only says who sent it, and
    # stn_touch.c, which calls it, opens the station page and no more
    for name in ("app/lookup_view.c", "app/stn_look.c", "app/stn_card.c", "app/stn_cp.c", "app/stn_text.c", "app/stn_ui.c",
                 "app/stn_touch.c", "app/stn_heard.c", "app/stn_offer.c", "app/stn_guard.c"):
        s2 = strip_comments((root / name).read_text(errors="replace"))
        ok(not re.search(r"\b(http_\w+|netcon_\w+|sl_\w+|socket|connect|web_\w+|wifi_\w+|tcp_\w+|udp_\w+"
                         r"|sbx_lookup_(login_path|call_path|wx_path|id_path|redact|parse_\w+|csv_\w+|work_\w+"
                         r"|reset_in|configure_in|heard_\w+|check_in|sent_in|done_in|cache_pack|cache_slot)"
                         r"|fat_write\w*|fat_append\w*|cfg_file_write\w*|settings_(set|put|store|save)\w*"
                         r"|radio_request|radio_want_\w+)\s*\(", s2),
           "%s fetches, logs in, writes, tunes or sets nothing" % name)
        ok(not re.search(r"pass(word)?|secret|api_?key|login|credential", s2, flags=re.I),
           "%s names no credential" % name)
    ft8u = strip_comments((root / "app/ft8_ui.c").read_text(errors="replace"))
    row = body(ft8u, "on_row")
    ok(0 <= row.find("if (f.held)") < row.find("reply()") and "return;" in row[:row.find("reply()")],
       "ft8_ui.c on_row(): a held row's release returns before reply()")
    held = body(ft8u, "pick_row")
    ok(0 <= held.find("f.held = 1;") < held.find("ft8_rx_line(") and "return" not in held[:held.find("f.held = 1;")]
       and not re.search(r"\b(reply|ft8_tx_\w+|radio_\w+)\s*\(", held),
       "ft8_ui.c pick_row(): marks the row held first, answers and tunes nothing")
    ok(re.findall(r"stn_touch\(([^;]*)\);", ft8u) == ["b, STN_HOLD, pick_row, r"] and "lookup_ui" not in ft8u,
       "ft8_ui.c: a row held opens the station page (stn_touch, once)")
    touch = strip_comments((root / "app/stn_touch.c").read_text(errors="replace"))
    calls = set(re.findall(r"\b(\w+)\s*\(", touch)) - {"if", "while", "sizeof", "return", "void", "on_open", "on_gone"}
    ok(calls <= {"memset", "pick", "stn_near_begin", "stn_near", "stn_slot_ago", "timeset_unix", "xTaskGetTickCount",
                 "lv_indev_get_point", "lv_obj_get_coords", "stn_ui_open", "stn_pick_open", "stn_touch", "stn_open_call", "lv_event_get_user_data",
                 "lv_event_get_code", "lv_indev_active", "lv_indev_wait_release", "lv_free", "lv_malloc",
                 "lv_obj_add_flag", "lv_obj_add_event_cb", "lv_snprintf", "stn_touch_text", "text_pick", "stn_at_text",
                 "lv_label_get_text", "lv_label_get_letter_on", "tr", "stn_last_text_call"},
       "stn_touch.c opens the station page and no more (%s)" % ", ".join(sorted(calls)))
    # a login goes only over a link whose server was checked (docs/LOOKUPS.md, issue #108): the
    # link kept without the check is asked for by WEATHER and the online update, which send no
    # secret, and by nothing else; LOOK UP answers with the words of "no such link"
    unchecked = sorted(str(f.relative_to(root)) for f in root.rglob("*.c")
                       if not {"third_party", "build", "tests", "sim"} & set(f.parts[len(root.parts):])
                       and re.search(r"\bTCP_STREAM_TLS_UNCHECKED\b", strip_comments(f.read_text(errors="replace"))))
    ok(unchecked == ["app/upd_net.c", "apps/weather/wx_fetch.c", "wifi/tcp_stream.c"],
       "an unchecked TLS link: WEATHER and the online update only (%s)" % unchecked)
    why = body(strip_comments((root / "app/stn_text.c").read_text()), "stn_lookup_why")
    ok(re.sub(r"\s+", " ", why).strip(" {}") == "return i->call[0] ? STN_WHY_APP : STN_WHY_NO_CALL;",
       "stn_text.c: LOOK UP in a program without a look-up asks nothing (%s)" % why)
    # LOOK UP online and the Heard Map's fetch (app/lookup_net.c, app/heard_run.c): both through
    # app/net_get.c, which asks for the checked link and no other and asks again before a byte;
    # they name nothing that tunes, keys or transmits, and set nothing
    ng = strip_comments((root / "app/net_get.c").read_text(errors="replace"))
    ok(re.findall(r"tcp_stream_open\(([^;{]*)\)\)", ng) == ["g->host, 443, TCP_STREAM_TLS, g->utc"]
       and ng.count("tcp_stream_open(") == 1, "net_get.c: one link, checked, port 443")
    st = body(ng, "net_get_step")
    ok(0 <= st.find("if (!tcp_stream_checked())") < st.find("tcp_stream_write(") and ng.count("tcp_stream_write(") == 1,
       "net_get.c: the check asked once more before the first byte")
    for name in ("app/net_get.c", "app/lookup_net.c", "app/lookup_cfg.c", "app/heard_run.c"):
        s2 = strip_comments((root / name).read_text(errors="replace"))
        ok(not re.search(r"\b(radio_\w+|gen_tx\w*|tx_\w+|TXG_\w+|cw_key\w*|dv_\w+|web_ptt\w*|settings_(set|put|store|save|update)\w*)\b", s2),
           "%s tunes, keys and sets nothing" % name)
        ok(name == "app/net_get.c" or not re.search(r"\b(tcp_stream_\w+|sl_\w+|udp_\w+|tcp_client_\w+)\s*\(", s2),
           "%s opens no link of its own" % name)
    ln = strip_comments((root / "app/lookup_net.c").read_text(errors="replace"))
    ok(not re.search(r"\b(LOG[EWID]|say|format)\s*\([^;]*(\bpath\b|\bpass\b|\bkey\b|\buser\b|\bbuf\b)", ln),
       "lookup_net.c: no request, login or session key in a log line, the console or a text")
    # the same in a card app (apps/kit/kit_station.c): the card's files, the page, no more
    ks = strip_comments((root / "apps/kit/kit_station.c").read_text(errors="replace"))
    calls = set(re.findall(r"\b(\w+)\s*\(", ks)) - {"if", "defined", "__has_include", "PLUG_POLL", "void"}
    ok(calls <= {"cp_card_poll", "station_turn", "ids_poll", "stn_card_poll", "station_input", "stn_ui_is_open", "stn_ui_input",
                 "kit_station_open", "stn_open_call", "kit_station_is_open"},
       "kit_station.c opens the station page and no more (%s)" % ", ".join(sorted(calls)))
    # -- the station page is never over a sender (stn_guard.c): it is asked
    # first for every key and dial, in ShackBox (menu_ui_input, before any
    # page's own: MULTI pushed on FT8 answers) and in a card app (app_kit.c,
    # before the app's); it takes all but the AF knob while the page is
    # open; and with the radio sending or a sender armed the page does not
    # open, goes at its next tick, and the first EXIT is the page's under it
    # too. stn_guard.c and stn_own.c read those states and nothing else
    def st_flat(name, fn=None):
        t = strip_comments((root / name).read_text(errors="replace")) if (root / name).exists() else ""
        return re.sub(r"\s+", " ", body(t, fn) if fn else t)
    st_guard = st_flat("app/stn_guard.c")
    ok(st_flat("app/stn_guard.c", "stn_sending").strip(" {}").endswith(
        "if (radio_tx.on || radio_want_tx > 0 || gen_tx_now()) return 1; "
        "for (int k = 0; k < GEN_TX_KINDS; k++) if (gen_tx_armed(k)) return 1; return also && also();"),
       "stn_guard.c stn_sending(): the radio sending or asked to, gen_tx, every mode armed, the program's own")
    st_names = {n for n in re.findall(r"\b[A-Za-z_]\w*\b", re.sub(r'"[^"]*"', '""', st_guard)) if re.search(r"tx|ptt", n, flags=re.I)}
    ok(st_names == {"radio_tx", "radio_want_tx", "gen_tx_now", "gen_tx_armed", "GEN_TX_KINDS"}
       and not re.search(r"\bradio_tx\b(?!\.on\b)|\bradio_(tx\.on|want_tx)\s*=[^=]", st_guard),
       "stn_guard.c reads the transmit state and no more (%s)" % ", ".join(sorted(st_names)))
    st_own = st_flat("app/stn_own.c")
    calls = set(re.findall(r"\b(\w+)\s*\(", st_own)) - {"if", "return", "void"}
    ok(calls == {"stn_own_sending", "dv_reply_armed", "dv_send_busy", "cw_key_busy", "hotspot_air_busy", "web_ptt_keyed",
                 "hotspot_tx_unlocked", "tx_guard_enabled", "hotspot_status"} and not re.search(r"[^<>=!]=[^=]", st_own),
       "stn_own.c reads ShackBox's own senders' states and no more (%s)" % ", ".join(sorted(calls)))
    ok("stn_sending_also(stn_own_sending);" in st_flat("app/call_ui.c", "call_ui_attach"),
       "call_ui.c: ShackBox's own senders are asked too")
    st_keys = st_flat("app/stn_guard.c", "stn_ui_input")
    ok(re.search(r"\(e->type == INPUT_DIAL && e->id == DIAL_AF\) \|\| \(e->type == INPUT_KEY && e->id == KEY_AF_PUSH\)\) return 0;", st_keys)
       and "busy = stn_sending(); stn_ui_close(); taken |= busy ? 0 : bit; return !busy;" in st_keys and st_keys.rstrip(" }").endswith("return 1;")
       and st_keys.count("return 0;") == 3,
       "stn_guard.c stn_ui_input(): all but the AF knob taken while the page is open; EXIT the page's under it too while sending")
    ok(st_flat("app/menu_ui.c", "menu_ui_input").startswith("{ if (stn_ui_input(e)) return 1;"),
       "menu_ui_input(): the station page asked before any page's keys and dials")
    st_ri = st_flat("app/radio_ui.c", "radio_ui_input")
    ok(0 <= st_ri.find("if (menu_ui_input(e)) return 1;") < st_ri.find("call_ui_input(e)") < st_ri.find("switch (e->type)"),
       "radio_ui_input(): .. and before RX HISTORY's and the radio's")
    for fn in ("ft8_ui_push", "ft8_ui_dial"):
        ok(sorted(str(f.relative_to(root)) for f in root.glob("app/*.c")
                  if re.search(r"\b%s\(" % fn, strip_comments(f.read_text(errors="replace")))) == ["app/ft8_ui.c", "app/menu_ui.c"],
           "%s(): asked by menu_ui.c only" % fn)
    ok(st_flat("apps/kit/kit_station.c", "station_input").strip(" {}") == "return stn_ui_input(e);"
       and ".input = station_input" in st_flat("apps/kit/kit_station.c"), "kit_station.c: the same in a card app")
    st_ak = st_flat("apps/kit/app_kit.c")
    ok(0 <= st_ak.find("if (app_def.station && app_def.station->input(&e)) ; else if (app_def.shell) app_def.shell->input(&e); "
                    "else if (!app_def.input || !app_def.input(&e)) { "
                    "if (!kit_knob_input(&e, &kit_knob_plain) && kit_key_leaves(&e, 0)) app_kit_exit(); }") and st_ak.count("app_def.input(") == 1
       and st_ak.count("app_def.shell->input(") == 1, "app_kit.c: the station page asked before the app's own keys and dials")
    st_op = st_flat("app/stn_ui.c", "stn_ui_open")
    ok(0 <= st_op.find("if (stn_sending()) { not_now(); return; }") < st_op.find("ui_popup_push(") and st_op.count("ui_popup_push(") == 1
       and st_flat("app/stn_ui.c").count("ui_popup_push(") == 1, "stn_ui_open(): refused while sending or armed, before it draws")
    ok(st_flat("app/stn_ui.c", "on_tick").strip(" {}").endswith("if (k.open && stn_sending()) stn_ui_close(); if (k.open) draw();"),
       "stn_ui.c on_tick(): closed as soon as a sender is armed or starts")
    # each page's pick function (what a hold or a tap of the station page
    # asks for) only says who it is: it tunes, answers and sends nothing
    picks = 0
    for f in sorted(root.rglob("*.c")):
        if "third_party" in f.parts or "build" in f.parts or "tests" in f.parts or "stn_touch(" not in f.read_text(errors="replace"):
            continue
        t = strip_comments(f.read_text(errors="replace"))
        for fn in set(re.findall(r"stn_touch\([^;]*?,\s*STN_(?:TAP|HOLD)\s*,\s*(\w+)\s*,", t)):
            picks += 1
            b = body(t, fn)
            ok(b and not re.search(r"\b(reply|\w*_tx_\w*|tx_\w+|radio_\w+|pota_tune_to|nav_go|play_\w+|\w*_send(?!er\b)\w*|ptt\w*"
                                   r"|settings_set|cfg_file_write)\s*\(", b),
               "%s %s(): says who it is; tunes, answers and sends nothing" % (f.relative_to(root), fn))
    ok(picks >= 17, "the pages' pick functions found (%d)" % picks)
    # -- voice memories (app/vmem*): they play to the speaker only. Sending
    # one on the air would need the ARM's transmit audio, off at compile
    # time (radio.h TX_AUDIO_ARM_ENABLED 0) until its bench checks pass:
    # their files name no keying entry point and no transmit audio, and
    # read the transmitter's state only (radio_tx.on: to stop and refuse).
    # The files must be there, so the check cannot pass by their being gone.
    for name in ("app/vmem.c", "app/vmem.h", "app/vmem_card.c", "app/vmem_ui.c", "app/vmem_ui.h"):
        p = root / name
        ok(p.exists(), "%s is there" % name)
        if not p.exists():
            continue
        s = strip_comments(p.read_text(errors="replace"))
        s = re.sub(r'"(?:[^"\\\n]|\\.)*"', '""', s)
        names = set(re.findall(r"\b[A-Za-z_]\w*\b", s))
        # the page's SEND key reaches the transmitter only through
        # vmem_send.h (checked below as a phase 3 mode): its refusals'
        # numbers and their text are the only transmit names it may use
        bad = sorted(n for n in names if re.search(r"tx|ptt", n, flags=re.I) and n != "radio_tx"
                     and not (name == "app/vmem_ui.c" and (re.fullmatch(r"(?:TXG|GEN_TX)_[A-Z_]+", n) or
                                                           n in ("tx_guard_why_text", "gen_tx_why_tr"))))
        ok(not bad, "%s (voice memories: speaker only) names transmit: %s" % (name, ", ".join(bad)))
        ok(not re.search(r"\bradio_tx\s*\.\s*(?!on\b)\w+", s), "%s reads more of radio_tx than .on" % name)
        ok(not re.search(r"\bradio_tx\s*\.\s*on\s*=[^=]", s), "%s writes radio_tx.on" % name)
        ok(not re.search(r"\b(rf_dac|rf_frame|pin_set|tx_on)\s*\(", s), "%s keys or drives the transmitter" % name)

    # -- MENU > CW > MORSE (app/morse_*, docs/MORSE.md): the Morse
    # trainer plays to the speaker only, through the replay's line
    # (radio_replay_audio, play_audio_*), and NEVER keys: its files name no
    # keying entry point, no transmit audio and nothing with "tx" or "ptt"
    # in it but radio_tx, of which they read .on only (to stop and refuse).
    # The files must be there, so the check cannot pass by their being gone.
    # SET > Display > Start-up Morse (app/startup_cw.*) plays its greeting
    # on the same line and is held to the same rules.
    for name in ("app/morse_play.c", "app/morse_play.h", "apps/morse/morse_card.c", "apps/morse/morse_card.h",
                 "apps/morse/morse_run.c", "apps/morse/morse_run.h", "apps/morse/morse_ui.c", "apps/morse/morse_ui.h",
                 "app/startup_cw.c", "app/startup_cw.h"):
        p = root / name
        ok(p.exists(), "%s is there" % name)
        if not p.exists():
            continue
        s = strip_comments(p.read_text(errors="replace"))
        s = re.sub(r'"(?:[^"\\\n]|\\.)*"', '""', s)
        names = set(re.findall(r"\b[A-Za-z_]\w*\b", s))
        bad = sorted(n for n in names if re.search(r"tx|ptt", n, flags=re.I) and n != "radio_tx")
        ok(not bad, "%s (the Morse trainer: speaker only) names transmit: %s" % (name, ", ".join(bad)))
        ok(not re.search(r"\bradio_tx\s*\.\s*(?!on\b)\w+", s), "%s reads more of radio_tx than .on" % name)
        ok(not re.search(r"\bradio_tx\s*\.\s*on\s*=[^=]", s), "%s writes radio_tx.on" % name)
        ok(not re.search(r"\b(rf_dac|rf_frame|pin_set|tx_on|sbx_cw_send|sbx_cw_tick)\s*\(", s),
           "%s keys or drives the transmitter" % name)
        ok(not re.search(r"\bradio_(request|set|tune|restart)\w*\s*\(|\bradio_want_\w+\s*=[^=]", s),
           "%s tunes nothing (practice only)" % name)
    mp = strip_comments((root / "app/morse_play.c").read_text())
    ok(re.search(r"radio_tx\.on", body(mp, "morse_play_refused")) is not None,
       "morse_play.c morse_play_refused(): not while transmitting")
    mpoll = body(mp, "morse_play_poll")
    ok(re.search(r"morse_play_refused\(\)", mpoll) is not None and "quiet()" in mpoll,
       "morse_play_poll(): quiet once it may not sound (transmitting)")
    ok(re.search(r"if\s*\(\s*!practice\s*\)\s*\{[^}]*return\s+p\s*;\s*\}[^}]*return\s+0\s*;",
                 body(mp, "morse_play_paddle"), flags=re.S) is not None,
       "morse_play_paddle(): practising, the DSP's keyer gets 0")
    # radio.c: the paddle goes through morse_play_paddle() before the DSP
    # and BK-IN see it, so practice can never ask for a transmission
    kp = body(radio, "radio_key_poll")
    i_mp, i_want = kp.find("p = morse_play_paddle(raw, p);"), kp.find("key_tx_want = 1")
    ok(0 <= i_mp < i_want and kp.find("cmd(0x69000000") > i_mp,
       "radio.c radio_key_poll(): the paddle through morse_play_paddle() before the DSP and BK-IN see it")

    # -- the APRS receiver and its notices (app/aprs_rx.*, app/aprs_note.*)
    # are receive only, and the APRS page (app/aprs_ui.*) too but for the
    # BEACON key (aprs_tx.h, 2026-12-18: changed on purpose): a message to
    # my call is shown, never acknowledged or answered; a frequency heard
    # is offered (QSY), tuned by radio_request() only when touched. No
    # identifier with tx or ptt in it (the library's transmit queue,
    # sbx_aprs_tx_*, included) but, in the page, the beacon's own
    # aprs_tx_beacon/poll/stop/status; the notices tune nothing at all.
    for name in ("app/aprs_rx.c", "app/aprs_rx.h", "app/aprs_ui.c", "app/aprs_ui.h",
                 "app/aprs_note.c", "app/aprs_note.h"):
        p = root / name
        ok(p.exists(), "%s is there" % name)
        if not p.exists():
            continue
        s = strip_comments(p.read_text(errors="replace"))
        s = re.sub(r'"(?:[^"\\\n]|\\.)*"', '""', s)
        bad = sorted({n for n in re.findall(r"\b[A-Za-z_]\w*\b", s) if re.search(r"tx|ptt", n, flags=re.I)})
        if name == "app/aprs_ui.c":
            bad = sorted(set(bad) - {"aprs_tx_beacon", "aprs_tx_poll", "aprs_tx_stop", "aprs_tx_status",
                                     "aprs_tx_timer_start", "aprs_tx_timer_stop", "aprs_tx_timer_on",
                                     "aprs_tx_timer_minutes",
                                     # #13: the TX+ popup's SmartBeacon keys and the refusal text
                                     "aprs_tx_smart_start", "aprs_tx_smart_stop", "aprs_tx_smart_on",
                                     "gen_tx_why_tr", "STR_APRS_TXPLUS", "STR_APRS_TX_SETUP"})
        ok(not bad, "%s (APRS, receive only) names transmit: %s" % (name, ", ".join(bad)))
        ok(not re.search(r"\bradio_want_(hz|mode)\s*=", s), "%s tunes behind radio_request()" % name)
    an = strip_comments((root / "app/aprs_note.c").read_text(errors="replace"))
    ok(not re.search(r"\bradio_request\s*\(", an), "aprs_note.c tunes (it may only offer)")
    au = strip_comments((root / "app/aprs_ui.c").read_text(errors="replace"))
    ok("radio_request(hz, a.offer.mode)" in body(au, "qsy"), "aprs_ui.c qsy(): tunes by radio_request()")
    ok("qsy()" in body(au, "on_tune") and "qsy()" not in body(au, "notices"),
       "aprs_ui.c: QSY only on a touch (on_tune), never as a notice comes")
    # -- MENU > FIELD > FIELD DAY logs, never tunes: no radio_request,
    # radio_set, radio_tune or a write to radio_want_* in its files
    for name in ("app/fd_net.c", "app/fd_ui.c", "wifi/udp_bcast.c"):
        p = root / name
        s = strip_comments(p.read_text(errors="replace")) if p.exists() else ""
        ok(p.exists() and not re.search(r"\bradio_(request|set|tune|restart)\w*\s*\(|\bradio_want_\w+\s*=[^=]", s),
           "%s tunes nothing (logging only)" % name)

    # -- SCAN > SCANNER (public safety listening) is receive only: like FOX,
    # its sources name no identifier with "tx" or "ptt" in it, no T/R line
    # or RF DAC, no setting and no transmit switch or power cap; the only
    # tuning is radio_request() in scanner_ui_poll(). Its files must be
    # there, so the check cannot pass by their being gone.
    scanner_names = ("app/scanner.c", "app/scanner.h", "app/scanner_log.c", "app/scanner_log.h",
                     "app/scanner_file.c", "app/scanner_file.h", "app/scanner_ui.c", "app/scanner_ui.h",
                     "app/scanner_sets.c", "app/scanner_sets.h", "app/csv_edit.c", "app/csv_edit.h",
                     "app/scan_look.c", "app/scan_look.h", "app/scan.c", "app/scan.h",
                     "drivers/rx_look.c", "drivers/rx_look.h")
    for name in scanner_names:
        p = root / name
        ok(p.exists(), "%s is there" % name)
        if not p.exists():
            continue
        s = strip_comments(p.read_text(errors="replace"))
        # no transmit header either (the texts are cleared below, so the
        # include names are looked at first): tx_guard.h, dv_tx.h, ptt.h ...
        heads = re.findall(r'^\s*#\s*include\s*"([^"]+)"', s, flags=re.M)
        bad_heads = [h for h in heads if re.search(r"tx|ptt|key(er|ing)", h, flags=re.I)]
        ok(not bad_heads, "%s includes a transmit header: %s" % (name, ", ".join(bad_heads)))
        s = re.sub(r'"(?:[^"\\\n]|\\.)*"', '""', s)        # not the texts it shows
        bad = sorted({n for n in re.findall(r"\b[A-Za-z_]\w*\b", s) if re.search(r"tx|ptt", n, flags=re.I)})
        ok(not bad, "%s (receive only) names transmit: %s" % (name, ", ".join(bad)))
        # the settings: only scanner_ui.c, only settings_get() and
        # settings_set() (its groups and lockouts, checked below)
        calls = s if name != "app/scanner_ui.c" else re.sub(r"\bsettings_(get|set)\s*\(", "(", s)
        ok(not re.search(r"\b(rf_dac|rf_frame|pin_set|tx_on|settings_\w+|power_\w+|eeprom\w*|sub_\w+)\s*\(", calls),
           "%s keys, drives the transmitter or changes a setting" % name)
        ok(not re.search(r"\bradio_want_(hz|mode)\b", s), "%s tunes behind radio_request()" % name)
        tunes = len(re.findall(r"\bradio_request\s*\(", s))
        if name == "app/scanner_ui.c":
            ok(tunes == 1, "scanner_ui.c: radio_request() once (got %d)" % tunes)
        else:
            ok(tunes == 0, "%s tunes (only scanner_ui_poll may)" % name)
    # the console's "scan" measures the scans' times: it tunes by
    # radio_request() and only looks at the transmit state, to refuse
    p = root / "app/scan_cmd.c"
    s = strip_comments(p.read_text(errors="replace")) if p.exists() else ""
    ok(p.exists() and not re.search(r"\b(rf_dac|rf_frame|pin_set|tx_on|settings_\w+|power_\w+|eeprom\w*|sub_\w+|ptt_\w+)\s*\("
                                    r"|\bradio_tx\.\w+\s*=[^=]|\bradio_want_\w+\s*=[^=]", s),
       "scan_cmd.c (receive only) keys, sets or drives the transmitter")
    sui = root / "app/scanner_ui.c"
    if sui.exists():
        ok(re.search(r"\bradio_request\(hz, mode\)", body(strip_comments(sui.read_text()), "scanner_ui_poll"))
           is not None, "scanner_ui_poll(): tunes by radio_request() where the scan says")
    # its own groups and lockouts are the one setting it changes: one
    # settings_set(), in keep(), of a settings_get() copy that only
    # scanner_saved_store() changes; that writes settings.h's scan_* alone
    sui_s = strip_comments(sui.read_text()) if sui.exists() else ""
    keep = body(sui_s, "keep")
    ok(len(re.findall(r"\bsettings_set\s*\(", sui_s)) == 1 and "settings_set(" in keep,
       "scanner_ui.c: settings_set() once, in keep()")
    ok(re.search(r"settings_get\(&set\);\s*scanner_saved_store\(&set, &sv\);\s*settings_set\(&set\);", keep)
       is not None, "scanner_ui.c keep(): the settings changed by scanner_saved_store() alone")
    ok(not re.search(r"\bset\s*(\.|->)\s*\w+\s*(\[[^]]*\]\s*)*[-+*/|&^]?=(?!=)", sui_s),
       "scanner_ui.c writes no settings field itself")
    sc_c = root / "app/scanner.c"
    store = body(strip_comments(sc_c.read_text()), "scanner_saved_store") if sc_c.exists() else ""
    fields = re.findall(r"\bset->(\w+)", store)
    ok(fields and all(f.startswith("scan_") for f in fields),
       "scanner.c scanner_saved_store(): writes settings.h's scan_* only (got %s)" % ", ".join(sorted(set(fields))))
    for name in scanner_names:
        p = root / name
        if p.exists() and name != "app/scanner.c":
            ok(not re.search(r"->\s*scan_\w+\s*=|\.\s*scan_\w+\s*=(?!=)", strip_comments(p.read_text())),
               "%s writes no scan_* setting (scanner_saved_store() does)" % name)
    # the cellular bands are never scanned: scanner_hz_blocked() is
    # 824-849 and 869-894 MHz, and refuses them in the file (row), the
    # memory list, when a channel is chosen (usable) and in the tune
    # itself (scanner_poll); the one tune of the page takes only what
    # scanner_poll gave (checked above)
    sc_s = strip_comments(sc_c.read_text()) if sc_c.exists() else ""
    blocked = body(sc_s, "scanner_hz_blocked")
    ok("824000000u" in blocked and "849000000u" in blocked and "869000000u" in blocked and "894000000u" in blocked,
       "scanner.c scanner_hz_blocked(): 824-849 and 869-894 MHz")
    for fn in ("row", "scanner_list_from_mem", "scanner_ch_add", "usable", "scanner_poll"):
        ok("scanner_hz_blocked(" in body(sc_s, fn), "scanner.c %s(): the cellular block" % fn)
    ok(re.search(r"case SCNR_TUNING:\s*if \(scanner_hz_blocked\(", body(sc_s, "scanner_poll")) is not None,
       "scanner.c scanner_poll(): the cellular block before each tune")
    # SOURCE's sets and the band typed: the receiver's own ranges only,
    # cellular out of them
    sets_s = strip_comments((root / "app/scanner_sets.c").read_text())
    ok("!scanner_hz_blocked(hz)" in body(sets_s, "scanner_rx_range"), "scanner_sets.c scanner_rx_range(): the cellular block")
    for fn in ("add_runs", "scanner_band_parse", "scanner_band_list"):
        ok("scanner_rx_range(" in body(sets_s, fn), "scanner_sets.c %s(): the receiver's ranges" % fn)
    # ... and nothing else there puts a channel in a list (the sets, alone
    # and several at once, both go through add_runs)
    adds = len(re.findall(r"\bscanner_(?:ch|band)_add\s*\(", sets_s))
    ok(adds == 3 and adds == sum(len(re.findall(r"\bscanner_(?:ch|band)_add\s*\(", body(sets_s, fn)))
                                 for fn in ("add_runs", "scanner_band_list")),
       "scanner_sets.c: channels only from add_runs() and scanner_band_list()")
    for fn in ("scanner_set_list", "scanner_sets_add"):
        ok("add_runs(" in body(sets_s, fn), "scanner_sets.c %s(): by add_runs()" % fn)

    def transmit_word(n):
        words = n.lower().split("_")
        return any(w in ("tx", "ptt") or w.startswith("ptt") or (w.startswith("tx") and w != "txt") for w in words)

    # -- the pages that are card apps now (apps/pages.mk): receive only, every
    # file of their folders: no identifier with a "tx..." or "ptt" word in it
    # (a task's "ctx" and the files' "TXT" are not), no T/R line, no transmit header, and no driver at all: the radio only through
    # the kit (kit_radio.h), which has nothing to key with. A folder that is
    # gone or empty fails.
    mk = (root / "apps/pages.mk").read_text() if (root / "apps/pages.mk").exists() else ""
    m = re.search(r"^PAGE_APPS\s*:=\s*(.*)$", mk, re.M)
    page_apps = m.group(1).split() if m else []
    m = re.search(r"^TEMPLATE_APPS\s*:=\s*(.*)$", mk, re.M)
    page_apps += m.group(1).split() if m else []     # the app to copy: the same rules
    ok(page_apps, "apps/pages.mk: PAGE_APPS read")
    for app in page_apps:
        here = [p for p in files if p.relative_to(root).as_posix().startswith("apps/%s/" % app.lower())]
        ok(len(here) >= 2, "apps/%s/ has its files (%d)" % (app.lower(), len(here)))
        for p in sorted(here) + [root / "apps/rxkit/dig_app.c", root / "apps/rxkit/dig_app.h"]:
            rel = p.relative_to(root).as_posix()
            s = strip_comments(p.read_text(errors="replace")) if p.exists() else ""
            heads = re.findall(r'^\s*#\s*include\s*"([^"]+)"', s, flags=re.M)
            bad_heads = [h for h in heads if re.search(r"tx|ptt|keyer|^radio\.h$|^rf\.h$|^dsp\.h$", h, flags=re.I)]
            ok(s != "" and not bad_heads, "%s includes a driver or transmit header: %s" % (rel, ", ".join(bad_heads)))
            s = re.sub(r'"(?:[^"\\\n]|\\.)*"', '""', s)        # not the texts it shows
            bad = sorted({n for n in re.findall(r"\b[A-Za-z_]\w*\b", s) if transmit_word(n) or re.search(r"ptt|tx_|_tx", n, flags=re.I)})
            ok(not bad, "%s (receive only) names transmit: %s" % (rel, ", ".join(bad)))
            ok(not re.search(r"\b(rf_dac|rf_frame|pin_set|tx_on|power_\w+|eeprom\w*|sub_\w+|radio_\w+)\s*\(", s),
               "%s keys or drives the radio past the kit" % rel)

    # -- ACARS.BIN tunes the airband by the kit only (receive tuning)
    acars_ui = strip_comments((root / "apps/acars/acars_ui.c").read_text()) if (root / "apps/acars/acars_ui.c").exists() else ""
    ok("kit_rx_tune(KIT_RX_MAIN, hz, KIT_AM)" in body(acars_ui, "tune"), "acars_ui.c tune(): AM by kit_rx_tune() only")
    ok(not re.search(r"\bradio_\w+\s*\(", acars_ui), "acars_ui.c tunes by the kit only")

    # -- MENU > FIELD > EMERGENCY: receive and logging only. As FOX and
    # ACARS, its files name no identifier with "tx" or "ptt" in it, no T/R
    # line, RF DAC, power cap or transmit switch, and change no setting;
    # it tunes only by radio_request(): a net in tune(), the radio as it
    # was in emg_ui_closed(). Its files must be there, so the check cannot
    # pass by their being gone.
    emg_names = ("app/emg.c", "app/emg.h", "app/emg_card.c", "app/emg_card.h", "app/emg_ui.c", "app/emg_ui.h")
    for name in emg_names:
        p = root / name
        ok(p.exists(), "%s is there" % name)
        if not p.exists():
            continue
        s = strip_comments(p.read_text(errors="replace"))
        s = re.sub(r'"(?:[^"\\\n]|\\.)*"', '""', s)        # not the texts it shows
        bad = sorted({n for n in re.findall(r"\b[A-Za-z_]\w*\b", s) if re.search(r"tx|ptt", n, flags=re.I)})
        ok(not bad, "%s (receive only) names transmit: %s" % (name, ", ".join(bad)))
        ok(not re.search(r"\b(rf_dac|rf_frame|pin_set|tx_on|settings_set|power_\w+|eeprom\w*|sub_\w+)\s*\(", s),
           "%s keys, drives the transmitter or changes a setting" % name)
        ok(not re.search(r"\bradio_want_(hz|mode)\s*=|\bradio_(set|tune|restart)\s*\(", s),
           "%s tunes behind radio_request()" % name)
        tunes = len(re.findall(r"\bradio_request\s*\(", s))
        ok(tunes == (2 if name == "app/emg_ui.c" else 0), "%s: radio_request() %d times" % (name, tunes))
    eui = strip_comments((root / "app/emg_ui.c").read_text()) if (root / "app/emg_ui.c").exists() else ""
    ok("radio_request(n.freq_hz, mode)" in body(eui, "tune"), "emg_ui.c tune(): a net by radio_request() only")
    ok("radio_request(hz, mode)" in body(eui, "emg_ui_closed"), "emg_ui.c emg_ui_closed(): the radio put back")
    # the Emergency Key is set on SET > Function's row only, by its own
    # field; nothing else in menu_ui.c's row touches transmit
    m = re.search(r"case F_EMG_KEY:(.*?)break;", fo, flags=re.S)
    ok(m is not None and "s.emg_key = emg_key_next(s.emg_key)" in m.group(1)
       and not re.search(r"radio_tx_ask|radio_want_tx|tx_guard|tx_enable|rf_dac|tx_on", m.group(1)),
       "menu: F_EMG_KEY only sets the Emergency Key")

    # -- MENU > FIELD > SAT (docs/SAT.md) is receive only: no uplink, no
    # split, no PTT. Its sources name no transmit entry point (an
    # identifier with a "tx..." or "ptt" word in it: the sat task's "ctx"
    # and the files' "TXT" are not), no T/R line or RF DAC, no
    # split, and change no setting (settings_get() alone, for the grid).
    # TRACK's tuning is kit_rx_tune() once, in sat_trk.c chosen(), after
    # kit_rx_can(); nothing else tunes. Its files must be there, so the
    # check cannot pass by their being gone.
    sat_names = tuple("apps/sat/sat_%s.%s" % (n, e) for n in ("list", "look", "math", "sgp4", "sky", "trk", "tune", "ui", "up")
                      for e in ("c", "h"))

    for name in sat_names:
        p = root / name
        ok(p.exists(), "%s is there" % name)
        if not p.exists():
            continue
        s = strip_comments(p.read_text(errors="replace"))
        s = re.sub(r'"(?:[^"\\\n]|\\.)*"', '""', s)        # not the texts it shows
        idents = set(re.findall(r"\b[A-Za-z_]\w*\b", s))
        bad = sorted(n for n in idents if transmit_word(n))
        ok(not bad, "%s (receive only) names transmit: %s" % (name, ", ".join(bad)))
        split = sorted(n for n in idents if re.search(r"split|xband|tx_guard", n, flags=re.I))
        ok(not split, "%s sets SPLIT or tx_guard behind the kit: %s" % (name, ", ".join(split)))
        kit = sorted(n for n in idents if n.startswith("kit_uplink"))
        ok(not kit or name == "apps/sat/sat_trk.c", "%s sets the uplink (only sat_trk.c may): %s" % (name, ", ".join(kit)))
        ok(not re.search(r"\b(rf_dac|rf_frame|pin_set|tx_on|power_\w+|eeprom\w*|sub_\w+)\s*\(", s),
           "%s keys or drives the transmitter" % name)
        ok(not re.search(r"\bsettings_(?!get\b)\w+\s*\(", s), "%s changes a setting (settings_get() only)" % name)
        ok(not re.search(r"\bradio_(?!hz\b)\w+", s), "%s tunes behind the kit" % name)
        tunes = len(re.findall(r"\bkit_rx_tune\s*\(", s))
        if name == "apps/sat/sat_trk.c":
            ok(tunes == 1, "sat_trk.c: kit_rx_tune() once (got %d)" % tunes)
        else:
            ok(tunes == 0, "%s tunes (only sat_trk.c chosen() may)" % name)
    trk = strip_comments((root / "apps/sat/sat_trk.c").read_text()) if (root / "apps/sat/sat_trk.c").exists() else ""
    chosen = body(trk, "chosen")
    ok(re.search(r"kit_rx_can\(.*?kit_rx_tune\(KIT_RX_MAIN, hz,", chosen, flags=re.S) is not None,
       "sat_trk.c chosen(): TRACK tunes by kit_rx_tune() only, after kit_rx_can()")
    # UPLINK (#27, apps/kit/kit_uplink.c, docs/SAT_UPLINK.md): locked as shipped; it keys nothing; every
    # turn of the task that does not say where the PTT sends holds; held before the tone and the sideband
    # move; tx_guard says no while held, and by itself when the task stops
    ok(re.search(r"#define KIT_UPLINK_BENCHED 0\b", (root / "apps/kit/kit_uplink.h").read_text(encoding="utf-8")) is not None,
       "KIT_UPLINK_BENCHED is 0: the uplink stays locked until its bench check")
    ku = strip_comments((root / "apps/kit/kit_uplink.c").read_text(encoding="utf-8"))
    ok(not re.search(r"\b(radio_tx_ask|radio_tx_hold|gen_tx\w*|tx_guard_set_enabled|radio_want\w*|radio_request\w*|settings_\w+)\b", ku),
       "kit_uplink.c keys nothing, tunes nothing and saves nothing")
    ks = body(ku, "kit_uplink_set")
    ok(0 <= ks.rfind("kit_uplink_hold();", 0, ks.find("put(u->mode")) and ks.count("TXG_SAT_ON, lo, hi, pct") == 2
       and 0 <= ks.find("if (kit_uplink_locked())") < ks.rfind("tx_guard_sat(TXG_SAT_ON"), "kit_uplink_set(): held while it changes, ON last and unlocked only")
    ok("if (!remote_local())" in body(ku, "kit_uplink_cmd"), "uplink unlock: the USB console only")
    st = body(trk, "step")
    ok(0 <= st.find("c->up_live = 0;") < st.find("look(c);") < st.find("if (!c->up_live) kit_uplink_hold();".replace(") k", ")\n        k")),
       "sat_trk.c step(): held unless this turn said where")
    ok("kit_uplink_hold();" in body(trk, "sat_trk_open") and ".start = kit_uplink_hold," in (root / "apps/sat/sat_app.c").read_text(encoding="utf-8"),
       "SAT.BIN: held from its start")
    sg = strip_comments((root / "drivers/tx_guard.c").read_text(encoding="utf-8"))
    sf = body(sg, "tx_guard_freq_src")
    ok(0 <= sf.find("return TXG_SAT;") < sf.find("return TXG_SAT_OUT;") < sf.find("return TXG_OK;"), "tx_guard_freq_src(): the uplink before any yes")
    ok(all("sat_cap(" in body(sg, f) for f in ("tx_guard_ceiling", "tx_guard_sweep_ceiling")), "every power ceiling under the uplink's")
    ok("sat_clock(ms);" in body(sg, "tx_guard_clock"), "tx_guard_clock(): the uplink ends by itself")
    # the other sideband for an inverting satellite: asked about as sent, and the receiver's put back
    rad = strip_comments((root / "drivers/radio.c").read_text(encoding="utf-8"))
    tm = call_args(body(rad, "tx_poll"), "tx_guard_may_key")
    ok("int tx_mode = txfreq_tx_mode(radio.mode, radio.hz, tx_hz);" in body(rad, "tx_poll") and tm != [] and all(a[2] == "tx_mode" for a in tm), "radio.c: tx_guard is asked about the mode sent in")
    rr = body(rad, "rx_retune")
    ok(rr.count("radio_tx_away = 0;") == 2 and 0 <= body(rad, "tx_retune").find("radio_tx_away = 1;") < body(rad, "tx_retune").find("return"),
       "radio_tx_away: from tx_retune()'s first line to rx_retune()'s end")
    ok(0 <= rr.find("rx_mode_back = -1;") < rr.find("radio_set(radio.hz, m);"), "rx_retune(): the receiver's own mode back")

    # -- CI-V on the USB cable (app/civ*.c, docs/CIV.md): a PC program may
    # read the radio and tune the receiver, nothing more. Its sources name
    # no transmit entry point (the one transmit word allowed: civ.c reading
    # radio_tx.on, for "transmitting?", never written), no T/R line, RF DAC
    # or sub-CPU write, and no setting but the AF/RF-SQL knob's levels
    # (14 01..03, set_level() alone): writes from the PC never
    # change the transmit switch, the power cap or the band limits (Bruce's
    # rule). Tuning is radio_request() alone (and the filter's
    # radio_want_filter), in civ.c only; USB's DTR and RTS key nothing
    # (drivers/usb.c names no radio or transmit code). The menu rows only
    # set the value. Its files must be there, so the check cannot pass by
    # their being gone.
    # The one keying word (Bruce, 2026-12-18: the PC may key PC TX through
    # CAT PTT): civ.c hands the PTT, 1C 00 01 or 00 and nothing else, to
    # usb_tx_cat_ptt() once; PC TX's own checks decide (below, and
    # test_usb_tx). No other CI-V file names it.
    civ_names = ("app/civ.c", "app/civ.h", "app/civ_usb.c", "app/civ_usb.h")
    for name in civ_names:
        p = root / name
        ok(p.exists(), "%s is there" % name)
        if not p.exists():
            continue
        s = strip_comments(p.read_text(errors="replace"))
        s = re.sub(r'"(?:[^"\\\n]|\\.)*"', '""', s)        # not the texts it logs
        idents = set(re.findall(r"\b[A-Za-z_]\w*\b", s))
        allowed = {"radio_tx", "usb_tx_cat_ptt", "usb_tx_cat_allowed", "mod_in_pc_ptt"} if name == "app/civ.c" else set()
        bad = sorted(n for n in idents if transmit_word(n) and n not in allowed)
        ok(not bad, "%s (CI-V: receive only) names transmit: %s" % (name, ", ".join(bad)))
        ok(not re.search(r"\b(tx_guard\w*|tx_enable\w*|radio_want_tx|radio_tx_ask|radio_sub_\w+|max_pct|tx_max_pct|"
                         r"tx_region|fpga_choice\w*)\b", s),
           "%s names the transmit switch, the power cap, the band plan or a raw write" % name)
        ok(not re.search(r"\b(rf_dac|rf_frame|pin_set|tx_on|power_\w+|eeprom\w*|sub_\w+|dsp_word)\s*\(", s),
           "%s keys, drives the transmitter or writes the hardware" % name)
        ok(not re.search(r"\bsettings_\w+\s*\(", s), "%s calls the settings (it may only be handed them)" % name)
        ok(not re.search(r"\bs->\w+\s*(\[[^]]*\]\s*)*[-+*/|&^]?=(?!=)", s), "%s writes a settings field" % name)
        ok(not re.search(r"\bradio_tx\s*\.\s*\w+\s*(\[[^]]*\]\s*)*[-+*/|&^]?=(?!=)|\bradio_tx\s*\.\s*\w+\s*(\+\+|--)", s),
           "%s writes the transmit state" % name)
        # the knob's levels: in set_level() alone, whose every way out is named here
        knobless = s
        if name == "app/civ.c":
            lv = body(s, "set_level")
            ok(re.findall(r"\bradio_\w+", lv) == ["radio_sql", "radio_want_rf_gain", "radio_af_is_bt", "radio_want_bt_volume", "radio_want_volume"]
               and re.search(r"if \(v > 255 \|\| sub < 0x01 \|\| sub > 0x03\)\s*return -1;", lv) is not None
               and len(re.findall(r"\bset_level\s*\(", s)) == 2,
               "civ.c set_level(): AF, RF gain and SQL, 0..255, nothing else, called once (14 01..03)")
            knobless = s.replace(lv, "")
        ok(not re.search(r"\bradio_want_(hz|mode)\s*=(?!=)|\bradio_(set|tune|restart|rit|volume|rf_gain|sql)\s*\(", knobless),
           "%s tunes behind radio_request()" % name)
        tunes = len(re.findall(r"\bradio_request\s*\(", s))
        if name == "app/civ.c":
            ok(tunes == 0 and len(re.findall(r"\bradio_request_hz\s*\(", s)) == 1 and len(re.findall(r"\bradio_request_mode\s*\(", s)) == 1,
               "civ.c: radio_request_hz() once, the frequency, radio_request_mode() once, the mode and its filter (got %d others)" % tunes)
            ok(not re.search(r"\bradio_want_\w+\s*(?:[-+*/|&^]?=(?!=)|\+\+|--)|\bradio_want_(?!volume\b|bt_volume\b|rf_gain\b)|\bradio_cp_hand\b", knobless), "civ.c: the filter only with its mode, in one step")
            ok(len(re.findall(r"\bradio_tx\b", s)) == 1 and re.search(r"\bradio_tx\.on\s*\?", s) is not None,
               "civ.c: radio_tx read once, its .on, for 1C 00 (transmitting?)")
            # or, that CAT not on, MOD Input's (Bruce, 2026-12-30; mod_in.h, test_mod_in)
            ok(re.findall(r"\b(?:usb_tx|mod_in)_\w+", s) == ["usb_tx_cat_ptt", "usb_tx_cat_allowed", "mod_in_pc_ptt"]
               and re.search(r"n == 2 && d\[0\] == 0x00 && d\[1\] <= 0x01\) \{\s*int took = usb_tx_cat_ptt\(d\[1\]\) == 0;\s*"
                             r"if \(!d\[1\] \|\| \(!took && !usb_tx_cat_allowed\(\)\)\)\s*took \|= mod_in_pc_ptt\(d\[1\]\) == 0;\s*"
                             r"if \(took\) \{\s*ok\(c, from\);", s) is not None,
               "civ.c: the PTT for 1C 00 01/00 only: PC TX's, else MOD Input's, OK only when one takes it")
        else:
            ok(tunes == 0 and "radio_request_" not in s, "%s tunes (only civ.c may)" % name)
    civ_c = strip_comments((root / "app/civ.c").read_text()) if (root / "app/civ.c").exists() else ""
    b = body(civ_c, "set_freq")
    ok(re.search(r"if\s*\(!radio_can_tune\(\(uint32_t\)hz\) \|\| !radio_request_hz\(\(uint32_t\)hz\)\)\s*return -1;", b) is not None
       and not re.search(r"\bradio\.mode\b|\bradio_want_mode\b", b),
       "civ.c set_freq(): radio_request_hz(), which asks radio_mode_ok() first, no mode of its own")
    # the mode alone: the frequency never read before and asked for after (one
    # the operator has left meanwhile); radio_mode_ok() in the same step
    b = body(civ_c, "set_mode")
    ok("radio_request(" not in b and re.search(r"if\s*\(!radio_request_mode\(mode, f\)\)\s*return -1;", b) is not None
       and not re.search(r"\bradio_want_hz\b|\bradio\.hz\b", b), "civ.c set_mode(): radio_request_mode(), no frequency of its own")
    tci_c = strip_comments((root / "wifi/tci_server.c").read_text(encoding="utf-8"))
    b = body(tci_c, "mode")
    ok("radio_request(" not in b and re.search(r"return radio_request_mode\(settable\[i\]\.mode, -1\);", b) is not None
       and not re.search(r"\bradio_want_hz\b|\bradio\.hz\b", b), "tci_server.c mode(): radio_request_mode(), no frequency of its own")
    ok(re.search(r"^\{?\s*return !transmitting\(\) && radio_request_hz\(hz\);\s*\}?$", body(tci_c, "tune").strip()) is not None
       and not re.search(r"\bradio_request\(|\bradio_want_(?:hz|mode|filter)\s*=(?!=)", tci_c),
       "tci_server.c tune(): radio_request_hz(), no mode of its own")
    ok(body(civ_c, "set_freq").find("radio_can_tune(") >= 0, "civ.c set_freq(): inside radio_can_tune()")
    usb_c = strip_comments((root / "drivers/usb.c").read_text())
    ok(not re.search(r'#include\s+"(radio|tx_guard|tx_enable|rf|sublink)\.h"', usb_c)
       and not re.search(r"\b(radio_\w+|tx_guard_\w+|pin_set|rf_dac)\b", usb_c),
       "drivers/usb.c: the ports' DTR and RTS reach no radio or transmit code")
    for p, s in files.items():
        rel = p.relative_to(root).as_posix()
        if rel not in ("app/civ.c", "app/civ_usb.c"):
            ok(not re.search(r"\bciv_feed\s*\(", s), "%s feeds CI-V (only civ_usb.c, from the USB port)" % rel)
        if rel not in ("app/menu_ui.c", "app/civ_usb.c"):
            ok(not re.search(r"\bciv_usb_(ask|addr)\s*\(", s), "%s turns the CI-V port on or off (the menu only)" % rel)
    for case in ("F_CIV_USB", "F_CIV_ADDR"):
        m = re.search(r"case " + case + r":(.*?)break;", fo, flags=re.S)
        text = m.group(1) if m else ""
        ok(m is not None, "menu: %s chosen does something" % case)
        ok(not re.search(r"radio_tx_ask|radio_want_tx|tx_guard|tx_enable|rf_dac|tx_on|radio_request", text),
           "menu: %s only sets the value" % case)

    # -- USB audio (app/usb_audio.c, app/uac_rate.c, docs/USB_AUDIO.md): the
    # receive audio to the PC, never the other way. Its sources name no
    # transmit entry point, no modulator or playback path (play_tx, the
    # replay's 69 word), tune nothing and write no setting; the USB driver
    # gives it an isochronous IN pipe only and reads nothing from it; the
    # descriptors have one audio endpoint, IN, and the PC's stream is only
    # ever an output terminal (to the PC). Its files must be there, so the
    # check cannot pass by their being gone.
    uac_names = ("app/usb_audio.c", "app/usb_audio.h", "app/uac_rate.c", "app/uac_rate.h")
    for name in uac_names:
        p = root / name
        ok(p.exists(), "%s is there" % name)
        if not p.exists():
            continue
        s = strip_comments(p.read_text(errors="replace"))
        s = re.sub(r'"(?:[^"\\\n]|\\.)*"', '""', s)        # not the texts it logs
        idents = set(re.findall(r"\b[A-Za-z_]\w*\b", s))
        bad = sorted(n for n in idents if transmit_word(n))
        ok(not bad, "%s (USB audio: receive only) names transmit: %s" % (name, ", ".join(bad)))
        ok(not re.search(r"\b(tx_guard\w*|tx_enable\w*|radio_want_tx|radio_tx\w*|radio_sub_\w+|max_pct|"
                         r"play_\w+|radio_replay_audio|replay_play|dsp_word|mic\w*|modulat\w*)\b", s),
           "%s names the transmit switch, the modulator, the playback path or a raw write" % name)
        ok(not re.search(r"\b(rf_dac|rf_frame|pin_set|tx_on|power_\w+|eeprom\w*|sub_\w+)\s*\(", s),
           "%s keys, drives the transmitter or writes the hardware" % name)
        ok(not re.search(r"\bradio_(request|set|tune|restart|rit|volume|rf_gain|sql)\s*\(|\bradio_want_\w+\s*=(?!=)", s),
           "%s tunes or asks the radio for anything" % name)
        ok(not re.search(r"\bsettings_\w+\s*\(", s), "%s calls the settings (it may only be handed them)" % name)
        ok(not re.search(r"\bs->\w+\s*(\[[^]]*\]\s*)*[-+*/|&^]?=(?!=)", s), "%s writes a settings field" % name)
        ok(not re.search(r"\busb_(civ_)?read\s*\(", s), "%s reads anything from the PC" % name)
    uac_c = strip_comments((root / "app/usb_audio.c").read_text()) if (root / "app/usb_audio.c").exists() else ""
    ok(re.findall(r"\bradio_\w+", uac_c) and set(re.findall(r"\bradio_\w+", uac_c)) == {"radio_audio_use"},
       "usb_audio.c: the one radio call is radio_audio_use (the receive audio feed)")
    usb_h = strip_comments((root / "drivers/usb.h").read_text())
    ok(set(re.findall(r"\b(usb_audio_\w+)\s*\(", usb_h)) == {"usb_audio_enable", "usb_audio_on", "usb_audio_streaming"},
       "drivers/usb.h: USB audio is enable, on, streaming: nothing reads audio from the PC")
    ok(re.search(r"pipe_setup\(PIPE_AUDIO,[^;]*\bTYPE_ISO\b[^;]*\bDIR_IN\b", usb_c) is not None,
       "drivers/usb.c: the audio pipe is isochronous IN")
    ok(len(re.findall(r"\bpipe_setup\(PIPE_AUDIO\b", usb_c)) == 1, "drivers/usb.c: the audio pipe set up once")
    ok(not re.search(r"fifo_select\(PIPE_AUDIO,\s*0\)", usb_c) and "fifo_get(" not in body(usb_c, "move_audio")
       and "fifo_put(" in body(usb_c, "move_audio"),
       "drivers/usb.c: the audio pipe is only written (to the PC), never read")
    desc_h = strip_comments((root / "drivers/usb_desc.h").read_text())
    m = re.search(r"#define\s+USB_EP_AUDIO\s+0x([0-9A-Fa-f]{2})\b", desc_h)
    ok(m is not None and int(m.group(1), 16) & 0x80 and int(m.group(1), 16) & 0x7F not in (1, 4),
       "usb_desc.h: the audio endpoint is IN (bit 7), not the serial ports' OUT")
    desc_c = strip_comments((root / "drivers/usb_desc.c").read_text())
    mac = re.search(r"#define\s+UAC_FUNC\(c, s, ep\)((?:[^\n]*\\\n)*[^\n]*)", desc_c)
    func = re.sub(r"\s+", " ", mac.group(1).replace("\\\n", " ")) if mac else ""
    ok(mac is not None, "usb_desc.c: the audio function's descriptors (UAC_FUNC) are there")
    ok(len(re.findall(r"\b9, 5, ep, 0x05\b", func)) == 1 and len(re.findall(r"\b[79], 5,", func)) == 1,
       "usb_desc.c: the audio function has one endpoint, isochronous, its address @ep")
    ok(re.search(r"12, 0x24, 2, UAC_IT_ID, 0x01, 0x02,", func) is not None
       and re.search(r"9, 0x24, 3, UAC_OT_ID, 0x01, 0x01,", func) is not None
       and len(re.findall(r"0x24, 2, UAC_IT_ID", func)) == 1 and len(re.findall(r"0x24, 3, UAC_OT_ID", func)) == 1,
       "usb_desc.c: one input terminal (the receiver), one output terminal (USB streaming, to the PC)")
    uses = re.findall(r"\bUAC_FUNC\(([^)]*)\)", re.sub(r"#define\s+UAC_FUNC\(c, s, ep\)", "", desc_c))
    ok(uses and all(u.split(",")[-1].strip() == "USB_EP_AUDIO" for u in uses),
       "usb_desc.c: every audio function on USB_EP_AUDIO")
    for p, s in files.items():
        rel = p.relative_to(root).as_posix()
        if rel not in ("app/main.c", "app/usb_audio.c"):
            ok(not re.search(r"\busb_audio_sample\s*\(", s), "%s feeds USB audio (only main.c audio_sample)" % rel)
        if rel not in ("app/menu_ui.c", "app/usb_audio.c"):
            ok(not re.search(r"\busb_audio_ask\s*\(", s), "%s turns USB audio on or off (the menu only)" % rel)
    m = re.search(r"case F_USB_AUDIO:(.*?)break;", fo, flags=re.S)
    text = m.group(1) if m else ""
    ok(m is not None, "menu: F_USB_AUDIO chosen does something")
    ok(not re.search(r"radio_tx_ask|radio_want_tx|tx_guard|tx_enable|rf_dac|tx_on|radio_request", text),
       "menu: F_USB_AUDIO only sets the value")

    # -- MENU > FIELD > CONTEST (docs/CONTEST.md) logs, and only logs: no
    # keyer, no CW or voice memories, no PTT. Its sources name no transmit
    # entry point (transmit_word, as SAT's), no T/R line or RF DAC, change
    # no setting (settings_get() alone, for the call), and never tune or
    # change the mode (the band and mode are the radio's, read). Its files
    # must be there, so the check cannot pass by their being gone.
    for name in tuple("app/contest%s.%s" % (n, e) for n in ("", "_card", "_lib", "_ui") for e in ("c", "h")):
        p = root / name
        ok(p.exists(), "%s is there" % name)
        if not p.exists():
            continue
        s = strip_comments(p.read_text(errors="replace"))
        s = re.sub(r'"(?:[^"\\\n]|\\.)*"', '""', s)        # not the texts it shows
        idents = set(re.findall(r"\b[A-Za-z_]\w*\b", s))
        bad = sorted(n for n in idents if transmit_word(n) or re.search(r"keyer|cw_send|morse_send", n, flags=re.I))
        ok(not bad, "%s (logging only) names transmit: %s" % (name, ", ".join(bad)))
        ok(not re.search(r"\b(rf_dac|rf_frame|pin_set|tx_on|power_\w+|eeprom\w*|sub_\w+)\s*\(", s),
           "%s keys or drives the transmitter" % name)
        ok(not re.search(r"\bsettings_(?!get\b)\w+\s*\(", s), "%s changes a setting (settings_get() only)" % name)
        ok(not re.search(r"\bradio_want_\w+|\bradio_(set|tune|restart|request)\w*\s*\(", s),
           "%s tunes or sets the mode (it only reads them)" % name)
    # -- POCSAG (receive only): tunes by kit_rx_tune() only, on the digital
    # modes' receive path, after its listener is set; back before it is let go
    pui = strip_comments((root / "apps/pocsag/pocsag_ui.c").read_text()) if (root / "apps/pocsag/pocsag_ui.c").exists() else ""
    ok(re.search(r"#define\s+PATH\s+KIT_DISC_12K5\b", pui) is not None, "pocsag_ui.c: the receive path is the 12.5 kHz discriminator's")
    ok("kit_rx_tune(KIT_RX_MAIN, hz, PATH)" in body(pui, "tune"), "pocsag_ui.c tune(): kit_rx_tune() on PATH only")
    ok(re.search(r"if\s*\(\s*!u\.listening\s*\)\s*return\s*-1\s*;", body(pui, "tune")) is not None,
       "pocsag_ui.c tune(): never before the listener is set")
    ok(not re.search(r"\bradio_\w+\s*\(", pui), "pocsag_ui.c tunes by kit_rx_tune() only")
    bld = body(pui, "pocsag_ui_build")
    ok(0 <= bld.find("u.listening = !pocsag_rx_want(1)") < bld.find("tune(chan_hz())"),
       "pocsag_ui_build(): the listener (keying refused) before the radio is tuned")
    cl = body(pui, "pocsag_ui_closed")
    ok(0 <= cl.find("kit_rx_tune(KIT_RX_MAIN, u.was_hz, u.was_mode)") < cl.find("pocsag_rx_want(0)"),
       "pocsag_ui_closed(): the radio back, then the listener let go")
    prx = strip_comments((root / "apps/pocsag/pocsag_rx.c").read_text()) if (root / "apps/pocsag/pocsag_rx.c").exists() else ""
    ok(len(re.findall(r"\bvoc_link_listen\(", prx)) == 3, "pocsag_rx.c: voc_link_listen() in pocsag_rx_want() only")
    ok(len(re.findall(r"\bvoc_link_listen\(", body(prx, "pocsag_rx_want"))) == 3,
       "pocsag_rx_want(): sets and lets go of the listener")
    # -- AIS (receive only): tunes by kit_rx_tune() only, on the digital
    # modes' receive path, after its listener is set; back before it is let go
    pui = strip_comments((root / "apps/ais/ais_ui.c").read_text()) if (root / "apps/ais/ais_ui.c").exists() else ""
    ok(re.search(r"#define\s+PATH\s+KIT_DISC_25K\b", pui) is not None, "ais_ui.c: the receive path is the discriminator's, 20 kHz wide")
    kr = strip_comments((root / "apps/kit/kit_radio.c").read_text(encoding="utf-8"))
    ok(re.search(r"_Static_assert\(KIT_DISC_25K == \(\(int\)RADIO_DMR \| WIDE\)", kr) is not None
       and re.search(r"radio_request\(hz, mode == KIT_MODE_KEEP \? -1 : mode & ~WIDE\);", body(kr, "kit_rx_tune")) is not None,
       "kit_radio.c: the wide path is DMR's receive mode, nothing else")
    wide = [p.name for p in sorted(root.rglob("*.c")) if "tests" not in p.parts and "sim" not in p.parts
            and re.search(r"\bradio_link_wide\s*=[^=]", strip_comments(p.read_text(encoding="utf-8", errors="replace")))]
    ok(wide == ["kit_radio.c"], "only kit_rx_tune() asks for the wide channel: %s" % wide)
    ok("kit_rx_tune(KIT_RX_MAIN, hz, PATH)" in body(pui, "tune"), "ais_ui.c tune(): kit_rx_tune() on PATH only")
    ok(re.search(r"if\s*\(\s*!u\.listening\s*\)\s*return\s*-1\s*;", body(pui, "tune")) is not None,
       "ais_ui.c tune(): never before the listener is set")
    ok(not re.search(r"\bradio_\w+\s*\(", pui), "ais_ui.c tunes by kit_rx_tune() only")
    bld = body(pui, "ais_ui_build")
    ok(0 <= bld.find("u.listening = !ais_rx_want(1)") < bld.find("tune(chan_hz())"),
       "ais_ui_build(): the listener (keying refused) before the radio is tuned")
    cl = body(pui, "ais_ui_closed")
    ok(0 <= cl.find("kit_rx_tune(KIT_RX_MAIN, u.was_hz, u.was_mode)") < cl.find("ais_rx_want(0)"),
       "ais_ui_closed(): the radio back, then the listener let go")
    prx = strip_comments((root / "apps/ais/ais_rx.c").read_text()) if (root / "apps/ais/ais_rx.c").exists() else ""
    ok(len(re.findall(r"\bvoc_link_listen\(", prx)) == 3, "ais_rx.c: voc_link_listen() in ais_rx_want() only")
    ok(len(re.findall(r"\bvoc_link_listen\(", body(prx, "ais_rx_want"))) == 3,
       "ais_rx_want(): sets and lets go of the listener")
    # -- dPMR (receive only): tunes by kit_rx_tune() only, on the digital
    # modes' receive path, after its listener is set; back before it is let go
    pui = strip_comments((root / "apps/dpmr/dpmr_ui.c").read_text()) if (root / "apps/dpmr/dpmr_ui.c").exists() else ""
    ok(re.search(r"#define\s+PATH\s+KIT_DISC_6K25\b", pui) is not None, "dpmr_ui.c: the receive path is the 6.25 kHz discriminator's")
    ok("kit_rx_tune(KIT_RX_MAIN, hz, PATH)" in body(pui, "tune"), "dpmr_ui.c tune(): kit_rx_tune() on PATH only")
    ok(re.search(r"if\s*\(\s*!u\.listening\s*\)\s*return\s*-1\s*;", body(pui, "tune")) is not None,
       "dpmr_ui.c tune(): never before the listener is set")
    ok(not re.search(r"\bradio_\w+\s*\(", pui), "dpmr_ui.c tunes by kit_rx_tune() only")
    bld = body(pui, "dpmr_ui_build")
    ok(0 <= bld.find("u.listening = !dpmr_rx_want(1)") < bld.find("tune(chan_hz())"),
       "dpmr_ui_build(): the listener (keying refused) before the radio is tuned")
    cl = body(pui, "dpmr_ui_closed")
    ok(0 <= cl.find("kit_rx_tune(KIT_RX_MAIN, u.was_hz, u.was_mode)") < cl.find("dpmr_rx_want(0)"),
       "dpmr_ui_closed(): the radio back, then the listener let go")
    prx = strip_comments((root / "apps/dpmr/dpmr_rx.c").read_text()) if (root / "apps/dpmr/dpmr_rx.c").exists() else ""
    ok(len(re.findall(r"\bvoc_link_listen\(", prx)) == 1, "dpmr_rx.c: voc_link_listen() in dpmr_rx_want() only")
    ok(len(re.findall(r"\bvoc_link_listen\(", body(prx, "dpmr_rx_want"))) == 1,
       "dpmr_rx_want(): sets and lets go of the listener")

    # -- Open705's test FPGA: refused until the operator allows it on the screen
    ok(re.search(r"int why\s*=\s*!tx_enabled\s*\?\s*TXG_TX_OFF\b.*?:\s*test_fpga\s*&&\s*!test_fpga_ok\s*\?\s*TXG_TEST_FPGA\b",
                 may_key, flags=re.S) is not None,
       "tx_guard_may_key(): the test FPGA refuses (TXG_TEST_FPGA), after Transmit OFF, for every source")
    ok(re.search(r"static volatile uint8_t test_fpga\s*;", guard) is not None
       and re.search(r"static volatile uint8_t test_fpga_ok\s*;", guard) is not None,
       "tx_guard.c: not on the test FPGA and not allowed at power-on (0)")
    ok(re.search(r"test_fpga\s*=\s*test_fpga_ok\s*=\s*0\s*;", body(guard, "tx_guard_init")) is not None,
       "tx_guard_init(): the test FPGA's allowance gone")
    ok(re.search(r"test_fpga_ok\s*=\s*0\s*;", body(guard, "tx_guard_test_fpga")) is not None,
       "tx_guard_test_fpga(): asked again every time the radio goes onto it")
    allow = body(guard, "tx_guard_test_fpga_allow")
    m = re.search(r"if\s*\(\s*!test_fpga\s*\|\|\s*st\.keyed\s*\|\|\s*st\.ptt\s*\)\s*return\s*-1\s*;", allow)
    ok(m is not None and allow.find("test_fpga_ok = 1") > m.end(),
       "tx_guard_test_fpga_allow(): not with the transmitter keyed or the PTT held")
    for p, s in files.items():
        rel = p.relative_to(root).as_posix()
        if rel != "drivers/tx_guard.c":
            ok(not re.search(r"\btest_fpga_ok\b", s), "%s touches test_fpga_ok" % rel)
        if rel not in ("app/menu_ui.c", "drivers/tx_guard.c", "app/tx_enable.c"):
            ok(not re.search(r"tx_guard_test_fpga_allow\(\s*[^0)\s]", s),
               "%s allows transmit on the test FPGA (the screen's menu only)" % rel)
    # ... and, in an app, the operator's answer in ShackBox carried by the
    # hand-over (#109 A1, Bruce 2026-12-23): tx_enable.c allows it only in
    # tx_enable_fpga_carried, only with TX_CARRY_FPGA and the test FPGA
    # refused; Transmit ON only in tx_enable_load_carried, after
    # tx_enable_load's OFF, only with TX_CARRY_ON; both called only by the
    # app kit, with what handover_tx_take found (which wipes it: once);
    # ShackBox writes it only at START (apps.c), from tx_enable_carry
    te = files.get(root / "app/tx_enable.c", "")
    fc = body(te, "tx_enable_fpga_carried")
    ok(len(re.findall(r"tx_guard_test_fpga_allow\(", te)) == 1 and "tx_guard_test_fpga_allow(1)" in fc
       and re.search(r"\(carried & TX_CARRY_FPGA\)\s*&&\s*tx_guard_test_fpga_state\(\)\s*==\s*TXG_FPGA_REFUSED\s*&&"
                     r"\s*tx_guard_test_fpga_allow\(1\)", fc) is not None,
       "tx_enable.c: the test FPGA allowed only in tx_enable_fpga_carried, only with TX_CARRY_FPGA")
    lc = body(te, "tx_enable_load_carried")
    # a code plug channel in ShackBox: ON only in an app told of it
    # (app/cp_kit.c, called just before: tx_guard.h)
    ok(re.search(r"tx_enable_load\(s\);\s*"
                 r"if\s*\(\(carried & TX_CARRY_ON\)\s*&&\s*\(!\(carried & TX_CARRY_CP\)\s*\|\|\s*!tx_guard_cp_vfo\(\)\)\)\s*"
                 r"tx_guard_set_enabled\(1\);\s*\}$", lc)
       is not None and len(re.findall(r"tx_guard_set_enabled\(1\)", te)) == 1,
       "tx_enable.c: Transmit ON at a start only in tx_enable_load_carried, after OFF, only with TX_CARRY_ON, and "
       "from a code plug channel only with the channel known")
    for p, s in files.items():
        rel = p.relative_to(root).as_posix()
        if rel not in ("apps/kit/app_kit.c", "app/tx_enable.c", "app/tx_enable.h"):
            ok(not re.search(r"\btx_enable_load_carried\b", s), "%s takes a carried Transmit (the app kit only)" % rel)
        # (fpga_start.c with what its caller gives: 0 from main.c, below)
        if rel not in ("app/fpga_start.c", "app/tx_enable.c", "app/tx_enable.h"):
            ok(not re.search(r"\btx_enable_fpga_carried\b", s), "%s takes a carried TX on Test FPGA (fpga_start.c only)" % rel)
        if rel not in ("app/apps.c", "lib/handover.c", "lib/handover.h"):
            ok(not re.search(r"\bhandover_set_tx\b", s), "%s writes the hand-over's transmit state (START only)" % rel)
        if rel not in ("apps/kit/app_kit.c", "lib/handover.c", "lib/handover.h"):
            ok(not re.search(r"\bhandover_tx_take\b", s), "%s takes the hand-over's transmit state (the app kit only)" % rel)
    kit = files.get(root / "apps/kit/app_kit.c", "")
    ok(re.findall(r"\btx_carried\s*=[^=][^;]*;", kit) == ["tx_carried = handover_tx_take(HANDOVER);"]
       and "tx_enable_load_carried(&s, tx_carried)" in body(kit, "card_ready")
       and "tx_enable_load(" not in kit,
       "app_kit.c: Transmit from the hand-over once, as tx_enable_load_carried (OFF otherwise)")
    dk = body(kit, "dsp_task")
    fs = files.get(root / "app/fpga_start.c", "")
    fsb = body(fs, "fpga_start")
    ok(re.findall(r"\bfpga_start\([^;]*;", dk) == ["fpga_start(fpga_choice_now, fpga, prog, tx_carried, &note);"]
       and "dsp_start(" not in kit
       and 0 <= fsb.find("tx_guard_test_fpga(1)") < fsb.find("dsp_start(ours") < fsb.find("tx_enable_fpga_carried(carried)"),
       "app_kit.c, fpga_start.c: the carried allowance only after the test FPGA is refused and started")
    ok(re.findall(r"\bhandover_set_tx\([^;]*;", files.get(root / "app/apps.c", ""))
       == ["handover_set_tx(HANDOVER, carry);"]
       and re.findall(r"\bcarry\s*(?:=(?!=)|[|&^+-]=)[^;]*;", files.get(root / "app/apps.c", ""))
       == ["carry = tx_enable_carry();", "carry &= ~TX_CARRY_ON;"],
       "apps.c: the hand-over's transmit state is ShackBox's own (tx_enable_carry) at START, or less")
    # Transmit ON never carried to an app that does not read the code
    # plug's locks (app_image.h APP_K_CP) while there are some
    ok(re.search(r"if\s*\(\(carry & TX_CARRY_CP\)\s*&&\s*!\(e\.knows & APP_K_CP\)[^{]*\{\s*carry &= ~TX_CARRY_ON;",
                 files.get(root / "app/apps.c", "")) is not None,
       "apps.c: no Transmit ON for an app that does not know the code plug's locks")
    tk = body(files.get(root / "lib/handover.c", ""), "handover_tx_take")
    ok(0 <= tk.find("t.tx = 0;") < tk.find("reseal(&t);") < tk.find("memcpy(h, &t"),
       "handover_tx_take(): the transmit state wiped from the block: taken once")
    m = re.search(r"case F_FPGA_TX:(.*?)\n\s*break;\n\s*default:", fo, flags=re.S)
    ok(m is not None and not re.search(r"radio_tx_ask|radio_want_tx|tx_guard_may_key|rf_dac|tx_on", m.group(1)),
       "menu: F_FPGA_TX only sets the allowance")
    main_c = strip_comments((root / "app/main.c").read_text())
    ok(re.findall(r"\bfpga_start\([^;]*;", main_c) == ["fpga_start(fpga_choice_now, fpga, prog, 0, &note) == DSP_OK;"]
       and "dsp_start(" not in main_c, "main.c: the radio started by fpga_start() only, with nothing carried")
    # The review of 2026-12-26 (H2): dsp_start goes on with the image flash's
    # design when the card's does not configure, and says DSP_OK. So it says
    # which one the FPGA took (@given, fpga_either.h), and fpga_start.c
    # believes nothing of ours without it (tests/test_fpga_start.c runs it)
    either = strip_comments((root / "drivers/fpga_either.h").read_text())
    ok(re.search(r"int e = config\(n, img\);\s*\*given = img && e == DSP_OK;", either) is not None
       and len(re.findall(r"\*given\s*=", either)) == 1, "fpga_either(): given only if the FPGA took the image given")
    dst = body(strip_comments((root / "drivers/dsp.c").read_text()), "dsp_start")
    ok("e = fpga_either(dsp_fpga_config, fpga, &n, given, fpga_fell);" in dst and "dsp_fpga_config(&" not in dst
       and re.findall(r"\*given\s*=[^=][^;]*;", dst) == ["*given = 0;"], "dsp_start(): says which design the FPGA took")
    ok(re.search(r"ok = e == DSP_OK && given;\s*if \(!ok\) \{[^}]*tx_guard_test_fpga\(0\);\s*\} else \{\s*radio_fpga_ours = 1;"
                 r"\s*if \(\(release = fpga_choice_started_release\(", fsb) is not None
       and re.findall(r"\bradio_fpga_ours\s*=[^=][^;]*;", fsb) == ["radio_fpga_ours = 0;", "radio_fpga_ours = 1;"],
       "fpga_start(): ours only if the FPGA took it and the radio started; else stock's")
    for p, s in files.items():
        rel = p.relative_to(root).as_posix()
        if rel not in ("app/fpga_start.c", "drivers/radio.c", "remote/dsp_cmd.c", "sim/sim_main.c"):
            ok(not re.search(r"\bradio_fpga_ours\s*=(?!=)", s), "%s says our FPGA runs (fpga_start.c only)" % rel)
        if rel not in ("app/fpga_start.c", "drivers/dsp.c", "drivers/dsp.h"):
            ok(not re.search(r"\bdsp_start\(", s), "%s starts the radio (fpga_start.c only)" % rel)
    ok("tx_guard_test_fpga(1)" in body(dsp, "cmd_fpga") and "tx_guard_test_fpga(0)" in body(dsp, "cmd_fpga"),
       "console fpga: the test FPGA refused when the radio goes onto it, cleared off it")

    # -- the release's FPGA design (Bruce, 2026-12-26): nothing asked on it.
    # tx_guard alone compares size and SHA-256 with its pin; only
    # fpga_choice_started_release tells it, only after a hash of the image,
    # and only app/main.c and the app kit call that: after the test FPGA is
    # refused, for the image they loaded, hashed before the radio starts on
    # it and again after
    rel_b = body(guard, "tx_guard_release_fpga")
    ok(re.search(r"if\s*\(!test_fpga\s*\|\|\s*!tx_guard_is_release_fpga\(size, sha256\)\)\s*return 0;\s*release_fpga = 1;", rel_b)
       is not None and len(re.findall(r"\brelease_fpga\s*=\s*1\b", guard)) == 1,
       "tx_guard.c: the release's design only for its own size and hash, only on the test FPGA")
    isrel = body(guard, "tx_guard_is_release_fpga")
    ok(re.search(r"if\s*\(!sha256\)\s*return 0;\s*return \(size == TXG_RELEASE_FPGA_SIZE && fpga_pin\(pin, sha256\)\)\s*\|\|\s*"
                 r"\(size == TXG_U7_FPGA_SIZE && fpga_pin\(u7, sha256\)\)\s*\|\|\s*"
                 r"\(size == TXG_PREV_FPGA_SIZE && fpga_pin\(prev, sha256\)\);", isrel) is not None
       and re.search(r"pin\[\] = TXG_RELEASE_FPGA_SHA256, u7\[\] = TXG_U7_FPGA_SHA256, prev\[\] = TXG_PREV_FPGA_SHA256;", isrel) is not None
       and "for (int i = 0; i < 32; i++)" in body(guard, "fpga_pin"),
       "tx_guard_is_release_fpga(): each design's own size, then all 32 bytes of its own pin")
    ok(re.search(r"release_fpga = 0;\s*test_fpga = running != 0;", body(guard, "tx_guard_test_fpga")) is not None
       and "release_fpga = 0;" in body(guard, "tx_guard_init"),
       "tx_guard_test_fpga(): another design loaded is not the release's")
    fch = files.get(root / "app/fpga_choice.c", "")
    started = body(fch, "fpga_choice_started_release")
    ok(re.search(r"if\s*\(!before[^;]*return 0;\s*sha256\(data, size, sha\);\s*return tx_guard_release_fpga\(size, sha\);", started)
       is not None, "fpga_choice_started_release(): hashed again, and only if it was the release's before the start")
    for p, s in files.items():
        rel = p.relative_to(root).as_posix()
        if rel not in ("drivers/tx_guard.c", "drivers/tx_guard.h", "app/fpga_choice.c"):
            ok(not re.search(r"\btx_guard_release_fpga\b", s), "%s says the release's FPGA runs (fpga_choice.c only)" % rel)
        if rel not in ("app/fpga_start.c", "app/fpga_choice.c", "app/fpga_choice.h"):
            ok(not re.search(r"\bfpga_choice_started_release\b", s), "%s starts on the release's FPGA (fpga_start.c only)" % rel)
    for what, t in (("fpga_start.c", fs),):
        i = [t.find(w) for w in ("tx_guard_test_fpga(1)", "release = fpga_choice_is_release(ours->data, ours->size);",
                                 "dsp_start(ours, prog, &given)", "release = fpga_choice_started_release(ours->data, ours->size, release)")]
        ok(0 <= i[0] < i[1] < i[2] < i[3] and t.count("fpga_choice_started_release(") == 1,
           "%s: refused, hashed, started, hashed again, then the release's" % what)
    tryb = body(dsp, "cmd_fpga")
    ok(0 <= tryb.find("tx_guard_test_fpga(1)") < tryb.find("fpga_test_config("),
       "console fpga try: refused before another design is configured")

    # -- Transmit remembered (Bruce, 2026-12-26): from the settings' byte
    # only in tx_enable_remember, only at ShackBox's own start, the last of
    # what tx_guard is told there; the byte is never an older file's 1
    ok(re.search(r"^\{\s*tx_guard_set_enabled\(tx_guard_enabled_of\(s->tx_enable\)\);\s*\}$",
                 body(te, "tx_enable_remember").strip()) is not None,
       "tx_enable_remember(): the byte through tx_guard_enabled_of, nothing else")
    ok(re.search(r"^\{\s*return saved == TXG_SAVED_ON;\s*\}$", body(guard, "tx_guard_enabled_of").strip()) is not None,
       "tx_guard_enabled_of(): exactly TXG_SAVED_ON")
    m = re.search(r"#define\s+TXG_SAVED_ON\s+0x([0-9A-Fa-f]{2})\b", (root / "drivers/tx_guard.h").read_text())
    ok(m is not None and int(m.group(1), 16) not in (0, 1, 0xFF), "tx_guard.h: TXG_SAVED_ON is no value older files hold")
    ok(re.search(r"s->tx_enable = tx_guard_enabled\(\) && tx_guard_touched_within\(TX_ENABLE_HAND_MS\) \? TXG_SAVED_ON : 0;",
                 body(te, "tx_enable_toggle")) is not None and te.count("TXG_SAVED_ON") == 1,
       "tx_enable_toggle(): saves TXG_SAVED_ON only for a hand on the radio, else 0")
    ok(re.findall(r"\bweb_ptt_start\([^;]*;", files.get(root / "app/menu_ui.c", "")) ==
       ["web_ptt_start(s.web_ptt == WEB_PTT_ON && menu_ui_by_hand());"]
       and re.search(r"^\{\s*return tx_guard_touched_within\(TX_ENABLE_HAND_MS\);\s*\}$",
                     body(files.get(root / "app/menu_ui.c", ""), "menu_ui_by_hand").strip()) is not None,
       "menu: Web PTT turned on for this start by a hand on the radio only")
    menu = files.get(root / "app/menu_ui.c", "")
    ok(re.search(r"if \(menu_ui_by_hand\(\)\)\s*m630_set\(1\);", body(menu, "m630_yes")) is not None
       and len(re.findall(r"\bm630_set\(1\)", menu)) == 1
       and re.search(r"else if \(menu_ui_by_hand\(\)\)\s*ask_tall\(tr\(STR_MENU_M630_WARN\)", menu) is not None,
       "menu: 630 m Transmit turned on by a hand on the radio, its warning first")
    ok(sorted((f.name, c) for f, t in files.items() for c in re.findall(r"\btx_guard_set_630m\([^;{]*;", t)
              if f.name not in ("tx_guard.h", "tx_guard.c"))
       == [("main.c", "tx_guard_set_630m(s.m630_on == TXG_630M_SAVED_ON);"), ("menu_ui.c", "tx_guard_set_630m(on);")],
       "630 m Transmit is set by its row and the settings alone")
    # the owner's country (#225): one caller, after the question, both touches
    # a hand's on the radio; tx_guard has the rest of the rule itself
    ok(sorted((f.name, len(re.findall(r"\btx_guard_choose_region\b", strip_comments(t)))) for f, t in files.items()
              if f.name not in ("tx_guard.h", "tx_guard.c") and "tx_guard_choose_region" in strip_comments(t)) == [("menu_ui.c", 1)]
       and re.search(r"if \(!menu_ui_by_hand\(\) \|\| tx_guard_choose_region\(plan_to\)\) \{\s*menu_ui_note\([^;]*;\s*return;",
                     body(menu, "plan_yes")) is not None
       and len(re.findall(r"\bplan_yes\b", menu)) == 2
       and "ask_tall(t, tr(STR_MENU_PLAN_YES), plan_yes, 232);" in body(menu, "on_plan")
       and re.search(r"if \(first == MNR_PICK\) \{\s*plan_pick\(\);", menu) is not None,
       "menu: the owner's country chosen by a hand on the radio, asked first, from that row only")
    offer = body(guard, "tx_guard_region_offer")
    ok(re.search(r"^\{\s*if \(radio_jp \|\| tx_enabled \|\| tx_guard_held\(\) != TXG_HOLD_NONE\)\s*return -1;"
                 r"\s*if \(radio_plan != TXG_REGION_NARROW && !tx_guard_plan_within\(r, radio_plan\) &&"
                 r"\s*!\(radio_plan == TXG_REGION_US && r == TXG_REGION_CA\)\)\s*return -1;",
                 strip_comments(offer).strip()) is not None
       and re.search(r"^\{\s*if \(tx_guard_region_offer\(r\)\)\s*return -1;", body(guard, "tx_guard_choose_region").strip()) is not None,
       "tx_guard_choose_region(): never a J radio, with Transmit ON or the region held, nor past a known code's plan but a US radio's to Canada's (60 m)")
    ok(re.search(r"if \(menu_ui_by_hand\(\)\)\s*m4_set\(tx_guard_4m_code\(\)\);", body(menu, "m4_yes")) is not None
       and len(re.findall(r"\bm4_set\((?!0\)|int )", menu)) == 1
       and re.search(r"else if \(!TX_GUARD_4M_CHECKED\)\s*menu_ui_note\([^;]*;\s*else if \(menu_ui_by_hand\(\)\)\s*"
                     r"ask_tall\(tr\(STR_MENU_M4_WARN\)", menu) is not None,
       "menu: 4 m Transmit turned on by a hand on the radio, its warning first, never while locked")
    ok(sorted((f.name, c) for f, t in files.items() for c in re.findall(r"\btx_guard_set_4m\([^;{]*;", t)
              if f.name not in ("tx_guard.h", "tx_guard.c"))
       == [("main.c", "tx_guard_set_4m(s.m4_on);"), ("menu_ui.c", "tx_guard_set_4m(code);")],
       "4 m Transmit is set by its row and the settings alone")
    kit = files[next(f for f in files if f.name == "app_kit.c")]
    ok("mod_usb = s.mod_in == MOD_IN_SAVED_USB;" in body(kit, "card_ready") and "screen_note(" in kit,
       "app_kit.c: a card app started with MOD Input at USB says that its PTT sends the microphone (#280)")
    ok(not [f.name for f, t in files.items() if "/apps/" in f.as_posix() and re.search(r"\bmod_in_(load|set|unlock)\(", t)],
       "no card app takes MOD Input over: only the note")
    ok(sorted((f.name, c) for f, t in files.items() for c in re.findall(r"\btx_guard_set_class\([^;{]*;", t)
              if f.name not in ("tx_guard.h", "tx_guard.c"))
       == [("app_kit.c", "tx_guard_set_class(s.us_class);"),     # a card app, from the settings at its start (#280)
           ("main.c", "tx_guard_set_class(s.us_class);"), ("menu_ui.c", "tx_guard_set_class(c);")]
       and re.search(r"if \(!menu_ui_by_hand\(\)\)\s*return;\s*tx_guard_set_class\(c\);", body(menu, "on_class")) is not None,
       "the US licence class is set by its picker, by hand, and the settings alone")
    ok(re.search(r"#ifndef TX_GUARD_4M_CHECKED\s*#define TX_GUARD_4M_CHECKED 0\s*#endif",
                 (root / "drivers/tx_guard.h").read_text()) is not None, "4 m is locked until its bench check")
    ok(re.search(r"#ifndef TX_GUARD_60M_CHECKED\s*#define TX_GUARD_60M_CHECKED 0\s*#endif",
                 (root / "drivers/tx_guard.h").read_text()) is not None
       and not [f.name for f, t in files.items() if f.name != "tx_guard.h" and re.search(r"#\s*(define|undef)\s+TX_GUARD_60M_CHECKED", t)]
       and "TX_GUARD_60M_CHECKED" not in re.sub(r"(?m)^(#|export TEST_SRC_).*$", "", (root / "Makefile").read_text()),
       "60 m (Canada's plan) is locked until its bench check, in every build")
    ok(sorted((f.name, c) for f, t in files.items() for c in re.findall(r"\btx_guard_bench60m\([^;{]*?\)\)? ?[;{]", strip_comments(t))
              if f.name not in ("tx_guard.h", "tx_guard.c"))
       == [("dsp_cmd.c", "tx_guard_bench60m((int)pct, remote_local())) {")],
       "the 60 m bench check is started by the console's command alone, which says whether it is the USB one")
    ok(sorted((f.name, c) for f, t in files.items() for c in re.findall(r"\btx_guard_bench630m\([^;{]*?\)\)? ?[;{]", strip_comments(t))
              if f.name not in ("tx_guard.h", "tx_guard.c"))
       == [("dsp_cmd.c", "tx_guard_bench630m((int)pct, remote_local())) {")],
       "the 630 m bench check is started by the console's command alone, which says whether it is the USB one")
    ok(sorted((f.name, c) for f, t in files.items() for c in re.findall(r"\btx_guard_set_ssb_edges\([^;{]*;", strip_comments(t))
              if f.name not in ("tx_guard.h", "tx_guard.c"))
       == [("radio.c", "tx_guard_set_ssb_edges(tx_lo, tx_hi);")]
       and "tx_guard_set_ssb_edges(tx_lo, tx_hi);" in body(files[next(f for f in files if f.name == "radio.c")], "filter_words"),
       "SSB's TX bandwidth for 60 m is told by radio.c's filter_words, from the word it sends")
    ok(re.search(r"tx_guard_set_enabled\(0\);\s*\}$", body(te, "tx_enable_load").strip()) is not None,
       "tx_enable_load(): Transmit OFF, last")
    ok(sorted(re.findall(r"tx_guard_set_enabled\([^;]*\);", te)) ==
       ["tx_guard_set_enabled(!tx_guard_enabled());", "tx_guard_set_enabled(0);", "tx_guard_set_enabled(1);",
        "tx_guard_set_enabled(tx_guard_enabled_of(s->tx_enable));"],
       "tx_enable.c: the switch set in its four places only")
    cr = body(main_c, "card_ready")
    at = cr.find("tx_enable_remember(&s);")
    ok(at >= 0 and main_c.count("tx_enable_remember(") == 1 and
       all(0 <= cr.find(w) < at for w in ("tx_guard_set_tot(", "tx_guard_load_region(", "tx_enable_load(&s);", "duplex_load(&s);",
                                          "txfreq_load(&s);", "cp_tune_load(", "tx_guard_set_bcl("))
       and re.search(r"restarting = upd_run_start\(\);\s*if \(!restarting\) \{\s*settings_get\(&s\);\s*"
                     r"tx_enable_remember\(&s\);", cr) is not None and cr.count("restarting =") == 1,
       # (this pinned it before dsp_files_load, so before the update's start
       # work: an old version is not put back while Transmit is ON, so with ON
       # saved three bad starts never brought it back: the review, H1)
       "main.c card_ready(): Transmit as left once the rest is loaded and the update's start work is over, "
       "not when it restarts the radio")
    # ... and an online update's job and a key-up shut each other out: the
    # hold first, then the look for RF on; tx_guard refuses every source; a
    # key-up under way when the hold came (tx_retune) looks again
    for rel, op, fn in (("app/upd_run.c", "UPR_CHECK", "begin_job"), ("app/update_cmd.c", "OP_CHECK", "run_job")):
        rj = body(files.get(root / rel, ""), fn)
        ok(re.search(r"if \(op != " + op + r"\) \{\s*tx_guard_card_work\(1\);\s*vTaskDelay\(pdMS_TO_TICKS\(20\)\);\s*"
                     r"if \(radio_tx\.on \|\| tx_guard_keyed_now\(\)\) \{\s*tx_guard_card_work\(0\);[^}]*return [^}]*;\s*\}", rj)
           is not None and 0 <= rj.find("tx_guard_card_work(1)") < rj.find("xTaskCreate("),
           "%s %s(): no job on the card with RF on, no RF during one" % (rel, fn))
    # upd_run.c: DOWNLOAD goes on in the background: the hold is let go in
    # end_job alone (begin_job's refusals apart), and that only once the
    # job's task is done
    ur = files.get(root / "app/upd_run.c", "")
    ok(ur.count("tx_guard_card_work(0)") == body(ur, "begin_job").count("tx_guard_card_work(0)") + 1 and
       "tx_guard_card_work(0)" in body(ur, "end_job") and ur.count("end_job()") == 2 and
       re.search(r"while \(job\.busy\)\s*its_turn\(\);\s*return end_job\(\);", body(ur, "run_job")) is not None and
       re.search(r"if \(job\.busy\)\s*return;\s*in_back = 0;\s*r = end_job\(\);", body(ur, "upd_run_poll")) is not None,
       "app/upd_run.c: no RF until the download's task is done")
    ok(re.search(r": card_work \|\| leaving \|\| switching_off \? TXG_CARD_WORK", may_key) is not None
       and may_key.find("card_work || leaving || switching_off ?") < may_key.find("held_since_start("), "tx_guard_may_key(): an update at work refuses every source")
    tpb = body(strip_comments((root / "drivers/radio.c").read_text()), "tx_poll")
    ok(re.search(r"why == TXG_OK && tx_guard_card_working\(\)\) \{[^}]*why = TXG_CARD_WORK;", tpb) is not None
       and tpb.find("!tx_retune(tx_hz)") < tpb.find("tx_guard_card_working()") < tpb.find("tx_guard_keyed(1)"),
       "tx_poll(): an update begun while the LO was tuned: refused before anything is keyed")
    for p, s in files.items():
        rel = p.relative_to(root).as_posix()
        if rel not in ("app/upd_run.c", "app/update_cmd.c", "drivers/tx_guard.c", "drivers/tx_guard.h"):
            ok(not re.search(r"\btx_guard_card_work\((?!0\))", s) and (rel == "rtos/remote_task.c" or "tx_guard_card_work(" not in s),
               "%s says an update is at work (its two runners only; remote_task.c ends it)" % rel)
    # every way out of the program (docs/TX_WATCHDOG.md, "Leaving the
    # program"): the transmitter off and no key-up from before anything slow
    # on, and off once more when nothing can run after it
    def in_order(s, *w):
        at = [s.find(x) for x in w]
        return 0 <= at[0] and at == sorted(at) and len(set(at)) == len(at)
    src_of = {p.relative_to(root).as_posix(): s for p, s in files.items()}
    users = lambda pat: sorted(r for r, s in src_of.items() if re.search(pat, s))
    again = body(src_of["remote/restart.c"], "boot_again")
    ok(in_order(again, "tx_leave();", "load_boot(", "remote_leave_usb();", "wdt_stop();", '"cpsid if"', "radio_tx_force_off(0);",
                "dma_stop_all();", "mmu_off();", "tramp(")
       and re.search(r"if \(!h\) \{\s*tx_leave_over\(\);\s*return;\s*\}", again) is not None and again.count("return") == 1
       and re.search(r"__asm__ volatile\(\"cpsid if\"\);\s*radio_tx_force_off\(0\);", again) is not None,
       "restart.c boot_again(): off and held off before the load, given back if there is none, off again with interrupts off")
    leave_c = src_of.get("drivers/tx_leave.c", "")
    guard_c = src_of["drivers/tx_guard.c"]
    ok(body(leave_c, "tx_leave").strip("{} \n\t") == "leave(1);"
       and body(leave_c, "tx_leave_for_good").strip("{} \n\t") == "leave(TXG_LEAVE_FOR_GOOD);"
       and len(re.findall(r"\bswitching_off = ", guard_c)) == 2
       and "switching_off = 0;" in body(guard_c, "tx_guard_init")
       and re.search(r"return leaving \|\| switching_off;", body(guard_c, "tx_guard_leaving")) is not None,
       "tx_leave_for_good(): nothing but a new start takes it back")
    ok(in_order(body(leave_c, "leave"), "tx_guard_leave(how);", "tx_guard_keyed_now() && ticks() - t < TX_LEAVE_MS * TICKS_PER_MS",
                "if (!tx_leave_wait())", "break;", "radio_tx_force_off(0);")
       and re.search(r"if \(cpsr & 0x80 \|\| xTaskGetSchedulerState\(\) != taskSCHEDULER_RUNNING\)\s*return 0;\s*vTaskDelay\(1\);\s*return 1;",
                     body(src_of["rtos/locks.c"], "tx_leave_wait")) is not None and "weak" not in src_of["rtos/locks.c"]
       and body(leave_c, "tx_leave_over").strip("{} \n\t") == "tx_guard_leave(0);",
       "tx_leave(): no key-up first, then the wait for the one that is on, then forced off")
    ok(users(r"\btx_guard_leave\(") == ["drivers/tx_guard.c", "drivers/tx_leave.c"]
       and users(r"\btx_leave_over\(") == ["drivers/tx_leave.c", "remote/restart.c"]
       and users(r"\btx_leave\(") == ["apps/kit/app_kit.c", "drivers/tx_leave.c", "remote/restart.c", "rtos/remote_task.c"]
       and users(r"\btx_leave_for_good\(") == ["app/main.c", "apps/kit/app_kit.c", "drivers/tx_leave.c", "rtos/remote_task.c"],
       "tx_leave.h: its callers only, and only restart.c gives transmit back")
    for rel in ("app/main.c", "apps/kit/app_kit.c"):
        off = body(src_of[rel], "app_switch_off")
        ok(re.match(r"\{?\s*tx_leave_for_good\(\);", off) is not None
           and re.search(r"vTaskSuspendAll\(\);\s*radio_tx_force_off\(0\);", off) is not None
           and in_order(off, "vTaskSuspendAll();", "radio_tx_force_off(0);", "watchdog_stop();", "log_card_save_all(", "charge_off_run();"),
           "%s app_switch_off(): the transmitter off first, and again once nothing watches it, before the card" % rel)
    # charging while off (#143): the CPU stays awake, the radio does not
    co, pw = strip_comments((root / "drivers/charge_off.c").read_text()), strip_comments((root / "drivers/power.c").read_text())
    ok(in_order(body(co, "charge_off_run"), "power_off();", "power_dark();", "pins_irq_off();", "dma_stop_all();", "while (")
       and re.search(r"\b(radio|tx_guard|gen_tx|sublink|dsp|power_rails)_\w*\(", co) is None,
       "charge_off.c: the radio dark and interrupts off before its loop, and nothing of the radio in it")
    ok(re.match(r"\{?\s*radio_tx_force_off\(0\);", body(pw, "power_dark")) is not None
       and "P7 &= ~PWRS;" in body(pw, "power_dark")
       and in_order(body(pw, "power_off"), "power_dark();", "power_standby(0);"),
       "power.c power_dark(): the transmitter off first, then the rails; power_off() goes by it")
    rt, kp = src_of["rtos/remote_task.c"], body(src_of["apps/kit/app_kit.c"], "card_poll")
    ok(in_order(body(rt, "leaving"), "tx_leave();", "settings_save();", "gps_off_wait(", "app_leaving();")
       and in_order(kp, "tx_leave();", "app_leaving();", "start_boot_home();"),
       "leaving(), the kit's way back: the transmitter off before the seconds they take")
    ok(in_order(body(rt, "cmd_hang"), "if (!remote_local())", 'remote_may_leave("hang")', "tx_leave_for_good();", '"cpsid if"',
                "radio_tx_force_off(0);", "for (;;)"),
       "hang irq: from USB, not while transmitting, the transmitter off before nothing watches it")
    rec = body(src_of["rtos/watchdog.c"], "recover_main")
    ok(in_order(rec, "radio_tx_force_off(0);", "wdt_stop();", "irq_stop();", "start_boot(text);", "RAM_BOOT)();")
       and re.search(r"radio_tx_force_off\(0\);\s*dma_stop_all\(\);\s*mmu_off\(\);\s*\(\(void \(\*\)\(void\)\)RAM_BOOT\)\(\);", rec) is not None,
       "watchdog.c recover_main(): off before anything else, and again before BOOT.BIN in RAM")
    ok(users(r"\(void \(\*\)\(void\)\)\s*[\w(>-]+\)\(\)") == ["boot/main.c", "rtos/watchdog.c"]
       and users(r"\btramp\(") == ["remote/restart.c"] and users(r"\bboot_again\(") == ["remote/restart.c"]
       and users(r"\brecover_main\(") == ["rtos/watchdog.c"]
       and users(r"(?<!static void )\bapp_switch_off\(") == ["app/main.c", "apps/kit/app_kit.c", "rtos/remote_task.c"],
       "no other way out of the program than those of TX_WATCHDOG.md")
    ton, tpo = body(src_of["drivers/radio.c"], "tx_on"), body(src_of["drivers/radio.c"], "tx_poll")
    first = ton.find("if (tx_guard_leaving())")
    ok(re.search(r"if \(tx_guard_leaving\(\)\) \{\s*tx_cut = 1;\s*return;\s*\}", ton) is not None and ton.count("tx_guard_leaving()") == 3
       and all(first < ton.find(w) for w in ("cmd(", "pin_set(", "rf_dac(", "rf_frame(", "delay_ms(", "sub_tx = 1"))
       and ton.rfind("tx_guard_leaving()") < ton.find("rf_dac(RF_DAC2, 0, radio_tx.fidv)")
       and 0 <= tpo.find("tx_guard_keyed(1);") < tpo.find("tx_on();")
       and re.search(r"if \(tx_guard_leaving\(\) && !tx_cut\) \{[^}]*tx_cut = 1;\s*\}", tpo) is not None,
       "radio.c: a key-up on its way when the program ends touches no line, or sends nothing; one that is on is cut")
    # "dsp fpga" loads stock's design under the radio: as "fpga try"
    dfp = body(dsp, "fpga_begin")
    i = [dfp.find(w) for w in ("radio_hold = 1;", "if (radio_tx.on || (!radio_held && radio.rx)) {", "return 0;",
                               "radio_fpga_ours = 0;", "tx_guard_test_fpga(1);", "return 1;")]
    ok(0 <= i[0] and i == sorted(i) and dsp.count("dsp_fpga_config(") == 1 and "dsp_fpga_config(" in body(dsp, "fpga")
       and re.findall(r"\bfpga\(\)", body(dsp, "cmd_dsp")) == ["fpga()"] * 2
       and re.search(r"if \(!fpga_begin\(\"fpga\"\)\)\s*return CMD_OK;\s*fpga\(\);", body(dsp, "cmd_dsp")) is not None
       and re.search(r"if \(!fpga_begin\(\"up\"\)\)\s*return CMD_OK;\s*dsp_pins\(\);\s*show_pins\(\);\s*if \(fpga\(\)", body(dsp, "cmd_dsp")) is not None,
       "dsp fpga, dsp up: the receiver off, not while transmitting, our formats and the trust off, then the load")
    # the dials' turns read while the encoders settled are nobody's touch
    for what, t in (("main.c", body(main_c, "gui_task")), ("app_kit.c", body(kit, "gui_task"))):
        at = t.find("input_dials_drop();")
        ok(0 <= at < t.find("for (;;)", at) and t.count("input_dials_drop();") == 1 and "for (;;)" not in t[:at]
           and "show_input(" not in t[:at] and "input_get(" not in t[:at],
           "%s gui_task(): the dials' first counts dropped before any input is read" % what)
    for p, s in files.items():
        rel = p.relative_to(root).as_posix()
        if rel not in ("app/main.c", "app/tx_enable.c", "app/tx_enable.h", "sim/sim_main.c"):
            ok(not re.search(r"\btx_enable_remember\b", s), "%s turns Transmit on from the settings (main.c only)" % rel)
        if rel not in ("drivers/tx_guard.h", "drivers/tx_guard.c", "app/tx_enable.c", "rtos/settings.c"):
            ok(not re.search(r"\bTXG_SAVED_ON\b", s), "%s names TXG_SAVED_ON (tx_enable.c only)" % rel)
        if rel != "app/tx_enable.c":
            ok(not re.search(r"->tx_enable\s*=(?!=)|\.tx_enable\s*=(?!=)(?!\s*0;)", s), "%s writes the Transmit byte" % rel)
    sett = strip_comments((root / "rtos/settings.c").read_text())
    # (until the second review of 2026-12-26 only a damaged file held ON back:
    # the older file brought it back once the newer one was gone)
    sl, sv = body(sett, "settings_load"), body(sett, "settings_save")
    ok(re.search(r"if \(left_on\(&s\) && !\(says_on\[0\] && says_on\[1\]\)\) \{[^}]*s\.tx_enable = 0;\s*\}", sl) is not None
       and re.search(r"says_on\[i\] = n > \(int\)offsetof\(struct settings, tx_enable\) &&", sl) is not None
       and sl.count("says_on[") == 3 and sv.count("fat_write(") == 2
       and re.search(r"to \^= 1;\s*if \(says_on\[to\] != left_on\(&s\)\) \{", sv) is not None,
       "settings.c: Transmit ON at a start only with both files saying so; its change written to both")
    ok(re.search(r"return s->tx_enable == TXG_SAVED_ON;", body(sett, "left_on")) is not None
       and sett.count("TXG_SAVED_ON") == 1 and "s.tx_enable = 0;" in body(sett, "settings_copy_load"),
       "settings.c: a damaged settings file, or a copy loaded, never leaves Transmit ON")
    # no touch is asked for to key, nor to go on (Bruce, 2026-12-29): the
    # checks before a key-up never look at the operator's touches
    ok("auto_check(" not in may_key and "auto_check(" in mky, "tx_guard_may_key(): the automatic sources' own checks apart")
    for fn in ("key_why", "tx_guard_may_key", "auto_check", "sweep_check", "tx_guard_raw_ok", "tx_guard_raw_why"):
        ok(not re.search(r"\bau\.hand\b|tx_guard_hand\(|TXG_NO_OPERATOR|touched_within|idle_ms|idle_stop|\bau\.tries\b", body(guard, fn)),
           "%s(): asks for a touch" % fn)
    ok(re.findall(r"\bau\.hand\s*=(?!=)[^;]*;", guard) == ["au.hand = 1;", "au.hand = 0;"]
       and "au.hand = 1;" in body(guard, "tx_guard_operator") and "au.hand = 0;" in body(guard, "tx_guard_init")
       and re.search(r"static volatile struct \{[^}]*\bint hand;", guard) is not None,
       "tx_guard.c: a hand on the radio only by tx_guard_operator(), none at power-on (.bss) nor tx_guard_init")
    ok("au.hand &&" in body(guard, "tx_guard_touched_within") and "au.hand ?" in body(guard, "tx_guard_idle_ms")
       and "tx_enabled" in body(guard, "tx_guard_raw_ok"),
       "tx_guard.c: nothing armed and no idle time before the first touch; no raw write with Transmit OFF")
    for p, s in files.items():
        rel = p.relative_to(root).as_posix()
        if rel not in ("app/main.c", "apps/kit/app_kit.c", "drivers/tx_guard.c", "drivers/tx_guard.h"):
            ok(not re.search(r"\btx_guard_operator\s*\(", s), "%s says a hand touched the radio (the panel's own input only)" % rel)
    for what, t in (("main.c", main_c), ("app_kit.c", kit)):
        ok(len(re.findall(r"\btx_guard_operator\(", t)) == 1 and
           re.search(r"!e\.from_start\)\s*tx_guard_operator\(\);", t) is not None,
           "%s: a touch only for the panel's input, not what is held since the start" % what)
    # what is held since the start keys nothing until let go
    ok(re.search(r"if \(why == TXG_OK && held_since_start\(src\)\)\s*why = TXG_HELD_START;", may_key) is not None,
       "tx_guard_may_key(): a PTT or key held since the start refused")
    gp = body(guard, "tx_guard_ptt")
    ok(re.search(r"if \(!st\.ptt_told\) \{\s*st\.ptt_told = 1;\s*st\.ptt_stuck = held != 0;", gp) is not None
       and re.search(r"if \(held && !st\.ptt && !st\.ptt_stuck\)\s*tx_guard_operator\(\);", gp) is not None
       and re.search(r"if \(!held\)\s*st\.ptt_stuck = 0;", gp) is not None,
       "tx_guard_ptt(): held when first told is no press, and no touch, until let go")
    radio_c = strip_comments((root / "drivers/radio.c").read_text())
    ok(re.search(r"if \(ptt_line_known\(&ptt_line\)\)\s*tx_guard_ptt\(ptt_down\);", body(radio_c, "tx_poll")) is not None
       and radio_c.count("tx_guard_ptt(") == 1
       and re.search(r"static struct ptt_line ptt_line = PTT_LINE_INIT;", radio_c) is not None
       and re.search(r"ptt_line_poll\(&ptt_line, v,", body(radio_c, "ptt_poll")) is not None,
       "radio.c: tx_guard told of the PTT only once its state since the start is known")
    pl = strip_comments((root / "drivers/ptt_line.h").read_text())
    ok(re.search(r"#define PTT_LINE_INIT \{ 0, 0, -1, 0 \}", pl) is not None, "ptt_line.h: not known at the start")
    rk = body(radio_c, "radio_key_poll")
    ok(0 <= rk.find("tx_guard_key(raw);") < rk.find("key_tx_want = 1"), "radio_key_poll(): tx_guard told of the key before BK-IN asks")
    btc = strip_comments((root / "drivers/bt.c").read_text())
    ok("ptt_line_fresh(&line, bt.on && bt.booted && bt.connected, bt.links," in body(btc, "bt_ptt")
       and "PTT_LINK_SETTLE_MS * TICKS_PER_MS" in body(btc, "bt_ptt"),
       "bt.c bt_ptt(): only once seen let go since the headset connected, this time")
    # every connect is a new number, before it counts as connected
    bth = body(btc, "handle")
    ok(len(re.findall(r"\bbt\.connected = 1;", btc)) == 2 and
       re.search(r"bt\.links\+\+;\s*bt\.ptt = 0;\s*bt\.connected = 1;", bth) is not None and
       re.search(r"if \(!bt\.connected\)\s*bt\.links\+\+;\s*bt\.connected = 1;", bth) is not None and
       re.search(r"bt\.link_events\+\+;\s*bt\.links\+\+;\s*bt\.ptt = 0;", bth) is not None,
       "bt.c handle(): each connect told (07, 16, a first 1E) counted")

    # -- Scout (MENU > MAPS > SCOUT) is receive only: its sources name no
    # transmit entry point, nor the FT8 transmitter or its lock
    scout = [p for p in files if p.name.startswith("scout") and p.parent.name == "app"]
    ok(len(scout) == 3, "Scout's three sources found (scout.c, scout_run.c, scout_ui.c): %d" % len(scout))
    for p in scout:
        ok(not re.search(r"\bradio_tx_\w+|\bradio_want_tx\b|\btx_guard_\w+|\bft8_tx_\w+|\bft8_cmd\b|"
                         r"\btx_enable_\w+|\bradio_tx\b|\bsbx_ft8_set_message\b", files[p]),
           "%s names a transmit entry point (Scout is receive only)" % p.relative_to(root))
    # -- instant replay: the receive path only
    rp = strip_comments((root / "app/replay.c").read_text())
    for pat in (r"\bradio_tx_ask\(", r"\bradio_want_tx\b", r"\bradio_tx_audio_source\(",
                r"\bradio_tx_audio_feed\(", r"\bplay_tx_put\(", r"\btx_guard_\w*\(", r"\bdsp_word\(",
                r"\bradio_tx_digital\b", r"\bradio_sub_\w+", r"\bradio_tx_hold\b", r"\bradio_want_dsp_flash\b"):
        ok(not re.search(pat, rp), "app/replay.c names %s" % pat)
    ok(re.search(r"radio_tx\.on", body(rp, "refusal")) is not None, "replay.c refusal(): not while transmitting")
    poll = body(rp, "replay_poll")
    ok(re.search(r"refusal\(\)", poll) is not None and "play_end(why)" in poll,
       "replay_poll(): a replay playing ends once it may not go on (transmitting)")
    ok(re.search(r"refusal\(\)", body(rp, "play_begin")) is not None, "replay.c play_begin(): asks refusal() first")
    rra = body(radio, "radio_replay_audio")
    ok(re.fullmatch(r"\{\s*cmd\(0x65000000u \| \(on \? 1u : 0u\)\);\s*\}", rra) is not None,
       "radio.c radio_replay_audio(): the 65 word and nothing else (69 is upstream's keyer's)")
    for p, s in files.items():
        rel = p.relative_to(root).as_posix()
        if rel not in ("app/replay.c", "app/vmem.c", "app/morse_play.c", "drivers/radio.c") and "sim" not in p.parts:
            ok(not re.search(r"\bradio_replay_audio\(", s), "%s sends the replay's 65 word" % rel)
    # voice memories play through the same line (app/vmem.c): the same
    # rules as replay.c's, refused and ended while transmitting
    vm = strip_comments((root / "app/vmem.c").read_text())
    ok(re.search(r"radio_tx\.on", body(vm, "refusal")) is not None, "vmem.c refusal(): not while transmitting")
    feed = body(vm, "play_feed")
    ok(re.search(r"refusal\(\)", feed) is not None and "play_end(why)" in feed,
       "vmem.c play_feed(): a clip playing ends once it may not go on (transmitting)")
    ok(re.search(r"refusal\(\)", body(vm, "play_begin")) is not None, "vmem.c play_begin(): asks refusal() first")
    dsp_rp = strip_comments((root / "dsp/replay.c").read_text())
    ok(re.search(r"if\s*\(\s*replay_on\s*&&\s*!transmitting\s*\)", body(dsp_rp, "replay_out")) is not None,
       "dsp/replay.c replay_out(): never while transmitting")
    ok(re.search(r"\ba\s*=\s*replay_out\(a,\s*transmitting,", strip_comments((root / "dsp/main.c").read_text()))
       is not None, "dsp/main.c: replay_out() told whether the radio transmits")

    # -- DSB and ISB: receive only (drivers/ssb_rx.h, docs/DSB_ISB.md)
    m = re.search(r"int why\s*=\s*!tx_enabled\s*\?\s*TXG_TX_OFF\b(.*?);", may_key, flags=re.S)
    chain = m.group(1) if m else ""
    ok(re.search(r":\s*tx_guard_rx_only_mode\(mode\)\s*\?\s*TXG_RX_ONLY\b", chain) is not None,
       "tx_guard_may_key(): ISB chosen refuses (TXG_RX_ONLY), for every source")
    ok(re.search(r"TXG_RX_ONLY\b[^:]*:\s*digital\s*&&\s*tx_guard_dsb_mode\(mode\)\s*\?\s*TXG_DSB_DATA\b", chain)
       is not None, "tx_guard_may_key(): DSB chosen refuses the data modes (TXG_DSB_DATA), right after TXG_RX_ONLY")
    ok(0 <= chain.find("TXG_DSB_DATA") < chain.find("tx_guard_latched()"),
       "tx_guard_may_key(): TXG_DSB_DATA before the latches")
    ok(re.search(r"return\s+dsb\s*&&\s*\(\s*mode\s*==\s*RADIO_LSB\s*\|\|\s*mode\s*==\s*RADIO_USB\s*\)\s*;",
                 body(guard, "tx_guard_dsb_mode")) is not None,
       "tx_guard_dsb_mode(): LSB and USB while set")
    em = body(guard, "tx_guard_emission")
    i_dsb, i_sw = em.find("if (dsb && (mode == RADIO_LSB || mode == RADIO_USB))"), em.find("switch (mode)")
    ok(0 <= i_dsb < i_sw and re.search(r"both\s*=\s*1\s*;", em[i_dsb:i_sw]) is not None,
       "tx_guard_emission(): DSB counts LSB and USB both sides, on every band, the data modes' mapping first")
    ok(re.search(r"static volatile uint8_t dsb\s*;", guard) is not None
       and re.search(r"\bdsb\s*=\s*0\s*;", body(guard, "tx_guard_init")) is not None,
       "tx_guard.c: DSB not set at power-on (0) and tx_guard_init")
    ok(0 <= chain.find("TXG_TEST_FPGA") < chain.find("TXG_RX_ONLY") < chain.find("tx_guard_latched()"),
       "tx_guard_may_key(): TXG_RX_ONLY after Transmit OFF, the hold and the test FPGA, before the latches")
    ok(re.search(r"return\s+rx_only\s*&&\s*\(\s*mode\s*==\s*RADIO_LSB\s*\|\|\s*mode\s*==\s*RADIO_USB\s*\)\s*;",
                 body(guard, "tx_guard_rx_only_mode")) is not None,
       "tx_guard_rx_only_mode(): LSB and USB while set")
    ok(re.search(r"static volatile uint8_t rx_only\s*;", guard) is not None
       and re.search(r"rx_only\s*=\s*0\s*;", body(guard, "tx_guard_init")) is not None,
       "tx_guard.c: not set at power-on (0) and tx_guard_init")
    for p, s in files.items():
        rel = p.relative_to(root).as_posix()
        if rel not in ("drivers/ssb_rx.c", "drivers/tx_guard.c"):
            ok(not re.search(r"\btx_guard_set_rx_only\(", s), "%s sets the ISB refusal (ssb_rx.c only)" % rel)
            ok(not re.search(r"\btx_guard_set_dsb\(", s), "%s sets DSB's rules (ssb_rx.c only)" % rel)
            # tx_guard's rx_only, not a struct's member of that name (a CHIRP
            # channel's receive-only mark, shackbox_chirp.h)
            ok(not re.search(r"(?<![.>])\brx_only\s*=", s), "%s writes rx_only" % rel)
    sr = strip_comments((root / "drivers/ssb_rx.c").read_text())
    st = body(sr, "ssb_rx_set")
    # its three branches: ISB, DSB, SSB
    b_isb = re.search(r"if\s*\(\s*h\s*==\s*SSBRX_ISB\s*\)\s*\{(.*?)\}\s*else\s+if\s*\(\s*h\s*==\s*SSBRX_DSB\s*\)"
                      r"\s*\{(.*?)\}\s*else\s*\{(.*?)\}", st, flags=re.S)
    ok(b_isb is not None, "ssb_rx_set(): an ISB, a DSB and an SSB branch")
    isb_b, dsb_b, ssb_b = b_isb.groups() if b_isb else ("", "", "")

    def order(s, a, b):
        return 0 <= s.find(a) < s.find(b)
    ok(order(isb_b, "tx_guard_set_rx_only(1)", "how = (uint8_t)h") and order(isb_b, "how = (uint8_t)h", "tx_guard_set_dsb(0)"),
       "ssb_rx_set(): refused first (tx_guard_set_rx_only(1)), then ISB chosen, then DSB's rules let go")
    ok(order(dsb_b, "tx_guard_set_dsb(1)", "how = (uint8_t)h") and order(dsb_b, "how = (uint8_t)h", "tx_guard_set_rx_only(0)"),
       "ssb_rx_set(): both sides counted first (tx_guard_set_dsb(1)), then DSB chosen, then the ISB refusal let go")
    ok(order(ssb_b, "how = SSBRX_SSB", "tx_guard_set_rx_only(0)") and order(ssb_b, "how = SSBRX_SSB", "tx_guard_set_dsb(0)"),
       "ssb_rx_set(): SSB first, then allowed (tx_guard_set_rx_only(0), tx_guard_set_dsb(0))")
    ok(re.search(r"tx_guard_keyed_now\(\)\)\s*return\s*-1\s*;", st) is not None,
       "ssb_rx_set(): no change while the transmitter is keyed")
    ok(len(re.findall(r"\bhow\s*=(?!=)", sr)) == 4, "ssb_rx.c: how written only in ssb_rx_set's branches and ssb_rx_init")
    ok(re.search(r"tx_guard_set_rx_only\(0\)", body(sr, "ssb_rx_init")) is not None
       and body(sr, "ssb_rx_init").find("how = SSBRX_SSB") < body(sr, "ssb_rx_init").find("tx_guard_set_rx_only(0)")
       and body(sr, "ssb_rx_init").find("how = SSBRX_SSB") < body(sr, "ssb_rx_init").find("tx_guard_set_dsb(0)"),
       "ssb_rx_init(): SSB, then allowed")
    ok(not re.search(r"\bradio_tx_\w+|\bradio_want_tx\b|\btx_guard_may_key\b|\brf_dac\b|\btx_on\b|\bcmd\(", sr),
       "ssb_rx.c names a transmit entry point or sends a word")
    ok(re.search(r"if\s*\(\s*tx_guard_rx_only_mode\(radio\.mode\)\s*&&\s*!tx_cut\s*\)\s*\{[^}]*tx_cut\s*=\s*1",
                 tx_poll) is not None,
       "tx_poll(): DSB/ISB chosen during a transmission in LSB/USB cuts it")
    # -- FreeDV transmit (VA3BPF's #71): bench-locked in tx_guard
    ok(re.search(r":\s*mode\s*==\s*RADIO_FDV\s*&&\s*tx_guard_fdv_locked\(\)\s*\?\s*TXG_LOCKED\b", chain) is not None,
       "tx_guard_may_key(): FreeDV refused while locked (TXG_LOCKED), for every source")
    ok(0 <= chain.find("TXG_RX_PAGE") < chain.find("RADIO_FDV") < chain.find("tx_guard_latched()"),
       "tx_guard_may_key(): FreeDV's lock after Transmit OFF and the receive-only refusals")
    ok(re.search(r"return\s*!fdv_open\s*;", body(guard, "tx_guard_fdv_locked")) is not None,
       "tx_guard_fdv_locked(): locked unless the bench switch or the console opened it")
    ok(re.search(r"static volatile uint8_t fdv_open = GEN_TX_BENCH_FDV\s*;", guard) is not None
       and re.search(r"fdv_open\s*=\s*GEN_TX_BENCH_FDV\s*;", body(guard, "tx_guard_init")) is not None,
       "tx_guard.c: FreeDV locked at power-on (0) and tx_guard_init")
    for p, s in files.items():
        rel = p.relative_to(root).as_posix()
        if rel not in ("app/gen_tx.c", "drivers/tx_guard.c"):
            ok(not re.search(r"\btx_guard_set_fdv_open\(", s), "%s unlocks FreeDV (gen_tx.c only)" % rel)
    gu = body(strip_comments((root / "app/gen_tx.c").read_text()), "gen_tx_unlock")
    ok(0 <= gu.find("tx_guard_console_ok") < gu.find("tx_guard_set_fdv_open(1)"),
       "gen_tx_unlock(): FreeDV opened only after the USB-console check")
    ok(re.search(r"if\s*\(\s*RADIO_MODE_FDV\(radio\.mode\)\s*&&\s*tx_guard_fdv_locked\(\)\s*&&\s*!tx_cut\s*\)\s*\{[^}]*tx_cut\s*=\s*1",
                 tx_poll) is not None,
       "tx_poll(): FreeDV locked during a transmission in FreeDV cuts it")
    fw = body(radio, "filter_words")
    ok("ssb_rx_code_word(" in fw and "ssb_rx_passband_word(" in fw, "filter_words(): DSB/ISB words through ssb_rx.c")
    for p, s in files.items():
        rel = p.relative_to(root).as_posix()
        if rel not in ("drivers/radio.c", "drivers/ssb_rx.c"):
            ok(not re.search(r"\bssb_rx_(code|passband)_word\(", s), "%s sends DSB/ISB words (radio.c only)" % rel)
        if rel not in ("drivers/ssb_rx.c", "app/menu_ui.c") and "sim" not in p.parts:
            ok(not re.search(r"\bssb_rx_set\(", s), "%s chooses DSB/ISB (the QUICK MENU only)" % rel)
    dsp_tx = strip_comments((root / "dsp/tx.c").read_text())
    # ISB (#65): locked in three places: tx_guard's refusal, no 7B bits, and the SHARC's own
    ok(re.search(r"case\s+RX_ISB_L\s*:\s*if\s*\(isb\)\s*isb_run\(a,\s*&zi,\s*&zq\)\s*;\s*break\s*;", dsp_tx) is not None
       and re.search(r"isb\s*=\s*isb_ok\s*&&\s*!force\s*&&\s*mode\s*>=\s*RX_ISB\s*&&\s*mode\s*<=\s*RX_ISB_L\s*;", dsp_tx) is not None
       and len(re.findall(r"\bisb_ok\s*=", dsp_tx)) == 1 and len(re.findall(r"\bisb_run\(", dsp_tx)) == 2,
       "dsp/tx.c: ISB makes nothing unless the 7B word's bit 5 let it at the key-up")
    ok(re.search(r"lim_run\(zi,\s*zq\)\s*;\s*\}", body(dsp_tx, "isb_run")) is not None, "dsp/tx.c: ISB's sum through the limiter, last")
    ok("#define ISB_TX_BENCHED 0" in (root / "drivers/ssb_rx.h").read_text(), "drivers/ssb_rx.h: ISB transmit waits for the dummy load")
    ok(re.search(r"isb_open\s*=\s*ISB_TX_BENCHED", body(sr, "ssb_rx_init")) is not None and len(re.findall(r"\bisb_open\s*=", sr)) == 3,
       "ssb_rx.c: locked at every start; opened by ssb_rx_isb_unlock only")
    ok(re.search(r"if\s*\(isb_open\)\s*\{\s*tx_guard_set_dsb\(1\)\s*;\s*tx_guard_set_rx_only\(0\)\s*;\s*\}\s*else\s*\{\s*tx_guard_set_dsb\(0\)", isb_b) is not None,
       "ssb_rx_set(): ISB unlocked: both sides counted, then the refusal let go; locked: refused")
    ok(re.match(r"\s*\{?\s*if\s*\(!isb_open\s*\|\|\s*how\s*!=\s*SSBRX_ISB\s*\|\|\s*!ssb_rx_active\(mode,\s*ours\)\)\s*return\s+0\s*;", body(sr, "ssb_rx_isb_bits")) is not None,
       "ssb_rx_isb_bits(): none while locked")
    for fn in ("ssb_rx_isb_unlock", "ssb_rx_set_other"):
        ok(re.match(r"\s*\{?\s*if\s*\(tx_guard_keyed_now\(\)\)\s*return\s*-1\s*;", body(sr, fn)) is not None, fn + "(): not while keyed")
    for p, s in files.items():
        rel = p.relative_to(root).as_posix()
        if rel not in ("drivers/ssb_rx.c", "app/ui_cmd.c"):
            ok(not re.search(r"\bssb_rx_isb_unlock\(", s), "%s unlocks ISB transmit (the console only)" % rel)
    ci = body(strip_comments((root / "app/ui_cmd.c").read_text()), "cmd_isb")
    ok(0 <= ci.find("remote_local()") < ci.find("ssb_rx_isb_unlock("), "the console's isb unlock: over USB only")
    # DSB (#115): USB's modulator, its real part (Q = 0) before the limiter
    ok(re.search(r"case\s+RX_LSB\s*:\s*case\s+RX_DSB\s*:", dsp_tx) is not None
       and re.search(r"if\s*\(\s*mode_now\s*==\s*RX_DSB\s*\)\s*zq\s*=\s*0\.0f\s*;\s*lim_run\(&zi,\s*&zq\)\s*;",
                     dsp_tx) is not None,
       "dsp/tx.c: DSB is USB's modulator with Q = 0, then the limiter")
    ok(re.search(r"dv\s*=\s*mode\s*>=\s*RX_DSTAR\s*&&\s*mode\s*<=\s*RX_NXDN96\s*;", dsp_tx) is not None,
       "dsp/tx.c: the digital modes' transmitter for their codes alone (not DSB's or ISB's)")

    # -- CHIRP.CSV (MENU > RADIO > MEMORY): import and export touch no transmit path
    #    and no setting; an imported channel goes in by memory_put() only
    tx_words = (r"radio_tx_ask|radio_want_tx|tx_guard\w*|tx_enable\w*|\brf_\w+\(|\btx_on\b|"
                r"radio_request|radio_want_hz|radio_want_mode|\bsettings_\w+\(|\bpower_\w+\(|"
                r"\beeprom\w*\(|\bsub_\w+\(")
    for name in ("app/chirp_csv.c", "app/chirp_file.c"):
        path = root / name
        ok(path.exists(), "%s is there" % name)
        text = strip_comments(path.read_text()) if path.exists() else ""
        hit = re.search(tx_words, text)
        ok(hit is None, "%s touches transmit, tuning or settings (%s)" % (name, hit.group(0) if hit else ""))
    chirp_file = strip_comments((root / "app/chirp_file.c").read_text()) if (root / "app/chirp_file.c").exists() else ""
    # the confirm only asks the card's task; its job (apply) copies the
    # files to .OLD, writes the channels by memory_put(), MEMORY.CSV and
    # MEMEXT.CSV, and nothing else
    calls = set(re.findall(r"\b([a-z_][a-z0-9_]*)\s*\(", body(chirp_file, "chirp_file_apply"))) - {"if", "return"}
    ok(calls == {"ask"}, "chirp_file_apply() only asks for the job (got %s)" % sorted(calls))
    apply = body(chirp_file, "apply")
    ok("memory_put(" in apply, "chirp_file.c apply() writes the channels with memory_put()")
    ok(apply.find("backup(") >= 0 and apply.find("backup(") < apply.find("memory_put("),
       "chirp_file.c apply(): the .OLD copies before any channel is written")
    calls = set(re.findall(r"\b([a-z_][a-z0-9_]*)\s*\(", re.sub(r'"(?:\\.|[^"\\])*"', '""', apply)))
    calls -= {"if", "for", "while", "return"}
    ok(calls <= {"chirp_file_dir", "sdp_file_dir", "backup", "memset", "memcpy", "memory_put", "memory_flush",
                 "memory_reload_ext", "heap_room", "pvPortMalloc", "vPortFree", "ext_text", "fat_done", "fat_write",
                 "LOGI", "LOGW", "error_name"},
       "chirp_file.c apply() calls only the card's, the heap's and memory_put/flush/reload_ext (got %s)" % sorted(calls))
    # the library's CHIRP reader (shackbox_chirp.h) is given the receiver's
    # coverage and the region only, and is used by chirp_file.c alone (the
    # page shows its reasons); its receive-only mark is a mark in
    # MEMEXT.CSV, never a transmit setting
    for p, s in files.items():
        rel = p.relative_to(root).as_posix()
        if rel not in ("app/chirp_file.c", "app/memory_ui.c") and "sim" not in p.parts:
            ok(not re.search(r"\bsbx_chirp_", s), "%s calls the CHIRP library (chirp_file.c only)" % rel)
    ok(re.search(r"sbx_chirp_(feed_in|end_in|init_in|work_done|header_in|ext_line|work_size)", chirp_file)
       is not None, "chirp_file.c reads CHIRP.CSV through the library")
    ok(set(re.findall(r"\bsbx_\w+", chirp_file)) <= {
        "sbx_chirp_work_size", "sbx_chirp_init_in", "sbx_chirp_work_done", "sbx_chirp_feed_in",
        "sbx_chirp_end_in", "sbx_chirp_header_in", "sbx_chirp_ext_line", "sbx_chirp_opts", "sbx_chirp_chan",
        "sbx_chirp_report"}, "chirp_file.c calls no other library function")
    ok(re.search(r"\.can_tune\s*=\s*radio_can_tune\s*;", chirp_file) is not None,
       "chirp_file.c gives the reader the receiver's coverage (radio_can_tune)")
    mem_ui = strip_comments((root / "app/memory_ui.c").read_text())
    for fn in ("panel_show", "body_add", "body_losses", "show_confirm", "show_outcome", "on_csv",
               "on_panel_key", "panel_build", "offer", "on_offer", "rpt_write", "rpt_named", "rpt_ask_name",
               "rpt_outcome"):
        b = body(mem_ui, fn)
        ok(b != "", "memory_ui.c has %s()" % fn)
        hit = re.search(tx_words, b)
        ok(hit is None, "memory_ui.c %s() touches transmit, tuning or settings (%s)" % (fn, hit.group(0) if hit else ""))
    # the repeater in use into the list (app/rptlist.c, MEMORY's SAVE TO
    # REPEATERS): a file, no tuning, no setting, nothing that transmits
    for name in ("app/rptlist.c", "app/csv_edit.c"):
        s2 = strip_comments((root / name).read_text())
        hit = re.search(tx_words + r"|\bmem_extra_apply\b", s2)
        ok(hit is None, "%s touches transmit, tuning or settings (%s)" % (name, hit.group(0) if hit else ""))
    for p, s in files.items():
        rel = p.relative_to(root).as_posix()
        if rel not in ("app/memory_ui.c", "app/chirp_file.c"):
            ok(not re.search(r"\bchirp_file_apply\(", s), "%s applies a CHIRP import (the MEMORY page only)" % rel)

    # -- receive-only pages' discriminator listener (app/voc_cmd.c, modes.h struct dv_listen)
    m = re.search(r"int why\s*=\s*!tx_enabled\s*\?\s*TXG_TX_OFF\b(.*?);", may_key, flags=re.S)
    chain = m.group(1) if m else ""
    ok(re.search(r":\s*rx_page\s*\?\s*TXG_RX_PAGE\b", chain) is not None,
       "tx_guard_may_key(): a receive-only page refuses (TXG_RX_PAGE), for every source")
    ok(0 <= chain.find("TXG_RX_ONLY") < chain.find("TXG_RX_PAGE") < chain.find("tx_guard_latched()"),
       "tx_guard_may_key(): TXG_RX_PAGE after Transmit OFF, the hold, the test FPGA and DSB/ISB, before the latches")
    ok(re.search(r"static volatile uint8_t rx_page\s*;", guard) is not None
       and re.search(r"rx_page\s*=\s*0\s*;", body(guard, "tx_guard_init")) is not None,
       "tx_guard.c: rx_page not set at power-on (0) and tx_guard_init")
    ok(re.search(r"if\s*\(\s*tx_guard_rx_page\(\)\s*&&\s*!tx_cut\s*\)\s*\{[^}]*tx_cut\s*=\s*1",
                 body(radio, "tx_poll")) is not None,
       "tx_poll(): a receive-only page opened cuts a transmission")
    # -- a code plug channel (app/cp_tune.c, tx_guard.h): on it a key-up goes
    # out as the channel says or is refused, for every source, at the key-up
    # and while keyed; every key-up refused while one is being set or left
    ok(re.search(r":\s*chan != TXG_OK\s*\?\s*chan\b", chain) is not None
       and len(re.findall(r"int chan = cp_why\(hz, mode, id\);", mk := may_key)) == 1
       and len(re.findall(r"\bchan\s*=(?!=)", mk)) == 1,
       "tx_guard_may_key(): the code plug channel the radio is on refuses, for every source")
    ok(0 <= chain.find("TXG_RX_PAGE") < chain.find("chan != TXG_OK") < chain.find("tx_guard_latched()"),
       "tx_guard_may_key(): the code plug channel after the receive-only page, before the latches")
    ok(re.search(r"memset\(\(void \*\)&cp,\s*0,\s*sizeof cp\)", body(guard, "tx_guard_init")) is not None,
       "tx_guard.c: the operator's VFO at tx_guard_init (and power-on, .bss)")
    cw = body(guard, "cp_why")
    ok(re.search(r"return cp_why\(tx_hz, mode, cp\.id\);", body(guard, "tx_guard_cp_why")) is not None and len(re.findall(r"\bcp_why\(", guard)) == 3
       and re.findall(r"\bcp\.id = [^;]*;", guard) == ["cp.id = id;"], "tx_guard_cp_why(): what the radio task said it sends (tx_guard_cp_sends)")
    ok(re.search(r"if\s*\(cp\.wait \|\| cp\.gone \|\| \(cp\.on\.hz && cp\.dial != cp\.on\.hz\)\)\s*r = TXG_CP_WAIT;\s*"
                 r"else if\s*\(!cp\.on\.hz\)\s*r = TXG_OK;\s*"
                 r"else if\s*\(cp\.on\.rx_only \|\| !cp\.on\.tx_hz\)\s*r = TXG_CP_RX_ONLY;", cw) is not None
       and re.search(r"int r = TXG_OK;", cw) is not None and len(re.findall(r"\breturn\b", cw)) == 1,
       "tx_guard_cp_why(): one being set or left, then the VFO, then receive only, whatever is set there")
    ok(re.search(r"else if\s*\(\(tx_hz != cp\.on\.tx_hz && !\(cp\.around && !cp\.his && tx_hz == cp\.on\.hz\)\) \|\| mode != cp\.on\.mode \|\|\s*"
                 r"\(\(mode == RADIO_FM \|\| RADIO_MODE_DV\(mode\)\) && \(id != cp\.on\.id \|\| !id \|\| id == TXG_CP_ID_NONE\)\)\)\s*"
                 r"r = TXG_CP_NOT;", cw) is not None,
       "tx_guard_cp_why(): the channel's TX frequency (or its RX one by hand), its mode, and what it sends: not known, or nothing, never")
    # off "refused" only where the pick was carried out, put back or given up
    waits = {fn: len(re.findall(r"\bcp\.wait\s*=\s*(?:cp\.his\s*=\s*)?0|\bcp\.failed\s*=\s*cp\.wait\s*=\s*0", body(guard, fn))) for fn in
             ("tx_guard_cp_tuned", "tx_guard_cp_back", "tx_guard_cp_drop")}
    ok(waits == {"tx_guard_cp_tuned": 1, "tx_guard_cp_back": 1, "tx_guard_cp_drop": 1}
       and len(re.findall(r"\bcp\.wait\s*=(?!=)", guard)) == 4 and "cp.wait = 1;" in body(guard, "tx_guard_cp_pick"),
       "tx_guard.c: a pick under way ends only when carried out, put back or given up: %s" % waits)
    ok(re.search(r"if\s*\(!cp\.asked && !cp\.failed\)\s*cp\.wait = 0;", body(guard, "tx_guard_cp_drop")) is not None,
       "tx_guard_cp_drop(): never a pick asked of the radio")
    ok(re.search(r"if\s*\(cp\.failed\)\s*\{\s*if\s*\(cp\.on\.hz != cp\.dial\)\s*cp\.on\.hz = 0;", body(guard, "tx_guard_cp_back"))
       is not None, "tx_guard_cp_back(): on the channel before it, or the VFO")
    # receive only is set by a pick (or an app's start) alone, also where its mode was refused; never taken away
    ok(re.findall(r"[^;{}]*\.rx_only\s*=(?!=)[^;]*;", guard) == re.findall(
           r"[^;{}]*if\s*\(mode != cp\.next\.mode && mode \+ 1 != cp\.named\)\s*cp\.on\.rx_only = 1;", body(guard, "tx_guard_cp_tuned"))
       and len(re.findall(r"\.rx_only\s*=(?!=)", guard)) == 1 and not re.search(r"rx_only|rule|tx_hz", body(guard, "tx_guard_cp_hand"))
       and re.search(r"if\s*\(cp\.on\.hz && cp\.on\.hz == cp\.dial && !cp\.wait && !cp\.gone && !cp\.his\)", body(guard, "tx_guard_cp_hand"))
       is not None, "tx_guard_cp_hand(): a change by hand is the mode and what is sent, never the TX, receive only or the rule; none while the VFO's settings are in")
    ok({fn for fn in re.findall(r"^[a-z][\w ]*\*?\b(\w+)\([^;{]*\)\n\{", guard, flags=re.M)
        if re.search(r"\bcp\.on\s*=(?!=)|\bcp\.on\.hz\s*=(?!=)", body(guard, fn))}
       == {"tx_guard_cp_tuned", "tx_guard_cp_back", "tx_guard_cp_put", "tx_guard_cp_left"},
       "tx_guard.c: the channel the radio is on changed only where the radio got there, left, or an app starts")
    ok(all(re.search(r"if\s*\(%scp\.on\.hz != cp\.dial\)\s*cp\.on\.hz = 0;" % first, body(guard, fn)) for fn, first in
           (("tx_guard_cp_tuned", ""), ("tx_guard_cp_back", ""), ("tx_guard_cp_left", ""))),
       "tx_guard.c: a channel let go only when the radio is not on its frequency")
    ok(re.search(r"if\s*\(!cp\.asked && !cp\.failed\)\s*cp\.wait = 0;", body(guard, "tx_guard_cp_drop")) is not None,
       "tx_guard_cp_drop(): only a pick not asked yet")
    ok(re.search(r"if\s*\(cp\.wait\)\s*\{\s*cp\.asked = 0;\s*cp\.failed = 1;\s*\}", body(guard, "tx_guard_cp_fail")) is not None
       and not re.search(r"cp\.(wait|gone|on|next)\b[\w.]*\s*=(?!=)", body(guard, "tx_guard_cp_fail")),
       "tx_guard_cp_fail(): lets nothing go; refused until the settings are back")
    ok(re.search(r"cp\.on\.cc = cc >= 0 && cc <= 15 \? \(uint8_t\)cc : \(uint8_t\)TXG_CP_CC_NONE;", body(guard, "tx_guard_cp_hand"))
       is not None, "tx_guard_cp_hand(): the color code sent now, or none known")
    tu = body(guard, "tx_guard_cp_tuned")
    ok(re.fullmatch(r"\{?\s*return cp\.wait && cp\.asked && \(int\)\(done - cp\.seq\) >= 0;\s*\}?", body(guard, "cp_pick_by").strip()) is not None
       and re.search(r"if\s*\(cp_pick_by\(done\)\)\s*\{\s*cp\.asked = 0;\s*if\s*\(cp\.next\.hz && cp\.dial == cp\.next\.hz && "
                     r"\(mode == cp\.next\.mode \|\| mode \+ 1 == cp\.named \|\| cp\.next\.home\)\)\s*\{\s*cp\.on = cp\.next;"
                     r"\s*if\s*\([^)]*\)\s*cp\.on\.rx_only = 1;\s*cp\.wait = cp\.his = 0;\s*\}\s*else\s*\{"
                     r"\s*cp\.failed = 1;\s*\}", tu) is not None,
       "tx_guard_cp_tuned(): a request refused (its mode too) or overtaken keeps every key-up refused (cp.wait)")
    ok(re.search(r"r = cp_pick_by\(done\) && cp\.next\.hz == hz && cp\.next\.mode != mode;\s*if\s*\(r\)\s*cp\.named = \(uint8_t\)\(mode \+ 1\);",
                 body(guard, "tx_guard_cp_named")) is not None and len(re.findall(r"\bcp\.named = ", guard)) == 2
       and "cp.named = 0;" in body(guard, "tx_guard_cp_asked"),
       "tx_guard_cp_named(): a mode asked for the pick's own frequency, since the pick")
    ok(re.search(r"if\s*\(cp\.on\.hz\)\s*cp\.gone = cp\.his = 1;", body(guard, "tx_guard_cp_leave")) is not None
       and len(re.findall(r"\bcp\.his = ", guard)) == 3,
       "tx_guard_cp_leave(): a SIMPLEX of the VFO's never talk around on the channel left")
    # the transmit rule: after every other check, only a yes into a no; not
    # looked at while keyed (radio.c cuts by tx_guard_cp_why alone)
    ok(re.search(r"why = TXG_BUSY;\s*if\s*\(why == TXG_OK\)\s*why = cp_rule\(mode\);\s*return why;\s*\}?$", mk.strip()) is not None
       and len(re.findall(r"\bcp_rule\(", guard)) == 2,
       "tx_guard_may_key(): the channel's transmit rule last, asked only of a yes, and nowhere else")
    cr = body(guard, "cp_rule")
    ok(re.search(r"if\s*\(!tx_guard_cp_at\(cp\.dial, &c\) \|\| c\.rule == TXG_CP_ALWAYS\)\s*return TXG_OK;", cr) is not None
       and re.search(r"case TXG_AIR_FREE: return TXG_OK;\s*case TXG_AIR_BUSY: return cc \? TXG_CP_CC : TXG_BUSY;\s*"
                     r"default: return TXG_CP_TELL;", cr) is not None and len(re.findall(r"return TXG_OK", cr)) == 2,
       "cp_rule(): free by what the receiver knows, or refused; not known is refused")
    cb = strip_comments((root / "drivers/chan_busy.c").read_text(encoding="utf-8"))
    st_ = body(cb, "chan_busy_step")
    ok(st_.find("*carrier = *cc = TXG_AIR_UNKNOWN;") >= 0 and len(re.findall(r"= TXG_AIR_FREE;", st_)) == 2
       and re.search(r"else if\s*\(b->live && known && i->ms - b->since >= CHAN_LISTEN_MS\)\s*\*carrier = TXG_AIR_FREE;", st_) is not None
       and re.search(r"else if\s*\(b->live && i->s >= 0 && i->ms - b->since >= CHAN_CC_LISTEN_MS && \(!b->held \|\| b->any_held\)\)"
                     r"\s*\*cc = TXG_AIR_FREE;", st_) is not None
       and re.search(r"int known = \(fm \? i->sql > 0 : i->sql >= CHAN_SQL_MID\) && i->s >= 0;", st_) is not None
       and re.search(r"if\s*\(!i->on \|\| !b->was_on \|\| i->hz != b->hz \|\| i->mode != b->mode \|\| i->own != b->own\)", st_) is not None
       and re.search(r"if\s*\(i->mode != RADIO_DMR \|\| !i->decodes \|\| i->own < 0 \|\| i->own > CHAN_CC_MAX\)\s*return;", st_) is not None,
       "chan_busy.c: free only when listened to and known; not known at first, nor for a color code not known")
    ok(re.search(r"if\s*\(i->reads != b->reads\)\s*\{\s*b->reads = i->reads;\s*b->read_at = i->ms;\s*b->live = 1;\s*\}\s*"
                 r"else if\s*\(b->live && i->ms - b->read_at >= CHAN_STALE_MS\)\s*\{\s*b->live = 0;\s*\}", st_) is not None
       and re.search(r"b->reads = i->reads;\s*b->held = b->own_held = b->any_held = b->live = 0;\s*return;", st_) is not None
       and len(re.findall(r"\blive = 1;", st_)) == 1,
       "chan_busy.c: live only by a reading of the DSP's since the listening began, not an old one")
    # and what it is told, by radio.c: never "receiving" while transmitting, FM's squelch before the tone's gate
    rc = strip_comments((root / "drivers/radio.c").read_text(encoding="utf-8"))
    st_ = body(rc, "air_step")
    ok(".reads = air_reads," in st_ and re.search(r"if\s*\(radio_tx\.on\)\s*meter_new = 0;", st_) is not None
       and re.search(r"radio\.smeter = \(int\)\(w >> 16 & 0x3FF\);\s*meter_new = 1;", rc) is not None
       and len(re.findall(r"\bmeter_new = 1;", rc)) == 1 and len(re.findall(r"\bair_reads\+\+;", rc)) == 1
       and not re.search(r"\bair_reads\s*[-+|&^]?=(?!=)", rc),
       "radio.c: only S-meter words of the receiver's, judged by the squelch, are readings")
    ok(".on = !radio_tx.on && radio.rx," in st_ and ".hz = hw_hz," in st_ and ".mode = radio.mode," in st_
       and ".sql = radio.sql," in st_ and ".fm_open = air_open," in st_ and ".call = call_rx_active()," in st_
       and re.search(r"\.s = radio\.smeter < 0 \? -1 : radio_smeter_scaled\(radio\.smeter\) > \(radio\.sql - CHAN_SQL_MID\) \* 16383 >> 7,", st_)
       and re.search(r"if\s*\(tx_guard_cp_on\(&c\)\)\s*i\.own = c\.cc;\s*if\s*\(radio_dmr_cc\)\s*i\.bursts = radio_dmr_cc\(&i\.cc\);"
                     r"\s*chan_busy_step\(&b, &i, &carrier, &cc\);\s*tx_guard_set_air\(carrier, cc\);", st_)
       and len(re.findall(r"\btx_guard_set_air\(", rc)) == 1,
       "radio.c air_step(): what the receiver knows, and only while it receives")

    # -- DMR through a repeater (modes/dmr_rptx.h): locked as built; the PTT's
    # edge alone starts it, after Terminal had its turn; tx_guard is told of
    # it for that one poll, from one place; and the DSP's gated carrier is
    # asked for before the transmit lines of that key-up
    rptx_h = strip_comments((root / "modes/dmr_rptx.h").read_text(encoding="utf-8"))
    ok(re.search(r"#define DMR_RPT_TX_BENCHED 0\b", rptx_h) is not None, "dmr_rptx.h: DMR through a repeater locked as built")
    ok(re.search(r"rpt_key = rpt_step\(&ptt, want, now\);\s*tx_guard_dmr_slot\(rpt_key\);\s*if \(\(ptt == 1 \|\| rpt_key\) && want < 0", tx_poll) is not None
       and 0 <= tx_poll.find("ptt_route(") < tx_poll.find("rpt_step("), "tx_poll(): the repeater's step between ptt_route() and the key-up, tx_guard told every poll")
    slot_calls = [p.relative_to(root).as_posix() for p in files for _ in re.findall(r"\btx_guard_dmr_slot\s*\(", strip_comments(p.read_text(encoding="utf-8", errors="replace")))
                  if not p.relative_to(root).as_posix().startswith("tests/")]
    ok(sorted(slot_calls) == ["drivers/radio.c", "drivers/tx_guard.c"], "tx_guard_dmr_slot: radio.c's one call (%s)" % slot_calls)
    rs = body(rc, "rpt_step")
    ok(rs.count("dmr_rptx_press(") == 1 and re.search(r"if \(\*ptt == 1 && want < 0 && !radio_tx\.on && radio\.rx && radio\.mode == RADIO_DMR && !dmr_rptx_locked\(\)\)", rs) is not None
       and rs.find("tx_guard_enabled()") < rs.find("dmr_rptx_press(") and rs.find("dsp_can_gate()") < rs.find("dmr_rptx_press("),
       "rpt_step(): a fresh PTT edge, unlocked, Transmit ON, the DSP's gate known")
    on_ = body(rc, "tx_on")
    ok(0 <= on_.find("cmd(0x74000200)") < on_.find("pin_set(4, P4_SCTXS, 1)"), "tx_on(): the gate before the transmit line")
    ok(re.search(r"\bair_open = open;\s*if\s*\(meter_new\)\s*\{\s*meter_new = 0;\s*air_reads\+\+;\s*\}\s*open = open && radio_tone_open;", rc) is not None
       and len(re.findall(r"\bair_open = ", rc)) == 2,
       "radio.c squelch(): a signal without the channel's tone is a signal")
    tp = body(rc, "tx_poll")
    ok(0 <= tp.find("air_step();") < tp.find("tx_guard_may_key("), "radio.c tx_poll(): the channel looked at before every key-up")
    ok(not re.search(r"\btask[A-Z]|vTask|vPort", body(guard, "tx_guard_set_dial")),
       "tx_guard_set_dial(): no RTOS call (BOOT.BIN links set_at() and has no RTOS)")
    ok(re.search(r"radio\.hz\s*=\s*shown;\s*tx_guard_set_dial\(shown\);", body(radio, "set_at")) is not None,
       "set_at(): tx_guard told where the radio is, as it gets there")
    ok(re.search(r"mode_words\(mode, band\);\s*else if\s*\(mode == RADIO_FM && radio\.filter != filter_of\(mode\)\)\s*\{\s*cmd\(0x01845E51\);\s*"
                 r"filter_words\(mode, filter_of\(mode\)\);\s*\}\s*radio\.band = band;\s*radio\.mode = mode;\s*radio\.filter = filter_of\(mode\);",
                 body(radio, "set_at")) is not None,
       "set_at(): FM's width as it is said to be (radio.filter, tone_tx_id) is the DSP's, one kept since the last tuning too")
    # a request: none while it transmits; the VFO's own mode when it names
    # none; tx_guard told when it is carried out (or refused); then the
    # operator's own settings, before the next key-up is looked at
    rp = body(radio, "radio_poll")
    at = [rp.find(w) for w in ("if (tx_poll())", "if (radio_want_seq != done)", "mode = tx_guard_cp_back_mode(hz, radio.mode);",
                               "radio_set(hz, mode)", "tx_guard_cp_tuned(done, radio.mode);", "cp_poll();")]
    ok(at[0] >= 0 and at == sorted(at) and re.search(r"if\s*\(tx_poll\(\)\)\s*return;", rp) is not None
       and re.search(r"tx_guard_cp_tuned\(done, radio\.mode\);\s*\}\s*if\s*\(tx_guard_cp_away\(\) \|\| tx_guard_cp_failed\(\)\)\s*cp_poll\(\);", rp)
       is not None and len(re.findall(r"\bcp_poll\(\);", rp)) == 2 and re.search(r"cp_poll\(\);\s*\}$", rp) is not None,
       "radio_poll(): a request, tx_guard told, then off the channel at once: %s" % at)
    ok(re.search(r"radio_set\(hz, mode\) < 0\)\s*request_refused\(done\);\s*tx_guard_cp_tuned\(done, radio\.mode\);", rp) is not None
       and re.search(r"^\{?\s*uint32_t irq = pins_irq_off\(\);\s*if\s*\(radio_want_seq == done\)\s*\{\s*"
                     r"radio_want_hz = radio\.hz;\s*radio_want_mode = radio\.mode;\s*\}\s*else if\s*\(\(int\)\(done - hz_seq\) >= 0\)\s*\{\s*radio_want_hz = radio\.hz;\s*\}\s*"
                     r"pins_irq_restore\(irq\);\s*\}?$", body(rc, "request_refused").strip()) is not None
       and len(re.findall(r"\brequest_refused\(", rc)) == 2 and not re.search(r"\bradio_want_(?:hz|mode) = ", rp)
       and re.findall(r"\bhz_seq = [^;]*;", rc) == ["hz_seq = radio_want_seq;", "hz_seq = from;"],
       "radio_poll(): a refused request never written over a newer one, whose frequency is not the refused one's")
    ok(re.search(r"else if\s*\(\(tx_guard_cp_on\(&c\) && hz == c\.hz && mode != c\.mode\) \|\| tx_guard_cp_named\(hz, mode, done\)\)\s*"
                 r"\{\s*radio_cp_hand = 1;\s*\}", rp) is not None and len(re.findall(r"tx_guard_cp_named\(", radio)) == 1,
       "radio_poll(): by hand is a mode asked by name on the channel, or on the one a pick is taking the radio to")
    ok(re.search(r"^\{?\s*uint32_t irq = pins_irq_off\(\), hz = radio_want_hz \? radio_want_hz : radio\.hz;\s*unsigned from = hz_seq;\s*int ok = hz && radio_mode_ok\(mode, hz\);\s*"
                 r"if\s*\(ok\)\s*\{\s*radio_request\(hz, mode\);\s*named_seq = radio_want_seq;\s*hz_seq = from;\s*if\s*\(f >= 0\)\s*\{\s*radio_want_filter = f;\s*"
                 r"radio_cp_hand = 1;\s*\}\s*\}\s*pins_irq_restore\(irq\);\s*return ok;\s*\}?$",
                 body(rc, "radio_request_mode").strip()) is not None, "radio_request_mode(): the frequency read, the mode and its filter asked in one step")
    ok(re.search(r"^\{?\s*uint32_t irq = pins_irq_off\(\);\s*int named = radio_want_seq != want_done && named_seq == radio_want_seq;\s*"
                 r"int ok = radio_can_tune\(hz\) && radio_mode_ok\(named \? radio_want_mode : radio\.mode, hz\);\s*"
                 r"if\s*\(ok\)\s*\{\s*radio_request\(hz, named \? radio_want_mode : -1\);\s*if\s*\(named\)\s*named_seq = radio_want_seq;\s*\}\s*"
                 r"pins_irq_restore\(irq\);\s*return ok;\s*\}?$", body(rc, "radio_request_hz").strip()) is not None
       and re.findall(r"\bnamed_seq = [^;]*;", rc) == ["named_seq = radio_want_seq;"] * 2,
       "radio_request_hz(): only a mode asked by name and not taken yet goes with a frequency")
    # tests/host/radio_req.h, what test_civ, test_tci_server and test_cp_tune run, is these word for word
    req_h = strip_comments((root / "tests/host/radio_req.h").read_text(encoding="utf-8"))
    for f in ("radio_request", "radio_request_mode", "radio_request_hz"):
        a, b = ("".join(body(t, f).replace('__asm__ volatile("dmb" ::: "memory");', "").split()) for t in (rc, req_h))
        ok(a and a == b, "tests/host/radio_req.h %s(): radio.c's" % f)
    # and tests/host/radio_turn.h, parts of the radio task's turn in test_cp_tune
    turn_h = strip_comments((root / "tests/host/radio_turn.h").read_text(encoding="utf-8"))
    for f in ("request_refused", "filter_take", "hand_take"):
        a, b = ("".join(body(t, f).split()) for t in (rc, turn_h))
        ok(a and a == b, "tests/host/radio_turn.h %s(): radio.c's" % f)
    ok(re.search(r"req = pins_irq_off\(\);\s*int mode;\s*done = want_done = radio_want_seq;[^;]*;\s*hz = radio_want_hz;\s*mode = radio_want_mode;\s*"
                 r"pins_irq_restore\(req\);", rp) is not None, "radio_poll(): a request read in one step")
    rw = body(rc, "rx800_watch")
    ok(re.search(r"irq = pins_irq_off\(\);\s*if\s*\(radio_want_seq == done\)\s*\{\s*radio_want_hz = radio\.hz;\s*radio_want_mode = radio\.mode;\s*\}\s*"
                 r"pins_irq_restore\(irq\);", rw) is not None and len(re.findall(r"\bradio_want_(?:hz|mode) = ", rw)) == 2
       and "rx800_watch(done);" in rc and len(re.findall(r"^ +radio_want_(?:hz|mode) = ", rc, flags=re.M)) == 7,
       "radio.c rx800_watch(): the same, and nothing else writes a request")
    pl = body(radio, "cp_poll")
    ok(re.search(r"if\s*\(\(tx_guard_cp_away\(\) \|\| tx_guard_cp_failed\(\)\) && radio_cp_leave\)\s*\{\s*radio_cp_leave\(\);\s*"
                 r"\}\s*if\s*\(hand_take\(\)\)\s*\{\s*"
                 r"tx_guard_cp_hand\(radio\.mode, cp_id_now\(TXG_SRC_MIC, 0, 0\), radio_tx_cc \? radio_tx_cc\(\) : -1\);\s*\}", pl) is not None,
       "radio.c cp_poll(): the settings back first, then the VFO; a change by hand as a PTT would send it")
    ok(re.search(r"^\{?\s*uint32_t irq = pins_irq_off\(\);\s*int now = radio_cp_hand && radio_want_seq == want_done && radio_want_filter < 0 && radio_filter_before < 0;\s*"
                 r"if\s*\(now\)\s*radio_cp_hand = 0;\s*pins_irq_restore\(irq\);\s*return now;\s*\}?$", body(rc, "hand_take").strip()) is not None
       and len(re.findall(r"\bradio_cp_hand = 0;", rc)) == 1,
       "radio.c hand_take(): a change by hand taken once what was asked with it is carried out, in one step")
    # a width: with a request, it waits for that; asked before one, it can be told apart (dropped off a channel)
    ok(re.search(r"^\{?\s*uint32_t irq = pins_irq_off\(\);\s*if\s*\(radio_want_filter >= 0\)\s*\{\s*radio_filter_before = radio_want_filter;\s*"
                 r"radio_want_filter = -1;\s*\}\s*radio_want_hz = hz;\s*radio_want_mode = mode;[^;]*;\s*radio_want_seq\+\+;\s*hz_seq = radio_want_seq;\s*pins_irq_restore\(irq\);\s*\}?$",
                 body(rc, "radio_request").strip()) is not None
       and re.findall(r"\bfilter_take\([^)]*\);", rp) == ["filter_take(done);"]
       and re.search(r"^\{?\s*uint32_t irq = pins_irq_off\(\);\s*int mode = radio\.mode, f = -1;\s*if\s*\(radio_want_seq == done\)\s*\{\s*"
                     r"f = radio_want_filter >= 0 \? radio_want_filter : radio_filter_before;\s*radio_want_filter = radio_filter_before = -1;\s*"
                     r"if\s*\(f >= 0 && filter_can\(mode, f\)\)\s*mode_filter\[mode\] = \(uint8_t\)\(f \+ 1\);\s*else\s*f = -1;\s*\}\s*"
                     r"pins_irq_restore\(irq\);\s*if\s*\(f >= 0\)\s*filter_now\(mode, f\);\s*\}?$", body(rc, "filter_take").strip()) is not None
       and "mode_filter" not in body(rc, "filter_now"),
       "radio.c: a filter asked with a request is taken with it, never lost, one asked before it told apart")
    ok(len(re.findall(r"tx_guard_cp_left\(", radio)) == 0 and len(re.findall(r"tx_guard_cp_hand\(", radio)) == 1
       and len(re.findall(r"tx_guard_cp_tuned\(", radio)) == 1, "radio.c: each told once")
    ok(re.search(r"cp_refuses_now\(tx_guard_keyed_src\(\), radio_tx\.hz\);\s*if\s*\(w != TXG_OK\)\s*\{[^}]*tx_cut\s*=\s*1",
                 body(radio, "tx_poll")) is not None,
       "tx_poll(): a transmission that is not the channel's is cut")
    ok(re.search(r"cp_sends_now\(src\);\s*return tx_guard_cp_why\(hz, radio\.mode, radio_tx_digital\);",
                 body(radio, "cp_refuses_now")) is not None,
       "radio.c cp_refuses_now(): tx_guard asked, with what it would send now")
    # the last check, before the PA's bias: a pick while the LO was waited for
    on = body(radio, "tx_on")
    m = re.search(r"if\s*\([^;]*\|\|\s*cp_refuses_now\(tx_guard_keyed_src\(\), radio_tx\.hz\) != TXG_OK\)\s*return;", on)
    ok(m is not None and 0 <= m.start() < on.find("rf_dac(RF_DAC1, 1, tx_bias(band))") and on.find("radio_tx.hz") >= 0,
       "tx_on(): a code plug pick meanwhile: no bias")
    ok(re.search(r"radio_tx\.hz\s*=\s*tx_hz;\s*tx_on\(\);", tx_poll) is not None,
       "tx_poll(): tx_on() told where it transmits (radio_tx.hz)")
    ci = body(radio, "cp_id_now")
    ok(re.search(r"if\s*\(radio\.mode == RADIO_FM\)\s*return tone_tx_id\(&radio_tone, radio\.filter != 0, digital\);\s*"
                 r"return src != TXG_SRC_HOTSPOT && RADIO_MODE_DV\(radio\.mode\) && radio_tx_dv \? radio_tx_dv\(radio\.mode, src, look\) : 0;",
                 ci) is not None
       and re.search(r"if\s*\(tx_guard_cp_on\(&c\)\)\s*tx_guard_cp_sends\(cp_id_now\(src, radio_tx_digital, 0\)\);",
                     body(radio, "cp_sends_now")) is not None,
       "radio.c cp_id_now(): FM's tone and width, a DV mode's codes from the app; the hotspot's are never a channel's")
    asks = [m.start() for m in re.finditer(r"tx_guard_may_key\(", tx_poll)]
    ok(asks and 0 <= tx_poll.rfind("cp_sends_now(", 0, asks[-1]), "tx_poll(): cp_sends_now() before tx_guard_may_key()")
    mainc = strip_comments((root / "app/main.c").read_text(encoding="utf-8"))
    cpt = strip_comments((root / "app/cp_tune.c").read_text(encoding="utf-8"))
    ck_ = strip_comments((root / "app/cp_kit.c").read_text(encoding="utf-8"))
    sn = body(cpt, "cp_tune_sends")
    ok(re.search(r"mode == RADIO_DV \? dr_id\(s->dv_ur, s->dv_r1, s->dv_r2\) : dv_tx_sends\(mode, s\);", sn) is not None
       and "struct settings *s = &of[look != 0];" in sn
       and "src == TXG_SRC_DVREPLY" in sn and "radio_tx_dv = cp_tune_sends;" in body(mainc, "dsp_task"),
       "main.c: radio_tx_dv set to what a PTT would send (dv_tx_sends: the fixed codes while bench-locked; D-STAR's route)")
    ok("radio_tx_cc = cp_tune_sends_cc;" in body(mainc, "dsp_task")
       and re.search(r"dv_tx_effective\(DVTX_DMR, &s, &t\);\s*return t\.dmr_cc;", body(cpt, "cp_tune_sends_cc")) is not None,
       "main.c: radio_tx_cc set to the color code a DMR key-up sends")
    # every DV mode takes what it sends from dv_tx_effective, as dv_tx_sends does
    for f, m_ in (("dmr", "DMR"), ("ysf", "YSF"), ("p25", "P25"), ("nxdn", "NXDN"), ("m17", "M17")):
        ms = strip_comments((root / ("modes/%s.c" % f)).read_text(encoding="utf-8"))
        ok("dv_tx_effective(DVTX_%s, &s, &t)" % m_ in ms and not re.search(r"\bdv_tx_load\(", ms),
           "modes/%s.c sends dv_tx_effective()'s codes, never the saved ones as they are" % f)
    ct = body(cpt, "cp_tune")
    at = [ct.find(w) for w in ("cp_tune_keying()", "tx_guard_cp_waiting()", "radio_can_tune(hz)", "radio_cp_leave = left;",
                               "settings_card = to_card;", "tx_guard_cp_pick()", "settings_update(put_base, &took)",
                               "in_force(&vfo)", "dr_access_put(&vfo_acc)",
                               "duplex_clear()", "txfreq_set_split(0)", "txfreq_set_dtx(0)", "same_band(hz, c->tx_hz)",
                               "settings_update(put_all, &v)", "taskENTER_CRITICAL()", "radio_request(hz, mode)",
                               "tx_guard_cp_asked(radio_want_seq)", "taskEXIT_CRITICAL()")]
    ok(at[0] >= 0 and at == sorted(at) and len(set(at)) == len(at),
       "cp_tune(): no pick while keying; refused first; the VFO's settings under it; DUP, SPLIT and dTX off; the channel "
       "before the request; the request and its number together: %s" % at)
    ok(re.search(r"if\s*\(\(tx_guard_cp_waiting\(\) && !homing\) \|\| tx_guard_cp_away\(\) \|\| tx_guard_cp_failed\(\)"
                 r" \|\| off_now \|\| closing\)\s*return -3;", ct) is not None
       and re.search(r"if\s*\(!took\)\s*\{\s*if\s*\(!homing\)\s*tx_guard_cp_drop\(\);\s*return -3;", ct) is not None
       and re.search(r"if\s*\(!v\.ran\)\s*\{\s*put_back\(&was, &was_acc\);\s*if\s*\(!homing\)\s*tx_guard_cp_drop\(\);\s*return -3;", ct) is not None
       and len(re.findall(r"\btx_guard_cp_drop\(", cpt)) == 3,
       "cp_tune(): no pick once leaving, while a channel is left, nor with the settings held")
    ok(re.findall(r"\bhoming = (\w+);", cpt) == ["1", "0"]
       and re.search(r"homing = 1;\s*r = cp_tune\(&c, 0\);\s*homing = 0;", body(cpt, "cp_tune_home_poll")) is not None,
       "cp_tune.c: a pick under another only for the channel to come back to")
    # leaving: the operator's settings all as one, in force before the next key-up
    lf = body(cpt, "left")
    ef = body(cpt, "end_failed")
    ok(re.search(r"taskENTER_CRITICAL\(\);\s*failed = tx_guard_cp_failed\(\);\s*given_up = failed && home\.off;\s*"
                 r"off_now = given_up \? !still_home\(\) : vfo_on && \(tx_guard_cp_away\(\) \|\| failed\);\s*"
                 r"taskEXIT_CRITICAL\(\);\s*if\s*\(!off_now\)\s*\{\s*"
                 r"if\s*\(!vfo_on && !given_up\)\s*tx_guard_cp_left\(\);\s*return;\s*\}", lf) is not None
       and len(re.findall(r"\btx_guard_cp_left\(", cpt)) == 2
       and re.search(r"radio_mode_keep\(RADIO_FM, f, -1\);\s*tx_guard_cp_left\(\);\s*if\s*\(failed\)\s*end_failed\(\);", lf) is not None
       and re.search(r"radio_mode_keep\(RADIO_FM, f, -1\);\s*tx_guard_cp_left\(\);\s*\}?$", body(ck_, "left").strip()) is not None
       and len(re.findall(r"\btx_guard_cp_left\(", ck_)) == 1
       and lf.find("if (!off_now)") < lf.find("put_back(to,") < lf.rfind("end_failed();") < lf.find("off_now = 0;")
       and len(re.findall(r"\boff_now = ", cpt)) == 3 and re.sub(r"\s+", " ", ef).strip(" {}")
       == "taskENTER_CRITICAL(); tx_guard_cp_back(); if (home.ch) tx_guard_cp_pick(); off_now = 0; taskEXIT_CRITICAL();",
       "cp_tune.c left(): decided in one step, and no pick (the GUI task's) until it is done")
    ok(re.search(r"taskENTER_CRITICAL\(\);\s*radio_filter_before = -1;\s*if\s*\(failed && radio_want_seq == pick_seq\)\s*radio_want_filter = -1;"
                 r"\s*taskEXIT_CRITICAL\(\);", lf) is not None and len(re.findall(r"\bradio_want_filter = -1;", cpt + ck_)) == 1
       and "radio_filter_before = -1;" in body(ck_, "left"),
       "left(): a filter asked together with the leaving is not dropped")
    ok(0 <= lf.find("put_back(to,") < lf.rfind("end_failed();") and re.search(r"if\s*\(failed\)\s*end_failed\(\);\s*off_now = 0;", lf)
       is not None and len(re.findall(r"\btx_guard_cp_back\(", cpt)) == 1 and len(re.findall(r"\bend_failed\(\);", cpt)) == 2
       and lf.count("end_failed();") == 2 and re.search(r"settings_update\(put_set, \(void \*\)f\);\s*in_force\(f\);\s*dr_access_put\(a\);\s*vfo_on = f == &was && was\.cp_ch;",
                                         body(cpt, "put_back"))
       is not None, "cp_tune.c left(): the settings, what is in force and D-STAR's repeater, then the refusal ends")
    # a way home given up: by where the radio is once the last request is carried out or refused, not by what was asked
    ok(re.search(r"if\s*\(given_up && \(!vfo_on \|\| \(cur\.ch && radio\.hz == cur\.rx_hz\)\)\)\s*\{\s*if\s*\(!vfo_on\)\s*cp_tune_forget\(\);\s*"
                 r"end_failed\(\);\s*return;\s*\}\s*was_on = failed && !given_up && was\.cp_ch && radio\.hz == was_cur\.rx_hz;", lf) is not None,
       "cp_tune.c left(): a way home given up ends on the VFO, or on the channel the radio is still on")
    sh_ = re.sub(r"\s+", " ", body(cpt, "still_home")).strip()
    ok(re.search(r"^\{? ?if \(home\.have && radio\.hz == home\.hz && !\(home\.to_vfo && home\.hz == home\.vfo_hz\)\) \{ go_home\(-1\); return 1; \} "
                 r"home\.ch = home\.have = home\.off = 0; return 0;", sh_) is not None and len(re.findall(r"\bstill_home\(\)", cpt)) == 1,
       "cp_tune.c still_home(): on the channel's frequency the way home goes on, whatever was asked")
    lg = body(cpt, "let_go")
    at = [lg.find(w) for w in ("taskENTER_CRITICAL();", "radio_cp_leave = left;", "home.off = 1;", "tx_guard_cp_pick();",
                               "radio_request(radio_want_hz, radio_want_mode);", "tx_guard_cp_asked(radio_want_seq);", "taskEXIT_CRITICAL();")]
    ok(at[0] >= 0 and at == sorted(at) and len(set(at)) == len(at) and "return" not in lg and "home.ch" not in lg
       and "tx_guard_cp_drop" not in lg and "cp_tune_forget" not in lg and len(re.findall(r"\bhome\.off = 1;", cpt)) == 1,
       "cp_tune.c let_go(): refused on until the request asked again is carried out or refused; the channel kept for left(): %s" % at)
    gh = body(cpt, "go_home")
    at = [gh.find(w) for w in ("tx_guard_cp_pick();", "radio_request(home.hz, mode);", "home.seq = radio_want_seq;", "home.off = home.to_vfo = 0;")]
    ok(at[0] >= 0 and at == sorted(at) and len(set(at)) == len(at),
       "cp_tune.c go_home(): refused first, then the request and its number: %s" % at)
    ok(re.search(r"return left_rules\(\) && !off_now && !home\.ch && !\(vfo\.hz == gone\.c\.rx_hz && settings_held\(\)\);",
                 body(cpt, "refused_leave")) is not None
       and "return !vfo_on && gone.c.ch && tx_guard_cp_on(&g) && g.hz == gone.c.rx_hz;" in body(cpt, "left_rules")
       and re.search(r"return &cur;\s*return left_rules\(\) \? &gone\.c : 0;", body(cpt, "cp_tune_channel")) is not None and len(re.findall(r"\bgone\.c = ", cpt)) == 1
       and len(re.findall(r"\bgone = ", cpt)) == 0, "cp_tune.c refused_leave(): the guard still on the channel just left")
    bp = re.sub(r"\s+", " ", body(cpt, "base_place"))
    ok("if (home.have) { base_hz = home.vfo_hz; vfo_mode = home.vfo_mode; } else if (homing) { base_hz = home.hz;" in bp
       and "} else if (!tx_guard_cp_at(radio.hz, &g)) { base_hz = radio.hz;" in bp
       and "} else if (!tx_guard_cp_on(&g)) { base_hz = gone.to;" in bp and "} else { base_hz = vfo.hz; }" in bp
       and re.search(r"if\s*\(!vfo_on\)\s*base_place\(\);\s*tx_guard_cp_pick\(\);", ct) is not None
       and "base_hz" in body(cpt, "put_base") and "radio.hz" not in body(cpt, "put_base"),
       "cp_tune.c base_place(): a channel's frequency never kept as the VFO's")
    fc_ = body(cpt, "in_force")
    ok(all(w in fc_ for w in ("tone_cfg_load(&radio_tone,", "dvf_load(&dv_filter,", "duplex_load_dir(", "txfreq_set_split(",
                              "txfreq_set_dtx(")), "cp_tune.c in_force(): tone, receive filters, DUP, SPLIT and dTX")
    ok("tx_guard_cp_leave();" in (cl := body(cpt, "cp_tune_leave"))
       and cl.find("cp_tune_keying()") < cl.find("tx_guard_cp_leave();") < cl.find("put_back("),
       "cp_tune_leave(): nothing while keyed; every key-up refused, then the settings")
    ok(re.search(r"if\s*\(cp_tune_keying\(\)\)\s*return -2;\s*if\s*\(off_now \|\| !tx_guard_cp_on\(&c\)\)\s*return -3;\s*"
                 r"if\s*\(c\.hz == hz\)\s*return 0;\s*if\s*\(!radio_can_tune\(hz\)\)\s*return -1;\s*tx_guard_cp_leave\(\);", cl) is not None
       and re.search(r"if\s*\(!vfo_on && !off_now\)\s*\{\s*if\s*\(\(home\.ch && home\.have\) \|\| refused_leave\(\)\)\s*return -3;\s*"
                         r"if\s*\(home\.ch && !home\.off\)\s*let_go\(\);\s*return 0;\s*\}", cl)
       is not None and not re.search(r"\bhome\.hz = 0;", cpt) and len(re.findall(r"return 0;", cl)) == 3 and re.search(r"return 0;\s*\}$", cl.strip()) is not None,
       "cp_tune_leave(): 0 only when the page may go on; keyed, under a pick or half way off: said so")
    # the settings file never holds a channel's values
    tc = body(cpt, "to_card")
    ok(re.search(r"if\s*\(vfo_on\)\s*\{.*put_own\(s, &vfo\);\s*s->cp_ch = ch;\s*s->cp_crc = crc;\s*\}", tc, flags=re.S) is not None,
       "cp_tune.c to_card(): the operator's own values, and the channel's number")
    setc = strip_comments((root / "rtos/settings.c").read_text(encoding="utf-8"))
    ok(len(re.findall(r"\bsettings_card\(&s\);", setc)) == 2, "settings.c: both files (the settings, their copy) through settings_card")
    ss = body(setc, "settings_set")
    ok(re.search(r"if\s*\(s->cp_ch != ch\)\s*old = now;\s*memcpy\(&now, s, sizeof now\);\s*if\s*\(s->cp_ch != ch\)\s*put_own\(&now, &old\);", ss)
       is not None and 0 <= ss.find("taskENTER_CRITICAL();") < ss.find("old = now;") < ss.find("put_own(&now, &old);") < ss.rfind("taskEXIT_CRITICAL();")
       and len(re.findall(r"\} own\[\] = \{", (root / "rtos/settings_own.h").read_text(encoding="utf-8"))) == 1
       and not re.search(r"\bown\[\]", cpt + setc),
       "settings_set(): what a pick or a leaving sets, never from a copy of the other side of it; one list")
    ok(0 <= ss.find("ch = now.cp_ch;") < ss.find("memcpy(&now, s") < ss.find("now.cp_ch = ch;")
       and 0 <= ss.find("crc = now.cp_crc;") < ss.find("memcpy(&now, s") < ss.find("now.cp_crc = crc;"),
       "settings_set(): never takes the code plug channel from its copy")
    # another program about to start: no pick after what is saved or carried
    lv = body(mainc, "app_leaving")
    at = [lv.find(w) for w in ("cp_tune_close();", "settings_save();", "hotspot_off_wait(")]
    ok(at[0] >= 0 and at == sorted(at) and len(set(at)) == 3,
       "main.c app_leaving(): no pick any more, then the settings saved: %s" % at)
    ok(body(cpt, "cp_tune_close").strip(" {}\n") == "closing = 1;" and body(cpt, "cp_tune_open").strip(" {}\n") == "closing = 0;"
       and len(re.findall(r"\bclosing\s*=(?!=)", cpt)) == 2 and len(re.findall(r"\bcp_tune_open\(\);", mainc)) == 1,
       "cp_tune.c: leaving ends only at the remote task's next turn")
    tg = body(cpt, "to_guard")
    ok(re.search(r"\.rx_only = v->tx_off \|\| \(v->ns & CPT_N_PARTS\),", tg) is not None and len(re.findall(r"\bto_guard\(", cpt)) == 2
       and "to_guard(v, id)" in body(cpt, "put_all") and "tx_guard_cp_channel(&g);" in tg
       and re.search(r"\.rule = c->tx_rule == SBX_CP_RULE_ALWAYS \? TXG_CP_ALWAYS\s*"
                     r": c->tx_rule == SBX_CP_RULE_CC_FREE && c->mode == RADIO_DMR \? TXG_CP_CC_FREE : TXG_CP_FREE,", tg) is not None,
       "cp_tune.c: a part not to be had makes the channel receive only (to_guard); a rule not known is CHANNEL FREE")
    ok(re.search(r"tx_off = \(c->flags & SBX_CP_FLAG_TX_OFF\) \|\| !c->tx_hz\b", ct) is not None, "cp_tune(): TX off, or no TX frequency")
    ok(re.search(r"if\s*\(no\s*\|\|\s*dv_tx_sends\(v->c->mode, s\)\s*!=\s*id\)\s*v->ns\s*\|=\s*CPT_N_DV;", body(cpt, "put_all"))
       is not None, "cp_tune.c: a DV channel whose codes a PTT would not send is receive only")
    kb = body(cpt, "cp_tune_keying")
    ok(all(w in kb for w in ("radio_tx.on", "radio_tx_hold", "radio_want_tx", "gen_tx_now()")),
       "cp_tune_keying(): transmitting, a tail, a key-up asked or a data transmission queued")
    ok(not re.search(r"\bsettings_set\(", cpt), "cp_tune.c saves through settings_update only")
    ok(not re.search(r"\bsettings_set\(", body(strip_comments((root / "app/cs_ui.c").read_text()), "cs_save")),
       "cs_save() saves through settings_update")
    # a start: nothing keys until the channel is picked again, or known gone
    lo = body(cpt, "cp_tune_load")
    ok(re.search(r"if\s*\(!s->cp_ch\)\s*return;\s*if\s*\(moved\)\s*\{\s*cp_tune_forget\(\);\s*return;\s*\}", lo) is not None
       and 0 <= lo.find("tx_guard_cp_pick();") < lo.find("home.ch = s->cp_ch;"),
       "cp_tune_load(): every key-up refused from the start")
    hp = body(cpt, "cp_tune_home_poll")
    ok(re.search(r"if\s*\(r == CPL_DONE && \(home\.have \|\| cp_tune_crc\(&c\) == home\.crc\)\)\s*\{\s*homing = 1;", hp) is not None
       and re.search(r"if\s*\(r == -2 \|\| r == -3\)\s*\{\s*tx_guard_cp_pick\(\);\s*return CPT_HOME_NONE;", hp) is not None
       and re.search(r"home_off\(\);\s*return CPT_HOME_LOST;\s*\}$", hp.strip()) is not None
       and re.search(r"if\s*\(radio_want_seq != home\.seq && radio_want_hz != home\.hz\)\s*\{\s*let_go\(\);\s*"
                     r"return CPT_HOME_NONE;\s*\}", hp) is not None
       and re.search(r"^\W*struct sbx_cp_channel c;\s*int r = CPL_DONE;\s*if\s*\(!radio\.rx \|\| cp_tune_keying\(\) \|\| tx_guard_cp_failed\(\) \|\| off_now\)\s*"
                     r"return CPT_HOME_NONE;\s*if\s*\(refused_leave\(\) && radio_want_hz == gone\.c\.rx_hz\)\s*\{\s*taskENTER_CRITICAL\(\);\s*"
                     r"home\.c = gone\.c;[^{}]*go_home\(-1\);\s*taskEXIT_CRITICAL\(\);\s*\}\s*"
                     r"if\s*\(!home\.ch \|\| home\.off\)\s*return CPT_HOME_NONE;", hp) is not None
       and re.search(r"if\s*\(r == -3 && settings_held\(\)\)\s*\{\s*taskENTER_CRITICAL\(\);\s*radio_request\(home\.have \? home\.vfo_hz : home\.hz, "
                     r"home\.have \? home\.vfo_mode : -1\);\s*home\.to_vfo = 1;\s*taskEXIT_CRITICAL\(\);\s*let_go\(\);\s*return CPT_HOME_NONE;\s*\}",
                     hp) is not None and len(re.findall(r"\bhome\.to_vfo = 1;", cpt)) == 1 and hp.count("let_go();") == 2
       and len(re.findall(r"tx_guard_cp_drop\(", hp)) == 0 and len(re.findall(r"\bhome_off\(\);", cpt)) == 1
       and re.search(r"home\.ch = home\.have = 0;\s*tx_guard_cp_drop\(\);\s*if\s*\(!vfo_on\)\s*cp_tune_forget\(\);", body(cpt, "home_off")) is not None,
       "cp_tune_home_poll(): the same channel, else the VFO and the channel forgotten; not now is still refused")
    # the way home: refused first, the request, its number and its frequency in one step, wherever the radio is
    ho = body(cpt, "cp_tune_home")
    at = [ho.find(w) for w in ("return 0;", "taskENTER_CRITICAL();", "if (home.ch) {", "if (home.ch != w->c.ch)",
                               "mode = home.have ? home.c.mode : -1;", "go_home(mode);",
                               "} else if (vfo_on && tx_guard_cp_waiting() && !tx_guard_cp_failed()) {", "radio_request(cur.rx_hz, cur.mode);",
                               "pick_seq = radio_want_seq;", "tx_guard_cp_asked(radio_want_seq);", "home.c = w->c;", "home.hz = w->c.rx_hz;",
                               "home.have = !w->unread;", "home.ch = w->c.ch;", "if (tx_guard_cp_failed()) {", "radio_request(home.hz, mode);",
                               "home.seq = radio_want_seq;", "taskEXIT_CRITICAL();")]
    ok(at[0] >= 0 and at == sorted(at) and ho.count("return 0;") == 1 and "tx_guard_cp_vfo" not in ho
       and re.search(r"if\s*\(!w->c\.ch \|\| \(hz != w->c\.rx_hz && \(!w->at \|\| hz != w->at\)\)\)\s*return 0;", ho) is not None
       and re.search(r"if\s*\(w->to && hz == w->at\)\s*\{\s*radio_request\(w->to, w->to_mode\);\s*return 1;\s*\}", ho) is not None
       and re.search(r"if\s*\(!w->c\.ch && picked_at\(hz\)\)\s*\{\s*radio_request\(hz, -1\);\s*return 1;\s*\}", ho) is not None
       and re.search(r"r = vfo_on && \(tx_guard_cp_on\(&g\) \? g\.hz == hz\s*: tx_guard_cp_waiting\(\) && !tx_guard_cp_failed\(\) && "
                     r"cur\.ch && cur\.rx_hz == hz\);", body(cpt, "picked_at")) is not None
       and len(re.findall(r"\bradio_request\(", ho)) == 4 and ho.count("go_home(mode);") == 2
       and re.search(r"if\s*\(!tx_guard_cp_failed\(\) \|\| home\.off\)\s*go_home\(mode\);", ho) is not None
       and re.search(r"\}\s*else\s*\{\s*go_home\(mode\);\s*\}\s*\}\s*taskEXIT_CRITICAL\(\);", ho) is not None
       and len(re.findall(r"\bhome\.\w+ = ", ho)) == 10,
       "cp_tune_home(): the channel's frequency never asked for without the channel: %s" % at)
    # where the way home is from: read in one step (the reference check's task is not the GUI's), into the page's own
    fr = body(cpt, "cp_tune_from")
    ok(0 <= fr.find("taskENTER_CRITICAL();") < fr.find("cp_tune_channel()") < fr.find("w->hz = radio.hz;") < fr.find("w->c = *c;")
       < fr.rfind("taskEXIT_CRITICAL();") and fr.count("return") == 0 and not re.search(r"\bhome\.\w+ = ", fr),
       "cp_tune_from(): the channel, the frequency and the mode in one step; nothing kept but the page's own")
    # a page beginning as a way home is let go, the radio not moved: the channel the radio is still on is its, whether the
    # way home's own was read or not. Never "its frequency, no channel": a receive-only one would be keyed as the VFO
    ok(re.search(r"if\s*\(!c && home\.off && radio\.hz == radio_want_hz && !\(home\.have && radio\.hz == home\.hz\)\)\s*\{\s*"
                 r"if\s*\(cur\.ch && radio\.hz == cur\.rx_hz && tx_guard_cp_at\(radio\.hz, &g\)\)\s*c = &cur;\s*\}\s*"
                 r"else if\s*\(!c && home\.off && \(!home\.have \|\| radio_want_hz != home\.hz\)\)\s*\{\s*w->at = radio\.hz;", fr) is not None,
       "cp_tune_from(): the channel the radio has not left is never lost")
    # every page that takes the radio elsewhere and puts it back: by the channel it was on
    for rel in ("app/dv_rpt_ui.c", "app/emg_ui.c", "app/refcal.c", "app/scout_run.c", "app/sweep_tx.c"):
        t = strip_comments((root / rel).read_text(encoding="utf-8"))
        w = re.findall(r"\bcp_tune_from\(&((?:\w+\.)?cp_from)\);", t)
        ok(len(w) == 1 and re.findall(r"\bcp_tune_home\(([^,]+),", t) == ["&" + w[0]]
           and len(re.findall(r"\bstruct cp_tune_way cp_from;", t)) == 1 and t.count("cp_from") == 3 + t.count("cp_from.")
           and (w[0] != "cp_from" or "static struct cp_tune_way cp_from;" in t),
           "%s: back to the code plug channel it was on, not to its frequency" % rel)
    t = body(strip_comments((root / "app/refcal.c").read_text(encoding="utf-8")), "run")
    ok(re.search(r"cp_tune_from\(&cp_from\);\s*old_hz = cp_from\.hz;\s*old_mode = cp_from\.mode;", t) is not None,
       "refcal.c: what it goes back to is what cp_tune_from() read, not read again")
    t = body(strip_comments((root / "app/scout_run.c").read_text(encoding="utf-8")), "scout_run_start")
    ok(re.search(r"if\s*\(!scout_run_running\(\)\)\s*cp_tune_from\(&cp_from\);", t) is not None
       and "cp_from.hz, cp_from.mode," in t and "radio.hz" not in t, "scout_run.c: the same, and a running scan's kept")
    t = strip_comments((root / "app/dv_rpt_ui.c").read_text(encoding="utf-8"))
    ok(re.search(r"!cp_tune_home\(&d\.cp_from, d\.out_hz, d\.out_mode\)\)\s*radio_request\(d\.out_hz, -1\);", body(t, "back")) is not None
       and body(t, "on_listen").find("cp_tune_from(&d.cp_from);") < body(t, "on_listen").rfind("to_input(out)")
       and "radio_request(in, tuned_mode());" in body(t, "to_input") and len(re.findall(r"\bradio_request\(", t)) == 2,
       "dv_rpt_ui.c: the way home asked first, the input in the mode it is in")
    for rel, call in (("app/main.c", "cp_tune_load(&s, apps_back_moved());"), ("sim/sim_main.c", "cp_tune_load(&s, 0);")):
        t = strip_comments((root / rel).read_text(encoding="utf-8"))
        ok(t.count(call) == 1 and 0 <= t.find("tx_enable_load(&s);") < t.find(call),
           "%s: the code plug channel read at the start, Transmit OFF before it" % rel)
    # a page that sets a D-STAR route of its own with its frequency: off the channel before the route is set
    for rel, first, last in (("app/dr_ui.c", "dr_access_set(r1", "radio_request(r->hz, RADIO_DV);"),
                             ("app/dvmem_ui.c", "cs_save(DV_CS_R1", "radio_request(r->hz, r->mode);")):
        u = body(strip_comments((root / rel).read_text(encoding="utf-8")), "use")
        m = re.search(r"if\s*\(\(left = cp_tune_leave\(r->hz, " + re.escape(last.split(", ")[1][:-2]) + r"\)\) != 0\)\s*\{\s*"
                      r"menu_ui_note\(left == -2 \? tr\(STR_CP_TRANSMITTING\) : tr\(STR_CP_PICK_BUSY\)\);\s*return;\s*\}", u)
        ok(m is not None and m.end() <= u.find(first) < u.find(last)
           and not re.search(r"\b(cs_save|dr_access_set|radio_request|radio_want_\w+\s*=)", u[u.find("r = "):m.start()]),
           "%s use(): off a code plug channel, or refused with nothing saved; then its route, then the frequency" % rel)
    # a page that sets one of them without tuning: the VFO's or the channel's, never while one goes over to the other
    st = body(cpt, "cp_tune_stay")
    ok(re.search(r"if\s*\(!vfo_on && !off_now && !\(home\.ch && home\.have\) && !refused_leave\(\)\)\s*return 0;\s*"
                 r"if\s*\(vfo_on && !off_now && tx_guard_cp_on\(&c\) && \(!radio_want_hz \|\| radio_want_hz == c\.hz\)\)\s*return 0;\s*"
                 r"return cp_tune_keying\(\) \? -2 : -3;", st) is not None and st.count("return") == 3,
       "cp_tune_stay(): on the VFO, or on a channel with no retune asked")
    u = body(strip_comments((root / "app/dr_ui.c").read_text(encoding="utf-8")), "use")
    ok(re.search(r"if\s*\(d\.sel == 0\)\s*\{\s*if\s*\(\(left = cp_tune_stay\(\)\) != 0\)\s*\{\s*"
                 r"menu_ui_note\(left == -2 \? tr\(STR_CP_TRANSMITTING\) : tr\(STR_CP_PICK_BUSY\)\);\s*return;\s*\}\s*"
                 r"dr_access_get\(&a\);\s*if \(a\.set && a\.offset_hz\)\s*duplex_clear\(\);\s*dr_access_clear\(\);", u)
       is not None, "dr_ui.c use(): DIRECT asks first")
    t = strip_comments((root / "app/cs_ui.c").read_text(encoding="utf-8"))
    for fn in ("on_cq", "on_direct", "on_kbd", "on_rx_ur", "on_rx_rpt"):
        u = body(t, fn)
        ok(0 <= u.find("not_now()") < u.find("cs_save(") and re.search(r"not_now\(\)\)\s*return;", u) is not None,
           "cs_ui.c %s(): the same" % fn)
    ok("cp_tune_stay();" in body(t, "not_now") and len(re.findall(r"\bcs_save\(", t)) == 10, "cs_ui.c: every cs_save() after it")
    u = body(strip_comments((root / "app/dvmode_ui.c").read_text(encoding="utf-8")), "tx_done")
    ok(0 <= u.find("} else if ((bad = cp_tune_stay()) != 0) {") < u.find("} else {") < u.find("dv_tx_store(") < u.find("settings_set(&s);"),
       "dvmode_ui.c tx_done(): the same")
    # and the receive filters: the row's keys, the MAIN dial, the RX group list
    t = strip_comments((root / "app/dvmode_ui.c").read_text(encoding="utf-8"))
    sets = r"\bdvf_set\(&dv_filter|\bdvf_group_parse\(&dv_filter|\bdvf_use_heard\(&dv_filter"
    ok("int r = cp_tune_stay();" in body(t, "not_now") and len(re.findall(sets, t)) == 5
       and sum(len(re.findall(sets, body(t, fn))) for fn in ("on_key", "dvmode_ui_dial", "grp_done")) == 5
       and all(re.search(r"\bnot_now\(\)\)\s*return;", b := body(t, fn)) is not None and b.find("not_now()") < re.search(sets, b).start()
               for fn in ("on_key", "dvmode_ui_dial", "grp_done")),
       "dvmode_ui.c: no receive filter changed while a code plug channel is set or left")
    # a command's change of what a pick sets: looked at, set and saved in one step, or said not kept
    ok(re.search(r"int r = cp_tune_stay\(\);\s*return r \? r : now != turns \? -3 : 0;", body(cpt, "stay_since")) is not None
       and len(re.findall(r"\bturns\+\+;", cpt)) == 2 and re.search(r"turns\+\+;\s*\}$", body(cpt, "put_back").strip()) is not None
       and ct.find("tx_guard_cp_pick();") < ct.find("turns++;") < ct.find("settings_update(put_base"),
       "cp_tune.c: a pick and a leaving's end each counted")
    for fn, does in (("cp_tune_tone", "radio_tone = *c;"), ("cp_tune_dup", "duplex_cmd(argc, argv)"),
                     ("cp_tune_dup_rev", "duplex_set_reverse(mode, to, dir);")):
        b = body(cpt, fn)
        ok(0 <= b.find("taskENTER_CRITICAL();") < b.find("= stay_since(now))") < b.find(does) < b.find("taskEXIT_CRITICAL();")
           and b.count("return") == 1, "%s(): looked at, set and saved in one step" % fn)
    uc = strip_comments((root / "app/ui_cmd.c").read_text(encoding="utf-8"))
    for fn, calls in (("cmd_tone", ("cp_tune_tone(&c, now)",)), ("tone_scan_cmd", ("cp_tune_tone(&c, now)",)),
                      ("cmd_dup", ("cp_tune_dup(argc, argv, now, &r)", "cp_tune_dup_rev(mode, to, dir, now)"))):
        b = body(uc, fn)
        ok(b.strip(" {\n").startswith("unsigned now = cp_tune_now();")
           and all(re.search(r"if\s*\(" + re.escape(c) + r"\)\s*\{\s*return not_kept\(", b) is not None for c in calls)
           and not re.search(r"\b(settings_set|settings_update|duplex_set\w*|duplex_store\w*|radio_request)\(|\bradio_tone\s*=[^=]", b),
           "ui_cmd.c %s(): what it read is written only if nothing was picked or left since, else it says so" % fn)
    ru = strip_comments((root / "app/radio_ui.c").read_text(encoding="utf-8"))
    ok(len(re.findall(r"\bradio_tone\s*=[^=]", ru)) == 0 and ru.count("not_now(cp_tune_tone(&c, cp_tune_now()))") == 2
       and len(re.findall(r"\bduplex_set\(", ru)) == 2 and "if (not_now(cp_tune_stay()))" in ru[:ru.find("duplex_set(")]
       and "if (not_now(cp_tune_dup_rev(tuned_mode(), to, d, cp_tune_now())))" in ru,
       "radio_ui.c: the FUNCTION and MULTI keys the same")
    ft = body(ru, "func_tapped")
    ok(re.search(r"if\s*\(i == F_SPLIT && not_now\(cp_tune_stay\(\)\)\)\s*return;\s*func_state\[i\] = !func_state\[i\];", ft) is not None
       and len(re.findall(r"\btxfreq_set_split\(", ru)) == 1 and ft.find("F_SPLIT && not_now(") < ft.find("txfreq_set_split("),
       "radio_ui.c: SPLIT the same")
    ok(re.search(r"if\s*\(!not_now\(cp_tune_stay\(\)\)\)\s*\{\s*txfreq_set_dtx\(!txfreq_dtx\(\)\);\s*txfreq_keep\(\);", ru) is not None
       and len(re.findall(r"\btxfreq_set_dtx\(", ru)) == 1, "radio_ui.c: dTX the same")
    # an app: told of the channel (the launch block), or its Transmit OFF
    ag = body(files.get(root / "app/apps.c", ""), "go")
    ok(0 <= ag.find("cp_tune_close();") < ag.find("on = cp_tune_carry(&s.in.cp);") < ag.find("if (on < 0)") < ag.find("handover_set_tx(")
       < ag.find("remote_task_run_app(") and "s.in.has_cp = on > 0;" in ag
       and re.search(r"if\s*\(on < 0\)\s*\{\s*struct handover gone;\s*why = \"[^\"]+\";\s*handover_take\(HANDOVER, &gone\);\s*\}", ag)
       is not None,
       "apps.c go(): no app started while a code plug channel is set or left; the channel in the launch block")
    ok(re.search(r"if\s*\(\(carry & TX_CARRY_CP\) && !\(e\.knows & APP_K_CP\) && \(carry & TX_CARRY_ON\)\)\s*\{\s*carry &= ~TX_CARRY_ON;",
                 ag) is not None and ag.find("carry &= ~TX_CARRY_ON;") < ag.find("handover_set_tx("),
       "apps.c go(): an app that does not know the channel starts with Transmit OFF")
    ok(re.search(r"tx_guard_cp_vfo\(\)\s*\?\s*0\s*:\s*TX_CARRY_CP", body(te, "tx_enable_carry")) is not None,
       "tx_enable_carry(): the app told that the radio is not on the operator's VFO")
    kit = strip_comments((root / "apps/kit/app_kit.c").read_text(encoding="utf-8"))
    kc = body(kit, "card_ready")
    ok(0 <= kc.find("cp_kit_load(kit_launch())") < kc.find("tx_enable_load_carried(&s, tx_carried);"),
       "app_kit.c: the channel in force before Transmit is judged")
    ok(len(re.findall(r"\bcp_kit_start\(in, [01], &hz, &mode\);", kit)) == 2 and len(re.findall(r"\bradio_set\(", kit)) == 1
       and max(m.start() for m in re.finditer(r"\bcp_kit_start\(", kit)) < kit.find("radio_set(hz, mode);"),
       "app_kit.c: on the channel before the radio is up")
    ck = strip_comments((root / "app/cp_kit.c").read_text(encoding="utf-8"))
    ok(re.search(r"\.rx_only = c->rx_only, \.rule = c->rule", body(ck, "cp_kit_load")) is not None
       and re.search(r"if\s*\(!in->has_cp \|\| !c->hz \|\| c->mode >= RADIO_MODES \|\| c->back > RADIO_MODES\)\s*return 0;\s*"
                     r"radio_cp_leave = left;\s*tx_guard_cp_put\(&g\);\s*return 1;", body(ck, "cp_kit_load")) is not None,
       "cp_kit.c: the channel as ShackBox has it, receive only and rule too, or none")
    ok("settings_set(" not in strip_comments((root / "app/voice_radio.c").read_text(encoding="utf-8")),
       "voice_radio.c saves through settings_update, never an older whole copy")
    # REV: the direction and the frequency asked together, saved together
    for rel in ("app/radio_ui.c", "app/ui_cmd.c"):
        t = strip_comments((root / rel).read_text(encoding="utf-8"))
        ok(len(re.findall(r"\bcp_tune_dup_rev\(", t)) == 1 and "duplex_set_reverse(" not in t
           and len(re.findall(r"\bduplex_reverse\(", t)) == 1, "%s: REV's direction set with its tuning" % rel)
    ok(re.search(r"taskENTER_CRITICAL\(\);\s*if\s*\(!\(n = stay_since\(now\)\)\)\s*\{\s*duplex_set_reverse\([^;]*;\s*"
                 r"radio_request\(to, -1\);\s*\}\s*taskEXIT_CRITICAL\(\);", body(cpt, "cp_tune_dup_rev")) is not None,
       "cp_tune_dup_rev(): the direction and the frequency in one step")
    ok("duplex_store_dir(s);" in body(mainc, "put_dials") and "s.dup_dir != duplex_dir_saved()" in body(mainc, "dsp_task"),
       "main.c put_dials(): DUP's direction saved with the frequency (REV)")
    ok(re.search(r"if\s*\(tx_guard_cp_vfo\(\) && !hotspot_tuned\(\)\)\s*radio_ui_remember\(s\);", body(mainc, "put_dials")) is not None
       and len(re.findall(r"\bradio_ui_remember\(", mainc)) == 1,
       "main.c put_dials(): a channel's frequency, or the hotspot's (RF MODE AUTO), never saved as the operator's VFO")
    ok("tx_guard_cp_vfo() && !hotspot_tuned() && (" in body(mainc, "dsp_task"),
       "main.c dsp_task(): nor a save asked for because of it")
    # the receiver's own values saved alone (settings_update), never an
    # older copy of the settings over what a pick has just saved
    ok("settings_set(" not in body(mainc, "dsp_task"),
       "main.c dsp_task(): the dials saved through settings_update, a pick's values never lost to an older copy")
    cp_allowed = {"tx_guard_cp_pick", "tx_guard_cp_asked", "tx_guard_cp_waiting", "tx_guard_cp_channel",
                  "tx_guard_cp_failed", "tx_guard_cp_back", "tx_guard_cp_drop", "tx_guard_cp_left", "tx_guard_cp_leave", "tx_guard_cp_away",
                  "tx_guard_cp_at", "tx_guard_cp_on", "tx_guard_cp_vfo",
                  "tx_guard_band_of"}           # reads the plan: a TX in another band is receive only
    # dTX: a pick turns it off, and only that; else it is the operator's own put back
    ok(re.findall(r"\btxfreq_set_dtx\([^;]*;", cpt) == ["txfreq_set_dtx(s->dtx_on == TXF_SAVED_ON);", "txfreq_set_dtx(0);"]
       and "txfreq_set_dtx(0);" in ct and re.findall(r"\bin_force\(([^)]*)\);", cpt) == ["f", "&vfo"]
       and re.findall(r"^ +put_back\(([^;]*)\);", cpt, flags=re.M) == ["&was, &was_acc", "to, was_on ? &was_acc : &vfo_acc", "&vfo, &vfo_acc"]
       and re.findall(r"^\s*(was|vfo) = ([^;]*);", cpt, flags=re.M) == [("was", "*s"), ("vfo", "*s")]
       and re.findall(r"[^;{]*->dtx_on\s*=(?!=)[^;]*;", cpt)
       == re.findall(r"[^;{]*->dtx_on = txfreq_dtx\(\) \? TXF_SAVED_ON : 0;", cpt)
       + re.findall(r"[^;{]*s->split_on = s->dtx_on = 0;", cpt)
       and "s->dtx_on = txfreq_dtx() ? TXF_SAVED_ON : 0;" in body(cpt, "put_base")
       and "s->split_on = s->dtx_on = 0;" in body(cpt, "put_all"),
       "cp_tune.c: dTX only turned off by a pick, and put back as the operator had it")
    ok(re.findall(r"\btxfreq_set_dtx\([^;]*;", ck) == ["txfreq_set_dtx(s.dtx_on == TXF_SAVED_ON);", "txfreq_set_dtx(0);"]
       and "txfreq_set_dtx(0);" in body(ck, "cp_kit_start"), "cp_kit.c: dTX off on the channel, else the operator's own")
    for p, s in files.items():
        rel = p.relative_to(root).as_posix()
        if re.match(r"app/cp_\w+\.c$", rel):
            used = set(re.findall(r"\btx_guard_\w+(?=\s*\()", s))
            if rel == "app/cp_kit.c":           # an app's start: the channel ShackBox is on, nothing else
                ok(used <= {"tx_guard_cp_put", "tx_guard_cp_at", "tx_guard_cp_left"}, "cp_kit.c: only the channel's own calls (%s)" % sorted(used))
                used = set()
            if rel == "app/cp_tune.c":          # and whether a transmission is under way: nothing picked or left then
                ok("tx_guard_keyed_now" in body(s, "cp_tune_keying") and len(re.findall(r"\btx_guard_keyed_now\(", s)) == 1,
                   "cp_tune_keying(): from tx_guard's key-up on, before radio_tx.on")
                used.discard("tx_guard_keyed_now")
            ok(used <= cp_allowed, "%s: only the code plug channel's tx_guard calls (%s)" % (rel, sorted(used - cp_allowed)))
            if rel in ("app/cp_tune.c", "app/cp_kit.c"):        # exactly those two each, checked above
                s = s.replace("txfreq_set_dtx(0);", "", 1).replace("txfreq_set_dtx(s->dtx_on == TXF_SAVED_ON);", "", 1)
                s = s.replace("txfreq_set_dtx(s.dtx_on == TXF_SAVED_ON);", "", 1)
            hit = re.search(r"\bradio_tx_(power|drive|ask|level|fidv|didv)\b|\bradio_want_tx\s*=(?!=)|\bvox_\w+\s*\(|"
                            r"\bdv_tx_unlock|\bfdv\w*unlock|\btest_fpga|\bradio_net_ptt\b|\bcw_key\w*\(|"
                            r"\bgen_tx_(?!now\b)\w+\s*\(|\btxfreq_set_dtx\b|\bduplex_set_offset\b|\bduplex_set_auto\b|"
                            r"\btx_enable_\w+\s*\(|\bradio_tx_hold\s*=(?!=)|\bradio_tx\.\w+\s*=(?!=)", s)
            ok(hit is None, "%s changes nothing of transmit (%s)" % (rel, hit.group(0) if hit else ""))
        if rel != "app/cp_tune.c" and rel != "drivers/tx_guard.c":
            ok(not re.search(r"\btx_guard_cp_(pick|asked|channel|back|drop|fail|leave)\(", s),
               "%s sets or lets go a code plug channel (cp_tune.c only)" % rel)
            ok(rel == "app/cp_kit.c" or not re.search(r"\btx_guard_cp_put\(", s),
               "%s puts the radio on a code plug channel (cp_kit.c only)" % rel)
        if rel != "drivers/duplex.c" and rel != "drivers/tx_guard.c":
            ok(not re.search(r"\btx_guard_cp_around\(", s), "%s sets talk around (duplex.c only)" % rel)
        if rel not in ("drivers/radio.c", "drivers/tx_guard.c", "sim/fake_radio.c"):
            ok(not re.search(r"\btx_guard_(set_dial|cp_tuned|cp_sends|cp_hand|set_air)\(", s),
               "%s tells tx_guard where the radio is or what it hears (radio.c only)" % rel)
        if rel not in ("app/cp_tune.c", "app/cp_kit.c", "drivers/tx_guard.c"):
            ok(not re.search(r"\btx_guard_cp_left\(", s),
               "%s says the settings are back (only what puts them back does)" % rel)
        if rel != "drivers/tx_guard.c":
            ok(not re.search(r"\bcp\.(gone|asked|wait|on|next)\b", s), "%s writes the code plug channel" % rel)
        if rel not in ("app/main.c", "app/apps.c", "app/cp_tune.c", "app/cp_tune.h"):
            ok(not re.search(r"\bcp_tune_close\(", s), "%s stops the code plug's picks (leaving only)" % rel)
        ok(not re.search(r"\bradio_cp_hand\s*=\s*0", s) or rel in ("drivers/radio.c", "app/cp_tune.c", "sim/fake_radio.c"),
           "%s forgets a change by hand" % rel)
    voc = strip_comments((root / "app/voc_cmd.c").read_text())
    for p, s in files.items():
        rel = p.relative_to(root).as_posix()
        if rel == "sim/sdk_sim.c":      # the SDK's simulator, a PC: its own stand-in, once, and no call
            ok(len(re.findall(r"\btx_guard_set_rx_page\(", s)) == 1 and "void tx_guard_set_rx_page(int on) {" in s,
               "sdk_sim.c: more than the stand-in of tx_guard_set_rx_page()")
        elif rel not in ("app/voc_cmd.c", "drivers/tx_guard.c", "apps/kit/kit_disc.c", "apps/kit/kit_listen.c"):
            ok(not re.search(r"\btx_guard_set_rx_page\(", s), "%s sets the receive-only page refusal (voc_cmd.c, kit_disc.c, "
               "kit_listen.c only)" % rel)
        if rel not in ("app/voc_cmd.c", "drivers/tx_guard.c", "apps/kit/kit_disc.c"):
            ok(not re.search(r"\brx_page\s*=", s), "%s writes rx_page" % rel)
    ll = body(voc, "voc_link_listen")
    i_on, i_set, i_off = ll.find("tx_guard_set_rx_page(1)"), ll.find("listen_want = l"), ll.find("tx_guard_set_rx_page(0)")
    ok(0 <= i_on < i_set < i_off, "voc_link_listen(): refused first, then the listener; let go, then allowed")
    ok(len(re.findall(r"\btx_guard_set_rx_page\(", voc)) == 2, "voc_cmd.c: tx_guard_set_rx_page() only in voc_link_listen()")
    ok(len(re.findall(r"\blisten_want\s*=(?!=)", voc)) == 1, "voc_cmd.c: the listener set only in voc_link_listen()")
    # apps/kit/kit_listen.c (rate KIT_LISTEN_DISC): the discriminator to an SDK app, held to the same
    kl = files.get(root / "apps/kit/kit_listen.c", "")
    ld = body(kl, "disc")
    i_on, i_set = ld.find("tx_guard_set_rx_page(1)"), ld.find("scope_rx_sample = disc_sample")
    i_clr, i_off = ld.find("scope_rx_sample = 0"), ld.find("tx_guard_set_rx_page(0)")
    ok(0 <= i_on < i_set < i_clr < i_off, "kit_listen.c disc(): refused first, then the samples; let go, then allowed")
    ok(re.search(r"else if\s*\(scope_rx_sample == disc_sample\)\s*\{", ld) is not None,
       "kit_listen.c disc(): lets go of a refusal that is not its own")
    ok(len(re.findall(r"\btx_guard_set_rx_page\(", kl)) == 2 and len(re.findall(r"\bscope_rx_sample\s*=[^=]", kl)) == 2,
       "kit_listen.c: the refusal and the discriminator's hook set only in disc()")
    ok(re.search(r"if\s*\(tag == SCOPE_TAG_RX\)\s*sample\(s\);", body(kl, "disc_sample")) is not None,
       "kit_listen.c: more than the discriminator taken")
    ok(re.search(r"\bdisc\(l->rate == KIT_LISTEN_DISC\);", body(kl, "kit_listen")) is not None
       and body(kl, "kit_listen_stop").count("disc(0);") == 1, "kit_listen.c: the refusal does not follow the listener")
    ok(not re.search(r"\bradio_tx_|\bradio_want_tx\b|\bgen_tx|\bkit_tx|\btx_guard_(?!set_rx_page)", kl),
       "kit_listen.c: something that sends")
    # apps/kit/kit_disc.c: the same call in a card app, held to the same, and
    # with nothing of a transmitter's in it but the refusal
    kd = files.get(root / "apps/kit/kit_disc.c", "")
    ll = body(kd, "voc_link_listen")
    i_on, i_set, i_off = ll.find("tx_guard_set_rx_page(1)"), ll.find("want = l"), ll.find("tx_guard_set_rx_page(0)")
    ok(0 <= i_on < i_set < i_off, "kit_disc.c voc_link_listen(): refused first, then the listener; let go, then allowed")
    ok(re.search(r"if\s*\(l\)\s*tx_guard_set_rx_page\(1\);", ll) is not None
       and re.search(r"if\s*\(!l\)\s*tx_guard_set_rx_page\(0\);", ll) is not None
       and len(re.findall(r"\btx_guard_\w+\(", kd)) == 2 and len(re.findall(r"(?<![.\w])want\s*=(?!=)", kd)) == 1,
       "kit_disc.c: the refusal and the listener set only in voc_link_listen()")
    ok(re.search(r"if\s*\(tag != SCOPE_TAG_RX\)\s*return;", body(kd, "take")) is not None
       and not re.search(r"\b(radio_\w+|gen_tx_\w+|play_\w+|tx_enable_\w+|rf_dac|pin_set|tx_start|tx_sample|dsp_word)\b", kd),
       "kit_disc.c: the discriminator only, nothing that sends")
    lr = body(voc, "listen_run")
    ok(lr != "", "voc_cmd.c has listen_run()")
    ok(not re.search(r"\b(tx_start|tx_sample|tx_stop|play_tx_put|play_audio_start)\b|radio_tx_hold\s*=\s*1", lr),
       "listen_run() (a receive-only page's listener) runs no transmitter")
    ok("ring_mic.rd = ring_mic.wr" in lr, "listen_run(): the transmit audio dropped")
    lk = body(voc, "link_run")
    i_l, i_m = lk.find("if (listen_run())"), lk.find("mode_of(radio.mode)")
    ok(0 <= i_l < i_m and re.search(r"if\s*\(listen_run\(\)\)\s*return\s*;", lk) is not None,
       "link_run(): a listener set, back before any mode (or its transmitter) is chosen")
    # Network Terminal talking: its encoder has the microphone; link_run()
    # goes back before any mode's transmitter, the transmit audio dropped,
    # and never while an RF transmission is on
    i_nt = lk.find("nt_voc_run()")
    ok(0 <= i_nt < i_l and re.search(r"if\s*\(!transmitting\s*&&\s*nt_voc_run\(\)\)\s*\{[^}]*"
                                     r"ring_mic\.rd\s*=\s*ring_mic\.wr\s*;[^}]*\breturn\s*;\s*\}", lk) is not None,
       "link_run(): Network Terminal talking, back before any mode, the transmit audio dropped")
    # -- MENU > DV > DR: no keying of its own; the route only fills the
    # header, and a repeater route is refused before keying (the radio has
    # no duplex transmit: dr.h dr_tx_block)
    entry = (r"\b(radio_tx_ask|radio_want_tx|tx_guard_may_key|tx_guard_keyed|tx_guard_ptt|tx_guard_set_\w+|"
             r"tx_guard_clear|tx_guard_test_fpga_allow|tx_enable_\w+|radio_tx_hold|radio_tx_end|radio_tx_digital|"
             r"radio_tx_audio_\w+|rf_dac|rf_frame|pin_set|tx_on|radio_tx_force_off)\b")
    for name in ("app/dr.c", "app/dr.h", "app/dr_ui.c", "app/dr_ui.h"):
        q = root / name
        ok(q.exists(), "%s is there" % name)
        if not q.exists():
            continue
        s = strip_comments(q.read_text(errors="replace"))
        s = re.sub(r'"(?:[^"\\\n]|\\.)*"', '""', s)
        hit = re.search(entry, s)
        ok(hit is None, "%s names a transmit entry point (%s)" % (name, hit.group(0) if hit else ""))
    for p, s in files.items():
        rel = p.relative_to(root).as_posix()
        if rel not in ("app/dr.c", "app/dr_ui.c", "app/cp_tune.c", "app/mem_extra.c"):
            ok(not re.search(r"\bdr_access_(set|put)\(", s),
               "%s sets the DR repeater (the DR page, a code plug pick, a memory)" % rel)
    # a memory: its own repeater with where that listens (its shift, or its
    # split frequency), so one with an offset stays refused (DR_TX_DUPLEX);
    # V/M puts back the one chosen before. SPLIT off first, on only with the
    # memory's own frequency taken. No keying of its own.
    mx = strip_comments((root / "app/mem_extra.c").read_text(encoding="utf-8"))
    ok(re.findall(r"\bdr_access_(?:set|put)\([^;]*;", mx)
       == ["dr_access_set(c->r1, c->hz, split ? (int32_t)(c->offset - c->hz) : dir == DUP_MINUS ? -by : "
           "dir == DUP_PLUS ? by : 0);", "dr_access_put(&v->access);"],
       "mem_extra.c: a memory's repeater with its own offset, and the VFO's back")
    ap = body(mx, "mem_extra_apply")
    ok(re.search(r"txfreq_set_split\(0\);\s*if \(split\) \{\s*if \(txfreq_set_split_hz\(c->offset\)\)\s*r = -1;\s*else\s*"
                 r"txfreq_set_split\(1\);", ap) is not None and ap.count("txfreq_set_split(") == 2,
       "mem_extra.c: SPLIT is the memory's, off when it has none or it is refused")
    ok(re.search(entry, mx) is None, "mem_extra.c names no transmit entry point")
    for rel, fn in (("app/memory_ui.c", "tune_to"), ("app/radio_ui.c", "key_mic_vm")):
        b = body(strip_comments((root / rel).read_text(encoding="utf-8")), fn)
        i_tx, i_l, i_r, i_x = (b.find(w) for w in ("if (radio_tx.on", "cp_tune_leave(", "radio_request(", "mem_extra_apply("))
        ok(0 <= i_tx < i_l < i_r < i_x, "%s %s(): no memory taken while sending, off a code plug channel first" % (rel, fn))
    # a code plug pick: the channel's own repeater with its own offset, so
    # one with an offset stays refused (DR_TX_DUPLEX), and back after a failure
    ok(sorted(re.findall(r"\bdr_access_(?:set|put)\([^;]*;", cpt))
       == ["dr_access_put(&vfo_acc);", "dr_access_put(a);", "dr_access_set(v.r1, hz, (int32_t)(c->tx_hz - hz));"]
       and "dr_access_put(a);" in body(cpt, "put_back")
       and re.search(r"v->r1\[0\] && c->tx_hz != c->rx_hz\)\s*\*ns \|= CPT_N_RPT;", body(cpt, "plan_route")) is not None,
       "cp_tune.c: the DR repeater the channel's, its offset said; one with an offset receive only")
    dstar = strip_comments((root / "modes/dstar.c").read_text())
    start = body(dstar, "dstar_tx_start")
    ok(re.search(r"dr_fields\(s\.dv_ur,\s*s\.dv_r1,\s*s\.dv_r2,", start) is not None,
       "dstar_tx_start(): the header's route from the saved fields (dr_fields)")
    ok(start != "" and re.search(entry, start) is None,
       "dstar_tx_start() asks for no transmission (the PTT keyed already)")
    # Transverters (#158): tx_guard holds or limits, for every source and
    # power; the page and its engine ask for no transmission; ships open
    # since its bench (2026-12-30: both ways, the limits, the power cap)
    xvs = "".join(strip_comments((root / n).read_text(encoding="utf-8")) for n in ("app/xvert.c", "app/xvert_run.c", "app/xvert_ui.c"))
    ok(re.search(entry, xvs) is None and "gen_tx" not in xvs, "the transverter's files ask for no transmission")
    ok(re.search(r"#define XVERT_TX_BENCHED 1\b", (root / "app/xvert_run.h").read_text(encoding="utf-8")) is not None,
       "transmitting through a transverter: open since its bench")
    xr = strip_comments((root / "app/xvert_run.c").read_text(encoding="utf-8"))
    ap = body(xr, "apply")
    ok(0 <= ap.find("tx_guard_xvert(TXG_XV_HOLD") < ap.find("txfreq_set_split_hz(") < ap.find("if (now.max_pct && !xvert_run_tx_locked())")
       < ap.find("tx_guard_xvert(TXG_XV_ON") and xr.count("TXG_XV_ON,") == 1, "xvert_run.c apply(): held, SPLIT set, then the limits, unlocked only")
    ac = body(xr, "xvert_run_accept")
    ok(0 <= ac.find("if (radio_tx.on)") < ac.find("tx_guard_xvert(TXG_XV_HOLD") < ac.find("radio_request("), "ACCEPT: not while sending; held before anything moves")
    ok("tx_guard_load_xvert(s->xvert_on);" in strip_comments((root / "app/tx_enable.c").read_text(encoding="utf-8")),
       "a transverter left on holds transmit at every start, card apps too")
    xg = strip_comments((root / "drivers/tx_guard.c").read_text(encoding="utf-8"))
    ok(all("xvert_cap(m)" in body(xg, f) for f in ("tx_guard_ceiling", "tx_guard_sweep_ceiling")), "every power ceiling under the transverter's")
    xf = body(xg, "tx_guard_freq_src")
    ok(0 <= xf.find("return TXG_XVERT;") < xf.find("return TXG_XVERT_OUT;") < xf.find("return TXG_OK;"), "tx_guard_freq_src(): the transverter before any yes")
    # D-PRS (app/dprs_tx.c, #170): words in the slow data of the operator's
    # own transmission; it asks for none, ships locked, never the hotspot's
    dpt = strip_comments((root / "app/dprs_tx.c").read_text(encoding="utf-8"))
    ok(re.search(entry, dpt) is None and "radio" not in dpt and "gen_tx" not in dpt, "dprs_tx.c asks for no transmission")
    ok(re.search(r"#define DPRS_TX_BENCHED 0\b", (root / "app/dprs_tx.h").read_text(encoding="utf-8")) is not None,
       "D-PRS sending ships locked")
    ok(re.search(r"if \(!dprs_tx_on\(s\) \|\| gps_place_held\(&lat, &lon\)\)\s*return 0;", body(dpt, "dprs_tx_line")) is not None
       and "!dprs_tx_locked()" in body(dpt, "dprs_tx_on"), "dprs_tx_line(): chosen, unlocked and a GPS fix, else nothing")
    ok("tx_pos_n = dstar_tx_pos && !dv_feed ? dstar_tx_pos(&s, tx_pos) : 0;" in start,
       "dstar_tx_start(): no position of ours in a hotspot key-up")
    menu = strip_comments((root / "app/menu_ui.c").read_text())
    miss = body(menu, "menu_ui_tx_missing")
    case = re.search(r"case RADIO_DV:\s*(?:/\*.*?\*/\s*)?return([^;]*);", miss, flags=re.S)
    ok(case is not None and re.fullmatch(r"\s*s\.my_call\[0\]\s*\?\s*dr_ui_tx_missing\(radio\.hz,\s*src\)\s*:\s*"
                                         r"tr\(STR_MENU_MY_CALL\)\s*", case.group(1)) is not None,
       "menu_ui_tx_missing(): D-STAR needs MY CALL, then refuses a repeater route not chosen on DR "
       "(dr_ui_tx_missing, for the source that keys)")
    ui = strip_comments((root / "app/dr_ui.c").read_text())
    ok("dr_tx_block(" in body(ui, "dr_ui_tx_missing"), "dr_ui_tx_missing() asks dr_tx_block()")
    # #109 A6: the route is skipped only for the hotspot (its own RPT1/RPT2),
    # first thing, and radio.c asks for the source that would key
    dmiss = body(ui, "dr_ui_tx_missing")
    ok(re.match(r"\{\s*(?:(?:struct settings s|char [^;]*|uint8_t [^;]*|uint32_t tx = 0|int why);\s*)*"
                r"if\s*\(hs_air_own_header\(src\)\)\s*return 0;", dmiss) is not None
       and len(re.findall(r"\bhs_air_own_header\(", ui)) == 1,
       "dr_ui_tx_missing(): skips the route only by hs_air_own_header(src), first")
    hsa = strip_comments((root / "app/hs_air.c").read_text())
    ok(re.fullmatch(r"\{\s*return src == TXG_SRC_HOTSPOT;\s*\}", body(hsa, "hs_air_own_header")) is not None,
       "hs_air_own_header(): the hotspot's source only")
    ok(not any(re.search(r"\bhs_air_own_header\(", s) for p, s in files.items()
               if p.relative_to(root).as_posix() not in ("app/hs_air.c", "app/hs_air.h", "app/dr_ui.c")
               and "tests" not in p.parts),
       "hs_air_own_header asked only by dr_ui_tx_missing")
    rc0 = strip_comments((root / "drivers/radio.c").read_text())
    ok(re.findall(r"\bradio_tx_check\(([^;]*?)\)\s*(?:\)|:)", rc0) ==
       ["radio.mode, TXG_SRC_MIC",
        "radio.mode, by_key ? TXG_SRC_KEY : by_vox ? TXG_SRC_VOX : !by_ptt ? asked_src : ptt_src == 2 ? TXG_SRC_BT : TXG_SRC_MIC"],
       "radio.c: radio_tx_check for the source that keys (as tx_guard_may_key's), the PTT's for radio_tx_possible")
    # the screen's TX mark: grey unless the PTT would key now, by all tx_poll
    # asks (tests/test_tx_guard.c ptt_mark: tx_guard_ptt_why is may_key's
    # answer); a look only: no note, no count, no key-up, and no decision
    # to key is made from it
    pos = body(rc0, "radio_tx_possible")
    ok(all(w in pos for w in ("!radio.rx", "radio_net_ptt", "battery_empty()", "radio_tx_freq(TXG_SRC_MIC, &tx_hz, &dtx) != TXF_OK",
                              "!radio_tx_path_at(tx_hz)", "dtx.dir != DUP_SIMPLEX && (!dtx.ok || radio_band_of(tx_hz) != radio.band)",
                              "radio_tx_check(radio.mode, TXG_SRC_MIC)"))
       and re.search(r"tx_mode = txfreq_tx_mode\(radio\.mode, radio\.hz, tx_hz\);\s*return tx_guard_ptt_why\(tx_hz, tx_mode, radio_tx_digital, cp_id_now\(TXG_SRC_MIC, radio_tx_digital, 1\)\) == TXG_OK;", pos)
       is not None and pos.count("return") == 2 and not re.search(r"radio_tx_refus|\bcmd\(|radio_want|LOG", pos),
       "radio_tx_possible(): the PTT's own way, tx_guard's answer last, on the transmit frequency")
    ok(sorted(p.relative_to(root).as_posix() for p, t in files.items() if "tests" not in p.parts
              and re.search(r"\btx_guard_ptt_why\s*\(", t) and p.suffix == ".c") == ["drivers/radio.c", "drivers/tx_guard.c"]
       and len(re.findall(r"\bradio_tx_possible\s*\(", rc0)) == 1, "tx_guard_ptt_why: the TX mark's alone")
    drc = strip_comments((root / "app/dr.c").read_text())
    blk = body(drc, "dr_tx_block")
    ok(re.search(r"if\s*\(acc\.offset_hz && dr_dup_locked\(\)\)\s*return DR_TX_DUPLEX", blk) is not None,
       "dr_tx_block(): a repeater with an input offset refused while locked")
    ok(re.search(r"#define DR_DUP_TX_BENCHED 0\b", (root / "app/dr.h").read_text(encoding="utf-8")) is not None
       and re.search(r"dup_open = DR_DUP_TX_BENCHED;", drc) is not None and drc.count("dup_open = ") == 2
       and re.search(r"if \(on && !allowed\)\s*return -1;", body(drc, "dr_dup_unlock")) is not None,
       "D-STAR through a repeater with an offset ships locked; the console's unlock only when allowed")
    ok(re.search(r"if \(tx_hz != acc\.out_hz \+ \(uint32_t\)acc\.offset_hz\)\s*return DR_TX_SHIFT;\s*return DR_TX_OK;", blk) is not None,
       "dr_tx_block(): last, and only on exactly the repeater's input")
    ok(re.search(r"radio_tx_freq\(src, &tx, 0\);\s*why = dr_tx_block\(r1, hz, tx\);", dmiss) is not None,
       "dr_ui_tx_missing(): the frequency this key-up would transmit on (radio_tx_freq), not the one shown")
    ok(re.search(r"if\s*\(hz\s*!=\s*acc\.out_hz\)\s*return DR_TX_OFF_FREQ", blk) is not None,
       "dr_tx_block(): only on the chosen repeater's frequency")
    # radio_tx_check is asked after Transmit OFF: tx_guard says OFF first
    chain2 = tx_poll[tx_poll.find("if (want >= 0)"):]
    ok(0 <= chain2.find("!tx_guard_enabled()") < chain2.find("missing && !radio_tx.on"),
       "tx_poll(): Transmit OFF before the D-STAR route's refusal")

    # -- D-STAR's auto reply and DV memory send (app/dv_send.c): asked only
    # by radio_tx_ask with their own sources; started (or the reply armed)
    # only after Transmit ON, the bench lock and a touch; their pages key
    # nothing themselves; the voc task puts their audio in place of the
    # microphone only while their own source is keyed
    dvs = strip_comments((root / "app/dv_send.c").read_text()) if (root / "app/dv_send.c").exists() else ""
    ok(dvs != "", "app/dv_send.c is there")
    asks = re.findall(r"\bradio_tx_ask\(([^;]*)\)\s*;", dvs)
    ok(sorted(set(asks)) == ["0, src", "seconds, srcs[kind]"],
       "dv_send.c: radio_tx_ask(seconds, srcs[kind]) in ask(), else only stops (got %s)" % asks)
    ok(re.search(r"srcs\[DVS_KINDS\]\s*=\s*\{\s*TXG_SRC_DVMEM,\s*TXG_SRC_DVREPLY,\s*TXG_SRC_DVPIC\s*\}", dvs) is not None,
       "dv_send.c: its sources are TXG_SRC_DVMEM, TXG_SRC_DVREPLY and TXG_SRC_DVPIC")
    ok(re.search(r"\bdv_send_init\(\);.*\bvoc_start\(\);.*\bvTaskStartScheduler\(\);",
                 strip_comments((root / "app/main.c").read_text(errors="replace")), re.S) is not None,
       "main.c: dv_send_init() before the tasks, or the bench switches are never read")
    mayb = body(dvs, "may")
    ok(0 <= mayb.find("tx_guard_enabled()") < mayb.find("dv_send_locked(kind)") < mayb.find("tx_guard_touched_within("),
       "dv_send.c may(): Transmit OFF first, then the bench lock, then the touch")
    ok(re.search(r"why\s*=\s*may\(DVS_REPLY,\s*1\)", body(dvs, "dv_reply_arm")) is not None,
       "dv_reply_arm(): armed only with a touch (may(DVS_REPLY, 1))")
    ok(re.search(r"may\(DVS_MEM,\s*1\)", body(dvs, "dv_send_mem_start")) is not None,
       "dv_send_mem_start(): only with a touch (may(DVS_MEM, 1))")
    ok(".unlocked = { DV_SEND_BENCH_MEM, DV_SEND_BENCH_REPLY, DV_SEND_BENCH_PIC }" in dvs, "dv_send.c: the switches hold from power-on, with no call")
    ok(sorted(p.relative_to(root).as_posix() for p, s in files.items() if re.search(r"\bdv_send_mem_start\(", s) and "dv_send" not in p.name)
       == ["app/vmem_send.c"], "dv_send_mem_start(): from VOICE MEM's SEND only")
    ps = body(dvs, "dv_send_pic_start")
    ok(0 <= ps.find("may(DVS_PIC, 1)") < ps.find("ask(DVS_PIC,"),
       "dv_send_pic_start(): only with a touch (may(DVS_PIC, 1)), before the ask")
    rp = body(dvs, "reply_poll")
    ok(all(w in rp for w in ("tx_guard_enabled()", "dv_send_locked(DVS_REPLY)", "radio.mode != RADIO_DV")),
       "reply_poll(): OFF with Transmit OFF, the lock and out of DV")
    ok(re.search(r"#define\s+DV_SEND_BENCH_REPLY\s+1\b", (root / "app/dv_send.h").read_text()) is not None
       and re.search(r"#define\s+DV_SEND_BENCH_MEM\s+1\b", (root / "app/dv_send.h").read_text()) is not None,
       "dv_send.h: both switches at 1 (Bruce, 2026-12-25)")
    ok(re.search(r"#define\s+DV_SEND_BENCH_PIC\s+0\b", (root / "app/dv_send.h").read_text()) is not None,
       "dv_send.h: a picture's switch at 0 until its bench check")
    mic = body(dvs, "dv_send_mic")
    ok(re.search(r"if\s*\(src != TXG_SRC_DVMEM && src != TXG_SRC_DVREPLY && src != TXG_SRC_DVPIC\)\s*return mic;", mic) is not None,
       "dv_send_mic(): the microphone unless our own source is keyed")
    ok(re.search(r"if\s*\(src == TXG_SRC_DVPIC\)\s*return send_kind == DVS_PIC && tx_guard_talking\(\) \? mic : 0;", mic) is not None
       and mic.count("mic") == 2, "dv_send_mic(): with a picture the microphone only while the PTT is held")
    talks = sorted(str(p.relative_to(root)) for p in root.rglob("*.c")
                   if p.parts[-2] not in ("tests",) and re.search(r"\btx_guard_talk\s*\(", strip_comments(p.read_text(errors="replace"))))
    ok(talks == ["drivers/radio.c", "drivers/tx_guard.c"], "tx_guard_talk: radio.c's PTT alone (got %s)" % talks)
    ok(re.search(r"st\.talk = on && st\.keyed && au\.keyed_src == TXG_SRC_DVPIC && st\.ptt && !st\.ptt_stuck && !ptt_lock;",
                 strip_comments((root / "drivers/tx_guard.c").read_text())) is not None,
       "tx_guard_talk(): a picture keyed, the PTT held, not stuck, no PTT Lock")
    for name in ("app/dv_send_ui.c", "app/dv_reply_ui.c"):
        q = root / name
        t = strip_comments(q.read_text(errors="replace")) if q.exists() else ""
        hit = re.search(entry, t)
        ok(q.exists() and hit is None, "%s names a transmit entry point (%s)" % (name, hit.group(0) if hit else ""))
    ok("dv_send_mic(ring_mic.x[" in voc, "voc_cmd.c: the DV encoder's sample through dv_send_mic()")

    # -- the hotspot's network -> RF path (docs/HOTSPOT_FULL.md): asked only
    # by app/hs_air.c through its ops (hotspot.c's ask(): radio_tx_ask with
    # the source given, TXG_SRC_HOTSPOT), only after the route (its bench
    # lock last), Transmit ON, half duplex and the floor; the bench lock at
    # 0 and opened only by the USB console; the network's frames go to the
    # modes only while tx_guard says TXG_SRC_HOTSPOT keyed; radio.c refuses
    # it outside a DV mode; the watchdog's hotspot exception is its own
    # source's only and set only with the lock open and RF TX on; the
    # relay (RF -> network) and the network side key nothing
    air = strip_comments((root / "app/hs_air.c").read_text()) if (root / "app/hs_air.c").exists() else ""
    ok(air != "", "app/hs_air.c is there")
    ok(not re.search(r"\b(radio_tx_ask|radio_want_tx|tx_guard_may_key|tx_guard_keyed|tx_guard_ptt|tx_on|rf_dac|"
                     r"pin_set|play_tx_put|play_audio_put)\b", air),
       "hs_air.c asks only through its ops (no transmit entry point of its own)")
    air_asks = re.findall(r"\bops->ask\(([^;()]*)\)\s*[;)]", air)
    ok(len(air_asks) >= 2 and all(a.split(", ")[1:] == ["TXG_SRC_HOTSPOT", "rd->hz", "rd->radio_mode"] for a in air_asks),
       "hs_air.c: every ask is TXG_SRC_HOTSPOT's, with the place it was checked for (got %s)" % air_asks)
    ok([a.split(",")[0] for a in air_asks if not a.startswith("0,")] == ["s"],
       "hs_air.c: one ask to key (ops->ask(s, TXG_SRC_HOTSPOT, ...)), the rest let go")
    beg = body(air, "hs_air_begin")
    order = [beg.find(w) for w in ("hs_route_net(", "ops->tx_enabled()", "me->lacks & HSM_BIT(r.to_mode)", "rd->hz != me->rx_hz", "rd->mode != r.to_mode",
                                   "rd->rf_busy", "rd->nt_talking", "rd->other_tx", "hs_floor_take(",
                                   "ops->ask(s, TXG_SRC_HOTSPOT, rd->hz, rd->radio_mode)")]
    ok(all(i >= 0 for i in order) and order == sorted(order),
       "hs_air_begin(): the route (and lock), Transmit ON, who we are, FREQ, mode, half duplex, the floor, then ask")
    ok(re.search(r"s\s*=\s*me->tot_s > 0 && me->tot_s < HS_AIR_ASK_MAX_S \? me->tot_s : HS_AIR_ASK_MAX_S;", beg)
       is not None, "hs_air_begin(): asks its TOT, at most HS_AIR_ASK_MAX_S")
    air_h = (root / "app/hs_air.h").read_text() if (root / "app/hs_air.h").exists() else ""
    m = re.search(r"#define\s+HS_AIR_ASK_MAX_S\s+(\d+)", air_h)
    ok(m is not None and int(m.group(1)) < 120, "hs_air.h: HS_AIR_ASK_MAX_S under TXG_SRC_HOTSPOT's 120 s")
    pollb = body(air, "hs_air_poll")
    ok(all(w in pollb for w in ("!ops->tx_enabled()", "cfg->tx_unlocked != 1", "cfg->rf_tx != 1", "!cfg->on",
                                "rd->mode != a->mode", "rd->hz != me->rx_hz", "HS_FLOOR_LOST_MS",
                                "a->xc_on && cfg->xcode != 1")),
       "hs_air_poll(): lets go at Transmit OFF, the lock, RF TX off, off, moved, lost")
    core = strip_comments((root / "app/hs_core.c").read_text())
    rn = rn_core = body(core, "hs_route_net")
    ok("tx_unlocked != 1" in rn and "HSW_TX_LOCKED" in rn, "hs_route_net(): refused unless the lock is open (exactly 1)")
    ok(re.search(r"#define\s+GEN_TX_BENCH_HOTSPOT\s+1\b", (root / "app/hotspot_tx.h").read_text()) is not None,
       "hotspot_tx.h: the switch at 1 (Bruce, 2026-12-25)")
    ok(re.search(r"if \(allowed != 1\)\s*return -1;", body(air, "hotspot_tx_unlock")) is not None,
       "hotspot_tx_unlock(): opened only when allowed")
    ok(re.search(r"return console_unlocked == 1;", body(air, "hotspot_tx_unlocked"))
       is not None and re.search(r"static volatile int console_unlocked = GEN_TX_BENCH_HOTSPOT\s*;", air) is not None,
       "hotspot_tx_unlocked(): the build's lock or the console's (0 at start, never saved)")
    hsc = strip_comments((root / "app/hotspot.c").read_text())
    # the voc task's console benches hold it for seconds, feeding no
    # transmitter: refused while anything transmits, and the hotspot asks
    # for none while one runs
    vocs = strip_comments((root / "app/voc_cmd.c").read_text())
    vb = body(vocs, "voc_tx_busy")
    ok(all(w in vb for w in ("radio_tx.on", "radio_want_tx > 0", "transmitting", "hotspot_air_busy()")),
       "voc_cmd.c voc_tx_busy(): the radio transmitting or asked to, a mode transmitting, the hotspot's call")
    for cmd in ("cmd_bench", "cmd_xbench"):
        cb = body(vocs, cmd)
        i, k = cb.find("voc_tx_busy()"), cb.find("run_job(")
        ok(i >= 0 and k > i, "voc_cmd.c %s(): refused while transmitting, before its job" % cmd)
    ok("voc_bench_on" in body(hsc, "radio_now").split("r->other_tx")[-1],
       "hotspot.c radio_now(): other_tx while the voc task runs a bench")
    rj = body(vocs, "run_job")
    ok(all(w in rj for w in ("voc_wait_begin(", "voc_wait_got(", "voc_wait_give_up(", "ulTaskNotifyTake(pdTRUE, 0)")),
       "voc_cmd.c run_job(): numbered jobs, a late end answers no later command")
    ok(len(re.findall(r"\bxTaskNotifyGive\(", vocs)) == 1 and "voc_wait_done(" in body(vocs, "job_done"),
       "voc_cmd.c: the waiter told only through job_done() (voc_wait_done)")
    ok(re.findall(r"\bradio_tx_ask_at\(([^;]*)\)\s*;", hsc) == ["seconds, src, hz, mode"] and
       "return radio_tx_ask_at(seconds, src, hz, mode);" in body(hsc, "ask") and not re.search(r"\bradio_tx_ask\(", hsc),
       "hotspot.c: radio_tx_ask_at only in ask(), for hs_air.c")
    # the place that was checked goes with the ask; radio.c drops a request
    # of the hotspot's that is not for here and now, only ever drops, only
    # the hotspot's, and before tx_poll sees it
    rn = body(hsc, "radio_now")
    ok("r->radio_mode = radio.mode;" in rn and "hs_tune_hsm(r->radio_mode)" in rn and "r->hz = radio.hz;" in rn,
       "hotspot.c radio_now(): the mode checked is the one that goes with the ask")
    for q, s2 in files.items():
        r2 = q.relative_to(root).as_posix()
        if "tests" not in q.parts and "sim" not in q.parts and r2 not in ("app/hotspot.c", "drivers/radio.c", "drivers/radio.h"):
            ok(not re.search(r"\bradio_tx_ask_at\b", s2), "%s names radio_tx_ask_at (the hotspot's)" % r2)
    aat = body(radio, "radio_tx_ask_at")
    ok(re.search(r"int put = tx_ask_may_put\(radio_want_tx, want_src, src\);\s*if \(put\) \{\s*"
                 r"radio_want_tx = tx_ask_put\(seconds, tx_guard_keyed_src\(\) == src\);\s*"
                 r"want_src = radio_want_tx < 0 \? TXG_SRC_AUTO : src;\s*want_at_hz = hz;\s*want_at_mode = mode;\s*"
                 r"if \(seconds > 0\)\s*radio_tx_hotspot_why = TXG_OK;\s*\}", aat) is not None
       and aat.find("irqs_off()") < aat.find("tx_ask_may_put") < aat.find("irqs_back("),
       "radio_tx_ask_at(): only records the request and its place, in one step, not over another's")
    # why the last was not keyed: a word for the page, written once the
    # decision is made, read by hotspot.c alone, and no decision from it
    tp = body(radio, "tx_poll")
    ok(re.search(r"if \(asked && asked_src == TXG_SRC_HOTSPOT && want > 0 && !radio_tx\.on && !by_ptt && !by_key && !by_vox\)\s*"
                 r"radio_tx_hotspot_why = missing && why == TXG_LOCKED \? TXG_OK : why;", tp) is not None
       and tp.find("tx_guard_may_key(") < tp.find("!tx_retune(tx_hz)") < tp.find("radio_tx_hotspot_why") < tp.find("tx_guard_keyed(1);")
       and len(re.findall(r"\bradio_tx_hotspot_why\b", radio)) == 3,
       "radio.c: radio_tx_hotspot_why only written, after every check")
    ok(sorted(p.relative_to(root).as_posix() for p, t in files.items() if "tests" not in p.parts and "sim" not in p.parts
              and re.search(r"\bradio_tx_hotspot_why\b", t)) in (["app/hotspot.c", "drivers/radio.c"], ["app/hotspot.c", "drivers/radio.c", "drivers/radio.h"])
       and re.search(r"\{\s*return radio_tx_hotspot_why;\s*\}", body(hsc, "ask_refused")) is not None
       and len(re.findall(r"\bradio_tx_hotspot_why\b", hsc)) == 1, "radio_tx_hotspot_why: read by hotspot.c ask_refused() alone")
    ok(re.findall(r"[^;{}]*ops->refused\b[^;]*;", air) == re.findall(
           r"\s*a->sub = !stop && ops->refused \? \(uint8_t\)ops->refused\(\) : 0;", air) and air.count("ops->refused()") == 1,
       "hs_air.c: radio.c's reason only kept for the screen")
    ta = body(radio, "take_ask")
    ok(re.search(r"if \(want >= 0 && \*src == TXG_SRC_HOTSPOT\) \{\s*int left = tx_ask_hotspot\(want, at_hz, at_mode, radio\.hz, "
                 r"radio\.mode, radio_tx\.on,\s*tx_guard_keyed_src\(\) == TXG_SRC_HOTSPOT, radio_tx_end\);", ta) is not None
       and re.findall(r"\bwant\s*=\s*([^;=][^;]*);", ta) == ["radio_want_tx, at_mode = want_at_mode", "left"]
       and ta.count("tx_ask_hotspot(") == 1,
       "take_ask(): the hotspot's request held to its place at the moment of keying; everyone else's as it is")
    tah = strip_comments((root / "drivers/tx_ask.h").read_text())
    ok("return seconds > 0 ? seconds : ours ? 0 : -1;" in body(tah, "tx_ask_put"),
       "tx_ask_put(): a start as it is, a stop only of its own transmission")
    ok("encrypted = e->algid != P25_ALGID_CLEAR;" in body(strip_comments((root / "modes/p25.c").read_text()), "es"),
       "modes/p25.c: only the algorithm 0x80 is a clear call")
    th = body(tah, "tx_ask_hotspot")
    ok("return !on && at_hz && at_hz == hz && at_mode == mode ? want : -1;" in th
       and "return on && ours && !ending ? 0 : -1;" in th and th.count("return") == 3,
       "tx_ask_hotspot(): the request or -1, nothing else")
    ok(re.search(r"air_ops\s*=\s*\{\s*ask,\s*tx_guard_keyed_src,\s*tx_guard_enabled,\s*ask_refused\s*\}", hsc) is not None,
       "hotspot.c: hs_air's ops are radio_tx_ask_at, tx_guard_keyed_src, tx_guard_enabled (and the reason of the last)")
    ok(len(re.findall(r"\bhotspot_tx_unlock\(", hsc)) == 1
       and "hotspot_tx_unlock(on, on && tx_guard_console_ok(\"unlock\", remote_local()))" in hsc,
       "hotspot.c: unlocked only with tx_guard_console_ok(\"unlock\", ...) (USB)")
    for q, s2 in files.items():
        r2 = q.relative_to(root).as_posix()
        if r2 not in ("app/hotspot.c",) and "tests" not in q.parts:
            ok(not re.search(r"\bhotspot_tx_unlock\(|\btx_guard_hotspot_unattended\(", s2) or r2 in
               ("app/hs_air.c", "app/hs_air.h", "drivers/tx_guard.c", "drivers/tx_guard.h"),
               "%s opens the hotspot's lock or its unattended keying" % r2)
        if r2 not in ("app/hotspot.c", "app/hs_air.c", "app/hs_air.h", "drivers/tx_guard.c", "drivers/tx_guard.h",
                      "drivers/radio.c", "app/voc_cmd.c") and "tests" not in q.parts:
            ok("TXG_SRC_HOTSPOT" not in s2, "%s names TXG_SRC_HOTSPOT (the hotspot's alone)" % r2)
    un = re.findall(r"\btx_guard_hotspot_unattended\(([^;]*)\)\s*;", hsc)
    ok(len(un) == 1 and "cfg.tx_unlocked == 1" in un[0] and "cfg.rf_tx == 1" in un[0],
       "hotspot.c: unattended keying only with the lock open and RF TX on (got %s)" % un)
    ok(re.search(r"hs_unattended\s*=\s*0;", body(guard, "tx_guard_init")) is not None,
       "tx_guard_init(): the hotspot's unattended keying off at every start")
    ok("src == TXG_SRC_HOTSPOT" in body(guard, "tx_guard_ask_max"), "tx_guard_ask_max(): the hotspot's 2 min")
    ok(re.search(r"asked_src == TXG_SRC_HOTSPOT[^;]*!RADIO_MODE_DV\(radio\.mode\) && !hotspot_fm_ok\(\)\)\s*\{\s*why = TXG_NO_MODE;", tx_poll)
       is not None and 0 <= tx_poll.find("asked_src == TXG_SRC_HOTSPOT") < tx_poll.find("why = tx_guard_may_key(by_key", tx_poll.find("asked_src == TXG_SRC_HOTSPOT")),
       "tx_poll(): the hotspot refused outside a DV mode (but FM OUT's), before tx_guard_may_key")
    # -- FM OUT (app/hs_fm_out.h): the one way past that line. Plain FM, the
    # switch hotspot.c sets for one call with FM OUT's own lock open, and
    # the sound line the ARM's: never the microphone, at the key-up or later
    ok(re.fullmatch(r"\{\s*return radio\.mode == RADIO_FM && tx_guard_hotspot_fm\(\) && tx_audio_src == RADIO_TX_AUDIO_ARM;\s*\}",
                    body(radio, "hotspot_fm_ok")) is not None, "hotspot_fm_ok(): FM, its switch, the ARM's sound; all three")
    ok(re.search(r"if \(tx_guard_keyed_src\(\) == TXG_SRC_HOTSPOT && !RADIO_MODE_DV\(radio\.mode\) && !hotspot_fm_ok\(\) && !tx_cut\) \{"
                 r"[^}]*tx_cut = 1;", tx_poll) is not None, "tx_poll(): the hotspot's FM cut when any of them ends")
    ok(re.search(r"(?<!\))\s*\n\s*bt_audio_words\(\);(?:\s*/\*.*?\*/)?\s*radio_tx\.hz = tx_hz;\s*tx_on\(\);", tx_poll) is not None,
       "tx_poll(): the sound source's word sent before the carrier")
    ok("hotspot_fm = on == 1;" in body(guard, "tx_guard_set_hotspot_fm") and
       "return hotspot_fm == 1;" in body(guard, "tx_guard_hotspot_fm") and
       re.search(r"hotspot_fm = 0;", body(guard, "tx_guard_init")) is not None, "tx_guard.c: FM OUT's switch, exactly 1, 0 at the start")
    ok(re.search(r"#define HS_FM_OUT_BENCHED 1\b", (root / "app/hotspot_tx.h").read_text()) is not None, "hotspot_tx.h: FM OUT open since its bench")
    ok(re.findall(r"tx_guard_set_hotspot_fm\(([^;]*)\);", hsc) == ["0", "cfg.fm_unlocked == 1"], "hotspot.c: the switch on only with the lock open")
    for q, s2 in files.items():
        r2 = q.relative_to(root).as_posix()
        if "tests" not in q.parts and "sim" not in q.parts:
            ok("tx_guard_set_hotspot_fm" not in s2 or r2 in ("app/hotspot.c", "drivers/tx_guard.c", "drivers/tx_guard.h"),
               "%s sets FM OUT's switch" % r2)
            ok(not re.search(r"\bhotspot_fm_unlock\(", s2) or r2 in ("app/hotspot.c", "app/hotspot_tx.h", "app/hs_air.c"),
               "%s opens FM OUT's lock" % r2)
    ok(re.search(r"if \(allowed != 1\)\s*return -1;", body(air, "hotspot_fm_unlock")) is not None and
       re.search(r"static volatile int fm_unlocked = HS_FM_OUT_BENCHED\s*;", air) is not None and
       "return fm_unlocked == 1;" in body(air, "hotspot_fm_unlocked"), "hotspot_fm_unlock(): the build's lock, or opened when allowed")
    ok(re.findall(r"hotspot_fm_unlock\(([^;]*?)\)\) \{", hsc) == ['on, on && tx_guard_console_ok("unlock", remote_local())'],
       "hotspot.c: FM OUT's lock opened by the USB console alone")
    ok("to == HSM_FM && c->fm_unlocked != 1" in rn_core, "hs_route_net(): FM only with its own lock open too")
    i_dup, i_voip, i_ask = (beg.find(w) for w in ("r.to_mode == HSM_FM && rd->duplex", "r.to_mode == HSM_FM && rd->voip", "ops->ask(s,"))
    ok(0 <= i_dup < i_voip < i_ask, "hs_air_begin(): FM OUT simplex only, never with AllStarLink or EchoLink on")
    ok("cfg->fm_unlocked != 1 || rd->voip" in pollb, "hs_air_poll(): FM OUT ends when its lock shuts or they come on")
    ok("as_run_on() || el_run_on()" in body(hsc, "radio_now"), "hotspot.c radio_now(): both of them looked at")
    fmo = strip_comments((root / "app/hs_fm_out.c").read_text())
    ok(not re.search(r"\b(radio_\w+|tx_guard_\w+|tx_on|play_\w+|ops)\b", fmo), "hs_fm_out.c: sound only, no way to the transmitter")
    feeds = re.findall(r"\bdv_feed\s*=\s*([^;=][^;]*);", voc)
    ok(sorted(set(feeds)) == ["0", "tx_guard_keyed_src() == TXG_SRC_HOTSPOT ? dv_feed_hotspot : 0"],
       "voc_cmd.c: the feed only while TXG_SRC_HOTSPOT keyed, else none (got %s)" % feeds)
    for q in sorted((root / "modes").glob("*.c")):
        s2 = files.get(q, strip_comments(q.read_text(errors="replace")))
        if q.name == "dv_feed.c":
            continue
        ok(not re.search(r"\bdv_feed(_hotspot)?\s*=[^=]", s2), "%s sets the feed (voc_cmd.c's alone)" % q.name)
    # RF MODE AUTO (docs/HOTSPOT_AUTO.md): the hotspot moves the receiver in
    # one place, never while anything keys, holds the PTT or is about to key,
    # and only if nobody asked since; the check and the request in one step
    ta = body(hsc, "tune_ask")
    ok(re.findall(r"\bradio_request\(([^;]*)\)\s*;", hsc) == ["hz, mode"] and
       re.search(r"taskENTER_CRITICAL\(\);\s*if \(radio_want_seq == seq && !keyed_now\(\)\) \{\s*radio_request\(hz, mode\);"
                 r"[^}]*\}\s*taskEXIT_CRITICAL\(\);", ta) is not None,
       "hotspot.c: radio_request only in tune_ask(), not while keyed, not over another's request")
    ok(re.search(r"return radio_tx\.on \|\| radio_want_tx > 0 \|\| tx_guard_keyed_src\(\) >= 0 \|\| radio_ptt_held\(\);",
                 body(hsc, "keyed_now")) is not None, "hotspot.c keyed_now(): on, asked, keyed by anyone, the PTT held")
    ok("in.keyed = keyed_now();" in body(hsc, "tune_tick"), "hotspot.c tune_tick(): hs_tune.c told of it")
    aw = body(hsc, "air_wait")
    ok(re.search(r"if \(go > 0\)\s*air_try\(", aw) is not None and len(re.findall(r"\bhs_air_begin\(", hsc)) == 1
       and "hs_air_begin(&lent->air, &k, &r, &air_me, &fl, c, &air_ops, air_tick_ms)" in body(hsc, "air_ask"),
       "hotspot.c: a network call waiting for its mode asked only once the radio is there, through hs_air_begin()")
    for name in ("app/hs_relay.c", "app/hs_net.c", "app/hs_core.c", "app/hs_set.c", "app/hs_frame.c",
                 "app/hs_auto.c", "app/hs_multi.c", "app/hs_nets.c", "app/hs_tune.c",
                 "modes/dv_feed.c", "modes/dv_call.c"):
        q = root / name
        s2 = strip_comments(q.read_text(errors="replace")) if q.exists() else ""
        hit = re.search(entry, s2)
        ok(q.exists() and hit is None, "%s names a transmit entry point (%s)" % (name, hit.group(0) if hit else ""))

    # -- DV GW > LIVE (app/hs_live*, #289): a page that shows, and one key
    # RADIO / TERMINAL / HOTSPOT over the switches there were. It names no
    # way to the transmitter; RELAY and RF TX are turned on by the touch on
    # START alone, after everything it needs was looked at again, and in RAM
    # until LINK goes off: what is saved is only ever turned off here. RADIO
    # and TERMINAL turn both off, TERMINAL before it links; opening the page, its
    # tick, a call touched and a saved setup turn no switch and do not tune
    lv = strip_comments((root / "app/hs_live_ui.c").read_text(errors="replace"))
    lp = strip_comments((root / "app/hs_live.c").read_text(errors="replace"))
    lp0 = re.sub(r'"(?:[^"\\\n]|\\.)*"', '""', lp)
    lv0 = re.sub(r'"(?:[^"\\\n]|\\.)*"', '""', lv)
    for name, t in (("app/hs_live.c", lp0), ("app/hs_live_ui.c", lv0)):
        hit = re.search(entry, t)
        ok(hit is None, "%s names a transmit entry point (%s)" % (name, hit.group(0) if hit else ""))
        hit = re.search(r"\b(tx_guard_(?!enabled\b|freq\b|why_text\b)\w+|radio_(?!request\b|can_tune\b|mode_ok\b|cp_hand\b|want_hz\b)\w+|hotspot_(tx|fm)_unlock|"
                        r"nt_unlock|hs_air_(?!lacks\b)\w+|duplex_\w+|txfreq_\w+|hsx_tx_pct|hsx_tot_min)\b", t)
        ok(hit is None, "%s: only looks at the transmitter's state (%s)" % (name, hit.group(0) if hit else ""))
        ok(not re.search(r"\bradio_want_hz\s*([-+*/|&^]|<<|>>)?=(?!=)|&\s*radio_want_hz\b|\bradio_want_hz\s*(\+\+|--)", t),
           "%s: where the radio goes is read, and asked by radio_request()" % name)
    ok(not re.search(r"\bhotspot_link|\bnt_set_on|\bsettings_(set|update)|\bradio_request", lp), "hs_live.c: decides, sets nothing itself")
    ok(squeeze(body(lp, "hsl_air_off")) == "{ if (!s->hsx_relay && !s->hsx_rf_tx) return 0; s->hsx_relay = s->hsx_rf_tx = 0; return 1; }",
       "hsl_air_off(): RELAY and RF TX off, nothing else")
    hl = strip_comments((root / "app/hotspot.c").read_text(errors="replace"))
    ok(re.findall(r"\blive = (\w+);", hl) == ["0", "0", "0", "HS_LIVE_BOTH", "0"] and "static volatile int live;" in hl and
       re.findall(r"\blive\s*[-+|&^*/]=[^;]*;|(?:\+\+|--|&)\s*live\b|\blive\s*(?:\+\+|--)", hl) == ["live &= ~which;"] and
       squeeze(body(hl, "hotspot_live_stop")) == "{ taskENTER_CRITICAL(); live &= ~which; taskEXIT_CRITICAL(); }" and
       squeeze(body(hl, "hotspot_live_on")) == "{ return link_on ? live : 0; }" and
       re.search(r"if \(link_set\(1\)\) \{\s*live = 0;\s*return -1;\s*\}\s*live = HS_LIVE_BOTH;", body(hl, "hotspot_live_start")) is not None and
       re.search(r"if \(!on\)\s*live = 0;\s*link_on = !!on;", body(hl, "link_set")) is not None and
       re.search(r"if \(nt_is_on\(\)\)\s*live = 0;", body(hl, "configure")) is not None and
       re.search(r"now_on = hotspot_live_on\(\);\s*if \(now_on & HS_LIVE_RELAY\)\s*cfg\.relay = 1;\s*"
                 r"if \(now_on & HS_LIVE_RF_TX\)\s*cfg\.rf_tx = 1;", body(hl, "configure")) is not None and
       len(re.findall(r"\bcfg\.(?:relay|rf_tx) = ", hl)) == 2 and
       re.search(r"HS_LIVE_RELAY = 1, HS_LIVE_RF_TX = 2, HS_LIVE_BOTH = 3 \}", (root / "app/hotspot.h").read_text()) is not None and
       "live = 0;" in body(hl, "hotspot_off_wait") and "link_set(on);" in body(hl, "hotspot_link"),
       "hotspot.c: LIVE's START in RAM, with LINK alone; LINK off, TERM on and switching off end it")
    on = [str(f.relative_to(root)) for d in ("app", "apps", "rtos", "remote", "wifi", "drivers", "ui") for f in (root / d).rglob("*.c")
          for _ in re.findall(r"\bhotspot_live_start\b", strip_comments(f.read_text(errors="replace")))]
    ok(sorted(on) == ["app/hotspot.c", "app/hs_live_ui.c"], "hotspot_live_start(): called in one place, LIVE's page (%s)" % on)
    # START's checks, word for word: nothing left out, nothing said for the
    # radio that was not asked of it, and a reason is never turned into OK
    ok(squeeze(body(lp, "hsl_need")) ==
       ('{ struct hs_cfg c; int why, m; *sub = 0; if (r->started != 1) return HSL_N_TASK; if (r->scout) '
        'return HSL_N_SCOUT; if (r->ptt_taken) return HSL_N_PTT; if (!r->call_ok) return HSL_N_CALL; '
        'hs_set_cfg(s, 1, r->unlocked, &c); c.relay = c.rf_tx = 1; c.fm_unlocked = r->fm_unlocked == 1; if '
        '((why = hs_route_net(&c).why) != HSW_OK) { *sub = why; return HSL_N_ROUTE; } if (r->enabled != 1) '
        'return HSL_N_TX_OFF; if (!s->hsx_rx_hz) return HSL_N_FREQ; if ((why = r->shut(hsl_radio_mode(s, '
        'r->n96), s->hsx_rx_hz)) != 0) { *sub = why; return HSL_N_BAND; } m = hs_set_tx_mode(s); if (r->lacks '
        '& HSM_BIT(m)) { *sub = m; return HSL_N_ID; } return r->takes(hsl_radio_mode(s, r->n96), '
        's->hsx_rx_hz) ? HSL_OK : HSL_N_TUNE; }'),
       "hsl_need(): all of the task, Scout, the PTT, the call, the route and its lock, Transmit ON, FREQ, the band plan, who we are, the radio")
    mi = squeeze(body(lv, "missing"))
    ok(mi.startswith(
       '{ static const uint16_t id[HSM_N] = { STR_MENU_MY_CALL, STR_MENU_DMR_ID, STR_MENU_MY_CALL, '
       'STR_MENU_P25_ID, STR_MENU_NXDN_ID, STR_MENU_MY_CALL }; char call[STATION_CALL_MAX + 1], f[16]; '
       'struct hsl_radio r; int sub, n; memset(&r, 0, sizeof r); r.enabled = tx_guard_enabled() == '
       'TXG_ENABLE_ON; r.unlocked = hotspot_tx_unlocked() == 1; r.fm_unlocked = hotspot_fm_unlocked() == 1; '
       'r.started = u->s.started == 1; r.scout = scout_run_running() != 0; r.ptt_taken = na_owner() != '
       'NA_NONE; r.call_ok = !station_call(s->ft8_call, call, sizeof call); r.lacks = '
       '(uint8_t)(hs_air_lacks(s->my_call, s->dmr_id, s->nxdn_id, s->p25_id) | (r.call_ok ? 0 : '
       'HSM_BIT(HSM_FM))); r.n96 = radio.mode == RADIO_NXDN96; r.takes = takes; r.shut = shut; n = '
       'hsl_need(s, &r, &sub); t[0] = 0;'),
       "hs_live_ui.c missing(): what the radio says, each asked of it")
    mi = mi[mi.find("switch (n)"):]
    ok(mi.endswith("} return n; }") and len(re.findall(r"\b(return|n =|r\.\w+ =|HSL_OK)", mi)) == 1,
       "hs_live_ui.c missing(): then the reason into words alone")
    ok(squeeze(body(lv, "takes")) == "{ return radio_can_tune(hz) && radio_mode_ok(mode, hz); }" and
       squeeze(body(lv, "shut")) == "{ return tx_guard_freq(hz, mode, 0); }",
       "hs_live_ui.c takes(), shut(): the radio's and tx_guard's own words")
    # RELAY and RF TX: the page's one way to them turns them off
    ok(squeeze(body(lv, "put_switches")) == "{ (void)arg; return hsl_air_off(s); }", "hs_live_ui.c put_switches(): off, and nothing after it")
    ok(squeeze(body(lv, "air_off")) ==
       ('{ uint8_t relay, rf_tx; hotspot_live_stop(HS_LIVE_BOTH); settings_update(put_switches, 0); '
        'SETTINGS_FIELD(hsx_relay, &relay); SETTINGS_FIELD(hsx_rf_tx, &rf_tx); return relay || rf_tx ? -1 : '
        '0; }'), "hs_live_ui.c air_off()")
    ok(len(re.findall(r"\bhsx_(?:rf_tx|relay)\b", lv)) == 2 and len(re.findall(r"\bhsx_(?:rf_tx|relay)\b", body(lv, "air_off"))) == 2 and
       not re.search(r"\bhs_set_(next|type)\w*\(", lv), "hs_live_ui.c: the saved RELAY and RF TX are written nowhere else, and never ON")
    ok(not re.search(r"hsx_(rf_tx|relay)\s*([|^+]?=)(?!=)", lp.replace(body(lp, "hsl_air_off"), "")) and
       not re.search(r"&\s*s->hsx_(rf_tx|relay)", lp), "hs_live.c: written by hsl_air_off() alone")
    ok(len(re.findall(r"\bsettings_set\b", lv)) == 1 and "settings_set(&s);" in body(lv, "on_fav") and
       re.findall(r"\bsettings_update\b[^;]*;", lv) == ["settings_update(put_switches, 0);"] and
       not re.search(r"\b(settings_(?!set\b|get\b|update\b)\w+|SETTINGS_(?!FIELD\b)\w+)\s*\(", lv),
       "hs_live_ui.c: the settings written in two places, a saved setup's network and the switches off")
    st = body(lv, "on_start")
    ok(squeeze(st) ==
       ('{ struct settings s; char t[HSL_ASKED]; int r; (void)e; settings_get(&s); hsl_asked(&s, t, sizeof '
        't); if (strcmp(t, u->asked)) { memset(&s, 0, sizeof s); ask_open(); return; } r = missing(&s, t, '
        'sizeof t); if (r == HSL_OK) r = tune_hotspot(&s) ? -1 : 0; else menu_ui_note(t); memset(&s, 0, '
        'sizeof s); if (r) return; ask_close(); nt_set_on(0); if (hotspot_live_start()) '
        'menu_ui_note(tr(STR_HOTSPOT_COULD_NOT_START_NO)); u->shown = 0; }'),
       "hs_live_ui.c on_start(): what was shown still so, all looked at again, the radio there, the PTT the radio's, then LINK with RF TX")
    ok("hotspot_live_start" in st and len(re.findall(r"\bhotspot_live_start\b", lv)) == 1, "hs_live_ui.c: RELAY and RF TX on by START alone")
    ok(len(re.findall(r"\bon_start\b", lv)) == 2 and len(re.findall(r"\bask_open\(", lv)) == 4 and "static void ask_open(void);" in lv and
       squeeze(body(lv, "on_mode")) ==
       ('{ int want = (int)(intptr_t)lv_event_get_user_data(e), now; hotspot_status(&u->s); now = mode_now(); '
        'if (want != HSL_HOTSPOT) ask_close(); if (want == HSL_RADIO) go_radio(); else if (want == now) return; '
        'else if (want == HSL_TERMINAL) go_terminal(); else ask_open(); u->shown = 0; }'),
       "hs_live_ui.c: START is the key of the question alone, which the HOTSPOT key asks, or START again")
    ok(re.search(r"if \(why != HSL_OK\) \{[^}]*LV_OBJ_FLAG_CLICKABLE\);\s*\}", body(lv, "ask_open")) is not None,
       "hs_live_ui.c ask_open(): no START while something is missing")
    gt = body(lv, "go_terminal")
    at = [gt.find(w) for w in ("air_off()", "nt_set_on(1);", "if (!nt_is_on())", "hotspot_link(1);")]
    ok(-1 not in at and at == sorted(at) and re.search(r"if \(air_off\(\)\) \{[^}]*return;\s*\}", gt) is not None and
       re.search(r"if \(!nt_is_on\(\)\) \{[^}]*return;\s*\}", gt) is not None,
       "hs_live_ui.c go_terminal(): RF TX off first, Terminal on, and only then LINK (%s)" % at)
    ok(squeeze(body(lv, "go_radio")) == "{ nt_set_on(0); hotspot_link(0); air_off(); before.due = 1; give_back(); }",
       "hs_live_ui.c go_radio(): all off")
    # the three keys' own numbers, and no touch but a finger's: nothing sends
    # an event, and the callbacks are named where the keys are made alone
    ok(re.findall(r"\bon_mode, (\w+)", lv) == ["HSL_RADIO", "HSL_TERMINAL", "HSL_HOTSPOT"] and len(re.findall(r"\bon_mode\b", lv)) == 4 and
       re.findall(r"\bu->mode_k\[(\w+)\] = key\([^;]*?\bon_mode, (\w+)", lv) == [(m, m) for m in ("HSL_RADIO", "HSL_TERMINAL", "HSL_HOTSPOT")] and
       len(re.findall(r"\bgo_radio\b", lv)) == 2 and len(re.findall(r"\bgo_terminal\b", lv)) == 2,
       "hs_live_ui.c: RADIO, TERMINAL and HOTSPOT each its own, from the keys alone")
    ok(not re.search(r"\blv_(?:obj_)?(?:send_event|event_send)\w*|\blv_indev_\w*(?:send|wait|reset|set)\w*|\blv_group_send\w*", lv),
       "hs_live_ui.c: no event sent, a key is touched by the operator alone")
    ok(re.findall(r"\bhotspot_link\((\d)\)", lv) == ["0", "1"] and re.findall(r"\bnt_set_on\((\d)\)", lv) == ["0", "1", "0"],
       "hs_live_ui.c: LINK (but for START's) and Terminal turned by those three alone")
    # the receiver: two places, each refused while transmitting, off a code
    # plug channel first, simplex and no tone (the channel zeroed) to the
    # hotspot's own FREQ, back by what MIC V/M kept
    tu, gb = body(lv, "tune_hotspot"), squeeze(body(lv, "give_back"))
    ok(re.findall(r"\bby_auto = [^;]*;", gb) == ["by_auto = before.hz == before.hot_hz && rf_auto == HSX_RF_AUTO;"],
       "hs_live_ui.c give_back(): RF MODE AUTO's own going home is left to it")
    ok(squeeze(body(lv, "hot_ch")) == "{ struct mem_ch c; memset(&c, 0, sizeof c); c.hz = hz; c.mode = (int8_t)mode; return c; }",
       "hs_live_ui.c hot_ch(): a channel with no shift, no split, no tone")
    at = [tu.find(w) for w in ("c = hot_ch(s->hsx_rx_hz, hsl_radio_mode(s, ", "if (mem_extra_busy())", "cp_tune_leave(",
                               "radio_request(c.hz, c.mode);", "mem_extra_apply(&c);")]
    ok(-1 not in at and at == sorted(at), "hs_live_ui.c tune_hotspot(): as RPT DIR's listen(), to FREQ, simplex (%s)" % at)
    at = [gb.find(w) for w in ("mem_extra_busy() || hotspot_air_busy()", "if (cp_tune_channel()) return;", "if (!by_auto && (asked_hz() != before.hot_hz || !takes(", "cp_tune_leave(",
                               "mem_extra_vfo_keep(&before.extra, &before.put, &c);",
                               "if (!by_auto) { radio_request(before.hz, before.mode);", "mem_extra_vfo_back(")]
    ok(-1 not in at and at == sorted(at), "hs_live_ui.c give_back(): not while transmitting, not over the operator's own tuning (%s)" % at)
    ok(len(re.findall(r"\bradio_request\(", lv)) == 2, "hs_live_ui.c: tunes in those two alone")
    fv = body(lv, "on_fav")
    ok("hs_saved_use(&s, " in fv and not re.search(r"hsx_|\bhotspot_|\bnt_|\bair_off|\bradio_", fv),
       "hs_live_ui.c on_fav(): a saved setup as SAVED's USE takes it, no switch")
    for fn in ("hs_live_ui_open", "hs_live_ui_update", "rows_read", "on_last", "on_map", "texts"):
        ok(not re.search(r"\b(hotspot_link|nt_set_on|hotspot_live_start|air_off|settings_(set|update)|radio_request|tune_hotspot|go_\w+|on_start|on_mode\()\b",
                         body(lv, fn)), "hs_live_ui.c %s(): turns nothing on" % fn)
    ok(squeeze(body(strip_comments((root / "app/hotspot_ui.c").read_text(errors="replace")), "on_live")) ==
       "{ (void)e; hs_live_ui_open(p.root, p.top, p.h); }",
       "hotspot_ui.c: the LIVE key only opens the page")
    # DV GW's SETUP: RELAY and RF TX shown ON (START's, or saved) are turned
    # OFF by a touch, both kinds, and never the other way; what is shown is
    # what is, and showing it writes nothing
    hu = strip_comments((root / "app/hotspot_ui.c").read_text(errors="replace"))
    ok(squeeze(body(hu, "setup_next")) ==
       ('{ struct settings s; int shown_on = (f == HSF_RELAY || f == HSF_RFTX) && p.set_val[f] && '
        '!strcmp(lv_label_get_text(p.set_val[f]), "ON"); settings_get(&s); if (shown_on) { hotspot_live_stop(f == HSF_RELAY ? '
        'HS_LIVE_RELAY : HS_LIVE_RF_TX); *(f == HSF_RELAY ? &s.hsx_relay : &s.hsx_rf_tx) = 0; } else { hs_set_next(&s, f); } '
        'settings_set(&s); settings_get(&s); if (f == HSF_POWER) tx_guard_set_hotspot_power(tx_guard_hotspot_power_of(s.hsx_tx_pct)); '
        'memset(&s, 0, sizeof s); setup_values(); p.shown = 0; }'),
       "hotspot_ui.c setup_next(): a row shown ON is turned OFF, START's and the saved one")
    ok(squeeze(body(hu, "setup_values")) ==
       ('{ struct settings s; char v[72]; if (!p.set_panel) return; p.set_live = hotspot_live_on(); settings_get(&s); '
        'for (int f = 0; f < HSF_N; f++) { if (!p.set_val[f]) continue; hs_set_text(&s, f, v, sizeof v); if (p.set_live & '
        '(f == HSF_RELAY ? HS_LIVE_RELAY : f == HSF_RFTX ? HS_LIVE_RF_TX : 0)) lv_strlcpy(v, "ON", sizeof v); '
        'lv_label_set_text(p.set_val[f], v); } memset(&s, 0, sizeof s); setup_nets(); }'),
       "hotspot_ui.c setup_values(): what is on is shown ON, and only shown")
    ok(re.search(r"if \(p\.set_panel && p\.set_live != hotspot_live_on\(\)\)\s*setup_values\(\);", body(hu, "hotspot_ui_update")) is not None,
       "hotspot_ui.c: RELAY and RF TX drawn again when START's end elsewhere")
    ok(len(re.findall(r"\bhs_set_next\(", hu)) == 1 and len(re.findall(r"\bhsx_(?:relay|rf_tx)\b", body(hu, "setup_next"))) == 2 and
       not re.search(r"\bhsx_(?:relay|rf_tx)\s*([|^+]?=)(?!=)", hu) and "hotspot_live_start" not in hu and
       len(re.findall(r"\bsetup_next\b", hu)) == 4 and len(re.findall(r"\bon_setup_row\b", hu)) == 2 and
       squeeze(body(hu, "on_setup_row")) == ("{ int f = (int)(intptr_t)lv_event_get_user_data(e); if (hs_set_cycles(f)) "
                                             "{ setup_next(f); return; } p.field = f; open_keyboard(KBD_FIELD); }"),
       "hotspot_ui.c: RELAY and RF TX written by a touch on their rows alone")

    # -- MENU > TOOLS > TUNER: locked, and no way out at all
    entry = (r"\b(radio_tx_ask\w*|radio_want_tx\w*|tx_guard_may_key|tx_guard_keyed|tx_guard_ptt|tx_guard_set_\w+|"
             r"tx_guard_clear|tx_guard_operator|tx_guard_sweep_\w+|tx_guard_test_fpga_allow|tx_enable_\w+|"
             r"radio_tx_hold|radio_tx_end|radio_tx_digital|radio_tx_audio_\w+|radio_request\w*|rf_dac|rf_frame|"
             r"pin_set|tx_on\s*\(|radio_tx_force_off|gen_tx_\w+|sweep_\w+|cw_key\w*|kmem_send\w*|sbx_cw_\w+)\b")
    for name in ("app/tuner.c", "app/tuner.h", "app/tuner_ui.c", "app/tuner_ui.h"):
        q = root / name
        ok(q.exists(), "%s is there" % name)
        if not q.exists():
            continue
        s = strip_comments(q.read_text(errors="replace"))
        hit = re.search(entry, re.sub(r'"(?:[^"\\\n]|\\.)*"', '""', s))
        ok(hit is None, "%s names a transmit entry point (%s)" % (name, hit.group(0) if hit else ""))
        ok(re.search(r"\bradio_tx\.\w+(\[\w+\])?\s*(=[^=]|\+\+|--|[-+|&^]=)|\bradio\.\w+\s*=[^=]", s) is None,
           "%s writes the radio's state" % name)
    th = strip_comments((root / "app/tuner.h").read_text())
    tc = strip_comments((root / "app/tuner.c").read_text())
    tui = strip_comments((root / "app/tuner_ui.c").read_text())
    ok(re.findall(r"#\s*define\s+TUNER_BENCH_OPEN\s+(\S+)", th) == ["0"] and "ifndef TUNER_BENCH_OPEN" not in th,
       "tuner.h: TUNER_BENCH_OPEN is 0 (LOCKED), and no compiler option sets it")
    ok(re.search(r"TUNER_BENCH_OPEN", (root / "Makefile").read_text()) is None, "the Makefile sets TUNER_BENCH_OPEN")
    ok(tc.count('#include "') == 1 and '#include "tuner.h"' in tc, "tuner.c includes its own header only: pure")
    ok(re.search(r"!a->open \? TUNER_W_LOCKED", body(tc, "tuner_ask")) is not None, "tuner_ask(): the lock refuses")
    real = re.sub(r"#ifdef SIM\b.*?#endif", "", tui, flags=re.S)
    ok(re.findall(r"\.open\s*=\s*(\w+)", real) == ["TUNER_BENCH_OPEN"] and len(re.findall(r"\btuner_ask\(", real)) == 1,
       "tuner_ui.c: tuner_ask() once, open only as TUNER_BENCH_OPEN says")
    for p, s in files.items():
        rel = p.relative_to(root).as_posix()
        if rel not in ("app/tuner.c", "app/tuner.h", "app/tuner_ui.c", "app/tuner_ui.h"):
            ok(re.search(r"\btuner_(want|ask|poll|init|stop)\s*\(", s) is None, "%s runs the tuner's sequence" % rel)
        if rel not in ("app/tuner_run.c", "app/tuner_run.h", "app/tuner_ui.c") and "sim" not in p.parts:
            ok(re.search(r"\btuner_run_(start|want)\s*\(", s) is None, "%s starts a tuner's carrier" % rel)
        if rel not in ("app/tuner_run.c", "drivers/tx_guard.c", "drivers/tx_guard.h") and "sim" not in p.parts:
            ok(re.search(r"\btx_guard_tune_(begin|end|keyed)\s*\(", s) is None, "%s opens a tune (tuner_run.c alone may)" % rel)
            ok(rel == "drivers/radio.c" or re.search(r"\bTXG_SRC_TUNE\b", s) is None, "%s names TXG_SRC_TUNE" % rel)
    # its carrier (app/tuner_run.c): locked with the same constant, one ask,
    # radio_want_tx only stopped, the radio's mode only by radio_request()
    tr = strip_comments((root / "app/tuner_run.c").read_text())
    ok(re.search(r"if \(!TUNER_BENCH_OPEN \|\| state != R_IDLE\)\s*return;", body(tr, "tuner_run_start")) is not None and
       len(re.findall(r"state = R_BEGIN;", tr)) == 1, "tuner_run_start(): the lock first, and the only way in")
    ok(re.findall(r"\bradio_tx_ask\(([^;]*)\)\s*;", tr) == ["TUNER_RUN_ASK_S, TXG_SRC_TUNE"], "tuner_run.c asks once, as TXG_SRC_TUNE")
    ok(0 <= tr.find("tx_guard_tune_begin(pct) != TXG_OK") < tr.find("radio_tx_ask("), "tuner_run.c: the tune opened in tx_guard before it asks")
    ok(set(re.findall(r"\bradio_want_tx\s*=\s*([^;=]*);", tr)) == {"0"}, "tuner_run.c: radio_want_tx only stopped")
    ok(len(re.findall(r"\bradio_request\s*\(", tr)) == 2, "tuner_run.c: radio_request() twice (CW, the mode back)")
    ok(re.search(r"\b(rf_dac|rf_frame|pin_set|tx_on|cmd|dsp_word|tx_guard_may_key|tx_guard_keyed|tx_guard_clear|"
                 r"tx_guard_set_\w+|tx_guard_operator|tx_enable_\w+|radio_set|radio_tx_hold|radio_tx_drive|gen_tx_\w+)\s*\(", tr) is None,
       "tuner_run.c touches no hardware, no other keying and no power of its own")
    ok(re.search(r"#define\s+TX_GUARD_TUNE_MAX_PCT\s+30\b", (root / "drivers/tx_guard.h").read_text()) is not None and
       re.search(r"\[TXG_SRC_TUNE\]\s*=\s*\{\s*20,", guard) is not None, "a tuner's carrier: 3 W and 20 s at most")
    ok(re.search(r"asked_src == TXG_SRC_TUNE && !by_ptt &&\s*radio\.mode != RADIO_CW && radio\.mode != RADIO_CWR\)\s*\{\s*why = TXG_NO_MODE;", radio) is not None,
       "tx_poll(): a tuner's carrier in CW or CW-R only")

    # -- MENU > CW > CW MEM: one way out, kmem_send(), through tx_guard
    entry = (r"\b(radio_tx_ask|radio_want_tx|tx_guard_may_key|tx_guard_keyed|tx_guard_ptt|tx_guard_set_\w+|"
             r"tx_guard_clear|tx_guard_test_fpga_allow|tx_enable_\w+|radio_tx_hold|radio_tx_end|radio_tx_digital|"
             r"radio_tx_audio_\w+|rf_dac|rf_frame|pin_set|tx_on|radio_tx_force_off|cw_key(?!_busy\b)\w*|sbx_cw_\w+)\b")
    # cw_key_busy() only reads (a message waiting or going out: the TX line, kmem_tx_why),
    # checked below to stay so
    for name in ("app/kmem.c", "app/kmem.h", "app/kmem_file.c", "app/kmem_file.h", "app/kmem_ui.c",
                 "app/kmem_ui.h"):
        q = root / name
        ok(q.exists(), "%s is there" % name)
        if not q.exists():
            continue
        s = strip_comments(q.read_text(errors="replace"))
        s = re.sub(r'"(?:[^"\\\n]|\\.)*"', '""', s)
        if name == "app/kmem.c":
            s = s.replace(body(s, "kmem_send"), "")
        hit = re.search(entry, s)
        ok(hit is None, "%s names a transmit entry point (%s)" % (name, hit.group(0) if hit else ""))
    kmc = strip_comments((root / "app/kmem.c").read_text())
    send = body(kmc, "kmem_send")
    ok(send != "", "kmem_send() is there")
    ok(0 <= send.find("kmem_text(") < send.find("!tx_guard_enabled()") < send.find("return TXG_TX_OFF"),
       "kmem_send(): the message made first, then Transmit OFF refuses")
    asks = re.findall(entry, send)
    ok(asks == ["cw_key_send"],
       "kmem_send() asks for a transmission by cw_key_send() once and nothing else (%s)" % ",".join(asks))
    ok(0 <= send.find("return TXG_TX_OFF") < send.find("cw_key_send("),
       "kmem_send(): Transmit OFF refuses before cw_key_send()")
    for p, s in files.items():
        rel = p.relative_to(root).as_posix()
        if rel not in ("app/kmem.c", "drivers/cw_key.c", "drivers/cw_key.h"):
            ok(not re.search(r"\bcw_key_send\s*\(", s), "%s sends CW text (kmem_send() alone may)" % rel)
    ok(len(re.findall(r"\bcw_key_send\s*\(", kmc)) == 1, "kmem.c: cw_key_send() once, in kmem_send()")
    busy = body(strip_comments((root / "drivers/cw_key.c").read_text()), "cw_key_busy")
    ok(busy != "" and re.fullmatch(r"\{\s*return ready \|\| k\.active;\s*\}", busy.strip()) is not None,
       "cw_key_busy() only reads cw_key's state (kmem.c may call it): %r" % busy.strip())
    for p, s in files.items():
        rel = p.relative_to(root).as_posix()
        if rel not in ("app/kmem.c", "app/kmem_ui.c", "app/kmem.h", "app/cw_coach_ui.c"):
            ok(not re.search(r"\bkmem_send\(", s), "%s sends a keyer memory (the KEYER page and COACH only)" % rel)
    # -- the CW page's COACH: its three keys alone send, a message a touch, by
    # kmem_send(); what is decoded, the page's update and the advice never do
    for name in ("app/cw_coach.c", "app/cw_coach.h", "app/cw_coach_ui.c", "app/cw_coach_ui.h", "app/cw_ui.c"):
        q = root / name
        ok(q.exists(), "%s is there" % name)
        s = re.sub(r'"(?:[^"\\\n]|\\.)*"', '""', strip_comments(q.read_text(errors="replace"))) if q.exists() else ""
        hit = re.search(entry, s)
        ok(hit is None, "%s names a transmit entry point (%s)" % (name, hit.group(0) if hit else ""))
        ok(name == "app/cw_coach_ui.c" or not re.search(r"\bkmem_send\w*", s), "%s sends" % name)
    cui = strip_comments((root / "app/cw_coach_ui.c").read_text())
    ok(len(re.findall(r"\bkmem_send\(", cui)) == 1 and "kmem_send(" in body(cui, "send_text"),
       "cw_coach_ui.c: kmem_send() once, in send_text()")
    ok(re.search(r"\bwpm\s*=\s*kmem_wpm\(\)[^}]*\bkmem_send\([^;]*\bwpm\b", body(cui, "send_text")) is not None,
       "cw_coach_ui.c: SEND at kmem_wpm(), the keyer's speed now")
    rest = cui
    for f in ("on_send", "on_agn", "on_qrs"):
        ok(body(cui, f).count("send_text(") == 1, "cw_coach_ui.c %s(): one message a touch" % f)
        rest = rest.replace(body(cui, f), "")
        ok(re.findall(r"[^;{}]*\b%s\b[^;{}]*" % f, rest) != [] and len(re.findall(r"\b%s\b" % f, rest)) == 2 and
           re.search(r"\bkey\(\d, w, %s," % f, rest) is not None, "cw_coach_ui.c: %s is a key's touch and nothing else" % f)
    ok(rest.count("send_text(") == 1, "cw_coach_ui.c: send_text() called by the three keys alone")
    ok(re.search(r"lv_obj_add_event_cb\(o, cb, LV_EVENT_CLICKED, 0\)", body(cui, "key")) is not None and
       "lv_obj_send_event" not in cui, "cw_coach_ui.c: its keys by a touch")
    kui = strip_comments((root / "app/kmem_ui.c").read_text())
    ok(re.search(r"\bsbx_kmem_expand\(", kui) is None, "kmem_ui.c makes messages through kmem.c only")
    # SEND keys at the keyer's speed now (kmem_wpm(): radio_key.wpm), never
    # the settings' key_wpm, which holds no speed on a card with none saved
    # (multi_saved 0) [HW 2026-12-19: the first SEND refused, TXG_LOCKED]
    ok(re.search(r"\bwpm\s*=\s*kmem_wpm\(\)[^}]*\bkmem_send\([^;]*\bwpm\b", body(kui, "on_send")) is not None,
       "kmem_ui.c: SEND at kmem_wpm(), the keyer's speed now")
    ok(re.search(r"\bradio_key\.wpm\b", body(kmc, "kmem_wpm")) is not None,
       "kmem_wpm() is the keyer's own speed, radio_key.wpm")
    for p, s in files.items():
        rel = p.relative_to(root).as_posix()
        if rel not in ("app/main.c", "app/radio_ui.c", "rtos/settings.h"):
            ok(not re.search(r"\bkey_wpm\b", s),
               "%s reads the settings' key_wpm (a sender's speed is kmem_wpm(), radio_key.wpm)" % rel)

    # -- the web page's PTT (app/web_ptt.c, docs/WEB_PTT.md): keys only by
    # radio_tx_ask(WEB_PTT_ASK_S, TXG_SRC_WEB), once, in web_ptt_poll(),
    # when the gate says so (keyed_gate: Web PTT ON and a password) and the
    # page let go since it was stopped; stops with radio_tx_ask(0, ...)
    wp_p = root / "app/web_ptt.c"
    ok(wp_p.exists(), "app/web_ptt.c is there")
    wp = strip_comments(wp_p.read_text()) if wp_p.exists() else ""
    asks = re.findall(r"\bradio_tx_ask\(([^;]*)\)\s*;", wp)
    ok(sorted(a.strip() for a in asks) == ["0, TXG_SRC_WEB", "0, TXG_SRC_WEB", "WEB_PTT_ASK_S, TXG_SRC_WEB"],
       "web_ptt.c: radio_tx_ask(WEB_PTT_ASK_S, TXG_SRC_WEB) once, else only stops (got %s)" % asks)
    m = re.search(r"#define\s+WEB_PTT_ASK_S\s+(\d+)", (root / "app/web_ptt.h").read_text() if (root / "app/web_ptt.h").exists() else "")
    ok(m is not None and 0 < int(m.group(1)) <= 30, "web_ptt.h: WEB_PTT_ASK_S 1..30 s")
    # unkeyed within 1 s of a lost heartbeat (Bruce, 2026-12-20): the page's
    # keep-alive at least every 500 ms and at least twice per heartbeat;
    # the heartbeat and the stuck-Wi-Fi watch (polled every 100 ms) each
    # under 1 s with a turn to spare
    wph = (root / "app/web_ptt.h").read_text() if (root / "app/web_ptt.h").exists() else ""
    hb = re.search(r"#define\s+WEB_PTT_HEARTBEAT_MS\s+(\d+)", wph)
    stale = re.search(r"#define\s+WEB_PTT_STALE_MS\s+(\d+)", wph)
    page = (root / "wifi/web_page.html").read_text(encoding="utf-8") if (root / "wifi/web_page.html").exists() else ""
    ka = re.findall(r"setInterval\(\(\)=>pttCmd\(0\),(\d+)\)", page)
    ok(len(ka) == 1 and int(ka[0]) <= 500, "web_page.html: one keep-alive timer, every 500 ms or less (got %s)" % ka)
    ok(hb is not None and int(hb.group(1)) + 100 <= 1000, "web_ptt.h: WEB_PTT_HEARTBEAT_MS + a Wi-Fi turn within 1 s")
    ok(hb is not None and len(ka) == 1 and 2 * int(ka[0]) <= int(hb.group(1)),
       "web PTT: at least two keep-alives per heartbeat")
    ok(stale is not None and int(stale.group(1)) + 100 <= 1000, "web_ptt.h: WEB_PTT_STALE_MS + main.c's 100 ms within 1 s")
    wpoll = body(wp, "web_ptt_poll")
    ok(re.search(r"want\s*=\s*keyed_gate\s*&&\s*!gen_tx_locked\(GEN_TX_WEBPTT\)\s*&&\s*sbx_webptt_ptt\(now_ms\)\s*==\s*1\s*;",
                 wpoll) is not None,
       "web_ptt_poll(): wants transmit only with a keyed gate saying so and the bench lock open")
    ok(re.search(r"#define GEN_TX_BENCH_WEBPTT\s+1\b", (root / "app/gen_tx.h").read_text()) is not None,
       "gen_tx.h: GEN_TX_BENCH_WEBPTT 1 (open: Bruce, 2026-12-25)")
    for fn in ("web_ptt_hello", "web_ptt_login", "web_ptt_cmd"):
        ok("gen_tx_locked(GEN_TX_WEBPTT)" in body(wp, fn), "%s(): refused while the bench lock is shut" % fn)
    ok(re.search(r"if\s*\(\s*want\s*&&\s*!asked\s*&&\s*!need_release\s*\)\s*\{[^}]*radio_tx_ask\(WEB_PTT_ASK_S, TXG_SRC_WEB\)",
                 wpoll) is not None, "web_ptt_poll(): asks only under want, not asked yet, and let go since a stop")
    ok(re.search(r"else if\s*\(\s*!want\s*&&\s*asked\s*\)\s*\{\s*stop\(", wpoll) is not None,
       "web_ptt_poll(): stops what it asked once the gate drops (heartbeat lost, let go)")
    wcfg = body(wp, "web_ptt_config")
    ok(len(re.findall(r"\bkeyed_gate\s*=\s*1\s*;", wp)) == 1 and
       re.search(r"if\s*\(\s*on\s*&&\s*password\s*&&\s*password\[0\][^{]*\{[^}]*keyed_gate\s*=\s*1", wcfg) is not None,
       "web_ptt_config(): the gate keyed only with Web PTT ON and a console password")
    ok(re.search(r"stop\(", wcfg) is not None and wcfg.find("stop(") < wcfg.find("keyed_gate = 1"),
       "web_ptt_config(): a change stops what was asked before the gate is keyed again")
    ok("stop(" in body(wp, "web_ptt_drop"), "web_ptt_drop(): stops what was asked")
    ok(re.search(r"radio_tx_ask\(0, TXG_SRC_WEB\)", body(wp, "web_ptt_watch")) is not None,
       "web_ptt_watch(): stops when the Wi-Fi task stops polling")
    ok(not re.search(r"\b(radio_want_tx|tx_guard_\w+|tx_enable_\w+|rf_dac|rf_frame|pin_set|tx_on|radio_sub_\w+|"
                     r"settings_\w+)\s*\(|\bradio_want_tx\b", wp),
       "web_ptt.c names no other transmit entry point, the switch, the cap or the settings")
    web_c = strip_comments((root / "wifi/web.c").read_text())
    ok(not re.search(r"\bradio_tx_ask\b|\bradio_want_tx\b|\btx_guard_\w+\s*\(", web_c), "wifi/web.c keys nothing itself")
    srv = body(web_c, "serve")
    # authorised() now takes the login cookie as well as the query (web-audit
    # M1); the invariant checked is the same: the /ptt/ handler is reached
    # only past the console-password gate.
    i_pw, i_ptt = srv.find("if (!authorised(q, cookie))"), srv.find('"/ptt/"')
    ok(0 <= i_pw < i_ptt, "web.c serve(): /ptt/ only after the console password check")
    ok(re.search(r"web_guard_secret_eq\(pass, password\)", body(web_c, "authorised")) is not None,
       "web.c authorised(): the request's p= against the console password")
    wsend = body(web_c, "web_send")
    ok(re.search(r"web_ptt_config\(web_ptt_on\(s\.web_ptt\),\s*password\)", wsend) is not None and
       wsend.find("web_ptt_config(") < wsend.find("web_ptt_poll("),
       "web.c web_send(): the gate configured from SET > Function > Web PTT and the password, then polled")
    # ... ON only once turned ON on the radio since the start (Bruce,
    # 2026-12-26), whatever is saved: the menu row alone says so
    ok(re.search(r"\{\s*return started && web_ptt_on_of\(saved\);\s*\}", body(wp, "web_ptt_on")) is not None
       and re.findall(r"\bstarted\s*=(?!=)[^;]*;", wp) == ["started = on == 1;"]
       and re.search(r"static volatile int started\s*;", wp) is not None,
       "web_ptt.c: Web PTT OFF at every start until web_ptt_start(1)")
    for p, s in files.items():
        rel = p.relative_to(root).as_posix()
        if rel not in ("app/menu_ui.c", "app/web_ptt.c", "app/web_ptt.h"):
            ok(not re.search(r"\bweb_ptt_start\b", s), "%s turns the web PTT on (its menu row only)" % rel)
    ok("web_ptt" not in body(web_c, "web_config"),
       "web.c web_config() (in wifi.c's critical section) leaves the web PTT alone: no SimpleLink call there")
    ok("web_ptt_drop()" in body(web_c, "web_stop") and "web_ptt_drop()" in body(web_c, "web_lost"),
       "web.c: the server stopped or the module lost drops the web PTT")
    ok(re.search(r"\bweb_ptt_watch\([^;]*,\s*tx_guard_touches\(\)\)", strip_comments((root / "app/main.c").read_text())) is not None,
       "main.c: the gui task watches the Wi-Fi task's polling and the operator's touches (web_ptt_watch)")
    rui = strip_comments((root / "app/radio_ui.c").read_text())
    ok(re.search(r"if\s*\(\s*radio_tx\.on\s*&&\s*web_ptt_keyed\(\)\s*\)\s*\{\s*ui_warn_show\(tr\(STR_RADIO_WEB_PTT\)",
                 body(rui, "tx_warning")) is not None,
       "radio_ui.c tx_warning(): the screen says WEB PTT while the web page's PTT holds the transmitter")
    ok(re.search(r"^RADIO_WEB_PTT=WEB PTT$", (root / "ui/lang/en.txt").read_text(encoding="utf-8"), flags=re.M) is not None,
       "en.txt: RADIO_WEB_PTT is \"WEB PTT\"")
    wwatch = body(wp, "web_ptt_watch")
    ok(re.search(r"touches\s*!=\s*touches_at", wwatch) is not None and wwatch.find("touches != touches_at") < wwatch.find("radio_tx_ask(0, TXG_SRC_WEB)"),
       "web_ptt_watch(): a touch on the radio (its own PTT, any key) stops the web PTT")
    for p, s in files.items():
        rel = p.relative_to(root).as_posix()
        # drivers/duplex.c and drivers/txfreq.c name it only to say the web
        # PTT honours DUP (duplex_src_ok) and dTX/SPLIT (txfreq_src_ok); they
        # ask for nothing (checked just below)
        if rel not in ("app/web_ptt.c", "drivers/tx_guard.c", "drivers/duplex.c", "drivers/txfreq.c"):
            ok(not re.search(r"\bTXG_SRC_WEB\b", s), "%s names TXG_SRC_WEB (web_ptt.c only)" % rel)
        if rel not in ("wifi/web.c", "app/web_ptt.c"):
            ok(not re.search(r"\bweb_ptt_(config|cmd|login|hello|poll|drop)\s*\(", s),
               "%s drives the web PTT gate (the Wi-Fi task's web.c only)" % rel)
    dup_c = strip_comments((root / "drivers/duplex.c").read_text())
    ok(not re.search(r"\bradio_tx_ask\(|\bradio_want_tx\b|\btx_guard_may_key\(|\btx_guard_keyed\(|\btx_on\(|\brf_dac\(", dup_c)
       and re.search(r"case TXG_SRC_WEB:", body(dup_c, "duplex_src_ok")) is not None
       and len(re.findall(r"\bTXG_SRC_WEB\b", dup_c)) == 1,
       "drivers/duplex.c: TXG_SRC_WEB named once, in duplex_src_ok(); it asks for and keys nothing")
    txf_c = strip_comments((root / "drivers/txfreq.c").read_text(encoding="utf-8"))
    ok(len(re.findall(r"\bTXG_SRC_WEB\b", txf_c)) == 1
       and re.search(r"case TXG_SRC_WEB:", body(txf_c, "txfreq_src_ok")) is not None
       and not re.search(r"radio_tx_ask|radio_want_tx|tx_guard_may_key|tx_guard_keyed|tx_on\(", txf_c),
       "drivers/txfreq.c: TXG_SRC_WEB named once, in txfreq_src_ok(); it asks for and keys nothing")
    hdr = strip_comments((root / "drivers/tx_guard.h").read_text())
    srcs = re.search(r"enum tx_guard_src\s*\{(.*?)\}", hdr, flags=re.S)
    names = re.findall(r"\b(TXG_SRC_\w+)", srcs.group(1)) if srcs else []
    ok("TXG_SRC_WEB" in names and names.index("TXG_SRC_WEB") > names.index("TXG_SRC_ASKED"),
       "tx_guard.h: TXG_SRC_WEB after the operator's own sources (held as automatic)")
    ok(re.search(r"\[TXG_SRC_WEB\]\s*=\s*\{", guard) is not None, "tx_guard.c: TXG_SRC_WEB has its own rule")
    m = re.search(r"case F_WEB_PTT:(.*?)break;", fo, flags=re.S)
    ok(m is not None and not re.search(r"radio_tx_ask|radio_want_tx|tx_guard|tx_enable|rf_dac|tx_on|web_ptt_config",
                                       m.group(1)), "menu: F_WEB_PTT only sets the value")
    # -- CW keyed per element (drivers/cw_key.c): one way in, through
    # tx_guard; the keyer's words only while keyed
    cwk_p = root / "drivers/cw_key.c"
    ok(cwk_p.exists(), "drivers/cw_key.c is there")
    cwk = strip_comments(cwk_p.read_text()) if cwk_p.exists() else ""
    send = body(cwk, "cw_key_send")
    ok(send != "", "cw_key.c has cw_key_send()")
    first = re.search(r"if\s*\(([^)]*\))\s*\)?", send)
    ok(first is not None and "!tx_guard_enabled()" in first.group(1) and
       send.find("TXG_TX_OFF") < send.find("sbx_cw_send(") < send.find("radio_tx_ask("),
       "cw_key_send(): Transmit OFF checked first, before the text is queued or transmit asked")
    ok(re.findall(r"\bradio_tx_ask\(([^)]*)\)", cwk) == ["CW_KEY_ASK_S, TXG_SRC_CW", "CW_KEY_ASK_S, TXG_SRC_SWEEP_ID"],
       "cw_key.c asks only radio_tx_ask(CW_KEY_ASK_S, TXG_SRC_CW), and the sweep's ID's")
    ok(re.findall(r"\bradio_tx_ask\(([^)]*)\)", send) == ["CW_KEY_ASK_S, TXG_SRC_CW"],
       "cw_key_send() asks only radio_tx_ask(CW_KEY_ASK_S, TXG_SRC_CW)")
    send_id = body(cwk, "cw_key_send_id")
    ok(re.findall(r"\bradio_tx_ask\(([^)]*)\)", send_id) == ["CW_KEY_ASK_S, TXG_SRC_SWEEP_ID"],
       "cw_key_send_id() asks only radio_tx_ask(CW_KEY_ASK_S, TXG_SRC_SWEEP_ID)")
    first = re.search(r"if\s*\(([^)]*\))\s*\)?", send_id)
    ok(first is not None and "!tx_guard_enabled()" in first.group(1) and
       send_id.find("TXG_TX_OFF") < send_id.find("sbx_cw_send(") < send_id.find("radio_tx_ask("),
       "cw_key_send_id(): Transmit OFF checked first, before the text is queued or transmit asked")
    ok(send.find("ready_src = TXG_SRC_CW") >= 0 and send_id.find("ready_src = TXG_SRC_SWEEP_ID") >= 0,
       "cw_key.c: each text keeps whose request it came with")
    ok(not re.search(r"\b(radio_want_tx|rf_dac|rf_frame|pin_set|tx_on|cmd|dsp_word)\b", cwk),
       "cw_key.c keys or writes the hardware itself")
    for p, s in files.items():
        rel = p.relative_to(root).as_posix()
        if rel != "drivers/cw_key.c" and "sim" not in p.parts:
            ok(not re.search(r"\bsbx_cw_(tick|send|ptt|abort|set_speed|set_hang_ms)\s*\(", s),
               "%s runs the CW keyer (cw_key.c alone may)" % rel)
        if rel not in ("drivers/cw_key.c", "drivers/radio.c"):
            ok(not re.search(r"\bcw_key_(take|start|poll|hold|stuck|stop)\s*\(|CW_KEY_GATE", s),
               "%s drives CW keying (radio.c tx_poll alone may)" % rel)
    for fn in ("cw_key_take", "cw_key_start", "cw_key_poll", "CW_KEY_STUCK", "CW_KEY_GATE_ON", "CW_KEY_GATE_OFF"):
        n_all = len(re.findall(r"\b" + fn + r"\b", radio))
        ok(n_all >= 1 and n_all == len(re.findall(r"\b" + fn + r"\b", tx_poll)),
           "radio.c: %s only in tx_poll()" % fn)
    # every request taken takes CW's text with it, whoever holds the
    # transmitter: one taken while a PTT or the paddle held it left
    # cw_key.c's ready at 1 and every later SEND refused [HW, int16,
    # 2026-12-19]; held by them, the text is dropped (cw_key_stop), logged,
    # and the request keys nothing
    ok(re.search(r"int want = take_ask\(&asked_src\);\s*int asked = want >= 0;", tx_poll) is not None,
       "tx_poll(): whether a request was taken, from take_ask() itself")
    ok(re.search(r"if\s*\(asked\)\s*\{\s*cw_want\s*=\s*cw_key_take\(asked_src\);", tx_poll) is not None,
       "tx_poll(): CW's text taken with every request taken")
    ok(re.search(r"if\s*\(cw_want && \(by_ptt \|\| by_key\)\)\s*\{\s*LOGW\([^;]*\);\s*cw_key_stop\(\);\s*cw_want = 0;\s*want = -1;",
                 tx_poll) is not None,
       "tx_poll(): a text taken while the PTT or the paddle holds the transmitter: logged, dropped, nothing keyed")
    ok(len(re.findall(r"\bcw_key_take\(", tx_poll)) == 1 and
       re.search(r"!by_ptt && !by_key\)\s*cw_want\s*=\s*cw_key_take", tx_poll) is None,
       "tx_poll(): no request taken without its text (no cw_key_take behind the PTT or the paddle)")
    ok(len(re.findall(r"why = TXG_LOCKED;\s*LOGW\(\"TX refused: ", tx_poll)) >= 2,
       "tx_poll(): CW's and the sweep ID's refusals logged, not silent")
    # upstream's keyer (9bd89ef): BK-IN's keying asks tx_guard as the paddle's
    # own source, and a refusal is not asked again until the paddle is let go
    ok(len(re.findall(r"tx_guard_may_key\(by_key \? TXG_SRC_KEY : by_vox \? TXG_SRC_VOX : !by_ptt \? asked_src : "
                      r"ptt_src == 2 \? TXG_SRC_BT : TXG_SRC_MIC,", tx_poll)) == 2,
       "tx_poll(): BK-IN's keying asks tx_guard (TXG_SRC_KEY), with Transmit OFF and before keying")
    # -- VOX (#118, drivers/vox.c; tests/test_vox.c has the decision): keyed
    # only here, as its own source TXG_SRC_VOX, by tx_poll's one path (the
    # same checks as the PTT's), held open till vox_poll lets it go; never
    # over a PTT, the paddle or a request; Transmit OFF, a mode it may not
    # key in, a refusal or a cut turn VOX OFF (the TOT latch clears at once
    # with no PTT held, so a cut VOX would key again at the next word)
    ok(re.search(r"\} else if \(vox_st == VOX_KEY && want < 0 && !radio_tx\.on && !by_ptt && !by_key\) \{\s*"
                 r"want = 1;\s*by_vox = 1;\s*ptt_src = 0;", tx_poll) is not None,
       "tx_poll(): VOX keys only by want = 1 on tx_poll's path, nothing else holding it, the mic's audio")
    # -- MOD Input (#205, drivers/mod_in.h; tests/test_mod_in.c): it chooses
    # the sound of the hand microphone's PTT and nothing else: asked in one
    # place, the PTT still judged as TXG_SRC_MIC, VOX the microphone's
    modc = strip_comments((root / "drivers/mod_in.c").read_text())
    ok(re.search(r"want = 1;\s*by_ptt = 1;\s*ptt_src = \(PPR\(5\) & P5_MICPTT\) \|\| mod_in_pc_held\(\) \? mod_in_ptt_src\(radio\.mode\) : 2;\s*bt_audio_words\(\);", tx_poll) is not None
       and sorted(re.findall(r"\bmod_in_\w+(?=\()", radio)) == ["mod_in_pc_held", "mod_in_pc_held", "mod_in_ptt_src"]
       and "|| bt_ptt() || mod_in_pc_held();" in body(radio, "ptt_poll"),
       "radio.c: MOD Input: the PC's PTT is a button in ptt_poll(), the sound chosen at the press, its word before the carrier")
    ok(re.search(r"mod_in_ptt_src\(radio\.mode\) != RADIO_TX_AUDIO_USB \|\| !tx_guard_enabled\(\) \|\| radio_net_ptt \|\| !usb_civ_ready\(\)\)\s*return -1;", modc) is not None
       and len(re.findall(r"\bpc_down = 1\b", modc)) == 1, "mod_in_pc_ptt(): USB chosen and open, the mode, Transmit ON, the link; else not taken")
    ok("ptt_src == 3" not in radio and not re.search(r"\b(?:tx_guard(?!_enabled)|radio_tx|radio_want|cmd|PPR)\w*\s*\(", modc), "mod_in.c keys and sends nothing")
    ok("#define MOD_USB_BENCHED 1" in (root / "drivers/mod_in.h").read_text() and re.search(r"if \(!usb \|\| !open_\)\s*return RADIO_TX_AUDIO_MIC;", modc) is not None,
       "mod_in: USB open for the beta test; locked, the microphone")
    for p, s in files.items():
        rel = p.relative_to(root).as_posix()
        if rel not in ("drivers/mod_in.c", "app/ui_cmd.c") and not rel.startswith("tests/"):
            ok(not re.search(r"\bmod_in_unlock\(", s), "%s unlocks MOD Input USB (the console only)" % rel)
    cm = body(strip_comments((root / "app/ui_cmd.c").read_text()), "cmd_mod")
    ok(0 <= cm.find("remote_local()") < cm.find("mod_in_unlock("), "the console's mod unlock: over USB only")
    ok(len(re.findall(r"\bby_vox\s*=\s*1\b", tx_poll)) == 1 and "by_vox" not in radio.replace(tx_poll, ""),
       "radio.c: by_vox set in one place, and only tx_poll() knows it")
    ok("vox_st = vox_poll(step_ms, by_vox && radio_tx.on);" in tx_poll and
       tx_poll.find("vox_st = vox_poll(") < tx_poll.find("vox_st == VOX_KEY"),
       "tx_poll(): VOX's answer taken once a poll, before the key-up")
    ok(re.search(r"tx_open = by_ptt \|\| by_key \|\| by_vox;", tx_poll) is not None,
       "tx_poll(): a VOX transmission held open (its time-out timer the PTT's)")
    ok(re.search(r"if \(by_vox && vox_st == VOX_UNKEY\)\s*radio_tx\.until = now;", tx_poll) is not None,
       "tx_poll(): VOX lets go when vox_poll says so")
    ok(re.search(r"if \(vox_on\(\) && !tx_guard_enabled\(\)\)\s*vox_off\(tx_guard_why_text\(TXG_TX_OFF\)\);", tx_poll)
       is not None, "tx_poll(): Transmit OFF turns VOX OFF")
    ok(re.search(r"if \(vox_on\(\) && !tx_guard_vox_mode\(radio\.mode, radio_tx_digital\)\)\s*vox_off\(", tx_poll)
       is not None, "tx_poll(): a mode VOX may not key in turns it OFF")
    ok(re.search(r"if \(by_vox && want > 0 && !radio_tx\.on && why != TXG_OK\)\s*vox_off\(tx_guard_why_text\(why\)\);",
                 tx_poll) is not None, "tx_poll(): VOX refused: OFF, with the reason")
    end = tx_poll[tx_poll.find("radio_tx_end = 0;"):]
    m = re.search(r"if \(by_vox && tx_cut\)\s*vox_off\(", end)
    ok(m is not None and m.start() < end.find("tx_cut = 0;"), "tx_poll(): VOX cut: OFF, before tx_cut is cleared")
    ok(re.search(r"by_key = 0;\s*by_vox = 0;", tx_poll) is not None, "tx_poll(): by_vox cleared when nothing is keyed")
    ok("cmd(vox_lvl_sent ? VOX_LVL_ON_WORD : VOX_LVL_OFF_WORD);" in tx_poll and
       re.search(r"#define VOX_LVL_ON_WORD 0x5B000001u", strip_comments((root / "drivers/vox.h").read_text())) is not None,
       "tx_poll(): the SHARC's levels (5B) asked for while VOX is ON")
    vox = strip_comments((root / "drivers/vox.c").read_text())
    ok(re.search(r"static volatile int vox_is;", vox) is not None and "vox_is = 1;" in body(vox, "vox_set_on"),
       "drivers/vox.c: OFF at power-on, ON only through vox_set_on()")
    vso = body(vox, "vox_set_on")
    ok(0 <= vso.find("if (!tx_on)") < vso.find("vox_is = 1;") and 0 <= vso.find("if (!voice_ok)") < vso.find("vox_is = 1;"),
       "vox_set_on(): refused with Transmit OFF or outside a voice mode")
    ok(not re.search(r"\b(radio_tx_ask|radio_want_tx|tx_on|cmd|rf_dac|tx_guard_may_key|tx_guard_keyed)\s*\(", vox) and
       "radio_want_tx" not in vox, "drivers/vox.c: decides only; keys nothing, sends nothing")
    # VOX's switch (radio_ui.c key_vox, the VOX key): ON only through
    # vox_set_on() with Transmit ON and a voice mode, nowhere else; OFF at
    # every start (main.c vox_init); never in the settings file; "VOX" on
    # the status bar while ON
    rui = strip_comments((root / "app/radio_ui.c").read_text())
    ok(re.search(r"vox_set_on\(!vox_on\(\), tx_guard_enabled\(\), tx_guard_vox_mode\(radio\.mode, radio_tx_digital\)\)",
                 body(rui, "key_vox")) is not None, "radio_ui.c key_vox(): VOX ON only with Transmit ON, in a voice mode")
    callers = sorted(q.relative_to(root).as_posix() for q, t in files.items()
                     if re.search(r"\bvox_set_on\(", t) and "tests" not in q.parts and q.name not in ("vox.c", "vox.h"))
    ok(callers == ["app/radio_ui.c"], "vox_set_on() called from radio_ui.c alone (from %s)" % callers)
    ok(not any(re.search(r"\bvox_set_on\(\s*1\b", t) for t in files.values()), "nothing turns VOX ON by a constant")
    sh = strip_comments((root / "rtos/settings.h").read_text())
    ok(re.search(r"\bvox_(on|enable|is)\b", sh) is None, "settings.h: VOX ON/OFF is not saved")
    ok(re.search(r"vox_init\(\);", strip_comments((root / "app/main.c").read_text())) is not None,
       "main.c: vox_init() (VOX OFF) at the start")
    ok(".vox = vox_on() != 0" in rui and
       re.search(r"if \(s->vox\)\s*lv_obj_remove_flag\(b->vox,", strip_comments((root / "ui/status_bar.c").read_text()))
       is not None, "the status bar shows VOX while it is ON")
    ok(re.search(r"if\s*\(by_key && !radio_tx\.on\)\s*key_refused\s*=\s*1;", tx_poll) is not None and
       re.search(r"!key_refused\)\s*key_tx_want\s*=\s*1;", body(radio, "radio_key_poll")) is not None,
       "radio_key_poll(): BK-IN refused is not asked again until the paddle is let go")
    kp = body(radio, "radio_key_poll")
    ok("radio_want_tx" not in kp and "tx_on(" not in kp and "radio_tx_ask" not in kp,
       "radio_key_poll(): BK-IN only asks tx_poll (key_tx_want), never keys or asks round it")
    take = body(cwk, "cw_key_take")
    ok(re.search(r"if\s*\(src == TXG_SRC_CW\)\s*return 1;\s*cw_key_stop\(\);", take) is not None,
       "cw_key_take(): the text kept for TXG_SRC_CW's request only, else dropped")
    ok(re.search(r"if\s*\(src != ready_src\)\s*\{\s*cw_key_stop\(\);\s*return 0;\s*\}", take) is not None and
       take.find("src != ready_src") < take.find("TXG_SRC_SWEEP_ID") < take.find("src == TXG_SRC_CW"),
       "cw_key_take(): a text only with the request it came with (CW's, or the sweep ID's)")
    ok(re.search(r"asked_src == TXG_SRC_SWEEP_ID && !by_ptt &&\s*\(!cw_want \|\| \(radio\.mode != RADIO_CW && radio\.mode != RADIO_CWR\)\)",
                 tx_poll) is not None,
       "tx_poll(): the sweep ID's request without its text, or outside CW, refused")
    ok(re.search(r"asked_src == TXG_SRC_SWEEP && !by_ptt &&\s*radio\.mode != RADIO_CW && radio\.mode != RADIO_CWR\)\s*\{\s*why = TXG_NO_MODE;",
                 tx_poll) is not None,
       "tx_poll(): the sweep's steps refused outside CW")
    gate_on = tx_poll.find("cmd(CW_KEY_GATE_ON)")
    keyb = tx_poll.rfind("why == TXG_OK", 0, gate_on)
    ok(gate_on > 0 and keyb > 0 and tx_poll.find("tx_on();", gate_on) > gate_on and
       tx_poll.find("tx_on();", keyb) > gate_on, "tx_poll(): the CW gate on just before tx_on(), on the way that keys")
    ok(re.search(r"if\s*\(tx_cw && !tx_cut\)\s*\{[^}]*cw_key_poll\(", tx_poll) is not None,
       "tx_poll(): the keyer's runs only while keyed CW and not cut")
    ok(re.search(r"if\s*\(st == CW_KEY_STUCK\)\s*\{[^}]*tx_cut\s*=\s*1", tx_poll) is not None,
       "tx_poll(): a stuck key cuts the transmission")
    off = tx_poll.find("tx_off();")
    ok(off > 0 and tx_poll.find("cmd(CW_KEY_GATE_OFF)") > off, "tx_poll(): the CW gate off only after tx_off()")
    ok(re.search(r"why\s*=\s*TXG_LOCKED;", tx_poll) is not None and
       re.search(r"asked_src == TXG_SRC_CW && !by_ptt &&\s*\(!cw_want \|\| \(radio\.mode != RADIO_CW && radio\.mode != RADIO_CWR\)\)",
                 tx_poll) is not None,
       "tx_poll(): CW's request without its text, or outside CW, refused")
    # -- the antenna sweep (app/sweep_tx.c, docs/ANTENNA_SWEEP.md; Bruce,
    #    2026-12-18): its steps ask only radio_tx_ask(SWEEP_ASK_S,
    #    TXG_SRC_SWEEP), its ID only cw_key_send_id(); radio_want_tx only
    #    stopped; no hardware of its own; tunes by radio_request() only (a
    #    step, and the radio put back); Transmit OFF first and armed by a
    #    touch (gen_tx_arm) before anything; the sweep's 5 % only through
    #    tx_drive_of() under tx_guard_sweep_keyed(), and its sources named
    #    nowhere else; its latch cleared only by tx_guard_sweep_clear_swr()
    swp = root / "app/sweep_tx.c"
    ok(swp.exists(), "app/sweep_tx.c is there")
    sw = strip_comments(swp.read_text()) if swp.exists() else ""
    ok(re.findall(r"\bradio_tx_ask\(([^;]*)\)\s*;", sw) == ["SWEEP_ASK_S, TXG_SRC_SWEEP"],
       "sweep_tx.c asks only radio_tx_ask(SWEEP_ASK_S, TXG_SRC_SWEEP)")
    ok(len(re.findall(r"\bcw_key_send_id\s*\(", sw)) == 1 and not re.search(r"\bcw_key_send\s*\(", sw),
       "sweep_tx.c sends CW by cw_key_send_id() once, never cw_key_send()")
    ok(set(re.findall(r"\bradio_want_tx\s*=\s*([^;]*);", sw)) == {"0"}, "sweep_tx.c: radio_want_tx only stopped")
    ok(not re.search(r"\b(rf_dac|rf_frame|pin_set|tx_on|cmd|dsp_word|tx_guard_may_key|tx_guard_keyed|tx_guard_clear|"
                     r"tx_guard_set_\w+|radio_set|radio_tune|radio_want_hz|radio_want_mode|play_audio_put|play_tx_put|"
                     r"sbx_cw_\w+|tx_guard_sweep_drive|tx_guard_drive_target)\s*\(", sw),
       "sweep_tx.c touches no hardware, no keying and no power of its own")
    ok(len(re.findall(r"\bradio_request\s*\(", sw)) == 3,
       "sweep_tx.c: radio_request() three times (a step, the ID's step, the radio back)")
    sst = body(sw, "sweep_start")
    ok(0 <= sst.find("TXG_TX_OFF") < sst.find("gen_tx_arm(GEN_TX_SWEEP)") < sst.find("station_call(")
       < sst.find("sweep_plan(") < sst.find("state = SWEEP_STARTING"),
       "sweep_start(): Transmit OFF, the lock and a touch, a callsign, the band plan, then asked")
    ok(sw.find("tx_guard_freq(radio.hz") >= 0 and
       sw.find("tx_guard_freq(radio.hz") < sw.find("radio_tx_ask(SWEEP_ASK_S"),
       "sweep_tx.c: every step checked against the band plan before it is asked")
    ok("tx_guard_sweep_begin()" in body(sw, "begin") and "tx_guard_sweep_end()" in sw,
       "sweep_tx.c: each sweep opened and closed in tx_guard")
    stock_protections(root, files, radio, guard)
    chan_asked(root, files)
    drv = body(radio, "tx_drive_of")
    ok(re.search(r"if\s*\(tx_guard_sweep_keyed\(\)\)\s*return tx_guard_sweep_drive\(", drv) is not None,
       "tx_drive_of(): the sweep's drive only while tx_guard_sweep_keyed()")
    sdrv = body(guard, "tx_guard_sweep_drive")
    ok(re.search(r"if\s*\(!tx_guard_sweep_keyed\(\) \|\| held_at_min\(\)\)\s*return tx_guard_supply_drive\(t, t\[0\]\);\s*"
                 r"return tx_guard_supply_drive\(t, tx_guard_drive_of\(t, tx_guard_sweep_ceiling\(\)\)\);\s*\}?$", sdrv.strip()) is not None,
       "tx_guard_sweep_drive(): MIN unless the sweep's own keying, else the sweep's ceiling")
    ok(re.search(r"TX_GUARD_SWEEP_MAX_PCT\s*<\s*TX_GUARD_POWER_MAX_PCT", body(guard, "tx_guard_sweep_ceiling")) is not None,
       "tx_guard_sweep_ceiling(): never above the build's ceiling")
    ok("sw.open" in body(guard, "tx_guard_sweep_keyed") and "st.keyed" in body(guard, "tx_guard_sweep_keyed"),
       "tx_guard_sweep_keyed(): keyed, inside an open sweep")
    for p, s2 in files.items():
        rel = p.relative_to(root).as_posix()
        if "sim" in p.parts:
            continue
        if rel not in ("drivers/radio.c", "drivers/tx_guard.c"):
            ok(not re.search(r"\btx_guard_sweep_(drive|keyed)\b", s2), "%s uses the sweep's power (radio.c alone may)" % rel)
        if rel not in ("app/sweep_tx.c", "drivers/tx_guard.c"):
            ok(not re.search(r"\btx_guard_sweep_(begin|end|clear_swr)\b", s2), "%s opens or clears a sweep (sweep_tx.c alone may)" % rel)
            ok(not re.search(r"\bcw_key_send_id\b", s2) or rel == "drivers/cw_key.c",
               "%s sends the sweep's CW ID (sweep_tx.c alone may)" % rel)
        if rel not in ("app/sweep_tx.c", "drivers/tx_guard.c", "drivers/radio.c"):
            ok(not re.search(r"\bTXG_SRC_SWEEP\b", s2), "%s names TXG_SRC_SWEEP" % rel)
        if rel not in ("drivers/cw_key.c", "drivers/tx_guard.c", "drivers/radio.c"):
            ok(not re.search(r"\bTXG_SRC_SWEEP_ID\b", s2), "%s names TXG_SRC_SWEEP_ID" % rel)
    mainc = strip_comments((root / "app/main.c").read_text())
    ok(re.search(r"gen_tx_poll\(\);.*?sweep_poll\(\);", mainc, flags=re.S) is not None,
       "main.c: the sweep polled from the radio loop")
    txc_p = root / "dsp/tx.c"
    txc = strip_comments(txc_p.read_text()) if txc_p.exists() else ""
    kyc_p = root / "dsp/keyer.c"
    kyc = strip_comments(kyc_p.read_text()) if kyc_p.exists() else ""
    ok(re.search(r"key\s*=\s*on;", txc) is not None and
       re.search(r"if\s*\(cwkey_gate\(\)\)\s*\{\s*key\s*=\s*transmitting\s*&&\s*settle\s*==\s*0\s*\?\s*cwkey_step\(\)\s*:\s*0;", kyc) is not None,
       "dsp/tx.c, keyer.c: the CW key is down only while the transmit bit is on (the memories' runs too)")
    ok(re.search(r"zi\s*=\s*keyer_on\(\)\s*\|\|\s*cwkey_gate\(\)\s*\?\s*FM_LEVEL \* keyer_env\(\)\s*:\s*FM_LEVEL;", txc) is not None,
       "dsp/tx.c CW: the carrier the keyer's envelope while the keyer or a memory has it")
    # -- SSB's COMP and the ALC (upstream's, va3bpf/Open705 bf75c78; dsp/tx.c,
    #    docs/HF_TX_SSB.md): shaping only, never keying. COMP on the
    #    microphone's speech only, before the TBW's filter and the peak
    #    limiter, so it does not raise the peak; its gain never under 1;
    #    the limiter's ceiling the ALC's peak (6F), SSB's and AM's; the 6A
    #    and 6F words from radio.c alone (comp_word, alc_word), to our
    #    SHARC program alone (dsp_from_sd), at key-up and when they change
    ssb = re.search(r"case RX_USB:\s*case RX_LSB:(.*?)break;", dsp_tx, re.S)
    ssb = ssb.group(1) if ssb else ""
    i_comp, i_lim = ssb.find("speech("), ssb.find("lim_run(")
    ok(0 <= i_comp < ssb.find("lp_run(") and i_comp < i_lim,
       "dsp/tx.c SSB: COMP before the TBW's filter and the limiter")
    ok(re.search(r"else if\s*\(from_mic\)\s*a\s*=\s*speech\(a\);", ssb) is not None
       and re.search(r"if\s*\(from_mic\)\s*a\s*=\s*speech\(a\);", body(dsp_tx, "isb_run")) is not None
       and re.search(r"a\s*=\s*txeq_run\(a\);\s*return\s+comp_on\s*\?\s*compress\(a\)\s*:\s*a;", body(dsp_tx, "speech")) is not None
       and dsp_tx.count("speech(") == 3 and dsp_tx.count("txeq_run(") == 1,
       "dsp/tx.c SSB: the equaliser (#165), then COMP, on the microphone's audio only")
    ok(re.search(r"2\.0f \* peak \*", ssb) is not None, "dsp/tx.c SSB: scaled to the ALC's peak")
    am = re.search(r"case RX_AM:(.*?)break;", dsp_tx, re.S)
    am = am.group(1) if am else ""
    ok(re.search(r"0\.5f \* peak \* lp_run\(&lp_a, a\);\s*zq = 0\.0f;\s*lim_run\(&zi, &zq\);", am) is not None,
       "dsp/tx.c AM: the audio through the limiter (never past 100 %)")
    cs = body(dsp_tx, "ceiling_set")
    ok(re.search(r"lim_ceiling\(mode_now == RX_AM \? 0\.5f \* peak : peak\)", cs) is not None,
       "dsp/tx.c ceiling_set(): the limiter's ceiling the peak (AM's audio half of it)")
    ok("ceiling_set();" in body(dsp_tx, "tx_reset") and "ceiling_set();" in body(dsp_tx, "tx_peak"),
       "dsp/tx.c: the ceiling set at each key-up and each 6F word")
    aud = body(dsp_tx, "audio")
    ok(re.search(r"from_mic\s*=\s*0\s*;", aud) is not None and aud.find("from_mic = 0") < aud.find("test == 1") and
       re.search(r"from_mic\s*=\s*!data_src\s*;", aud) is not None,
       "dsp/tx.c audio(): from_mic only for the microphone (not the test signals, not the ARM's sound)")
    ok(len(re.findall(r"\bcompress\(", dsp_tx)) == 2, "dsp/tx.c: COMP in SSB, DSB and ISB alone (speech())")
    ok(re.search(r"if\s*\(g < 1\.0f\)\s*g\s*=\s*1\.0f;", body(dsp_tx, "compress")) is not None,
       "dsp/tx.c compress(): COMP's gain never under 1 (not a gate)")
    dmain = strip_comments((root / "dsp/main.c").read_text())
    ok(re.search(r"top == 0x6A\)\s*tx_comp\(w\)", dmain) is not None, "dsp/main.c: the 6A word to tx_comp")
    ok(re.search(r"top == 0x6F\)\s*tx_peak\(w\)", dmain) is not None, "dsp/main.c: the 6F word to tx_peak")
    ok("0x6A" not in body(radio, "mic_word"), "radio.c mic_word(): no 6A word (comp_word's)")
    ok(re.search(r"cmd\(0x6A000000 \| \(uint32_t\)comp_sent\)", body(radio, "comp_word")) is not None,
       "radio.c comp_word(): the 6A word")
    ok(re.search(r"cmd\(0x6F000000 \| \(uint32_t\)alc_sent\)", body(radio, "alc_word")) is not None,
       "radio.c alc_word(): the 6F word")
    # the ALC's peak under Max TX Power: radio.c asks alc_peak() (the
    # capped RF POWER, drivers/alc_peak.c), never alc_level() directly
    ok(not re.search(r"\balc_level\(", radio), "radio.c: alc_level() direct, past the power cap (alc_peak only)")
    ok(re.search(r"alc_sent\s*=\s*alc_peak\(radio\.band, radio_tx_power\)", body(radio, "alc_word")) is not None,
       "radio.c alc_word(): the peak from alc_peak (the capped RF POWER)")
    # CESSB's note is shown whatever its lock: it said "locked" in rc.3 with the lock open (N6MUD)
    said = {p.name: re.search(r"^TXEQ_CESSB_NOTE=(.*)$", p.read_text(), flags=re.M) for p in (root / "ui/lang").glob("*.txt")}
    ok(len([1 for m in said.values() if m]) >= 5 and not any(
        re.search(r"lock|bench|gesperrt|bloque|verrouill|ロック", m.group(1), flags=re.I) for m in said.values() if m),
       "ui/lang: CESSB's note says locked, and TX_CESSB_BENCHED is 1")
    en = (root / "ui/lang/en.txt").read_text()
    for key in ("VOICE_NOT_YET_TX", "APRS_DIGI_HELP"):      # shown always, their transmit open
        m = re.search(r"^%s=(.*)$" % key, en, flags=re.M)
        ok(m is not None and not re.search(r"lock|bench|not yet:", m.group(1)), "ui/lang/en.txt: %s says locked" % key)
    apk = strip_comments((root / "drivers/alc_peak.c").read_text())
    ok(re.search(r"return alc_level\(band, tx_guard_power\(pct\)\);", body(apk, "alc_peak")) is not None,
       "drivers/alc_peak.c alc_peak(): RF POWER through tx_guard_power (Max TX Power) first")
    ton = body(radio, "tx_on")
    ok(re.search(r"if\s*\(dsp_from_sd\)\s*\{\s*alc_word\(\);\s*comp_word\(\);\s*"
                 r"if\s*\(radio\.mode == RADIO_LSB \|\| radio\.mode == RADIO_USB\)\s*eq_words\(\);\s*\}", ton) is not None
       and len(re.findall(r"\beq_words\(", radio)) == 2,
       "radio.c tx_on(): the 6F, 6A and (SSB) 5E words to our SHARC program only, at key-up")
    # TX EQ (#165), CESSB and the 4 and 5 kHz TX bandwidths: open since
    # their bench (2026-12-30), each still behind its one line
    eq = (root / "drivers/tx_eq.h").read_text()
    ok("#define TX_EQ_BENCHED 1" in eq and "TX_EQ_BENCHED" not in (root / "Makefile").read_text(),
       "drivers/tx_eq.h: TX EQ open since its bench")
    ok(re.search(r"if\s*\(!TX_EQ_BENCHED \|\| !e->on\)\s*return 1;", strip_comments((root / "drivers/tx_eq.c").read_text()))
       is not None, "drivers/tx_eq.c tx_eq_words(): OFF with the line at 0")
    ok("#define TX_CESSB_BENCHED 1" in eq and "return TX_CESSB_BENCHED && on ? 0x200 : 0;" in (root / "drivers/tx_eq.c").read_text(),
       "drivers/tx_eq.h: CESSB open since its bench")
    ok((root / "drivers/radio.c").read_text().count("tx_cessb_bit(tx_cessb_on)") == 1, "radio.c: CESSB's bit through its lock only")
    ok("(TX_EQ_BENCHED ? PASSBAND_TBW_5K : PASSBAND_TBW_NAR)" in (root / "app/voice_set.c").read_text(),
       "app/voice_set.c: the 4 and 5 kHz TX bandwidths with TX EQ alone")
    for p, s in files.items():
        rel = p.relative_to(root).as_posix()
        if rel != "drivers/radio.c" and "sim" not in p.parts:
            ok(not re.search(r"0x6[AF]0[01]", s), "%s sends a 6A or 6F word (radio.c only)" % rel)
        if rel not in ("drivers/radio.c", "app/radio_ui.c", "app/main.c", "remote/dsp_cmd.c") and "sim" not in p.parts:
            ok(not re.search(r"\bradio_comp_(on|level)\s*=(?!=)", s),
               "%s sets COMP (FUNCTION, MULTI, the start and the console only)" % rel)
    # -- RTTY's TX line (app/rtty_tx.c, docs/HF_TX_RTTY.md): on gen_tx's
    #    FREQ carrier only. Transmit OFF checked first, before anything is
    #    kept, armed or asked; HF and USB/LSB only; armed only by the line's
    #    OK (rtty_tx_send) and started only by gen_tx_start(&rtty_mode, ...)
    #    there, so the ask is gen_tx's radio_tx_ask(m->ask_s, m->src) with
    #    RTTY_TX_ASK_S and TXG_SRC_RTTY: the ceiling, the SWR trip, the TOT
    #    and the watchdog hold as for every path; no ask, stop or modulator
    #    switch of its own; disarmed after each line; the library's
    #    transmitter run by rtty_tx.c alone (loaded in the voc task's start),
    #    sent from the RTTY page alone
    rt_path = root / "app/rtty_tx.c"
    ok(rt_path.exists(), "app/rtty_tx.c is there")
    rt = strip_comments(rt_path.read_text()) if rt_path.exists() else ""
    send = body(rt, "rtty_tx_send")
    first = re.search(r"\{\s*int n, why;\s*if\s*\(([^)]*\))\)\s*return TXG_TX_OFF;", send)
    ok(first is not None and "!tx_guard_enabled()" in first.group(1) and
       0 <= send.find("TXG_TX_OFF") < send.find("gen_tx_arm(") < send.find("memcpy(t.text") < send.find("gen_tx_start("),
       "rtty_tx_send(): Transmit OFF checked first, before RTTY is armed, the text kept or transmit asked")
    ok(re.search(r"mode != RADIO_USB && mode != RADIO_LSB\)\s*return TXG_NO_MODE;", send) is not None and
       re.search(r"hz >= RTTY_TX_HF_TOP\)\s*return TXG_OUT_OF_BAND;", send) is not None,
       "rtty_tx_send(): USB or LSB, HF only")
    ok(re.findall(r"\bgen_tx_start\(([^;]*)\)\s*;", rt) == ["&rtty_mode, hz, mode"],
       "rtty_tx.c starts only by gen_tx_start(&rtty_mode, hz, mode), in rtty_tx_send")
    ok(re.findall(r"\bgen_tx_arm\(([^)]*)\)", rt) == ["GEN_TX_RTTY"] and "gen_tx_arm(" in send,
       "rtty_tx.c arms RTTY only in rtty_tx_send() (the line's OK)")
    ok(re.search(r"\.carrier\s*=\s*GEN_TX_FREQ,", rt) is not None and re.search(r"\.src\s*=\s*TXG_SRC_RTTY,", rt)
       is not None and re.search(r"\.ask_s\s*=\s*RTTY_TX_ASK_S,", rt) is not None and
       re.search(r"\.modes\s*=\s*1u << RADIO_USB \| 1u << RADIO_LSB,", rt) is not None,
       "rtty_tx.c: FREQ, RTTY's limits and RTTY_TX_ASK_S, USB or LSB")
    ok(re.search(r"#define RTTY_TX_ASK_S\s+30\b", (root / "app/rtty_tx.h").read_text()) is not None,
       "rtty_tx.h: RTTY_TX_ASK_S 30")
    ok(not re.search(r"\brf_dac\b|\brf_frame\b|\bpin_set\b|\btx_on\b|\bcmd\(|\bdsp_word\b|\btx_guard_may_key\b", rt),
       "rtty_tx.c touches no hardware and no keying of its own")
    ok(not re.search(r"\bradio_tx_ask\(|\bradio_tx_digital\b|\bradio_want_tx\s*=", rt),
       "rtty_tx.c asks, stops and switches the modulator only through gen_tx")
    ok("gen_tx_disarm(GEN_TX_RTTY)" in body(rt, "rtty_tx_poll"), "rtty_tx_poll(): disarmed after each line")
    ok(re.search(r"\bsbx_rtty_tx_(config|send)\(", send) is None and "sbx_rtty_tx_config(" in body(rt, "start"),
       "rtty_tx.c: the library loaded by the voc task (the mode's start), not the gui task")
    ok(re.search(r"\[TXG_SRC_RTTY\]\s*=\s*\{\s*31,", guard) is not None, "tx_guard.c: TXG_SRC_RTTY's key-down limit 31 s")
    voc = strip_comments((root / "app/voc_cmd.c").read_text())
    mo = body(voc, "mode_of")
    ok("rtty_tx_mode" not in voc and mo.find("gen_tx_voc_mode()") >= 0,
       "voc_cmd.c mode_of(): RTTY's transmitter is gen_tx's (its own is gone)")
    for p, s in files.items():
        rel = p.relative_to(root).as_posix()
        if rel != "app/rtty_tx.c" and "sim" not in p.parts:
            ok(not re.search(r"\bsbx_rtty_tx_\w+\(", s), "%s runs RTTY's transmitter (rtty_tx.c only)" % rel)
        if rel not in ("app/rtty_ui.c", "app/rtty_tx.c"):
            ok(not re.search(r"\brtty_tx_send\(", s), "%s sends RTTY (the RTTY page only)" % rel)

    # -- the shared generated-transmit path (app/gen_tx.c, docs/TX_STATUS.md):
    #    Transmit OFF first in arming and starting; armed only by a touch on
    #    the panel; every mode locked by its bench switch (0); asks only by
    #    radio_tx_ask(m->ask_s, m->src) in gen_tx_start, after every check;
    #    radio_want_tx only stopped; no hardware of its own; the AUDIO
    #    carrier only through radio_tx_audio_source/feed (compiled off);
    #    polled from main.c's radio loop; its voc mode before FT8's
    gp = root / "app/gen_tx.c"
    ok(gp.exists(), "app/gen_tx.c is there")
    gt = strip_comments(gp.read_text()) if gp.exists() else ""
    gh = (root / "app/gen_tx.h").read_text() if (root / "app/gen_tx.h").exists() else ""
    for k in ("FT8", "WSPR", "PSK", "RTTY", "FSKHELL", "APRS", "SWEEP", "BBS", "TBEACON", "DIGI"):
        ok(re.search(r"#define GEN_TX_BENCH_%s\s+1\b" % k, gh) is not None,
           "gen_tx.h: GEN_TX_BENCH_%s 1 (open: Bruce, 2026-12-25)" % k)
    arm = body(gt, "gen_tx_arm")
    ok(0 <= arm.find("TXG_TX_OFF") < arm.find("gen_tx_locked(") < arm.find("tx_guard_touched_within(GEN_TX_PRESS_MS)")
       < arm.find("armed[kind] = 1"), "gen_tx_arm(): Transmit OFF, the lock, a touch just now, then armed")
    st = body(gt, "gen_tx_start")
    order = [st.find(x) for x in ("TXG_TX_OFF", "gen_tx_locked(", "!armed[m->kind]", "!ready()", "busy()",
                                  "TXG_NO_MODE", "tx_guard_freq_src(", "radio_tx_audio_source(RADIO_TX_AUDIO_ARM)",
                                  "radio_tx_digital = 1", "radio_tx_ask(")]
    ok(all(x >= 0 for x in order) and order == sorted(order),
       "gen_tx_start(): OFF, lock, armed, ready, busy, mode, band plan, audio source, then asks: %s" % order)
    ok(re.findall(r"\bradio_tx_ask\(([^;]*)\)\s*;", gt) == ["m->ask_s, m->src"],
       "gen_tx.c asks only radio_tx_ask(m->ask_s, m->src)")
    ok(set(re.findall(r"\bradio_want_tx\s*=\s*([^;]*);", gt)) == {"0"}, "gen_tx.c: radio_want_tx only stopped")
    # one exception: FreeDV's bench lock lives in tx_guard (it refuses the
    # PTTs too, which never pass through gen_tx), so gen_tx_unlock opens
    # and closes it there, and nothing else in gen_tx.c does
    ok(not re.search(r"\b(rf_dac|rf_frame|pin_set|tx_on|cmd|dsp_word|tx_guard_may_key|tx_guard_keyed|"
                     r"tx_guard_set_(?!fdv_open\b)\w+|tx_guard_clear|play_audio_put|play_tx_put)\s*\(", gt),
       "gen_tx.c touches no hardware and no keying of its own")
    ok(len(re.findall(r"\btx_guard_set_fdv_open\(", gt)) == 2
       and len(re.findall(r"\btx_guard_set_fdv_open\(", body(gt, "gen_tx_unlock"))) == 2,
       "gen_tx.c: tx_guard_set_fdv_open only in gen_tx_unlock (FreeDV's lock)")
    rd = body(gt, "ready")
    ok(all(x in rd for x in ("radio.rx", "dsp_from_sd", "!radio_hold", "!radio_held", "!radio_want_dsp_flash")),
       "gen_tx.c ready(): the radio up, our DSP program, nothing loading or held")
    poll = body(gt, "gen_tx_poll")
    ok(re.search(r"g\.stop_req \|\| !tx_guard_enabled\(\) \|\| !gen_tx_armed\(m->kind\)", poll) is not None,
       "gen_tx_poll(): stops on the operator's stop, Transmit OFF, the lock or disarming")
    main_c2 = strip_comments((root / "app/main.c").read_text())
    ok("gen_tx_poll();" in main_c2, "main.c: the radio loop polls gen_tx")
    kit = files.get(root / "apps/kit/app_kit.c", "")
    ok("gen_tx_poll();" in kit, "apps/kit/app_kit.c: an app's radio loop polls gen_tx")
    voc2 = strip_comments((root / "app/voc_cmd.c").read_text())
    mo2 = body(voc2, "mode_of")
    ok(mo2.find("gen_tx_voc_mode()") >= 0 and "ft8_tx_mode" not in mo2,
       "voc_cmd.c mode_of(): gen_tx's FREQ mode (FT8's own is gone: FT8 is on gen_tx)")
    # FT8 (app/ft8_tx.c) keys only through gen_tx: gen_tx_start(&ft8_mode,
    # ...) once, in ft8_tx_poll; no ask, no modulator switch of its own;
    # armed by its CQ and answer (the operator's touch) only
    f8 = strip_comments((root / "app/ft8_tx.c").read_text())
    # (FT4 and JT65 too, the page's other modes: mode_of() is &ft8_mode,
    # &ft4_mode or &jt65_mode and nothing else, kind_of() GEN_TX_FT8,
    # GEN_TX_FT4 or GEN_TX_JT65)
    ok(re.findall(r"\bgen_tx_start\(([^;]*)\)\s*;", f8) == ["mode_of(t.mode), radio.hz, radio.mode"]
       and "gen_tx_start(" in body(f8, "ft8_tx_poll"), "ft8_tx.c keys only by gen_tx_start(mode_of(t.mode), ...) in ft8_tx_poll")
    ok(re.sub(r"\s+", " ", body(f8, "mode_of")).strip()
       == "{ return mode == FT8_M_FT4 ? &ft4_mode : mode == FT8_M_JT65 ? &jt65_mode : &ft8_mode; }",
       "ft8_tx.c mode_of(): &ft4_mode, &jt65_mode or &ft8_mode, nothing else")
    ok(re.sub(r"\s+", " ", body(f8, "kind_of")).strip()
       == "{ return mode == FT8_M_FT4 ? GEN_TX_FT4 : mode == FT8_M_JT65 ? GEN_TX_JT65 : GEN_TX_FT8; }",
       "ft8_tx.c kind_of(): GEN_TX_FT4, GEN_TX_JT65 or GEN_TX_FT8, nothing else")
    ok(not re.search(r"\bradio_tx_ask\(|\bradio_tx_digital\b|\bradio_want_tx\s*=", f8),
       "ft8_tx.c asks, stops and switches the modulator only through gen_tx")
    ok(re.findall(r"\bgen_tx_arm\(([^;]*)\)\s*;", f8) == ["kind_of(mode)"] and "gen_tx_arm(" in body(f8, "can_ask"),
       "ft8_tx.c arms FT8, FT4 or JT65 only in can_ask() (CQ, answer: the operator's touch)")
    ok(re.search(r"ft4_mode = \{[^}]*\.modes\s*=\s*1u << RADIO_USB,[^}]*\}", f8) is not None
       and re.search(r"ft4_mode = \{[^}]*\.src\s*=\s*TXG_SRC_FT4,[^}]*\}", f8) is not None
       and re.search(r"ft4_mode = \{[^}]*\.kind\s*=\s*GEN_TX_FT4,[^}]*\}", f8) is not None
       and re.search(r"ft4_mode = \{[^}]*\.ask_s\s*=\s*FT4_TX_MAX_S,[^}]*\}", f8) is not None,
       "ft8_tx.c: FT4 in USB only, with FT4's lock, limits and FT4_TX_MAX_S")
    ok(re.search(r"jt65_mode = \{[^}]*\.modes\s*=\s*1u << RADIO_USB,[^}]*\}", f8) is not None
       and re.search(r"jt65_mode = \{[^}]*\.src\s*=\s*TXG_SRC_JT65,[^}]*\}", f8) is not None
       and re.search(r"jt65_mode = \{[^}]*\.kind\s*=\s*GEN_TX_JT65,[^}]*\}", f8) is not None
       and re.search(r"jt65_mode = \{[^}]*\.carrier\s*=\s*GEN_TX_FREQ,[^}]*\}", f8) is not None
       and re.search(r"jt65_mode = \{[^}]*\.ask_s\s*=\s*JT65_TX_MAX_S,[^}]*\}", f8) is not None,
       "ft8_tx.c: JT65 in USB only, on FREQ, with JT65's lock, limits and JT65_TX_MAX_S")
    # JT65's modulator: started in start65 (the voc task's start, VFP),
    # run in freq65, stopped by the mode's stop; nowhere else
    ok(re.findall(r"\bsbx_jt65_tx_start\(", body(f8, "start65")) == ["sbx_jt65_tx_start("]
       and re.findall(r"\bsbx_jt65_tx_start\(", f8) == ["sbx_jt65_tx_start("]
       and re.findall(r"\bsbx_jt65_tx_next\(", body(f8, "freq65")) == ["sbx_jt65_tx_next("]
       and re.findall(r"\bsbx_jt65_tx_next\(", f8) == ["sbx_jt65_tx_next("]
       and re.findall(r"\bsbx_jt65_tx_abort\b", f8) == ["sbx_jt65_tx_abort"]
       and re.search(r"jt65_mode = \{[^}]*\.stop\s*=\s*sbx_jt65_tx_abort,[^}]*\}", f8) is not None,
       "ft8_tx.c: JT65's modulator only in start65 / freq65 / the mode's stop")
    jt_max = re.search(r"#define JT65_TX_MAX_S\s+(\d+)", f8)
    ok(jt_max is not None and 47 < int(jt_max.group(1)) < 59,
       "ft8_tx.c: JT65_TX_MAX_S covers 46.8 s of symbols, inside the minute")
    ok(re.search(r"\.modes\s*=\s*1u << RADIO_USB,", f8) is not None and re.search(r"\.src\s*=\s*TXG_SRC_FT8,", f8)
       is not None and re.search(r"\.ask_s\s*=\s*TX_MAX_S,", f8) is not None,
       "ft8_tx.c: FT8 in USB only, with FT8's limits and TX_MAX_S")
    for p, s2 in files.items():
        rel = p.relative_to(root).as_posix()
        if rel not in ("app/gen_tx.c", "app/voc_cmd.c", "apps/kit/kit_tx.c") and "sim" not in p.parts:
            ok(not re.search(r"\bgen_tx_voc_mode\(", s2), "%s runs gen_tx's transmitter" % rel)
        if rel != "app/ft8_tx.c" and "sim" not in p.parts:
            ok(not re.search(r"\bsbx_jt65_tx_\w+\b", s2), "%s runs JT65's modulator (ft8_tx.c only)" % rel)
        if rel not in ("app/gen_tx.c", "app/main.c", "apps/kit/app_kit.c") and "sim" not in p.parts:
            ok(not re.search(r"\bgen_tx_poll\(", s2),
               "%s polls gen_tx (main.c's radio loop only, or an app's: apps/kit)" % rel)

    # apps/kit/kit_tx.c does voc_cmd.c's part of it in a card app, and is held
    # to more: it names nothing that keys, unlocks, arms or sets a power,
    # and gives a signal or holds the transmitter in turn() only, with the
    # DSP's transmit audio (which comes only while radio.c keys, after
    # tx_guard said yes) and gen_tx's own mode there
    kt = files.get(root / "apps/kit/kit_tx.c", "")
    ok(kt != "", "apps/kit/kit_tx.c is there")
    ok(not re.search(r"\b(radio_tx_ask|radio_want_tx|radio_tx_power\w*|tx_guard_\w+|tx_enable_\w+|tx_on|"
                     r"gen_tx_(?!voc_mode\b)\w+|radio_tx_digital|radio_tx_audio_\w+|rf_dac|rf_frame|dsp_word|"
                     r"pin_set|radio_restart|radio_request|settings_\w+|handover_\w+)\b", kt)
       and not re.search(r"\bradio_tx_end\s*=[^=]", kt),
       "kit_tx.c names nothing that keys, arms, unlocks or sets a power")
    tn = body(kt, "turn")
    i_none, i_empty = tn.find("if (!m) {"), tn.find("if (wr == rd) {")
    i_hold, i_put = tn.find("radio_tx_hold = 1"), tn.find("play_tx_put(")
    ok(re.search(r"\*m = RADIO_MODE_DV\(radio\.mode\) \? 0 : gen_tx_voc_mode\(\);", tn) is not None
       and len(re.findall(r"\bgen_tx_voc_mode\(", kt)) == 1,
       "kit_tx.c turn(): the mode is gen_tx's, asked each turn")
    ok(re.search(r"if \(m != on\) \{\s*let_go\(\);", tn) is not None
       and "radio_tx_hold = 0" in body(kt, "let_go"),
       "kit_tx.c turn(): the mode over or gone, the transmitter let go")
    ok(re.search(r"if \(!m\) \{\s*rd = wr;\s*return;\s*\}", tn) is not None
       and re.search(r"if \(wr == rd\) \{[^}]*return;\s*\}", tn) is not None
       and 0 <= i_none < i_empty < i_hold < i_put,
       "kit_tx.c turn(): no mode, or no transmit audio: back before anything is held or sent")
    ok(len(re.findall(r"radio_tx_hold\s*=(?!\s*0;)", kt)) == 1 and len(re.findall(r"\bplay_tx_put\(", kt)) == 1
       and len(re.findall(r"->tx_start\(", kt)) == 1 and i_empty < tn.find("->tx_start("),
       "kit_tx.c: the transmitter held, fed and its mode started in turn() only")
    ok(re.search(r"if \(tag != SCOPE_TAG_MIC\)\s*return;", body(kt, "take")) is not None,
       "kit_tx.c take(): the transmit audio only, never the receiver's samples")
    # -- WSPR (app/wspr_tx.c): on gen_tx only; armed only by the page's TX
    #    key (wspr_tx_request), started only by gen_tx_start(&wspr_mode,
    #    ...) in wspr_tx_poll, USB only, WSPR's limits; disarmed after each
    wp2 = root / "app/wspr_tx.c"
    ok(wp2.exists(), "app/wspr_tx.c is there")
    ws = strip_comments(wp2.read_text()) if wp2.exists() else ""
    ok(re.findall(r"\bgen_tx_start\(([^;]*)\)\s*;", ws) == ["&wspr_mode, radio.hz, radio.mode"]
       and "gen_tx_start(" in body(ws, "wspr_tx_poll"), "wspr_tx.c starts only by gen_tx_start(&wspr_mode, ...) in wspr_tx_poll")
    ok(re.findall(r"\bgen_tx_arm\(([^)]*)\)", ws) == ["GEN_TX_WSPR"] and "gen_tx_arm(" in body(ws, "wspr_tx_request"),
       "wspr_tx.c arms WSPR only in wspr_tx_request() (the TX key)")
    ok(not re.search(r"\bradio_tx_ask\(|\bradio_tx_digital\b|\bradio_want_tx\s*=", ws),
       "wspr_tx.c asks, stops and switches the modulator only through gen_tx")
    ok(re.search(r"\.modes\s*=\s*1u << RADIO_USB,", ws) is not None and re.search(r"\.src\s*=\s*TXG_SRC_WSPR,", ws)
       is not None, "wspr_tx.c: WSPR in USB only, with WSPR's limits")
    ok("gen_tx_disarm(GEN_TX_WSPR)" in body(ws, "wspr_tx_poll"), "wspr_tx_poll(): disarmed after each transmission")
    # the repeat (#234): behind its bench switch, from the press alone; ended by a cut or a latch
    ok(re.search(r"w\.every = WSPR_TX_EVERY_BENCHED &&", body(ws, "wspr_tx_request")) is not None
       and len(re.findall(r"w\.every = (?!0;)", ws)) == 1, "wspr_tx.c repeats only by the press, behind WSPR_TX_EVERY_BENCHED")
    ok(re.search(r"w\.every && !w\.bad && tx_guard_latched\(\) == TXG_OK && gen_tx_armed\(GEN_TX_WSPR\)",
                 body(ws, "wspr_tx_poll")) is not None and "GEN_TX_CUT)" not in body(ws, "wspr_tx_poll"),
       "wspr_tx.c: the repeat ends with a cut or a latched safeguard")
    for p, s2 in files.items():
        rel = p.relative_to(root).as_posix()
        if rel not in ("app/wspr_tx.c", "app/wspr_ui.c") and "sim" not in p.parts:
            ok(not re.search(r"\bwspr_tx_request\(", s2), "%s sends WSPR (the WSPR page only)" % rel)
        if rel != "app/wspr_tx.c" and "sim" not in p.parts:
            ok(not re.search(r"\bsbx_wspr_(tx_\w+|set_message|set_offset_hz)\(", s2),
               "%s runs WSPR's transmitter (wspr_tx.c only)" % rel)

    # -- PSK (app/psk_tx.c): on gen_tx's AUDIO carrier only; armed and
    #    started only in psk_tx_send (the TX line's OK), USB or LSB, PSK's
    #    limits; disarmed after each line; only the PSK page sends
    pp = root / "app/psk_tx.c"
    ok(pp.exists(), "app/psk_tx.c is there")
    ps = strip_comments(pp.read_text()) if pp.exists() else ""
    ok(re.findall(r"\bgen_tx_start\(([^;]*)\)\s*;", ps) == ["&psk_mode, hz, radio_mode"]
       and "gen_tx_start(" in body(ps, "psk_tx_send"), "psk_tx.c starts only by gen_tx_start(&psk_mode, ...) in psk_tx_send")
    ok(re.findall(r"\bgen_tx_arm\(([^)]*)\)", ps) == ["GEN_TX_PSK"] and "gen_tx_arm(" in body(ps, "psk_tx_send"),
       "psk_tx.c arms PSK only in psk_tx_send() (the line's OK)")
    ok(not re.search(r"\bradio_tx_ask\(|\bradio_tx_digital\b|\bradio_want_tx\s*=|\bradio_tx_audio_\w+\(", ps),
       "psk_tx.c asks, stops and feeds only through gen_tx")
    ok(re.search(r"\.carrier\s*=\s*GEN_TX_AUDIO,", ps) is not None and re.search(r"\.src\s*=\s*TXG_SRC_PSK,", ps)
       is not None and re.search(r"\.modes\s*=\s*1u << RADIO_USB \| 1u << RADIO_LSB,", ps) is not None,
       "psk_tx.c: AUDIO, PSK's limits, USB or LSB")
    ok(body(ps, "psk_tx_send").find("tx_guard_enabled()") < body(ps, "psk_tx_send").find("gen_tx_arm("),
       "psk_tx_send(): Transmit OFF refused first")
    ok("gen_tx_disarm(GEN_TX_PSK)" in body(ps, "psk_tx_poll"), "psk_tx_poll(): disarmed after each line")
    for p, s2 in files.items():
        rel = p.relative_to(root).as_posix()
        if rel not in ("app/psk_tx.c", "app/psk_ui.c") and "sim" not in p.parts:
            ok(not re.search(r"\bpsk_tx_send\(", s2), "%s sends PSK (the PSK page only)" % rel)
        if rel != "app/psk_tx.c" and "sim" not in p.parts:
            ok(not re.search(r"\bsbx_psk_tx_\w+\(", s2), "%s runs PSK's modulator (psk_tx.c only)" % rel)

    # -- FSK Hell (app/hell_tx.c): on gen_tx's FREQ carrier only; armed and
    #    started only in hell_tx_send (the HELL page's TX line, its OK),
    #    Transmit OFF first, USB or LSB, HF, FSK Hell's limits; disarmed
    #    after each line; the modulator loaded in the voc task's start; only
    #    the HELL page sends
    hp = root / "app/hell_tx.c"
    ok(hp.exists(), "app/hell_tx.c is there")
    hs = strip_comments(hp.read_text()) if hp.exists() else ""
    hsend = body(hs, "hell_tx_send")
    ok(re.findall(r"\bgen_tx_start\(([^;]*)\)\s*;", hs) == ["&hell_mode, hz, radio_mode"]
       and "gen_tx_start(" in hsend, "hell_tx.c starts only by gen_tx_start(&hell_mode, ...) in hell_tx_send")
    ok(re.findall(r"\bgen_tx_arm\(([^)]*)\)", hs) == ["GEN_TX_FSKHELL"] and "gen_tx_arm(" in hsend,
       "hell_tx.c arms FSK Hell only in hell_tx_send() (the line's OK)")
    ok(0 <= hsend.find("tx_guard_enabled()") < hsend.find("TXG_TX_OFF") < hsend.find("gen_tx_arm("),
       "hell_tx_send(): Transmit OFF refused first")
    ok(not re.search(r"\bradio_tx_ask\(|\bradio_tx_digital\b|\bradio_want_tx\s*=|\bradio_tx_audio_\w+\(", hs),
       "hell_tx.c asks, stops and switches the modulator only through gen_tx")
    ok(re.search(r"\.carrier\s*=\s*GEN_TX_FREQ,", hs) is not None and re.search(r"\.src\s*=\s*TXG_SRC_HELL,", hs)
       is not None and re.search(r"\.modes\s*=\s*1u << RADIO_USB \| 1u << RADIO_LSB,", hs) is not None,
       "hell_tx.c: FREQ, FSK Hell's limits, USB or LSB")
    ok(re.search(r"hz >= HELL_TX_HF_TOP\)\s*return TXG_OUT_OF_BAND;", hsend) is not None, "hell_tx_send(): HF only")
    ok("gen_tx_disarm(GEN_TX_FSKHELL)" in body(hs, "hell_tx_poll"), "hell_tx_poll(): disarmed after each line")
    ok(not re.search(r"\bsbx_fmhell_\w+\(", hsend) and "sbx_fmhell_tx_config(" in body(hs, "start"),
       "hell_tx.c: the modulator loaded by the voc task (the mode's start), not the gui task")
    for p, s2 in files.items():
        rel = p.relative_to(root).as_posix()
        if rel not in ("app/hell_tx.c", "app/hell_ui.c") and "sim" not in p.parts:
            ok(not re.search(r"\bhell_tx_send\(", s2), "%s sends FSK Hell (the HELL page only)" % rel)
        if rel != "app/hell_tx.c" and "sim" not in p.parts:
            ok(not re.search(r"\bsbx_fmhell_tx_\w+\(", s2), "%s runs FSK Hell's modulator (hell_tx.c only)" % rel)

    # -- SSTV send (app/sstv_tx.c, branch tx3b): on gen_tx's FREQ carrier,
    #    USB only; armed and started only in sstv_tx_send (the SSTV page's
    #    SEND, pressed twice), Transmit OFF first, TXG_SRC_SSTV's limits;
    #    disarmed after each picture; the encoder started in the voc task;
    #    only the SSTV page sends
    sp = root / "app/sstv_tx.c"
    ok(sp.exists(), "app/sstv_tx.c is there")
    ss = strip_comments(sp.read_text()) if sp.exists() else ""
    ssend = body(ss, "sstv_tx_send")
    ok(re.findall(r"\bgen_tx_start\(([^;]*)\)\s*;", ss) == ["&sstv_mode, hz, radio_mode"]
       and "gen_tx_start(" in ssend, "sstv_tx.c starts only by gen_tx_start(&sstv_mode, ...) in sstv_tx_send")
    ok(re.findall(r"\bgen_tx_arm\(([^)]*)\)", ss) == ["GEN_TX_SSTV"] and "gen_tx_arm(" in ssend,
       "sstv_tx.c arms SSTV only in sstv_tx_send() (SEND)")
    ok(0 <= ssend.find("tx_guard_enabled()") < ssend.find("TXG_TX_OFF") < ssend.find("gen_tx_arm("),
       "sstv_tx_send(): Transmit OFF refused first")
    ok(not re.search(r"\bradio_tx_ask\(|\bradio_tx_digital\b|\bradio_want_tx\s*=|\bradio_tx_audio_\w+\(", ss),
       "sstv_tx.c asks, stops and switches the modulator only through gen_tx")
    ok(re.search(r"\.carrier\s*=\s*GEN_TX_FREQ,", ss) is not None and re.search(r"\.src\s*=\s*TXG_SRC_SSTV,", ss)
       is not None and re.search(r"\.modes\s*=\s*1u << RADIO_USB,", ss) is not None
       and re.search(r"\.ask_s\s*=\s*SSTV_TX_ASK_S,", ss) is not None,
       "sstv_tx.c: FREQ, SSTV's limits, USB only")
    ok("gen_tx_disarm(GEN_TX_SSTV)" in body(ss, "sstv_tx_poll"), "sstv_tx_poll(): disarmed after each picture")
    ok(not re.search(r"\bsbx_sstv_\w+\(", ssend) and "sbx_sstv_tx_start(" in body(ss, "start"),
       "sstv_tx.c: the encoder started by the voc task (the mode's start), not the gui task")
    ok("sstv_rx_unlend()" in body(ss, "stop"), "sstv_tx.c: the picture given back when gen_tx lets go (the mode's stop)")
    # #109 A8: the pages ask the senders' own mode check before taking a
    # line or a picture, and the senders refuse by it: page and sender agree
    ok(re.search(r"if\s*\(!sstv_tx_mode_ok\(radio_mode\)\)\s*return TXG_NO_MODE;", ssend) is not None
       and re.fullmatch(r"\{\s*return mode == RADIO_USB;\s*\}", body(ss, "sstv_tx_mode_ok")) is not None,
       "sstv_tx_send(): refuses by sstv_tx_mode_ok, USB only")
    rt8 = strip_comments((root / "app/rtty_tx.c").read_text())
    ok(re.search(r"mode != RADIO_USB && mode != RADIO_LSB\)\s*return TXG_NO_MODE;", body(rt8, "rtty_tx_send")) is not None
       and re.fullmatch(r"\{\s*return mode == RADIO_USB \|\| mode == RADIO_LSB;\s*\}", body(rt8, "rtty_tx_mode_ok")) is not None,
       "rtty_tx_mode_ok(): the modes rtty_tx_send keys in, USB or LSB (not the radio's RTTY mode)")
    sui = strip_comments((root / "app/sstv_ui.c").read_text())
    son = body(sui, "on_send")
    ok(0 <= son.find("!sstv_tx_mode_ok(rx_now().mode)") < son.find("v.picking = 1"),
       "sstv_ui.c on_send(): USB only said before the mode is picked")
    rui = strip_comments((root / "app/rtty_ui.c").read_text())
    ron = body(rui, "on_tx")
    ok(0 <= ron.find("!rtty_tx_mode_ok(rx_now().mode)") < ron.find("ui_box("),
       "rtty_ui.c on_tx(): USB or LSB said before the line opens")
    ok("why == TXG_NO_MODE ? tr(STR_RTTY_TX_USB_LSB)" in body(rui, "on_line"),
       "rtty_ui.c on_line(): the sender's TXG_NO_MODE said as USB or LSB")
    for p, s2 in files.items():
        rel = p.relative_to(root).as_posix()
        if rel not in ("app/sstv_tx.c", "app/sstv_ui.c") and "sim" not in p.parts:
            ok(not re.search(r"\bsstv_tx_send\(", s2), "%s sends SSTV (the SSTV page's SEND only)" % rel)
        if rel != "app/sstv_tx.c" and "sim" not in p.parts:
            ok(not re.search(r"\bsbx_sstv_tx_\w+\(", s2), "%s runs SSTV's encoder (sstv_tx.c only)" % rel)

    # -- Olivia send (app/olivia_tx.c, branch tx3c): on gen_tx's FREQ
    #    carrier, USB only; armed and started only in olivia_tx_send (the
    #    OLIVIA page's typed line, its OK), Transmit OFF first,
    #    TXG_SRC_OLIVIA's limits; disarmed after each line; the
    #    transmitter loaded and run in the voc task; only the OLIVIA page
    #    sends; Olivia's receiver only in olivia_rx.c (the ft8 task's)
    op = root / "app/olivia_tx.c"
    ok(op.exists(), "app/olivia_tx.c is there")
    os_ = strip_comments(op.read_text()) if op.exists() else ""
    osend = body(os_, "olivia_tx_send")
    ok(re.findall(r"\bgen_tx_start\(([^;]*)\)\s*;", os_) == ["&olivia_mode, hz, radio_mode"]
       and "gen_tx_start(" in osend, "olivia_tx.c starts only by gen_tx_start(&olivia_mode, ...) in olivia_tx_send")
    ok(re.findall(r"\bgen_tx_arm\(([^)]*)\)", os_) == ["GEN_TX_OLIVIA"] and "gen_tx_arm(" in osend,
       "olivia_tx.c arms Olivia only in olivia_tx_send() (the line's OK)")
    ok(0 <= osend.find("tx_guard_enabled()") < osend.find("TXG_TX_OFF") < osend.find("gen_tx_arm("),
       "olivia_tx_send(): Transmit OFF refused first")
    ok(0 <= osend.find("radio_mode != RADIO_USB") < osend.find("gen_tx_arm("),
       "olivia_tx_send(): USB only, refused before arming")
    ok(0 <= osend.find("olivia_tx_fits(") < osend.find("gen_tx_arm("),
       "olivia_tx_send(): the band inside 300..2700 Hz, refused before arming")
    ok(not re.search(r"\bradio_tx_ask\(|\bradio_tx_digital\b|\bradio_want_tx\s*=|\bradio_tx_audio_\w+\(", os_),
       "olivia_tx.c asks, stops and switches the modulator only through gen_tx")
    ok(re.search(r"olivia_mode = \{[^}]*\.carrier\s*=\s*GEN_TX_FREQ,[^}]*\}", os_) is not None
       and re.search(r"olivia_mode = \{[^}]*\.src\s*=\s*TXG_SRC_OLIVIA,[^}]*\}", os_) is not None
       and re.search(r"olivia_mode = \{[^}]*\.kind\s*=\s*GEN_TX_OLIVIA,[^}]*\}", os_) is not None
       and re.search(r"olivia_mode = \{[^}]*\.modes\s*=\s*1u << RADIO_USB,[^}]*\}", os_) is not None
       and re.search(r"olivia_mode = \{[^}]*\.ask_s\s*=\s*OLIVIA_TX_ASK_S,[^}]*\}", os_) is not None
       and re.search(r"olivia_mode = \{[^}]*\.stop\s*=\s*sbx_olivia_tx_stop,[^}]*\}", os_) is not None,
       "olivia_tx.c: FREQ, Olivia's lock and limits, USB only, the transmitter stopped by the mode's stop")
    o_rate = re.search(r"#define OLIVIA_TX_RATE\s+(\d+)", (root / "app/olivia_tx.h").read_text()) \
        if (root / "app/olivia_tx.h").exists() else None
    o_high = re.search(r"#define OLIVIA_TX_HIGH_HZ\s+(\d+)", (root / "app/olivia_tx.h").read_text()) \
        if (root / "app/olivia_tx.h").exists() else None
    ok(o_rate is not None and o_rate.group(1) == "24000" and o_high is not None and int(o_high.group(1)) <= 3900,
       "olivia_tx.h: the library's FREQ output at 24 kHz, the band's top under 3900 Hz")
    ok("gen_tx_disarm(GEN_TX_OLIVIA)" in body(os_, "olivia_tx_poll"), "olivia_tx_poll(): disarmed after each line")
    ok("gen_tx_disarm(GEN_TX_OLIVIA)" in body(os_, "olivia_tx_stop"), "olivia_tx_stop(): STOP and closing disarm")
    ok(not re.search(r"\bsbx_olivia_\w+\(", osend) and "sbx_olivia_tx_start(" in body(os_, "start")
       and "sbx_olivia_tx_config(" in body(os_, "start")
       and re.findall(r"\bsbx_olivia_tx_freq\(", os_) == ["sbx_olivia_tx_freq("]
       and "sbx_olivia_tx_freq(" in body(os_, "freq") and "sbx_olivia_tx_audio" not in os_,
       "olivia_tx.c: the transmitter loaded by the voc task (start), its frequency output only (freq)")
    oui = (root / "app/olivia_ui.c").read_text() if (root / "app/olivia_ui.c").exists() else ""
    ok("olivia_tx_stop()" in body(strip_comments(oui), "olivia_ui_closed")
       and "olivia_tx_stop()" in body(strip_comments(oui), "on_stop"),
       "olivia_ui.c: STOP and closing the page stop a line being sent")
    for p, s2 in files.items():
        rel = p.relative_to(root).as_posix()
        if rel not in ("app/olivia_tx.c", "app/olivia_ui.c") and "sim" not in p.parts:
            ok(not re.search(r"\bolivia_tx_send\(", s2), "%s sends Olivia (the OLIVIA page's line only)" % rel)
        if rel != "app/olivia_tx.c" and "sim" not in p.parts:
            ok(not re.search(r"\bsbx_olivia_tx_\w+\b", s2), "%s runs Olivia's transmitter (olivia_tx.c only)" % rel)
        if rel != "app/olivia_rx.c" and "sim" not in p.parts:
            ok(not re.search(r"\bsbx_olivia_rx_\w+\(", s2), "%s runs Olivia's receiver (olivia_rx.c only)" % rel)

    # -- the APRS beacon (app/aprs_tx.c): on gen_tx's FREQ carrier in FM
    #    only; armed and started only in aprs_tx_beacon (the BEACON key),
    #    Transmit OFF first, TXG_SRC_BEACON's limits; disarmed after each
    #    beacon; the frame queued in the voc task's start; nothing else in
    #    the firmware queues or sends APRS (no messages, no digipeater, no
    #    timer: sbx_aprs_tx_pending, the library's other way to the
    #    modulator, called nowhere); only the APRS page's BEACON key sends
    ap = root / "app/aprs_tx.c"
    ok(ap.exists(), "app/aprs_tx.c is there")
    asx = strip_comments(ap.read_text()) if ap.exists() else ""
    bcn = body(asx, "aprs_tx_beacon")
    # (the timed beacon, Bruce 2026-12-18: aprs_timer.h; its own mode,
    #  lock and source; started only by the TIMER key's minutes typed)
    tsend = body(asx, "timer_send")
    tstart = body(asx, "aprs_tx_timer_start")
    barm = body(asx, "beacon_arm")
    sstart = body(asx, "aprs_tx_smart_start")
    # the one-press beacon (&aprs_mode) is started in aprs_tx_beacon; the
    # timed and the SmartBeacon (#13) share timer_send, which picks
    # &timer_mode or &smart_mode by tm.smart and starts it on gen_tx
    ok(re.findall(r"\bgen_tx_start\(([^;]*)\)\s*;", asx) == ["&aprs_mode, radio.hz, radio.mode",
                                                            "m, radio.hz, radio.mode"]
       and "gen_tx_start(&aprs_mode" in bcn and "gen_tx_start(m," in tsend
       and re.search(r"\bm\s*=\s*tm\.smart\s*\?\s*&smart_mode\s*:\s*&timer_mode\b", tsend) is not None,
       "aprs_tx.c starts only by gen_tx_start(&aprs_mode,...) in aprs_tx_beacon and (m=timed/smart,...) in timer_send")
    # arming: APRS only in aprs_tx_beacon (BEACON), and the one automatic
    # beacon slot (GEN_TX_TBEACON) only in beacon_arm, shared by the TIMER
    # and SMART keys (timed and smart are one slot, one at a time)
    ok(re.findall(r"\bgen_tx_arm\(([^)]*)\)", asx) == ["GEN_TX_APRS", "GEN_TX_TBEACON"]
       and "gen_tx_arm(GEN_TX_APRS)" in bcn and "gen_tx_arm(GEN_TX_TBEACON)" in barm,
       "aprs_tx.c arms APRS only in aprs_tx_beacon() and the automatic beacon slot only in beacon_arm()")
    ok(0 <= barm.find("tx_guard_enabled()") < barm.find("TXG_TX_OFF") < barm.find("gen_tx_arm("),
       "beacon_arm() (TIMER and SMART): Transmit OFF refused first")
    ok("beacon_arm()" in tstart and "beacon_arm()" in sstart,
       "aprs_tx.c: the timed and smart beacons arm through the one guarded beacon_arm()")
    ok(re.search(r"timer_mode = \{[^}]*\.kind\s*=\s*GEN_TX_TBEACON,[^}]*\.src\s*=\s*TXG_SRC_TBEACON,[^}]*"
                 r"\.carrier\s*=\s*GEN_TX_FREQ,[^}]*\.modes\s*=\s*1u << RADIO_FM,", asx) is not None,
       "aprs_tx.c: the timer's mode: its own lock and limits, FREQ, FM only")
    ok(re.search(r"smart_mode = \{[^}]*\.kind\s*=\s*GEN_TX_TBEACON,[^}]*\.src\s*=\s*TXG_SRC_BEACON,[^}]*"
                 r"\.carrier\s*=\s*GEN_TX_FREQ,[^}]*\.modes\s*=\s*1u << RADIO_FM,", asx) is not None,
       "aprs_tx.c: SmartBeacon's mode: the beacon slot (GEN_TX_TBEACON lock), TXG_SRC_BEACON, FREQ, FM only")
    ok(len(re.findall(r"\btimer_send\(\)", asx)) == 2 and len(re.findall(r"\btimer_send\(\)", body(asx, "timer_poll"))) == 2
       and "aprs_timer_start(" in tstart and "aprs_timer_start_smart(" in sstart,
       "aprs_tx.c: a beacon only when the clock says (timer_poll); timed by TIMER, smart by SMART")
    # SmartBeacon's movement decision uses the hard-float library (sbx_sb_*):
    # only in aprs_smart_vfp(), which only aprs_rx.c's aprs_task (VFP) calls
    svfp = body(asx, "aprs_smart_vfp")
    ok(sorted(set(re.findall(r"\b(sbx_sb_\w+)\(", asx))) and
       all(c in svfp for c in re.findall(r"\bsbx_sb_\w+\(", asx)),
       "aprs_tx.c: the SmartBeacon library (sbx_sb_*) is called only in aprs_smart_vfp()")
    ok(not re.search(r"\bsbx_sb_\w+\(", sstart) and not re.search(r"\bsbx_sb_\w+\(", body(asx, "timer_poll")),
       "aprs_tx.c: no SmartBeacon library call in the gui-task start or poll")
    arx = strip_comments((root / "app/aprs_rx.c").read_text(errors="replace"))
    ok("aprs_smart_vfp()" in body(arx, "aprs_task")
       and len(re.findall(r"\baprs_smart_vfp\s*\(", arx)) == len(re.findall(r"\baprs_smart_vfp\s*\(", body(arx, "aprs_task"))),
       "aprs_rx.c: aprs_smart_vfp() called only from aprs_task (the VFP task)")
    ok("aprs_tx_timer_stop()" in body(asx, "aprs_tx_stop"), "aprs_tx_stop() (the page closed): the timer stopped")
    ok(0 <= bcn.find("tx_guard_enabled()") < bcn.find("TXG_TX_OFF") < bcn.find("gen_tx_arm("),
       "aprs_tx_beacon(): Transmit OFF refused first")
    ok(not re.search(r"\bradio_tx_ask\(|\bradio_tx_digital\b|\bradio_want_tx\s*=|\bradio_tx_audio_\w+\(", asx),
       "aprs_tx.c asks, stops and switches the modulator only through gen_tx")
    ok(re.search(r"\.carrier\s*=\s*GEN_TX_FREQ,", asx) is not None and re.search(r"\.src\s*=\s*TXG_SRC_BEACON,", asx)
       is not None and re.search(r"\.modes\s*=\s*1u << RADIO_FM,", asx) is not None,
       "aprs_tx.c: FREQ, the beacon's limits, FM only")
    ok("gen_tx_disarm(GEN_TX_APRS)" in body(asx, "aprs_tx_poll"), "aprs_tx_poll(): disarmed after each one-press beacon")
    ok(not re.search(r"\bsbx_aprs_\w+\(", bcn) and "sbx_aprs_send_position(" in body(asx, "start"),
       "aprs_tx.c: the frame queued by the voc task (the mode's start), not the gui task")
    ok(not re.search(r"\bsbx_aprs_(send_message|tx_pending)\(|\bsbx_digi_\w+\(|\bsbx_ax25_\w+\(", asx),
       "aprs_tx.c sends a position beacon only (no message, digipeater or connected mode)")
    for p, s2 in files.items():
        rel = p.relative_to(root).as_posix()
        if rel not in ("app/aprs_tx.c", "app/aprs_ui.c") and "sim" not in p.parts:
            ok(not re.search(r"\baprs_tx_beacon\(", s2), "%s sends an APRS beacon (the APRS page's BEACON only)" % rel)
        if rel not in ("app/aprs_tx.c", "app/pkt_link.c", "app/aprs_digi.c") and "sim" not in p.parts:
            ok(not re.search(r"\bsbx_aprs_(tx_\w+|send_\w+|set_call|set_path|set_deviation|set_txdelay)\(", s2),
               "%s runs or loads APRS's modulator (aprs_tx.c, pkt_link.c, aprs_digi.c only)" % rel)
        if rel != "app/pkt_link.c" and "sim" not in p.parts:
            ok(not re.search(r"\bsbx_ax25_(set_call|listen|connect|send|tick)\(|\bsbx_axsw_\w+\(|\bsbx_bbs_(enable|poll)\(", s2),
               "%s runs the AX.25 link (pkt_link.c only)" % rel)
        if rel != "app/aprs_digi.c" and "sim" not in p.parts:
            ok(not re.search(r"\bsbx_digi_\w+\(", s2),
               "%s runs the APRS digipeater (app/aprs_digi.c only)" % rel)
    au2 = strip_comments((root / "app/aprs_ui.c").read_text(errors="replace"))
    ok("aprs_tx_beacon()" in body(au2, "on_beacon") and
       all("aprs_tx_beacon(" not in body(au2, f) for f in ("aprs_ui_update", "notices", "draw_status", "aprs_ui_build")),
       "aprs_ui.c: a beacon only on a touch (on_beacon), never by itself")
    ok(re.findall(r"\baprs_tx_timer_start\(", au2) == ["aprs_tx_timer_start("]
       and "aprs_tx_timer_start(" in body(au2, "minutes_typed") and "minutes_typed" in body(au2, "on_timer"),
       "aprs_ui.c: the timer started only by TIMER's minutes typed (a touch), never by itself")
    for p, s2 in files.items():
        rel = p.relative_to(root).as_posix()
        if rel not in ("app/aprs_tx.c", "app/aprs_ui.c", "app/aprs_timer.c", "app/aprs_timer.h", "app/aprs_tx.h") \
                and "sim" not in p.parts:
            ok(not re.search(r"\baprs_tx_timer_start\(|\baprs_timer_start\(", s2),
               "%s starts the timed beacon (the APRS page's TIMER only)" % rel)

    # -- the APRS digipeater (app/aprs_digi.c, #13): a station under
    #    automatic control, so OFF by default, in band and FM only, through
    #    gen_tx's FREQ carrier with TXG_SRC_DIGI's limits; armed only by the
    #    DIGI key (a touch), Transmit OFF refused first; the library work and
    #    keying only in aprs_digi_vfp (aprs_rx's aprs_task, VFP), the
    #    modulator loaded only in the mode's start callback; no keying of its
    #    own; turned off on Transmit OFF or the arming lost
    dp = root / "app/aprs_digi.c"
    ok(dp.exists(), "app/aprs_digi.c is there")
    dsx = strip_comments(dp.read_text()) if dp.exists() else ""
    ok(re.search(r"digi_mode = \{[^}]*\.kind\s*=\s*GEN_TX_DIGI,[^}]*\.src\s*=\s*TXG_SRC_DIGI,[^}]*"
                 r"\.carrier\s*=\s*GEN_TX_FREQ,[^}]*\.modes\s*=\s*1u << RADIO_FM,", dsx) is not None,
       "aprs_digi.c: the digipeater's mode: GEN_TX_DIGI lock, TXG_SRC_DIGI, FREQ, FM only")
    dset = body(dsx, "aprs_digi_set")
    ok(0 <= dset.find("tx_guard_enabled()") < dset.find("TXG_TX_OFF") < dset.find("gen_tx_arm(GEN_TX_DIGI)"),
       "aprs_digi_set(): Transmit OFF refused first, then arms GEN_TX_DIGI")
    ok(re.findall(r"\bgen_tx_start\(([^)]*)\)", dsx) == ["&digi_mode, radio.hz, radio.mode"],
       "aprs_digi.c starts only by gen_tx_start(&digi_mode, radio.hz, radio.mode)")
    ok(not re.search(r"\bradio_tx_ask\(|\bradio_tx_digital\b|\bradio_want_tx\s*=|\bradio_tx_audio_\w+\(", dsx),
       "aprs_digi.c asks, stops and switches the modulator only through gen_tx")
    # the modulator calls only in the mode's start callback (the voc task)
    dstart = body(dsx, "digi_start")
    ok(all(c in dstart for c in re.findall(r"\bsbx_aprs_\w+\(", dsx)) and "sbx_aprs_tx_pending(" in dstart,
       "aprs_digi.c: the modulator (sbx_aprs_*) is loaded only in the start callback")
    # the digipeater library (sbx_digi_*) only in aprs_digi_vfp; its callers
    # are only aprs_rx.c's aprs_task (test_tx_fp.py checks the VFP side)
    dvfp = body(dsx, "aprs_digi_vfp")
    ok(all(c in dvfp for c in re.findall(r"\bsbx_digi_\w+\(", dsx)) and "sbx_digi_set_frequency(" in dvfp,
       "aprs_digi.c: the digipeater library (sbx_digi_*) is called only in aprs_digi_vfp()")
    ok(re.search(r"!tx_guard_enabled\(\)\s*\|\|\s*!gen_tx_armed\(GEN_TX_DIGI\)", dvfp) is not None,
       "aprs_digi_vfp(): off on Transmit OFF or the arming lost (the watchdog, another mode)")
    ok("aprs_digi_vfp()" in body(arx, "aprs_task")
       and len(re.findall(r"\baprs_digi_vfp\s*\(", arx)) == len(re.findall(r"\baprs_digi_vfp\s*\(", body(arx, "aprs_task"))),
       "aprs_rx.c: aprs_digi_vfp() called only from aprs_task (the VFP task)")
    # the DIGI key arms it on a touch (aprs_digi_set), never by itself
    ok("aprs_digi_set(" in au2
       and all("aprs_digi_set(" not in body(au2, f)
               for f in ("aprs_ui_update", "notices", "draw_status", "aprs_ui_build")),
       "aprs_ui.c: the digipeater set only on a touch, never by itself")
    ok("aprs_digi_off()" in body(au2, "aprs_ui_closed"),
       "aprs_ui.c: the digipeater turned off when the page closes")
    for p, s2 in files.items():
        rel = p.relative_to(root).as_posix()
        if rel not in ("app/aprs_digi.c", "app/aprs_ui.c", "app/aprs_rx.c") and "sim" not in p.parts:
            ok(not re.search(r"\baprs_digi_(set|vfp|off)\(", s2),
               "%s drives the APRS digipeater (the APRS page only)" % rel)

    # -- the packet link and BBS (app/pkt_link.c, docs/BBS.md; Bruce
    #    2026-12-18: automatic control under 97.221): on gen_tx's FREQ
    #    carrier in FM, TXG_SRC_BBS's limits; armed only by the BBS page's
    #    AUTO and CONN (a touch), Transmit OFF refused first; started only
    #    in pkt_link_poll after the channel access (pkt_csma_poll) said so;
    #    the modulator loaded only in pkt_link_fast (the aprs task, while
    #    our mode waits) and run only in the voc task's voc_freq; AUTO's
    #    segments from tx_guard (97.221) and its own limits (pkt_auto.c);
    #    no APRS beacon, message or digipeater from it
    pl = root / "app/pkt_link.c"
    ok(pl.exists(), "app/pkt_link.c is there")
    pk = strip_comments(pl.read_text()) if pl.exists() else ""
    ppoll = body(pk, "pkt_link_poll")
    ok(re.findall(r"\bgen_tx_start\(([^;]*)\)\s*;", pk) == ["&pkt_mode, radio.hz, radio.mode"]
       and "gen_tx_start(" in ppoll, "pkt_link.c starts only by gen_tx_start(&pkt_mode, ...) in pkt_link_poll")
    ok(0 <= ppoll.find("pkt_csma_poll(") < ppoll.find("gen_tx_start("),
       "pkt_link_poll(): the channel access before a start")
    ok(sorted(re.findall(r"\bgen_tx_arm\(([^)]*)\)", pk)) == ["GEN_TX_BBS", "GEN_TX_BBS"]
       and "gen_tx_arm(" in body(pk, "pkt_link_auto") and "gen_tx_arm(" in body(pk, "pkt_link_connect"),
       "pkt_link.c arms the BBS only in pkt_link_auto() and pkt_link_connect() (the page's AUTO and CONN)")
    for f in ("pkt_link_auto", "pkt_link_connect"):
        b = body(pk, f)
        ok(0 <= b.find("tx_guard_enabled()") < b.find("TXG_TX_OFF") < b.find("gen_tx_arm("),
           "%s(): Transmit OFF refused first" % f)
    ok(not re.search(r"\bradio_tx_ask\(|\bradio_tx_digital\b|\bradio_want_tx\s*=|\bradio_tx_audio_\w+\(", pk),
       "pkt_link.c asks, stops and switches the modulator only through gen_tx")
    ok(re.search(r"\.carrier\s*=\s*GEN_TX_FREQ,", pk) is not None and re.search(r"\.src\s*=\s*TXG_SRC_BBS,", pk)
       is not None and re.search(r"\.modes\s*=\s*1u << RADIO_FM,", pk) is not None
       and re.search(r"\.kind\s*=\s*GEN_TX_BBS,", pk) is not None,
       "pkt_link.c: FREQ, the BBS's limits and lock, FM only")
    ok([m.start() for m in re.finditer(r"\bsbx_aprs_tx_pending\(", pk)] != []
       and all("sbx_aprs_tx_pending(" not in body(pk, f) for f in ("pkt_link_poll", "voc_freq", "voc_start")),
       "pkt_link.c: frames to the modulator only in pkt_link_fast (the aprs task)")
    ok("sbx_aprs_tx_pending(" in body(pk, "pkt_link_fast") and "P.may_tx" in body(pk, "pkt_link_fast"),
       "pkt_link_fast(): a frame loaded only while frames may go")
    ok(all(re.search(r"\bsbx_aprs_tx_(sample|start)\(", body(pk, f)) is None
           for f in ("pkt_link_poll", "pkt_link_fast", "pkt_link_frame")),
       "pkt_link.c: the modulator run only in the voc task's mode")
    ok(not re.search(r"\bsbx_aprs_(send_\w+|set_call|set_path)\(|\bsbx_digi_\w+\(|\baprs_tx_beacon\(", pk),
       "pkt_link.c sends no APRS beacon, message or digipeated frame")
    ok("pkt_auto_may_answer(" in ppoll and "pkt_auto_check(" in ppoll and "PKT_DEAF_CALL" in ppoll,
       "pkt_link_poll(): AUTO's checks, the link deaf when it may not answer")
    pa = strip_comments((root / "app/pkt_auto.c").read_text()) if (root / "app/pkt_auto.c").exists() else ""
    ok("tx_guard_auto_digital(" in body(pa, "common") and "!tx_on" in body(pa, "common") and "!a->on" in body(pa, "common"),
       "pkt_auto.c: AUTO, Transmit and the 97.221 segments checked for every answer")
    tg = strip_comments((root / "drivers/tx_guard.c").read_text())
    ad = body(tg, "tx_guard_auto_digital")
    ok(0 <= ad.find("50000000u") < ad.find("RADIO_FM") < ad.find("TXG_REGION_US") < ad.find("tx_guard_freq(")
       < ad.find("tx_guard_auto_segs") < ad.find("tx_guard_auto_keepout")
       and re.search(r"region\s*!=\s*TXG_REGION_US\s*\|\|\s*radio_jp", ad) is not None,
       "tx_guard_auto_digital(): below 6 m, FM, the US plan only (not a J radio), the band plan, "
       "the segments, the keep-outs")
    bu = strip_comments((root / "app/bbs_ui.c").read_text(errors="replace"))
    ok("pkt_link_auto(" in body(bu, "on_on") and all("pkt_link_auto(" not in body(bu, f)
       for f in ("bbs_ui_update", "bbs_ui_build", "draw_top", "draw_status")),
       "bbs_ui.c: AUTO only on a touch (on_on), never by itself")
    # AUTO's limits (pkt_cfg.h): set only by the page's typed value and the
    # USB console's "bbs set"; nothing else changes them
    ok("pkt_link_cfg_set(" in body(bu, "limit_typed") and len(re.findall(r"\bpkt_link_cfg_set\(", bu)) == 1
       and "pkt_link_cfg_set(" in body(pk, "pkt_link_cmd") and "remote_local()" in body(pk, "pkt_link_cmd"),
       "AUTO's limits set only by the BBS page's typed value and the USB console's bbs set")
    for p, s2 in files.items():
        rel = p.relative_to(root).as_posix()
        if rel not in ("app/bbs_ui.c", "app/pkt_link.c", "app/pkt_link.h") and "sim" not in p.parts:
            ok(not re.search(r"\bpkt_link_cfg_set\(|\bpkt_auto_config\(", s2) or rel == "app/pkt_auto.c"
               or rel == "app/pkt_auto.h", "%s changes AUTO's limits" % rel)
    # -- transmit phase 3 (docs/TX_STATUS.md): each mode on gen_tx only,
    #    armed and started only by its own key, its own limits and modes,
    #    locked by its bench switch (0); only its page sends
    tx3_mode(root, files, "feld", "FELD", "feld_tx_send", ["&feld_mode, hz, radio_mode"], "feld_tx_send", "feld_tx_poll",
             "AUDIO", "TXG_SRC_FELD", r"1u << RADIO_USB \| 1u << RADIO_LSB", ("app/hell_ui.c",),
             r"sbx_hell_tx_\w+")
    tx3_mode(root, files, "dtmf", "DTMF", "dtmf_tx_send", ["&dtmf_mode, hz, radio_mode"], "dtmf_tx_send",
             "dtmf_tx_poll", "FREQ", "TXG_SRC_DTMF", r"1u << RADIO_FM", ("app/dtmf_ui.c",), "")
    tx3_mode(root, files, "vmem_send", "VMEM", "vmem_send_key", ["&vmem_mode, radio.hz, radio.mode"], "vmem_send_poll",
             "over", "AUDIO", "TXG_SRC_VMEM",
             r"1u << RADIO_USB \| 1u << RADIO_LSB \| 1u << RADIO_AM \| 1u << RADIO_FM", ("app/vmem_ui.c",), "")
    tx3_mode(root, files, "ardop", "ARDOP", ("ardop_tx_arm", "ardop_tx_anyway"), ["&ardop_mode, radio.hz, radio.mode"], "ardop_tx_poll",
             "give_up", "AUDIO", "TXG_SRC_ARDOP", r"1u << RADIO_USB \| 1u << RADIO_LSB", ("app/ardop.c",),
             r"sbx_ardop_(?:tx_\w+|abort)")
    tx3_mode(root, files, "usb", "USBAUDIO", ("usb_tx_key", "usb_tx_cat_allow"), ["&usb_mode, radio.hz, radio.mode"],
             "begin", "usb_tx_poll", "PC", "TXG_SRC_USBAUDIO", r"1u << RADIO_USB \| 1u << RADIO_LSB", ("app/usb_tx_ui.c",), "")
    # PC TX's CAT PTT (Bruce, 2026-12-18): its one start (begin) only from
    # TX (usb_tx_key) and the PC's PTT (usb_tx_cat_ptt); the PTT starts only
    # with Transmit ON and CAT on (armed by the operator's touch in
    # usb_tx_cat_allow, after gen_tx_arm), ends by gen_tx_stop; a CAT
    # transmission ends when the USB link goes; the PTT reaches it only
    # from civ.c
    us = strip_comments((root / "app/usb_tx.c").read_text()) if (root / "app/usb_tx.c").exists() else ""
    ok(re.findall(r"\bbegin\((\d)\)", us) == ["0", "1"] and "begin(0)" in body(us, "usb_tx_key")
       and "begin(1)" in body(us, "usb_tx_cat_ptt"),
       "usb_tx.c: begin() from TX (0) and the PC's PTT (1) only")
    cp = body(us, "usb_tx_cat_ptt")
    ok(0 <= cp.find("tx_guard_enabled()") < cp.find("begin(1)") and 0 <= cp.find("usb_tx_cat_allowed()") < cp.find("begin(1)")
       and "gen_tx_stop()" in cp, "usb_tx_cat_ptt(): Transmit ON and CAT on before it starts; PTT off by gen_tx_stop()")
    ca = body(us, "usb_tx_cat_allow")
    ok(len(re.findall(r"\bcat_allowed\s*=\s*1\b", us)) == 1 and 0 <= ca.find("gen_tx_arm(") < ca.find("cat_allowed = 1"),
       "usb_tx.c: CAT on only in usb_tx_cat_allow(), after gen_tx_arm (the operator's touch)")
    ok("gen_tx_armed(GEN_TX_USBAUDIO)" in body(us, "usb_tx_cat_allowed"),
       "usb_tx_cat_allowed(): only while PC TX is armed (another mode armed: refused)")
    ok(re.search(r"w\.cat && !usb_civ_ready\(\)", body(us, "live")) is not None,
       "usb_tx.c live(): a CAT transmission ends when the USB link goes")
    for p, s2 in files.items():
        r2 = p.relative_to(root).as_posix()
        if "sim" in p.parts:
            continue
        if r2 not in ("app/usb_tx.c", "app/civ.c"):
            ok(not re.search(r"\busb_tx_cat_ptt\(", s2), "%s calls usb_tx_cat_ptt() (civ.c's PTT only)" % r2)
        if r2 not in ("app/usb_tx.c", "drivers/tx_guard.c"):
            ok(not re.search(r"\btx_guard_pctx_session\(", s2), "%s starts or ends PC TX's session limit" % r2)
    # the session (tx_guard's second exception) starts only at CAT ON, after
    # gen_tx_arm (the operator's touch), and every end of CAT ends it
    ok(re.findall(r"\btx_guard_pctx_session\(([^)]*)\)", ca) == ["1"]
       and 0 <= ca.find("gen_tx_arm(") < ca.find("tx_guard_pctx_session(1)") < ca.find("cat_allowed = 1"),
       "usb_tx_cat_allow(): PC TX's session started only there, after gen_tx_arm, before CAT is on")
    ok("tx_guard_pctx_session(0)" in body(us, "usb_tx_stop") and "tx_guard_pctx_session(0)" in body(us, "live")
       and "tx_guard_pctx_in_session()" in body(us, "usb_tx_cat_allowed"),
       "usb_tx.c: STOP, CAT OFF and the USB link going end PC TX's session; CAT only while it runs")
    # the PC carrier: the USB sound chosen only in gen_tx_start, only for
    # GEN_TX_PC, after the ARM's (the same compile switch); given back in
    # finish(); its end only by the mode's live()
    ok(re.findall(r"radio_tx_audio_source\((RADIO_TX_AUDIO_\w+)\)", body(gt, "gen_tx_start")) == ["RADIO_TX_AUDIO_ARM", "RADIO_TX_AUDIO_USB"]
       and "m->carrier == GEN_TX_PC && radio_tx_audio_source(RADIO_TX_AUDIO_USB)" in body(gt, "gen_tx_start"),
       "gen_tx_start(): the PC's USB sound only for GEN_TX_PC")
    ok(not any(re.search(r"\bRADIO_TX_AUDIO_USB\b", s) for p, s in files.items()
               if p.relative_to(root).as_posix() not in ("app/gen_tx.c", "drivers/radio.c", "drivers/radio.h", "drivers/mod_in.c", "app/ui_cmd.c") and "sim" not in p.parts)
       and len(re.findall(r"\bRADIO_TX_AUDIO_USB\b", files[root / "app/ui_cmd.c"])) == 1 and "== RADIO_TX_AUDIO_USB ?" in files[root / "app/ui_cmd.c"],
       "the PC's USB sound chosen by gen_tx.c, and for the PTT by mod_in.c (#205), only (the console names it)")
    ok("m->live()" in body(gt, "gen_tx_poll"), "gen_tx_poll(): the PC carrier ends by its mode's live()")
    # ARDOP in the firmware (app/ardop.h): its session task the only
    # caller of the library and of its transmit; never answering calls;
    # the operator's session (240 frames an hour, tx_guard's one
    # exception) started only by CONNECT, after the operator's touch
    mk = (root / "Makefile").read_text()
    pm = re.sub(r"\\\n", " ", (root / "apps/pages.mk").read_text())
    ok(not re.search(r"^APP_SRC\b.*\bapp/ardop\w*\.c", mk, flags=re.M) and re.search(r"^ARDOP_SRC\s*:=.*\bapp/ardop\.c.*\bapp/ardop_tx\.c.*\bapp/ardop_id\.c", pm, flags=re.M)
       and re.findall(r"^(\w+)_PAGE\s*:=.*\$\(ARDOP_SRC\)", pm, flags=re.M) == ["ARDOP", "WINLINK"],
       "pages.mk: ARDOP's session, frames and ID in ARDOP.BIN and WINLINK.BIN only, together")
    # going back to ShackBox: the session's DISC and its ID (47 CFR 97.119)
    # have their time first; a forced leave: nothing more on the air
    for f in ("apps/ardop/ardop_app.c", "apps/winlink/wl_app.c"):
        ap = files.get(root / f, "")
        ok(re.search(r"\.card_busy\s*=\s*busy,", ap) is not None and re.search(r"\.busy_ms\s*=\s*ARDOP_CLOSE_MS \+ [1-9]\d{3},", ap) is not None
           and "ardop_close()" in body(ap, "busy") and "ardop_busy()" in body(ap, "busy"),
           "%s: EXIT waits for the session's end" % f)
        ok(re.search(r"\.leaving\s*=\s*ardop_abort,", ap) is not None or "ardop_abort()" in body(ap, "leaving"),
           "%s: leaving() stops ARDOP" % f)
    kb = body(strip_comments((root / "apps/kit/app_kit.c").read_text()), "card_poll")
    ok(0 <= kb.find("app_def.card_busy()") < kb.find("app_def.busy_ms ? app_def.busy_ms : KIT_BUSY_MS") < kb.find("app_leaving()"),
       "app_kit.c: the app's own wait before leaving()")
    for p, s in files.items():
        r = p.relative_to(root).as_posix()
        if "sim" in p.parts:
            continue
        if r not in ("app/ardop.c", "app/ardop_tx.c"):
            ok(not re.search(r"\bsbx_ardop_\w+\(", s), "%s calls the ARDOP library (ardop.c's task only)" % r)
            ok(not re.search(r"\bardop_tx_\w+\(", s), "%s calls ardop_tx_* (ardop.c only)" % r)
        if r not in ("app/ardop.c", "app/ardop_ui.c", "apps/winlink/wl_link_ardop.c"):
            ok(not re.search(r"(?<!int )\bardop_connect\b", s) or r == "app/ardop.h", "%s starts an ARDOP session (CONNECT on a page only)" % r)
        # the WINLINK page's modem (apps/winlink/wl_link.h): its connect()
        # called once, in the page's CONNECT key, whatever the modem
        if r not in ("apps/winlink/wl_ui.c", "apps/winlink/wl_link.h"):
            ok(not re.search(r"\bwl_modem\s*\.\s*connect\b", s), "%s starts the WINLINK page's modem (its CONNECT key only)" % r)
        if r.startswith("apps/winlink/") and not r.startswith("apps/winlink/wl_link_"):
            ok(not re.search(r"(?<!wl_)\bardop_\w+\(", s) or r == "apps/winlink/wl_app.c", "%s calls ARDOP past wl_link.h" % r)
        if r not in ("app/ardop.c", "app/ardop_tx.c", "drivers/tx_guard.c"):
            ok(not re.search(r"\btx_guard_ardop_session\(", s), "%s starts or ends the ARDOP session limit" % r)
    wu, wa = files.get(root / "apps/winlink/wl_ui.c", ""), files.get(root / "apps/winlink/wl_link_ardop.c", "")
    ok(len(re.findall(r"\bwl_modem\b(?!\s*\.)", wu)) == 0 and len(re.findall(r"\bwl_modem\.connect\(", wu)) == 1
       and "wl_modem.connect(" in body(wu, "connect") and len(re.findall(r"(?<![\w.])connect\(", wu)) == 2
       and re.search(r"case 4:\s*connect\(\);", body(wu, "on_key")) is not None,
       "wl_ui.c: the modem's connect() only from the CONNECT key")
    ok(len(re.findall(r"\bardop_connect\b", wa)) == 1 and "ardop_connect(" in body(wa, "connect"),
       "wl_link_ardop.c: ardop_connect() only behind wl_modem.connect")
    a = files.get(root / "app/ardop.c", "")
    ok(re.findall(r"\bsbx_ardop_listen\(([^)]*)\)", a) == ["0"], "ardop.c: listen off only, never answering calls")
    ok(re.findall(r"\btx_guard_ardop_session\(([^)]*)\)", body(a, "ardop_connect")) == ["1"]
       and len(re.findall(r"\btx_guard_ardop_session\(\s*1\s*\)", a)) == 1,
       "ardop.c: the 240-an-hour session started only in ardop_connect()")
    c = body(a, "ardop_connect")
    ok(0 <= c.find("tx_guard_enabled()") < c.find("ardop_tx_arm()") < c.find("tx_guard_ardop_session(1)"),
       "ardop_connect(): Transmit OFF first, then the arming (bench lock, touch), then the session")
    tx = files.get(root / "app/ardop_tx.c", "")
    ok(not re.search(r"\btx_guard_ardop_session\(\s*1", tx), "ardop_tx.c only ends the session limit")

    # every page app that transmits (pages.mk TX_PAGE_APPS): Transmit and Max
    # TX Power are the kit's, read before the radio starts, and the drive
    # passes tx_drive_of()'s clamp (checked above) as ShackBox's; no file of
    # an app sets either, keys, or unlocks a bench lock by itself
    kv = {k: v.split() for k, v in re.findall(r"^(\w+)\s*:=\s*(.*)$", pm, flags=re.M)}
    kmk = re.sub(r"\\\n", " ", (root / "Makefile").read_text())
    kitsrc = re.search(r"^KIT_SRC\s*:=\s*(.*)$", kmk, flags=re.M).group(1)
    every = kitsrc + " " + " ".join(re.search(r"^%s\s*:=\s*(.*)$" % v, kmk, flags=re.M).group(1)
                                    for v in re.findall(r"\$\((\w+)\)", kitsrc) if re.search(r"^%s\s*:=" % v, kmk, flags=re.M))
    ok(all(f in every for f in ("app/gen_tx.c", "app/tx_enable.c")) and re.search(r"tx_guard\.c", kmk) is not None,
       "Makefile KIT_SRC: the shared path and the Transmit settings in every app")
    ak = strip_comments((root / "apps/kit/app_kit.c").read_text())
    cr = body(ak, "card_ready")
    ok(0 <= cr.find("tx_enable_load_carried(") < cr.find("dsp_files_load("),
       "app_kit.c: Transmit and Max TX Power read before the radio starts")
    ok(body(ak, "dsp_task").find("dsp_files_wait(") < body(ak, "dsp_task").find("radio_init(") and "dsp_files_wait(" in ak,
       "app_kit.c: the radio waits for the settings")
    ok(len(kv.get("TX_PAGE_APPS", [])) >= 7, "pages.mk: TX_PAGE_APPS read")
    for app in kv.get("TX_PAGE_APPS", []):
        todo, srcs = list(kv.get(app + "_PAGE", [])), []
        while todo:
            w = todo.pop(0)
            if w.startswith("$("):
                todo += kv.get(w[2:-1], [])
            elif w.endswith(".c"):
                srcs.append(w)
        text = {f: strip_comments((root / f).read_text(errors="replace")) for f in srcs if (root / f).exists()}
        ok(any("gen_tx_arm(" in t for t in text.values()), "%s.BIN: a mode on the shared path" % app)
        for f, t in text.items():
            ok(not re.search(r"\b(?:tx_guard_set_max_power|tx_guard_set_enabled|tx_enable_\w+|radio_tx_power_set|radio_tx_ask|gen_tx_unlock)\s*\("
                             r"|\b(?:radio_tx_power|radio_want_tx)\s*=[^=]", t),
               "%s.BIN: %s sets Transmit, its power or a lock, or keys by itself" % (app, f))
    # XARA.BIN (apps/xara, docs/XARA_APP.md): on gen_tx's AUDIO carrier
    #    only, its own source and bench switch (0); armed only by the
    #    operator's CONNECT after Transmit OFF; the 240-an-hour session
    #    started only there, after the arming; the session task the only
    #    caller of the library, never answering calls
    xt = files.get(root / "apps/xara/xara_tx.c", "")
    xa = files.get(root / "apps/xara/xara.c", "")
    ok(xt != "" and xa != "", "apps/xara/xara.c and xara_tx.c are there")
    gh = (root / "app/gen_tx.h").read_text()
    ok(re.search(r"#define GEN_TX_BENCH_XARA\s+1\b", gh) is not None,
       "gen_tx.h: GEN_TX_BENCH_XARA 1 (open: Bruce, 2026-12-25)")
    ok(re.findall(r"\bgen_tx_start\(([^;]*)\)\s*;", xt) == ["&xara_mode, radio.hz, radio.mode"]
       and "gen_tx_start(" in body(xt, "send") and len(re.findall(r"(?<![\w.])send\(\);", xt)) == 2
       and re.search(r"x\.held = 1;\s*if \(!hold\(now_ms\)\)\s*send\(\);", body(xt, "xara_tx_audio")) is not None
       and re.search(r"if \(x\.held && !hold\(now_ms\)\)\s*send\(\);", body(xt, "xara_tx_poll")) is not None,
       "xara_tx.c starts only by gen_tx_start(&xara_mode, ...) in send(), from xara_tx_audio() and xara_tx_poll(), each "
       "after hold()")
    ok(re.findall(r"\bgen_tx_arm\(([^)]*)\)", xt) == ["GEN_TX_XARA"] * 2 and "gen_tx_arm(" in body(xt, "xara_tx_arm")
       and 0 <= body(xt, "xara_tx_anyway").find("!gen_tx_armed(GEN_TX_XARA)") < body(xt, "xara_tx_anyway").find("tx_guard_enabled()")
       < body(xt, "xara_tx_anyway").find("gen_tx_arm("),
       "xara_tx.c arms only in xara_tx_arm(), and again in xara_tx_anyway() (CALL ANYWAY) while armed")
    ok(0 <= body(xt, "xara_tx_arm").find("tx_guard_enabled()") < body(xt, "xara_tx_arm").find("gen_tx_arm("),
       "xara_tx_arm(): Transmit OFF refused first")
    ok(re.search(r"\.carrier\s*=\s*GEN_TX_AUDIO,", xt) is not None
       and re.search(r"\.src\s*=\s*TXG_SRC_XARA,", xt) is not None
       and re.search(r"\.modes\s*=\s*1u << RADIO_USB \| 1u << RADIO_LSB,", xt) is not None
       and re.search(r"\.kind\s*=\s*GEN_TX_XARA,", xt) is not None,
       "xara_tx.c: AUDIO, XARA's limits, USB or LSB, its own kind")
    ok("gen_tx_disarm(GEN_TX_XARA)" in body(xt, "give_up") and "gen_tx_disarm(GEN_TX_XARA)" in body(xt, "xara_tx_end"),
       "xara_tx.c: disarmed when a frame fails and when the session ends")
    for p, s2 in files.items():
        r = p.relative_to(root).as_posix()
        if "sim" in p.parts:
            continue
        ok(not re.search(r"\bradio_tx_ask\(|\bradio_tx_digital\b|\bradio_want_tx\s*=|\bradio_tx_audio_\w+\(|"
                         r"\btx_guard_may_key\(", s2) or not r.startswith("apps/"),
           "%s: an app asks, stops and feeds only through gen_tx" % r)
        if r not in ("apps/xara/xara.c", "apps/xara/xara_tx.c"):
            ok(not re.search(r"\bsbx_xara_\w+\(", s2), "%s calls the XARA library (xara.c's task only)" % r)
            ok(not re.search(r"\bxara_tx_(?:arm|audio|poll|end)\(", s2), "%s drives xara_tx (xara.c only)" % r)
        if r not in ("apps/xara/xara.c", "drivers/tx_guard.c"):
            ok(not re.search(r"\btx_guard_xara_session\(\s*1", s2), "%s starts the XARA session limit" % r)
    ok(re.findall(r"\bsbx_xara_listen\(([^)]*)\)", xa) == ["0", "0"], "xara.c: listen off only, never answering calls")
    c = body(xa, "xara_connect")
    ok(0 <= c.find("tx_guard_enabled()") < c.find("xara_tx_arm()") < c.find("tx_guard_xara_session(1)")
       and len(re.findall(r"\btx_guard_xara_session\(\s*1\s*\)", xa)) == 1,
       "xara_connect(): Transmit OFF first, then the arming (bench lock, touch), then the session")
    ok(not re.search(r"\btx_guard_xara_session\(\s*1", xt), "xara_tx.c only ends the session limit")

    # FREEDV.BIN (apps/freedv, docs/FREEDV.md): no transmit path of its
    #    own. A transmission in FreeDV is the operator's PTT, asked of
    #    tx_guard by radio.c (the same object as APP.BIN's): Transmit OFF,
    #    Max TX Power and FreeDV's bench lock hold there. The app's modem
    #    task gives modem audio and holds the transmitter only with the
    #    microphone's samples, which the SHARC sends only while it
    #    transmits, and only in FreeDV; EXIT stops it
    fr = files.get(root / "apps/freedv/fdv_run.c", "")
    fa = files.get(root / "apps/freedv/fdv_app.c", "")
    ok(fr != "" and fa != "", "apps/freedv/fdv_run.c and fdv_app.c are there")
    # the radio's EXIT key leaves like the one on the screen, a message being
    # sent stopped: these two apps have a key handler of their own
    ja = files.get(root / "apps/js8/js8_app.c", "")
    ok(re.search(r"static int on_input\([^)]*\)\s*\{\s*if \(e->type == INPUT_KEY && e->id == KEY_EXIT\) \{"
                 r"\s*if \(e->value\)\s*on_exit\(\);\s*return 1;", ja) is not None,
       "js8_app.c: the EXIT key does what EXIT on the screen does")
    ok(re.search(r"static void on_exit\(void\)\s*\{\s*js8_tx_stop\(\);\s*app_kit_exit\(\);", ja) is not None,
       "js8_app.c: EXIT stops the message being sent, then leaves")
    ok(re.search(r"static int input\([^)]*\)\s*\{\s*if \(e->type == INPUT_KEY && e->id == KEY_EXIT\) \{"
                 r"\s*if \(e->value\)\s*leave_app\(\);\s*return 1;", fa) is not None
       and "fdv_run_stop();" in body(fa, "leave_app") and "app_kit_exit();" in body(fa, "leave_app"),
       "fdv_app.c: the EXIT key does what EXIT on the screen does")
    # the LOG card every card app shares never lies over STOP: refused while
    # the radio transmits, whatever the app says, and shut when it starts
    # (its behaviour: sim/qso_card.c, tools/test_label_fit.py)
    kq = files.get(root / "apps/kit/kit_qso.c", "")
    ok(re.fullmatch(r"\{?\s*return radio_tx\.on \|\| \(busy_fn && busy_fn\(\)\);\s*\}?", body(kq, "sending").strip()) is not None,
       "kit_qso.c sending(): the radio's own radio_tx.on, and the app's word")
    ok(re.match(r"\{?\s*if \(sending\(\)\)\s*\{[^}]*return;\s*\}", body(kq, "kit_qso_log").strip()) is not None,
       "kit_qso_log(): refuses while sending() before it does anything")
    ok(0 <= body(kq, "on_save").find("if (sending())") < body(kq, "on_save").find("kit_out_qso("),
       "kit_qso.c on_save(): sending() asked before a contact is kept")
    ok(0 <= body(kq, "on_call").find("if (sending())") < body(kq, "on_call").find("open_card("),
       "kit_qso.c on_call(): sending() asked before the card opens")
    ok("ui_popup_close_id(d.popup)" in body(kq, "log_watch") and "sending()" in body(kq, "log_watch")
       and "lv_timer_create(log_watch" in body(kq, "watch")
       and re.search(r"ui_popup_open\([^;]*;\s*watch\(\);", body(kq, "open_card")) is not None
       and re.search(r"ui_entry_open\([^;]*;\s*ui_entry_web_enter_ok\(\);\s*watch\(\);", body(kq, "kit_qso_log")) is not None,
       "kit_qso.c: the card and the call entry are both watched, and shut by their own number")
    # .. and each app that sends says so from the moment it asks
    for f, fn in (("psk", "psk_tx_on_air"), ("rtty", "rtty_tx_on_air"), ("olivia", "olivia_tx_on_air"),
                  ("hell", "on_air"), ("sstv", "sstv_tx_on_air"), ("js8", "js8_tx_busy")):
        ok("kit_qso_set_busy(%s);" % fn in body(files.get(root / ("app/%s_ui.c" % f), ""), f + "_ui_build"),
           "%s_ui.c: the LOG card knows of a transmission asked for (%s)" % (f, fn))
    # -- JT9 (JT9.BIN, apps/weak/jt9_tx.c): on gen_tx only, LOCKED as it
    #    ships: the one bench switch that is 0 (docs/TX_STATUS.md)
    w9 = files.get(root / "apps/weak/weak_app.c", "")
    t9 = files.get(root / "apps/weak/jt9_tx.c", "")
    m9 = files.get(root / "apps/weak/jt9_msg.c", "")
    ok(w9 != "" and t9 != "" and m9 != "", "apps/weak/weak_app.c, jt9_tx.c and jt9_msg.c are there")
    ok(re.findall(r"#define (GEN_TX_BENCH_\w+)\s+0\b", gh) == ["GEN_TX_BENCH_JT9"],
       "gen_tx.h: GEN_TX_BENCH_JT9 0, locked until its bench check, and no other")
    ok(not re.search(r"\bGEN_TX_BENCH_JT9\b", w9 + t9 + (root / "Makefile").read_text().replace(
        "locked by GEN_TX_BENCH_JT9 0", "")), "nothing but gen_tx.h sets or reads JT9's bench switch")
    ok(re.findall(r"\bgen_tx_start\(([^;]*)\)\s*;", t9) == ["&jt9_mode, t.hz, t.mode"]
       and "gen_tx_start(" in body(t9, "jt9_tx_poll"), "jt9_tx.c starts only by gen_tx_start(&jt9_mode, ...) in jt9_tx_poll")
    s9 = body(t9, "jt9_tx_send")
    at9 = [s9.find(x) for x in ("tx_guard_enabled()", "gen_tx_locked(GEN_TX_JT9)", "KIT_USB", "JT9_TX_NOT_630M",
                                "gen_tx_check(&jt9_mode", "gen_tx_arm(GEN_TX_JT9)", "memcpy(t.text")]
    ok(0 <= at9[0] and at9 == sorted(at9) and len(re.findall(r"\bgen_tx_arm\(", t9)) == 1,
       "jt9_tx_send(): Transmit OFF, the lock, USB, 630 m, gen_tx_check, then armed, in this one place: %s" % at9)
    for f9, mode9 in (("carrier", "GEN_TX_FREQ"), ("src", "TXG_SRC_JT9"), ("kind", "GEN_TX_JT9"), ("modes", "1u << KIT_USB")):
        ok(re.search(r"\.%s\s*=\s*%s," % (f9, re.escape(mode9)), t9) is not None, "jt9_tx.c: .%s = %s" % (f9, mode9))
    ok(not re.search(r"\bradio_\w+|\btx_guard_(?!enabled\b|refusals\b)\w+\s*\(|\bgen_tx_unlock\b", t9 + m9),
       "jt9_tx.c, jt9_msg.c ask, stop and key only through gen_tx")
    p9 = body(t9, "jt9_tx_poll")
    at9 = [p9.find(x) for x in ("kit_guard_mic()", "!gen_tx_armed(GEN_TX_JT9)", "hz != t.hz", "utc_now()",
                                "t.checked != t.ask", "!t.fits", "when(utc)", "gen_tx_start(")]
    ok(0 <= at9[0] and at9 == sorted(at9),
       "jt9_tx_poll(): the PTT, the arming, the dial, the time, the message made once, its minute, then the start: %s" % at9)
    ok("gen_tx_disarm(GEN_TX_JT9);" in body(t9, "end") and "end(" in body(t9, "over")
       and "gen_tx_disarm(GEN_TX_JT9);" in body(t9, "jt9_tx_stop"), "jt9_tx.c: disarmed after each, and by a stop")
    ok(re.findall(r"\bjt9_tx_send\(", w9) == ["jt9_tx_send("] and "jt9_tx_send(" in body(w9, "press_tx")
       and re.findall(r"\bpress_tx\(\);", w9) == ["press_tx();"]
       and re.search(r"case K_TX:\s*press_tx\(\);", body(w9, "jt9_key")) is not None,
       "weak_app.c: one place sends, the TX key")
    ok(re.search(r"case K_STOP:\s*jt9_tx_stop\(\);", body(w9, "jt9_key")) is not None
       and re.search(r"static void leave\(void\)\s*\{\s*jt9_tx_stop\(\);\s*app_kit_exit\(\);", w9) is not None
       and re.search(r"case K_EXIT:\s*leave\(\);", body(w9, "jt9_key")) is not None
       and "jt9_tx_stop();" in body(w9, "leaving"), "weak_app.c: STOP, EXIT and leaving stop a message")
    ok(re.search(r"static int on_input\([^)]*\)\s*\{\s*if \(e->type == INPUT_KEY && e->id == KEY_EXIT\) \{"
                 r"\s*if \(e->value\)\s*leave\(\);\s*return 1;", w9) is not None,
       "weak_app.c: the EXIT key does what EXIT on the screen does")
    ok("kit_qso_set_busy(jt9_tx_busy);" in body(w9, "gui_build"), "weak_app.c: the LOG card knows of a transmission asked for")
    ok("locked (bench check first): receive only" in (root / "apps/weak/weak_app.c").read_text()
       and "jt9_tx_locked()" in body(w9, "draw_tx"), "weak_app.c: the page says JT9's transmit is locked")
    ok(not re.search(r"\b(radio_\w+|tx_guard_\w+|gen_tx_(?!cmd\b)\w+|tx_enable\w*)\s*\(", w9),
       "weak_app.c sends by jt9_tx.c alone")
    ok(body(w9, "weak_task").count("jt9_tx_check();") == 1 and
       not any(re.search(r"\bjt9_tx_(check|send|poll)\(", s2) for p, s2 in files.items()
               if p.name not in ("weak_app.c", "jt9_tx.c", "jt9_tx.h", "jt9_fit.c") and "tests" not in p.parts),
       "jt9_tx_check() is called by weak_task (VFP) alone, and nobody else sends JT9")
    # a JS8 message that cannot be sent is found out off the air
    jt = files.get(root / "app/js8_tx.c", "")
    jp = body(jt, "js8_tx_poll")
    ok(0 <= jp.find("t.checked != t.ask") < jp.find("!t.fits") < jp.find("gen_tx_start("),
       "js8_tx_poll(): no frame asked for before js8_tx_check has made the message")
    ok(body(ja, "js8_task").count("js8_tx_check();") == 1 and
       not any(re.search(r"\bjs8_tx_check\(\);", s2) for p, s2 in files.items() if p.name != "js8_app.c"
               and "tests" not in p.parts),
       "js8_tx_check() is called by js8_task (VFP) alone")
    for p, s2 in files.items():
        r = p.relative_to(root).as_posix()
        if not r.startswith("apps/freedv/"):
            continue
        ok(not re.search(r"\b(radio_tx_ask|tx_guard_may_key|tx_guard_keyed|tx_guard_set_\w+|tx_guard_clear|"
                         r"tx_guard_test_fpga\w*|tx_guard_ptt\w*|tx_enable_\w+|gen_tx_start|gen_tx_arm|gen_tx_unlock|"
                         r"radio_tx_digital|radio_tx_audio_\w+|rf_dac|rf_frame|tx_on|dsp_word|cmd|pin_set|"
                         r"radio_tx_power_set|radio_restart)\s*\(", s2)
           and not re.search(r"\b(radio_want_tx|radio_tx_power|radio_tx_end)\s*=[^=]", s2),
           "%s keys, unlocks or sets no transmit state (the operator's PTT through tx_guard only)" % r)
        if r != "apps/freedv/fdv_run.c":
            ok(not re.search(r"\bplay_tx_put\(|\bradio_tx_hold\b", s2),
               "%s feeds or holds the transmitter (fdv_run.c's run() only)" % r)
    rn = body(fr, "run")
    mic = rn[rn.find("if (ring_mic.wr != ring_mic.rd)"):rn.find("} else if (st.transmitting")]
    ok(len(re.findall(r"\bplay_tx_put\(", fr)) == 1 and "play_tx_put(" in mic,
       "fdv_run.c: modem audio to the SHARC only in run(), with the microphone's samples")
    ok(re.findall(r"radio_tx_hold\s*=\s*1\b", fr) == ["radio_tx_hold = 1"] and "radio_tx_hold = 1" in mic
       and "m->tx_start()" in mic,
       "fdv_run.c: the transmitter held (and the modem's transmitter started) only with the microphone's samples")
    ok(re.search(r"if\s*\(\s*stopped\s*\|\|\s*radio\.mode\s*!=\s*RADIO_FDV\s*\)\s*\{[^}]*radio_tx_hold\s*=\s*0;"
                 r"[^}]*\}\s*drop\(\);\s*return;", rn) is not None and rn.find("stopped ||") < rn.find("ring_mic.wr"),
       "fdv_run.c run(): outside FreeDV or after EXIT, the samples dropped and nothing held, before anything is sent")
    st_ = body(fr, "fdv_run_stop")
    ok("stopped = 1" in st_ and "radio_tx_hold = 0" in st_ and "fdv_run_stop()" in body(fa, "leaving")
       and "fdv_run_stop()" in fa[fa.find("K_EXIT) {"):],
       "FREEDV.BIN: EXIT and leaving() stop the modem task, nothing held")
    ok(re.findall(r"\bradio_fdv_here\s*=\s*([^;]*);", fa) == ["1"] and "radio_fdv_here = 1" in body(fa, "start"),
       "fdv_app.c: FreeDV made choosable only at the app's start")
    ok(re.search(r'\{\s*"gen_tx",[^}]*\bgen_tx_cmd\s*\}', fa) is not None,
       "fdv_app.c: the bench unlock is gen_tx.c's own console command (USB only, not saved)")
    xa = files.get(root / "apps/xara/xara_app.c", "")
    ok(re.search(r'\{\s*"gen_tx",[^}]*\bgen_tx_cmd\s*\}', xa) is not None,
       "xara_app.c: the bench unlock is gen_tx.c's own console command (USB only, not saved; #109 A1)")
    mk = (root / "Makefile").read_text()
    fsrc = re.search(r"^FREEDV_SRC\s*:=((?:.*\\\n)*.*)$", mk, flags=re.M)
    ok(fsrc is not None and "$(KIT_SRC)" in fsrc.group(1)
       and not re.search(r"tx_guard|gen_tx|radio\.c|tx_enable", fsrc.group(1)),
       "Makefile: FREEDV.BIN takes tx_guard, gen_tx, radio.c and tx_enable from the kit, as every app")
    ok(re.search(r"#define GEN_TX_BENCH_FDV\s+1\b", (root / "app/gen_tx.h").read_text()) is not None,
       "gen_tx.h: GEN_TX_BENCH_FDV 1 (open: Bruce, 2026-12-25)")

    # -- the web keyboard (app/web_kbd*, Bruce 2026-12-19): typing on a
    # phone or laptop never keys the radio by itself. Its files name no
    # transmit entry point, no transmit switch, power cap or setting, and
    # log nothing (what is typed may be a password). A web Enter reaches a
    # field only when web_kbd.c finds WK_ENTER_OK; web_kbd_lv.c sends
    # LV_EVENT_READY only for WK_ENTER, and sets WK_ENTER_OK only from the
    # keyboard's own mark (web_kbd_enter_ok) or the entry popup's
    # (ui_entry_web_enter_ok). The transmit lines (PSK, RTTY, Olivia,
    # Hell), the BBS's send and connect, the APRS beacon timer, Emergency,
    # Field Day and DR are never marked; every keyboard or popup that is
    # marked has an Enter handler that names no transmit word.
    def tx_word(n):
        words = n.lower().split("_")
        return any(w in ("tx", "ptt") or w.startswith("ptt") or (w.startswith("tx") and w != "txt") for w in words)

    def names_tx(b):
        return sorted(set(n for n in re.findall(r"\b[A-Za-z_]\w*\b", b) if tx_word(n) or n.endswith("_send")))

    wk = {}
    for name in ("app/web_kbd.c", "app/web_kbd.h", "app/web_kbd_lv.c", "app/web_kbd_lv.h"):
        p = root / name
        ok(p.exists(), "%s is there" % name)
        if not p.exists():
            continue
        s2 = strip_comments(p.read_text(errors="replace"))
        wk[name] = s2
        s2 = re.sub(r'"(?:[^"\\\n]|\\.)*"', '""', s2)       # not the texts it shows
        idents = set(re.findall(r"\b[A-Za-z_]\w*\b", s2))
        bad = sorted(n for n in idents
                     if tx_word(n) or re.search(r"tx_guard|tx_enable|radio_want|_send$|^settings_|max_pct", n))
        ok(not bad, "%s (web keyboard) names transmit, a send or the settings: %s" % (name, ", ".join(bad)))
        ok(not re.search(r"\b(LOGE|LOGW|LOGI|LOGD|log_write|say|printf)\s*\(", s2),
           "%s logs (what is typed may be secret)" % name)
    run = body(wk.get("app/web_kbd.c", ""), "web_kbd_run")
    ok(0 <= run.find("k == WK_ENTER && !(f->flags & WK_ENTER_OK)") < run.find("f->key(") and run.count("f->key(") == 1,
       "web_kbd_run(): Enter held back unless WK_ENTER_OK, before the one call of the field's key")
    lv = wk.get("app/web_kbd_lv.c", "")
    ok(len(re.findall(r"LV_EVENT_READY", lv)) == 2 and re.search(r"case WK_ENTER:[^;]*LV_EVENT_READY", lv) is not None,
       "web_kbd_lv.c: LV_EVENT_READY only for WK_ENTER (to the keyboard, then its text area)")
    ok(len(re.findall(r"\bWK_ENTER_OK\b", lv)) == 2
       and "ui_entry_web_enter_is_ok() ? WK_ENTER_OK" in lv
       and "lv_obj_has_flag(kb, WEB_KBD_ENTER_OK_FLAG) ? WK_ENTER_OK" in lv,
       "web_kbd_lv.c: WK_ENTER_OK only from the keyboard's mark or the popup's")
    ent = strip_comments((root / "ui/entry.c").read_text(errors="replace")) if (root / "ui/entry.c").exists() else ""
    wkey = body(ent, "ui_entry_web_key")
    ok(0 <= wkey.find("k == '\\n' && !web_enter_ok") < wkey.find("press(k)"),
       "entry.c ui_entry_web_key(): ENT refused unless the opener marked it")
    ok("is_open = web_enter_ok = 0;" in body(ent, "closed") and "web_enter_ok = 0;" in body(ent, "ui_entry_open"),
       "entry.c: the popup's mark cleared at every open and close")
    for name in ("app/psk_ui.c", "app/rtty_ui.c", "app/olivia_ui.c", "app/hell_ui.c", "app/aprs_ui.c",
                 "app/emg_ui.c", "app/fd_ui.c", "app/dr_ui.c"):
        s2 = files.get(root / name, "")
        ok(s2 != "", "%s is there" % name)
        ok(not re.search(r"\b(web_kbd_enter_ok|ui_entry_web_enter_ok)\s*\(", s2),
           "%s marks its Enter for the web keyboard (it transmits or starts something)" % name)
    marked = 0
    for p2, s2 in files.items():
        r = p2.relative_to(root).as_posix()
        if "sim" in p2.parts or "tests" in p2.parts:
            continue
        for m in re.finditer(r"\bweb_kbd_enter_ok\(\s*(\w+)\s*\)\s*;", s2):
            h = re.search(r"lv_obj_add_event_cb\(\s*%s\s*,\s*(\w+)\s*,\s*LV_EVENT_READY" % m.group(1), s2[m.end():])
            ok(h is not None, "%s: a marked keyboard with no READY handler after the mark" % r)
            if h:
                b = body(s2, h.group(1))
                ok(b != "" and not names_tx(b), "%s: %s (a web-marked keyboard's OK) names transmit: %s"
                   % (r, h.group(1), ", ".join(names_tx(b))))
                marked += 1
        for m in re.finditer(r"\bui_entry_open\(", s2):
            depth, k = 1, m.end()
            while depth and k < len(s2):
                depth += {"(": 1, ")": -1}.get(s2[k], 0)
                k += 1
            if not re.match(r"\s*;\s*ui_entry_web_enter_ok\(\);", s2[k:]):
                continue
            cb = re.search(r"(\w+)\s*\)$", s2[m.start():k]).group(1)
            b = body(s2, cb)
            bad = names_tx(b)
            if (r, cb) == ("app/dvmode_ui.c", "tx_done"):
                # DV MODE's transmit SETTINGS (dv_tx_cmd.h's struct, saved
                # with settings_set): stored, nothing keyed
                bad = [n for n in bad if not re.match(r"dv_tx_(cfg|field_mode|field_text|load|locked|parse|set|"
                                                      r"set_text|store)$|(show_tx|tx_editing|tx_mode|tx_name)$", n)]
            ok(b != "" and not bad, "%s: %s (a web-marked popup's ENT) names transmit: %s" % (r, cb, ", ".join(bad)))
            marked += 1
        if r != "ui/entry.c":
            for m in re.finditer(r"\bui_entry_web_enter_ok\(\);", s2):
                ok(re.search(r"ui_entry_open\([^;]*\)\s*;\s*$", s2[:m.start()]) is not None,
                   "%s: ui_entry_web_enter_ok() not right after ui_entry_open()" % r)
    ok(marked >= 1, "the web keyboard: no field marked (the check found none)")
    bb = files.get(root / "app/bbs_ui.c", "")
    for cb in ("connect_typed", "line_typed"):
        ok(re.search(r"ui_entry_open\([^;]*\b%s\)\s*;\s*ui_entry_web_enter_ok" % cb, bb) is None,
           "bbs_ui.c: %s (it transmits) marked for the web keyboard" % cb)

    duplex_paths(root, files, radio)

    print("test_tx_paths: %d checks, %d failed" % (checks, failed))
    return 1 if failed else 0


# Every place that starts a transmission, and what listens before it (#308:
# ARDOP called over a station talking). A new one is refused here until it
# is put in one of the three: "ask" the radio starts it by itself, and the
# pattern (in the function named, before the start) is its look at the
# channel; "hand" a key, a paddle or a send of the operator's own: never
# blocked by it; "slot" the operator's own QSO or beacon in the time slots
# the mode gives everybody (FT8, JS8, WSPR: many share the frequency).
STARTS = {
    ("app/ardop_tx.c", "ardop_tx_poll"): ("ask", r"if \(hold\(now_ms\)\)\s*return;"),
    ("apps/xara/xara_tx.c", "send"): ("ask", None),     # its callers, each after hold(): above
    ("app/hotspot.c", "ask"): ("ask", None),            # hs_air_begin()'s: chan_asked()
    ("app/dv_send.c", "ask"): ("ask", None),            # the reply's: chan_asked(); memory and picture: the operator's
    ("app/aprs_digi.c", "aprs_digi_vfp"): ("ask", r"!radio\.channel_busy &&"),
    ("app/aprs_tx.c", "timer_send"): ("ask", r"radio\.channel_busy\)\s*return"),
    ("app/pkt_link.c", "pkt_link_poll"): ("ask", r"busy = pkt_dcd\(radio\.channel_busy,"),
    ("app/ft8_tx.c", "ft8_tx_poll"): ("slot", None),
    ("app/js8_tx.c", "js8_tx_poll"): ("slot", None),
    ("app/wspr_tx.c", "wspr_tx_poll"): ("slot", None),
    ("apps/weak/jt9_tx.c", "jt9_tx_poll"): ("slot", None),
    ("app/aprs_tx.c", "aprs_tx_beacon"): ("hand", None),
    ("app/feld_tx.c", "feld_tx_send"): ("hand", None),
    ("app/sstv_tx.c", "sstv_tx_send"): ("hand", None),
    ("app/dtmf_tx.c", "dtmf_tx_send"): ("hand", None),
    ("app/vmem_send.c", "vmem_send_poll"): ("hand", None),
    ("app/hell_tx.c", "hell_tx_send"): ("hand", None),
    ("app/usb_tx.c", "begin"): ("hand", None),
    ("app/rtty_tx.c", "rtty_tx_send"): ("hand", None),
    ("app/olivia_tx.c", "olivia_tx_send"): ("hand", None),
    ("app/psk_tx.c", "psk_tx_send"): ("hand", None),
    ("app/tuner_run.c", "tuner_run_poll"): ("hand", None),
    ("app/web_ptt.c", "web_ptt_poll"): ("hand", None),
    ("app/sweep_tx.c", "sweep_poll"): ("hand", None),
    ("drivers/cw_key.c", "cw_key_send"): ("hand", None),
    ("drivers/cw_key.c", "cw_key_send_id"): ("hand", None),
    ("remote/dsp_cmd.c", "cmd_tx"): ("hand", None),
}


def functions(s):
    """(name, its text) of each function of @s, comments stripped"""
    for m in re.finditer(r"^[A-Za-z_][\w \t*]*?\b(\w+)\([^;{}]*\)\s*\{", s, flags=re.M):
        depth, i = 1, m.end()
        while i < len(s) and depth:
            depth += {"{": 1, "}": -1}.get(s[i], 0)
            i += 1
        yield m.group(1), s[m.end():i]


def chan_asked(root, files):
    """the radio's own transmissions ask whether the frequency is clear"""
    start = r"\bgen_tx_start\(|\bradio_tx_ask(?:_at)?\(\s*(?!0\s*,)"
    found = {}
    for p, s in files.items():
        r = p.relative_to(root).as_posix()
        if "sim" in p.parts or not r.endswith(".c") or r in ("app/gen_tx.c", "drivers/radio.c"):
            continue
        n = 0
        for name, text in functions(s):
            for m in re.finditer(start, text):
                n += 1
                found.setdefault((r, name), []).append(text[:m.start()])
        ok(n == len(re.findall(start, s)), "%s: a start of a transmission outside every function read here" % r)
    ok(set(found) == set(STARTS), "every start of a transmission is known as the radio's own or the operator's (#308): "
       "new %s, gone %s" % (sorted(set(found) - set(STARTS)), sorted(set(STARTS) - set(found))))
    for (r, name), (who, pat) in STARTS.items():
        for before in found.get((r, name), []):
            ok(who != "ask" or pat is None or re.search(pat, before) is not None,
               "%s %s(): the frequency listened to before it starts (#308)" % (r, name))
    f = lambda r: files.get(root / r, "")
    # ARDOP: the library is not even asked for a call before hold(); in a
    # session, and with CALL ANYWAY, hold() lets go; nothing else does
    at = f("app/ardop_tx.c")
    h, pl = body(at, "hold"), body(at, "ardop_tx_poll")
    ok(0 <= pl.find("chan_clear_step(&a.ear") < pl.find("if (hold(now_ms))") < pl.find("next_frame(now_ms)") < pl.find("gen_tx_start(")
       and len(re.findall(r"\bnext_frame\(now_ms\)", pl)) == 1 and len(re.findall(r"\bclosing_id\(\)", pl)) == 1,
       "ardop_tx_poll(): listened to, then hold(), then the library and the closing ID")
    ok(len(re.findall(r"return 0;", h)) == 3 and re.search(r"if \(a\.linked\)\s*return 0;", h) is not None
       and re.search(r"case CHAN_W_GO:\s*return 0;", h) is not None
       and re.search(r"if \(!a\.close_req \|\| a\.wait\.anyway \|\| chan_listen_state\(&a\.ear, now_ms, CHAN_AGAIN_MS\) == CHAN_L_FREE\)\s*return 0;", h) is not None
       and len(re.findall(r"\ba\.linked = 1;", at)) == 1 and re.search(r"if \(s > SBX_ARDOP_ST_CONREQ\)\s*a\.linked = 1;", h) is not None,
       "ardop_tx.c hold(): a call goes only on a clear frequency, CALL ANYWAY, or once the far station has answered")
    xh = body(f("apps/xara/xara_tx.c"), "hold")
    ok(len(re.findall(r"return 0;", xh)) == 2 and re.search(r"if \(x\.linked\)\s*return 0;", xh) is not None
       and re.search(r"case CHAN_W_GO:\s*return 0;", xh) is not None
       and re.search(r"if \(sbx_xara_state\(\) == SBX_XARA_ST_CONNECTED\)\s*x\.linked = 1;", xh) is not None,
       "xara_tx.c hold(): the same")
    # CALL ANYWAY: the operator's touch, in the session CONNECT armed, from
    # the pages' keys alone
    for r, fn, kind in (("app/ardop_tx.c", "ardop_tx_anyway", "ARDOP"), ("apps/xara/xara_tx.c", "xara_tx_anyway", "XARA")):
        b = body(f(r), fn)
        ok(0 <= b.find("!gen_tx_armed(GEN_TX_%s)" % kind) < b.find("return TXG_LOCKED;") < b.find("gen_tx_arm(GEN_TX_%s)" % kind)
           < b.find("if (why == TXG_OK)") < b.find("anyway_req = 1;") and len(re.findall(r"anyway_req = 1;", f(r))) == 1
           and len(re.findall(r"\bchan_wait_anyway\(", f(r))) == 1,
           "%s(): only while armed, and only by a touch" % fn)
    for p, s in files.items():
        r = p.relative_to(root).as_posix()
        if "sim" in p.parts:
            continue
        for fn, may in ((r"ardop_call_anyway", ("app/ardop.c", "app/ardop.h", "app/ardop_ui.c", "apps/winlink/wl_link_ardop.c")),
                        (r"xara_call_anyway", ("apps/xara/xara.c", "apps/xara/xara.h", "apps/xara/xara_app.c")),
                        (r"wl_modem\s*\.\s*anyway", ("apps/winlink/wl_ui.c",)),
                        (r"chan_wait_anyway", ("app/ardop_tx.c", "apps/xara/xara_tx.c", "drivers/chan_listen.c", "drivers/chan_listen.h"))):
            ok(r in may or not re.search(r"\b%s\b" % fn, s), "%s calls over a station by itself (%s: a page's key only)" % (r, fn))
    ok("ardop_call_anyway(" in body(f("app/ardop_ui.c"), "on_bw") and len(re.findall(r"\bardop_call_anyway\(", f("app/ardop_ui.c"))) == 1
       and "xara_call_anyway(" in body(f("apps/xara/xara_app.c"), "on_key") and len(re.findall(r"\bxara_call_anyway\(", f("apps/xara/xara_app.c"))) == 1
       and len(re.findall(r"(?<!static void )\bcall_anyway\(", f("apps/winlink/wl_ui.c"))) == 1 and "call_anyway();" in body(f("apps/winlink/wl_ui.c"), "on_key"),
       "CALL ANYWAY from the pages' keys only")
    # the hotspot: refused unless known to be clear, asked of the radio each time
    hb, hc = body(f("app/hs_air.c"), "hs_air_begin"), f("app/hotspot.c")
    ok(0 <= hb.find("if (rd->chan != CHAN_L_FREE)") < hb.find("return refuse(a, HSA_CHANNEL);") < hb.find("ops->ask(")
       and re.search(r"r->chan = lent \? chan_listen_state\(&lent->ear, air_tick_ms, HS_CHAN_CLEAR_MS\) : CHAN_L_UNKNOWN;", body(hc, "radio_now")) is not None
       and "chan_clear_step(&lent->ear, now, dv_call_active());" in body(hc, "rf_side"),
       "hs_air_begin(): a network's call only on a clear channel (#308)")
    ok(len(re.findall(r"(?<!static void )\bair_ask\(", hc)) == 2 and "air_ask(" in body(hc, "air_try") and "air_ask(" in body(hc, "air_wait"),
       "hotspot.c: a network's call asked through air_try(), or once it has waited")
    # D-STAR's auto reply
    rp = body(f("app/dv_send.c"), "reply_poll")
    ok(0 <= rp.find("chan_listen_state(&ds.ear, ds.now_ms, DV_REPLY_CLEAR_MS) != CHAN_L_FREE") < rp.find("ask(DVS_REPLY")
       and len(re.findall(r"\bask\(DVS_REPLY", f("app/dv_send.c"))) == 1 and "chan_clear_step(&ds.ear" in body(f("app/dv_send.c"), "dv_send_poll"),
       "dv_send.c: the auto reply only on a clear frequency (#308)")
    # what is not known is never free
    cl = body(strip_comments((root / "drivers/chan_listen.c").read_text(encoding="utf-8")), "chan_listen_state")
    ok(len(re.findall(r"return CHAN_L_FREE;", cl)) == 1 and cl.rstrip().rstrip("}").rstrip().endswith("return CHAN_L_FREE;")
       and re.search(r"CHAN_L_UNKNOWN, CHAN_L_BUSY, CHAN_L_FREE", (root / "drivers/chan_listen.h").read_text(encoding="utf-8")) is not None,
       "chan_listen.c: free only at the end of every check, and not by default")
    # not in tx_guard: a refusal there ends a session in the middle
    ok(not re.search(r"chan_listen|chan_clear", (root / "drivers/tx_guard.c").read_text(encoding="utf-8")), "tx_guard.c: asks nothing of chan_listen")


def stock_protections(root, files, radio, guard):
    """Stock's own transmit protections (docs/IDEAS.md): the PA's
    temperature, the power source, the supply's voltage, the time-out. The
    decisions are test_tx_guard's; here, that radio.c keeps them wired."""
    def flat(s):
        return re.sub(r"\s+", " ", s)

    poll = flat(body(radio, "tx_poll"))
    clock = poll.find("tx_guard_clock(d / TICKS_PER_MS);")
    temp = poll.find("tx_guard_temp_feed(step_ms, thml, sublink_thml_age());")
    sup = poll.find("tx_guard_supply_feed(step_ms, vdl, sublink_vdl_age(), charger.ok ? charger_power() : -1, charger.polls, "
                    "(ticks() - charger.at) / TICKS_PER_MS);")
    ok(len(re.findall(r"\b(?:thml|vdl)\s*=", poll)) == 2 and "&thml" not in poll and "&vdl" not in poll,
       "tx_poll(): the two readings, each taken once, before its age")
    ok(0 <= poll.find("tx_guard_ptt(ptt_down);") < clock < temp < sup, "tx_poll(): the clock, then the temperature and the supply fed")
    head = poll[:sup] if sup > 0 else ""
    ok(re.search(r"step_ms = d / TICKS_PER_MS; \} thml = sublink_thml\(\), vdl = sublink_vdl\(\); tx_guard_temp_feed\([^;]*; tx_guard_supply_feed\([^;]*;", poll) is not None and
       head.count("{") - head.count("}") == 1 and not re.search(r"\breturn\b|\bgoto\b", head),
       "tx_poll(): both fed at every poll, in receive and in transmit: no condition, no way out before them")
    ok(re.search(r"step_ms = d / TICKS_PER_MS;", head) is not None and len(re.findall(r"\bstep_ms\s*=", poll)) == 2,
       "tx_poll(): fed the time since the last poll")
    ok(0 < sup < poll.find("tx_guard_may_key(") and sup < poll.find("tx_on();") and sup < poll.find("tx_guard_latched()"),
       "tx_poll(): fed before anything is asked of tx_guard")
    for name in ("tx_guard_temp_feed", "tx_guard_supply_feed", "tx_guard_supply_cal"):
        users = [(p.relative_to(root).as_posix(), len(re.findall(r"\b%s\(" % name, s))) for p, s in files.items()
                 if "sim" not in p.parts and p.name != "tx_guard.c" and re.search(r"\b%s\(" % name, s)]
        ok(users == [("drivers/radio.c", 1)], "%s: radio.c alone, once (%s)" % (name, users))
    cut = re.search(r"if \(!tx_cut\) \{ int w = tx_guard_latched\(\); if \(w == TXG_HOT \|\| w == TXG_TEMP_SENSOR \|\| "
                    r"w == TXG_TEMP_STALE \|\| w == TXG_SUPPLY \|\| w == TXG_SUPPLY_HIGH \|\| w == TXG_SUPPLY_WAIT\) \{[^{}]*tx_cut = 1; \} \}", poll)
    ok(cut is not None and poll.find("tx_guard_elapse(") < cut.start() < poll.find("tx_protect(&protect_drive)")
       < poll.find("tx_off();"), "tx_poll(): too hot, not read, no supply or too much cuts a transmission, on the normal way down")
    # once cut it stays cut: tx_cut goes back to 0 at a key-up and after tx_poll is through with the end, nowhere else
    zero = [m.start() for m in re.finditer(r"\btx_cut = 0;", flat(radio))]
    key = flat(radio).find("tx_guard_keyed(1)")
    ok(len(zero) == 2 and len(re.findall(r"\btx_cut\s*(?:=(?!=)|[-+*/&|^]=)", radio)) == 2 + len(re.findall(r"\btx_cut = 1;", radio)) and
       "&tx_cut" not in radio, "radio.c: tx_cut is set to 1, or put back in two places (%d)" % len(zero))
    ok(re.search(r"a safeguard cut it \(the log\)\"\); tx_cut = 0; tx_open = 0; [^{}]*tx_off\(\); radio_tx\.on = 0; tx_guard_keyed\(0\);", poll) is not None and
       re.search(r"\btx_cut = 0;", poll[:cut.start()] if cut else "") is not None and
       not re.search(r"\btx_cut = 0;", poll[cut.start():poll.find("a safeguard cut it")] if cut else "tx_cut = 0;"),
       "tx_poll(): nothing takes a cut back before the transmitter is off")
    ok("if (tx_cut) { radio_tx.until = now; radio_tx_hold = 0; } if (!tx_cut) {" in poll and
       "if ((int32_t)(now - radio_tx.until) < 0 && !tx_cut) return 1; if (radio_tx_hold && !radio_tx_end && !tx_cut) {" in poll,
       "tx_poll(): a cut ends it in this poll, with no tail")
    # a latch set while the key-up is on its way: no bias, so no power
    on = flat(body(radio, "tx_on"))
    ok(len(re.findall(r"if \(tx_guard_latched\(\) != TXG_OK \|\| !tx_guard_enabled\(\) \|\| tx_guard_leaving\(\) \|\| "
                      r"cp_refuses_now\(tx_guard_keyed_src\(\), radio_tx\.hz\) != TXG_OK\) return; rf_dac\(RF_DAC1, 1, tx_bias\(band\)\);", on)) == 1 and
       on.count("tx_bias(") == 1 and on.count("RF_DAC2, 0, radio_tx.fidv") == 1 and
       on.find("tx_guard_latched()") < on.find("RF_DAC2, 0, radio_tx.fidv"),
       "tx_on(): every latch asked just before the PA's bias")
    # TX Delay (tx_guard.h): both transmit lines first, then the wait, every latch again, and only then anything that sends
    why3 = (r"if \(tx_guard_latched\(\) != TXG_OK \|\| !tx_guard_enabled\(\) \|\| tx_guard_leaving\(\) \|\| "
            r"cp_refuses_now\(tx_guard_keyed_src\(\), radio_tx\.hz\) != TXG_OK\) return;")
    m = re.search(r"pin_set\(4, P4_SCTXS, 1\); delay_ms\(2\); \{ int wait = tx_guard_delay_ms\(radio_tx\.hz\); if \(wait > 0\) \{ "
                  r"delay_ms\(wait < TX_GUARD_DELAY_MAX_MS \? wait : TX_GUARD_DELAY_MAX_MS\); tx_guard_beat\(\); " + why3 + r" \} \} "
                  r"cmd\(fpga_link_word00\(1, 0x00000002 \| dd\)\);", on)
    ok(m is not None, "tx_on(): TX Delay between SCTXS and the SHARC's transmit bit, every latch asked again after it")
    ok(m is not None and 0 < on.find("pin_set(5, P5_TRAS, 1);") < on.find("tx_guard_beat();") < m.start() and
       "fpga_link_word00(1" not in on[:m.start()] and on.count("fpga_link_word00(1") == 3 and
       "tx_bias" not in on[:m.end()] and on.find("RF_DAC2, 0,") > m.end(),
       "tx_on(): TRAS on and the watchdog told before it; no transmit bit and no bias before it")
    ok(radio.count("tx_guard_delay_ms(") == 1, "radio.c: TX Delay in tx_on() alone")
    ok(0 < poll.find("tot_at = now;") < poll.find("tx_on();") and "radio_tx.until = now + (uint32_t)want * 1000u * TICKS_PER_MS;" in poll and
       not re.search(r"\bnow\s*(?:[-+]?=)(?!=)", poll[poll.find("tot_at = now;"):poll.find("radio_tx.until = now + (uint32_t)want")]),
       "tx_poll(): the time-out and the length asked for count from before TX Delay")
    off = flat(body(radio, "tx_off"))
    ok(0 <= off.find("rf_dac(RF_DAC2, 0, 0); rf_dac(RF_DAC2, 1, 0); pin_set(5, P5_TRAS, 0);") < off.find("pin_set(4, P4_SCTXS, 0);") and
       "tx_guard_delay" not in off, "tx_off(): the bias off first, the transmit lines after it, no TX Delay")
    for name in ("tx_guard_set_delay",):
        users = sorted(p.relative_to(root).as_posix() for p, s in files.items() if re.search(r"\b%s\(" % name, s) and p.name != "tx_guard.c")
        ok(users == ["app/tx_enable.c"], "%s: from the saved settings and their rows alone (%s)" % (name, users))
    fo = flat(body(strip_comments((root / "app/menu_ui.c").read_text()), "func_open"))
    m = re.search(r"if \(i >= F_TX_DELAY && i <= F_TX_DELAY_LAST\) \{(.*?return; )\}", fo)
    ok(m is not None and "tx_enable_next_delay(&s, g); settings_set(&s);" in m.group(1) and
       not re.search(r"radio_tx_ask|radio_want_tx|tx_guard_may_key|rf_dac|tx_on", m.group(1)), "menu: TX Delay's rows only set the value")
    # radio_poll() reaches tx_poll() whatever else it does
    ok(re.search(r"^\{ static unsigned done; int v = [^;]*; if \(radio_hold && !radio_tx\.on\) \{ radio_held = 1; return; \} "
                 r"radio_held = 0; if \(tx_poll\(\)\) return;", flat(body(radio, "radio_poll"))) is not None,
       "radio_poll(): tx_poll() first, at every poll; only the FPGA's trial (never keyed) goes before")
    ok(poll.find("tx_guard_slew(radio_tx.drive, tx_drive_of(") > sup, "tx_poll(): the drive from this poll's readings")
    # the calibration: only what the EEPROM really said
    cal = flat(body(radio, "tx_calibration"))
    ok("int bad = eeprom_read(CAL_VD_HI, v, 2) || eeprom_read(CAL_VD_LO, v + 2, 2);" in cal and
       "tx_guard_supply_cal(bad ? 0 : v)" in cal and
       re.search(r"#define CAL_VD_HI 0x3FE33\b", radio) is not None and re.search(r"#define CAL_VD_LO 0x3FE8D\b", radio) is not None,
       "tx_calibration(): the supply's thresholds, or none")
    ok(re.search(r"_Static_assert\(\(int\)TXG_PWR_BATTERY == \(int\)CHARGER_ON_BATTERY", radio) is not None,
       "radio.c: tx_guard's power sources are the charger's")
    # the readings asked for, in receive too
    app = flat(body(radio, "radio_sub_apply"))
    ok(re.search(r"if \(sub_tx_sent && radio_sub_readings\) \{ static uint32_t asked; static const uint8_t all = 0x1F; "
                 r"if \(ticks\(\) - asked >= 100u \* TICKS_PER_MS\)", app) is not None and
       re.search(r"\} else if \(sublink_stats\(\)->received > 0\) \{.*?both = SUBLINK_ASK_VDL_THML; "
                 r"if \(ticks\(\) - asked >= \(dead \? 2000u : 500u\) \* TICKS_PER_MS\) \{.*?sublink_write\(12, &both, 1\);", app) is not None,
       "radio_sub_apply(): VDL and THML asked for ten times a second in transmit, twice in receive")
    link = strip_comments((root / "drivers/sublink.c").read_text())
    take = flat(body(link, "take_frame"))
    ok("reading(&vdl_word, &vdl_at, 0x29, first, at); reading(&thml_word, &thml_at, 0x2B, first, at); return 1;" in take and
       link.count("vdl_word") == 3 and link.count("thml_word") == 3 and
       link.count("vdl_at") == 3 and link.count("thml_at") == 3 and re.search(r"\*when = ticks\(\);\s*\*w = ", link) is not None, "sublink.c: the two readings only from a whole frame")
    ok(re.search(r"#define SUBLINK_ASK_VDL_THML 0x06\b", (root / "drivers/sublink.h").read_text()) is not None, "register 12 bits 1 and 2")
    # inside tx_guard: what the readings do reaches every key-up and every drive
    lat = flat(body(guard, "tx_guard_latched"))
    ok(re.search(r"if \(st\.fault\) return TXG_FAULT; if \(pa\.bad\) return TXG_TEMP_SENSOR; if \(st\.temp_stop\) return TXG_HOT; "
                 r"if \(pa\.armed && pa\.late == 2\) return TXG_TEMP_STALE; if \(ps\.armed && ps\.none\) return TXG_SUPPLY; "
                 r"if \(ps\.armed && ps\.high >= TX_GUARD_HIGH_N\) return ps\.wait \? TXG_SUPPLY_WAIT : TXG_SUPPLY_HIGH;", lat)
       is not None, "tx_guard_latched(): heat, its sensor, no reading, no supply, too much")
    ok("m = m < b ? m : b;" in flat(body(guard, "tx_guard_ceiling")) and "if (as_battery())" in body(guard, "tx_guard_ceiling") and
       re.fullmatch(r"\{? ?return ps\.armed && \(!ps\.dc \|\| \(ps\.kept && st\.keyed\)\); ?\}?", flat(body(guard, "as_battery")).strip()) is not None,
       "tx_guard_ceiling(): not on external DC, the battery's")
    tgt = flat(body(guard, "tx_guard_drive_target"))
    ok("if (held_at_min()) d = t[0];" in tgt and tgt.count("return") == 2 and
       "return tx_guard_supply_drive(t, d > cap ? cap : d);" in tgt, "tx_guard_drive_target(): MIN when hot or not read, and the supply's own limit")
    ok("return st.folded || st.temp_down || (pa.armed && (pa.late || pa.odd)) || (ps.armed && ps.high);" in flat(body(guard, "held_at_min")), "held_at_min()")
    m = re.search(r"#define TX_GUARD_BATT_MAX_PCT (\d+)", (root / "drivers/tx_guard.h").read_text())
    ok(m is not None and int(m.group(1)) == 50, "the battery's most is the drive table's 5 W point")
    # the bench's made-up reading: the USB console's word, saved nowhere
    force = [(p.relative_to(root).as_posix(), re.findall(r"\btx_guard_temp_force\((\w+, \w+\(\)|[^()]*)\)", s)) for p, s in files.items()
             if p.name != "tx_guard.c" and "tx_guard_temp_force" in s]
    ok(force == [("remote/dsp_cmd.c", ["v, remote_local()"])], "tx_guard_temp_force: \"tx temp\" on the USB console only (%s)" % force)
    ok('"temp", "volt",' in body(guard, "tx_guard_console_ok"), "tx_guard_console_ok: \"temp\" and \"volt\" USB only")
    force = [(p.relative_to(root).as_posix(), re.findall(r"\btx_guard_supply_force\((\w+, \w+\(\)|[^()]*)\)", s)) for p, s in files.items()
             if p.name != "tx_guard.c" and "tx_guard_supply_force" in s]
    ok(force == [("remote/dsp_cmd.c", ["v, remote_local()"])], "tx_guard_supply_force: \"tx volt\" on the USB console only (%s)" % force)
    ok(guard.count("ps.forced1 - 1") == 3 and guard.count("ps.forced1") == 4 and "r = ps.forced1 - 1;" in body(guard, "supply_high") and
       "if (ps.forced1 - 1 > r)" in body(guard, "supply_high"), "\"tx volt\": the higher of the two, for \"too high\" alone")
    ok("pa.forced1 - 1 > c" in body(guard, "tx_guard_temp_feed"), "tx_guard_temp_feed(): the hotter of the two")
    # RF POWER is kept as the operator set it, under Max TX Power; what holds it now is asked at every drive
    ui = strip_comments((root / "app/radio_ui.c").read_text())
    ok("s.rf_power = clamp(s.rf_power + steps, 0, tx_guard_max_power()); break;" in ui, "radio_ui.c: RF POWER kept under Max TX Power, not under the battery's")
    cmdc = flat(strip_comments((root / "remote/dsp_cmd.c").read_text()))
    ok(re.search(r"if \(v > tx_guard_max_power\(\)\) \{.*?v = tx_guard_max_power\(\); \}.*?radio_tx_power = v; radio_tx_drive = -1;", cmdc) is not None and
       cmdc.count("radio_tx_power =") == 1, "\"tx power\": the same")
    ok("d = tx_guard_drive_of(t, tx_guard_power(pct));" in tgt and "c = tx_guard_ceiling();" in flat(body(guard, "tx_guard_power")),
       "tx_guard_drive_target(): RF POWER held to the ceiling in force at every drive")
    chg = flat(strip_comments((root / "drivers/charger.c").read_text()))
    ok("} else if (++unread >= VBUS_UNREAD) { charger.vbus_mv = 0; }" in chg and
       "if (!unread) { charger.at = ticks(); charger.polls++; }" in chg and chg.count("charger.polls++") == 1,
       "charger.c: a poll that did not read VBUS is not counted")
    # the time-out's minutes from a file: never off
    for p, s in files.items():
        for a in re.findall(r"\btx_guard_set_tot\(([^;]*)\);", s):
            if "tx_tot_min" in a:
                ok(a.strip() == "tx_guard_tot_of(s.tx_tot_min)", "%s: the saved minutes through tx_guard_tot_of" % p.relative_to(root))
    for p in ("app/main.c", "apps/kit/app_kit.c"):
        ok("tx_guard_set_tot(tx_guard_tot_of(s.tx_tot_min));" in (root / p).read_text(), "%s loads the time-out" % p)
    ok("tx_guard_set_max_power_batt(tx_guard_max_power_batt_of(s->tx_max_batt_pct));" in (root / "app/tx_enable.c").read_text(),
       "tx_enable_load(): the battery's ceiling")


def call_args(src, name):
    """[[arg, ...], ...]: every call of @name in @src, split at its top-level commas"""
    out = []
    for m in re.finditer(r"\b%s\(" % re.escape(name), src):
        i, depth, args, cur = m.end(), 1, [], ""
        while i < len(src) and depth:
            c = src[i]
            if c in "([":
                depth += 1
            elif c in ")]":
                depth -= 1
                if not depth:
                    break
            if c == "," and depth == 1:
                args.append(cur.strip())
                cur = ""
            else:
                cur += c
            i += 1
        args.append(cur.strip())
        out.append(args)
    return out


def duplex_paths(root, files, radio):
    """FM/DV duplex (drivers/duplex.h, 2026-12-23): radio.c tx_poll() asks
    duplex_plan() for where it would transmit, and every check before keying
    is made on THAT frequency (tx_hz; integ 2026-12-23: duplex_plan() is
    asked by radio_tx_freq(), the one TX-frequency function, whose result
    carries dTX/SPLIT on top, and tx_poll asks it once): the Transmit OFF refusal,
    the transmit path, duplex's own band-plan refusal, tx_guard_may_key();
    the LO is moved there (tx_retune) only after TXG_OK and before tx_on(),
    a failure refused and tuned back; the receiver goes back (rx_retune)
    after tx_off(); the band plan held while transmitting is the transmit
    frequency's (radio_tx.hz). tx_retune never keys. Only radio.c plans."""
    tx_poll = body(radio, "tx_poll")
    txfr = body(radio, "radio_tx_freq")
    plans = call_args(txfr, "duplex_plan")
    ok(len(plans) == 1 and len(re.findall(r"\bduplex_plan\(", radio)) == 1,
       "radio.c: duplex_plan() called once, in radio_tx_freq()")
    ok(plans and plans[0] == ["src", "radio.mode", "radio.hz", "radio_rx_hz(radio.hz)", "d"],
       "radio_tx_freq(): duplex_plan(src, radio.mode, radio.hz, radio_rx_hz(radio.hz), d): %s" % (plans[:1],))
    asks = call_args(tx_poll, "radio_tx_freq")
    ok(len(asks) == 1 and asks[0] == ["by_key ? TXG_SRC_KEY : by_vox ? TXG_SRC_VOX : !by_ptt ? asked_src : ptt_src == 2 ? TXG_SRC_BT : TXG_SRC_MIC",
                                      "&tx_hz", "&dtx"],
       "tx_poll(): radio_tx_freq() (and so duplex_plan()) for the source that would key (as tx_guard_may_key's): %s" % asks)
    off_check = tx_poll.find("if (want > 0 && !radio_tx.on && !tx_guard_enabled())")
    ok(0 <= tx_poll.find("radio_tx_freq(") < off_check, "tx_poll(): the plan made before the first check")
    mk = call_args(tx_poll, "tx_guard_may_key")
    ok(len(mk) >= 2 and all(len(a) == 4 and a[1] == "tx_hz" for a in mk),
       "tx_poll(): every tx_guard_may_key() on the transmit frequency, tx_hz: %s" % [a[1:2] for a in mk])
    pa = call_args(tx_poll, "radio_tx_path_at")
    ok(pa == [["tx_hz"]], "tx_poll(): the transmit path looked for at tx_hz: %s" % pa)
    fr = call_args(tx_poll, "tx_guard_freq") + [a[1:] for a in call_args(tx_poll, "tx_guard_freq_src")]
    ok(sorted(a[0] for a in fr) == ["radio_tx.hz", "tx_hz"],
       "tx_poll(): tx_guard_freq() on the transmit frequency only (duplex's refusal, the belt while keyed): %s" % fr)
    ok(not re.search(r"\btx_guard_(?:may_key|freq|freq_src)\([^;]*\bradio\.hz\b", tx_poll),
       "tx_poll(): no band-plan check on radio.hz (the receive side)")
    # duplex's own refusal: before "missing", on dtx.tx_hz, its band record too
    dref = re.search(r"else if\s*\(([^{};]*dtx\.dir\s*!=\s*DUP_SIMPLEX[^{};]*)\)\s*\{([^}]*)\}", tx_poll)
    ok(dref is not None and "tx_guard_freq(tx_hz" in dref.group(1) and "!dtx.ok" in dref.group(1)
       and "radio_band_of(tx_hz) != radio.band" in dref.group(1)
       and re.search(r"\bwhy\s*=\s*TXG_OUT_OF_BAND\s*;", dref.group(2)) is not None,
       "tx_poll(): duplex's refusal: out of the plan, wrapped or another band record -> TXG_OUT_OF_BAND")
    ok(dref is not None and dref.start() < tx_poll.find("} else if (missing && !radio_tx.on)")
       and tx_poll.find("!radio_tx_path_at(") < dref.start(),
       "tx_poll(): duplex's refusal after Transmit OFF, the battery and the path, before the rest")
    # the LO moved only after TXG_OK, before tx_on(); refused and tuned back if not ready
    # integ: the retune serves duplex, dTX, SPLIT and RIT alike (whenever
    # the TX frequency is not the receiver's); its refusal is TXG_TX_FREQ
    # ("no usable TX frequency ..."), not TXG_LOCKED ("locked until
    # bench-checked"), which did not say what happened
    rt = re.search(r"if\s*\(([^{};]*)!tx_retune\(tx_hz\)\)\s*\{([^}]*)\}", tx_poll)
    ok(len(re.findall(r"\btx_retune\(", radio)) == 2 and rt is not None,
       "radio.c: tx_retune() defined once and called once, in tx_poll(), as if (... !tx_retune(tx_hz))")
    ok(rt is not None and "why == TXG_OK" in rt.group(1) and "tx_hz != radio_rx_hz(radio.hz)" in rt.group(1)
       and "want > 0" in rt.group(1) and "!radio_tx.on" in rt.group(1),
       "tx_poll(): the LO moved only for a key-up tx_guard allowed, transmitting elsewhere than the receiver")
    ok(rt is not None and "rx_retune(radio_rx_hz(radio.hz));" in rt.group(2)
       and re.search(r"\bwhy\s*=\s*TXG_TX_FREQ\s*;", rt.group(2)) is not None,
       "tx_poll(): the LO not ready: refused (TXG_TX_FREQ) and the receiver back")
    on = re.search(r"\btx_on\(\)\s*;", tx_poll)
    ok(rt is not None and on is not None and rt.start() < on.start()
       and tx_poll.find("why = tx_guard_may_key(", tx_poll.find("radio.rx) {")) < rt.start(),
       "tx_poll(): tx_retune after tx_guard_may_key, before tx_on()")
    keyb = tx_poll[rt.end() if rt else 0:on.start() if on else 0]
    ok(re.search(r"\btx_moved\s*=\s*tx_hz\s*!=\s*radio_rx_hz\(radio\.hz\)\s*;", keyb) is not None,
       "tx_poll(): a key-up elsewhere than the receiver remembered (tx_moved) before tx_on()")
    ok(re.search(r"\bradio_tx\.hz\s*=\s*tx_hz\s*;", tx_poll) is not None
       and len(re.findall(r"\bradio_tx\.hz\s*=", radio)) == 1,
       "tx_poll(): radio_tx.hz is the transmit frequency (the belt holds it to the plan)")
    end = tx_poll[tx_poll.find("tx_off();"):]
    ok(re.search(r"^tx_off\(\);\s*radio_tx\.on = 0;\s*tx_guard_keyed\(0\);\s*"
                 r"if\s*\(tx_moved\)\s*\{\s*tx_moved = 0;\s*rx_retune\(radio_rx_hz\(radio\.hz\)\);\s*\}", end) is not None,
       "tx_poll(): after tx_off() the receiver back on radio_rx_hz(radio.hz) (rx_retune)")
    ok(len(re.findall(r"\brx_retune\(", radio)) == 4, "radio.c: rx_retune() only at unkey and after a refused key-up (twice)")
    # tx_retune: frequency words only, never the transmitter
    tr = body(radio, "tx_retune")
    ok(tr != "" and not re.search(r"\bsub_tx\b|pin_set\(|rf_dac\(|\btx_on\(|fpga_link_word00\(|radio\.hz\s*=", tr),
       "tx_retune(): no keying, no drive, no display change")
    ok(re.search(r"route\.band\s*!=\s*radio\.band", tr) is not None and "sub_sent != route.sub_hz" in tr
       and "radio_pll_unlk()" in tr and re.search(r"ms < LO_LOCK_MS;[^}]*delay_ms\(50\);\s*tx_guard_beat\(\);", tr) is not None
       and tr.find("LO_LOCK_MS") < tr.find("radio_pll_unlk()"),
       "tx_retune(): the band record kept, waits for the sub-CPU's frequency, settles, reads UNLK")
    # cross-band split: another band record only for the pair txfreq_cross allows, SPLIT on
    ok(re.search(r"if \(route\.band != radio\.band\) \{\s*int was = radio\.mode, m = txfreq_tx_mode\(was, radio\.hz, hz\);\s*if \(!txfreq_split\(\) \|\| !txfreq_cross\(radio\.hz, hz\) \|\| "
                 r"set_at\(radio\.hz, hz, m\) < 0\)\s*return 0;", tr) is not None
       and tr.count("set_at(") == 1 and tr.find("set_at(") < tr.find("sub_sent != route.sub_hz") < tr.find("radio_pll_unlk()"),
       "tx_retune(): another band only for an allowed cross-band split, before the lock wait")
    rr = body(radio, "rx_retune")
    ok(rr != "" and not re.search(r"\bsub_tx\b|pin_set\(|rf_dac\(", rr), "rx_retune(): frequency words only")
    # only radio.c plans; only the console, the screen and the start set it
    for p, s in files.items():
        rel = p.relative_to(root).as_posix()
        if "sim" in p.parts or rel in ("drivers/duplex.c", "drivers/radio.c"):
            continue
        ok(not re.search(r"\bduplex_plan\(", s), "%s asks duplex_plan() (radio.c tx_poll only)" % rel)
    ok(not re.search(r"\bduplex_(?:set|set_offset|set_auto|load|init)\(", radio),
       "radio.c changes no duplex setting (it reads them at key-up)")
    # the saved setting in force from the start: main.c card_ready, after the region
    cr = body(strip_comments((root / "app/main.c").read_text()), "card_ready")
    ok(0 <= cr.find("tx_guard_load_region(") < cr.find("duplex_load(&s);"),
       "main.c card_ready(): duplex_load(&s) after tx_guard_load_region (Auto's default follows the region)")


def tx3_mode(root, files, name, kind, send, starts, start_in, poll, carrier, src, modes, pages, lib):
    """a phase 3 mode in app/@name_tx.c on gen_tx: started only by
    gen_tx_start(@starts) in @start_in, armed only by GEN_TX_@kind's
    gen_tx_arm in @send, after Transmit OFF; no ask, stop or switch of its
    own; @carrier, @src, @modes; disarmed in @poll; GEN_TX_BENCH_@kind 1;
    @send called only from @pages, the library's transmitter (@lib) only
    here"""
    sends = send if isinstance(send, tuple) else (send,)
    start_ins = start_in if isinstance(start_in, tuple) else (start_in,)
    rel = "app/%s.c" % (name if name.endswith("_send") else name + "_tx")
    p = root / rel
    ok(p.exists(), "%s is there" % rel)
    s = strip_comments(p.read_text()) if p.exists() else ""
    gh = (root / "app/gen_tx.h").read_text()
    ok(re.search(r"#define GEN_TX_BENCH_%s\s+1\b" % kind, gh) is not None,
       "gen_tx.h: GEN_TX_BENCH_%s 1 (open: Bruce, 2026-12-25)" % kind)
    ok(re.findall(r"\bgen_tx_start\(([^;]*)\)\s*;", s) == starts and all("gen_tx_start(" in body(s, f) for f in start_ins),
       "%s starts only by gen_tx_start(%s) in %s()" % (rel, starts, "(), ".join(start_ins)))
    ok(re.findall(r"\bgen_tx_arm\(([^)]*)\)", s) == ["GEN_TX_%s" % kind] * len(sends)
       and all("gen_tx_arm(" in body(s, f) for f in sends),
       "%s arms only in %s() (the operator's key)" % (rel, "(), ".join(sends)))
    for f in sends:
        ok(0 <= body(s, f).find("tx_guard_enabled()") < body(s, f).find("gen_tx_arm("),
           "%s(): Transmit OFF refused first" % f)
    ok(not re.search(r"\bradio_tx_ask\(|\bradio_tx_digital\b|\bradio_want_tx\s*=|\bradio_tx_audio_\w+\(|"
                     r"\btx_guard_may_key\(|\bplay_audio_put\(|\bplay_tx_put\(", s),
       "%s asks, stops, switches and feeds only through gen_tx" % rel)
    ok(re.search(r"\.carrier\s*=\s*GEN_TX_%s," % carrier, s) is not None
       and re.search(r"\.src\s*=\s*%s," % src, s) is not None
       and re.search(r"\.modes\s*=\s*%s," % modes, s) is not None
       and re.search(r"\.kind\s*=\s*GEN_TX_%s," % kind, s) is not None,
       "%s: %s, %s, its modes" % (rel, carrier, src))
    ok("gen_tx_disarm(GEN_TX_%s)" % kind in body(s, poll), "%s(): disarmed after each" % poll)
    for q, s2 in files.items():
        r2 = q.relative_to(root).as_posix()
        if "sim" in q.parts:
            continue
        if r2 != rel and r2 not in pages:
            for f in sends:
                ok(not re.search(r"\b%s\(" % f, s2), "%s calls %s() (%s's page only)" % (r2, f, name))
        if r2 != rel and lib:
            ok(not re.search(r"\b%s\(" % lib, s2), "%s runs %s's transmitter (%s only)" % (r2, name, rel))


if __name__ == "__main__":
    sys.exit(main())
