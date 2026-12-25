//! JS8 (crates/js8, built from JS8Core, MIT): the frame codec, the message
//! unpacker and renderer, the varicode callsign/grid/alphanumeric packers,
//! the JSC dictionary reader and its bit decoder. Random, truncated and
//! bit-flipped frames, dictionaries and bit streams must never panic, hang
//! or read out of bounds. Nothing here keys a radio. Made-up calls only.
#![allow(clippy::unwrap_used, dead_code)]

use js8::code::{self, Frame, N};
use js8::text::Text;
use std::hint::black_box;

// ---- the frame codec and message layer ----

#[test]
fn frame_message_and_render() {
    // The 77-bit payload is built from fuzzed bytes; try it as a raw
    // payload (code::check), a (value, rem, kind) frame and a text frame.
    fuzzkit::bytes("js8_frame", 400_000, &[], 64, |b| {
        // value from the first 8 bytes, rem and kind from the next two.
        let value = {
            let mut v = 0u64;
            for &x in b.iter().take(8) {
                v = (v << 8) | u64::from(x);
            }
            v
        };
        let rem = b.get(8).copied().unwrap_or(0);
        let kind = b.get(9).copied().unwrap_or(0);
        let f = Frame::from_parts(value, rem, kind);
        unpack_and_render(&f);

        // A payload of 11 bytes checked and (if it checks) round-tripped.
        let payload = fuzzkit::arr::<11>(b);
        if let Some(cf) = code::check(&payload) {
            unpack_and_render(&cf);
            let p2 = code::payload(&cf);
            let _ = black_box(p2);
        }
        let _ = black_box(code::crc12(&payload));

        // A codeword of 174 bits and its parity/payload recovery.
        let bits = fuzzkit::arr::<N>(b);
        let _ = black_box(code::failed_checks(&bits));
        let _ = black_box(code::payload_of(&bits));
        let _ = black_box(code::codeword(&payload));

        // A text frame from fuzzed bytes.
        if let Some(tf) = Frame::from_text(b, kind) {
            unpack_and_render(&tf);
            let _ = black_box(tf.text());
        }
    });
}

fn unpack_and_render(f: &Frame) {
    let _ = black_box(code::payload(f));
    let _ = black_box(js8::message::readable(f));
    if let Some(m) = js8::message::unpack_nodict(f) {
        let mut t = Text::<80>::default();
        js8::message::render(&m, &mut t);
        assert!(t.len() <= 80, "render overran its Text buffer");
        let _ = black_box(t.as_bytes().len());
    }
    // tones for every submode must stay symbols.
    for sub in [
        js8::Submode::Normal,
        js8::Submode::Fast,
        js8::Submode::Turbo,
        js8::Submode::Slow,
        js8::Submode::Ultra,
    ] {
        let _ = black_box(code::tones(sub, f));
    }
}

// ---- message packers (text in) ----

#[test]
fn message_packers() {
    fuzzkit::text(
        "js8_pack",
        300_000,
        &[
            "W1BAW: @ALLCALL CQ CQ CQ FN42",
            "W1BAW: K1ABC SNR -08",
            "@HB HEARTBEAT FN42",
            "HELLO WORLD 73",
            "VE3XYZ/P",
        ],
        80,
        |s| {
            let b = s.as_bytes();
            let _ = black_box(js8::message::pack_heartbeat(b, b"W1BAW"));
            let _ = black_box(js8::message::pack_compound(b));
        },
    );
}

// ---- varicode packers/unpackers ----

#[test]
fn varicode_pack_unpack() {
    fuzzkit::bytes(
        "js8_varicode",
        400_000,
        &[
            b"W1BAW",
            b"K1ABC",
            b"FN42",
            b"VE3XYZ",
            b"@ALLCALL",
            b"HELLO",
        ],
        32,
        |b| {
            let mut portable = false;
            let packed = js8::varicode::pack_callsign(b, &mut portable);
            let back = js8::varicode::unpack_callsign(packed, portable);
            let _ = black_box(back.as_bytes().len());

            let p50 = js8::varicode::pack_alphanumeric50(b);
            let t50 = js8::varicode::unpack_alphanumeric50(p50);
            let _ = black_box(t50.as_bytes().len());

            let g = js8::varicode::pack_grid(b);
            let _ = black_box(js8::varicode::unpack_grid(g));

            let _ = black_box(js8::varicode::group_number(b));
            let _ = black_box(js8::varicode::command_number(b));
            if let Some(&c0) = b.first() {
                let _ = black_box(js8::varicode::huffman_code(c0));
                let n = c0 as i8;
                let _ = black_box((
                    js8::varicode::command_name(n),
                    js8::varicode::is_snr_command(n),
                    js8::varicode::command_allowed(n),
                    js8::varicode::command_autoreply(n),
                    js8::varicode::command_buffered(n),
                    js8::varicode::command_checksum_bits(n),
                ));
            }
        },
    );
}

// ---- the JSC dictionary reader ----

/// A minimal valid JSC dictionary file (the `tools/js8jsc` layout): header,
/// count+1 offsets, count sorted indices, then the words' text. The digest
/// is not checked on reading, so a placeholder is fine for a seed.
fn tiny_jsc() -> Vec<u8> {
    let words: [&[u8]; 4] = [b"THE", b"AND", b"CQ", b"DE"];
    let count = words.len() as u32;
    let text: Vec<u8> = words.iter().flat_map(|w| w.iter().copied()).collect();
    let max = words.iter().map(|w| w.len()).max().unwrap_or(0) as u32;
    let mut offsets = Vec::new();
    let mut acc = 0u32;
    offsets.push(0u32);
    for w in words {
        acc += w.len() as u32;
        offsets.push(acc);
    }
    // sorted index: words by bytes then number
    let mut sorted: Vec<u32> = (0..count).collect();
    sorted.sort_by(|&a, &b| words[a as usize].cmp(words[b as usize]).then(a.cmp(&b)));
    let mut f = Vec::new();
    f.extend_from_slice(js8::jsc::MAGIC);
    for v in [count, text.len() as u32, max, 0u32, 0, 0] {
        f.extend_from_slice(&v.to_le_bytes());
    }
    for o in offsets {
        f.extend_from_slice(&o.to_le_bytes());
    }
    for s in sorted {
        f.extend_from_slice(&s.to_le_bytes());
    }
    f.extend_from_slice(&text);
    f
}

#[test]
fn jsc_dictionary_file() {
    let seed = tiny_jsc();
    // Sanity: the seed opens, so the mutator starts from a real file.
    assert!(
        js8::jsc::Dict::open(seed.as_slice()).is_some(),
        "the tiny JSC seed does not open"
    );
    fuzzkit::bytes("js8_jsc", 200_000, &[&seed], 2000, |b| {
        if let Some(mut d) = js8::jsc::Dict::open(b) {
            let count = d.len();
            let _ = black_box((count, d.digest(), d.max_len(), d.is_empty()));
            let mut wbuf = [0u8; js8::jsc::MAX_WORD];
            // A handful of word indices, in and out of range.
            for i in [0u32, 1, count.wrapping_sub(1), count, count.wrapping_add(7)] {
                if let Some(len) = d.word(i, &mut wbuf) {
                    assert!(len <= js8::jsc::MAX_WORD);
                }
            }
            for key in [&b"THE"[..], b"ZZZ", b"", b"CQ"] {
                let _ = black_box(d.lookup(key));
            }
        }
    });
}

#[test]
fn jsc_bit_decode_and_compress() {
    let seed = tiny_jsc();
    fuzzkit::run(
        fuzzkit::Config::new("js8_jsc_bits", 200_000),
        {
            move |rng: &mut fuzzkit::Rng| {
                // A random bit count and random bits, decoded against the
                // dict; plus a fuzzed text to compress.
                let nbits = rng.below(400);
                let mut bits = vec![0u8; nbits.div_ceil(8)];
                rng.fill(&mut bits);
                let text = fuzzkit::gen_bytes(rng, &[b"THE AND CQ DE".to_vec()], 200);
                (seed.clone(), nbits, bits, text)
            }
        },
        |case: &(Vec<u8>, usize, Vec<u8>, Vec<u8>), _| {
            let (seed, nbits, bits, text) = case;
            let bit = |i: usize| -> bool {
                bits.get(i / 8)
                    .map(|b| (b >> (7 - i % 8)) & 1 != 0)
                    .unwrap_or(false)
            };
            // decode_bits with a no-op word callback, counting only.
            let count = js8::jsc::Dict::open(seed.as_slice())
                .map(|d| d.len())
                .unwrap_or(0);
            let _ = black_box(js8::jsc::decode_bits(*nbits, bit, count, |_, _| true));
            // decompress into a bounded Text, and compress a fuzzed text.
            if let Some(mut d) = js8::jsc::Dict::open(seed.as_slice()) {
                let mut out = Text::<128>::default();
                let _ = black_box(js8::jsc::decompress(&mut d, *nbits, bit, &mut out));
                assert!(out.len() <= 128);
                let mut words = 0u32;
                js8::jsc::compress(&mut d, text, |c, chars| {
                    words = words.saturating_add(1);
                    let _ = black_box((c.bits, c.len, chars));
                    words < 10_000
                });
            }
        },
        |case: &(Vec<u8>, usize, Vec<u8>, Vec<u8>)| {
            format!(
                "nbits {}, bits {}, text {}",
                case.1,
                fuzzkit::show_bytes(&case.2),
                fuzzkit::show_bytes(&case.3)
            )
        },
    );
}

// ---- the assembler (pieces into a message) ----

#[test]
fn assembler_pieces() {
    fuzzkit::run(
        fuzzkit::Config::new("js8_assemble", 100_000),
        |rng: &mut fuzzkit::Rng| {
            let n = rng.range(1, 40);
            (0..n)
                .map(|_| {
                    let kind = rng.u8();
                    let header = rng.one_in(2);
                    let dt = rng.below(600) as u32;
                    let freq = rng.u32() as f32 / 1000.0;
                    let mut text = vec![0u8; rng.below(40)];
                    rng.fill(&mut text);
                    (dt, freq, kind, header, text)
                })
                .collect::<Vec<_>>()
        },
        |pieces: &Vec<(u32, f32, u8, bool, Vec<u8>)>, _| {
            let mut asm = js8::assemble::Assembler::<8>::new(90);
            let mut now = 0u32;
            for (dt, freq, kind, header, text) in pieces {
                now = now.wrapping_add(*dt);
                let piece = if *header {
                    js8::assemble::Piece::Header
                } else {
                    js8::assemble::Piece::Text
                };
                let ev = asm.push(now, *freq, *kind, piece, text);
                let _ = black_box(ev);
                asm.expire(now);
                let _ = black_box(asm.done().as_bytes().len());
                for (f, t) in asm.pending() {
                    let _ = black_box((f, t.len()));
                }
            }
        },
        |pieces: &Vec<(u32, f32, u8, bool, Vec<u8>)>| {
            pieces
                .iter()
                .map(|(dt, freq, kind, h, t)| {
                    format!("+{dt} f{freq} k{kind} h{h} {}", fuzzkit::show_bytes(t))
                })
                .collect::<Vec<_>>()
                .join("\n")
        },
    );
}
