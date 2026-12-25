#!/usr/bin/env python3
"""A simulator card with something about its stations (docs/LOOKUPS.md),
for tools/test_sim_station.py: sim/card's files
and made-up people's STATIONS.CSV, an app log and LOOKUP.BIN as the
stand-in src/sim/fake_lookup.c reads it (not the radio's format; *.BIN is
not kept in git, so it is made here).

    python3 tools/sim_station_card.py OUTDIR
"""
import calendar
import pathlib
import shutil
import struct
import sys

REPO = pathlib.Path(__file__).resolve().parent.parent
SLOT = 192              # shackbox_lookup.h SBX_LOOKUP_CACHE_LEN


def slot(service, day, call, name="", qth="", state="", country="", grid="", dxcc=0, cq=0, itu=0, dmr=0):
    when = calendar.timegm(day + (12, 0, 0))
    b = b"SBLK" + struct.pack("<BI", service, when)
    for text, size in ((call, 13), (name, 41), (qth, 33), (state, 17), (country, 33), (grid, 9)):
        b += text.encode().ljust(size, b"\0")
    return (b + struct.pack("<HBBI", dxcc, cq, itu, dmr)).ljust(SLOT, b"\0")


def main():
    out = pathlib.Path(sys.argv[1])
    if out.exists():
        shutil.rmtree(out)
    shutil.copytree(REPO / "sim" / "card", out)
    cfg = out / "SHACKBOX" / "CONFIG"
    logs = out / "SHACKBOX" / "LOGS"
    logs.mkdir(exist_ok=True)
    (cfg / "STATIONS.CSV").write_text("CALL,LAT,LON\nW9XYZ,44.5000,-89.5000\nVK3XYZ,-37.8000,144.9000\n")
    (cfg / "LOOKUP.BIN").write_bytes(
        slot(0, (2026, 12, 6), "K1ABC", "Example Operator", "Sampletown", "MA", "United States", "FN42aa", 291, 5, 8)
        + slot(1, (2026, 10, 1), "K1ABC", "Example", "Sampletown", "", "United States", "FN42", 291, 5, 8)
        + slot(3, (2026, 12, 8), "VK3XYZ", grid="QF22"))
    fields = (("CALL", "K1ABC"), ("QSO_DATE", "20261130"), ("TIME_ON", "0110"), ("BAND", "20m"), ("MODE", "FT8"))
    qso = "".join(f"<{k}:{len(v)}>{v}" for k, v in fields) + "<EOR>\n"
    (logs / "APPLOG.ADI").write_text("made up<EOH>\n" + qso + qso.replace("1130", "1201").replace("20m", "40m"))


if __name__ == "__main__":
    main()
