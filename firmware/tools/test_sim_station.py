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


def run(name, script, out, sim=SIM, args=()):
    """the script's "stn page" answers, "page" lines and the rest, in order"""
    card = pathlib.Path(out) / "card"
    subprocess.run([sys.executable, str(REPO / "tools" / "sim_station_card.py"), str(card)], check=True)
    p = pathlib.Path(out) / (name + ".txt")
    p.write_text(script)
    r = subprocess.run([str(sim), "-v", *args, "-c", str(card), "-o", str(out), str(p)], cwd=REPO,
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
        if "app EXIT:" in line:
            got.append("left the app")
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
ui touch 150 100
wait 150
ui touch 150 100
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


def pages(out):
    got = run("pages", f"""utc 2026-12-16 14:46:55
radio 14062000 CW
ui open POTA
wait 1000
ui touch 442 101
wait 1500
ui touch 100 93 800
wait 1500
shot station_pota.png
{STATE}ui key EXIT
wait 300
{STATE}{PAGE}radio 14095600 USB
ui open WSPR
wait 245000
ui touch 150 100 800
wait 1500
shot station_wspr.png
{STATE}ui key EXIT
wait 300
shot station_wspr_back.png
{STATE}{PAGE}ui open APRS
wait 60000
ui touch 150 160 800
wait 1500
shot station_aprs.png
{STATE}ui key EXIT
wait 300
{STATE}{PAGE}ui touch 445 66
wait 1000
ui touch 208 123
wait 1500
shot station_aprs_card.png
ui touch 275 246
wait 1500
{STATE}ui key EXIT
wait 300
{STATE}{PAGE}heard
dvheard W9XYZ
wait 1100
ui open CLOCK
wait 2000
ui touch 181 86
wait 1500
shot station_clock.png
{STATE}ui key EXIT
wait 300
{STATE}{PAGE}ui touch 20 170
wait 500
{STATE}""", out)
    # N5CALL's spot is on 146.520: held, the receiver stays where it was
    opened(got, 0, "a POTA spot held", "N5CALL", hz="14062000")
    back(got, 1, "POTA", "POTA")
    opened(got, 3, "a WSPR spot held", got[3].get("call") if isinstance(got[3], dict) else "", heard="WSPR", where="|sent",
           hz="14095600")
    back(got, 4, "WSPR", "WSPR")
    opened(got, 6, "an APRS row held", "K1ABC", name="Example Operator|QRZ", heard="APRS", where="3 km  323")
    back(got, 7, "APRS", "APRS")
    opened(got, 9, "a dot on the APRS radar, its card, STATION", "K1XYZ", heard="APRS", where="13 km")
    back(got, 10, "APRS radar", "APRS")
    opened(got, 12, "a marker on the CLOCK map", "G4XYZ", where="IO91")
    back(got, 13, "CLOCK", "CLOCK")
    check(got[15:16] == [{"call": "-"}], f"CLOCK: a touch on the empty sea opened {got[15:16]}")


KEYS = {c: (38 + 45 * x, y) for y, row in ((79, "1234567890"), (119, "QWERTYUIOP"), (159, "ASDFGHJKL/"), (199, "ZXCVBNM-"))
        for x, c in enumerate(row)}
KEYS[" "], ENT = (128, 239), "ui touch 330 239\nwait 1000\n"


def typed(text):
    return "".join("ui touch %d %d\nwait 150\n" % KEYS[c] for c in text)


def logs(out):
    """a call typed: its station offered beside it, what is logged is what
    was typed; a contact in the page's list touched: its station"""
    got = run("logs", f"""utc 2026-06-27 18:01:00
radio 14025000 CW
wait 1500
ui open CONTEST
wait 1500
ui touch 205 63
wait 500
{typed("1B CT")}{ENT}ui touch 440 66
wait 500
{typed("K1ABC")}wait 1500
shot station_contest_offer.png
{typed(" 3A CT")}{ENT}ui touch 90 170
wait 1500
{STATE}ui key EXIT
wait 300
{STATE}{PAGE}ui open POTA
wait 500
ui touch 179 85
wait 300
{typed("US-1234")}{ENT}ui touch 442 137
wait 300
{typed("K1ABC")}wait 1500
shot station_pota_offer.png
{ENT}ui touch 60 158
wait 1500
shot station_pota_log.png
{STATE}ui key EXIT
wait 300
{STATE}{PAGE}""", out)
    opened(got, 0, "a contest contact touched", "K1ABC", name="Example Operator|QRZ", logs="3 contacts", hz="14025000")
    back(got, 1, "CONTEST", "CONTEST")
    opened(got, 3, "a POTA contact touched", "K1ABC", logs="contacts")
    back(got, 4, "POTA", "POTA")


def text(out):
    """the CW page's decoded text: a call in it touched, and an empty part of the box"""
    got = run("text", f"""radio 7030000 CW
wait 500
ui open CW
wait 500
ui touch 442 65
wait 9500
shot station_cw_text.png
ui touch 130 240
wait 1500
shot station_cw.png
{STATE}ui key EXIT
wait 300
{STATE}{PAGE}ui touch 200 140
wait 500
{STATE}""", out)
    opened(got, 0, "a call in the CW text touched", "K1ABC", hz="7030000")
    back(got, 1, "CW", "CW")
    check(got[3:4] and got[3].get("call") == "-", f"CW: a touch beside the text opened a page ({got[3:4]})")


def apps(out):
    """the card apps through the kit's one call (apps/kit/kit_station.h):
    a call in the decoded text touched, the word beside it not; EXIT closes
    the page first, the app only then"""
    def app(name, x, y, call, args=()):
        sim = SIM.parent / (name + "-sim")
        got = run("app_" + name, f"""wait 4000
ui touch {x} {y}
wait 1500
stn page
ui page
shot station_app_{name}.png
ui key EXIT
wait 300
stn page
ui page
stn W1ABC/P
wait 1500
stn page
ui touch 200 10
wait 300
stn page
stn 3141592
wait 1500
stn page
ui key EXIT
wait 300
stn ABCDE
wait 1500
stn page
ui key EXIT
wait 300
ui key EXIT
wait 11000
""", out, sim, args)
        opened(got, 0, name + ": a call in the text touched", call, heard="in the text received here")
        check(got[1:2] == [name], f"{name}: the app is under the page ({got[1:2]})")
        back(got, 2, name, name)
        opened(got, 4, name + ": the kit's one call", "W1ABC/P", heard="this app keeps no list")
        check(isinstance(got[5:6] and got[5], dict) and got[5].get("call") == "-", f"{name}: a touch outside closes it ({got[5:6]})")
        opened(got, 6, name + ": an ID", "ID 3141592", place="only its ID", note="IDS.BIN: not on the card")
        opened(got, 7, name + ": not a call", "ABCDE", place="not a callsign")
        check("looking" not in str(got[6:]), f"{name}: still looking for nothing: {got[6:]}")

    app("RTTY", 133, 240, "W9XYZ", ["-f", "14080000", "USB"])


def under(out):
    """the keys and the dials while the station page is open go no further:
    the FT8 page under it has the same pick, and answers nobody"""
    def one(name, keys):
        got = run(name, f"""radio {HZ} USB
ui open FT8
wait 32000
ui touch 150 193 800
wait 1500
{keys}wait 300
{STATE}ui key EXIT
wait 300
{STATE}{PAGE}shot {name}.png
""", out)
        opened(got, 0, name, "K1ABC", hz=HZ)
        back(got, 1, name, "FT8")
        return (pathlib.Path(out) / (name + ".png")).read_bytes()

    plain = one("under_none", "")
    check(one("under_multi", "ui dial MULTI 2\nui dial MULTI 1\nui key MULTI_push\nui key MULTI_push\n") == plain,
          "MULTI turned and pushed on the station page: the FT8 page under it is not as it was")
    check(one("under_keys", "ui dial MAIN 40\nui key MENU\nui key QUICK\nui key FUNCTION\n") == plain,
          "MAIN, MENU, QUICK and FUNCTION on the station page: the FT8 page under it is not as it was")
    # over the main screen (RX HISTORY): the radio stays where it is
    got = run("under_main", f"""radio 145670000 DV
dvheard K1ABC
ui history
wait 500
ui touch 150 76 800
wait 1500
ui dial MAIN 40
ui key SCAN
wait 500
{STATE}ui key EXIT
wait 300
{STATE}""", out)
    opened(got, 0, "RX HISTORY, MAIN turned", "K1ABC", hz="145670000")
    check(got[1:2] == [{"call": "-"}], f"RX HISTORY: one EXIT does not close the station page ({got[1:2]})")


def sending(out):
    """nothing over a sender's page: with the radio sending the station page
    does not open, and says so; open, it goes as soon as a sender starts"""
    got = run("sending", f"""radio {HZ} USB
ui open FT8
wait 32000
sending on
ui touch 150 193 800
wait 300
shot station_sending.png
{STATE}{PAGE}wait 4000
shot station_sending_after.png
sending off
wait 500
ui touch 150 193 800
wait 1500
{STATE}sending on
wait 400
{STATE}{PAGE}""", out)
    back(got, 0, "FT8 row held while sending", "FT8")
    opened(got, 2, "FT8 row held, sending over", "PY2ABC")
    back(got, 3, "a sender started under the page", "FT8")

    # the card apps that send: the first EXIT leaves the app (and so stops
    # the sending) whether the page was refused, was closed, or the sender
    # started that very moment
    for name in ("RTTY", "PSK", "OLIVIA"):
        for how, script in (("refused", "sending on\nstn W1ABC\nwait 300\n"),
                            ("closed", "stn W1ABC\nwait 1500\nstn page\nsending on\nwait 400\n"),
                            ("that moment", "stn W1ABC\nwait 1500\nstn page\nsending on\n")):
            sim = SIM.parent / (name + "-sim")
            got = run(f"sending_{name}_{how.replace(' ', '_')}", f"""wait 2000
{script}{"" if how == "that moment" else STATE}ui key EXIT
wait 11000
""", out, sim, ["-f", "14080000", "USB"])
            what = f"{name}, {how}"
            if how != "refused":
                opened(got, 0, what, "W1ABC")
                got = got[1:]
            if how != "that moment":
                check(got[:1] == [{"call": "-"}], f"{what}: the page is over the sender ({got[:1]})")
                got = got[1:]
            check(got == ["left the app"], f"{what}: the first EXIT does not leave the app ({got})")


def main():
    if not SIM.exists():
        print(f"test_sim_station: {SIM} not built (python3 build.py --sim)")
        print("test_sim_station 1 checks, 1 failed")
        return 1
    with tempfile.TemporaryDirectory() as tmp:
        out = pathlib.Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else pathlib.Path(tmp)
        out.mkdir(parents=True, exist_ok=True)
        for part in (ft8, history, pages, logs, text, apps, under, sending):
            part(out)
    print(f"test_sim_station {checks} checks, {failed} failed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
