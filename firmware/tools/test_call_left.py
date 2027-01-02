#!/usr/bin/env python3
"""The voc task ends the call being received wherever it leaves a mode's
receiver (app/voc_cmd.c, drivers/call_rx.h call_rx_left): in the places that
empty the receiver's ring for another one. And a scan starts that receiver
again only while nothing else uses it, and never under a call it receives. test_call_path.c tests what
call_rx_left does.

    python3 tools/test_call_left.py
"""
import pathlib
import re

SRC = pathlib.Path(__file__).resolve().parent.parent / "src"
checks = failed = 0


def check(ok, what):
    global checks, failed
    checks += 1
    if not ok:
        failed += 1
        print("FAIL:", what)


text = (SRC / "app/voc_cmd.c").read_text(encoding="utf-8")
for cond in (r"if \(l != listen_on\) \{", r"if \(m != link_mode\) \{"):
    m = re.search(cond + r"(.*?)rx_start\(\)", text, re.S)
    check(m, f"voc_cmd.c has {cond}")
    check(m and "call_rx_left();" in m.group(1), f"{cond}: the call ended before the new receiver starts")
m = re.search(r"if \(voc_anew_take\(&rx_anew, anew_ms\(\), radio\.hz, link_used\(\)\)\) \{(.*?)\n    \}", text, re.S)
check(m, "link_run: a scan's ask taken only for the radio's frequency and while the decoder is free")
check(m and "call_rx_left();" in m.group(1) and "rx_start();" in m.group(1), "link_run: the call ended, the receiver started again")
check(m and not re.search(r"tx_|transmitting|dv_feed|ring_mic|play_", m.group(1)), "link_run: and nothing of the transmitter touched")
run = text[text.index("static void link_run(void)"):]
at = [run.find(x) for x in ("nt_voc_run()", "if (listen_run())", "if (m != link_mode) {", "voc_anew_take(", "m->rx_samples(")]
check(-1 not in at and at == sorted(at), "link_run: after the terminal mode, a page's listener and a change of mode")
m = re.search(r"static int link_used\(void\)\n\{\n    return (.*?);\n\}", text, re.S)
terms = {t.strip() for t in re.split(r"\|\|", m.group(1))} if m else set()
check(terms == {"transmitting", "radio_tx.on", "radio_want_tx > 0", "radio_tx_hold", "ring_mic.wr != ring_mic.rd",
                "dmr_rptx_active()", "hotspot_takes_rf()", "hotspot_air_busy()", "nt_is_on()"},
      "link_used: transmitting or about to, a repeater's answer, the hotspot, the terminal mode")
scan = (SRC / "app/scan_ui.c").read_text(encoding="utf-8")
m = re.search(r"\nint scan_ui_open\(.*?\n\}", scan, re.S)
body = m.group(0) if m else ""
check(re.search(r"if \(!looking\)\s*voc_rx_anew\(0\);.*?else if \(l->anew\)\s*voc_rx_anew\(l->hz\);", body, re.S),
      "scan_ui_open: asked only while the scan looks; taken back when it receives")
who = []
for p in sorted(SRC.glob("app/*.c")):
    who += [p.name] * len(re.findall(r"(?<!void )\bvoc_rx_anew\(", p.read_text(encoding="utf-8")))
check(who == ["scan_ui.c"] * 2, f"voc_rx_anew asked in scan_ui_open alone ({who})")
check(re.search(r"scan_poll\(&scan,[^;]*scan_ui_open\(&dv, now_ms\(\), scan\.state != SCAN_HOLDING\)", scan),
      "scan_ui_poll: SCAN goes by scan_ui_open, looking unless it holds")
scnr = (SRC / "app/scanner_ui.c").read_text(encoding="utf-8")
check(re.search(r"scanner_poll\([^;]*scan_ui_open\(&s\.dv, now, s\.m->sc\.state != SCNR_RECEIVING\)", scnr, re.S),
      "scanner_ui_poll: SCANNER goes by scan_ui_open, looking unless it receives")
check("squelch_open" not in scnr, "scanner_ui.c: the squelch asked nowhere else")
print(f"test_call_left: {checks} checks, {failed} failed")
