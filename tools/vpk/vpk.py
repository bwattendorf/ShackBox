#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Pack a user's own voice clips into one ShackBox voice-pack card file.

A blind operator hears the radio read the screen in a voice the operator
records: one short clip per word of the fixed readout vocabulary (the
`announce` crate's `Word`). This tool bundles those clips into ONE file the
radio reads (`crates/announce/src/pack.rs`, `shackbox_announce.h`), so a card
holds a single `.vpk` instead of dozens of loose WAVs.

ShackBox ships NO audio: the operator (or a friend, or a text-to-speech tool)
records the clips. Each clip is a WAV named `<stem>.wav`, where the stems are
the words in `tools/vpk/words.txt` (index order; run `--list` to print them,
with what each word is read for). A missing clip is allowed: its slot is left
empty and the radio falls back to Morse for that word.

Every clip must be PCM, mono, 16-bit, at the target sample rate (default
8000 Hz, the radio's speech rate). The tool refuses anything else rather than
pack a clip the radio would play at the wrong pitch.

File layout (little-endian), the same the Rust reader validates:

    0  magic "SVP1"
    4  version u16 = 1
    6  word_count u16          (len(words.txt))
    8  sample_rate u32
   12  reserved u32 = 0
   16  index   word_count * { u32 pcm_offset, u32 pcm_len }  (0,0 = no clip)
       header_crc u32          CRC-32 over bytes 0 .. (16 + 8*word_count)
       pcm blob                clips concatenated; pcm_offset is from here

Standard library only. Run:

    python3 tools/vpk/vpk.py --list
    python3 tools/vpk/vpk.py --in CLIPS_DIR --out voice.vpk [--rate 8000]
"""

import argparse
import os
import struct
import sys
import wave
import zlib

MAGIC = b"SVP1"
VERSION = 1
FIXED_HEADER = 16
INDEX_ENTRY = 8
DEFAULT_RATE = 8000

# What each word is read for, for the --list help. Keyed by stem; stems not
# listed are a plain digit or letter (A-Z, 0-9), read as themselves.
NOTES = {
    "point": "decimal point in a frequency",
    "plus": '"plus" (S9 plus 20 dB)',
    "minus": '"minus"',
    "mhz": '"megahertz"',
    "khz": '"kilohertz"',
    "hz": '"hertz"',
    "sunit": 'the "S" of an S-meter reading',
    "db": '"decibels"',
    "volts": '"volts"',
    "pct": '"percent"',
    "batt": '"battery"',
    "mode": '"mode"',
    "menu": '"menu"',
    "pwr": '"power"',
    "watts": '"watts"',
    "on": '"on"',
    "off": '"off"',
    "low": '"low"',
    "high": '"high"',
    "chg": '"charging"',
    "ext": '"external" (external DC)',
    "tx": '"transmit"',
    "rx": '"receive"',
    "err": '"error"',
    "space": "a short gap between words",
    "usb": "mode USB",
    "lsb": "mode LSB",
    "cw": "mode CW",
    "am": "mode AM",
    "fm": "mode FM",
    "wfm": "mode WFM",
    "rtty": "mode RTTY",
    "data": "mode DATA",
    "freedv": "mode FreeDV",
    "dstar": "mode D-STAR",
    "dmr": "mode DMR",
    "ysf": "mode YSF (Fusion)",
    "nxdn": "mode NXDN",
    "p25": "mode P25",
    "m17": "mode M17",
}


class VpkError(Exception):
    """A clip or an argument the packer refuses, with a plain reason."""


def words_path():
    return os.path.join(os.path.dirname(os.path.abspath(__file__)), "words.txt")


def load_words(path=None):
    """The ordered list of clip stems (index order)."""
    with open(path or words_path(), "r", encoding="utf-8") as f:
        stems = [line.strip() for line in f if line.strip()]
    if not stems:
        raise VpkError("words.txt is empty")
    if len(set(stems)) != len(stems):
        raise VpkError("words.txt has a duplicate stem")
    return stems


def read_clip(path, rate):
    """Read a mono 16-bit PCM WAV at `rate`, returning its sample bytes.

    Refuses (with a reason) anything that is not PCM/mono/16-bit/at `rate`,
    so a clip is never packed at the wrong pitch or format.
    """
    try:
        with wave.open(path, "rb") as w:
            channels = w.getnchannels()
            width = w.getsampwidth()
            fr = w.getframerate()
            comp = w.getcomptype()
            frames = w.getnframes()
            pcm = w.readframes(frames)
    except wave.Error as e:
        raise VpkError(f"{path}: not a readable PCM WAV ({e})")
    if comp != "NONE":
        raise VpkError(f"{path}: compressed WAV ({comp}); needs plain PCM")
    if channels != 1:
        raise VpkError(f"{path}: {channels} channels; needs mono")
    if width != 2:
        raise VpkError(f"{path}: {width*8}-bit; needs 16-bit")
    if fr != rate:
        raise VpkError(f"{path}: {fr} Hz; needs {rate} Hz (use --rate to change)")
    # 16-bit mono: one sample is 2 bytes. Keep it even.
    if len(pcm) % 2 != 0:
        pcm = pcm[:-1]
    return pcm


def build(sample_rate, clips):
    """Build the pack bytes from `clips`, a list of `bytes|None` in index
    order (None = no clip for that slot). The layout matches the Rust reader.
    """
    if not (0 < sample_rate <= 0xFFFFFFFF):
        raise VpkError(f"sample rate {sample_rate} out of range")
    word_count = len(clips)
    if not (0 < word_count <= 0xFFFF):
        raise VpkError(f"word count {word_count} out of range")

    header = bytearray()
    header += MAGIC
    header += struct.pack("<H", VERSION)
    header += struct.pack("<H", word_count)
    header += struct.pack("<I", sample_rate)
    header += struct.pack("<I", 0)  # reserved

    blob = bytearray()
    for pcm in clips:
        if pcm:
            if len(blob) > 0xFFFFFFFF or len(pcm) > 0xFFFFFFFF:
                raise VpkError("a clip or the pack is larger than 4 GiB")
            header += struct.pack("<II", len(blob), len(pcm))
            blob += pcm
        else:
            header += struct.pack("<II", 0, 0)

    crc = zlib.crc32(bytes(header)) & 0xFFFFFFFF
    out = bytearray(header)
    out += struct.pack("<I", crc)
    out += blob
    return bytes(out)


def pack_dir(clips_dir, sample_rate, stems):
    """Read `<stem>.wav` for each stem from `clips_dir`; absent clips are
    left empty. Returns (pack_bytes, present_count, missing_stems)."""
    clips = []
    present = 0
    missing = []
    for stem in stems:
        path = os.path.join(clips_dir, stem + ".wav")
        if os.path.isfile(path):
            clips.append(read_clip(path, sample_rate))
            present += 1
        else:
            clips.append(None)
            missing.append(stem)
    return build(sample_rate, clips), present, missing


def cmd_list(stems):
    print(f"{len(stems)} words to record (name each WAV <stem>.wav):\n")
    for i, stem in enumerate(stems):
        if stem.isalnum() and len(stem) == 1:
            note = f'spoken "{stem}"'
        else:
            note = NOTES.get(stem, "")
        print(f"  {i:3d}  {stem + '.wav':14s} {note}")
    print(
        "\nMissing clips are allowed: the radio reads those words in Morse.\n"
        "Clips must be PCM mono 16-bit at the pack's sample rate."
    )


def main(argv=None):
    ap = argparse.ArgumentParser(description="ShackBox voice-pack packer")
    ap.add_argument("--list", action="store_true", help="list the words to record and exit")
    ap.add_argument("--in", dest="indir", help="folder of <stem>.wav clips")
    ap.add_argument("--out", help="output .vpk file")
    ap.add_argument("--rate", type=int, default=DEFAULT_RATE, help="PCM sample rate (Hz)")
    ap.add_argument("--words", help="path to words.txt (default: next to this tool)")
    args = ap.parse_args(argv)

    try:
        stems = load_words(args.words)
        if args.list:
            cmd_list(stems)
            return 0
        if not args.indir or not args.out:
            ap.error("--in and --out are required (or use --list)")
        if not os.path.isdir(args.indir):
            raise VpkError(f"--in folder not found: {args.indir}")
        data, present, missing = pack_dir(args.indir, args.rate, stems)
        with open(args.out, "wb") as f:
            f.write(data)
        print(
            f"Wrote {args.out}: {present}/{len(stems)} clips packed, "
            f"{len(missing)} empty (Morse fallback), {len(data)} bytes, "
            f"{args.rate} Hz."
        )
        if missing:
            shown = ", ".join(missing[:12]) + ("..." if len(missing) > 12 else "")
            print(f"  empty slots: {shown}")
        return 0
    except VpkError as e:
        print(f"error: {e}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
