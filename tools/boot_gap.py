#!/usr/bin/env python3
"""The FreeRTOS heap's part in BOOT.BIN's megabyte (src/rtos/heap.c,
boot_gap.h), checked at build time against the BOOT.BIN built with it:

  - BOOT.BIN's footprint (code, data and .bss: __bss_end) ends at or below
    the .bootgap section (__bootgap_start), so the heap never touches the
    BOOT.BIN that recover_main() (watchdog.c) jumps to when the card fails;
  - its first three instructions, read from BOOT.raw as boot_gap.c reads
    them in RAM, give that same __bss_end: otherwise APP.BIN would leave
    the part unused on the radio (a changed boot/start.S);
  - the section stays inside BOOT.BIN's megabyte, under the frame buffer.

Prints the sizes; exits non-zero (the build fails) when one does not hold.

    boot_gap.py NM BOOT.elf BOOT.raw APP.elf
"""
import struct
import subprocess
import sys

RAM_BOOT, RAM_FB, RAM_TOP = 0x20700000, 0x20800000, 0x20A00000


def ldr_pc(rd):
    """ldr rd, [pc, #+imm12]"""
    return 0xE59F0000 | rd << 12


def boot_end(raw):
    """BOOT.BIN's __bss_end read from its first three loads, as
    rtos/boot_gap.c boot_gap_boot_end() does; 0 if they are not BOOT.BIN's"""
    def word(i):
        return struct.unpack_from("<I", raw, 4 * i)[0] if 4 * i + 4 <= len(raw) else None

    def literal(i, rd):
        w = word(i)
        if w is None or w & 0xFFFFF000 != ldr_pc(rd):
            return None
        off = 8 + (w & 0xFFF)
        return None if off & 3 else word(i + off // 4)

    sp, start, end = literal(0, 13), literal(1, 1), literal(2, 2)
    if None in (sp, start, end):
        return 0
    if sp != RAM_TOP or start <= RAM_BOOT or start & 3 or end < start or end > RAM_FB:
        return 0
    return end


def check(boot_syms, raw, app_syms):
    """the reasons it does not hold (none: it does), and the report line"""
    bad = []
    end, gap0, gap1 = boot_syms["__bss_end"], app_syms["__bootgap_start"], app_syms["__bootgap_end"]
    if end > gap0:
        bad.append(f"BOOT.BIN ends at {end:#010x}, past the heap's part at {gap0:#010x}: "
                   "move BOOTGAP up (src/rtos/app.ld, heap_size.h) or make BOOT.BIN smaller")
    read = boot_end(raw)
    if read != end:
        bad.append(f"BOOT.BIN's start reads back as {read:#010x}, not its __bss_end {end:#010x}: "
                   "boot/start.S must load sp, __bss_start, __bss_end first (rtos/boot_gap.c)")
    if gap0 < RAM_BOOT or gap1 > RAM_FB or gap1 < gap0:
        bad.append(f"the heap's part {gap0:#010x}-{gap1:#010x} is outside BOOT.BIN's megabyte")
    line = (f"heap after BOOT.BIN: {gap1 - gap0} bytes at {gap0:#010x}; BOOT.BIN ends at {end:#010x}, "
            f"{gap0 - end} bytes before it")
    return bad, line


def symbols(nm, elf, names):
    out = subprocess.run([nm, elf], check=True, capture_output=True, text=True).stdout
    found = {}
    for line in out.splitlines():
        parts = line.split()
        if len(parts) == 3 and parts[2] in names:
            found[parts[2]] = int(parts[0], 16)
    missing = [n for n in names if n not in found]
    if missing:
        sys.exit(f"boot_gap: {elf} has no {', '.join(missing)}")
    return found


def main():
    if len(sys.argv) != 5:
        sys.exit(__doc__.strip().splitlines()[-1].strip())
    nm, boot_elf, boot_raw, app_elf = sys.argv[1:]
    with open(boot_raw, "rb") as f:
        raw = f.read(8192)
    bad, line = check(symbols(nm, boot_elf, ["__bss_end"]), raw,
                      symbols(nm, app_elf, ["__bootgap_start", "__bootgap_end"]))
    print(line)
    if bad:
        sys.exit("boot_gap: " + "; ".join(bad))


if __name__ == "__main__":
    main()
