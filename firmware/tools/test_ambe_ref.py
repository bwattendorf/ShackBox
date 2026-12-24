#!/usr/bin/env python3
"""Tests of tools/ambe_ref.py against a fake serial port and a fake chip: no hardware, no serial port opened.

Packet bytes are checked against the framing rules of DVSI's AMBE-3000R manual v1.4 (6.5) worked by hand here,
and against the manual's own example packets (6.11.3, a channel packet; parity added by the same rule).
Run: python tools/test_ambe_ref.py
"""
import pathlib
import random
import struct
import sys
import tempfile
import unittest
import wave

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import ambe_ref as A  # noqa: E402


class FakeSerial:
    """Replies queued by a responder; read() returns what is there, fewer bytes (b"") on a 'timeout'."""

    def __init__(self, responder=None, baud=460800):
        self.responder = responder
        self.baud = baud
        self.rx = bytearray()
        self.sent = []
        self.closed = False

    def write(self, data):
        self.sent.append(bytes(data))
        if self.responder:
            self.rx += self.responder(bytes(data), self.baud)

    def read(self, n):
        out = bytes(self.rx[:n])
        del self.rx[:n]
        return out

    def reset_input_buffer(self):
        self.rx.clear()

    def close(self):
        self.closed = True


class FakeChip:
    """Answers like the manual says the chip does; frames are a made-up function of the speech (not a vocoder)."""

    def __init__(self, prodid=b"AMBE3000R", baud=460800, corrupt=None, parity=True):
        self.prodid = prodid
        self.baud = baud
        self.parity = parity  # False: a chip set up with parity off (DVMEGA's DVstick 33, seen 2026-12-23)
        self.corrupt = corrupt  # None, "parity", "start", "short"
        self.rate = None

    def answer(self, ptype, fields):
        pkt = A.build_packet(ptype, fields, self.parity)
        if self.corrupt == "parity":
            pkt = pkt[:-1] + bytes([pkt[-1] ^ 0x55])
        elif self.corrupt == "start":
            pkt = b"\x62" + pkt[1:]
        elif self.corrupt == "short":
            pkt = pkt[:-3]
        return pkt

    def __call__(self, data, baud):
        if baud != self.baud:
            return b""  # wrong speed: the chip sees garbage and says nothing
        # the fake checks our packets' framing and parity too; with parity off it takes either form, as the
        # DVstick 33 did (a trailing parity field is then just two more bytes the control loop skips)
        ptype, body = A.read_packet(_Buf(data), self.parity)
        if ptype == A.T_CONTROL:
            out = b""
            i = 0
            while i < len(body):
                f = body[i]
                i += 1
                if f == A.F_RESET:
                    return self.answer(A.T_CONTROL, [A.F_READY])
                if f == A.F_PRODID:
                    out += bytes([f]) + self.prodid + b"\0"
                elif f == A.F_VERSTRING:
                    out += bytes([f]) + b"V120.E100.XXXX.C106.G514.R009.B0010411.C0020208\0"
                elif f == A.F_RATET:
                    self.rate = ("t", body[i])
                    i += 1
                    out += bytes([f, 0])
                elif f == A.F_RATEP:
                    self.rate = ("p", struct.unpack(">6H", body[i:i + 12]))
                    i += 12
                    out += bytes([f, 0])
                elif f == A.F_INIT:
                    i += 1
                    out += bytes([f, 0])
            return self.answer(A.T_CONTROL, out)
        if ptype == A.T_SPEECH:
            assert body[0] == A.F_SPEECHD and body[1] == 160
            s = struct.unpack(">160h", body[2:322])
            nine = bytes((sum(s[k::9]) >> 3) & 0xFF for k in range(9))
            return self.answer(A.T_CHANNEL, bytes([A.F_CHAND, 72]) + nine)
        if ptype == A.T_CHANNEL:
            assert body[0] == A.F_CHAND and body[1] == 72
            nine = body[2:11]
            s = [nine[k % 9] * 10 - 1000 for k in range(160)]
            return self.answer(A.T_SPEECH, bytes([A.F_SPEECHD, 160]) + struct.pack(">160h", *s))
        return b""


class _Buf:
    def __init__(self, data):
        self.d = bytearray(data)

    def read(self, n):
        out = bytes(self.d[:n])
        del self.d[:n]
        return out


class Packets(unittest.TestCase):
    def test_prodid_packet_by_hand(self):
        # 61, LENGTH 0x0003 (the field 0x30 + the parity field), TYPE 0, 0x30, 0x2F, parity 00^03^00^30^2F = 0x1C
        self.assertEqual(A.build_packet(A.T_CONTROL, [A.F_PRODID]), bytes([0x61, 0, 3, 0, 0x30, 0x2F, 0x1C]))
        self.assertEqual(A.build_packet(A.T_CONTROL, [A.F_PRODID], parity=False), bytes([0x61, 0, 1, 0, 0x30]))

    def test_manual_channel_example_without_parity(self):
        # [M] Table 113: 61 000C 01 01 50 00112233445566778899 (80 bits)
        pkt = A.build_packet(A.T_CHANNEL, bytes.fromhex("0150") + bytes.fromhex("00112233445566778899"),
                             parity=False)
        self.assertEqual(pkt, bytes.fromhex("61000C01015000112233445566778899"))

    def test_speech_packet_layout(self):
        s = list(range(160))
        pkt = A.speech_packet(s)
        self.assertEqual(pkt[:4], bytes([0x61, 0x01, 0x44, 0x02]))   # 2 + 320 + 2 parity = 324 = 0x144
        self.assertEqual(pkt[4:6], bytes([0x00, 0xA0]))
        self.assertEqual(pkt[6:10], bytes([0, 0, 0, 1]))            # MS byte first ([M] 6.11.1)
        self.assertEqual(pkt[-2], 0x2F)
        self.assertEqual(A.parity_of(pkt[1:-1]), pkt[-1])
        self.assertEqual(len(pkt), 4 + 0x144)

    def test_parse_round_trip_and_fields(self):
        ptype, body = A.read_packet(_Buf(A.build_packet(A.T_CONTROL, b"\x30AMBE3000R\x00\x0b\x00")))
        self.assertEqual(ptype, A.T_CONTROL)
        self.assertEqual(A.parse_control(body), [(0x30, b"AMBE3000R"), (0x0B, 0)])

    def test_channel0_either_way(self):
        nine = bytes(range(9))
        for pre in (b"", b"\x40", b"\x40\x00"):
            f = A._parse_data_fields(pre + bytes([A.F_CHAND, 72]) + nine)
            self.assertEqual(f[A.F_CHAND], (72, nine), pre)
        sp = struct.pack(">160h", *range(160))
        for pre in (b"", b"\x40", b"\x40\x00"):
            f = A._parse_data_fields(pre + bytes([A.F_SPEECHD, 160]) + sp)
            self.assertEqual(f[A.F_SPEECHD], sp, pre)

    def test_bad_start_byte(self):
        with self.assertRaisesRegex(A.ChipError, "bad start byte 0x62"):
            A.read_packet(_Buf(b"\x62" + A.build_packet(0, [0x30])[1:]))

    def test_short_read(self):
        with self.assertRaisesRegex(A.ChipError, "short read"):
            A.read_packet(_Buf(A.build_packet(0, b"\x30AMBE\x00")[:-2]))

    def test_timeout(self):
        with self.assertRaisesRegex(A.ChipError, "timeout"):
            A.read_packet(_Buf(b""))

    def test_parity_error(self):
        pkt = bytearray(A.build_packet(0, b"\x0b\x00"))
        pkt[-1] ^= 1
        with self.assertRaisesRegex(A.ChipError, "parity error"):
            A.read_packet(_Buf(pkt))
        with self.assertRaisesRegex(A.ChipError, "parity field missing"):
            A.read_packet(_Buf(A.build_packet(0, b"\x0b\x00", parity=False)))


class WithFakeChip(unittest.TestCase):
    def make(self, **kw):
        chip = FakeChip(**kw)
        return A.Chip(FakeSerial(chip, baud=chip.baud)), chip

    def test_info_and_rates(self):
        c, fake = self.make()
        c.reset()
        self.assertEqual(c.info()[0], "AMBE3000R")
        c.set_rate("dmr")
        self.assertEqual(fake.rate, ("t", 33))
        c.set_rate("dstar")
        self.assertEqual(fake.rate, ("p", (0x0130, 0x0763, 0x4000, 0, 0, 0x0048)))

    def test_wrong_product_refused(self):
        c, _ = self.make(prodid=b"AMBE2000")
        with self.assertRaisesRegex(A.ChipError, "not an AMBE-3000"):
            c.info()
        self.assertEqual(c.info(check=False)[0], "AMBE2000")

    def test_parity_error_answer(self):
        c, _ = self.make(corrupt="parity")
        with self.assertRaisesRegex(A.ChipError, "parity error"):
            c.info()

    def test_bad_start_answer(self):
        c, _ = self.make(corrupt="start")
        with self.assertRaisesRegex(A.ChipError, "bad start"):
            c.info()

    def test_short_answer(self):
        c, _ = self.make(corrupt="short")
        with self.assertRaisesRegex(A.ChipError, "short read"):
            c.info()

    def test_encode_decode(self):
        c, _ = self.make()
        s = [((k * 37) % 2000) - 1000 for k in range(160 * 3 + 50)]
        frames = A.run_enc(c, "dmr", "air", s)
        self.assertEqual(len(frames), 4)
        self.assertTrue(all(len(f) == 9 for f in frames))
        out = A.run_dec(c, "dmr", "air", frames)
        self.assertEqual(len(out), 4 * 160)

    def test_baud_fallback_and_refusal(self):
        fake = FakeChip(baud=230400)
        opened = []

        def opener(port, baud, timeout, rtscts):
            opened.append(baud)
            return FakeSerial(fake, baud=baud)

        args = A.argparse.Namespace(port="FAKE", baud=0, timeout=0.01, rtscts=False, any_chip=False)
        chip, ser, baud, prod, _ = A.open_chip(args, opener)
        self.assertEqual((baud, prod), (230400, "AMBE3000R"))
        self.assertEqual(opened, [460800, 230400])
        args.baud = 460800
        with self.assertRaisesRegex(A.ChipError, "no answer at 460800"):
            A.open_chip(args, opener)

    def test_chip_with_parity_off(self):
        # DVMEGA's DVstick 33 answers with no parity field (its chip is set up with parity off): open_chip must
        # fall back to packets without parity at the same speed, not report "no answer"
        fake = FakeChip(parity=False)

        def opener(port, baud, timeout, rtscts):
            return FakeSerial(fake, baud=baud)

        args = A.argparse.Namespace(port="FAKE", baud=460800, timeout=0.01, rtscts=False, any_chip=False)
        chip, ser, baud, prod, _ = A.open_chip(args, opener)
        self.assertEqual((baud, prod, chip.parity), (460800, "AMBE3000R", False))
        chip.set_rate("dmr")
        self.assertEqual(fake.rate, ("t", 33))
        s = [((k * 37) % 2000) - 1000 for k in range(160 * 2)]
        self.assertEqual(len(A.run_enc(chip, "dmr", "air", s)), 2)

    def test_parity_on_chip_still_uses_parity(self):
        fake = FakeChip()

        def opener(port, baud, timeout, rtscts):
            return FakeSerial(fake, baud=baud)

        args = A.argparse.Namespace(port="FAKE", baud=460800, timeout=0.01, rtscts=False, any_chip=False)
        chip, _, _, _, _ = A.open_chip(args, opener)
        self.assertTrue(chip.parity)

    def test_main_enc_dec_files(self):
        fake = FakeChip()
        opener = lambda port, baud, t, r: FakeSerial(fake, baud=baud)  # noqa: E731
        with tempfile.TemporaryDirectory() as d:
            d = pathlib.Path(d)
            with wave.open(str(d / "in.wav"), "wb") as w:
                w.setnchannels(1)
                w.setsampwidth(2)
                w.setframerate(8000)
                w.writeframes(struct.pack("<500h", *[(k * 13) % 3000 - 1500 for k in range(500)]))
            for mode in ("dmr", "dstar"):
                A.main(["--port", "FAKE", "--timeout", "0.01", "both", mode, str(d / "in.wav"),
                        str(d / "out.wav"), str(d / "out.frames")], opener=opener)
                self.assertEqual((d / "out.frames").stat().st_size, 4 * 9)
                with wave.open(str(d / "out.wav")) as w:
                    self.assertEqual((w.getframerate(), w.getnchannels(), w.getnframes()), (8000, 1, 640))
            with wave.open(str(d / "st.wav"), "wb") as w:
                w.setnchannels(2)
                w.setsampwidth(2)
                w.setframerate(8000)
                w.writeframes(b"\0" * 400)
            with self.assertRaisesRegex(SystemExit, "only 8000 Hz 16-bit mono"):
                A.main(["--port", "FAKE", "enc", "dmr", str(d / "st.wav"), str(d / "x")], opener=opener)


class BitOrder(unittest.TestCase):
    def test_permutations(self):
        rng = random.Random(1)
        for mode in ("dmr", "dstar"):
            pos = A.air_positions(mode)
            self.assertEqual(sorted(pos), sorted(A.CW_ORDER), mode)  # the same 72 code word bits
            for order in ("cw", "air", "airrev"):
                for _ in range(200):
                    f = bytes(rng.randrange(256) for _ in range(9))
                    self.assertEqual(A.chip_to_sbx(mode, order, A.sbx_to_chip(mode, order, f)), f)
                    self.assertEqual(A.sbx_to_chip(mode, order, A.chip_to_sbx(mode, order, f)), f)

    def test_single_bits_move_one_to_one(self):
        for mode in ("dmr", "dstar"):
            seen = set()
            for j in range(72):
                chip = bytearray(9)
                chip[j >> 3] = 0x80 >> (j & 7)
                s = A.chip_to_sbx(mode, "cw", chip)
                ones = [i for i in range(72) if A.bit_get(mode, s, i)]
                self.assertEqual(len(ones), 1)
                seen.add(ones[0])
                # that bit sits at the code word position cw order j names
                self.assertEqual(A.air_positions(mode)[ones[0]], A.CW_ORDER[j])
            self.assertEqual(len(seen), 72)

    def test_default_is_air(self):
        # the bench (2026-12-23, DVMEGA DVstick 33): the chip's own frames in air order needed 0 FEC corrections in
        # both modes, cw about 6 a frame; so with no --bitorder the chip's bytes are ShackBox's unchanged
        rng = random.Random(2)
        fr = bytes(rng.randrange(256) for _ in range(9 * 5))
        with tempfile.TemporaryDirectory() as d:
            d = pathlib.Path(d)
            (d / "in.chip").write_bytes(fr)
            for mode in ("dmr", "dstar"):
                for cmd in ("tosbx", "tochip"):
                    A.main([cmd, mode, str(d / "in.chip"), str(d / "out")])
                    self.assertEqual((d / "out").read_bytes(), fr, (mode, cmd))
                A.main(["--bitorder", "cw", "tosbx", mode, str(d / "in.chip"), str(d / "out")])
                self.assertNotEqual((d / "out").read_bytes(), fr, mode)

    def test_dmr_first_air_bit_is_c0_msb(self):
        # ambe_frame.c: air bit 0 is fr[W[0]][X[0]] = fr[0][23], C0's MS (data) bit = cw bit 0
        self.assertEqual(A.air_positions("dmr")[0], (0, 23))
        self.assertEqual(A.sbx_to_chip("dmr", "cw", bytes([0x80]) + bytes(8))[0], 0x80)


if __name__ == "__main__":
    unittest.main(verbosity=1)
