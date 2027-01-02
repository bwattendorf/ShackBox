#!/usr/bin/env python3
"""The network's time (issue #306, src/rtos/ontime.h, src/app/ntp_ui.c) in the
screen simulator (docs/SIMULATOR.md), by sim/scripts/net_time.txt:

- SET > Time Set > NTP Function: OFF and no server chosen as delivered; each
  way a question can end is said; an answer for the clocks only, one in use,
  and the network's and the PC's time apart;
- FT8, WSPR, POTA and its field view name the network and its time's age;
- the page in English and the four translations: no text cut off, nothing
  over anything else ("fit text").

    make -C src sim && python3 tools/test_sim_net_time.py [OUT_DIR]

Without the simulator a check fails: a test that did not run is not a pass.
Prints "test_sim_net_time: N checks, M failed" as the host tests do.
"""
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import test_sim_pc_time as P

SIM = P.REPO / "src/build/sim/shackbox-sim"
FONT = P.REPO / "src/third_party/lvgl/demos/multilang/assets/fonts/NotoSansSC-Medium.otf"     # as test_sim_fit.py
SCRIPT = P.REPO / "sim/scripts/net_time.txt"
ok, says, texts = P.ok, P.says, P.texts


def english(out):
    stdout, stderr = P.run(SIM, [], SCRIPT, out)
    b = P.blocks(stdout)
    a = [l for l in stderr.splitlines() if l.startswith("time") or l.startswith("  the ")]

    def want(name, *patterns):
        ok(b.get(name), "the script's \"%s\"" % name)
        for p in patterns:
            ok(says(b.get(name, []), p), "%s: says %s (%s)" % (name, p, texts(b.get(name, []), False)[-9:]))

    want("Time Set, NTP OFF", "NTP Function", "OFF")
    want("NTP, OFF", "NTP Function: OFF", "OFF: nothing is asked", "Type a name", r"time\.nist\.gov", r"time\.cloudflare\.com",
         r"ntp\.se", r"ntp\.nict\.jp")
    want("NTP, no server", "NTP Function: ON", "Choose a server")
    want("NTP, chosen", "Not asked yet")
    want("NTP, no Wi-Fi", "Wi-Fi is not connected")
    want("NTP, no name", "Server name not found")
    want("NTP, no answer", "No answer from the server")
    want("NTP, refused", "Server refuses: take another")
    want("NTP, bad answer", "Unusable answer")
    want("NTP, for the clocks", "Network time, 0 min old", "For clock and log, not for FT8")
    want("NTP, apart", "Network time, 0 min old", r"-4\.[0-9] s from the PC's time")
    want("NTP, in use", "Network time, 0 min old", r"-3\.[0-9] s from the PC's time")
    want("Time Set, apart", r"-3\.[0-9] s from the PC's time")
    want("Time Set, NTP in use", "NET 0 min", "Network time, 0 min old")
    want("FT8", "NET 0 min", r"CQ [A-R]{2}\d\d")
    ok(not says(b.get("FT8", []), "GPS") and not P.names_pc(b.get("FT8", [])), "FT8: the network's, no GPS and no PC named")
    want("WSPR", r"Next slot in \d+ s; NET \d+ min")
    want("POTA", r"14:\d\d UTC, NET \d+ min")
    want("POTA's field view", r"14:\d\d UTC, NET \d+ min")
    want("FT8, the GPS's time", "GPS")
    ok(not [t for t in texts(b.get("FT8, the GPS's time", []), False) if "NET" in t], "the GPS's time: the network not named")
    ok("  the network's, 0 min old, within 300 ms: not for the slots, the clocks and the logbook only" in a,
       "the console: 300 ms is not for the slots (%s)" % a)
    ok(any(re.search("from the PC, 0 min old", l) for l in a), "... the slots fall through to the PC's")
    ok(any(re.search("from the network, 0 min old, within 20 ms", l) for l in a), "a good answer goes before the PC's")
    return b


def fits(b, lang):
    for name in sorted(b):
        if name.startswith("NTP") or name in ("FT8", "WSPR"):
            bad = [l for l in b[name] if l.startswith("fit:")]
            ok(bad and bad[-1] == "fit: 0 faults", "%s: %s: no fault (%s)" % (lang, name, bad))


def main():
    out = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else pathlib.Path(tempfile.mkdtemp(prefix="sim_net_time_"))
    out.mkdir(parents=True, exist_ok=True)
    if not SIM.exists():
        ok(False, "no %s: make -C src sim first" % SIM)
    else:
        fits(english(out.resolve()), "en")
        for lang in ("de", "es", "fr", "ja"):
            card = pathlib.Path(tempfile.mkdtemp(prefix="sim_net_time_card_"))
            try:
                (card / "IC-705").mkdir()
                shutil.copy(P.REPO / "src/ui/lang" / (lang + ".txt"), card / "IC-705" / "LANG.TXT")
                r = subprocess.run([sys.executable, str(P.REPO / "tools/lang_font.py"), str(FONT),
                                    str(card / "IC-705" / "LANG.TXT"), str(card / "IC-705" / "LANG.FNT")],
                                   capture_output=True, text=True)
                ok(r.returncode == 0, "%s: its font (%s)" % (lang, (r.stdout + r.stderr).strip()[-200:]))
                # the page alone: the script to its end of it
                script = card / "page.txt"
                script.write_text(SCRIPT.read_text().split("ui key EXIT")[0])
                (out / lang).mkdir(exist_ok=True)
                stdout, _ = P.run(SIM, ["-l", "-c", str(card)], script, (out / lang).resolve())
                b = P.blocks(stdout)
                ok(len(b) == 12, "%s: the page's twelve states (%d)" % (lang, len(b)))
                ok(not says(b.get("NTP, OFF", []), "Type a name"), "%s: translated" % lang)
                fits(b, lang)
            finally:
                shutil.rmtree(card, ignore_errors=True)
    print("test_sim_net_time: %d checks, %d failed" % (P.checks, P.failed))
    return P.failed != 0


if __name__ == "__main__":
    sys.exit(main())
