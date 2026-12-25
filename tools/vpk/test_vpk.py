#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Tests for tools/vpk/vpk.py (standard library only).

Every WAV here is synthetic, generated in the test (silence / a few samples):
nothing is a real voice recording, so no audio ships. The checks assert the
packer writes the exact file layout the Rust reader
(crates/announce/src/pack.rs) validates: magic, version, word count, the
index, a CRC-32 over the header, then the blob at the offsets the index
names. A missing WAV leaves an empty slot; a wrong-format WAV is refused.

Run: python3 tools/vpk/test_vpk.py
"""

import os
import struct
import sys
import tempfile
import wave
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import vpk  # noqa: E402


def write_wav(path, pcm, rate=8000, channels=1, width=2):
    with wave.open(path, "wb") as w:
        w.setnchannels(channels)
        w.setsampwidth(width)
        w.setframerate(rate)
        w.writeframes(pcm)


def parse_header(data):
    """A reference reader that mirrors crates/announce/src/pack.rs, so the
    test proves the packer's bytes are exactly what the radio expects."""
    assert data[0:4] == vpk.MAGIC, "magic"
    (version,) = struct.unpack_from("<H", data, 4)
    assert version == vpk.VERSION, "version"
    (word_count,) = struct.unpack_from("<H", data, 6)
    (rate,) = struct.unpack_from("<I", data, 8)
    header_len = vpk.FIXED_HEADER + vpk.INDEX_ENTRY * word_count
    (stored_crc,) = struct.unpack_from("<I", data, header_len)
    assert (zlib.crc32(data[:header_len]) & 0xFFFFFFFF) == stored_crc, "crc"
    blob_start = header_len + 4
    clips = []
    for i in range(word_count):
        off, length = struct.unpack_from("<II", data, vpk.FIXED_HEADER + vpk.INDEX_ENTRY * i)
        clips.append((off, length))
    return word_count, rate, blob_start, clips


def test_words_match_count():
    stems = vpk.load_words()
    # The vocabulary size the Rust side reports is Word::COUNT; words.txt is
    # its mirror and the crate test keeps them equal. Here we just sanity the
    # file is non-trivial and unique.
    assert len(stems) >= 40
    assert len(set(stems)) == len(stems)
    print(f"  words.txt: {len(stems)} stems, unique")


def test_build_layout_and_crc():
    stems = vpk.load_words()
    # Clip 0 present (4 bytes), clip 1 empty, clip 2 present (6 bytes), rest empty.
    clips = [None] * len(stems)
    clips[0] = b"\x01\x00\x02\x00"
    clips[2] = b"\x03\x00\x04\x00\x05\x00"
    data = vpk.build(8000, clips)
    word_count, rate, blob_start, idx = parse_header(data)
    assert word_count == len(stems)
    assert rate == 8000
    off0, len0 = idx[0]
    assert len0 == 4
    assert data[blob_start + off0 : blob_start + off0 + 4] == b"\x01\x00\x02\x00"
    assert idx[1] == (0, 0)  # empty slot
    off2, len2 = idx[2]
    assert len2 == 6
    assert data[blob_start + off2 : blob_start + off2 + 6] == b"\x03\x00\x04\x00\x05\x00"
    # clip 2 follows clip 0 in the blob (clip 1 added nothing).
    assert off2 == 4
    print("  build: layout, offsets and CRC match the reader's format")


def test_pack_dir_reads_and_skips():
    stems = vpk.load_words()
    with tempfile.TemporaryDirectory() as d:
        write_wav(os.path.join(d, stems[0] + ".wav"), b"\xaa\xbb" * 10, rate=8000)
        write_wav(os.path.join(d, stems[5] + ".wav"), b"\xcc\xdd" * 20, rate=8000)
        data, present, missing = vpk.pack_dir(d, 8000, stems)
        assert present == 2
        assert len(missing) == len(stems) - 2
        word_count, rate, blob_start, idx = parse_header(data)
        assert idx[0][1] == 20  # 10 samples * 2 bytes
        assert idx[5][1] == 40
        assert idx[1] == (0, 0)
    print("  pack_dir: present clips packed, missing left empty")


def test_rejects_bad_format():
    stems = vpk.load_words()
    with tempfile.TemporaryDirectory() as d:
        # Stereo: refused.
        p = os.path.join(d, stems[0] + ".wav")
        write_wav(p, b"\x00\x00\x00\x00" * 4, rate=8000, channels=2)
        try:
            vpk.read_clip(p, 8000)
            assert False, "stereo should be refused"
        except vpk.VpkError as e:
            assert "mono" in str(e)
        # Wrong rate: refused.
        write_wav(p, b"\x00\x00" * 4, rate=11025)
        try:
            vpk.read_clip(p, 8000)
            assert False, "wrong rate should be refused"
        except vpk.VpkError as e:
            assert "Hz" in str(e)
        # 8-bit: refused.
        write_wav(p, b"\x00" * 8, rate=8000, width=1)
        try:
            vpk.read_clip(p, 8000)
            assert False, "8-bit should be refused"
        except vpk.VpkError as e:
            assert "16-bit" in str(e)
    print("  read_clip: stereo / wrong-rate / 8-bit refused with a reason")


def test_rate_carried_through():
    stems = vpk.load_words()
    # Build directly at a different rate.
    clips = [None] * len(stems)
    clips[0] = b"\x00\x00"
    out = vpk.build(16000, clips)
    _, rate, _, _ = parse_header(out)
    assert rate == 16000
    print("  build: sample rate carried into the header")


def test_cli_list_runs():
    rc = vpk.main(["--list"])
    assert rc == 0
    print("  --list: runs")


def main():
    fns = [v for k, v in sorted(globals().items()) if k.startswith("test_")]
    for fn in fns:
        fn()
    print(f"OK: {len(fns)} tests passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
