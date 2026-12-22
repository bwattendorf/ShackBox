#!/usr/bin/env python3
"""APP.BIN built without FreeDV (src/Makefile FREEDV=0, the default) has
none of it linked: no codec2 (freedv_*, codec2_*, reliable_text_*, ofdm_*,
fdv_* of its own), no FreeDV mode (dv_fdv, fdv_status, fdv_stats), no libm
pulled in for it. FreeDV is FREEDV.BIN's (docs/FREEDV.md). Run by the
APP.BIN link (src/Makefile) and, on made-up nm output, by "make test".

  fdv_absent.py NM ELF       the link's check: 1 if any is there
  fdv_absent.py --self-test  the check's own test
"""
import re
import subprocess
import sys

FDV = re.compile(r"^(?:freedv_\w+|codec2_\w+|reliable_text_\w+|ofdm_\w+|fdv_\w+|dv_fdv|"
                 r"ldpc_\w+|cohpsk_\w+|fdmdv_\w+|kiss_fft\w*|newamp1_\w+)$")
# ShackBox's own FreeDV names that stay in APP.BIN whatever is linked:
# tx_guard.c's bench lock (fdv_open, static), so a FREEDV.BIN unlock and
# APP.BIN's refusal are the same code
KEEP = {"fdv_open"}


def found(nm_lines):
    """the FreeDV and codec2 symbols in nm's lines"""
    out = []
    for line in nm_lines:
        parts = line.split()
        if len(parts) >= 2 and FDV.match(parts[-1]) and parts[-1] not in KEEP:
            out.append(parts[-1])
    return out


def self_test():
    checks = failed = 0

    def check(ok, what):
        nonlocal checks, failed
        checks += 1
        if not ok:
            failed += 1
            print("FAIL: " + what)

    clean = ["20010400 T main", "20020000 T radio_fdv_name", "20020010 T radio_fdv_mode",
             "20020020 B radio_fdv_here", "20030000 T tx_guard_fdv_locked", "20030010 b fdv_open",
             "20040000 T voc_start"]
    check(found(clean) == [], "radio.c's and tx_guard's FreeDV names are not codec2's")
    for s in ("freedv_open", "codec2_create", "reliable_text_create", "ofdm_sync_search", "fdv_status",
              "dv_fdv", "kiss_fft_alloc", "ldpc_codes_setup"):
        check(found(clean + ["20050000 T " + s]) == [s], "%s found" % s)
    check(found(["         U freedv_rx"]) == ["freedv_rx"], "an undefined reference counts")
    print("test_fdv_absent: %d checks, %d failed" % (checks, failed))
    return 1 if failed else 0


def main(argv):
    if argv == ["--self-test"]:
        return self_test()
    if len(argv) != 2:
        print(__doc__)
        return 2
    nm, elf = argv
    out = subprocess.run([nm, elf], check=True, capture_output=True, text=True).stdout
    syms = found(out.splitlines())
    if syms:
        print("fdv_absent: FAILED: %s has FreeDV / codec2 linked without FREEDV=1: %s"
              % (elf, ", ".join(sorted(set(syms))[:12])))
        return 1
    print("fdv_absent: %s has no FreeDV or codec2 (FREEDV.BIN has them)" % elf)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
