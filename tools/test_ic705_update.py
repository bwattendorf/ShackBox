#!/usr/bin/env python3
"""Host test of tools/ic705_update.py's file check against a fake USB
console that answers as src/remote/console.c does (the line echoed, the
answer, the prompt; put: "ready", the bytes, "ok ..."): all the files are
checked before any is sent, so that a radio that would refuse one (an
older BOOT.BIN or APP.BIN, whose put took at most 1572864 bytes of a
BOOT.BIN or APP.BIN; a file with a bad header) is left as it was. Found
loading beta.2 (APP.BIN 1698496 bytes): DSPPROG.BIN, WORLD.MAP and
BOOT.BIN were written, then APP.BIN was refused. The SAT page's files go
as FILE=SAT\\TLE.TXT and FILE=SAT\\SATS.TXT, size-checked first; any other
name with a folder is refused before anything is sent, as is a SAT file to
a radio whose "info" does not list them. --get NAME takes a file off the
card (src/remote/transfer.c cmd_get) and writes it only if its size and
CRC are right: a byte changed on the way, the radio's error part way
(transmitting), a refusal (WIFI.TXT; anything but the log over the
network) or an older radio without get leave nothing written and say why.

    python3 tools/test_ic705_update.py

Prints "test_ic705_update: N checks, M failed" as the other tests do.
"""
import contextlib
import io
import os
import struct
import sys
import tempfile
import types
import zlib
from pathlib import Path

# the tool imports pyserial; this test needs none of it
if "serial" not in sys.modules:
    try:
        import serial  # noqa: F401
        import serial.tools.list_ports  # noqa: F401
    except ImportError:
        fake = types.ModuleType("serial")
        fake.SerialException = OSError
        fake.tools = types.SimpleNamespace(list_ports=types.SimpleNamespace(comports=lambda: []))
        sys.modules["serial"] = fake
        sys.modules["serial.tools"] = fake.tools
        sys.modules["serial.tools.list_ports"] = fake.tools.list_ports

sys.path.insert(0, str(Path(__file__).resolve().parent))
import ic705_update as U  # noqa: E402

checks = failed = 0
STAGE_MAX = 1572864                     # src/include/board.h: an older radio's put of BOOT.BIN, APP.BIN


def ok(cond, what):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("FAIL: " + what)


class FakeConsole:
    """pyserial's Serial, as the tool uses it, on a fake radio: @streams,
    a new radio (its put takes a big BOOT.BIN or APP.BIN); else an older
    one, which refuses them as beta.2's did."""

    def __init__(self, streams, sat=False):
        self.streams = streams
        self.sat = sat                  # its put takes SAT\TLE.TXT and SAT\SATS.TXT
        self.out = bytearray(b"\r\nIC-705 SD boot test\r\n" + U.PROMPT)
        self.line = b""
        self.taking = None              # put under way: [name, bytes left, data]
        self.card = {}                  # what was written: name -> bytes
        self.dtr = False
        # get (src/remote/transfer.c cmd_get): the files it has, the cable
        # (else the network), a console without get (an older radio), a
        # byte changed on the way, a transmission beginning at a byte
        self.files = {}
        self.local = True
        self.has_get = True
        self.flip = None
        self.tx_at = None

    def get(self, name):
        name = name.replace("/", "\\").upper()
        if name.rsplit("\\", 1)[-1] == "WIFI.TXT":
            return b"error: %s: it holds the Wi-Fi and console passwords: never sent\r\n" % name.encode()
        if not self.local and name not in ("LOG.TXT", "LOG1.TXT", "LOG2.TXT", "LOG3.TXT"):
            return (b"error: %s: over the network only the log is sent (LOG.TXT, LOG1.TXT..LOG3.TXT);"
                    b" other files over the USB cable\r\n" % name.encode())
        if name not in self.files:
            return b"error: %s: no such file\r\n" % name.encode()
        data = bytearray(self.files[name])
        if self.tx_at is not None:
            data[self.tx_at:] = bytes(len(data) - self.tx_at)
            tail = b"error: transmitting at byte %d; the rest were zeros\r\n" % self.tx_at
        else:
            tail = b"crc %08x\r\n" % (zlib.crc32(data) & 0xFFFFFFFF)
        if self.flip is not None:
            data[self.flip] ^= 1        # after its CRC: changed on the way
        return b"get %s %d 0 %d\r\n" % (name.encode(), len(data), len(data)) + bytes(data) + tail

    def answer(self, words):
        if words[:2] == ["log", "off"]:
            return b""
        if words and words[0] == "get":
            if not self.has_get:
                return b"unknown command: get (try help)\r\n"
            return self.get(words[1])
        if words and words[0] == "echo":
            return " ".join(words[1:]).encode() + b"\r\n"
        if words == ["info"]:
            text = b"IC-705 SD boot test\r\nUSB address 5\r\ncard: SDHC, FAT32\r\n"
            if self.streams:
                text += b"put: big BOOT.BIN, APP.BIN streamed (checked as they arrive)\r\n"
            if self.sat:
                text += b"put: SAT\\TLE.TXT and SAT\\SATS.TXT to their folder\r\n"
            return text
        if words and words[0] == "put":
            name, size = words[1], int(words[2])
            if "\\" in name or "/" in name:     # transfer.c: only these, each to its limit
                limits = {"SAT\\TLE.TXT": 49152, "SAT\\SATS.TXT": 8192} if self.sat else {}
                if name not in limits:
                    return b"usage: put NAME SIZE CRC [DATE TIME]\r\n"
                if size > limits[name]:
                    return b"error: %s: %d bytes; it takes at most %d\r\n" % (
                        name.encode(), size, limits[name])
            if not self.streams and size > STAGE_MAX and name in ("BOOT.BIN", "APP.BIN"):
                return b"error: at most %d bytes\r\n" % STAGE_MAX
            self.taking = [name, size, bytearray()]
            return None                 # "ready", then the bytes
        return b"unknown command\r\n"

    def write(self, b):
        for c in b:
            if self.taking:
                t = self.taking
                t[2].append(c)
                t[1] -= 1
                if not t[1]:
                    self.card[t[0]] = bytes(t[2])
                    self.out += b"ok %s %d bytes written\r\n" % (t[0].encode(), len(t[2])) + U.PROMPT
                    self.taking = None
                continue
            if c == 0x0D:
                self.out += b"\r\n"
                line, self.line = self.line, b""
                text = self.answer(line.decode().split())
                if text is None:
                    self.out += b"ready\r\n"
                else:
                    self.out += text + U.PROMPT
            elif c == 0x15:
                self.line = b""
            else:
                self.line += bytes([c])
                self.out += bytes([c])  # the echo
        return len(b)

    def read(self, n):
        got, self.out = bytes(self.out[:n]), self.out[n:]
        return got

    @property
    def in_waiting(self):
        # pyserial's: what has come and not been read (upstream's sync
        # reads all of it at once, ee4b374)
        return len(self.out)

    def flush(self):
        pass


def radio(streams, sat=False):
    r = U.Radio.__new__(U.Radio)
    r.s = FakeConsole(streams, sat)
    r.buf = b""
    return r


def program(path, size, load=0x20100000, damage=None):
    image = bytes((i * 13 + 7) & 0xFF for i in range(size - 512))
    head = struct.pack("<8sIIIII", b"IC705SDB", 1, load, len(image), load, zlib.crc32(image))
    head += struct.pack("<I", zlib.crc32(head))
    data = bytearray(head + bytes(512 - len(head)) + image)
    if damage is not None:
        data[damage] ^= 0x40
    Path(path).write_bytes(data)


def send(streams, specs, sat=False, get=(), out=None, setup=None):
    """The tool run with @specs (and --get each of @get, --out @out) on a
    fake radio, as from the command line; @setup(console) first: (what it
    wrote, the exit or None, what it printed)"""
    r = radio(streams, sat)
    if setup:
        setup(r.s)
    a = types.SimpleNamespace(port="socket://fake", password=None, files=specs, load=[], ls=False,
                              cmd=[], go=None, shot=None, restart=False, run=False, boot=False,
                              timeout=1, wait=1, get=list(get), out=out)
    out = io.TextIOWrapper(io.BytesIO())
    err = io.StringIO()
    stop = None
    radio_class, U.Radio = U.Radio, lambda url: r
    try:
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            U.run(a)
    except SystemExit as e:
        stop = e.code
    finally:
        U.Radio = radio_class
    out.seek(0)
    return r.s.card, stop, out.read() + err.getvalue()


def port(device, vid=0x1209, pid=0x0001, location=None, interface=None, description="n/a"):
    """a pyserial ListPortInfo as the tool reads it"""
    return types.SimpleNamespace(device=device, vid=vid, pid=pid, location=location,
                                 interface=interface, description=description)


def find_console():
    """The console found as before, and never the CI-V port that SET >
    Function > CI-V USB adds next to it (docs/CIV.md), in either order, on
    Windows (":x.N") and Linux (":1.N", the interface's name)."""
    alone = [port("COM5", location="1-2:x.0")]
    ok(U.console_port(alone) == "COM5", "the console alone (Windows)")
    ok(U.console_port([port("/dev/ttyACM0", location=None)]) == "/dev/ttyACM0",
       "the console alone, no location (an older pyserial)")
    ok(U.console_port([port("/dev/ttyACM0", location="3-1:1.0")]) == "/dev/ttyACM0", "the console alone (Linux)")
    ok(U.console_port([port("COM3", vid=0x0403, pid=0x6001, location="1-1:x.0")]) is None,
       "another device's port is not the radio")
    ok(U.console_port([]) is None, "no port")
    for pair in ([port("COM5", location="1-2:x.0"), port("COM6", location="1-2:x.2")],
                 [port("COM6", location="1-2:x.2"), port("COM5", location="1-2:x.0")],
                 [port("/dev/ttyACM1", location="3-1:1.2", interface="ShackBox CI-V"),
                  port("/dev/ttyACM0", location="3-1:1.0", interface="ShackBox console")]):
        want = "COM5" if pair[0].device.startswith("COM") else "/dev/ttyACM0"
        ok(U.console_port(pair) == want, "the console, not the CI-V port: %s" % [p.location for p in pair])
    ok(U.console_port([port("COM6", location="1-2:x.2")]) is None, "the CI-V port alone is not the console")
    ok(U.console_port([port("/dev/ttyACM1", location=None, interface="ShackBox CI-V")]) is None,
       "the CI-V port by its name alone")


def gets(d):
    """--get: the file written only when its size and CRC are right (a
    byte changed on the way, an error part way, a refusal: nothing
    written, and a file there already kept); the radio's reasons shown;
    an older radio without get named as such."""
    log = bytes((i * 7 + 3) % 251 for i in range(300000))
    scan = b"FREQUENCY,MODE\r\n146.520,FM\r\n" * 50
    files = {"LOG.TXT": log, "LOG1.TXT": b"older\n" * 999, "LOGS\\SCANLOG.CSV": scan,
             "WIFI.TXT": b"SSID=x\r\nPASSWORD=y\r\n", "SETTINGS.BIN": bytes(1000)}

    def card(local=True, **kw):
        def setup(c):
            c.files = dict(files)
            c.local = local
            for k, v in kw.items():
                setattr(c, k, v)
        return setup

    here = os.getcwd()
    os.chdir(d)
    try:
        # the log, saved as LOG.TXT here, byte for byte
        _, stop, out = send(True, [], get=["LOG.TXT"], setup=card())
        ok(stop is None, "get LOG.TXT: no stop (%r %r)" % (stop, out))
        ok(Path("LOG.TXT").read_bytes() == log, "LOG.TXT byte for byte")
        ok("300000 bytes" in out and "CRC %08x" % zlib.crc32(log) in out, "what it says: %r" % out)
        # two at once, any case, a folder of the layout as FOLDER/NAME
        _, stop, out = send(True, [], get=["log1.txt", "logs/scanlog.csv"], setup=card())
        ok(stop is None and Path("LOG1.TXT").read_bytes() == files["LOG1.TXT"]
           and Path("SCANLOG.CSV").read_bytes() == scan, "LOG1.TXT and LOGS/SCANLOG.CSV (%r)" % out)
        # --out
        _, stop, out = send(True, [], get=["LOG.TXT"], out=os.path.join(d, "bug-report.txt"),
                            setup=card())
        ok(stop is None and Path("bug-report.txt").read_bytes() == log, "--out (%r)" % out)
        # over Wi-Fi: the log, as over the cable
        Path("LOG.TXT").unlink()
        _, stop, out = send(True, [], get=["LOG.TXT"], setup=card(local=False))
        ok(stop is None and Path("LOG.TXT").read_bytes() == log, "the log over the network (%r)" % out)

        # a byte changed on the way: nothing written, the old file kept
        Path("LOG.TXT").write_bytes(b"the old one")
        _, stop, out = send(True, [], get=["LOG.TXT"], setup=card(flip=123456))
        ok(stop is not None and "CRC differs" in str(stop), "a changed byte: stopped (%r)" % stop)
        ok(Path("LOG.TXT").read_bytes() == b"the old one", "a changed byte: the old LOG.TXT kept")
        ok(not Path("LOG.TXT.part").exists(), "no part file left")
        # the radio began transmitting part way: its error, nothing written
        _, stop, out = send(True, [], get=["LOG.TXT"], setup=card(tx_at=8192))
        ok(stop is not None and "transmitting at byte 8192" in str(stop) and "nothing written" in str(stop),
           "transmitting part way: stopped, why (%r)" % stop)
        ok(Path("LOG.TXT").read_bytes() == b"the old one", "transmitting part way: the old LOG.TXT kept")
        # refused: WIFI.TXT (over the cable too), other files over the
        # network, a missing file; the radio's reason shown, nothing written
        for name, local, why in (("WIFI.TXT", True, "passwords"), ("CONFIG/WIFI.TXT", True, "passwords"),
                                 ("SETTINGS.BIN", False, "only the log"),
                                 ("LOGS/SCANLOG.CSV", False, "only the log"),
                                 ("NOPE.TXT", True, "no such file")):
            leaf = name.split("/")[-1]
            if Path(leaf).exists():
                Path(leaf).unlink()     # (from a get above)
            _, stop, out = send(True, [], get=[name], setup=card(local=local))
            ok(stop is not None and why in str(stop) and not Path(leaf).exists(),
               "get %s refused (%r)" % (name, stop))
        # an older radio: no get
        _, stop, out = send(True, [], get=["LOG.TXT"], setup=card(has_get=False))
        ok(stop is not None and "has no get" in str(stop) and Path("LOG.TXT").read_bytes() == b"the old one",
           "an older radio: why (%r)" % stop)
    finally:
        os.chdir(here)


def main():
    with tempfile.TemporaryDirectory() as d:
        gets(d)
    with tempfile.TemporaryDirectory() as d:
        dsp = os.path.join(d, "DSPPROG.BIN")
        Path(dsp).write_bytes(bytes(53700))
        wmap = os.path.join(d, "WORLD.MAP")
        Path(wmap).write_bytes(bytes(5620))
        boot = os.path.join(d, "BOOT.BIN")
        program(boot, 89636, load=0x20700000)
        app = os.path.join(d, "APP.BIN")
        program(app, 1698496)           # beta.2's size
        small = os.path.join(d, "small", "APP.BIN")
        os.mkdir(os.path.dirname(small))
        program(small, 1000000)
        beta2 = [dsp, wmap, boot, app]

        # an older radio: beta.2's set refused before any is sent
        card, stop, err = send(False, beta2)
        ok(card == {}, "an older radio: nothing written (got %s)" % sorted(card))
        ok(stop is not None and "nothing sent" in str(stop), "an older radio: the tool stops (%r)" % stop)
        ok("APP.BIN: 1698496 bytes" in err and "card reader" in err, "the reason, and what to do: %r" % err)

        # ... but a set that fits it goes
        card, stop, err = send(False, [dsp, boot, small])
        ok(stop is None, "an older radio, files that fit: no stop (%r %r)" % (stop, err))
        ok(sorted(card) == ["APP.BIN", "BOOT.BIN", "DSPPROG.BIN"], "all three written: %s" % sorted(card))

        # a new radio: all of beta.2's, byte for byte
        card, stop, err = send(True, beta2)
        ok(stop is None, "a new radio: no stop (%r %r)" % (stop, err))
        ok(sorted(card) == ["APP.BIN", "BOOT.BIN", "DSPPROG.BIN", "WORLD.MAP"], "all four: %s" % sorted(card))
        ok(card.get("APP.BIN") == Path(app).read_bytes(), "APP.BIN byte for byte")

        # a damaged APP.BIN last: not even the first file goes
        bad = os.path.join(d, "bad", "APP.BIN")
        os.mkdir(os.path.dirname(bad))
        program(bad, 1698496, damage=100000)
        card, stop, err = send(True, [dsp, wmap, boot, bad])
        ok(card == {}, "a bad APP.BIN: nothing written (got %s)" % sorted(card))
        ok("image CRC wrong" in err, "its reason: %r" % err)

        program(bad, 1698496, damage=0)
        card, stop, err = send(True, [dsp, bad])
        ok(card == {} and "no IC705SDB header" in err, "no header: nothing written (%r)" % err)

        program(bad, 1698496, load=0x20600000)
        card, stop, err = send(True, [dsp, bad])
        ok(card == {} and "load address out of range" in err, "past APP_MAX: nothing written (%r)" % err)

        # a missing file or a bad name: nothing sent either
        card, stop, err = send(True, [dsp, os.path.join(d, "NONE.BIN")])
        ok(card == {} and "NONE.BIN" in err, "a missing file: nothing written (%r)" % err)
        card, stop, err = send(True, [dsp, wmap + "=TOOLONGNAME.MAP"])
        ok(card == {} and "8.3" in err, "a bad name: nothing written (%r)" % err)

        # the SAT page's files: FILE=SAT\TLE.TXT (or SAT/TLE.TXT, any case)
        tle = os.path.join(d, "amateur.txt")
        Path(tle).write_bytes(b"ISS (ZARYA)\r\n1 25544U ...\r\n2 25544 ...\r\n" * 300)
        sats = os.path.join(d, "sats.txt")
        Path(sats).write_bytes(b"25544 145.800 FM ISS\n")
        card, stop, err = send(True, [tle + "=SAT\\TLE.TXT", sats + "=sat/sats.txt"], sat=True)
        ok(stop is None, "SAT files: no stop (%r %r)" % (stop, err))
        ok(sorted(card) == ["SAT\\SATS.TXT", "SAT\\TLE.TXT"], "both, as SAT\\NAME: %s" % sorted(card))
        ok(card.get("SAT\\TLE.TXT") == Path(tle).read_bytes(), "TLE.TXT byte for byte")
        card, stop, err = send(True, [tle + "=Sat/Tle.Txt"], sat=True)
        ok(sorted(card) == ["SAT\\TLE.TXT"], "SAT/TLE.TXT in any case: %s" % sorted(card))

        # at the limits exactly: sent; one byte over: nothing sent, not
        # even the files before it
        Path(tle).write_bytes(b"x" * 49152)
        Path(sats).write_bytes(b"x" * 8192)
        card, stop, err = send(True, [tle + "=SAT\\TLE.TXT", sats + "=SAT\\SATS.TXT"], sat=True)
        ok(stop is None and len(card) == 2, "at the limits: both sent (%r %r)" % (stop, err))
        for path, name, limit in ((tle, "SAT\\TLE.TXT", 49152), (sats, "SAT\\SATS.TXT", 8192)):
            Path(path).write_bytes(b"x" * (limit + 1))
            card, stop, err = send(True, [dsp, path + "=" + name], sat=True)
            ok(card == {} and stop is not None and "at most %d" % limit in err,
               "%s one byte too big: nothing written (%r %r)" % (name, card, err))
            Path(path).write_bytes(b"x" * 100)

        # other folders and names, traversal: refused before anything goes
        for name in ("SAT\\APP.BIN", "BBS\\TLE.TXT", "SAT\\..\\APP.BIN", "..\\TLE.TXT",
                     "SAT\\SUB\\TLE.TXT", "\\SAT\\TLE.TXT", "SAT\\", "SAT/../TLE.TXT"):
            card, stop, err = send(True, [dsp, tle + "=" + name], sat=True)
            ok(card == {} and stop is not None and "8.3" in err,
               "%s refused, nothing written (%r %r)" % (name, card, err))

        # a radio whose put takes no SAT files: nothing sent, and why
        card, stop, err = send(True, [dsp, tle + "=SAT\\TLE.TXT"], sat=False)
        ok(card == {} and stop is not None and "writes no SAT files" in err,
           "an older radio: SAT\\TLE.TXT not sent (%r %r)" % (card, err))
        ok(U.card_name("sat/tle.txt") == "SAT\\TLE.TXT", "card_name")

        # the check itself, against the radio's (card.c check_header)
        data = Path(app).read_bytes()
        try:
            ok(U.check_program(data, 0x20700000) is None, "beta.2-sized APP.BIN passes")
            ok(U.check_program(data[:-1], 0x20700000) == "size differs from the header", "one byte short")
            ok(U.good_name("APP.BIN") and U.good_name("LOG") and not U.good_name("A.BCDE")
               and not U.good_name("A B.TXT") and not U.good_name(".BIN"), "8.3 names")
        except AttributeError as e:
            ok(False, "the tool has no file check: %s" % e)

    find_console()
    print("test_ic705_update: %d checks, %d failed" % (checks, failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
