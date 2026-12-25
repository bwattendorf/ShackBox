#!/usr/bin/env python3
"""Open705's FPGA in one place, as a test (docs/fpga/SHACKBOX.md): no ARM
source outside src/drivers/fpga_link.h and fpga_link.c spells a word or a
number that is Open705's FPGA design's own, so when a build of his changes
one, one module and its test (src/tests/test_fpga_link.c) change.

    python3 tools/test_fpga_link.py [SRC]

Reads the sources (SRC, default src/ next to this folder); builds and runs
nothing. Outside the layer, code (comments are not looked at) may not
hold:

  - an 8-digit hex word whose top byte is 16 .. 1F: the words Open705
    added to the ARM's line to the SHARC and the FPGA (16/17 the scope's
    centre, 18 its rate, 19 its span, 1A the formats, 1B .. 1F his test
    designs');
  - in the files that send words on that line (LINE below), a 00 word
    with bit 23, "transmit", set: his transmitter runs on that bit;
  - the numbers of his receiver and scope: the ADC's rate (64512000, and
    half of it, 32256000), where the ADC sees a station from 25 MHz up
    (25170192), and his test designs' ID words (4C53....).

The SHARC's program (src/dsp, the other end of these words, with its own
tests), the host tests (src/tests spell words on purpose), the simulator's
stand-ins (src/sim), generated tables (ui/str_en.c, its base) and fetched
third_party code are not looked at.

A line that must hold such a number for another reason is listed in
ALLOWED with the reason.

Prints "test_fpga_link: N checks, M failed" as the C tests do (src/Makefile).
"""
import re
import sys
from pathlib import Path

checks = failed = 0

LAYER = {"drivers/fpga_link.h", "drivers/fpga_link.c"}
SKIP_DIRS = ("third_party/", "tests/", "build/", "dsp/", "sim/")
SKIP_FILES = {"ui/str_en.c", "ui/lang/str_en_base.c"}   # tools/lang.py gen makes both (test_lang.py checks it)
# the files that send words to the SHARC and the FPGA (dsp_word())
LINE = {"drivers/radio.c", "drivers/dsp.c", "remote/dsp_cmd.c"}
# (file, text on the line): why it is not an FPGA word
ALLOWED = [
    ("lib/lib.c", "0x1DB71064"),            # the CRC-32's table
    ("modes/dsp_math.c", "0x1FC00000"),     # a float's bits
    ("vocoder/vmath.c", "0x1FC00000"),      # a float's bits
    ("app/sha256.c", "0x19a4c116, 0x1e376c08"),     # SHA-256's round constants (FIPS 180-4 4.2.2)
    ("app/sha256.c", "0x1f83d9ab"),         # SHA-256's initial hash value (FIPS 180-4 5.3.3)

]

HEX8 = re.compile(r"\b0[xX]([0-9A-Fa-f]{8})[uUlL]*\b")
NUMBERS = re.compile(r"\b(64512000|32256000|25170192)[uUlL]*\b")


def ok(cond, what):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("FAIL: " + what)


def code(src):
    """@src with comments and string literals blanked"""
    out, i, n = [], 0, len(src)
    while i < n:
        c = src[i]
        if src.startswith("/*", i):
            j = src.find("*/", i + 2)
            j = n if j < 0 else j + 2
            out.append(re.sub(r"[^\n]", " ", src[i:j]))
            i = j
        elif src.startswith("//", i):
            j = src.find("\n", i)
            j = n if j < 0 else j
            out.append(" " * (j - i))
            i = j
        elif c == '"' or c == "'":
            j = i + 1
            while j < n and src[j] != c and src[j] != "\n":
                j += 2 if src[j] == "\\" else 1
            j = min(j + 1, n)
            out.append(c + " " * (j - i - 2) + c if j - i >= 2 else src[i:j])
            i = j
        else:
            out.append(c)
            i += 1
    return "".join(out)


def findings(rel, src):
    """[(line number, what)]: the FPGA's words and numbers in @src's code"""
    found = []
    for no, line in enumerate(code(src).split("\n"), 1):
        for m in HEX8.finditer(line):
            v = int(m.group(1), 16)
            top = v >> 24
            if 0x16 <= top <= 0x1F:
                found.append((no, f"{m.group(0)}: a {top:02X} word, Open705's FPGA's own"))
            elif top == 0x00 and v & 0x00800000 and rel in LINE:
                found.append((no, f"{m.group(0)}: a 00 word with the transmit bit"))
            elif v >> 16 == 0x4C53:
                found.append((no, f"{m.group(0)}: an Open705 test design's ID word"))
        for m in NUMBERS.finditer(line):
            found.append((no, f"{m.group(0)}: a number of Open705's receiver"))
    return found


def allowed(rel, line):
    return any(f == rel and text in line for f, text in ALLOWED)


def samples():
    """the checks find what they should, and leave alone what they should"""
    def n(rel, text):
        return len(findings(rel, text))
    ok(n("drivers/radio.c", "cmd(0x1A000001u);") == 1, "sample: the 1A word")
    ok(n("app/x.c", "w = 0x16000000u | a;") == 1, "sample: a 16 word")
    ok(n("app/x.c", "w = 0x17312D00;") == 1, "sample: a 17 word")
    ok(n("app/x.c", "cmd(0x18000000u | r); cmd(0x19000000u | s);") == 2, "sample: 18 and 19")
    ok(n("app/x.c", "x = 0x1F000000UL;") == 1, "sample: a 1F word")
    ok(n("drivers/radio.c", "cmd(0x00800002 | dd);") == 1, "sample: the transmit bit")
    ok(n("drivers/radio.c", "cmd(0x00800412 | dd);") == 1, "sample: the transmit bit, audio on")
    ok(n("drivers/dsp.c", "0x00FFFFFF,") == 1, "sample: a 00 word, bit 23 set")
    ok(n("app/x.c", "#define TOP 32256000u") == 1, "sample: half the ADC's rate")
    ok(n("app/x.c", "r = 64512000ull * 4 / 5 / span;") == 1, "sample: the ADC's rate")
    ok(n("app/x.c", "return 25170192u + hz % 1000000u;") == 1, "sample: the ADC's view from 25 MHz up")
    ok(n("app/x.c", "#define ID 0x4C530500u") == 1, "sample: a test design's ID")
    # not ours to forbid
    ok(n("drivers/radio.c", "cmd(0x00000002 | dd); cmd(0x00400006);") == 0, "sample: 00 words, receiving")
    ok(n("drivers/radio.c", "cmd(0x12000000u | off); cmd(0x13000000 | hz); cmd(0x30000004u);") == 0,
       "sample: stock's own words")
    ok(n("drivers/lcd.c", "VDC5(0x7E38) = 0x00FF0000;") == 0, "sample: a register's value, not on the line")
    ok(n("app/x.c", "/* the 1A word, 0x1A000001 */ x = 1; // 0x18000000") == 0, "sample: comments")
    ok(n("app/x.c", 'say("0x1A000001 64512000");') == 0, "sample: text")
    ok(n("app/x.c", "a = 0x1A0000; b = 0x1A00000100; c = 645120000;") == 0, "sample: other lengths")
    ok(code('a "b /* c */" d /* e */ f') == 'a "         " d         f', "sample: blanking")


def body(src, name):
    """the code of C function @name's body in @src (comments blanked), or "" """
    c = code(src)
    m = re.search(r"^[a-z].*\b" + re.escape(name) + r"\([^;{]*\)\s*\{", c, re.M)
    if not m:
        return ""
    i, depth = m.end(), 1
    while i < len(c) and depth:
        depth += {"{": 1, "}": -1}.get(c[i], 0)
        i += 1
    return c[m.end():i - 1]


def wiring(src):
    """radio.c sends every word through the layer, and a forced off sends
    the 00 word with transmit clear (FPGA_REVIEW 2026-12-20: before, the
    FPGA and the SHARC stayed keyed until the radio task's tx_off)"""
    radio = (src / "drivers/radio.c").read_text(encoding="utf-8", errors="replace")
    cmd = body(radio, "cmd")
    off = body(radio, "radio_tx_force_off")
    ok(cmd != "" and off != "", "radio.c: cmd() or radio_tx_force_off() not found")
    ok("fpga_link_out(" in cmd, "radio.c: cmd() does not send through fpga_link_out")
    ok("fpga_link_off_due(" in cmd, "radio.c: cmd() does not send a forced off that is still due")
    ok("fpga_link_force_off(" in off, "radio.c: radio_tx_force_off() does not send the 00 word (fpga_link_force_off)")
    ok("fpga_link_key_up(" in body(radio, "tx_on"), "radio.c: tx_on() does not start with fpga_link_key_up")
    n = len(re.findall(r"\bdsp_word\(", code(radio)))
    m = len(re.findall(r"\bdsp_word\(fpga_link_out\(", code(radio)))
    ok(n == m and n >= 2, f"radio.c: {n - m} dsp_word() calls not through fpga_link_out")
    ok(body("static void f(void)\n{\n  a(); { b(); }\n}\nint g(void)\n{\n}\n", "f") == "\n  a(); { b(); }\n",
       "sample: a function's body")


def main():
    src = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parent.parent / "src"
    samples()
    wiring(src)
    files = sorted(p for p in src.rglob("*") if p.suffix in (".c", ".h"))
    looked = 0
    for p in files:
        rel = p.relative_to(src).as_posix()
        if rel.startswith(SKIP_DIRS) or rel in SKIP_FILES or rel in LAYER:
            continue
        text = p.read_text(encoding="utf-8", errors="replace")
        lines = text.split("\n")
        bad = [(no, what) for no, what in findings(rel, text) if not allowed(rel, lines[no - 1])]
        looked += 1
        ok(not bad, "; ".join(f"src/{rel}:{no}: {what}" for no, what in bad)
           + " (belongs in src/drivers/fpga_link.c)")
    ok(looked > 100, f"only {looked} sources looked at: wrong folder?")
    for rel in sorted(LAYER | LINE):
        ok((src / rel).is_file(), f"src/{rel} is missing")
    # the layer itself holds the words (or this test looks for the wrong ones)
    layer = "".join((src / rel).read_text(encoding="utf-8") for rel in sorted(LAYER) if (src / rel).is_file())
    for word in ("0x1A000001u", "0x16000000u", "0x18000000u", "0x19000000u", "0x00800000u",
                 "32256000u", "25170192u", "0x4C530500u"):
        ok(word in code(layer), f"fpga_link does not hold {word}")
    for rel, text in ALLOWED:
        f = src / rel
        ok(f.is_file() and text in f.read_text(encoding="utf-8", errors="replace"),
           f"ALLOWED names a line that is gone: src/{rel}: {text}")
    print(f"test_fpga_link: {checks} checks, {failed} failed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
