#!/usr/bin/env python3
"""Tests for tools/lib_ram.py: the parser and the fail-above-limit check.

Fast: runs on fixture `nm --print-size` output, never builds the ARM lib.

    python3 tools/test_lib_ram.py
"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import lib_ram  # noqa: E402

# nm --print-size output: addr, size (hex), type, name. b/B .bss, d/D .data,
# r/R .rodata (flash, not counted), t/T code (not counted).
FIXTURE = """\
00000000 00009740 b _RNvNtCs_14shackbox_modes9rxmode_if4AREA
00000000 0000fa98 d _RNvNtCs_14shackbox_modes7skim_if2ST
00000000 00000100 r _RNvNtCs_14shackbox_modes9some_table
00000000 00000200 t _RNvNtCs_14shackbox_modes9some_code
00000000 00000010 B _RNvNtCs_14shackbox_modes9another_bss
         00000020 D a_data_without_address
not a symbol line at all
"""


def test_parser_counts_only_bss_and_data():
    total, syms = lib_ram.sum_ram(FIXTURE)
    # 0x9740 + 0x10 (.bss) + 0xfa98 + 0x20 (.data); rodata and code excluded.
    assert total == 0x9740 + 0x10 + 0xFA98 + 0x20, total
    kinds = sorted(k for _, k, _ in syms)
    assert kinds == ["bss", "bss", "data", "data"], kinds
    names = [n for _, _, n in syms]
    assert "_RNvNtCs_14shackbox_modes9some_table" not in names  # rodata
    assert "_RNvNtCs_14shackbox_modes9some_code" not in names  # code


def test_fails_above_limit_passes_below():
    total, _ = lib_ram.sum_ram(FIXTURE)
    # One byte under the total fails (the regression guard); the total itself
    # passes; a byte over passes with headroom.
    assert lib_ram.main(["--lib", _fake_lib(), "--limit", str(total - 1)]) == 1
    assert lib_ram.main(["--lib", _fake_lib(), "--limit", str(total)]) == 0
    assert lib_ram.main(["--lib", _fake_lib(), "--limit", str(total + 1)]) == 0


def test_default_limit_catches_the_pre_lent_total_and_allows_todays():
    # The pre-lent master lib was 1 534 288 B and the lent lib is 1 459 864 B
    # (docs/cloud/lib-ram-diet.md). The default limit must fail the first and
    # pass the second, so the check both locks the saving in and catches a
    # regrowth of that size.
    assert 1_459_864 <= lib_ram.DEFAULT_LIMIT < 1_534_288


# lib_ram.main reads the lib with nm; point it at a tiny real archive whose
# nm output we don't care about, then override by monkeypatching the reader.
_FAKE = None


def _fake_lib():
    global _FAKE
    if _FAKE is None:
        import tempfile

        f = tempfile.NamedTemporaryFile(suffix=".a", delete=False)
        f.write(b"!<arch>\n")  # an empty ar archive
        f.close()
        _FAKE = f.name
    return _FAKE


# Make main() use the fixture instead of really running nm on the fake lib.
import subprocess as _sp  # noqa: E402

_real_check_output = _sp.check_output


def _patched_check_output(cmd, *a, **k):
    if isinstance(cmd, list) and any("nm" in str(c) for c in cmd[:1]):
        return FIXTURE
    return _real_check_output(cmd, *a, **k)


def main():
    lib_ram.find_nm = lambda: "nm"  # don't search for a real nm
    _sp.check_output = _patched_check_output
    try:
        tests = [v for k, v in sorted(globals().items()) if k.startswith("test_")]
        for t in tests:
            t()
            print(f"ok   {t.__name__}")
    finally:
        _sp.check_output = _real_check_output
    print(f"{len(tests)} passed")


if __name__ == "__main__":
    main()
