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
  - the receive-only FOX page (app/fox_*) names no transmit entry point;
  - the receive-only ACARS page (app/acars_*: the airband, where nothing
    may transmit) names no transmit entry point, and tunes by
    radio_request() only;
  - MENU > MEMORY's CHIRP.CSV import and export (app/chirp_csv.c,
    app/chirp_file.c, the page's CHIRP panel) never key, tune, or touch
    the transmit switch, the power cap, the band limits or the settings:
    an imported channel is only memory_put();
  - SCAN > SCANNER (app/scanner*.c, docs/SCANNER.md) is receive only: its
    sources name no transmit entry point and no setting, and tune only
    by radio_request() in scanner_ui_poll(); the one setting it changes
    is its own groups and lockouts (settings.h scan_*): settings_set()
    once, in scanner_ui.c keep(), on a settings_get() copy changed only
    by scanner.c scanner_saved_store(), which writes scan_* alone;
  - Open705's test FPGA (TXG_TEST_FPGA) refuses every keying after
    Transmit OFF, until allowed on the screen only: not at power-on, not
    kept over tx_guard_init or a new start on it, not while keyed, and
    set before the radio runs on it;
  - instant replay (app/replay.c, docs/REPLAY.md) plays through the
    receive path only: it names no transmit entry point, is refused and
    ended while transmitting, and its 6F word is sent by radio.c alone;
    the SHARC never plays it while transmitting.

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
        ok(a.startswith("TXG_") or a.startswith("tx_guard_may_key(") or a.startswith("tx_guard_freq("),
           "tx_poll(): why = %s" % a)
    ok(len(re.findall(r"\bwhy\s*=\s*TXG_OK\b", tx_poll)) == 1 and "int why = TXG_OK" in tx_poll,
       "tx_poll(): why is TXG_OK only where it starts, before the checks")

    # -- Transmit OFF in the transmit code itself
    chain = tx_poll[tx_poll.find("if (want >= 0)"):]
    first_if = re.search(r"if\s*\(([^{]*)\)\s*\{", chain[chain.find("{") + 1:])
    ok(first_if is not None and "!tx_guard_enabled()" in first_if.group(1),
       "tx_poll(): Transmit OFF is the first check before keying")
    ok(re.search(r"if\s*\(\s*!tx_guard_enabled\(\)\s*&&\s*!tx_cut\s*\)\s*\{[^}]*tx_cut\s*=\s*1", tx_poll) is not None,
       "tx_poll(): Transmit turned OFF cuts a transmission")
    bias = tx_on.find("tx_bias_of(")
    ok(bias > 0 and "!tx_guard_enabled()" in tx_on[:bias], "tx_on(): Transmit OFF checked before the PA's bias")
    may_key = body(guard, "tx_guard_may_key")
    ok(re.search(r"int why\s*=\s*!tx_enabled\s*\?\s*TXG_TX_OFF", may_key) is not None,
       "tx_guard_may_key(): Transmit OFF before every other check, for every source")
    ok(re.search(r"tx_enabled\s*=\s*0\s*;", body(guard, "tx_guard_init")) is not None,
       "tx_guard_init(): Transmit OFF")
    ok(re.search(r"static volatile int tx_enabled\s*;", guard) is not None, "tx_guard.c: OFF at power-on (0)")
    ok(re.search(r"static volatile int max_pct\s*=\s*TX_GUARD_MAX_POWER_DEFAULT\s*;", guard) is not None,
       "tx_guard.c: 1 % at power-on")

    # -- the drive DAC only from the ceiling
    drive_writes = re.findall(r"rf_dac\(RF_DAC1,\s*0,\s*([^)]*)\)", radio)
    ok(len(drive_writes) >= 1, "radio.c writes the drive DAC")
    for v in drive_writes:
        ok(v.strip() in ("radio_tx.drive", "d", "0"), "radio.c: the drive DAC written from %s" % v.strip())
    ok("tx_guard_drive_target(" in body(radio, "tx_drive_of"), "tx_drive_of() goes through tx_guard_drive_target()")
    ok(re.search(r"radio_tx\.drive\s*=\s*min\s*<\s*to\s*\?\s*min\s*:\s*to", tx_on) is not None,
       "tx_on(): the first drive is the lower of MIN and tx_drive_of()")
    ok(re.search(r"tx_guard_slew\(radio_tx\.drive,\s*tx_drive_of\(", tx_poll) is not None,
       "tx_poll(): the drive steps toward tx_drive_of()")
    target = body(guard, "tx_guard_drive_target")
    ok("tx_guard_ceiling()" in target and "tx_guard_ceiling()" in body(guard, "tx_guard_power"),
       "tx_guard: the drive and RF POWER held at tx_guard_ceiling()")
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
    take = body(radio, "take_ask")
    ok(take != "" and "take_ask(&asked_src)" in tx_poll, "the request is taken in tx_poll()")

    # -- the console
    debug = strip_comments((root / "remote/debug.c").read_text())
    dsp = strip_comments((root / "remote/dsp_cmd.c").read_text())
    ok("tx_guard_raw_ok(remote_local())" in body(debug, "cmd_mw"), "mw asks tx_guard_raw_ok")
    mw = body(debug, "cmd_mw")
    ok(mw.find("tx_guard_raw_ok") < mw.find("REG8("), "mw asks before it writes")
    go = body(debug, "cmd_go")
    ok(go.find("remote_local()") >= 0 and go.find("remote_local()") < go.find("cache_code_written"), "go: USB only")
    ok("tx_guard_raw_ok(remote_local())" in body(dsp, "raw_hw_ok"), "raw_hw_ok asks tx_guard_raw_ok")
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
    for case in ("F_TRANSMIT", "F_TX_MAX"):
        m = re.search(r"case " + case + r":(.*?)break;", fo, flags=re.S)
        text = m.group(1) if m else ""
        ok(m is not None, "menu: %s chosen does something" % case)
        ok(not re.search(r"radio_tx_ask|radio_want_tx|tx_guard_may_key|rf_dac|tx_on", text),
           "menu: %s only sets the value" % case)
    ok("tx_enable_load(&s)" in strip_comments((root / "app/main.c").read_text()),
       "main.c: the saved Transmit and Max TX Power go to tx_guard at start")

    # -- MENU > DIGITAL > POTA is receive and logging only: a touch on a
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
    # -- receive-only pages: MENU > DIGITAL > FOX (the hound's side) names
    # no transmit entry point at all: no identifier with "tx" or "ptt" in
    # it (radio_tx_ask, radio_want_tx, tx_guard_*, play_tx_*, ft8_tx_*,
    # the PTT), and no T/R line or RF DAC
    for name in ("app/fox_log.c", "app/fox_card.c", "app/fox_ui.c", "app/fox_log.h", "app/fox_card.h",
                 "app/fox_ui.h", "app/acars_msg.c", "app/acars_rx.c", "app/acars_ui.c", "app/acars_msg.h",
                 "app/acars_rx.h", "app/acars_ui.h"):
        p = root / name
        ok(p.exists(), "%s is there" % name)
        if not p.exists():
            continue
        s = strip_comments(p.read_text(errors="replace"))
        s = re.sub(r'"(?:[^"\\\n]|\\.)*"', '""', s)        # not the texts it shows
        bad = sorted({n for n in re.findall(r"\b[A-Za-z_]\w*\b", s) if re.search(r"tx|ptt", n, flags=re.I)})
        ok(not bad, "%s (receive only) names transmit: %s" % (name, ", ".join(bad)))
        ok(not re.search(r"\b(rf_dac|rf_frame|pin_set|tx_on)\s*\(", s), "%s keys or drives the transmitter" % name)

    # -- SCAN > SCANNER (public safety listening) is receive only: like FOX,
    # its sources name no identifier with "tx" or "ptt" in it, no T/R line
    # or RF DAC, no setting and no transmit switch or power cap; the only
    # tuning is radio_request() in scanner_ui_poll(). Its files must be
    # there, so the check cannot pass by their being gone.
    scanner_names = ("app/scanner.c", "app/scanner.h", "app/scanner_log.c", "app/scanner_log.h",
                     "app/scanner_file.c", "app/scanner_file.h", "app/scanner_ui.c", "app/scanner_ui.h")
    for name in scanner_names:
        p = root / name
        ok(p.exists(), "%s is there" % name)
        if not p.exists():
            continue
        s = strip_comments(p.read_text(errors="replace"))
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

    # -- MENU > DIGITAL > ACARS tunes the airband by radio_request() only
    # (receive tuning), never radio_set() or a raw write
    acars_ui = strip_comments((root / "app/acars_ui.c").read_text()) if (root / "app/acars_ui.c").exists() else ""
    ok("radio_request(hz, RADIO_AM)" in body(acars_ui, "tune"), "acars_ui.c tune(): AM by radio_request() only")
    ok(not re.search(r"\bradio_(set|tune|restart)\s*\(", acars_ui), "acars_ui.c tunes by radio_request() only")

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
        if rel not in ("app/menu_ui.c", "drivers/tx_guard.c"):
            ok(not re.search(r"tx_guard_test_fpga_allow\(\s*[^0)\s]", s),
               "%s allows transmit on the test FPGA (the screen's menu only)" % rel)
    m = re.search(r"case F_FPGA_TX:(.*?)\n\s*break;\n\s*default:", fo, flags=re.S)
    ok(m is not None and not re.search(r"radio_tx_ask|radio_want_tx|tx_guard_may_key|rf_dac|tx_on", m.group(1)),
       "menu: F_FPGA_TX only sets the allowance")
    main_c = strip_comments((root / "app/main.c").read_text())
    i, j = main_c.find("tx_guard_test_fpga(1)"), main_c.find("dsp_start(ours")
    ok(0 <= i < j, "main.c: the test FPGA refused before the radio starts on it")
    ok("tx_guard_test_fpga(1)" in body(dsp, "cmd_fpga") and "tx_guard_test_fpga(0)" in body(dsp, "cmd_fpga"),
       "console fpga: the test FPGA refused when the radio goes onto it, cleared off it")

    # -- Scout (MENU > DIGITAL > SCOUT) is receive only: its sources name no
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
    ok(re.fullmatch(r"\{\s*cmd\(0x6F000000u \| \(on \? 1u : 0u\)\);\s*\}", rra) is not None,
       "radio.c radio_replay_audio(): the 6F word and nothing else")
    for p, s in files.items():
        rel = p.relative_to(root).as_posix()
        if rel not in ("app/replay.c", "drivers/radio.c") and "sim" not in p.parts:
            ok(not re.search(r"\bradio_replay_audio\(", s), "%s sends the replay's 6F word" % rel)
    dsp_rp = strip_comments((root / "dsp/replay.c").read_text())
    ok(re.search(r"if\s*\(\s*replay_on\s*&&\s*!transmitting\s*\)", body(dsp_rp, "replay_out")) is not None,
       "dsp/replay.c replay_out(): never while transmitting")
    ok(re.search(r"\ba\s*=\s*replay_out\(a,\s*transmitting,", strip_comments((root / "dsp/main.c").read_text()))
       is not None, "dsp/main.c: replay_out() told whether the radio transmits")

    # -- CHIRP.CSV (MENU > MEMORY): import and export touch no transmit path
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
    apply = body(chirp_file, "chirp_file_apply")
    ok("memory_put(" in apply, "chirp_file_apply() writes the channels with memory_put()")
    calls = set(re.findall(r"\b([a-z_][a-z0-9_]*)\s*\(", apply)) - {"if", "for", "while", "return"}
    ok(calls <= {"memory_put", "LOGI", "chirp_file_done"},
       "chirp_file_apply() calls only memory_put, LOGI, chirp_file_done (got %s)" % sorted(calls))
    mem_ui = strip_comments((root / "app/memory_ui.c").read_text())
    for fn in ("panel_show", "body_add", "body_losses", "show_confirm", "show_outcome", "on_csv",
               "on_panel_key", "panel_build"):
        b = body(mem_ui, fn)
        ok(b != "", "memory_ui.c has %s()" % fn)
        hit = re.search(tx_words, b)
        ok(hit is None, "memory_ui.c %s() touches transmit, tuning or settings (%s)" % (fn, hit.group(0) if hit else ""))
    for p, s in files.items():
        rel = p.relative_to(root).as_posix()
        if rel not in ("app/memory_ui.c", "app/chirp_file.c"):
            ok(not re.search(r"\bchirp_file_apply\(", s), "%s applies a CHIRP import (the MEMORY page only)" % rel)

    print("test_tx_paths: %d checks, %d failed" % (checks, failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
