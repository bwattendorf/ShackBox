#!/usr/bin/env python3
"""Build ShackBox's digital-voice network directory card file, DVDIR.BIN.

This reads the published reflector and master host-file formats (DMR, XLX,
YSF, M17, P25, NXDN, D-STAR DExtra/XRF, DPlus/REF, DCS) and user CSV for
D-STAR repeaters and talk-group names, and writes one compact DVDIR.BIN in
the exact format the `dvdir` Rust crate reads (docs/DVDIR_FORMAT.md). The
radio uses the same format for its optional on-radio Wi-Fi refresh.

Two ways to get the lists:

  * Local files (the default, offline, no network):
      dvdir_fetch.py --from dmr=DMR_Hosts.txt --from ysf=YSFHosts.txt ... \
                     -o DVDIR.BIN
    or point at a folder of them:
      dvdir_fetch.py --dir tools/dvdir_samples -o DVDIR.BIN

  * DVRef (https://dvref.com/), the directory that took the YSF registry
    over in June 2025 and also lists DMR networks, M17 (MREFD), P25 and NXDN
    reflectors. Its public data is CC BY 4.0 (https://dvref.com/aup/).
    Download (OFF unless asked for):
      dvdir_fetch.py --fetch --enable dvref-ysf --enable dvref-dmr ... \
                     --callsign <YOUR CALL> --contact <email or https URL> \
                     -o DVDIR.BIN
    DVRef's anonymous API tier asks for a software User-Agent plus your
    callsign and a contact (its API guide: https://dvref.com/docs/api-guide/);
    they are sent only to DVRef, never stored. Each list may be fetched once
    every 6 hours per IP: every download is cached (--cache-dir) with the
    time it was tried, and a second fetch of the same list inside 6 hours
    uses the cache instead (--force to override our own limit; DVRef still
    answers 429 if you ask too soon). A list saved from a browser can be
    used offline: --from dvref-ysf=ysf.json.
    A DVDIR.BIN built from DVRef data has bit 0 of the header flags byte set
    (FLAG_DVREF), and the radio shows the credit "Directory data: DVRef
    (CC BY 4.0)".

A DMR master's password is read past and DROPPED; it is never written to
DVDIR.BIN. The operator types it at link time.

Nothing here keys a radio or connects to a reflector.
"""

import argparse
import os
import struct
import sys
import zlib

VERSION = 1
MAGIC = b"SBDV"
FAV_MAGIC = b"SBFV"
HEADER_LEN = 16
TRAILER_LEN = 4
REC_LEN = 132
NAME_LEN = 24
HOST_LEN = 64
LOC_LEN = 24
POS_NONE = -(2**31)  # i32::MIN

# Network/record kind codes: must match dvdir::Kind. Never renumber.
DMR_MASTER = 0
XLX = 1
YSF = 2
M17 = 3
P25 = 4
NXDN = 5
DSTAR_XRF = 6
DSTAR_REF = 7
DSTAR_DCS = 8
DSTAR_REPEATER = 9
TALK_GROUP = 10
FCS_REFLECTOR = 11

UNSUPPORTED = {DSTAR_REF, DSTAR_DCS, FCS_REFLECTOR}  # link handshakes not built yet

# Header flags byte (offset 5): bit 0 = the file holds DVRef data, so the
# reader shows DVRef's credit. Readers ignore the other bits (all 0).
FLAG_DVREF = 0x01
CREDIT = "Directory data: DVRef (CC BY 4.0)"
ATTRIBUTION = "Reflector data provided by DVRef - https://dvref.com/ (CC BY 4.0)"

# DVRef's anonymous tier allows one retrieval per list per source IP every
# 6 hours (https://dvref.com/docs/api-guide/).
MIN_REFETCH_S = 6 * 3600
USER_AGENT = "ShackBox-dvdir/1.0"
DVREF_API = "https://dvref.com/api/v2/"

# Download sources. Bruce approved DVRef's lists on 2026-12-23 after reading
# https://dvref.com/aup/ (CC BY 4.0; credit DVRef; keep to the fetch limit).
# URLs and field names are from DVRef's API guide and its OpenAPI schema
# (https://dvref.com/api/v2/schema/, read 2026-12-23); the list endpoints'
# exact response bodies are not in the schema, so the reader is forgiving
# and has only been tested on made-up samples (tools/dvdir_samples/dvref/).
# Not mapped: D-STAR (DVRef's /api/v2/dstar/reflectors/ says its REF/DCS/XRF
# listings are disabled: XRF is moving to its own app), URFD and VEX.
SOURCES = {
    "dvref-ysf": {"url": DVREF_API + "ysf/reflectors/", "parser": "ysf"},
    "dvref-dmr": {"url": DVREF_API + "dmr/networks/", "parser": "dmr"},
    "dvref-m17": {"url": DVREF_API + "mrefd/reflectors/", "parser": "m17"},
    "dvref-p25": {"url": DVREF_API + "p25/reflectors/", "parser": "p25"},
    "dvref-nxdn": {"url": DVREF_API + "nxdn/reflectors/", "parser": "nxdn"},
}
for _s in SOURCES.values():
    _s["terms"] = "DVRef public data, CC BY 4.0 (https://dvref.com/aup/); 1 fetch per 6 h"
    _s["terms_ok"] = True


class TooSoon(Exception):
    """A list was fetched (or tried) less than 6 hours ago and is not cached."""


class LineError(Exception):
    pass


def strip_comment(raw):
    i = raw.find("#")
    if i >= 0:
        raw = raw[:i]
    return raw.strip()


def u32_dec(s):
    s = s.strip()
    if not s or not s.isdigit():
        return None
    v = int(s)
    return v if v < 2**32 else None


def port(s):
    s = s.strip()
    if not s:
        return 0
    if not s.isdigit():
        raise LineError("bad port")
    v = int(s)
    if v > 65535:
        raise LineError("bad port")
    return v


def clean_text(s, cap):
    out = bytearray()
    for ch in s.encode("ascii", "replace"):
        out.append(ch if 0x20 <= ch < 0x7F else ord("?"))
    return bytes(out[:cap]).ljust(cap, b"\x00")


def set_host(s):
    s = s.strip()
    if not s or any(c.isspace() for c in s) or len(s.encode()) > HOST_LEN:
        raise LineError("bad host")
    return clean_text(s, HOST_LEN)


def fixed(s, places):
    s = s.strip()
    neg = False
    if s[:1] in ("+", "-"):
        neg = s[0] == "-"
        s = s[1:]
    if "." in s:
        intp, frac = s.split(".", 1)
    else:
        intp, frac = s, ""
    if intp and not intp.isdigit():
        return None
    if frac and not frac.isdigit():
        return None
    if not intp and not frac:
        return None
    if len(intp) > 9:
        return None
    frac = (frac + "0" * places)[:places]
    v = int(intp or "0") * (10**places) + int(frac or "0")
    return -v if neg else v


class Entry:
    __slots__ = ("kind", "supported", "number", "port", "flags",
                 "lat_e7", "lon_e7", "name", "host", "loc")

    def __init__(self, kind):
        self.kind = kind
        self.supported = kind not in UNSUPPORTED
        self.number = 0
        self.port = 0
        self.flags = 0
        self.lat_e7 = POS_NONE
        self.lon_e7 = POS_NONE
        self.name = b"\x00" * NAME_LEN
        self.host = b"\x00" * HOST_LEN
        self.loc = b"\x00" * LOC_LEN

    def pack(self):
        b = bytearray(REC_LEN)
        b[0] = self.kind
        b[1] = 1 if self.supported else 0
        struct.pack_into("<I", b, 4, self.number & 0xFFFFFFFF)
        struct.pack_into("<H", b, 8, self.port)
        struct.pack_into("<H", b, 10, self.flags)
        struct.pack_into("<i", b, 12, self.lat_e7)
        struct.pack_into("<i", b, 16, self.lon_e7)
        b[20:20 + NAME_LEN] = self.name
        b[44:44 + HOST_LEN] = self.host
        b[108:108 + LOC_LEN] = self.loc
        return bytes(b)


# --- parsers (mirror crates/dvdir/src/parse.rs) -------------------------

def parse_dmr(line):
    line = strip_comment(line)
    if not line:
        return None
    f = line.split()
    if len(f) < 3:
        raise LineError("short")
    e = Entry(DMR_MASTER)
    e.name = clean_text(f[0], NAME_LEN)
    e.number = u32_dec(f[1]) or 0
    e.host = set_host(f[2])
    # f[3] is the password: read and DROP. The port is f[4] if present.
    if len(f) >= 5:
        e.port = port(f[4])
    return e


def parse_xlx(line):
    line = strip_comment(line)
    if not line:
        return None
    f = line.split(";")
    if len(f) < 2:
        raise LineError("short")
    e = Entry(XLX)
    e.name = clean_text(f[0].strip(), NAME_LEN)
    e.number = u32_dec(f[0]) or 0
    e.host = set_host(f[1])
    if len(f) >= 3:
        e.loc = clean_text(f[2].strip(), LOC_LEN)
    return e


def parse_fcs(line):
    # designator;name;[description]  -- FCS has no host/port in the file
    # (both are derived from the room id at link time).
    line = strip_comment(line)
    if not line:
        return None
    f = line.split(";")
    des = f[0].strip()
    if len(des) < 4 or des[:3].upper() != "FCS" or not des[3:].isdigit():
        raise LineError("bad designator")
    e = Entry(FCS_REFLECTOR)
    e.name = clean_text(des, NAME_LEN)
    e.number = u32_dec(des[3:]) or 0
    if len(f) >= 2:
        e.loc = clean_text(f[1].strip(), LOC_LEN)
    return e


def parse_ysf(line):
    line = strip_comment(line)
    if not line:
        return None
    f = line.split(";")
    if len(f) < 5:
        raise LineError("short")
    e = Entry(YSF)
    e.number = u32_dec(f[0]) or 0
    e.name = clean_text(f[1].strip(), NAME_LEN)
    e.loc = clean_text(f[2].strip(), LOC_LEN)
    e.host = set_host(f[3])
    e.port = port(f[4])
    return e


def _number_host_port(line, kind):
    line = strip_comment(line)
    if not line:
        return None
    f = line.split()
    if len(f) < 2:
        raise LineError("short")
    e = Entry(kind)
    n = u32_dec(f[0])
    if n is None:
        raise LineError("bad number")
    e.number = n
    e.name = clean_text(f[0], NAME_LEN)
    e.host = set_host(f[1])
    if len(f) >= 3:
        e.port = port(f[2])
    return e


def parse_p25(line):
    return _number_host_port(line, P25)


def parse_nxdn(line):
    return _number_host_port(line, NXDN)


def parse_m17(line):
    line = strip_comment(line)
    if not line:
        return None
    f = line.split()
    if len(f) < 2:
        raise LineError("short")
    e = Entry(M17)
    e.name = clean_text(f[0], NAME_LEN)
    e.host = set_host(f[1])
    if len(f) >= 3:
        e.port = port(f[2])
    return e


def _dstar_reflector(line, kind):
    line = strip_comment(line)
    if not line:
        return None
    f = line.split()
    if len(f) < 2:
        raise LineError("short")
    e = Entry(kind)
    e.name = clean_text(f[0], NAME_LEN)
    e.host = set_host(f[1])
    return e


def parse_dextra(line):
    return _dstar_reflector(line, DSTAR_XRF)


def parse_dplus(line):
    return _dstar_reflector(line, DSTAR_REF)


def parse_dcs(line):
    return _dstar_reflector(line, DSTAR_DCS)


def _csv_split(line):
    return [c.strip() for c in line.split(",")]


def make_repeater_parser():
    cols = {}

    def parse(line):
        line = strip_comment(line)
        if not line:
            return None
        fields = _csv_split(line)
        if not cols:
            names = {"CALL": "call", "CALLSIGN": "call", "GATEWAY": "gw",
                     "GW": "gw", "MODULE": "mod", "MOD": "mod",
                     "FREQUENCY": "freq", "FREQ": "freq", "OUTPUT": "freq",
                     "LAT": "lat", "LATITUDE": "lat", "LON": "lon",
                     "LONG": "lon", "LONGITUDE": "lon", "NAME": "name",
                     "LOCATION": "name", "QTH": "name"}
            for i, nm in enumerate(fields):
                key = names.get(nm.strip().upper())
                if key and key not in cols:
                    cols[key] = i
            if not all(k in cols for k in ("call", "lat", "lon")):
                raise LineError("bad header")
            return None
        get = lambda k: fields[cols[k]].strip() if k in cols and cols[k] < len(fields) else ""
        e = Entry(DSTAR_REPEATER)
        call = get("call")
        if not call:
            raise LineError("bad value")
        e.name = clean_text(call, NAME_LEN)
        gw = get("gw")
        if gw:
            e.host = set_host(gw)
        e.loc = clean_text(get("name"), LOC_LEN)
        m = get("mod")
        if m and m[0].isalpha():
            e.flags = ord(m[0].upper())
        freq = get("freq")
        if freq:
            v = fixed(freq, 3)
            if v is None or v > 2**32:
                raise LineError("bad value")
            e.number = v
        lat = fixed(get("lat"), 7)
        lon = fixed(get("lon"), 7)
        if lat is None or lon is None or abs(lat) > 900000000 or abs(lon) > 1800000000:
            raise LineError("bad value")
        e.lat_e7 = lat
        e.lon_e7 = lon
        return e

    return parse


def make_tg_parser():
    cols = {}

    def parse(line):
        line = strip_comment(line)
        if not line:
            return None
        fields = _csv_split(line)
        if not cols:
            names = {"NUMBER": "num", "TG": "num", "TALKGROUP": "num",
                     "NAME": "name", "NETWORK": "net", "NET": "net"}
            for i, nm in enumerate(fields):
                key = names.get(nm.strip().upper())
                if key and key not in cols:
                    cols[key] = i
            if not all(k in cols for k in ("num", "name")):
                raise LineError("bad header")
            return None
        get = lambda k: fields[cols[k]].strip() if k in cols and cols[k] < len(fields) else ""
        e = Entry(TALK_GROUP)
        n = u32_dec(get("num"))
        if n is None:
            raise LineError("bad value")
        e.number = n
        name = get("name")
        if not name:
            raise LineError("bad value")
        e.name = clean_text(name, NAME_LEN)
        e.loc = clean_text(get("net"), LOC_LEN)
        return e

    return parse


# file-type key -> (default filename, line parser factory)
PARSERS = {
    "dmr": ("DMR_Hosts.txt", lambda: parse_dmr),
    "xlx": ("XLXHosts.txt", lambda: parse_xlx),
    "ysf": ("YSFHosts.txt", lambda: parse_ysf),
    "fcs": ("FCS_Hosts.txt", lambda: parse_fcs),
    "m17": ("M17Hosts.txt", lambda: parse_m17),
    "p25": ("P25Hosts.txt", lambda: parse_p25),
    "nxdn": ("NXDNHosts.txt", lambda: parse_nxdn),
    "xrf": ("DExtra_Hosts.txt", lambda: parse_dextra),
    "ref": ("DPlus_Hosts.txt", lambda: parse_dplus),
    "dcs": ("DCS_Hosts.txt", lambda: parse_dcs),
    "repeaters": ("DStarRepeaters.csv", make_repeater_parser),
    "talkgroups": ("TalkGroups.csv", make_tg_parser),
}


def parse_text(kind, text):
    """Parse a whole file's text, returning (entries, lines, errors)."""
    parse = PARSERS[kind][1]()
    entries, lines, errors = [], 0, 0
    for raw in text.splitlines():
        lines += 1
        try:
            e = parse(raw)
            if e is not None:
                entries.append(e)
        except LineError:
            errors += 1
    return entries, lines, errors


def build(entries, built_unix, flags=0):
    out = bytearray(HEADER_LEN)
    out[0:4] = MAGIC
    out[4] = VERSION
    out[5] = flags & 0xFF
    struct.pack_into("<H", out, 6, 0)
    struct.pack_into("<I", out, 8, built_unix & 0xFFFFFFFF)
    struct.pack_into("<I", out, 12, len(entries))
    for e in entries:
        out += e.pack()
    crc = zlib.crc32(bytes(out)) & 0xFFFFFFFF
    out += struct.pack("<I", crc)
    return bytes(out)


def has_dvref_credit(data):
    """True if a DVDIR.BIN's header says it holds DVRef data."""
    return len(data) >= HEADER_LEN and data[0:4] == MAGIC and bool(data[5] & FLAG_DVREF)


# --- DVRef JSON (API list responses) ------------------------------------

def _dvref_items(text):
    """The list of records in a DVRef list response, or ValueError."""
    import json
    try:
        doc = json.loads(text)
    except ValueError as exc:
        raise ValueError("not JSON") from exc
    if not isinstance(doc, dict) or doc.get("status") != "success":
        raise ValueError("not a DVRef success response")
    data = doc.get("data")
    if isinstance(data, list):
        return data
    if isinstance(data, dict):
        for key in ("reflectors", "networks", "servers", "results"):
            if isinstance(data.get(key), list):
                return data[key]
        for v in data.values():
            if isinstance(v, list):
                return v
    raise ValueError("no record list in the response")


def _s(v):
    return v.strip() if isinstance(v, str) else ""


def _dvref_host(r):
    h = _s(r.get("dns")) or _s(r.get("ipv4"))
    return set_host(h)


def _dvref_port(r):
    p = r.get("port")
    if p is None or p == "":
        return 0
    if isinstance(p, bool) or not isinstance(p, int) or not 0 < p <= 65535:
        raise LineError("bad port")
    return p


def _dvref_record(parser, r):
    """One DVRef record -> a list of entries (DMR: one per server)."""
    if not isinstance(r, dict):
        raise LineError("not a record")
    if parser == "dmr":
        net = _s(r.get("network"))
        out = []
        for sv in r.get("servers") or []:
            if not isinstance(sv, dict):
                continue
            e = Entry(DMR_MASTER)
            e.name = clean_text(_s(sv.get("server")) or net, NAME_LEN)
            e.host = _dvref_host(sv)
            e.port = _dvref_port(sv)
            e.loc = clean_text(net, LOC_LEN)
            out.append(e)  # no password exists in DVRef data
        if not out:
            raise LineError("no servers")
        return out
    kind = {"ysf": YSF, "m17": M17, "p25": P25, "nxdn": NXDN}[parser]
    e = Entry(kind)
    des = _s(r.get("designator"))
    name = _s(r.get("name"))
    if kind == M17:
        # The host-file name form, M17-XXX.
        des = des or name
        if not des:
            raise LineError("no designator")
        e.name = clean_text(des if des.upper().startswith("M17-") else "M17-" + des, NAME_LEN)
        e.loc = clean_text(name or _s(r.get("country")), LOC_LEN)
    else:
        n = u32_dec(des)
        if n is None:
            raise LineError("bad number")
        e.number = n
        e.name = clean_text(name or des, NAME_LEN)
        e.loc = clean_text(_s(r.get("description")) or _s(r.get("country")), LOC_LEN)
    e.host = _dvref_host(r)
    e.port = _dvref_port(r)
    return [e]


def parse_dvref(parser, text):
    """Parse a DVRef list response: (entries, records, errors)."""
    items = _dvref_items(text)
    entries, errors = [], 0
    for r in items:
        try:
            entries.extend(_dvref_record(parser, r))
        except LineError:
            errors += 1
    return entries, len(items), errors


def default_cache_dir():
    return os.path.join(os.path.expanduser("~"), ".shackbox", "dvdir_cache")


def fetch_source(name, cache_dir, callsign, contact, force=False, now=None,
                 opener=None):
    """Return the body of DVRef list `name`, from the cache if it was fetched
    (or tried) under 6 hours ago, else from DVRef. The callsign and contact
    go only into the request headers, never into the cache."""
    import json
    import time
    s = SOURCES.get(name)
    if not s:
        raise KeyError(name)
    now = int(time.time()) if now is None else int(now)
    body_path = os.path.join(cache_dir, name + ".json")
    meta_path = os.path.join(cache_dir, name + ".meta.json")
    last = None
    try:
        with open(meta_path, "r", encoding="utf-8") as fh:
            last = int(json.load(fh).get("tried_unix"))
    except (OSError, ValueError, TypeError, AttributeError):
        last = None
    if not force and last is not None and 0 <= now - last < MIN_REFETCH_S:
        if os.path.exists(body_path):
            with open(body_path, "r", encoding="utf-8") as fh:
                return fh.read()
        raise TooSoon(f"{name}: tried {now - last} s ago; DVRef allows one fetch "
                      f"every {MIN_REFETCH_S // 3600} h (wait, or --force)")
    if not callsign or not contact:
        raise ValueError("DVRef's anonymous tier needs --callsign and --contact")
    if opener is None:
        import urllib.request
        opener = urllib.request.urlopen
    import urllib.request
    req = urllib.request.Request(s["url"], headers={
        "User-Agent": USER_AGENT,
        "X-DVRef-Callsign": callsign,
        "X-DVRef-Contact": contact,
        "Accept": "application/json",
    })
    os.makedirs(cache_dir, exist_ok=True)
    # Record the try first, so a failed fetch also waits its 6 hours.
    with open(meta_path, "w", encoding="utf-8") as fh:
        json.dump({"source": name, "url": s["url"], "tried_unix": now}, fh)
    with opener(req, timeout=30) as resp:  # noqa: S310
        text = resp.read().decode("utf-8", "replace")
    _dvref_items(text)  # refuse to cache an error page
    tmp = body_path + ".tmp"
    with open(tmp, "w", encoding="utf-8") as fh:
        fh.write(text)
    os.replace(tmp, body_path)
    with open(meta_path, "w", encoding="utf-8") as fh:
        json.dump({"source": name, "url": s["url"], "tried_unix": now,
                   "fetched_unix": now}, fh)
    return text


# --- a reader, to verify round trips ------------------------------------

def read(data):
    if len(data) < HEADER_LEN or data[0:4] != MAGIC:
        raise ValueError("not a DVDIR.BIN")
    if data[4] != VERSION:
        raise ValueError("version")
    built_unix = struct.unpack_from("<I", data, 8)[0]
    count = struct.unpack_from("<I", data, 12)[0]
    body = count * REC_LEN
    total = HEADER_LEN + body + TRAILER_LEN
    if len(data) < total:
        raise ValueError("short")
    want = struct.unpack_from("<I", data, HEADER_LEN + body)[0]
    if zlib.crc32(data[:HEADER_LEN + body]) & 0xFFFFFFFF != want:
        raise ValueError("crc")
    out = []
    for i in range(count):
        at = HEADER_LEN + i * REC_LEN
        r = data[at:at + REC_LEN]
        e = Entry(r[0])
        e.supported = r[1] != 0
        e.number = struct.unpack_from("<I", r, 4)[0]
        e.port = struct.unpack_from("<H", r, 8)[0]
        e.flags = struct.unpack_from("<H", r, 10)[0]
        e.lat_e7 = struct.unpack_from("<i", r, 12)[0]
        e.lon_e7 = struct.unpack_from("<i", r, 16)[0]
        e.name = bytes(r[20:44])
        e.host = bytes(r[44:108])
        e.loc = bytes(r[108:132])
        out.append(e)
    return built_unix, out


def collect_from_dir(folder):
    entries = []
    report = []
    for kind, (fname, _) in PARSERS.items():
        path = os.path.join(folder, fname)
        if not os.path.exists(path):
            continue
        with open(path, "r", encoding="utf-8", errors="replace") as fh:
            es, lines, errs = parse_text(kind, fh.read())
        entries.extend(es)
        report.append((kind, len(es), lines, errs))
    return entries, report


def main(argv=None):
    ap = argparse.ArgumentParser(description="Build DVDIR.BIN for ShackBox.")
    ap.add_argument("-o", "--out", default="DVDIR.BIN", help="output card file")
    ap.add_argument("--dir", help="read every known list file from this folder")
    ap.add_argument("--from", dest="froms", action="append", default=[],
                    metavar="KIND=PATH", help="one list file, e.g. ysf=YSFHosts.txt")
    ap.add_argument("--built-unix", type=int, default=0,
                    help="build time (seconds since the Unix epoch); 0 unknown")
    ap.add_argument("--fetch", action="store_true",
                    help="download enabled sources (OFF by default)")
    ap.add_argument("--enable", action="append", default=[],
                    help="a source name to download (only if its terms are confirmed)")
    ap.add_argument("--callsign", default="",
                    help="your callsign, sent to DVRef only (its anonymous tier needs it)")
    ap.add_argument("--contact", default="",
                    help="an email or https:// URL for DVRef's X-DVRef-Contact header")
    ap.add_argument("--cache-dir", default=None,
                    help="where downloaded lists are cached (default ~/.shackbox/dvdir_cache)")
    ap.add_argument("--force", action="store_true",
                    help="fetch even if the list was fetched under 6 hours ago")
    ap.add_argument("--list-sources", action="store_true",
                    help="print the known download sources and their terms status")
    ap.add_argument("--selftest", action="store_true",
                    help="build from the bundled made-up samples and verify")
    args = ap.parse_args(argv)

    if args.list_sources:
        for name, s in SOURCES.items():
            print(f"{name}: {s['url']}\n  terms_ok={s['terms_ok']} - {s['terms']}")
        return 0

    if args.selftest:
        return selftest()

    entries = []
    report = []
    dvref = False
    if args.dir:
        es, rep = collect_from_dir(args.dir)
        entries.extend(es)
        report.extend(rep)
    for item in args.froms:
        if "=" not in item:
            print(f"--from needs KIND=PATH, got {item!r}", file=sys.stderr)
            return 2
        kind, path = item.split("=", 1)
        if kind in SOURCES:  # a DVRef list saved as JSON
            with open(path, "r", encoding="utf-8", errors="replace") as fh:
                try:
                    es, lines, errs = parse_dvref(SOURCES[kind]["parser"], fh.read())
                except ValueError as exc:
                    print(f"{path}: {exc}", file=sys.stderr)
                    return 2
            entries.extend(es)
            report.append((kind, len(es), lines, errs))
            dvref = True
            continue
        if kind not in PARSERS:
            print(f"unknown kind {kind!r}; known: {', '.join(PARSERS)}", file=sys.stderr)
            return 2
        with open(path, "r", encoding="utf-8", errors="replace") as fh:
            es, lines, errs = parse_text(kind, fh.read())
        entries.extend(es)
        report.append((kind, len(es), lines, errs))

    if args.fetch:
        got = fetch_enabled(args.enable, report, callsign=args.callsign,
                            contact=args.contact, cache_dir=args.cache_dir,
                            force=args.force)
        entries.extend(got)
        dvref = dvref or bool(got)

    if not entries:
        print("no entries: pass --dir, --from or --fetch (see --list-sources)",
              file=sys.stderr)
        return 1

    built = args.built_unix
    if dvref and built == 0:
        import time
        built = int(time.time())
    data = build(entries, built, flags=FLAG_DVREF if dvref else 0)
    with open(args.out, "wb") as fh:
        fh.write(data)
    for kind, kept, lines, errs in report:
        print(f"  {kind}: {kept} kept, {lines} lines, {errs} skipped")
    print(f"wrote {args.out}: {len(entries)} entries, {len(data)} bytes")
    if dvref:
        print(ATTRIBUTION)
    return 0


def fetch_enabled(enable, report, callsign="", contact="", cache_dir=None,
                  force=False, now=None, opener=None):
    out = []
    cache_dir = cache_dir or default_cache_dir()
    for name in enable:
        s = SOURCES.get(name)
        if not s:
            print(f"unknown source {name!r}; known: {', '.join(SOURCES)}", file=sys.stderr)
            continue
        if not s["terms_ok"]:
            print(f"source {name!r} not enabled: {s['terms']}", file=sys.stderr)
            continue
        try:
            text = fetch_source(name, cache_dir, callsign, contact, force=force,
                                now=now, opener=opener)
            es, lines, errs = parse_dvref(s["parser"], text)
        except (TooSoon, ValueError, OSError) as exc:
            print(f"{name}: not fetched: {exc}", file=sys.stderr)
            continue
        out.extend(es)
        report.append((name, len(es), lines, errs))
    return out


def selftest():
    here = os.path.dirname(os.path.abspath(__file__))
    folder = os.path.join(here, "dvdir_samples")
    entries, report = collect_from_dir(folder)
    assert entries, "no sample entries parsed"
    # The DMR password from the sample must never be in the entry bytes.
    for e in entries:
        blob = e.name + e.host + e.loc
        assert b"S3CR3TPW" not in blob, "password leaked into an entry"
    data = build(entries, 1_765_000_000)
    assert b"S3CR3TPW" not in data, "password leaked into the card file"
    built_unix, back = read(data)
    assert built_unix == 1_765_000_000
    assert len(back) == len(entries), "round-trip count mismatch"
    for a, b in zip(entries, back):
        assert a.kind == b.kind and a.number == b.number and a.host == b.host, "round trip"
    # Support flags for REF/DCS must be off.
    kinds = {e.kind for e in entries}
    assert DSTAR_XRF in kinds and DSTAR_REF in kinds
    for e in entries:
        if e.kind in UNSUPPORTED:
            assert not e.supported
    # A single-byte flip must break the CRC.
    bad = bytearray(data)
    bad[HEADER_LEN + 5] ^= 0xFF
    try:
        read(bytes(bad))
        raise AssertionError("corrupt file accepted")
    except ValueError:
        pass
    print(f"selftest OK: {len(entries)} entries from {len(report)} lists, "
          f"{len(data)} bytes, round trip and CRC checked, no password leak")
    return 0


if __name__ == "__main__":
    sys.exit(main())
