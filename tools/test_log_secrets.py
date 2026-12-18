#!/usr/bin/env python3
"""No network name or password into the log, as a test: the log goes to
the SD card (LOG.TXT) and off the radio (the console's "log", "get
LOG.TXT", a bug report), so it must never hold the Wi-Fi network's name
(SSID), its password or the console's password. lib/log.c stars a
configured password or SSID wherever it comes (log_secret; four
characters or more, so that a short one does not star ordinary words);
this check is the other half: no source hands one to the log at all.

    python3 tools/test_log_secrets.py [SRC]

Reads the sources (SRC, default src/ next to this folder); builds and runs
nothing. In a call that writes the log (LOGE, LOGW, LOGI, LOGD, log_write,
and wifi.c's say_msg, which logs what it shows), no argument may name an
SSID, a password or a secret: an identifier containing "ssid" or
"secret", or "pass" as a word of it (pass, cpass, console_pass; not
PASSBAND), any case, unless only tested for being empty (ssid[0] ? ...)
or shown through log_mask_name() (its first character and length).
Comments and string literals are not looked at. The host tests
(src/tests) and the fetched third_party code are not either.

Also checks that the check finds what it should on samples.

Prints "test_log_secrets: N checks, M failed" as the C tests do (src/Makefile).
"""
import re
import sys
from pathlib import Path

checks = failed = 0

SKIP_DIRS = ("third_party/", "tests/", "build/")
LOGGERS = ("LOGE", "LOGW", "LOGI", "LOGD", "log_write", "say_msg")
IDENT = re.compile(r"\b[A-Za-z_]\w*\b")
PASS = re.compile(r"(^|_)c?pass(wd|word|phrase)?(_|\d|$)")     # pass, cpass, console_pass; not PASSBAND
MASKED = re.compile(r"\blog_mask_name\s*\([^()]*\)")
EMPTY_TEST = re.compile(r"\b\w+(\.\w+|->\w+)*\s*\[\s*0\s*\]\s*\?")    # x[0] ? (set or not)
CALL = re.compile(r"\b(%s)\s*\(" % "|".join(LOGGERS))


def ok(cond, what):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("FAIL: " + what)


def code_only(src):
    """@src with comments and string and character literals blanked (the
    same length, newlines kept)"""
    out, i, n = [], 0, len(src)
    while i < n:
        c = src[i]
        if src.startswith("/*", i):
            j = src.find("*/", i + 2)
            j = n if j < 0 else j + 2
        elif src.startswith("//", i):
            j = src.find("\n", i)
            j = n if j < 0 else j
        elif c in "\"'":
            j = i + 1
            while j < n and src[j] != c:
                j += 2 if src[j] == "\\" else 1
            j = min(j + 1, n)
        else:
            out.append(c)
            i += 1
            continue
        out.append(re.sub(r"[^\n]", " ", src[i:j]))
        i = j
    return "".join(out)


def calls(code):
    """(line, arguments) of each call that writes the log in @code"""
    for m in CALL.finditer(code):
        if m.start() and (code[m.start() - 1].isalnum() or code[m.start() - 1] == "_"):
            continue
        if re.match(r"\s*(static\s+)?void\b", code[code.rfind("\n", 0, m.start()) + 1:m.start()]):
            continue                    # say_msg's own definition
        depth, j = 1, m.end()
        while j < len(code) and depth:
            depth += {"(": 1, ")": -1}.get(code[j], 0)
            j += 1
        yield code.count("\n", 0, m.start()) + 1, code[m.end():j - 1]


def leaks(args):
    """the secret-looking identifiers @args hands to the log"""
    args = MASKED.sub(" ", args)
    args = EMPTY_TEST.sub(" ", args)
    found = []
    for m in IDENT.finditer(args):
        low = m.group(0).lower()
        if "ssid" in low or "secret" in low or PASS.search(low):
            found.append(m.group(0))
    return found


def scan(root):
    found = []
    for path in sorted(root.rglob("*.c")):
        rel = path.relative_to(root).as_posix()
        if rel.startswith(SKIP_DIRS):
            continue
        code = code_only(path.read_text(errors="replace"))
        for line, args in calls(code):
            for name in leaks(args):
                found.append("%s:%d: %s into the log" % (rel, line, name))
    return found


def samples():
    bad = [
        'LOGI("joining %s", ssid);',
        'LOGI("%s: SSID \\"%s\\"", WIFI_FILE, cfg.ssid);',
        'say_msg("joined %s", st.ssid);',
        'LOGW("key %s", pass);',
        'log_write(LOG_INFO, "x", "%s", cfg.console_pass);',
        'LOGD("scan: %s", w.SSID);',
        'LOGI("%s", log_mask_name(t, sizeof t, ssid), ssid);',
    ]
    good = [
        'LOGI("joining %s", log_mask_name(t, sizeof t, ssid));',
        'LOGI("%s%s", pass[0] ? ", with a password" : "", cpass[0] ? "x" : "");',
        'LOGI("no SSID set; password \\"%s\\"", "x");    /* ssid pass */',
        'LOGI("%s", st.msg);',
        'LOGI("filter %d", PASSBAND_SOFT_SSB);',
        'LOGI("%d", bypass_on);',
        'say("network \\"%s\\"\\n", s.ssid);',      # the console, not the log
        'static void say_msg(const char *fmt, ...)',
    ]
    for s in bad:
        ok(any(leaks(a) for _, a in calls(code_only(s))), "the check finds: %s" % s)
    for s in good:
        ok(not any(leaks(a) for _, a in calls(code_only(s))), "the check passes: %s" % s)


def main():
    root = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parent.parent / "src"
    samples()
    found = scan(root)
    for f in found:
        print("FAIL: " + f)
    ok(not found, "no SSID or password handed to the log (%d places)" % len(found))
    ok(any(True for _ in root.rglob("wifi.c")), "the sources are there (%s)" % root)
    print("test_log_secrets: %d checks, %d failed" % (checks, failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
