#!/usr/bin/env python3
"""The receive audio's fan-out to ShackBox's decoders, after upstream's
WFM stereo (va3bpf/Open705 8898a61: a 17 word, the right channel, after
each 1A in WFM stereo).

The web page takes left and right (web.c); FT8, WSPR, APRS, the recorder,
USB audio, instant replay and the rest must get one mono sample per 1A,
at 16 kHz: the right channel goes to them only through audio_pair_right
(drivers/audio_pair.c, (L + R) / 2; tests/test_audio_pair.c), never as a
sample of its own. This checks, in src/:

  - scope_rx.c hands 1A words to scope_audio_sample and 17 words to
    scope_audio_right, each its own;
  - app/main.c points scope_audio_sample and scope_audio_right at its own
    functions; the right's calls web_audio_right and audio_pair_right and
    no decoder; the left's calls web_audio_sample and audio_pair_left and
    no decoder; the decoders are called from one function, audio_mono,
    and only through the pair;
  - nothing else in the ARM program sets scope_audio_right.

Prints "test_audio_mono: N checks, M failed"; exit 1 on a failure.
"""
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent / "src"
checks = failed = 0


def ok(cond, what):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("FAIL: " + what)


def strip_comments(s):
    s = re.sub(r"/\*.*?\*/", " ", s, flags=re.S)
    return re.sub(r"//[^\n]*", " ", s)


def body(src, name):
    m = re.search(r"\b" + name + r"\s*\([^;{)]*\)\s*\{", src)
    if not m:
        return ""
    i, depth = m.end(), 1
    while depth and i < len(src):
        depth += {"{": 1, "}": -1}.get(src[i], 0)
        i += 1
    return src[m.end():i - 1]


# the decoders main.c feeds (any *_sample but the web page's)
DECODER = re.compile(r"\b(?!web_audio_)(\w+_sample)\s*\(")

scope = strip_comments((ROOT / "drivers/scope_rx.c").read_text())
hdr = (ROOT / "drivers/scope_rx.h").read_text()
ok(re.search(r"#define SCOPE_TAG_AUDIO 0x1A", hdr) is not None, "scope_rx.h: 1A the audio (left)")
ok(re.search(r"#define SCOPE_TAG_AUDIO_R 0x17", hdr) is not None, "scope_rx.h: 17 the right channel")
w = body(scope, "word")
ok(re.search(r"==\s*SCOPE_TAG_AUDIO\)\s*\{\s*if\s*\(scope_audio_sample\)\s*scope_audio_sample\(", w) is not None,
   "scope_rx.c word(): 1A to scope_audio_sample")
ok(re.search(r"==\s*SCOPE_TAG_AUDIO_R\)\s*\{\s*if\s*\(scope_audio_right\)\s*scope_audio_right\(", w) is not None,
   "scope_rx.c word(): 17 to scope_audio_right")
m = re.search(r"==\s*SCOPE_TAG_AUDIO_R\)\s*\{(.*?)return;", w, re.S)
ok(m is not None and "scope_audio_sample" not in m.group(1), "scope_rx.c word(): 17 never to scope_audio_sample")

main = strip_comments((ROOT / "app/main.c").read_text())
ml = re.search(r"scope_audio_sample\s*=\s*(\w+)\s*;", main)
mr = re.search(r"scope_audio_right\s*=\s*(\w+)\s*;", main)
ok(ml is not None and mr is not None, "app/main.c sets scope_audio_sample and scope_audio_right")
if ml and mr:
    left, right = body(main, ml.group(1)), body(main, mr.group(1))
    ok(ml.group(1) != mr.group(1), "app/main.c: the left and the right each their own function")
    ok("web_audio_sample(" in left and re.search(r"audio_pair_left\(", left) is not None,
       "the left (1A): to the web page, and through audio_pair_left")
    ok("web_audio_right(" in right and re.search(r"audio_pair_right\(", right) is not None,
       "the right (17): to the web page's right, and through audio_pair_right")
    ok(not DECODER.search(left), "the left feeds no decoder itself: %s" % DECODER.findall(left))
    ok(not DECODER.search(right), "the right feeds no decoder itself: %s" % DECODER.findall(right))
    ok("web_audio_sample" not in right, "the right never the web page's left")
    ok(re.search(r"if\s*\(audio_pair_left\([^;]*\)\)\s*audio_mono\(", left) is not None,
       "the left: the pair's mono sample to audio_mono")
    ok(re.search(r"if\s*\(audio_pair_right\([^;]*\)\)\s*audio_mono\(", right) is not None,
       "the right: the pair's mono sample to audio_mono")
mono = body(main, "audio_mono")
decs = DECODER.findall(mono)
ok(len(decs) >= 10 and "ft8_rx_sample" in decs and "aprs_rx_sample" in decs,
   "audio_mono feeds the decoders (FT8, APRS, ...): %d" % len(decs))
calls = re.findall(r"\baudio_mono\s*\(", main)
ok(len(calls) == 3, "audio_mono: defined once, called from the pair twice (%d)" % len(calls))
for d in set(decs):
    ok(len(re.findall(r"\b" + d + r"\s*\(", main)) == 1, "app/main.c calls %s only in audio_mono" % d)

setters = []
for p in ROOT.rglob("*.c"):
    if "third_party" in p.parts or "tests" in p.parts or "sim" in p.parts:
        continue
    if re.search(r"scope_audio_right\s*=[^=]", strip_comments(p.read_text(errors="replace"))):
        setters.append(str(p.relative_to(ROOT)))
ok(setters == ["app/main.c"], "only app/main.c sets scope_audio_right: %s" % setters)

print("test_audio_mono: %d checks, %d failed" % (checks, failed))
sys.exit(1 if failed else 0)
