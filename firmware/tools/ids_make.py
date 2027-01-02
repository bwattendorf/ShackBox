#!/usr/bin/env python3
"""IDS.BIN, the radio's list of DMR IDs, made on a PC from the list you
downloaded:

    python3 tools/ids_make.py user.csv IDS.BIN

user.csv is RadioID.net's user list as it is, downloaded by you in your
browser (radioid.net > Database > Dumps). This program fetches nothing and
sends nothing. Copy IDS.BIN to \\SHACKBOX\\CONFIG on the radio's card, or copy
user.csv itself there and let the radio make it (DV GW > SETUP > LINKS >
IDs).

The columns are found by their names: RADIO_ID and CALLSIGN must be there;
FIRST_NAME, CITY, STATE and COUNTRY may be. The last name is not kept. The
file's layout is in src/app/ids.c; each text is stored once, so the file is
a little smaller than the one the radio makes, and the answers are the same.
"""
import csv
import os
import re
import struct
import sys
import zlib

BLOCK, HEAD, CHUNK = 4096, 4096, 16
NOWHERE = b"\xff" * 4          # a place the readers take as none (0 in a record is "as the one before")
# an ID's step, a call, a name, a place, a place elsewhere: each number is a
# class (2 bits) and that class's bits, counted on from the class before
WIDTH = ((1, 4, 8, 24), (1, 8, 12, 16), (6, 10, 13, 17), (1, 13, 16, 19), (3, 6, 12, 19))
COLUMNS = {"RADIOID": "id", "ID": "id", "DMRID": "id", "CALLSIGN": "call", "CALL": "call", "FIRSTNAME": "name",
           "FNAME": "name", "NAME": "name", "CITY": "city", "STATE": "state", "PROVINCE": "state",
           "STATEPROVINCE": "state", "COUNTRY": "country"}


def text(t, room):
    """@t as the radio keeps it: one space between words, @room bytes at most, whole letters"""
    t = " ".join(re.sub(r"[\x00-\x20\x7f]+", " ", t.replace("\ufffd", "?")).split(" ")).strip(" ")
    return t.encode("utf-8", "replace")[:room].decode("utf-8", "ignore").encode()


def records(path):
    """the list's people by ID, and how many lines were none"""
    with open(path, encoding="utf-8-sig", errors="replace", newline="") as f:
        first = f.readline()
        sep = min((first.index(c), c) for c in ",;\t" if c in first)[1] if re.search("[,;\t]", first) else ","
        col = {}
        for i, name in enumerate(next(csv.reader([first], delimiter=sep), [])):
            what = COLUMNS.get(re.sub("[^A-Z]", "", name.upper()))
            if what:
                col.setdefault(what, i)
        if "id" not in col or "call" not in col:
            sys.exit(path + ": not a list of DMR IDs (no RADIO_ID and CALLSIGN in its first line)")
        out, bad = {}, 0
        for line in f:                  # a line's end ends a record: a stray quote costs one line
            row = next(csv.reader([line.rstrip("\r\n")], delimiter=sep), [])
            if not row:
                continue

            def get(what):
                return row[col[what]] if col.get(what, len(row)) < len(row) else ""
            number, call = get("id").strip(" "), get("call").replace(" ", "").upper()
            if not re.fullmatch("[0-9]+", number) or not 0 < int(number) <= 9999999 or \
                    not re.fullmatch("[A-Z0-9/-]{1,15}", call) or int(number) in out:
                bad += 1
                continue
            out[int(number)] = (call.encode(), text(get("name"), 47), text(get("city"), 39), text(get("state"), 31),
                                text(get("country"), 31))
    return sorted(out.items()), bad


class Once:
    """texts stored once, by number"""
    def __init__(self):
        self.no, self.all = {}, []

    def __call__(self, t):
        if t not in self.no:
            self.no[t] = len(self.all)
            self.all.append(t)
        return self.no[t]

    def file(self):
        """count, where each 16th entry is, then the entries: bytes shared with the one before, the rest"""
        at, body, before = [], bytearray(), b""
        for i, t in enumerate(self.all):
            same = 0
            if i % CHUNK == 0:
                at.append(len(body))
            else:
                while same < min(len(t), len(before)) and t[same] == before[same]:
                    same += 1
            body += bytes((same, len(t) - same)) + t[same:]
            before = t
        start = 4 + 4 * len(at)
        return struct.pack("<I%dI" % len(at), len(self.all), *(start + a for a in at)) + bytes(body)


def number(field, v):
    for c, w in enumerate(WIDTH[field]):
        if v < 1 << w or c == 3:
            return format(c, "02b") + (format(v, "0%db" % w))
        v -= 1 << w


def other_place(other, v):
    """a place in another country, as ids_make.c: past 4095 of them, and for none at all, the entry that is no place"""
    if v not in other.no and len(other.all) - (NOWHERE in other.no) == 4095:
        v = NOWHERE
    return number(3, 1) + number(4, other(v))


def word(t):
    return format(len(t), "08b") + "".join(format(b, "08b") for b in t)


def make(people):
    names, lands, states, places, other = Once(), Once(), Once(), Once(), Once()
    prefix = bytearray(b"\xff" * 1000)
    first, blocks = [], bytearray()
    bits, n, last = [], 0, 0
    size = 0

    def end():
        b = "".join(bits).ljust((BLOCK - 4) * 8, "0")
        blocks.extend(struct.pack("<BBH", 0xD1, 0, n) + int(b, 2).to_bytes(BLOCK - 4, "big"))

    for i, (call, name, city, state, country) in people:
        land = lands(country) if country in lands.no or len(lands.all) < 254 else None
        rest = number(1, 1) + word(call) + number(2, names(name) + 1)
        if land is None:
            rest += other_place(other, NOWHERE)
        else:
            s = states(state) if state else 0xFFFF
            p = places(struct.pack(">H", s) + city)
            if prefix[i // 10000] == 0xFF:
                prefix[i // 10000] = land
            if prefix[i // 10000] == land:
                rest += number(3, p + 2)
            else:
                rest += other_place(other, struct.pack("<I", land << 24 | p))
        rec = (number(0, i - last) if n else "") + rest
        if size + len(rec) > (BLOCK - 4) * 8:
            end()
            bits, n, size, rec = [], 0, 0, rest
        if not n:
            first.append(i)
        bits.append(rec)
        size += len(rec)
        n += 1
        last = i
    end()
    if len(states.all) > 0xFFFF or len(names.all) > 1 << 17 or len(places.all) > 1 << 18:
        sys.exit("too many different names or places in it: not such a list")

    at = len(blocks)
    parts = [struct.pack("<%dI" % len(first), *first), bytes(prefix), lands.file()]
    index = at
    pre = index + len(parts[0])
    land_names = pre + 1000
    directory = land_names + len(parts[2])
    none = directory + 12 * len(lands.all)
    state_list = none + 4
    name_list = state_list + len(states.file())
    place_list = name_list + len(names.file())
    elsewhere = place_list + len(places.file())
    parts += [struct.pack("<3I", none, state_list, place_list) * len(lands.all), bytes(4), states.file(), names.file(),
              places.file(), b"".join(other.all)]
    body = bytes(blocks) + b"".join(parts)
    head = struct.pack("<4sB3x13I", b"ODID", 1, len(people), len(first), len(lands.all), HEAD, len(body), 0, index, pre,
                       land_names, directory, name_list, elsewhere, 0)[:56] + bytes(w for f in WIDTH for w in f)
    head += struct.pack("<I", zlib.crc32(head))
    return head.ljust(HEAD, b"\0") + body


def main():
    if len(sys.argv) != 3 or sys.argv[1].startswith("-"):
        sys.exit(__doc__.strip())
    people, bad = records(sys.argv[1])
    if not people or bad > len(people):
        sys.exit(sys.argv[1] + ": no list of DMR IDs in it")
    data = make(people)
    tmp = sys.argv[2] + ".tmp"
    with open(tmp, "wb") as f:
        f.write(data)
    os.replace(tmp, sys.argv[2])
    when = os.stat(sys.argv[1])
    os.utime(sys.argv[2], (when.st_atime, when.st_mtime))       # the list's date, as the radio shows it
    print("%s: %d calls, %d bytes; %d lines passed over" % (sys.argv[2], len(people), len(data), bad))


if __name__ == "__main__":
    main()
