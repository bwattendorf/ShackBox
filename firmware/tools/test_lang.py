#!/usr/bin/env python3
"""tools/lang.py: the English table's generator, the English file a
translation starts from, and the checker, with the firmware's rules
(src/ui/lang.c; tests/test_lang.c checks the same cases there)."""
import contextlib
import io
import os
import re
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import lang  # noqa: E402

checks = failed = 0


def ok(cond, what):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("FAILED: " + what)


ENGLISH = {"LANG_NAME": "English", "A_COUNT": "%d of %s", "A_MB": "%lu.%02lu MB", "A_PC": "50%",
           "A_TWO": "two\nlines"}


def read(text):
    return lang.read(text if isinstance(text, bytes) else text.encode(), ENGLISH)


def formats():
    sig = lang.fmt_sig
    ok(sig("no conversions") == [], "no conversions")
    ok(sig("%d of %s") == ["d", "s"], "%d of %s")
    ok(sig("%5d") == sig("%-3d") == ["d"], "widths and flags do not count")
    ok(sig("%lu.%02lu MB") == ["lu", "lu"], "lengths")
    ok(sig("100%%") == [] and sig("%%%s") == ["s"], "%% is text")
    ok(sig("50%") == sig("50 %") == ["!"], "a plain %")
    ok(sig("%*d") == ["*", "d"] and sig("%.*s") == ["*", "s"], "* widths")
    ok(sig("%d") != sig("%ld") and sig("%d") != sig("%u"), "types differ")
    ok(sig("%n") == ["!"], "%n is no conversion")
    ok(sig("%s %s") != sig("%s"), "counts differ")


def reading():
    r = read("# Japanese\nLANG_NAME=\u65e5\u672c\u8a9e\n")
    ok(r.entries == {"LANG_NAME": "\u65e5\u672c\u8a9e"} and not r.bad and r.used_by_radio, "a good file")
    r = read("\ufeff# c\r\n  LANG_NAME =  Nihongo \r\n")
    ok(r.entries.get("LANG_NAME") == "  Nihongo ", "BOM, CR LF, spaces kept in the text")
    ok(read("LANG_NAME=last line").entries.get("LANG_NAME") == "last line", "no end of line at the end")
    ok(read("A_TWO=a\\nb\\\\c\n").entries.get("A_TWO") == "a\nb\\c", "\\n and \\\\")
    r = read("LANG_NAME=one\nLANG_NAME=two\n")
    ok(r.entries["LANG_NAME"] == "one" and r.bad[0][0] == 2, "the first of two kept")
    r = read("LANG_NAME=\n")
    ok(not r.entries and not r.bad and not r.used_by_radio and "no translated" in r.why_not(),
       "KEY= alone: English, and a file with nothing in it is not used")
    r = read("NO_SUCH=x\nLANG_NAME=y\n")
    ok(r.unknown == ["NO_SUCH"] and r.used_by_radio, "an unknown key skipped")
    r = read("NO_SUCH=x\nNOR_THIS=z\nLANG_NAME=y\n")
    ok(not r.used_by_radio and "more bad" in r.why_not(), "more bad lines than good: not used")
    for bad, why in (("LANG_NAME=a\\tb", "\\"), ("LANG_NAME=a\tb", "control"), ("LANG_NAME=%s", "conversions"),
                     ("A_COUNT=%s of %d", "conversions"), ("A_COUNT=%d", "conversions"),
                     ("A_MB=%u.%02u MB", "conversions"), ("A_PC=50%d", "conversions"),
                     ("lang_name=x", "KEY=text"), ("=x", "KEY=text"), ("no equals", "KEY=text"),
                     ("A" * 41 + "=x", "too long")):
        r = read(bad + "\n")
        ok(len(r.bad) == 1 and why in r.bad[0][1] and not r.entries, "%r: %s" % (bad, why))
    r = read(b"LANG_NAME=\xe6\x97\n")
    ok(r.bad and "UTF-8" in r.bad[0][1], "cut in a character")
    ok(read("A_COUNT=%5d / %-3s\n").entries, "widths may change")
    ok(read("A_PC=50 %\n").entries, "a plain % for a plain %")
    r = read(b"LANG_NAME=y\n\0\n")
    ok(not r.used_by_radio and "NUL" in r.why_not(), "a NUL byte: not used")
    line = "LANG_NAME=" + "x" * (lang.LINE_MAX - 10)
    ok(read(line + "\n").entries, "a line of LINE_MAX bytes")
    r = read(line + "x\nLANG_NAME=ok\n")
    ok(r.bad[0][0] == 1 and "too long" in r.bad[0][1] and r.entries["LANG_NAME"] == "ok",
       "a longer line skipped, the next read")
    ok(read(line + "\r\n").bad, "the CR counts in the length (as on the radio)")
    # the radio's room
    over = lang.ARENA // 401 + 8        # 8 strings more than fit (as test_lang.c's arena_full)
    big = {"K%d" % i: "e" for i in range(over)}
    text = "".join("K%d=%s\n" % (i, "y" * 400) for i in range(over))
    r = lang.read(text.encode(), big)
    ok(r.used <= lang.ARENA and r.bad and "no room" in r.bad[0][1], "past the radio's room: skipped")
    ok(len(r.entries) == lang.ARENA // 401, "as many as fit")


def generator():
    table = [("B_KEY", 'say "hi"\\now'), ("A_KEY", "%d of %s"), ("C_KEY", "say \"hi\"\\now"),
             ("D_KEY", "what??!"), ("E_KEY", "two\nlines")]
    h, c, size = lang.generate(table, 1 + len(table), False)
    ok("STR_NONE,\n    STR_B_KEY,\n    STR_A_KEY," in h and h.index("    STR_N\n") > h.index("STR_E_KEY,"), "ids in the file's order")
    ok("#define STR_N_BASE %d" % (1 + len(table)) in h, "STR_N_BASE: STR_NONE and the base keys")
    ok("const unsigned lang_str_n = STR_N;" in c, "a card app's table (str_en.c) is the whole one")
    _, bc, _ = lang.generate(table, 3, True)
    ok("const unsigned lang_str_n = STR_N_BASE;" in bc, "ShackBox's table (str_en_base.c) is the base one")
    ok('#define STR_B_KEY_EN "say \\"hi\\"\\\\now"' in h, "quotes and backslashes in C")
    ok('#define STR_D_KEY_EN "what?""?!"' in h, "no trigraphs")
    ok('#define STR_E_KEY_EN "two\\nlines"' in h, "a new line")
    ok(c.count('"say \\"hi\\"\\\\now"') == 1, "the same text kept once")
    ok(size == 1 + len('say "hi"\\now') + 1 + len("%d of %s") + 1 + len("what??!") + 1 + len("two\nlines") + 1,
       "the pool's size")
    hashes = [lang.fnv1a(k) for k, _ in table]
    ok(all(c.index("0x%08x" % hashes[i]) < c.index("0x%08x" % hashes[i + 1]) for i in range(len(hashes) - 1)),
       "the hashes in id order")
    ok("lang_key_id" not in c, "no id table: the hashes are in id order")
    ok(lang.fnv1a("LANG_NAME") == 0xe1fd645d, "FNV-1a as lang.c's")

    with tempfile.TemporaryDirectory() as d:
        def en(text):
            p = os.path.join(d, "en.txt")
            with open(p, "wb") as f:
                f.write(text.encode())
            return p
        ok(lang.load_english(en("# c\nA=x\nB=two\\nlines\n")) == [("A", "x"), ("B", "two\nlines")],
           "the English read")
        for bad in ("A=x\nA=y\n", "A=\n", "a=x\n", "A=bad \\t\n", "A=" + "x" * 400 + "\n", "B" * 41 + "=x\n"):
            try:
                lang.load_english(en(bad))
                ok(False, "English refused: %r" % bad[:30])
            except ValueError:
                ok(True, "")
        real = lang.fnv1a
        lang.fnv1a = lambda k: 7
        try:
            lang.load_english(en("A=x\nB=y\n"))
            ok(False, "two keys with one hash refused")
        except ValueError as e:
            ok("same hash" in str(e), "two keys with one hash refused")
        finally:
            lang.fnv1a = real


def apps():
    """ShackBox's own table: the card apps' texts out, every id, hash and
    other text as before; and no source of ShackBox's uses an app's words"""
    table = lang.load_english()
    pre = lang.load_apps()
    base = lang.base_table([("A_X", "x"), ("APP_Y", "why"), ("APPLE", "z")], ["APP_"])
    ok(base == [("A_X", "x"), ("APP_Y", ""), ("APPLE", "z")], "an app's texts out, the ids kept")
    _, c, _ = lang.generate(base, 1 + len(base), True)
    ok('"why"' not in c and '"z"' in c and "0x%08x" % lang.fnv1a("APP_Y") in c, "its text gone, its hash there")
    # the real table: every card app's id sorts after STR_N_BASE, so
    # ShackBox's loaded table (STR_N_BASE slots) covers only the base ids
    ids, base_n = {}, None
    with open(os.path.join(lang.REPO, "src", "ui", "str_id.h"), encoding="utf-8") as f:
        v = 0
        inenum = False
        for line in f:
            s = line.strip()
            if s == "enum str_id {":
                inenum = True
            elif inenum and s == "STR_NONE,":
                v = 0
            elif inenum and re.match(r"STR_[A-Z0-9_]+,$", s):
                v += 1
                ids[s[:-1]] = v
            elif inenum and s == "STR_N":
                inenum = False
            m = re.match(r"#define STR_N_BASE (\d+)", s)
            if m:
                base_n = int(m.group(1))
    want = 1 + sum(1 for k in ids if not k.startswith(tuple("STR_" + p for p in pre)))
    ok(base_n == want, "STR_N_BASE counts STR_NONE and every base key (%d)" % want)
    app = [k for k in ids if k.startswith(tuple("STR_" + p for p in pre))]
    ok(app and all(ids[k] >= base_n for k in app), "every card app's id is at or past STR_N_BASE")
    ok(all(ids[k] < base_n for k in ids if k not in app), "every base id is below STR_N_BASE")
    with tempfile.TemporaryDirectory() as d:
        p = os.path.join(d, "apps.txt")
        for bad in ("SAT\n", "SAT_\n", "sat_ SAT\n", "SAT_ SAT\nSAT_ SAT\n", "SAT_ SAT X\n"):
            with open(p, "w") as f:
                f.write(bad)
            try:
                lang.load_apps(p)
                ok(False, "apps.txt refused: %r" % bad)
            except ValueError:
                ok(True, "")
        with open(p, "w") as f:
            f.write("# c\n\nSAT_ SAT  # its page\n")
        ok(lang.load_apps(p) == ["SAT_"], "apps.txt read")
    src = os.path.join(lang.REPO, "src")
    if not pre:
        return
    used = re.compile(r"\bSTR_(?:%s)[A-Z0-9_]*" % "|".join(pre))
    seen = 0
    # app/'s files that only a card app links (apps/pages.mk and JS8.BIN's JS8_SRC, not in APP_SRC)
    with open(os.path.join(src, "Makefile"), encoding="utf-8") as f:
        mk = f.read()
    shack, js8 = (set(re.findall(r"\bapp/\w+", " ".join(re.findall(r"^%s\s*[:+]?=((?:.*\\\n)*.*)" % v, mk, re.M))))
                  for v in ("APP_SRC", "JS8_SRC"))
    with open(os.path.join(src, "apps", "pages.mk"), encoding="utf-8") as f:
        theirs = (set(re.findall(r"\bapp/\w+", f.read())) | js8) - shack
    ok("app/js8_dict" in js8 and "app/js8_dict" not in shack, "JS8.BIN's own files told apart")
    ok("app/main" in shack and "app/hell_ui" in theirs, "the files of APP.BIN and of the apps told apart")
    for where, _, names in os.walk(src):
        rel = os.path.relpath(where, src).replace(os.sep, "/")
        if rel.split("/")[0] in ("apps", "tests", "sim", "build"):
            continue
        for n in names:
            if n.endswith((".c", ".h")) and n not in ("str_id.h", "str_en.c", "str_en_base.c") \
                    and "%s/%s" % (rel, n.rsplit(".", 1)[0]) not in theirs:
                seen += 1
                with open(os.path.join(where, n), encoding="utf-8", errors="replace") as f:
                    m = used.search(f.read())
                ok(m is None, "%s/%s shows %s, an app's text that ShackBox does not have" % (rel, n, m and m.group(0)))
    ok(seen > 200, "ShackBox's sources read: %d" % seen)


def round_trip():
    table = lang.load_english()
    english = dict(table)
    text = lang.english_file(table)
    r = lang.read(text.encode(), english)
    ok(not r.bad and set(r.entries) == set(english) and all(r.entries[k] == english[k] for k in english),
       "the English file read back: every key, the same text")
    ok(all(len(line.encode()) <= lang.LINE_MAX for line in text.split("\n")), "its lines fit the radio's")
    with contextlib.redirect_stdout(io.StringIO()) as out:
        ok(lang.cmd_gen(True) == 0, "src/ui/str_id.h, str_en.c and lang/str_en_base.c are what gen makes")
    with tempfile.TemporaryDirectory() as d:
        p = os.path.join(d, "LANG.TXT")
        k = table[0][0]
        with open(p, "w", encoding="utf-8") as f:
            f.write("%s=x\nNOT_A_KEY=y\n" % k)
        with contextlib.redirect_stdout(io.StringIO()) as out:
            status = lang.cmd_check(p)
        said = out.getvalue()
        ok(status == 1 and "NOT_A_KEY" in said and ":2:" in said, "check names an unknown key and its line")
        ok(len(table) == 1 or "not translated" in said, "check lists the keys left in English")
        with open(p, "w", encoding="utf-8") as f:
            f.write(text)
        with contextlib.redirect_stdout(io.StringIO()):
            ok(lang.cmd_check(p) == 0, "the English file passes check")


def limits():
    with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "src", "ui", "lang.h")) as f:
        h = f.read()

    def define(name):
        m = re.search(r"#define %s +\(?(\d+)(?: \* (\d+))?" % name, h)
        return int(m.group(1)) * int(m.group(2) or 1) if m else None
    ok(define("LANG_LINE_MAX") == lang.LINE_MAX, "LINE_MAX is lang.h's")
    ok(define("LANG_KEY_MAX") == lang.KEY_MAX, "KEY_MAX is lang.h's")
    ok(define("LANG_ARENA") == lang.ARENA, "ARENA is lang.h's")


def main():
    limits()
    formats()
    reading()
    generator()
    apps()
    round_trip()
    print("test_lang.py: %d checks, %d failed" % (checks, failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
