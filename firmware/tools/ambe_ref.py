#!/usr/bin/env python3
"""ambe_ref: a DVSI AMBE-3000R vocoder chip (a ThumbDV on USB serial) as the reference vocoder for ShackBox's
own (docs/BENCH_TINYSA.md step 8). Laptop only: no radio, nothing keys.

    ambe_ref.py --port COM5 info
    ambe_ref.py --port COM5 enc  dmr|dstar in.wav out.frames
    ambe_ref.py --port COM5 dec  dmr|dstar in.frames out.wav
    ambe_ref.py --port COM5 both dmr|dstar in.wav out.wav [out.frames]
    ambe_ref.py tosbx  dmr|dstar in.chip out.frames     (offline: chip bit order -> ShackBox's, by --bitorder)
    ambe_ref.py tochip dmr|dstar in.frames out.chip     (offline: the other way)

Everything about the chip comes from DVSI's own document, "AMBE-3000R Vocoder Chip Users Manual", Version 1.4,
March 2013 (Digital Voice Systems, Inc.), cited below as [M] with its section or table; see docs/PROVENANCE.md.
Packet interface used ([M] 6.3-6.11, packet mode):
  packet  = 0x61 (START_BYTE), LENGTH (2 bytes, MS byte first), TYPE (1 byte), fields, then with parity on
            (the default after reset, [M] 6.5.5) the field 0x2F + one parity byte. LENGTH counts everything after
            TYPE, parity field included ([M] 6.5.2). The parity byte is the XOR of every byte of the packet except
            START_BYTE and the parity byte itself ([M] 6.5.5). The chip discards a packet with bad parity.
  TYPE    = 0x00 control, 0x01 channel, 0x02 speech ([M] Table 30).
  control fields ([M] Table 32): PKT_RATET 0x09 (1 byte: rate index), PKT_RATEP 0x0A (6 words), PKT_INIT 0x0B
            (1 byte, 0x03 = encoder and decoder, [M] Table 48), PKT_PRODID 0x30 / PKT_VERSTRING 0x31 (no data;
            the answer is a NUL-terminated string, [M] Tables 68, 70), PKT_READY 0x39 (sent by the chip after a
            reset, [M] Table 71), PKT_RESET 0x33 (no answer field; the chip sends PKT_READY, [M] Table 73).
            Most answers echo the field ID and one status byte, 0x00 = accepted ([M] 6.6).
  speech  : SPEECHD 0x00, number of samples (1 byte, 156..164; 160 = 20 ms), then the samples, 16-bit,
            MS byte first ([M] Table 99, 6.11.1). Each speech packet in gives one channel packet out ([M] 6.7).
  channel : CHAND 0x01, number of bits (1 byte), the bits packed 8 a byte, the most error-sensitive bits first, MS
            bit first ([M] Table 107, 6.11.3). Each channel packet in gives one speech packet out ([M] 6.9).
  UART    : 8 data bits, no parity, 1 stop bit; 28800..460800 baud set by the chip's pins ([M] 5.3, Table 20).
            Which pins a ThumbDV board ties, so its baud rate, is NOT in DVSI's document: 460800 here by default,
            then 230400 if nothing answers [NOT CONFIRMED for this unit]. Hardware flow control: off by default,
            --rtscts to try it [NOT CONFIRMED whether the ThumbDV needs it].
Rates ([M] 7.2 Table 115, 7.3 Table 116):
  dmr   : PKT_RATET index 33, 3600 bit/s = 2450 speech + 1150 FEC, "interoperable with APCO P25 Half Rate and
          DMR" ([M] Table 115 note; Table 116 note 4 adds dPMR). The same AMBE+2 rate as YSF DN and NXDN.
  dstar : PKT_RATEP 0x0130 0x0763 0x4000 0x0000 0x0000 0x0048, 3600 bit/s = 2400 speech + 1200 FEC, the row
          [M] Table 116 marks "interoperable with DSTAR" (note 2).
Not used: PKT_CHANNEL0 (0x40; channel 0 is the default, [M] 6.11.1). [M] is not consistent on whether 0x40
carries a data byte (Table 32: none; Tables 98/106 and the examples: one, 0x00); answers are parsed either way.

Frames files: raw 9-byte frames back to back, the format of tools/voc_wav (ShackBox's own, see voc_wav.c):
dmr in DMR's air (interleaved) order MS bit first, dstar in D-STAR's air order each byte LS bit first.

Bit order between the chip's 72 CHAND bits and ShackBox's 9 bytes (--bitorder):
  cw     : the chip gives the FEC code words in order, not interleaved: C0 (24 bits, Golay(24,12)), C1 (23),
           C2 (11), C3 (14), each MS bit first (for D-STAR, C2's first bit is C1's 24th, as ShackBox keeps it).
           Our 9 bytes are those bits interleaved; the positions come from ShackBox's own tables, read from
           firmware/src/vocoder/ambe_frame.c at run time (not copied here).
  air    : the chip's 9 bytes are ShackBox's 9 bytes unchanged (the chip speaking the air order).
  airrev : the same with each byte's bits reversed (MS bit first against D-STAR's LS bit first).
DVSI's document says only "the most sensitive bits first, MS bit first" ([M] 6.11.3), which seemed to fit cw (C0
carries the most sensitive bits). The bench says otherwise, so air is the default: on 2026-12-23 an AMBE-3000F
(DVMEGA DVstick 33) encoded speech with "--bitorder air" (its bytes as they come) and "tosbx" with each order then
"voc_wav check" gave 0 FEC corrections in 1682 frames in air order for both dmr and dstar, and about 6 a frame
(5.7 dmr, 6.2 dstar) in cw and airrev. Check again the same way with another chip or board.
"""
import argparse
import pathlib
import re
import struct
import sys
import time
import wave

START = 0x61
T_CONTROL, T_CHANNEL, T_SPEECH = 0x00, 0x01, 0x02
F_PARITY = 0x2F
F_RATET, F_RATEP, F_INIT = 0x09, 0x0A, 0x0B
F_PRODID, F_VERSTRING, F_READY, F_RESET = 0x30, 0x31, 0x39, 0x33
F_SPEECHD, F_CHAND, F_CMODE, F_SAMPLES, F_TONE, F_CHANNEL0 = 0x00, 0x01, 0x02, 0x03, 0x08, 0x40
INIT_ENC_DEC = 0x03
FRAME_N = 160          # samples a 20 ms frame
FRAME_BITS = 72        # 3600 bit/s x 20 ms
DMR_RATE_INDEX = 33                                          # [M] Table 115
DSTAR_RCW = (0x0130, 0x0763, 0x4000, 0x0000, 0x0000, 0x0048)  # [M] Table 116, note 2
PRODID_PREFIX = "AMBE3000"                                    # [M] Table 68 example "AMBE3000"
DEFAULT_BAUD, FALLBACK_BAUD = 460800, 230400

ROOT = pathlib.Path(__file__).resolve().parent.parent
FRAME_C = ROOT / "src" / "vocoder" / "ambe_frame.c"


class ChipError(Exception):
    """Any failure talking to the chip: timeout, short read, bad start byte, bad parity, refused field."""


# ---------------------------------------------------------------- packets

def parity_of(body):
    """XOR of LENGTH, TYPE, the fields and the parity field's ID: every byte but START_BYTE and the parity byte."""
    p = 0
    for b in body:
        p ^= b
    return p


def build_packet(ptype, fields, parity=True):
    fields = bytes(fields)
    n = len(fields) + (2 if parity else 0)
    if n > 0xFFFF:
        raise ValueError("packet too long")
    body = bytes([n >> 8, n & 0xFF, ptype]) + fields
    if parity:
        body += bytes([F_PARITY])
        body += bytes([parity_of(body)])
    return bytes([START]) + body


def read_exact(ser, n, what):
    data = b""
    while len(data) < n:
        got = ser.read(n - len(data))
        if not got:
            if not data:
                raise ChipError("timeout: no answer while waiting for %s" % what)
            raise ChipError("short read: %d of %d bytes of %s" % (len(data), n, what))
        data += got
    return data


def read_packet(ser, parity=True):
    """One packet from the chip: (type, field bytes without the parity field)."""
    b = read_exact(ser, 1, "the start byte")
    if b[0] != START:
        raise ChipError("bad start byte 0x%02X (expected 0x61)" % b[0])
    hdr = read_exact(ser, 3, "the packet header")
    n = hdr[0] << 8 | hdr[1]
    body = read_exact(ser, n, "a %d-byte packet" % n)
    if parity:
        if n < 2 or body[-2] != F_PARITY:
            raise ChipError("parity field missing from the chip's answer")
        if parity_of(hdr + body[:-1]) != body[-1]:
            raise ChipError("parity error in the chip's answer (got 0x%02X, computed 0x%02X)"
                            % (body[-1], parity_of(hdr + body[:-1])))
        body = body[:-2]
    return hdr[2], body


def parse_control(data):
    """Control answer fields -> list of (id, value): bytes for strings, an int status otherwise."""
    out, i = [], 0
    while i < len(data):
        fid = data[i]
        i += 1
        if fid in (F_PRODID, F_VERSTRING):
            j = data.find(b"\x00", i)
            if j < 0:
                raise ChipError("field 0x%02X: string without its NUL" % fid)
            out.append((fid, data[i:j]))
            i = j + 1
        elif fid == F_READY or fid == F_CHANNEL0:
            out.append((fid, None))
        else:
            if i >= len(data):
                raise ChipError("field 0x%02X: status byte missing" % fid)
            out.append((fid, data[i]))
            i += 1
    return out


def _parse_data_fields(data, i=0):
    """Channel / speech packet fields -> {id: bytes}, or None if they do not parse to the end exactly.
    PKT_CHANNEL0 is tried both with and without a data byte (see the module text)."""
    if i == len(data):
        return {}
    fid = data[i]
    if fid == F_CHANNEL0:
        for skip in (2, 1):
            if skip == 2 and (i + 1 >= len(data) or data[i + 1] != 0):
                continue
            rest = _parse_data_fields(data, i + skip)
            if rest is not None:
                return rest
        return None
    if fid == F_CHAND:
        if i + 1 >= len(data):
            return None
        nbits = data[i + 1]
        end = i + 2 + (nbits + 7) // 8
        value = (nbits, data[i + 2:end])
    elif fid == F_SPEECHD:
        if i + 1 >= len(data):
            return None
        ns = data[i + 1]
        end = i + 2 + 2 * ns
        value = data[i + 2:end]
    elif fid == F_CMODE:
        end = i + 3
        value = data[i + 1:end]
    elif fid in (F_SAMPLES,):
        end = i + 2
        value = data[i + 1:end]
    elif fid == F_TONE:
        end = i + 3
        value = data[i + 1:end]
    else:
        return None
    if end > len(data):
        return None
    rest = _parse_data_fields(data, end)
    if rest is None:
        return None
    rest[fid] = value
    return rest


def speech_packet(samples, parity=True):
    if len(samples) != FRAME_N:
        raise ValueError("a speech packet takes %d samples" % FRAME_N)
    return build_packet(T_SPEECH, bytes([F_SPEECHD, FRAME_N]) + struct.pack(">%dh" % FRAME_N, *samples), parity)


def channel_packet(chip9, parity=True):
    if len(chip9) != 9:
        raise ValueError("a channel packet here takes 9 bytes")
    return build_packet(T_CHANNEL, bytes([F_CHAND, FRAME_BITS]) + bytes(chip9), parity)


# ---------------------------------------------------------------- the chip

class Chip:
    def __init__(self, ser, parity=True, log=None):
        self.ser = ser
        self.parity = parity
        self.log = log

    def _send(self, pkt):
        self.ser.write(pkt)

    def control(self, fields):
        self._send(build_packet(T_CONTROL, fields, self.parity))
        ptype, data = read_packet(self.ser, self.parity)
        if ptype != T_CONTROL:
            raise ChipError("expected a control answer, got packet type 0x%02X" % ptype)
        return parse_control(data)

    def reset(self, wait=2.0):
        """PKT_RESET; the chip answers with a PKT_READY packet when it is ready ([M] Table 73)."""
        if hasattr(self.ser, "reset_input_buffer"):
            self.ser.reset_input_buffer()  # anything left over from an earlier run
        self._send(build_packet(T_CONTROL, [F_RESET], self.parity))
        end = time.monotonic() + wait
        while time.monotonic() < end:
            try:
                ptype, data = read_packet(self.ser, self.parity)
            except ChipError as e:
                if str(e).startswith("timeout"):
                    continue
                raise
            if ptype == T_CONTROL and (F_READY, None) in parse_control(data):
                return
        raise ChipError("timeout: no PKT_READY after PKT_RESET")

    def info(self, check=True):
        ans = dict(self.control([F_PRODID, F_VERSTRING]))
        prod = ans.get(F_PRODID)
        ver = ans.get(F_VERSTRING)
        if prod is None or ver is None:
            raise ChipError("product ID / version answer incomplete")
        prod, ver = prod.decode("ascii", "replace"), ver.decode("ascii", "replace")
        if check and not prod.startswith(PRODID_PREFIX):
            raise ChipError("product ID %r is not an AMBE-3000 (expected it to start with %r)"
                            % (prod, PRODID_PREFIX))
        return prod, ver

    def set_rate(self, mode):
        if mode == "dmr":
            fields = bytes([F_RATET, DMR_RATE_INDEX])
            fid = F_RATET
        elif mode == "dstar":
            fields = bytes([F_RATEP]) + struct.pack(">6H", *DSTAR_RCW)
            fid = F_RATEP
        else:
            raise ValueError(mode)
        ans = dict(self.control(fields + bytes([F_INIT, INIT_ENC_DEC])))
        for f, name in ((fid, "rate"), (F_INIT, "PKT_INIT")):
            if ans.get(f) != 0:
                raise ChipError("the chip refused the %s field (answer %r)" % (name, ans.get(f)))

    def encode(self, samples):
        self._send(speech_packet(samples, self.parity))
        ptype, data = read_packet(self.ser, self.parity)
        if ptype != T_CHANNEL:
            raise ChipError("expected a channel packet, got type 0x%02X" % ptype)
        f = _parse_data_fields(data)
        if not f or F_CHAND not in f:
            raise ChipError("channel packet without a CHAND field")
        nbits, bits = f[F_CHAND]
        if nbits != FRAME_BITS:
            raise ChipError("CHAND has %d bits, expected %d (wrong rate?)" % (nbits, FRAME_BITS))
        return bytes(bits)

    def decode(self, chip9):
        self._send(channel_packet(chip9, self.parity))
        ptype, data = read_packet(self.ser, self.parity)
        if ptype != T_SPEECH:
            raise ChipError("expected a speech packet, got type 0x%02X" % ptype)
        f = _parse_data_fields(data)
        if not f or F_SPEECHD not in f:
            raise ChipError("speech packet without a SPEECHD field")
        raw = f[F_SPEECHD]
        return list(struct.unpack(">%dh" % (len(raw) // 2), raw))


# ---------------------------------------------------------------- bit orders

def _table(src, name):
    m = re.search(r"static const uint8_t %s\[(\d+)\]\s*=\s*\{([^}]*)\}" % re.escape(name), src)
    if not m:
        raise RuntimeError("table %s not found in %s" % (name, FRAME_C))
    vals = [int(v) for v in m.group(2).replace("\n", " ").split(",") if v.strip()]
    if len(vals) != int(m.group(1)):
        raise RuntimeError("table %s: %d values, declared %s" % (name, len(vals), m.group(1)))
    return vals


_ORDERS = {}


def air_positions(mode, frame_c=FRAME_C):
    """For each of our 72 air bits (index in our bit numbering, see bit_get), its (code word, bit) in ambe_frame.c"""
    key = (mode, str(frame_c))
    if key in _ORDERS:
        return _ORDERS[key]
    src = pathlib.Path(frame_c).read_text()
    pos = [None] * 72
    if mode == "dmr":
        W, X, Y, Z = (_table(src, n) for n in "WXYZ")
        for i in range(36):
            pos[2 * i] = (W[i], X[i])
            pos[2 * i + 1] = (Y[i], Z[i])
    elif mode == "dstar":
        DW, DX = _table(src, "DSTAR_W"), _table(src, "DSTAR_X")
        for i in range(72):
            pos[i] = (DW[i], DX[i])
    else:
        raise ValueError(mode)
    if len(set(pos)) != 72:
        raise RuntimeError("%s interleave from %s is not a permutation" % (mode, frame_c))
    _ORDERS[key] = pos
    return pos


CW_ORDER = ([(0, b) for b in range(23, -1, -1)] + [(1, b) for b in range(22, -1, -1)]
            + [(2, b) for b in range(10, -1, -1)] + [(3, b) for b in range(13, -1, -1)])


def bit_get(mode, b9, i):
    """Bit i of our 72 (dmr: byte i/8 MS bit first; dstar: byte i/8 LS bit first)"""
    sh = (7 - (i & 7)) if mode == "dmr" else (i & 7)
    return (b9[i >> 3] >> sh) & 1


def bit_set(mode, out, i, v):
    sh = (7 - (i & 7)) if mode == "dmr" else (i & 7)
    out[i >> 3] |= v << sh


def _rev8(x):
    return int("{:08b}".format(x)[::-1], 2)


def chip_to_sbx(mode, order, chip9, frame_c=FRAME_C):
    chip9 = bytes(chip9)
    if order == "air":
        return chip9
    if order == "airrev":
        return bytes(_rev8(b) for b in chip9)
    if order != "cw":
        raise ValueError(order)
    inv = {p: i for i, p in enumerate(air_positions(mode, frame_c))}
    out = bytearray(9)
    for j, p in enumerate(CW_ORDER):
        bit_set(mode, out, inv[p], (chip9[j >> 3] >> (7 - (j & 7))) & 1)
    return bytes(out)


def sbx_to_chip(mode, order, sbx9, frame_c=FRAME_C):
    sbx9 = bytes(sbx9)
    if order == "air":
        return sbx9
    if order == "airrev":
        return bytes(_rev8(b) for b in sbx9)
    if order != "cw":
        raise ValueError(order)
    inv = {p: i for i, p in enumerate(air_positions(mode, frame_c))}
    out = bytearray(9)
    for j, p in enumerate(CW_ORDER):
        out[j >> 3] |= bit_get(mode, sbx9, inv[p]) << (7 - (j & 7))
    return bytes(out)


# ---------------------------------------------------------------- files

def wav_read(path):
    with wave.open(str(path), "rb") as w:
        if w.getnchannels() != 1 or w.getsampwidth() != 2 or w.getframerate() != 8000 or w.getcomptype() != "NONE":
            raise SystemExit("ambe_ref: %s is %d channel(s), %d bit, %d Hz; only 8000 Hz 16-bit mono PCM is taken"
                             % (path, w.getnchannels(), 8 * w.getsampwidth(), w.getframerate()))
        raw = w.readframes(w.getnframes())
    return list(struct.unpack("<%dh" % (len(raw) // 2), raw))


def wav_write(path, samples):
    with wave.open(str(path), "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(8000)
        w.writeframes(struct.pack("<%dh" % len(samples), *samples))


def frames_read(path):
    data = pathlib.Path(path).read_bytes()
    if len(data) % 9:
        raise SystemExit("ambe_ref: %s is %d bytes, not a whole number of 9-byte frames" % (path, len(data)))
    return [data[i:i + 9] for i in range(0, len(data), 9)]


def frames_write(path, frames):
    pathlib.Path(path).write_bytes(b"".join(frames))


# ---------------------------------------------------------------- commands

def run_enc(chip, mode, order, samples):
    frames = []
    for k in range(0, len(samples), FRAME_N):
        blk = samples[k:k + FRAME_N]
        blk = blk + [0] * (FRAME_N - len(blk))
        frames.append(chip_to_sbx(mode, order, chip.encode(blk)))
    return frames


def run_dec(chip, mode, order, frames):
    out = []
    for fr in frames:
        out.extend(chip.decode(sbx_to_chip(mode, order, fr)))
    return out


def open_chip(args, opener):
    """Opens the port (opener(port, baud, timeout, rtscts) -> serial object), resets the chip, checks its ID.
    Without --baud, tries 460800 and then 230400."""
    bauds = [args.baud] if args.baud else [DEFAULT_BAUD, FALLBACK_BAUD]
    last = None
    for baud in bauds:
        ser = opener(args.port, baud, args.timeout, args.rtscts)
        chip = Chip(ser)
        try:
            for parity in (True, False):
                # Parity on is the chip's default after reset ([M] 6.5.5), but a board may set it off: DVMEGA's
                # DVstick 33 answers with no parity field (seen 2026-12-23). Such a chip takes packets either
                # way, so on "parity field missing" talk to it without parity at the same speed.
                chip = Chip(ser, parity)
                try:
                    try:
                        chip.reset()
                    except ChipError as e:
                        if not str(e).startswith("timeout"):
                            raise
                        # no PKT_READY: the chip may already be up; the ID query below decides
                    prod, ver = chip.info(check=not args.any_chip)
                    return chip, ser, baud, prod, ver
                except ChipError as e:
                    if not (parity and str(e).startswith("parity field missing")):
                        raise
                    ser.reset_input_buffer()
        except ChipError as e:
            last = e
            ser.close()
            if not str(e).startswith(("timeout", "short read", "bad start", "parity")):
                raise
    raise ChipError("no answer at %s baud: %s" % (" or ".join(map(str, bauds)), last))


def serial_opener(port, baud, timeout, rtscts):
    try:
        import serial  # pyserial
    except ImportError:
        raise SystemExit("ambe_ref: needs pyserial (pip install pyserial)")
    return serial.Serial(port, baudrate=baud, bytesize=8, parity="N", stopbits=1, timeout=timeout,
                         rtscts=rtscts)


def main(argv=None, opener=serial_opener):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--port", help="the ThumbDV's serial port, e.g. COM5")
    ap.add_argument("--baud", type=int, default=0, help="default: 460800, then 230400 if nothing answers")
    ap.add_argument("--timeout", type=float, default=1.0, help="read timeout, s (default 1)")
    ap.add_argument("--rtscts", action="store_true", help="hardware flow control [NOT CONFIRMED needed]")
    ap.add_argument("--bitorder", choices=("cw", "air", "airrev"), default="air",
                    help="the chip's CHAND bit order against ShackBox's frames (default air, as a DVstick 33 "
                         "showed on 2026-12-23)")
    ap.add_argument("--any-chip", action="store_true", help="do not refuse a product ID other than AMBE3000*")
    ap.add_argument("cmd", choices=("info", "enc", "dec", "both", "tosbx", "tochip"))
    ap.add_argument("rest", nargs="*")
    args = ap.parse_args(argv)

    nargs = {"info": (0, 0), "enc": (3, 3), "dec": (3, 3), "both": (3, 4), "tosbx": (3, 3), "tochip": (3, 3)}
    lo, hi = nargs[args.cmd]
    if not lo <= len(args.rest) <= hi or (args.rest and args.rest[0] not in ("dmr", "dstar")):
        ap.error("%s: wrong arguments (see the usage at the top of ambe_ref.py)" % args.cmd)

    if args.cmd in ("tosbx", "tochip"):
        mode, src, dst = args.rest
        conv = chip_to_sbx if args.cmd == "tosbx" else sbx_to_chip
        frames = [conv(mode, args.bitorder, f) for f in frames_read(src)]
        frames_write(dst, frames)
        print("%s: %d frames, bit order %s -> %s" % (args.cmd, len(frames), args.bitorder, dst))
        return 0

    if not args.port:
        ap.error("--port is needed for %s" % args.cmd)
    chip, ser, baud, prod, ver = open_chip(args, opener)
    try:
        print("chip: product ID %r, version %r, %d baud" % (prod, ver, baud))
        if args.cmd == "info":
            return 0
        mode = args.rest[0]
        chip.set_rate(mode)
        t0 = time.monotonic()
        if args.cmd in ("enc", "both"):
            samples = wav_read(args.rest[1])
            frames = run_enc(chip, mode, args.bitorder, samples)
            print("%s: %d samples -> %d frames (%s, bit order %s)"
                  % (args.rest[1], len(samples), len(frames), mode, args.bitorder))
            if args.cmd == "enc":
                frames_write(args.rest[2], frames)
            else:
                if len(args.rest) == 4:
                    frames_write(args.rest[3], frames)
                chip.set_rate(mode)  # fresh decoder state
                wav_write(args.rest[2], run_dec(chip, mode, args.bitorder, frames))
        else:
            frames = frames_read(args.rest[1])
            out = run_dec(chip, mode, args.bitorder, frames)
            wav_write(args.rest[2], out)
            print("%s: %d frames -> %d samples (%s, bit order %s)"
                  % (args.rest[1], len(frames), len(out), mode, args.bitorder))
        print("%.1f s at the chip" % (time.monotonic() - t0))
    finally:
        ser.close()
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except ChipError as e:
        sys.exit("ambe_ref: %s" % e)
