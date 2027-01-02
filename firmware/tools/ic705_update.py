#!/usr/bin/env python3
"""Remote mode of the card's boot stage (src/boot, BOOT.BIN), over the
radio's USB serial port: update the programs on the card, look at the
screen, try code in RAM.

Start this first, then switch the radio on with the USB cable in: BOOT.BIN
waits a few seconds for the port to be opened, and stays in remote mode
when it is. Without a computer it starts APP.BIN.

    python3 tools/ic705_update.py APP.BIN --run           new APP.BIN, then start it
    python3 tools/ic705_update.py BOOT.BIN --boot         new BOOT.BIN, then restart
    python3 tools/ic705_update.py app.bin=APP.BIN         under another name
    python3 tools/ic705_update.py amateur.txt=SAT/TLE.TXT the SAT page's elements
                                                          (to \\IC-705\\SAT; SAT\\TLE.TXT
                                                          too, and SAT/SATS.TXT)
    python3 tools/ic705_update.py XARA.BIN=APPS/XARA.BIN  an app, to \\IC-705\\APPS
    python3 tools/ic705_update.py --card D:\\card\\IC-705 --restart
                                                          a whole card folder (below)
    python3 tools/ic705_update.py --ls                    the files in \\IC-705
    python3 tools/ic705_update.py --shot screen.png       what the LCD shows
    python3 tools/ic705_update.py --load t.bin@20600000 --go 20600000
                                                          code into RAM, call it
    python3 tools/ic705_update.py --cmd "md fcff770c 4"   any command, its answer
    python3 tools/ic705_update.py --get LOG.TXT           a file off the card: the log
                                                          (LOG1.TXT..LOG3.TXT the older
                                                          parts), saved as LOG.TXT here
    python3 tools/ic705_update.py --get LOGS/SCANLOG.CSV --out scan.csv
                                                          FOLDER/NAME of the card layout
    python3 tools/ic705_update.py --time                  this PC's UTC to the radio: FT8, JS8,
                                                          WSPR, satellites and POTA while the
                                                          GPS has no time (below)

--get checks the size and the CRC-32 the radio sends and writes the file
only if both are right (never a part of one). The radio never sends
WIFI.TXT, and over Wi-Fi only the log (LOG.TXT, LOG1.TXT..LOG3.TXT): other
files over the USB cable. Not while transmitting.

--time gives the radio this PC's clock, as UTC, for when its GPS has no
fix (indoors): the radio's "time set", then "time use" with the round
trip measured here, so that the radio knows how far off its time may be
(half the round trip). A round trip over 400 ms is not used: it is tried
5 times, then nothing is set. Over the USB cable only, with APP.BIN or an
app running (not the boot stage's remote mode). The radio runs FT8, JS8,
WSPR, the satellites and POTA on it for 2 hours, and only while its GPS
has no time; it goes along into a card app and back, and is forgotten at
power-off and at a restart: send it again then. It is only as right as this PC's
clock: have the PC set its clock from the Internet first. --time-check
shows the radio's time beside this PC's clock and changes nothing.

Over Wi-Fi, to APP.BIN's command line on TCP port 7050 (the radio's
address is on its WLAN Set page):

    python3 tools/ic705_update.py --host 192.168.1.50 APP.BIN --restart
    python3 tools/ic705_update.py --host 192.168.1.50 --shot screen.png

--restart starts the new APP.BIN at once, the network back some seconds
later; --run and --boot need the USB cable. --password (or the
environment's IC705_CONSOLE_PASSWORD) answers CONSOLE_PASSWORD in
WIFI.TXT. Sending files over Wi-Fi needs CONSOLE_PASSWORD set: without
one the radio refuses every put (and rm, load) on the network, so that
no one else on the network can replace its programs; --get and --shot
work either way.

Every file is checked before any is sent (its name; BOOT.BIN and APP.BIN
their header and CRC, and their size against what the radio's put takes,
from its "info"; an app its header, app block and CRC; FPGATEST.BIN and
DSPPROG.BIN their size; JS8JSC.BIN its size and SHA-256; never one of Icom's files: FPGA.BIN, *.DAT, an
update package, Icom's FPGA.BIN or DSPPROG.BIN by SHA-256), so that a
refusal leaves the card as it was.

--card FOLDER installs a card folder over the cable as a card reader would
(build/card/IC-705, a release's IC-705, a card made by shackbox-setup, or
the card's top with IC-705 in it): ShackBox's files in it (BOOT.BIN,
APP.BIN, DSPPROG.BIN, WORLD.MAP, SPLASH.BMP, FPGATEST.BIN, LANG.TXT,
LANG.FNT, IDS.BIN, JS8JSC.BIN), APPS/*.BIN and SAT/TLE.TXT, SAT/SATS.TXT, and the
Morse trainer's training files beside IC-705 (SHACKBOX/MORSE/NAME.TXT:
text only, at most 32768 bytes; never its own TRAINER.SET, PROGRESS.BIN,
SCORES.TXT), the street maps there (SHACKBOX/MAPS/NAME.O7M) and the BBS's
stories (BBS/NAME.Z3, NAME.LIC); never the rest of SHACKBOX, your files; all checked
first (the radio's "info" asked), then sent with the programs last
(BOOT.BIN the very last), then checked again on the radio (each put's
"ok NAME SIZE", the sizes in "ls"). Not sent, and said: FPGA.BIN, the
.dat packages and Firmware/ (made from your Icom package; they stay on the card),
SHA256SUMS.txt, and your own files (EEPROM backups, settings, WIFI.TXT,
logs). Any other file: nothing is sent.

The port is found by its USB ID (1209:0001), the console and not the CI-V
port next to it when SET > Function > CI-V USB is ON (docs/CIV.md), unless
--port or --host names it; with --port socket://127.0.0.1:4520 it talks to the emulator
(ic705_emu.py --usb 4520). The cable needs the Python package pyserial (python -m pip
install pyserial); --host works without it.
"""
import argparse
import calendar
import hashlib
import math
import os
import re
import random
import select
import socket
import sys
import time
import struct
import urllib.parse
import zlib

try:
    import serial
    import serial.tools.list_ports
except ImportError:
    serial = None                       # over the network NetPort does; the cable: no_pyserial

VID, PID = 0x1209, 0x0001
PROMPT = b"ic705> "
NET_PORT = 7050                         # APP.BIN's command line over Wi-Fi (src/wifi/netcon.c)

# What the radio's put takes (src/include/board.h, src/remote/transfer.c):
# a BOOT.BIN or APP.BIN is checked against where it must end; one bigger
# than the staging area is refused by a radio whose "info" lacks STREAMS
# (built before 2026-12-17), which checked them in RAM only
APP_MIN, APP_MAX, BOOT_MAX = 0x20010200, 0x20700000, 0x20800000
STAGE_MAX = 0x209C0000 - 0x20840000     # 1572864
STREAMS = "put: big BOOT.BIN, APP.BIN streamed"
PROGRAMS = {"BOOT.BIN": BOOT_MAX, "APP.BIN": APP_MAX}
# The only names with a folder the radio's put takes, each to \IC-705\SAT
# and up to the SAT page's limit (src/fs/sd_paths.h SDP_SAT_*_MAX,
# remote/transfer.c in_dir); a radio whose "info" lacks SAT_PUT (an older
# BOOT.BIN or APP.BIN) takes none
SAT_FILES = {"SAT\\TLE.TXT": 48 * 1024, "SAT\\SATS.TXT": 8 * 1024}
SAT_PUT = "put: SAT\\TLE.TXT and SAT\\SATS.TXT"


# An app (docs/APPS.md, src/lib/app_image.h): mkboot.py's program with the
# app block at byte 64; APPS\\NAME.BIN only to a radio whose "info" has APPS_PUT
APPS_PUT = "put: APPS\\NAME.BIN"
APP_BLOCK_AT, APP_MAGIC, APP_F_KNOWN = 64, b"SBXAPP1\0", 1
# The Morse trainer's training files (docs/MORSE.md, src/apps/morse/morse_card.h):
# \\SHACKBOX\\MORSE\\NAME.TXT, text only (printable ASCII, CR, LF), at most
# MORSE_FILE_MAX bytes; only to a radio whose "info" has MORSE_PUT. Never the
# trainer's own files (MORSE_OWN): it writes them, they are yours.
MORSE_PUT = "put: SHACKBOX\\MORSE\\NAME.TXT"
MORSE_DIR = "SHACKBOX\\MORSE\\"
MORSE_FILE_MAX = 32768
# Street maps and the BBS's stories (src/remote/transfer.c MAPS_PUT, BBS_PUT):
# \\SHACKBOX\\MAPS\\NAME.O7M, \\SHACKBOX\\BBS\\NAME.Z3 and its licence NAME.LIC;
# only to a radio whose "info" has MAPS_PUT
MAPS_PUT = "put: SHACKBOX\\MAPS\\NAME.O7M"
MAPS_DIR, MAP_MAX = "SHACKBOX\\MAPS\\", 512 << 20
BBS_DIR, STORY_MAX = "SHACKBOX\\BBS\\", 128 * 1024
MORSE_OWN = {"TRAINER.SET", "PROGRESS.BIN", "SCORES.TXT", "MORSE.TMP"}
# what ShackBox reads of these (src/fs/sd_paths.h SDP_FPGA_MAX, SDP_DSPPROG_MAX),
# FPGATEST.BIN being VA3BPF's FPGA design: not ours to read, its size only
SIZED = {"FPGATEST.BIN": 512 * 1024, "DSPPROG.BIN": 256 * 1024}
# The JS8 app's dictionary: only the one it takes (tools/release.py JS8_DICT_SHA256,
# src/app/js8_dict.h), 3.7 MB, so that a wrong one is not found out on the radio
JS8_DICT = "JS8JSC.BIN"
JS8_DICT_SIZE = 3748919
JS8_DICT_SHA256 = "174fe64bbdbcad5303ff48b644c06b9e9c1ff42acbbf1d09a1cb2d485535a667"
# Icom's files, never sent (tools/release.py: ICOM_PACKAGE_MAGIC, ICOM_SHA256;
# src/remote/transfer.c refuses them too; tools/test_ic705_update.py checks they agree)
ICOM_PACKAGE = b"D\x00wU"
ICOM_SHA256 = {
    "723e9067ac935e7d73299377912a5f04b4f18525837e3b3cabea482c96cda240": "Icom's FPGA.BIN (705E140)",
    "00ff825b4fccbe3793020d003db910aa27ade0e3e568c85ec41db1f8b108fe47": "Icom's DSPPROG.BIN (705E140)",
}


def card_name(name):
    """@name as the radio's put is given it: upper case, a slash as a
    backslash (SAT/TLE.TXT, sat\\tle.txt: SAT\\TLE.TXT)."""
    return name.replace("/", "\\").upper()


CIV_INTERFACE = 2                       # the CI-V port's (src/drivers/usb_desc.h USB_CIV_IF)


def is_console(p):
    """@p (a pyserial port) is the radio's console: its USB ID, and not the
    CI-V port that SET > Function > CI-V USB adds next to it (docs/CIV.md).
    pyserial ends the location with the interface (":1.2" on Linux,
    ":x.2" on Windows) and, on Linux, gives the interface's name."""
    if p.vid != VID or p.pid != PID:
        return False
    loc = getattr(p, "location", None) or ""
    tail = loc.rsplit(":", 1)[1] if ":" in loc else ""
    if "." in tail and tail.rsplit(".", 1)[1] == str(CIV_INTERFACE):
        return False
    for text in (getattr(p, "interface", None), getattr(p, "description", None)):
        if text and "CI-V" in text:
            return False
    return True


def console_port(ports):
    """the console's device among @ports, None if not there"""
    for p in ports:
        if is_console(p):
            return p.device
    return None


def find_port(wait):
    end = time.time() + wait
    while True:
        dev = console_port(serial.tools.list_ports.comports())
        if dev:
            return dev
        if time.time() >= end:
            sys.exit("no IC-705 SD boot port (USB 1209:0001) found: switch the radio on "
                     "with the cable in while this waits (--wait)")
        time.sleep(0.1)


def pip_command(how, managed, launcher=None, apt=False):
    """The command that installs pyserial for the Python running this, from
    @how it was started: "python", "python3", or its whole path, which is
    what the Windows launcher (py) gives: then py with its version,
    @launcher, if py is there and starts this same Python. @managed: a
    Linux or macOS Python that refuses a plain pip (PEP 668)."""
    if managed and apt:
        return "sudo apt install python3-serial"
    if launcher and os.path.basename(how.replace("\\", "/")) != how:
        return "py -%d.%d -m pip install --user pyserial" % launcher
    if " " in how:
        how = '"%s"' % how
    return how + " -m pip install " + ("--user --break-system-packages " if managed else "") + "pyserial"


def no_pyserial(tool, network):
    """Stop: pyserial is missing, in one line, with the command for it."""
    import shutil
    import subprocess
    import sysconfig
    how = (getattr(sys, "orig_argv", None) or [sys.executable])[0]      # as typed (Python 3.10 on)
    own = sys.prefix == sys.base_prefix                                 # not a venv's
    launcher = None
    if os.name == "nt" and own and shutil.which("py"):
        version = sys.version_info[:2]
        try:
            said = subprocess.run(["py", "-%d.%d" % version, "-c", "import sys; print(sys.executable)"],
                                  capture_output=True, text=True, timeout=10).stdout.strip()
            if said and os.path.normcase(said) == os.path.normcase(sys.executable):
                launcher = version
        except (OSError, subprocess.SubprocessError):
            pass
    managed = own and os.path.isfile(os.path.join(sysconfig.get_path("stdlib"), "EXTERNALLY-MANAGED"))
    sys.exit("%s: the Python package pyserial is not installed (the USB cable needs it; %s over Wi-Fi does not). "
             "Install it with: %s" % (tool, network, pip_command(how, managed, launcher, bool(shutil.which("apt")))))


class NetPort:
    """The radio's network console without pyserial: what Radio uses of
    pyserial's port, on a plain socket."""

    def __init__(self, url):
        to = urllib.parse.urlsplit(url)
        self.timeout = 0.2
        self.s = socket.create_connection((to.hostname, to.port), timeout=5)

    @property
    def in_waiting(self):
        return 1 if select.select([self.s], [], [], 0)[0] else 0    # as pyserial's: something, or nothing

    def read(self, n):
        """What is there, at most @n bytes; none after self.timeout s."""
        self.s.settimeout(self.timeout)
        try:
            got = self.s.recv(n)
        except socket.timeout:
            return b""
        if not got:
            raise ConnectionError("the radio closed the connection")
        return got

    def write(self, data):
        self.s.settimeout(60)           # the radio may be writing to its card
        self.s.sendall(data)

    def flush(self):
        pass

    def close(self):
        self.s.close()


def open_port(url):
    if serial is None and url.startswith("socket://"):
        return NetPort(url)
    return serial.serial_for_url(url, baudrate=115200, timeout=0.2)


class NoRadio(OSError):
    """The radio's port cannot be opened; its text is for the person."""


def no_radio(url, e):
    """Why @url does not open (@e), and what to look at."""
    if not url.startswith("socket://"):
        return ("the port %s does not open (%s). Is the radio on, its cable in, and no other program using the port?"
                % (url, e))
    to = urllib.parse.urlsplit(url)
    who = "%s (TCP port %d)" % (to.hostname, to.port)
    if isinstance(e, socket.gaierror) or isinstance(e.__context__, socket.gaierror):    # pyserial's wraps it
        return "the name %s is not known here. Use the radio's IP address: SET > WLAN Set shows it" % to.hostname
    if isinstance(e, ConnectionRefusedError) or "refused" in str(e).lower():
        return ("%s is there but takes no console connection. Is it the radio's address, with ShackBox running and "
                "CONSOLE_PASSWORD set in WIFI.TXT?" % who)
    return ("no answer from %s. Is the radio on, joined to this network, and is the address right? "
            "SET > WLAN Set shows it" % who)


class Radio:
    def __init__(self, url):
        # a port that has just appeared may not open for a moment
        end = time.time() + 3
        while True:
            try:
                self.s = open_port(url)
                break
            except OSError as e:        # pyserial's SerialException is one
                if time.time() >= end:
                    raise NoRadio(no_radio(url, e)) from e
                time.sleep(0.05)
        self.s.dtr = True               # what makes the boot stage talk
        self.buf = b""

    def login(self, password):
        """The network console asks for its password first. A radio with
        none set sends the client away (web_guard_open): say so plainly."""
        got = self.until(b"no console password", b"password: ", b"> ", timeout=5)   # its line holds "password: " too
        if got.endswith(b"> "):         # a console already open (an older build, or the cable)
            return
        if got.endswith(b"no console password"):
            raise SystemExit("the radio has no console password, so its network console is closed: "
                             "put CONSOLE_PASSWORD=... in \\IC-705\\WIFI.TXT (over the USB cable) "
                             "and restart the radio")
        if password is None:
            raise SystemExit("the radio asks for its console password: give --password "
                             "or set IC705_CONSOLE_PASSWORD")
        self.s.write(password.encode() + b"\r")

    def until(self, *marks, timeout=5.0):
        """Read until one of @marks has arrived; returns all read up to and
        including it."""
        end = time.time() + timeout
        while True:
            for m in marks:
                i = self.buf.find(m)
                if i >= 0:
                    out, self.buf = self.buf[:i + len(m)], self.buf[i + len(m):]
                    return out
            if time.time() >= end:
                raise TimeoutError("no answer from the radio (got %r)" % self.buf[-200:])
            self.buf += self.s.read(max(256, self.s.in_waiting))     # all there is: a long log comes fast

    def sync(self):
        """To an empty prompt, whatever was typed or printed before. The
        banner and prompt the radio prints when the port opens may come at
        any moment, so a prompt alone could be an old one: wait for the
        answer to an echo of something unique, then its prompt."""
        # the log the radio prints when the port opens (long after a long
        # day): let it end, half a second quiet, before typing over it
        end, quiet = time.time() + 30, time.time() + 0.5
        while time.time() < min(end, quiet):
            got = self.s.read(max(256, self.s.in_waiting))
            if got:
                self.buf += got
                quiet = time.time() + 0.5
        mark = b"SYNC%08X" % random.getrandbits(32)
        self.s.write(b"\x15echo " + mark + b"\r")   # Ctrl-U: half typed goes
        try:
            # the answer, not the echo; the radio first prints the log kept
            # so far, which after a long day takes more than a few seconds
            self.until(b"\n" + mark + b"\r\n", timeout=20.0)
        except TimeoutError:
            if self.buf.rstrip().endswith(b"password:"):   # netcon's prompt, not a log line
                sys.exit("the radio wants its console password (--password)")
            raise
        self.until(PROMPT)
        # no log lines as they come (the console's "log on"): one between a
        # command and its answer would end up in the answer. Lines already
        # on their way end with a prompt of their own, which could be taken
        # for this one's (over the network the session's whole log comes
        # just as this starts): synced once more after it
        self.s.write(b"log off\r")
        mark = b"SYNC%08X" % random.getrandbits(32)
        self.s.write(b"echo " + mark + b"\r")
        self.until(b"\n" + mark + b"\r\n")
        self.until(PROMPT)

    def command(self, line, timeout=5.0):
        self.s.write(line.encode() + b"\r")
        out = self.until(PROMPT, timeout=timeout)
        out = out[:-len(PROMPT)].decode(errors="replace").replace("\r", "")
        return out.split("\n", 1)[1] if "\n" in out else ""   # minus the echo

    def put(self, path, name):
        data = open(path, "rb").read()
        t = time.localtime(os.path.getmtime(path))
        date = (t.tm_year - 1980) << 9 | t.tm_mon << 5 | t.tm_mday
        tm = t.tm_hour << 11 | t.tm_min << 5 | t.tm_sec // 2
        crc = zlib.crc32(data) & 0xFFFFFFFF
        self.s.write(b"put %s %d %08x %x %x\r" % (name.encode(), len(data), crc, date, tm))
        out = self.until(b"ready\r\n", PROMPT).decode(errors="replace")
        if not out.endswith("ready\r\n"):
            sys.exit("%s: %s" % (name, out.split("\n", 1)[-1].strip()))
        start = time.time()
        said = 0
        for i in range(0, len(data), 4096):
            self.s.write(data[i:i + 4096])
            if len(data) > 8 << 20 and i * 10 // len(data) > said:     # a street map: minutes
                said = i * 10 // len(data)
                print("%s: %d %%" % (name, said * 10), flush=True)
        self.s.flush()
        # USB takes a MB in a few seconds; Wi-Fi may take longer
        out = self.until(PROMPT, timeout=30 + len(data) / 20000).decode(errors="replace")
        out = out.replace("\r", "")[:-len(PROMPT)].strip()
        print("%s: %s (%.1f s)" % (name, out, time.time() - start))
        if not out.startswith("ok %s %d bytes written" % (name, len(data))):
            sys.exit(1)


def good_name(name):
    """An 8.3 name of letters, digits, _ and - (transfer.c good_name)."""
    base, dot, ext = name.partition(".")
    ok = all(c.isascii() and (c.isalnum() or c in "_-") for c in base + ext)
    return ok and 1 <= len(base) <= 8 and (not dot or 1 <= len(ext) <= 3)


def check_program(data, limit):
    """What is wrong with @data as a program (tools/mkboot.py) that must
    end below @limit, as the radio checks it (card.c check_header); None
    if nothing."""
    if len(data) < 512 + 4:
        return "too short"
    magic, version, load, size, entry, image_crc, header_crc = struct.unpack_from("<8s6I", data)
    if magic != b"IC705SDB":
        return "no IC705SDB header (mkboot.py)"
    if version != 1 or zlib.crc32(data[:28]) != header_crc:
        return "header damaged"
    if size != len(data) - 512:
        return "size differs from the header"
    if (load & 511 or load < APP_MIN or load > limit or size > limit - load
            or entry < load or entry >= load + size or entry & 3):
        return "load address out of range"
    if zlib.crc32(data[512:]) != image_crc:
        return "image CRC wrong"
    return None


def app_name_ok(name):
    """@name (upper case) is an app's file name: 1 to 8 of A-Z 0-9 _ -, then
    .BIN, not APP.BIN or BOOT.BIN (src/lib/app_image.c app_image_name_ok)."""
    base, dot, ext = name.partition(".")
    return (dot and ext == "BIN" and 1 <= len(base) <= 8 and name not in PROGRAMS
            and all(c in "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-" for c in base))


def morse_name_ok(name):
    """@name (upper case) is a Morse training file's: 1 to 8 of A-Z 0-9 _ -,
    not SCORES, then .TXT (src/apps/morse/morse_card.h morse_name_ok)."""
    base, dot, ext = name.partition(".")
    return (dot == "." and ext == "TXT" and 1 <= len(base) <= 8 and base != "SCORES"
            and all(c in "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-" for c in base))


def morse_text_why(data):
    """What makes @data no training file's text (printable ASCII, CR, LF;
    src/remote/transfer.c morse_text_why); None if nothing."""
    for i, c in enumerate(data):
        if not (0x20 <= c <= 0x7E or c in (0x0D, 0x0A)):
            return "byte %d is %d: not text (printable ASCII, CR, LF)" % (i, c)
    return None


def check_app(data):
    """What is wrong with @data as an app (src/lib/app_image.c
    app_image_check, then the image's CRC); None if nothing."""
    if len(data) < 512 + 4:
        return "too short"
    magic, version = struct.unpack_from("<8sI", data)
    if magic != b"IC705SDB":
        return "no IC705SDB header (mkboot.py)"
    if version != 1 or zlib.crc32(data[:28]) != struct.unpack_from("<I", data, 28)[0]:
        return "header damaged"
    block = data[APP_BLOCK_AT:APP_BLOCK_AT + 48]
    if block[:8] != APP_MAGIC:
        return "not a ShackBox app (no app block)"
    if zlib.crc32(block[:44]) != struct.unpack_from("<I", block, 44)[0]:
        return "app block damaged"
    for text in (block[8:24], block[24:40]):
        t = text.rstrip(b"\0")
        if not t or len(t) > 15 or b"\0" in t or any(c < 0x20 or c > 0x7E for c in t):
            return "app name or version not readable"
    if struct.unpack_from("<I", block, 40)[0] & ~APP_F_KNOWN:
        return "made for a newer ShackBox"
    return check_program(data, APP_MAX)


def icom_reasons(name, data):
    """Why @name with @data is one of Icom's files (never sent); [] if not seen to be."""
    why = []
    if name == "FPGA.BIN" or name.endswith(".DAT"):
        why.append("its name is one of Icom's (made from Icom's package)")
    if data[:4] == ICOM_PACKAGE:
        why.append("it starts as an Icom update package does")
    known = ICOM_SHA256.get(hashlib.sha256(data).hexdigest())
    if known:
        why.append("it is " + known)
    return why


def map_why(data):
    """Why @data is not a street map (transfer.c map_why, docs/MAP_FORMAT.md); None if it is."""
    if len(data) < 40 or data[:4] != b"O7MP":
        return "not a street map (docs/MAP_FORMAT.md)"
    if data[4] == 1:
        return (None if struct.unpack_from("<I", data, 32)[0] == len(data) - 40
                else "the map's length is not what its header says")
    if data[4] != 2:
        return "a map for a newer ShackBox"
    if len(data) <= 136 or zlib.crc32(data[:132]) != struct.unpack_from("<I", data, 132)[0]:
        return "the map's header is damaged"
    return None if struct.unpack_from("<I", data, 28)[0] < len(data) - 136 else "the map is cut short"


def story_why(name, data):
    """Why @data is not @name, a story file or its licence (transfer.c
    story_why, LIC_PUT_MAX); None if it is."""
    if name.endswith(".LIC"):
        return ("%d bytes; it takes 1 to %d" % (len(data), MORSE_FILE_MAX)
                if not 0 < len(data) <= MORSE_FILE_MAX else morse_text_why(data))
    if len(data) > STORY_MAX:
        return "%d bytes; the BBS plays at most %d" % (len(data), STORY_MAX)
    if len(data) < 64 or data[0] != 3:
        return "not a version 3 story file"
    return "the story file is cut short" if 2 * (data[26] << 8 | data[27]) > len(data) else None


def check_files(files, streams, sat=False, apps=False, morse=False, maps=False):
    """What would make the radio refuse any of @files ((path, NAME) pairs),
    before one is sent; @streams: its put takes a BOOT.BIN or APP.BIN
    bigger than the staging area; @sat: it takes SAT\\TLE.TXT and
    SAT\\SATS.TXT; @apps: it takes APPS\\NAME.BIN; @morse: it takes
    SHACKBOX\\MORSE\\NAME.TXT; @maps: it takes SHACKBOX\\MAPS\\NAME.O7M and
    SHACKBOX\\BBS\\NAME.Z3. A list of problems, empty if none."""
    problems = []
    for path, name in files:
        try:
            data = open(path, "rb").read()
        except OSError as e:
            problems.append("%s: %s" % (path, e.strerror or e))
            continue
        icom = icom_reasons(name.rsplit("\\", 1)[-1], data)
        if icom:
            problems.append("%s (%s): Icom's, never sent: %s" % (name, path, "; ".join(icom)))
        elif name.startswith(MORSE_DIR):
            why = None
            if not morse_name_ok(name[len(MORSE_DIR):]):
                why = ("not a Morse training file's name (SHACKBOX\\MORSE\\NAME.TXT, NAME 1 to 8 of "
                       "A-Z 0-9 _ -; not the trainer's own TRAINER.SET, PROGRESS.BIN, SCORES.TXT)")
            elif not 0 < len(data) <= MORSE_FILE_MAX:
                why = "%d bytes; the trainer reads 1 to %d" % (len(data), MORSE_FILE_MAX)
            else:
                why = morse_text_why(data)
            if why:
                problems.append("%s (%s): %s" % (name, path, why))
            elif not morse:
                problems.append("%s: this radio's put writes no Morse training files (its BOOT.BIN "
                                "or APP.BIN is older): send the new BOOT.BIN and APP.BIN first "
                                "(--restart), or copy it to \\SHACKBOX\\MORSE with a card reader" % name)
        elif name.startswith((MAPS_DIR, BBS_DIR)):
            leaf = name.rsplit("\\", 1)[-1]
            is_map = name.startswith(MAPS_DIR)
            if (name.count("\\") != 2 or not good_name(leaf)
                    or not leaf.endswith(".O7M" if is_map else (".Z3", ".LIC"))):
                why = "its name is not %s, NAME 1 to 8 of A-Z 0-9 _ -" % (
                    "SHACKBOX\\MAPS\\NAME.O7M" if is_map else "SHACKBOX\\BBS\\NAME.Z3 (or NAME.LIC)")
            elif is_map and len(data) > MAP_MAX:
                why = "%d bytes; it takes at most %d" % (len(data), MAP_MAX)
            else:
                why = map_why(data) if is_map else story_why(leaf, data)
            if why:
                problems.append("%s (%s): %s" % (name, path, why))
            elif not maps:
                problems.append("%s: this radio's put writes no maps or stories (its BOOT.BIN or "
                                "APP.BIN is older): send the new BOOT.BIN and APP.BIN first "
                                "(--restart), or copy it there with a card reader" % name)
        elif name.startswith("APPS\\") and app_name_ok(name[5:]):
            why = check_app(data)
            if why:
                problems.append("%s (%s): %s" % (name, path, why))
            elif not apps:
                problems.append("%s: this radio's put writes no apps (its BOOT.BIN or APP.BIN is "
                                "older): send the new BOOT.BIN and APP.BIN first (--restart), then "
                                "the apps, or copy it to \\IC-705\\APPS with a card reader" % name)
        elif name.startswith("APPS\\"):
            problems.append("%s: not an app's file name (APPS\\NAME.BIN, NAME 1 to 8 of A-Z 0-9 _ -; "
                            "not APP.BIN or BOOT.BIN)" % name)
        elif name in SIZED and not 0 < len(data) <= SIZED[name]:
            problems.append("%s (%s): %d bytes; ShackBox reads 1 to %d"
                            % (name, path, len(data), SIZED[name]))
        elif name == JS8_DICT and (len(data) != JS8_DICT_SIZE
                                   or hashlib.sha256(data).hexdigest() != JS8_DICT_SHA256):
            problems.append("%s (%s): not the JS8 dictionary the app takes (%d bytes, SHA-256 %s)"
                            % (name, path, JS8_DICT_SIZE, JS8_DICT_SHA256))
        elif name in SAT_FILES:
            if len(data) > SAT_FILES[name]:
                problems.append("%s (%s): %d bytes; the SAT page takes at most %d"
                                % (name, path, len(data), SAT_FILES[name]))
            elif not sat:
                problems.append("%s: this radio's put writes no SAT files (its BOOT.BIN or "
                                "APP.BIN is older): update them first, or copy it to "
                                "\\IC-705\\SAT with a card reader" % name)
        elif not good_name(name):
            problems.append("%s: not an 8.3 name of letters, digits, _ and - (nor %s, nor "
                            "APPS\\NAME.BIN, nor SHACKBOX\\MORSE\\NAME.TXT, nor "
                            "SHACKBOX\\MAPS\\NAME.O7M, nor SHACKBOX\\BBS\\NAME.Z3)"
                            % (name, " or ".join(sorted(SAT_FILES))))
        elif name in PROGRAMS:
            why = check_program(data, PROGRAMS[name])
            if why:
                problems.append("%s (%s): %s" % (name, path, why))
            elif len(data) > STAGE_MAX and not streams:
                problems.append("%s: %d bytes; the BOOT.BIN and APP.BIN running take at most %d "
                                "over the console: copy the new BOOT.BIN and APP.BIN to \\IC-705 "
                                "with a card reader once (after that they take any size)"
                                % (name, len(data), STAGE_MAX))
    return problems


# --card: ShackBox's own files in \\IC-705 (src/fs/sd_paths.h), each sent
# as itself; the order they go in (the programs last, BOOT.BIN the very last,
# so a run cut short leaves the programs that were there)
CARD_TOP = ["WORLD.MAP", "JS8JSC.BIN", "SPLASH.BMP", "LANG.TXT", "LANG.FNT",
            "IDS.BIN", "FPGATEST.BIN", "DSPPROG.BIN", "APP.BIN", "BOOT.BIN"]
# never sent by --card, and said: made from the user's Icom package (they
# stay on the card), setup's list, and the user's own files on a card
# (tools/release.py PRIVATE_NAMES, PRIVATE_DIRS)
NOT_SENT = [
    (r"FPGA\.BIN|FIRMWARE/.*|.*\.DAT", "made from your Icom package: stays on the card, never sent"),
    (r"SHA256SUMS\.TXT", "shackbox-setup's list of the card's files: for checking on a computer"),
    (r"(.*/)?(EEPR70[56]\.BIN|EEPROM\.TXT|EECHECK\.TXT|[AB]\d{6}\.BIN|SETTINGS\.(BIN|BAK)|SETBAK\.BIN"
     r"|WIFI\.TXT|.*\.LOG|LOG\d?\.TXT|.*\.ADIF?|CALLLOG\.BIN|.*\.CSV|.*\.OLD|(SCANNER|REPEATER|MOVING)\.TMP)"
     r"|(DMM|REC|RECORD|BBS|SSTV|NAVTEX|ACARS|POTA|FOX|TRACK|PICTURE|LOG|LOGS|CONFIG)/.*",
     "your own file on the card (EEPROM backup, settings, Wi-Fi, logs, recordings): never sent"),
]


def sub_folder(folder, name):
    """@folder's sub-folder called @name in any case, or None."""
    try:
        return next((os.path.join(folder, n) for n in sorted(os.listdir(folder))
                     if n.upper() == name and os.path.isdir(os.path.join(folder, n))), None)
    except OSError:
        return None


def morse_files(top, found, skipped, problems):
    """--card: the Morse trainer's training files in the card's top @top
    (SHACKBOX/MORSE/*.TXT) into @found, the trainer's own into @skipped,
    anything else there into @problems; the rest of SHACKBOX is yours: not
    looked at."""
    home = sub_folder(top, "SHACKBOX")
    mdir = home and sub_folder(home, "MORSE")
    if not mdir:
        return
    for at, dirs, names in os.walk(mdir):
        dirs.sort()
        for n in sorted(names):
            path = os.path.join(at, n)
            rel = "SHACKBOX/MORSE/" + os.path.relpath(path, mdir).replace(os.sep, "/")
            leaf = rel.upper()[len("SHACKBOX/MORSE/"):]
            if leaf in MORSE_OWN:
                skipped.append((rel, "the Morse trainer's own file (settings, progress, scores): "
                                     "stays on the card, never sent"))
            elif "/" not in leaf and leaf.endswith(".TXT"):
                found.append((-1, path, card_name(rel)))   # its name and text: check_files
            else:
                problems.append("%s: not a file ShackBox puts on the card (SHACKBOX/MORSE/NAME.TXT, "
                                "a Morse training file)" % rel)


def map_files(top, found):
    """--card: the street maps in the card's top @top (SHACKBOX/MAPS/*.O7M) into @found."""
    home = sub_folder(top, "SHACKBOX")
    mdir = home and sub_folder(home, "MAPS")
    for n in sorted(os.listdir(mdir)) if mdir else []:
        if n.upper().endswith(".O7M") and os.path.isfile(os.path.join(mdir, n)):
            found.append((-1, os.path.join(mdir, n), MAPS_DIR + n.upper()))


def card_files(folder):
    """The files of card folder @folder (its IC-705, or the card's top with
    IC-705 in it) for --card: ([(path, NAME)] in the order they go,
    [(file, why not sent)], [problems]). The Morse trainer's training files
    are in SHACKBOX/MORSE beside IC-705."""
    root, card_top = folder, None
    if os.path.isdir(os.path.join(folder, "IC-705")):
        root, card_top = os.path.join(folder, "IC-705"), folder
    elif os.path.basename(os.path.normpath(folder)).upper() == "IC-705":
        card_top = os.path.dirname(os.path.abspath(folder))
    if not os.path.isdir(root):
        return [], [], ["%s: not a folder" % folder]
    found, skipped, problems = [], [], []
    for top, dirs, names in os.walk(root):
        dirs.sort()
        for n in sorted(names):
            path = os.path.join(top, n)
            rel = os.path.relpath(path, root).replace(os.sep, "/")
            up = rel.upper()
            parts = up.split("/")
            why = next((w for pat, w in NOT_SENT if re.fullmatch(pat, up)), None)
            if len(parts) == 1 and up in CARD_TOP:
                found.append((CARD_TOP.index(up), path, up))
            elif len(parts) == 2 and parts[0] == "APPS" and parts[1].endswith(".BIN"):
                found.append((CARD_TOP.index("FPGATEST.BIN") - 0.5, path, "APPS\\" + parts[1]))
            elif card_name(up) in SAT_FILES:
                found.append((-1, path, card_name(up)))
            elif len(parts) == 2 and parts[0] == "BBS" and parts[1].endswith((".Z3", ".LIC")):
                found.append((-1, path, BBS_DIR + parts[1]))    # a release's stories
            elif why:
                skipped.append((rel, why))
            else:
                problems.append("%s: not a file ShackBox puts on the card (%s, APPS/NAME.BIN, %s)"
                                % (rel, ", ".join(CARD_TOP), ", ".join(sorted(SAT_FILES))))
    if card_top:
        morse_files(card_top, found, skipped, problems)
        map_files(card_top, found)
    found.sort(key=lambda f: f[0])
    return [(p, n) for _, p, n in found], skipped, problems


def put_card(r, folder):
    """--card: every ShackBox file of @folder, all checked first (none sent
    if the radio would refuse any), sent programs last, then checked on
    the radio: each put's "ok NAME SIZE", and the sizes "ls" lists."""
    files, skipped, problems = card_files(folder)
    info = r.command("info")
    if MAPS_PUT not in info:            # an older radio: its programs are still updated
        old = [f for f in files if f[1].startswith((MAPS_DIR, BBS_DIR))]
        files = [f for f in files if f not in old]
        skipped += [(name.replace("\\", "/"), "this radio's put takes it only after this update: "
                     "run this again once the new version runs") for _, name in old]
    for rel, why in skipped:
        print("not sent: %s: %s" % (rel, why))
    if not files and not problems:
        problems.append("%s: no ShackBox files in it" % folder)
    problems += check_files(files, STREAMS in info, SAT_PUT in info, APPS_PUT in info,
                            MORSE_PUT in info, MAPS_PUT in info)
    if problems:
        for p in problems:
            print(p, file=sys.stderr)
        sys.exit("nothing sent: the card is as it was")
    for path, name in files:
        r.put(path, name)
    listed = {}
    for line in r.command("ls").splitlines():
        f = line.split()
        if len(f) == 2 and f[1].isdigit():
            listed[f[0].upper()] = int(f[1])
    wrong = ["%s: %s on the card, %d bytes here" % (name, listed.get(name, "not"), os.path.getsize(path))
             for path, name in files
             if "\\" not in name and listed.get(name) != os.path.getsize(path)]
    if wrong:
        for w in wrong:
            print(w, file=sys.stderr)
        sys.exit("the card differs from %s after the puts" % folder)
    print("%d files on the card, checked (%d not sent)" % (len(files), len(skipped)))


def png(path, w, h, rgb565):
    """@rgb565 (little-endian, row by row) as an 8-bit RGB PNG."""
    rows = bytearray()
    px = struct.unpack("<%dH" % (w * h), rgb565)
    for y in range(h):
        rows.append(0)
        for v in px[y * w:(y + 1) * w]:
            r, g, b = v >> 11, v >> 5 & 63, v & 31
            rows += bytes((r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2))

    def chunk(kind, data):
        return (struct.pack(">I", len(data)) + kind + data
                + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF))
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n"
                + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(bytes(rows), 9))
                + chunk(b"IEND", b""))


def shot(r, path):
    r.s.write(b"shot\r")
    r.until(b"\r\n")                    # the echo
    line = r.until(b"\r\n", PROMPT).decode(errors="replace").strip()
    f = line.split()
    if len(f) != 5 or f[0] != "shot" or f[3] != "RGB565":
        sys.exit("shot: %s" % line)
    w, h, n = int(f[1]), int(f[2]), int(f[4])
    start = time.time()
    while len(r.buf) < n:
        r.buf += r.s.read(n - len(r.buf))
        if time.time() - start > 30:
            sys.exit("shot: only %d of %d bytes" % (len(r.buf), n))
    data, r.buf = r.buf[:n], r.buf[n:]
    r.until(PROMPT)
    png(path, w, h, data)
    print("%s: %dx%d (%.1f s)" % (path, w, h, time.time() - start))


def get(r, name, out=None, timeout=10.0):
    """\\IC-705\\NAME, or FOLDER\\NAME of the card layout (LOGS\\SCANLOG.CSV),
    from the radio (src/remote/transfer.c cmd_get: "get NAME SIZE OFFSET
    N", N bytes, "crc C") into @out (NAME's last part here if None),
    written only if its size and CRC-32 are right: a file there already is
    kept until then. @timeout: seconds with nothing coming. Exits with the
    radio's reason if it refuses."""
    name = card_name(name)
    out = out or name.rsplit("\\", 1)[-1]
    r.s.write(b"get %s\r" % name.encode())
    r.until(b"\r\n")                    # the echo
    line = r.until(b"\r\n", PROMPT, timeout=timeout).decode(errors="replace")
    f = line.split()
    if len(f) != 5 or f[0] != "get" or not all(x.isdigit() for x in f[2:]):
        line = line.replace(PROMPT.decode(), "").strip()     # "error: ...", "usage: ..."
        if line.startswith("unknown command"):
            sys.exit("get: this radio's BOOT.BIN/APP.BIN has no get: update it first, "
                     "or copy %s with a card reader" % name)
        sys.exit("get %s: %s" % (name, line))
    size, off, n = int(f[2]), int(f[3]), int(f[4])
    start = last = time.time()
    while len(r.buf) < n:
        got = r.s.read(min(65536, n - len(r.buf)))
        if got:
            r.buf += got
            last = time.time()
        elif time.time() - last > timeout:
            sys.exit("get %s: only %d of %d bytes, then nothing" % (name, len(r.buf), n))
    data, r.buf = r.buf[:n], r.buf[n:]
    end = r.until(PROMPT, timeout=timeout).decode(errors="replace").replace("\r", "")
    end = end[:-len(PROMPT)].strip()
    crc = zlib.crc32(data) & 0xFFFFFFFF
    if end.startswith("error"):
        sys.exit("get %s: %s; nothing written" % (name, end))
    if end != "crc %08x" % crc:
        sys.exit("get %s: the CRC differs (radio: %r, here: %08x); nothing written" % (name, end, crc))
    if off != 0 or n != size:
        sys.exit("get %s: %d bytes of %d from %d, not the whole file; nothing written"
                 % (name, n, size, off))
    part = out + ".part"
    with open(part, "wb") as fp:
        fp.write(data)
    os.replace(part, out)
    print("%s: %d bytes, CRC %08x, as %s (%.1f s)" % (name, n, crc, out, time.time() - start))


def load(r, spec):
    path, _, addr = spec.rpartition("@")
    if not path:
        sys.exit("--load wants FILE@ADDR (hex)")
    data = open(path, "rb").read()
    crc = zlib.crc32(data) & 0xFFFFFFFF
    r.s.write(b"load %s %d %08x\r" % (addr.encode(), len(data), crc))
    out = r.until(b"ready\r\n", PROMPT).decode(errors="replace")
    if not out.endswith("ready\r\n"):
        out = out.replace("\r", "").replace(PROMPT.decode(), "")
        sys.exit("load: %s" % out.split("\n", 1)[-1].strip())
    for i in range(0, len(data), 4096):
        r.s.write(data[i:i + 4096])
    r.s.flush()
    out = r.until(PROMPT, timeout=30).decode(errors="replace").replace("\r", "")
    out = out[:-len(PROMPT)].strip()
    print("%s: %s" % (path, out))
    if not out.startswith("ok "):
        sys.exit(1)


# --time: the radio's "time set" and "time use" (src/rtos/ontime.h;
# tools/test_ic705_time.py checks these against it)
TIME_RT_MAX_MS = 400                    # ONTIME_RT_MAX_MS: the radio refuses a slower round trip too
TIME_GOOD_MIN = 120                     # ONTIME_PC_MS: the slots run on it this long
TIME_TRIES = 5
TIME_RE = re.compile(r"time: (\d{4})-(\d\d)-(\d\d) (\d\d):(\d\d):(\d\d)\.(\d{3}) UTC, from the (GPS|network|PC)")


def utc_edge(clock):
    """The PC's UTC just as its clock steps (an older Python on Windows:
    every 1 to 16 ms), and the steady counter then: (UTC s, counter s)."""
    a = clock.time()
    for _ in range(1000000):
        b = clock.time()
        if b != a:
            return b, clock.perf_counter()
    return a, clock.perf_counter()      # a clock that stands still: as it is


def utc_text(ms):
    t = time.gmtime(ms // 1000)
    return "%04d-%02d-%02d %02d:%02d:%02d.%03d" % (t.tm_year, t.tm_mon, t.tm_mday,
                                                   t.tm_hour, t.tm_min, t.tm_sec, ms % 1000)


def time_ask(r, line_of, clock=time, timeout=3.0):
    """One timed question: @line_of(UTC ms) is the line, made from the PC's
    UTC as it goes out. The round trip ends when the answer's first line is
    in: the radio ran the line at some moment in between. Returns (UTC ms,
    the round trip in s, the answer's lines)."""
    if r.s.in_waiting:
        r.s.read(r.s.in_waiting)        # from before the question: not its answer
    buf, rt = b"", None
    utc, t0 = utc_edge(clock)
    ms = int(utc * 1000)
    r.s.write(line_of(ms).encode() + b"\r")
    r.s.flush()
    while rt is None:
        # what is there, else the next byte as it comes: until()'s read of
        # 256 waits its 0.2 s out for more, and that would be the round trip
        buf += r.s.read(max(1, r.s.in_waiting))
        now = clock.perf_counter()
        if buf.count(b"\n") >= 2:       # the echo's line, then the answer's first
            rt = now - t0
        elif now - t0 > timeout:
            raise TimeoutError("no answer from the radio (got %r)" % buf[-200:])
    r.buf = buf
    out = r.until(PROMPT)[:-len(PROMPT)].decode(errors="replace").replace("\r", "")
    return ms, rt, [line for line in out.split("\n")[1:] if line.strip()]


def no_time_command(said):
    if said and said[0].startswith("unknown command"):
        sys.exit("the program running on the radio has no \"time\" command: start APP.BIN first "
                 "(not the boot stage's remote mode), with a ShackBox that has it")


def check_time(r, clock=time):
    """--time-check: the radio's time for the slots beside this PC's clock;
    nothing is changed. Its distance in ms (radio less PC), None: no time."""
    ms, rt, said = time_ask(r, lambda ms: "time", clock)
    no_time_command(said)
    for line in said:
        print(line)
    m = TIME_RE.match(said[0]) if said else None
    if not m:
        return None
    y, mo, d, hh, mm, ss, frac = (int(x) for x in m.groups()[:7])
    off = calendar.timegm((y, mo, d, hh, mm, ss)) * 1000 + frac - (ms + rt * 500)
    print("the radio's time (the %s's) is %+d ms from this PC's clock, give or take %d ms"
          % (m.group(8), round(off), math.ceil(rt * 500) + 1))
    return off


def send_time(r, clock=time):
    """--time: the PC's UTC to the radio ("time set": held there, not used),
    then the round trip measured for it ("time use": in use, and the radio
    knows how far off it may be). Too slow a round trip: not put to use."""
    slow = []
    for _ in range(TIME_TRIES):
        ms, rt, said = time_ask(r, lambda ms: "time set " + utc_text(ms), clock)
        no_time_command(said)
        if not said or not said[0].startswith("time: held, "):
            sys.exit("--time: the radio did not take it: " + (said[0].strip() if said else "no answer"))
        rt_ms = max(1, math.ceil(rt * 1000))
        if rt_ms <= TIME_RT_MAX_MS:
            break
        slow.append(rt_ms)
    else:
        sys.exit("--time: nothing set: the radio answered too slowly for a time right to 0.2 s "
                 "(round trips of %s ms; %d at most). What the radio had is as it was"
                 % (", ".join(str(x) for x in slow), TIME_RT_MAX_MS))
    print("time: sent %s UTC, round trip %d ms" % (utc_text(ms), rt_ms))
    said = r.command("time use %d" % rt_ms)
    print(said, end="")
    if not said.startswith("time use: ok"):
        sys.exit("--time: the radio did not put it to use")
    check_time(r, clock)
    print("The radio runs FT8, JS8, WSPR, the satellites and POTA on it for %d minutes, and only "
          "while its GPS has no time and NTP Function (SET > Time Set) gives none.\nIt is as right as this PC's clock. After a power-off or "
          "a restart: send it again." % TIME_GOOD_MIN)


def last_words(r, cmd):
    """Send @cmd, after which the port goes away, and print what came back
    before it did; True if it was refused ("error: ...", the radio
    transmitting for one: the program goes on as it was)."""
    r.s.timeout = 0.01                  # take each piece as it comes: on Windows
    r.s.write(cmd + b"\r")              # a read still waiting when the device goes
    said = b""                          # loses what it had
    try:
        said = r.until(PROMPT, timeout=3)   # "error: ...", then the prompt: refused
    except (TimeoutError, OSError):     # pyserial's SerialException is an OSError
        pass                            # gone
    try:
        r.s.close()
    except OSError:
        pass
    text = (said + r.buf).decode(errors="replace").replace("\r", "")
    lines = [line.strip() for line in text.split("\n")[1:]     # minus the echo
             if line.strip() and line != PROMPT.decode()]
    for line in lines:
        print(line)
    return any(line.startswith("error:") for line in lines)


def gone(wait):
    """Until the radio's port has left the list."""
    end = time.time() + wait
    while time.time() < end and any(p.vid == VID and p.pid == PID
                                    for p in serial.tools.list_ports.comports()):
        time.sleep(0.1)


HUB = "http://127.0.0.1:" + os.environ.get("IC705_HUB_HTTP", "8766")


def hub_release(on):
    """If tools/ic705_hub.py is sharing the port, ask it to let go (@on) or
    take it back; True if a hub answered."""
    import json
    import urllib.request
    try:
        req = urllib.request.Request(HUB + "/api/release", data=json.dumps({"on": on}).encode(),
                                     headers={"Content-Type": "application/json"})
        urllib.request.urlopen(req, timeout=1).read()
    except OSError:
        return False
    if on:
        time.sleep(0.3)                 # its reader closes the port
    return True


def main():
    try:
        go()
    except NoRadio as e:
        sys.exit("ic705_update: %s" % e)


def go():
    a = args()
    if serial is None and not a.port.startswith("socket://"):
        no_pyserial("ic705_update", "--host")
    # the hub shares the USB port; over the network nothing needs it
    if not a.port.startswith("socket://") and hub_release(True):
        try:
            run(a)
        finally:
            hub_release(False)
    else:
        run(a)


def args():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("files", nargs="*", help="FILE or FILE=NAME (an 8.3 name in \\IC-705, or "
                    "SAT\\TLE.TXT or SAT\\SATS.TXT for the SAT page)")
    ap.add_argument("--card", metavar="FOLDER", help="install a card folder over the cable: its "
                    "IC-705 (or the card's top), ShackBox's files, APPS/*.BIN and "
                    "SHACKBOX/MORSE/*.TXT, all checked first")
    ap.add_argument("--port", help="serial port or pyserial URL; found by USB ID if not given")
    ap.add_argument("--host", help="the radio's IP address: its command line over Wi-Fi, "
                    "TCP port %d" % NET_PORT)
    ap.add_argument("--password", default=os.environ.get("IC705_CONSOLE_PASSWORD"),
                    help="the network console's password (CONSOLE_PASSWORD in WIFI.TXT: needed over Wi-Fi)")
    ap.add_argument("--restart", action="store_true",
                    help="APP.BIN again from the card afterwards (USB or network)")
    ap.add_argument("--wait", type=float, default=30, help="seconds to wait for the port")
    ap.add_argument("--ls", action="store_true", help="list \\IC-705")
    ap.add_argument("--run", action="store_true", help="hand the radio over to APP.BIN afterwards")
    ap.add_argument("--boot", action="store_true",
                    help="start BOOT.BIN again afterwards (stays in remote mode)")
    ap.add_argument("--shot", metavar="FILE.png", help="save what the LCD shows")
    ap.add_argument("--load", metavar="FILE@ADDR", action="append", default=[],
                    help="FILE into RAM at ADDR (hex), not to the card")
    ap.add_argument("--go", metavar="ADDR", help="call the code at ADDR (hex) and show what it returns")
    ap.add_argument("--cmd", metavar="LINE", action="append", default=[],
                    help="any command (md, mw, info, ...); its answer is printed")
    ap.add_argument("--timeout", type=float, default=10,
                    help="seconds to wait for --go and --cmd, and for --get's next bytes")
    ap.add_argument("--get", metavar="NAME", action="append", default=[],
                    help="copy NAME off the card (\\IC-705\\NAME, or FOLDER/NAME: LOGS, POTA, ...), "
                    "its size and CRC checked: --get LOG.TXT for the log")
    ap.add_argument("--out", metavar="FILE", help="where --get saves (one --get); else NAME here")
    ap.add_argument("--time", action="store_true",
                    help="give the radio this PC's UTC, for FT8, JS8, WSPR, satellites and POTA "
                    "while its GPS has no time (USB cable only; APP.BIN or an app running)")
    ap.add_argument("--time-check", action="store_true",
                    help="show the radio's time beside this PC's clock; changes nothing")
    a = ap.parse_args()
    if a.time and a.host:
        ap.error("--time goes over the USB cable only (the radio refuses it on the network)")
    if a.time and (a.restart or a.run or a.boot):
        ap.error("--time with --restart, --run or --boot: the radio forgets the time when it "
                 "starts again; send it afterwards")
    if a.out and len(a.get) != 1:
        ap.error("--out goes with one --get")
    if a.card and a.files:
        ap.error("--card or FILEs, not both")
    if a.host:
        if a.host.count(":") > 1 or not re.fullmatch(r"[^\s:/]+(:\d{1,5})?", a.host) or int((a.host + ":1").split(":")[1]) > 65535:
            ap.error("--host takes the radio's IP address, as 192.168.1.50")
        host = a.host if ":" in a.host else "%s:%d" % (a.host, NET_PORT)
        a.port = "socket://" + host
    if a.port and not a.port.startswith("socket://"):
        a.password = None               # USB asks for none
    a.port = a.port or ""
    return a


def put_all(r, specs):
    """FILE or FILE=NAME each to \\IC-705, all checked first: none is sent
    if the radio would refuse any."""
    files = []
    for f in specs:
        path, _, name = f.partition("=")
        files.append((path, card_name(name or os.path.basename(path))))
    if not files:
        return
    info = r.command("info")
    problems = check_files(files, STREAMS in info, SAT_PUT in info, APPS_PUT in info,
                            MORSE_PUT in info, MAPS_PUT in info)
    if problems:
        for p in problems:
            print(p, file=sys.stderr)
        sys.exit("nothing sent: the card is as it was")
    for path, name in files:
        r.put(path, name)


def run(a):
    sys.stdout.reconfigure(errors="replace")    # whatever the radio sends
    r = Radio(a.port or find_port(a.wait))
    if a.port and a.port.startswith("socket://"):
        r.login(a.password)
    r.sync()
    if getattr(a, "card", None):
        put_card(r, a.card)
    put_all(r, a.files)
    for spec in a.load:
        load(r, spec)
    if a.ls:
        print(r.command("ls"), end="")
    for name in a.get:
        get(r, name, a.out, a.timeout)
    if getattr(a, "time", False):
        send_time(r)
    elif getattr(a, "time_check", False):
        check_time(r)
    for line in a.cmd:
        print(r.command(line, timeout=a.timeout), end="")
    if a.go:
        print(r.command("go " + a.go, timeout=a.timeout), end="")
    if a.shot:
        shot(r, a.shot)
    if a.restart:
        if last_words(r, b"restart"):   # "restarting: ...", then the link goes
            sys.exit(1)
        return
    if a.run or a.boot:
        # "starting ...", then the port goes away (or "error: ...")
        start = time.time()
        if last_words(r, b"run" if a.run else b"boot"):
            sys.exit(1)
        if a.run or a.port:
            return
        gone(a.wait)
        find_port(a.wait)
        print("boot stage restarted, port back after %.1f s" % (time.time() - start))


if __name__ == "__main__":
    main()
