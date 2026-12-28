#!/usr/bin/env python3
"""The screen's words (docs/LANGUAGES.md): the English table and the
translation files.

    python3 tools/lang.py gen             src/ui/str_id.h and src/ui/str_en.c
                                          from src/ui/lang/en.txt
                                          and src/ui/lang/str_en_base.c, ShackBox's
                                          own: the texts of the card apps
                                          (src/ui/lang/apps.txt) left out of it
    python3 tools/lang.py gen --check     1 failed if they are not what gen makes
    python3 tools/lang.py en OUT.TXT      the English file, a translator's start
    python3 tools/lang.py check FILE.TXT  a translation checked as the radio
                                          reads it, and for keys it lacks

A language file is UTF-8 text, one KEY=text a line; a line starting with
# is a comment, blank lines are skipped. In the text \\n is a new line and
\\\\ a backslash; nothing else is changed (spaces at either end count). A
key the firmware does not have, a line that is too long, text that is not
UTF-8, a control character, or a text whose printf conversions (%d, %s,
%lu ...) are not the English's in the same order: that line is skipped
and the English shown for its key. A file with a NUL byte, more bad lines
than good ones, or no good line is not used at all. KEY= (no text) means
the English. These are the firmware's rules (src/ui/lang.c), kept the same
here; tools/test_lang.py checks both against the same files.
"""
import os
import re
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(REPO, "src", "ui", "lang", "en.txt")
OUT_H = os.path.join(REPO, "src", "ui", "str_id.h")
OUT_C = os.path.join(REPO, "src", "ui", "str_en.c")
OUT_BASE = os.path.join(REPO, "src", "ui", "lang", "str_en_base.c")
APPS = os.path.join(REPO, "src", "ui", "lang", "apps.txt")

LINE_MAX = 480          # lang.h LANG_LINE_MAX: a line's bytes, its end not counted
KEY_MAX = 40            # lang.h LANG_KEY_MAX
ARENA = 144 * 1024      # lang.h LANG_ARENA: the translation's text, each string's NUL counted
BASE_TABLE = 11 * 1024  # lang.h LANG_BASE_TABLE_MAX: ShackBox's own table
EN_LINE_MAX = 300       # an English line, so a translation has room to be longer

KEY = re.compile(r"[A-Z0-9_]+")
CONV = re.compile(rb"%%|%([-+ #0]*)(\*|[0-9]*)(?:\.(\*|[0-9]*))?((?:[hlzjtL]){0,2})([diouxXeEfgGcsp])?")


def fnv1a(key):
    h = 2166136261
    for b in key.encode():
        h = ((h ^ b) * 16777619) & 0xFFFFFFFF
    return h


def fmt_sig(text):
    """the printf arguments @text (bytes or str) takes, as lang.c's
    next_conv() lists them: '*' for a * width or precision, then the length
    and conversion; '!' for a % that starts no conversion"""
    if isinstance(text, str):
        text = text.encode()
    sig, i = [], 0
    while True:
        j = text.find(b"%", i)
        if j < 0:
            return sig
        if text[j + 1:j + 2] == b"%":
            i = j + 2
            continue
        m = CONV.match(text, j)
        if not m or not m.group(5):
            sig.append("!")
            i = j + 1
            continue
        if m.group(2) == b"*":
            sig.append("*")
        if m.group(3) == b"*":
            sig.append("*")
        sig.append((m.group(4) + m.group(5)).decode())
        i = m.end()


def unescape(t):
    """@t (bytes) with \\n and \\\\ undone; None if it has another \\"""
    out, i = bytearray(), 0
    while i < len(t):
        c = t[i:i + 1]
        if c == b"\\":
            n = t[i + 1:i + 2]
            if n == b"n":
                out += b"\n"
            elif n == b"\\":
                out += b"\\"
            else:
                return None
            i += 2
            continue
        out += c
        i += 1
    return bytes(out)


def escape(t):
    return t.replace("\\", "\\\\").replace("\n", "\\n")


def utf8_ok(b):
    try:
        b.decode("utf-8", errors="strict")
        return True
    except UnicodeDecodeError:
        return False


class Result:
    def __init__(self):
        self.entries = {}       # key -> text (str), the lines taken
        self.bad = []           # (line, why)
        self.unknown = []       # keys not in the English
        self.used = 0           # the radio's arena bytes
        self.nul = False

    @property
    def used_by_radio(self):
        return not self.nul and self.entries and len(self.bad) <= len(self.entries)

    def why_not(self):
        if self.nul:
            return "a NUL byte: not a text file"
        if not self.entries and not self.bad:
            return "no translated strings in it"
        if len(self.bad) > len(self.entries):
            return "more bad lines (%d) than good (%d)" % (len(self.bad), len(self.entries))
        return ""


def read(data, english):
    """@data (bytes) as the radio reads it, against @english (key -> text):
    a Result"""
    r = Result()
    if b"\0" in data:
        r.nul = True
    lines = data.split(b"\n")
    for no, raw in enumerate(lines, 1):
        raw = raw.replace(b"\0", b"")
        if no == len(lines) and not raw:
            break
        if len(raw) > LINE_MAX:
            r.bad.append((no, "the line is too long (%d bytes, at most %d)" % (len(raw), LINE_MAX)))
            continue
        if raw.endswith(b"\r"):
            raw = raw[:-1]
        if no == 1 and raw.startswith(b"\xef\xbb\xbf"):
            raw = raw[3:]
        s = raw.lstrip(b" \t")
        if not s or s.startswith(b"#"):
            continue
        if not utf8_ok(s):
            r.bad.append((no, "not UTF-8 text"))
            continue
        m = re.match(rb"([A-Z0-9_]*)[ \t]*=", s)
        if not m or not m.group(1):
            r.bad.append((no, "not KEY=text"))
            continue
        key = m.group(1).decode()
        if len(key) > KEY_MAX:
            r.bad.append((no, "the key is too long"))
            continue
        if key not in english:
            r.unknown.append(key)
            r.bad.append((no, "%s: a key this firmware does not have" % key))
            continue
        if key in r.entries:
            r.bad.append((no, "%s: the key again (the first kept)" % key))
            continue
        t = s[m.end():]
        if any(c < 0x20 for c in t):
            r.bad.append((no, "%s: a control character (write \\n for a new line)" % key))
            continue
        u = unescape(t)
        if u is None:
            r.bad.append((no, "%s: a \\ that is not \\n or \\\\" % key))
            continue
        if not u:
            continue                    # KEY= : the English
        if fmt_sig(u) != fmt_sig(english[key]):
            r.bad.append((no, "%s: its %% conversions %s differ from the English's %s"
                          % (key, fmt_sig(u), fmt_sig(english[key]))))
            continue
        if r.used + len(u) + 1 > ARENA:
            r.bad.append((no, "%s: no room left for the text (the radio keeps %d bytes)" % (key, ARENA)))
            continue
        r.used += len(u) + 1
        r.entries[key] = u.decode()
    return r


def load_english(path=SRC):
    """the English table: [(key, text)] in the file's order; a problem
    raises ValueError"""
    with open(path, "rb") as f:
        data = f.read()
    out, seen = [], set()
    for no, raw in enumerate(data.split(b"\n"), 1):
        raw = raw.rstrip(b"\r")
        if not raw.strip() or raw.lstrip().startswith(b"#"):
            continue
        m = re.match(rb"([A-Z0-9_]+)=(.*)$", raw, re.S)
        if not m:
            raise ValueError("%s:%d: not KEY=text" % (path, no))
        key = m.group(1).decode()
        if len(key) > KEY_MAX:
            raise ValueError("%s:%d: %s: the key is over %d characters" % (path, no, key, KEY_MAX))
        if key in seen:
            raise ValueError("%s:%d: %s twice" % (path, no, key))
        if len(raw) > EN_LINE_MAX:
            raise ValueError("%s:%d: %s: the line is over %d bytes" % (path, no, key, EN_LINE_MAX))
        t = unescape(m.group(2))
        if t is None or not t or not utf8_ok(t) or any(c < 0x20 and c != 10 for c in t):
            raise ValueError("%s:%d: %s: empty, or a bad \\ or character" % (path, no, key))
        seen.add(key)
        out.append((key, t.decode()))
    hashes = {}
    for k, _ in out:
        h = fnv1a(k)
        if h in hashes:
            raise ValueError("%s and %s have the same hash: rename one" % (hashes[h], k))
        hashes[h] = k
    return out


def c_literal(t):
    s = '"'
    for ch in t:
        if ch == "\\":
            s += "\\\\"
        elif ch == '"':
            s += '\\"'
        elif ch == "\n":
            s += "\\n"
        elif ord(ch) < 0x20:
            s += "\\%03o" % ord(ch)
        else:
            s += ch
    s += '"'
    # a ? before another ? could make a trigraph: break the literal there
    return s.replace("??", '?""?')


def load_apps(path=APPS):
    """the card apps' key prefixes: [prefix], one "PREFIX_ APP" a line"""
    out = []
    with open(path, encoding="utf-8") as f:
        for no, line in enumerate(f, 1):
            line = line.split("#")[0].split()
            if not line:
                continue
            if len(line) != 2 or not re.fullmatch(r"[A-Z0-9_]+_", line[0]) or line[0] in out:
                raise ValueError("%s:%d: not PREFIX_ APP" % (path, no))
            out.append(line[0])
    return out


def base_table(table, apps):
    """ShackBox's own table: an app's text empty, its id kept"""
    return [(k, "" if k.startswith(tuple(apps)) else t) for k, t in table]


def generate(table, base_n, is_base):
    """@table is already base-first then app (cmd_gen partitions it). @base_n
    is the number of ids in the base region (STR_NONE plus every key that is
    not a card app's, which come first), so STR_N_BASE = @base_n; the loaded
    translation table in ShackBox's APP.BIN has that many slots, the whole
    one (STR_N) in a card app. @is_base picks which lang_str_n the str_en
    file sets (docs/LANGUAGES.md)."""
    n = len(table)
    h = ["/* The screen's words' ids (lang.h): made by tools/lang.py gen from",
         " * ui/lang/en.txt. Do not edit; change en.txt and run it again. */",
         "#ifndef STR_ID_H", "#define STR_ID_H", "",
         "/* STR_NONE: no string (\"\"), for a table's gaps; not in a language file */",
         "enum str_id {", "    STR_NONE,"]
    h += ["    STR_%s," % k for k, _ in table]
    h += ["    STR_N", "};", "",
          "/* the card apps' words (lang/apps.txt) sort after the base ones, so the",
          " * base ids are 0..STR_N_BASE-1 and the apps' STR_N_BASE..STR_N-1.",
          " * ShackBox's APP.BIN keeps a translation table of only STR_N_BASE slots",
          " * (lang.h LANG_MEM, lang_str_n); a card app keeps the whole STR_N. */",
          "#define STR_N_BASE %d" % base_n, "",
          "/* the English, for gcc's format checks (tr() in lang.h); not stored */"]
    h += ['#define STR_NONE_EN ""']
    h += ["#define STR_%s_EN %s" % (k, c_literal(t)) for k, t in table]
    h += ["", "/* the keys' names, for the host tests only (not in the firmware) */",
          "#ifdef LANG_KEY_NAMES", "static const char *const lang_key_names[STR_N] = {", '    "",']
    h += ['    "%s",' % k for k, _ in table]
    h += ["};", "#endif", "", "#endif", ""]

    pool, at, where = [""], [0], {"": 0}
    off = 1
    for k, t in table:
        if t not in where:              # the same text once
            where[t] = off
            pool.append(t)
            off += len(t.encode()) + 1
        at.append(where[t])
    if is_base and off > 0xFFFF:
        raise ValueError("ShackBox's own English is over 64 KB: its lang_en_at needs 32 bits")
    c = ["/* The built-in English (lang.h): made by tools/lang.py gen from",
         " * ui/lang/en.txt. Do not edit; change en.txt and run it again. */",
         '#include "lang.h"', "",
         "/* %d strings, %d bytes (the same text kept once) */" % (n, off),
         "const char lang_en_pool[] ="]
    c += ["    %s \"\\0\"" % c_literal(t) for t in pool]
    c[-1] += ";"
    # 16 bits in ShackBox's own (2 bytes a string of its RAM); the whole
    # table, a card app's, passed 64 KB of text on 2026-12-26
    c += ["", "static const uint%d_t lang_en_at[STR_N] = {" % (16 if is_base else 32)]
    c += ["    " + ", ".join(str(a) for a in at[i:i + 12]) + "," for i in range(0, n + 1, 12)]
    hashes = [fnv1a(k) for k, _ in table]
    c += ["};", "uint32_t lang_en_off(unsigned id) { return lang_en_at[id]; }",
          "", "/* the keys' FNV-1a hashes, in id order from 1 (STR_NONE has none) */",
          "const uint32_t lang_key_hash[STR_N - 1] = {"]
    c += ["    " + ", ".join("0x%08x" % k for k in hashes[i:i + 8]) + "," for i in range(0, n, 8)]
    c += ["};", "",
          "/* the slots a loaded translation's table needs (lang.h LANG_MEM): the",
          " * base ids for ShackBox's own table, the whole table for a card app,",
          " * so the one is small though the apps' words are in the shared file */",
          "const unsigned lang_str_n = %s;" % ("STR_N_BASE" if is_base else "STR_N"), ""]
    return "\n".join(h), "\n".join(c), off


def english_file(table):
    out = ["# ShackBox's screen text in English: the start of a translation",
           "# (docs/LANGUAGES.md). One KEY=text a line; keep the key, change the",
           "# text. \\n is a new line, \\\\ a backslash; keep every % conversion",
           "# (%d, %s, %lu ...) in the same order. A line you leave out, or",
           "# KEY= with no text, shows the English.",
           ""]
    out += ["%s=%s" % (k, escape(t)) for k, t in table]
    return "\n".join(out) + "\n"


def cmd_gen(check):
    table = load_english()
    apps = load_apps()
    for a in apps:
        if not any(k.startswith(a) for k, _ in table):
            raise ValueError("%s: no key starts with %s" % (APPS, a))
    # the card apps' keys sort after the base ones, each group in en.txt
    # order, so the base ids are a block 0..STR_N_BASE-1 (lang.c's loaded
    # table in ShackBox's APP.BIN covers just those). en.txt and apps.txt
    # stay append-only; gen sorts the keys, so other branches' new keys fall
    # into place without a conflict here.
    pref = tuple(apps)
    base_keys = [kt for kt in table if not kt[0].startswith(pref)]
    app_keys = [kt for kt in table if kt[0].startswith(pref)]
    table = base_keys + app_keys
    base_n = 1 + len(base_keys)         # STR_NONE and the base keys
    h, c, size = generate(table, base_n, False)
    _, base, base_size = generate(base_table(table, apps), base_n, True)
    files = ((OUT_H, h), (OUT_C, c), (OUT_BASE, base))
    if check:
        same = True
        for path, text in files:
            try:
                with open(path, encoding="utf-8") as f:
                    same = same and f.read() == text
            except OSError:
                same = False
        if not same:
            print("lang: src/ui/str_id.h, str_en.c or lang/str_en_base.c is not what tools/lang.py gen makes: run it")
        print("lang: 1 checks, %d failed" % (0 if same else 1))
        return 0 if same else 1
    for path, text in files:
        with open(path, "w", encoding="utf-8", newline="\n") as f:
            f.write(text)
    print("%d strings (%d base, %d app), %d bytes of English, %d of them ShackBox's"
          % (len(table), base_n, len(table) - base_n + 1, size, base_size))
    print(base_room(base_n))
    return 0


def base_room(base_n):
    """a line on how close ShackBox's own table is to its limit, so the next
    app's words see it coming (lang.h LANG_MEM(0) = STR_N_BASE * 4, the test
    test_lang_card asks it stay small; lang.c, under LANG_BASE_TABLE_MAX)"""
    tbl, limit = base_n * 4, BASE_TABLE
    return ("ShackBox's table is %d of the %d bytes allowed (%d%%); room for about %d more base strings"
            % (tbl, limit, tbl * 100 // limit, (limit - tbl) // 4))


def cmd_check(path):
    english = dict(load_english())
    with open(path, "rb") as f:
        r = read(f.read(), english)
    for no, why in r.bad:
        print("%s:%d: %s" % (path, no, why))
    missing = [k for k in english if k not in r.entries]
    if r.used_by_radio:
        print("%s: %d of %d strings translated, %d lines skipped, %d of %d bytes of the radio's room"
              % (path, len(r.entries), len(english), len(r.bad), r.used, ARENA))
    else:
        print("%s: the radio would not use this file: %s" % (path, r.why_not()))
    if missing:
        print("%d keys not translated (English shown): %s%s" % (len(missing), ", ".join(missing[:20]),
                                                                 " ..." if len(missing) > 20 else ""))
    return 0 if r.used_by_radio and not r.bad else 1


def main(argv):
    if argv[:1] == ["gen"] and argv[1:] in ([], ["--check"]):
        return cmd_gen(argv[1:] == ["--check"])
    if argv[:1] == ["en"] and len(argv) == 2:
        text = english_file(load_english())
        with open(argv[1], "w", encoding="utf-8", newline="\n") as f:
            f.write(text)
        return 0
    if argv[:1] == ["check"] and len(argv) == 2:
        return cmd_check(argv[1])
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
