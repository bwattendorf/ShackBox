#!/usr/bin/env python3
"""LOG SEND's certificate screens in its simulator, with a card
(docs/LOGGING_DESIGN.md B5.4): the list empty, part filled and all 8 places
full, DETAILS and REMOVE, the password's keyboard, SEND's switches, and the whole LOAD of a made-up certificate as the
operator does it, touch by touch, to DONE and the .p12 deleted.
sim/scripts/app_logsend.txt has the screens that need no card.

    python3 tools/test_sim_logsend.py [--ja LANG.FNT] [OUTDIR for the pictures]

--ja: again with ui/lang/ja.txt and that font (docs/LANGUAGES.md). Each
picture is looked at by the simulator's "fit" (nothing off the screen, no
text over text, none cut off); the certificates in the store at each step are
the console's "logsend". Needs LOGSEND-sim (make -C src sim), mkfs.fat and
mtools. Prints "test_sim_logsend N checks, M failed".
"""
import argparse
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile

import test_sim_all_pages as pages

REPO = pathlib.Path(__file__).resolve().parent.parent
SIM = REPO / "src" / "build" / "sim" / "LOGSEND-sim"
checks = failed = 0


def check(ok, what):
    global checks, failed
    checks += 1
    if not ok:
        failed += 1
        print(f"test_sim_logsend: {what}")


# ui/secret_kbd.c's keys, their middles on the screen, by its three pages
PAGES = (("1234567890", "qwertyuiop", "asdfghjkl-", "zxcvbnm."),
         ("1234567890", "QWERTYUIOP", "ASDFGHJKL-", "ZXCVBNM."),
         ("!@#$%^&*()", "-_=+[]{}\\|", ";:'\",.<>/?", "`~"))


def touch(x, y, wait=300):
    return f"ui touch {x} {y}\nwait {wait}\n"


CAPITALS, SIGNS = touch(60, 248, 120), touch(150, 248, 120)  # to that page; again: small letters
ENT, SHOW_XY = touch(330, 248, 500), "419 72"


def typed(text):
    out, page = "", 0
    for ch in text:
        if ch == " ":
            out += touch(240, 248, 120)
            continue
        if not any(ch in row for row in PAGES[page]):
            to = next(p for p in range(3) if any(ch in row for row in PAGES[p]))
            out += {0: CAPITALS if page == 1 else SIGNS, 1: CAPITALS, 2: SIGNS}[to]
            page = to
        r = next(i for i, row in enumerate(PAGES[page]) if ch in row)
        out += touch(38 + 45 * PAGES[page][r].index(ch), 108 + 35 * r, 120)
    return out


LOAD_NEW = touch(430, 62)
KEY1, KEY2, KEY3 = (touch(80, y) for y in (87, 121, 156))    # a step's keys at the left
TYPE_IT = touch(80, 175)                                    # after a wrong password
RIGHT = touch(430, 62)                                      # the key at the top right
ROW1, ROW2 = touch(150, 78), touch(150, 98)                                       # the list's first
RETURN = touch(430, 247)
SEND, SEND_IT, VIEW, SIGN = touch(430, 98, 600), touch(430, 62), touch(430, 98, 600), touch(430, 133, 600)
LINK = touch(430, 168, 600)                                 # CHECK LINK
MASTER, LOTW = (touch(100, y) for y in (74, 97))             # SEND's switches


def shot(name):
    return f"echo at {name}\nfit text\nshot {name}.png\n"


# (call, entity, valid from, to, QSOs from, to, ARRL, serial, place)
CERTS = [
    ("Q0AAA", 291, "2026 3 14", "2029 3 14", "2009 5 1", "0 0 0", "Home"),
    ("Q0AAA/MM", 0, "2024 1 2", "2027 1 2", "2024 1 2", "0 0 0", "Boat"),
    ("Q1BBB", 291, "2023 1 5", "2026 1 5", "1998 7 4", "2008 12 31", "Old QTH"),
    ("Q2CCC/VE3", 1, "2026 6 1", "2029 6 1", "2020 6 1", "0 0 0", "Cottage"),
    ("Q3DDD", 339, "2026 6 1", "2029 6 1", "2020 6 1", "0 0 0", "PLACE NUMBER 15"),
    ("Q4EEE", 230, "2026 6 1", "2029 6 1", "2020 6 1", "0 0 0", "Home"),
    ("QM5FFF/QM6P", 110, "2026 6 1", "2029 6 1", "2020 6 1", "0 0 0", "Home"),
    ("Q6GGG", 6, "2026 6 1", "2029 6 1", "2020 6 1", "2025 6 1", "Home"),
]


def card(where, n, ja):
    """a card with @n made-up certificates and a made-up .p12 of the simulator's kind"""
    root = pathlib.Path(where)
    shutil.rmtree(root, ignore_errors=True)
    tq8 = root / "SHACKBOX" / "CONFIG" / "TQ8"
    tq8.mkdir(parents=True)
    (root / "IC-705").mkdir()
    for i, (call, dxcc, vf, vt, qf, qt, place) in enumerate(CERTS[:n]):
        (tq8 / f"C{i}.CRT").write_text(f"CALL {call}\nDXCC {dxcc}\nVF {vf}\nVT {vt}\nQF {qf}\nQT {qt}\nARRL {i != 2:d}\n"
                                       f"SER 01E24{i}\nPROF {place}\n")
        (tq8 / f"C{i}.SEA").write_bytes(b"SBXKSIM\0" + bytes(184))
    (root / "Q0ABC.P12").write_bytes(b"SBXFAKEP12 made-up certificate, sim only")
    (root / "REPLY.TQ6").write_bytes(b"SBXTQ6 the reply, sim only")
    if ja:
        shutil.copy(REPO / "src" / "ui" / "lang" / "ja.txt", root / "IC-705" / "LANG.TXT")
        shutil.copy(ja, root / "IC-705" / "LANG.FNT")
    return root


def run(name, n, script, out, ja, said_all=None, extra=None):
    """the script on a card of @n certificates: the counts "logsend" said"""
    tag = "ja_" if ja else ""
    script = re.sub(r"(shot |echo at )", lambda m: m[1] + tag, script)
    where = card(pathlib.Path(out) / "card", n, ja)
    for path, data in (extra or {}).items():
        (where / path).write_bytes(data)
    p = pathlib.Path(out) / f"{tag}{name}.txt"
    p.write_text("wait 1500\n" + script)
    r = subprocess.run([str(SIM), "-v", *(["-l"] if ja else []), "-c", str(where), "-o", str(out), str(p)], cwd=REPO,
                       capture_output=True, text=True, timeout=900, errors="replace")
    text = r.stdout + r.stderr
    if said_all is not None:
        said_all["text"] = text
    shutil.rmtree(where, ignore_errors=True)
    check(r.returncode == 0, f"{tag}{name}: simulator exit status {r.returncode}: {r.stderr[-300:]}")
    check(not ja or "English shown" not in text, f"{tag}{name}: the translation was not used")
    said = re.findall(r"^at (\S+)$\n((?:(?!at ).*\n)*)", text, re.M)
    want = re.findall(r"^shot (\S+)", script, re.M)
    check(len(said) == len(want), f"{tag}{name}: each picture's layout looked at")
    for at, lines in said:
        bad = re.findall(r"^fit: (?:off screen|over text|too wide|cut off).*(?:\n^fit:   and .*)?", lines, re.M)
        check(re.search(r"^fit: \d+ faults$", lines, re.M) and not bad, f"{at} laid out: {'; '.join(bad)}")
    for png in want:
        _, _, rows = pages.png_read(str(pathlib.Path(out) / png))
        check(not pages.blank(rows, pages.W), f"{png} is blank")
    return [int(c) for c in re.findall(r"LOG SEND: (\d+) certificates? loaded", text)]


def all_of_it(out, ja):
    # the list: none, some, all 8 (no LOAD NEW then)
    got = run("list0", 0, shot("ls_list_empty") + "logsend\n", out, ja)
    check(got == [0], f"empty: {got}")
    got = run("list3", 3, shot("ls_list_part") + "logsend\n" + ROW1 + shot("ls_details") + RIGHT + shot("ls_remove") +
              "logsend\n" + RIGHT + shot("ls_removed") + "logsend\n", out, ja)
    check(got == [3, 3, 2], f"REMOVE asks once more, then removes: {got}")
    got = run("list8", 8, shot("ls_list_full") + LOAD_NEW + shot("ls_list_full_no_load") + "logsend\n", out, ja)
    check(got == [8], f"full: {got}")

    # HELP, and TQSL's answer picked instead of the .p12
    run("help", 0, LOAD_NEW + touch(430, 211) + shot("ls_help") + RETURN + KEY1 + ROW2 + shot("ls_not_p12"), out, ja)

    # a certificate the ARRL did not issue: said before it is loaded; one on the card whose record can not be read
    got = run("test", 0, LOAD_NEW + KEY1 + ROW2 + typed("Test/1234") + ENT + shot("ls_confirm_test"), out, ja, extra={
        "R0ABC.P12": b"SBXFAKEP12 made-up certificate, sim only TEST"})
    got = run("list_test", 3, touch(150, 118) + shot("ls_details_test"), out, ja)
    got = run("damaged", 1, shot("ls_list_damaged") + ROW2 + shot("ls_details_damaged") + RIGHT + shot("ls_remove_damaged") +
              RIGHT + shot("ls_removed_damaged") + "logsend\n", out, ja, extra={
        "SHACKBOX/CONFIG/TQ8/C1.CRT": b"?" * 40, "SHACKBOX/CONFIG/TQ8/C1.SEA": b"SBXKSIM\0" + bytes(184),
        "SHACKBOX/CONFIG/TQ8/C5.CRT": b"CALL Q9ZZZ\n", "SHACKBOX/CONFIG/TQ8/C5.DER": b"0" * 300})
    check(got == [1], f"the damaged one removed, the cut removal's rests not listed: {got}")

    # the date (the GPS's): a certificate that is over, or not valid yet, has no YES
    for day, name in ("2030-01-02", "ls_expired"), ("2026-02-01", "ls_not_yet"):
        got = run(name, 0, f"utc {day} 12:00:00\nwait 1500\n" + LOAD_NEW + KEY1 + ROW1 + typed("Test/1234") + ENT +
                  shot(name) + RIGHT + shot(name + "_still") + "logsend\n", out, ja)
        a, b = (pathlib.Path(out) / f"{'ja_' if ja else ''}{name}{x}.png" for x in ("", "_still"))
        check(got == [0] and a.read_bytes() == b.read_bytes(), f"{name}: refused, no key goes on")

    # every page of the password's keys; SHOW shows it only while it is held
    run("keys", 0, LOAD_NEW + KEY1 + ROW1 + typed("Test-12") + shot("ls_keys_small") + CAPITALS + shot("ls_keys_capital") +
        SIGNS + touch(38, 108, 120) + shot("ls_keys_signs") +
        f"ui touch down {SHOW_XY}\nwait 500\n" + shot("ls_keys_show_held") + f"ui touch up {SHOW_XY}\nwait 500\n" +
        shot("ls_keys_show_over"),
        out, ja)
    a, b, c = (pages.png_read(str(pathlib.Path(out) / f"{'ja_' if ja else ''}ls_keys_{n}.png"))[2][24:]    # under the clock
               for n in ("signs", "show_held", "show_over"))
    check(a != b and a == c, "SHOW: the password in sight while it is held, and no longer")

    # SEND: what is sent and to whom, then every switch OFF until it is touched
    run("send", 3, SEND + shot("ls_send_first") + RIGHT + shot("ls_send_off") + SEND_IT + shot("ls_send_says_off") +
        MASTER + LOTW + shot("ls_send_on") + SEND_IT + shot("ls_send_nothing") + SIGN + shot("ls_sign_nothing") +
        LINK + shot("ls_link_no_wifi") +
        VIEW + shot("ls_send_list") + RETURN + RETURN + SEND + shot("ls_send_again"), out, ja)

    # what the simulator's own made-up log has of it: the signed files that wait, and the words of each end
    run("files", 3, "".join(f"logsend demo {k}\nwait 400\n" + shot(f"ls_{name}") for k, name in
                            (("p", "send_refused"), ("u", "send_not_checked"), ("m", "send_files"), ("n", "send_mark"),
                             ("o", "signing"), ("x", "sending"), ("v", "send_held"),
                             ("k", "link"), ("y", "link_yes"), ("i", "link_list"), ("j", "link_off"),
                             ("z", "link_not_taken"), ("a", "send_test"), ("e", "send_changed"),
                             ("t", "done_old_kept"), ("g", "not_the_keys"))) +
        "logsend demo m\nwait 400\n" + touch(150, 102) + shot("ls_send_files_gone"), out, ja)

    # QRZ, eQSL, Club Log, HamQTH and Wavelog, as the operator comes there: all OFF, nothing typed, nothing sent
    run("svc", 3, SEND + RIGHT + touch(100, 120, 600) + shot("ls_svc_off") + SEND_IT + shot("ls_svc_says_off") +
        "".join(touch(100, 77 + 23 * i, 600) + shot(f"ls_svc_{n}_new") + RETURN
                for i, n in enumerate(("qrz", "eqsl", "clublog", "hamqth", "wavelog"))), out, ja)
    # ... with made-up logins and ends
    run("svc_demo", 3, "".join(f"logsend demo {k}\nwait 400\n" + shot(f"ls_{name}") for k, name in enumerate(
        ("svc_first", "svc_on", "svc_said", "svc_one", "svc_one_said", "svc_held", "svc_needs_key", "svc_login_typed",
         "svc_forget", "svc_login"))), out, ja)

    # six keys on SEND's page: each is where it is seen, the last above the return key
    said = {}
    run("six", 3, "logsend demo j\nwait 400\n" + touch(430, 211, 1500), out, ja, said)
    check(re.search(r"^app EXIT:.*page 9\b", said["text"], re.M), "WLAN SET, the sixth key, goes to SET's page")
    run("five", 3, "logsend demo j\nwait 400\n" + touch(430, 181, 600) + shot("ls_six_files"), out, ja, said)
    check("app EXIT:" not in said["text"], "FILES, the fifth, stays in the app")

    # the whole LOAD, to DONE, and the .p12 off the card
    got = run("load", 1,
              LOAD_NEW + shot("ls_load") + KEY2 + shot("ls_load_no_web") + KEY1 + shot("ls_card") +
              ROW1 + shot("ls_password") + typed("Wrong!") + shot("ls_password_typed") + ENT + shot("ls_password_wrong") +
              TYPE_IT + typed("Test/1234") + ENT + shot("ls_confirm") + RIGHT +
              shot("ls_place") + touch(430, 88, 800) + shot("ls_protect") + KEY2 + shot("ls_protect_pin") + KEY3 +
              shot("ls_protect_short") + KEY1 + typed("four plain words 73") + ENT + shot("ls_protect_again") +
              typed("four plain words 74") + ENT + shot("ls_protect_differ") + KEY1 + typed("four plain words 73") + ENT +
              typed("four plain words 73") + ENT + "wait 500\n" + shot("ls_done") + "logsend\n" + touch(100, 184, 800) + shot("ls_done_deleted") +
              "logsend\n", out, ja)
    check(got == [2, 2], f"loaded: {got}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--ja", metavar="LANG.FNT")
    ap.add_argument("out", nargs="?")
    a = ap.parse_args()
    if not SIM.exists():
        sys.exit(f"test_sim_logsend: no simulator ({SIM}): make -C src sim")
    with tempfile.TemporaryDirectory() as tmp:
        out = pathlib.Path(a.out or tmp).resolve()
        out.mkdir(parents=True, exist_ok=True)
        all_of_it(out, None)
        if a.ja:
            all_of_it(out, pathlib.Path(a.ja).resolve())
    print(f"test_sim_logsend {checks} checks, {failed} failed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
