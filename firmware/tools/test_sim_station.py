#!/usr/bin/env python3
"""The station page (docs/LOOKUPS.md) in the simulator: opened from each
page the way that page says (a tap, or a hold where a tap already does
something), on a card of made-up people (tools/sim_station_card.py). For
each: whose page it is, that the radio's frequency is as it was, and that EXIT and the return key
go back to the page it came from.

Needs the simulator built first (python3 build.py --sim, or make -C src
sim). Usage: python3 tools/test_sim_station.py [OUTDIR for the pictures];
prints "test_sim_station N checks, M failed"; exit status 1 on a failure.
"""
import pathlib
import re
import subprocess
import sys
import tempfile

REPO = pathlib.Path(__file__).resolve().parent.parent
SIM = REPO / "src" / "build" / "sim" / "shackbox-sim"
checks = failed = 0


def check(ok, what):
    global checks, failed
    checks += 1
    if not ok:
        failed += 1
        print(f"test_sim_station: {what}")


def run(name, script, out, sim=SIM):
    """the script's "stn page" answers, "page" lines and the rest, in order"""
    card = pathlib.Path(out) / "card"
    subprocess.run([sys.executable, str(REPO / "tools" / "sim_station_card.py"), str(card)], check=True)
    p = pathlib.Path(out) / (name + ".txt")
    p.write_text(script)
    r = subprocess.run([str(sim), "-v", "-c", str(card), "-o", str(out), str(p)], cwd=REPO,
                       capture_output=True, text=True, timeout=900)
    check(r.returncode == 0, f"{name}: simulator exit status {r.returncode}: {r.stderr[-300:]}")
    got = []
    for line in (r.stdout + r.stderr).splitlines():
        m = re.search(r"station: (.*)", line)
        if m:
            d = dict(re.findall(r'(\w+)="([^"]*)"', m[1]))
            if "call" in d:
                got.append(d)
            else:
                got[-1].update(d)
        m = re.fullmatch(r"(?:.*\s)?page ([^ ,]+(, popup)?)\s*", line)
        if m:
            got.append(m[1])
    return got


def opened(got, k, name_, call, **has):
    s = got[k] if k < len(got) else None
    if not isinstance(s, dict):
        check(False, f"{name_}: no station page state ({got})")
        return
    check(s.get("call") == call, f"{name_}: the page is {s.get('call')!r}'s, not {call}'s")
    for key, want in has.items():
        check(want in s.get(key, ""), f"{name_}: {key} {s.get(key)!r}, without {want!r}")


def back(got, k, name, page):
    """@k: the state after EXIT (closed), then the page's name with no popup"""
    s = got[k] if k < len(got) else None
    check(isinstance(s, dict) and s.get("call") == "-", f"{name}: still open after EXIT: {s}")
    p = got[k + 1] if k + 1 < len(got) else None
    check(isinstance(p, str) and "popup" not in p and page in p, f"{name}: EXIT went to {p!r}, not {page}")


HZ = "14074000"
STATE = "stn page\n"
PAGE = "ui page\n"


def ft8(out):
    got = run("ft8", f"""radio {HZ} USB
ui open FT8
wait 32000
ui touch 150 193 800
wait 1500
shot station_ft8.png
{STATE}ui touch 60 250
wait 300
shot station_lookup.png
{STATE}ui touch 172 250
wait 300
shot station_saved.png
ui key EXIT
wait 300
shot station_back.png
{STATE}{PAGE}ui touch 150 153 800
wait 1500
{STATE}ui touch 420 245
wait 300
{STATE}{PAGE}""", out)
    opened(got, 0, "FT8 row held", "K1ABC", name="Example Operator|QRZ", place="Sampletown, MA, United States|QRZ",
           where="FN42", ids="none known", heard="FT8", logs="2 contacts, last 2026-12-01 40m FT8|app log", hz=HZ)
    opened(got, 1, "LOOK UP", "K1ABC", note="Nothing was sent")
    back(got, 2, "FT8, EXIT", "FT8")
    opened(got, 4, "a row not on the card", "EA7XYZ", name="not known", place="Spain", hz=HZ)
    check("not found" not in str(got), "a bare \"not found\" is on the page")
    back(got, 5, "FT8, the return key", "FT8")


def history(out):
    got = run("history", f"""radio 145670000 DV
dvheard K1ABC
dvheard W9XYZ/P
ui history
wait 500
{PAGE}ui touch 150 76 800
wait 1500
shot station_history.png
{STATE}ui key EXIT
wait 300
{PAGE}ui touch 150 100
wait 200
ui touch 360 255
wait 1500
{STATE}ui key EXIT
wait 300
ui touch 200 255
wait 300
shot station_detail.png
ui touch 40 66
wait 1500
{STATE}ui key EXIT
wait 300
shot station_detail_back.png
{STATE}""", out)
    opened(got, 1, "history row held", "W9XYZ/P", where="home EN54gm", place="United States|call prefix", heard="DV|")
    check(got[2:3] == ["none"], f"history: EXIT left a popup: {got[2:3]}")
    opened(got, 3, "history, STATION key", "K1ABC", name="Example Operator|QRZ")
    opened(got, 4, "history details, the callsign", "K1ABC")
    check(got[5:6] == [{"call": "-"}], f"history details: still open after EXIT: {got[5:6]}")


def main():
    if not SIM.exists():
        print(f"test_sim_station: {SIM} not built (python3 build.py --sim)")
        print("test_sim_station 1 checks, 1 failed")
        return 1
    with tempfile.TemporaryDirectory() as tmp:
        out = pathlib.Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else pathlib.Path(tmp)
        out.mkdir(parents=True, exist_ok=True)
        for part in (ft8, history):
            part(out)
    print(f"test_sim_station {checks} checks, {failed} failed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
