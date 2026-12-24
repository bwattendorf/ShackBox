#!/usr/bin/env python3
"""Host test of tools/voc_wav (build it first: tools/voc_wav/build.sh). Runs where the binary runs (WSL/Linux):

    python3 tools/voc_wav/test_voc_wav.py [path/to/voc_wav]

Round-trips a synthetic voiced signal through enc, dec, both, check and params for dmr and dstar, and checks: the frame
count (ceil(samples / 160)), the frames file's size, the output WAV's header field by field and its size, that
dec of enc's frames gives the same samples as both, that our own frames need no FEC corrections, that the
decoded sound has the input's level within 10 dB and follows its loudness, that params prints a row a frame with
the voiced frames' pitch in the input's range, and that a 16 kHz file, a stereo file,
a non-WAV file and a cut frames file are refused with a message. Also checks tools/ambe_ref.py's "cw" bit order
on real frames: C0 (the chip's first 24 bits in that order) has even parity, and cw there and back is the same.
Prints "test_voc_wav: N checks, M failed"; exit 1 on a failure.
"""
import math
import pathlib
import struct
import subprocess
import sys
import tempfile

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
import ambe_ref  # noqa: E402

BIN = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else HERE / "voc_wav"
checks = failed = 0


def check(cond, what):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("FAIL:", what)


def wav_bytes(samples, rate=8000, chans=1, bits=16):
    data = struct.pack("<%dh" % len(samples), *samples)
    fmt = struct.pack("<HHIIHH", 1, chans, rate, rate * chans * bits // 8, chans * bits // 8, bits)
    return b"RIFF" + struct.pack("<I", 4 + 8 + 16 + 8 + len(data)) + b"WAVE" + b"fmt " + struct.pack("<I", 16) + \
        fmt + b"data" + struct.pack("<I", len(data)) + data


def synth(n):
    """Two vowel-like syllables with a pause: harmonics of a gliding pitch under an envelope."""
    out, ph = [], 0.0
    for i in range(n):
        t = i / 8000.0
        f0 = 110 + 30 * math.sin(2 * math.pi * 1.3 * t)
        ph += 2 * math.pi * f0 / 8000.0
        env = max(0.0, math.sin(2 * math.pi * 1.0 * t)) ** 2
        v = sum(math.sin(k * ph) / k for k in range(1, 20)) * env
        out.append(int(max(-32767, min(32767, 6000 * v))))
    return out


def run(*args):
    p = subprocess.run([str(BIN)] + [str(a) for a in args], capture_output=True, text=True)
    return p.returncode, p.stdout + p.stderr


def read_wav(path):
    b = pathlib.Path(path).read_bytes()
    return b[:44], list(struct.unpack("<%dh" % ((len(b) - 44) // 2), b[44:]))


def rms(x):
    return math.sqrt(sum(v * v for v in x) / max(1, len(x)))


def main():
    if not BIN.exists():
        print("test_voc_wav: %s not built (tools/voc_wav/build.sh)" % BIN)
        return 1
    n = 8000 * 2 + 77            # 2.01 s, not a whole number of frames
    nf = -(-n // 160)
    s = synth(n)
    with tempfile.TemporaryDirectory() as d:
        d = pathlib.Path(d)
        (d / "in.wav").write_bytes(wav_bytes(s))
        for mode in ("dmr", "dstar"):
            rc, out = run("enc", mode, d / "in.wav", d / "a.frames")
            check(rc == 0, "%s enc rc %d: %s" % (mode, rc, out))
            check(("-> %d frames" % nf) in out, "%s enc frame count: %s" % (mode, out))
            check((d / "a.frames").stat().st_size == 9 * nf, "%s frames file size" % mode)
            rc, out = run("both", mode, d / "in.wav", d / "b.wav", d / "b.frames")
            check(rc == 0, "%s both rc" % mode)
            check((d / "b.frames").read_bytes() == (d / "a.frames").read_bytes(), "%s both frames == enc" % mode)
            rc, out = run("dec", mode, d / "a.frames", d / "c.wav")
            check(rc == 0 and ("decoded %d frames" % nf) in out, "%s dec: %s" % (mode, out))
            hb, sb = read_wav(d / "b.wav")
            hc, sc = read_wav(d / "c.wav")
            check(sb == sc and hb == hc, "%s dec of enc's frames == both" % mode)
            bytes_ = nf * 160 * 2
            want = b"RIFF" + struct.pack("<I", 36 + bytes_) + b"WAVEfmt " + struct.pack("<IHHIIHH", 16, 1, 1, 8000,
                                                                                         16000, 2, 16) + \
                b"data" + struct.pack("<I", bytes_)
            check(hc == want, "%s WAV header %r" % (mode, hc))
            check(len(sc) == nf * 160, "%s WAV samples %d" % (mode, len(sc)))
            lvl = 20 * math.log10((rms(sc) + 1) / (rms(s) + 1))
            check(abs(lvl) < 10, "%s level %.1f dB" % (mode, lvl))
            # loudness follows the input: louder in the syllables than in the pause (with the encoder's lag)
            loud = rms(sc[800:3200])      # 0.1-0.4 s, the first syllable
            quiet = rms(sc[5200:7600])    # 0.65-0.95 s, the pause (the envelope is 0 from 0.5 to 1 s)
            check(loud > 4 * (quiet + 1), "%s syllable %.0f vs pause %.0f" % (mode, loud, quiet))
            rc, out = run("check", mode, d / "a.frames")
            check(rc == 0 and ", 0 with corrections" in out and "looks like ShackBox" in out,
                  "%s own frames need no corrections: %s" % (mode, out))
            # params: one line a frame after the header (frame number, 0 corrections, b0..b8, f0, L, voiced
            # harmonics, gamma, mean log2 Ml); the voiced frames' pitch follows the input's 80-140 Hz glide
            rc, out = run("params", mode, d / "a.frames")
            rows = [r.split() for r in out.splitlines() if r and not r.startswith("#")]
            check(rc == 0 and out.startswith("# frame errs b0 b1") and len(rows) == nf,
                  "%s params: rc %d, %d rows of %d" % (mode, rc, len(rows), nf))
            check(all(len(r) == 16 and r[0] == str(i) and r[1] == "0" for i, r in enumerate(rows)),
                  "%s params rows numbered, 16 fields, no corrections" % mode)
            f0s = sorted(float(r[11]) for r in rows if len(r) == 16 and r[11] != "-" and int(r[13]) * 2 > int(r[12]))
            inside = sum(75 < f < 150 for f in f0s)
            check(len(f0s) > nf // 4 and inside >= 0.8 * len(f0s) and 95 < f0s[len(f0s) // 2] < 135,
                  "%s params pitch: %d voiced frames, %d in 75-150 Hz, median %s" %
                  (mode, len(f0s), inside, f0s[len(f0s) // 2] if f0s else None))
            # a frames file in another order is noticed (here: every byte's bits reversed)
            fr = (d / "a.frames").read_bytes()
            (d / "rev.frames").write_bytes(bytes(int("{:08b}".format(x)[::-1], 2) for x in fr))
            rc, out = run("check", mode, d / "rev.frames")
            check("NOT ShackBox" in out, "%s reversed frames noticed: %s" % (mode, out))
            # ambe_ref's cw order on real frames
            frames = [fr[i:i + 9] for i in range(0, len(fr), 9)]
            par_ok = 0
            for f in frames:
                c = ambe_ref.sbx_to_chip(mode, "cw", f)
                c0 = (c[0] << 16) | (c[1] << 8) | c[2]
                par_ok += bin(c0).count("1") % 2 == 0
                check(ambe_ref.chip_to_sbx(mode, "cw", c) == f, "%s cw round trip" % mode)
            check(par_ok == len(frames), "%s C0 even parity in cw order: %d of %d" % (mode, par_ok, len(frames)))
            # the same frames, to cw and back through ambe_ref's command line, still need no corrections
            subprocess.run([sys.executable, str(HERE.parent / "ambe_ref.py"), "tochip", mode, d / "a.frames",
                            d / "a.chip"], check=True, capture_output=True)
            subprocess.run([sys.executable, str(HERE.parent / "ambe_ref.py"), "tosbx", mode, d / "a.chip",
                            d / "back.frames"], check=True, capture_output=True)
            check((d / "back.frames").read_bytes() == fr, "%s tochip/tosbx round trip" % mode)

        # refusals
        (d / "r16.wav").write_bytes(wav_bytes(s[:1600], rate=16000))
        rc, out = run("enc", "dmr", d / "r16.wav", d / "x.frames")
        check(rc != 0 and "16000 Hz" in out and "only 8000 Hz 16-bit mono" in out, "16 kHz refused: %s" % out)
        (d / "st.wav").write_bytes(wav_bytes(s[:1600], chans=2))
        rc, out = run("both", "dstar", d / "st.wav", d / "x.wav")
        check(rc != 0 and "2 channel" in out, "stereo refused: %s" % out)
        check(not (d / "x.wav").exists(), "no output written for a refused file")
        (d / "junk.wav").write_bytes(b"not a wav file at all")
        rc, out = run("enc", "dmr", d / "junk.wav", d / "x.frames")
        check(rc != 0 and "not a RIFF/WAVE" in out, "junk refused: %s" % out)
        (d / "cut.frames").write_bytes(b"\0" * 20)
        rc, out = run("dec", "dmr", d / "cut.frames", d / "x.wav")
        check(rc != 0 and "not a whole number" in out, "cut frames refused: %s" % out)
        rc, out = run("enc", "p25", d / "in.wav", d / "x.frames")
        check(rc == 2 and "usage" in out, "unknown mode refused")

    print("test_voc_wav: %d checks, %d failed" % (checks, failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
