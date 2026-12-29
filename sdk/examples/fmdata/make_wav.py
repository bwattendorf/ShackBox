#!/usr/bin/env python3
"""data.wav for the test: made-up FM data as the discriminator gives it, 1200
baud, two levels, a little off centre, 24000 samples a second.
python3 make_wav.py [FILE]"""
import struct
import sys
import wave

RATE, BAUD, HIGH, CENTRE = 24000, 1200, 6000, 500


def samples(seconds):
    level, seed = 0.0, 1
    for n in range(RATE * seconds):
        if n % (RATE // BAUD) == 0:     # the next bit: a shift register's
            seed = seed >> 1 ^ (0x6000 if seed & 1 else 0)
            seed = seed or 1
        want = HIGH if seed & 1 else -HIGH
        level += (want - level) * 0.35  # rounded, as a receiver's filter leaves it
        yield int(round(level)) + CENTRE


def main():
    with wave.open(sys.argv[1] if len(sys.argv) > 1 else "data.wav", "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(b"".join(struct.pack("<h", s) for s in samples(4)))


if __name__ == "__main__":
    main()
