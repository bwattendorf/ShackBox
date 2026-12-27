#!/usr/bin/env python3
"""cq.wav for the test: a made-up RTTY call, 45.45 baud, tones 2125 and 2295
Hz, 16000 samples a second. python3 make_wav.py [FILE]"""
import math
import struct
import sys
import wave

RATE, BAUD, MARK, SPACE = 16000, 45.45, 2125.0, 2295.0
TEXT = "\r\nRYRYRY CQ CQ DE W1BAW W1BAW K\r\n"
# ITA2 (ITU-T S.1): a letter's five bits, the first sent the lowest
LETTERS = "\0E\nA SIU\rDRJNFCKTZLWHYPQOBG\0MXV\0"
FIGURES = "\x003\n- \a87\r\x004\a,!:(5\")2#6019?&\0./;\0"


def codes(text):
    figures = False
    for c in text:
        if c in LETTERS[1:]:
            if figures and c not in "\n\r ":
                figures = False
                yield 31
            yield LETTERS.index(c)
        else:
            if not figures:
                figures = True
                yield 27
            yield FIGURES.index(c)


def samples(text):
    phase, at, sent = 0.0, 0.0, 0
    bits = [1] * 40                     # a carrier first
    for code in codes(text):
        bits += [0] + [code >> i & 1 for i in range(5)] + [1, 1]    # a start bit, five, the stop bit
    for bit in bits + [1] * 20:
        at += RATE / BAUD
        while sent < at:
            phase += 2 * math.pi * (MARK if bit else SPACE) / RATE
            sent += 1
            yield int(round(8000 * math.sin(phase)))


def main():
    with wave.open(sys.argv[1] if len(sys.argv) > 1 else "cq.wav", "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(b"".join(struct.pack("<h", s) for s in samples(TEXT)))


if __name__ == "__main__":
    main()
