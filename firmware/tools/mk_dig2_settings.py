#!/usr/bin/env python3
"""A SETTINGS.BIN for the simulator with the second settings pass's bytes
776..859 set (src/app/dig_cfg2.h, docs/SETTINGS_DIGITAL.md), the rest 0
(the defaults, Transmit OFF): to see each page open with saved choices.

    tools/mk_dig2_settings.py CARD_DIR
    src/build/sim/shackbox-sim -c CARD_DIR -o OUT sim/scripts/dig2_settings.txt

CARD_DIR gets a copy of sim/card with IC-705/SETTINGS.BIN added (layout as
tools/mk_dig_settings.py, version 3, 860 bytes of data). Values and calls
made up for the picture (N0CALL, N0GW); nothing here transmits.
"""
import os
import shutil
import struct
import sys
import zlib

SIZE = 860                              # sizeof(struct settings) since int17

# byte: (format, value), struct settings' fields 776..859 (800..883 on
# cloud/settings-digital2, renumbered at the int17 merge)
DIG2 = {
    776: ("<H", 1820),                  # ft8_off: 1820 Hz
    778: ("B", 2),                      # ft8_mode: FT4 (FT8_M_FT4 1 + 1)
    779: ("B", 4),                      # olivia_mode: the 4th (index 3 + 1)
    780: ("<H", 1620),                  # olivia_centre
    782: ("<H", 1000),                  # ardop_bw
    784: ("11s", b"N0CALL-5"),          # ardop_target (made up)
    795: ("B", 2),                      # wl_route: ARDOP (WL_ROUTE_ARDOP 1 + 1)
    796: ("11s", b"N0GW-10"),           # wl_gw (made up)
    807: ("B", 30),                     # aprs_min: TIMER offers 30
    808: ("<I", 57),                    # kmem_nr: NR 057
    812: ("B", 10),                     # aprs_ssid: -9 (9 + 1)
    813: ("B", 4),                      # aprs_path: WIDE2-2 (index 3 + 1)
    814: ("B", 3),                      # aprs_sym: RV (index 2 + 1)
    816: ("37s", b"73 from the road"),  # aprs_comment (made up)
    856: ("<H", 1200),                  # navtex_center
    858: ("B", 5),                      # wlgw_band: 20 m (index 4 + 1)
    859: ("B", 2),                      # wlgw_fam: ARDOP (index 1 + 1)
}


def settings_bin():
    data = bytearray(SIZE)
    for at, (fmt, v) in DIG2.items():
        struct.pack_into(fmt, data, at, v)
    head = b"IC705SET" + struct.pack("<HHII", 3, SIZE, 1, zlib.crc32(bytes(data)))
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
