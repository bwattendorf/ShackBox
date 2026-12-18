#!/usr/bin/env python3
"""A SETTINGS.BIN for the simulator with the data pages' bytes 600..687 set
(src/app/dig_cfg.h, docs/SETTINGS_DIGITAL.md), the rest 0 (the defaults,
Transmit OFF): to see each page open with saved choices.

    tools/mk_dig_settings.py CARD_DIR
    src/build/sim/shackbox-sim -c CARD_DIR -o OUT sim/scripts/dig_settings.txt

CARD_DIR gets a copy of sim/card with IC-705/SETTINGS.BIN added. The file's
layout is src/rtos/settings.c's: "IC705SET", u16 version 1, u16 size,
u32 count, u32 zlib CRC-32 of the data, the data (struct settings, 688
bytes). Values made up for the picture; nothing here transmits.
"""
import os
import shutil
import struct
import sys
import zlib

SIZE = 688                              # sizeof(struct settings)

# byte: (format, value), struct settings' fields 600..687
DIG = {
    600: ("<H", 1275),                  # rtty_mark
    602: ("B", 3),                      # rtty_shift: 425 Hz (index 2 + 1)
    603: ("B", 3),                      # rtty_baud: 75 (index 2 + 1)
    604: ("B", 2),                      # rtty_rev: ON
    605: ("B", 1),                      # rtty_usos: OFF
    606: ("<H", 750),                   # cwd_pitch
    608: ("B", 1),                      # cwd_auto: OFF (LOCK)
    609: ("B", 2),                      # psk_mode: PSK63
    610: ("<H", 1500),                  # psk_hz
    612: ("B", 1),                      # psk_afc: OFF
    613: ("B", 5),                      # psk_sql: the last step (index 4 + 1)
    614: ("<H", 1200),                  # hell_tone
    616: ("B", 2),                      # hell_mode: HELL_FSK
    617: ("B", 4),                      # hell_contrast: 3 (index + 1)
    618: ("B", 1),                      # hell_auto: OFF
    619: ("B", 1),                      # navtex_auto: OFF
    620: ("<I", 1 << 1),                # navtex_st_off: station B hidden
    624: ("<I", 1 << 4),                # navtex_su_off: subject E hidden
    628: ("B", 1),                      # sstv_auto: OFF
    629: ("B", 4),                      # acars_chan: the 4th (index 3 + 1)
    630: ("B", 1),                      # acars_save: OFF
    631: ("B", 2),                      # ais_chan: B
    632: ("B", 1),                      # ais_save: OFF
    633: ("B", 3),                      # pocsag_baud: index 2 + 1
    634: ("B", 1),                      # pocsag_save: OFF
    636: ("<I", 1234567),               # pocsag_ric
    640: ("B", 2),                      # pota_prog: SOTA
    641: ("B", 1),                      # pota_side: the activator's
    642: ("8s", b"K-0001"),             # pota_park (made up)
    659: ("10s", b"W1/AA-001"),         # pota_summit (made up)
    680: ("B", 4),                      # rptdir_range: 250 km (index 3 + 1)
    681: ("B", 2),                      # rptdir_band: 2 m (index 1 + 1)
    682: ("B", 2),                      # rptdir_ahead: ON
    683: ("B", 3),                      # scout_slots: 3
    684: ("<H", 0b11),                  # scout_off: the first two bands not ticked
    686: ("B", 3),                      # kmem_cut: all (SBX_KMEM_CUT_ALL + 1)
}


def settings_bin():
    data = bytearray(SIZE)
    for at, (fmt, v) in DIG.items():
        struct.pack_into(fmt, data, at, v)
    head = b"IC705SET" + struct.pack("<HHII", 1, SIZE, 1, zlib.crc32(bytes(data)))
    return head + bytes(data)


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    here = os.path.dirname(os.path.abspath(__file__))
    out = sys.argv[1]
    if os.path.exists(out):
        shutil.rmtree(out)
    shutil.copytree(os.path.join(here, "..", "sim", "card"), out)
    os.makedirs(os.path.join(out, "IC-705"), exist_ok=True)
    with open(os.path.join(out, "IC-705", "SETTINGS.BIN"), "wb") as f:
        f.write(settings_bin())


if __name__ == "__main__":
    main()
