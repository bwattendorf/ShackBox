//! C interface for the blind-operator spoken readout (see
//! `include/shackbox_announce.h` and the `announce` crate).
//!
//! The firmware builds a readout as a list of word indices (`sbx_announce_*`
//! write `i32` indices into a caller buffer), then either plays each word's
//! clip from the voice pack (`sbx_vpk_*` say where each clip lies in the
//! card file) or, with no pack, turns the list into a Morse string with
//! `sbx_announce_morse` and sends it on the CW sidetone. Integers and
//! pointers only; no float across the interface.

use announce::pack::VoicePack;
use announce::{battery, frequency, mode, smeter, spell, to_morse, Word};
use core::ffi::c_int;

/// Scratch large enough for any single readout (the longest is a spelled
/// menu name); longer input is clipped, never a panic.
const SCRATCH: usize = 256;

/// Copy `words` as `i32` indices into `out` (`cap` slots), returning the
/// count written, or -1 for NULL / negative `cap`.
///
/// # Safety
/// `out` points to `cap` writable `i32`s.
unsafe fn write_indices(words: &[Word], out: *mut i32, cap: c_int) -> c_int {
    if out.is_null() || cap < 0 {
        return -1;
    }
    let cap = cap as usize;
    let dst = unsafe { core::slice::from_raw_parts_mut(out, cap) };
    let n = words.len().min(cap);
    for (slot, w) in dst.iter_mut().zip(words.iter()).take(n) {
        *slot = i32::from(w.index());
    }
    n as c_int
}

/// Build the readout for a frequency in hertz. Returns the word count, or -1
/// for NULL / negative `cap`.
///
/// # Safety
/// `out` points to `cap` writable `i32`s.
#[no_mangle]
pub unsafe extern "C" fn sbx_announce_freq(hz: u64, out: *mut i32, cap: c_int) -> c_int {
    let mut t = [Word::Zero; SCRATCH];
    let n = frequency(hz, &mut t);
    unsafe { write_indices(&t[..n], out, cap) }
}

/// Build the readout for a mode code (see the header for the list; an
/// unknown code reads "error").
///
/// # Safety
/// `out` points to `cap` writable `i32`s.
#[no_mangle]
pub unsafe extern "C" fn sbx_announce_mode(code: c_int, out: *mut i32, cap: c_int) -> c_int {
    let c = if (0..=255).contains(&code) {
        code as u8
    } else {
        255
    };
    let mut t = [Word::Zero; 2];
    let n = mode(c, &mut t);
    unsafe { write_indices(&t[..n], out, cap) }
}

/// Build the readout for an S-meter reading: S-unit clamped to 0..=9, and
/// for a reading over S9 the decibels over. Negative values read as 0.
///
/// # Safety
/// `out` points to `cap` writable `i32`s.
#[no_mangle]
pub unsafe extern "C" fn sbx_announce_smeter(
    s_unit: c_int,
    over_db: c_int,
    out: *mut i32,
    cap: c_int,
) -> c_int {
    let s = s_unit.clamp(0, 9) as u8;
    let over = over_db.clamp(0, i32::from(u16::MAX)) as u16;
    let mut t = [Word::Zero; SCRATCH];
    let n = smeter(s, over, &mut t);
    unsafe { write_indices(&t[..n], out, cap) }
}

/// Build the readout for a battery percentage (clamped to 0..=100).
///
/// # Safety
/// `out` points to `cap` writable `i32`s.
#[no_mangle]
pub unsafe extern "C" fn sbx_announce_battery(percent: c_int, out: *mut i32, cap: c_int) -> c_int {
    let p = percent.clamp(0, 100) as u8;
    let mut t = [Word::Zero; SCRATCH];
    let n = battery(p, &mut t);
    unsafe { write_indices(&t[..n], out, cap) }
}

/// Build a readout by spelling `text` (`len` bytes): digits, letters,
/// `.`/`+`/`-` and spaces become words; anything else is skipped. For a menu
/// name, a call sign or any short label. -1 for NULL / negative `len`.
///
/// # Safety
/// `text` points to `len` readable bytes; `out` to `cap` writable `i32`s.
#[no_mangle]
pub unsafe extern "C" fn sbx_announce_spell(
    text: *const u8,
    len: c_int,
    out: *mut i32,
    cap: c_int,
) -> c_int {
    if text.is_null() || len < 0 {
        return -1;
    }
    let s = unsafe { core::slice::from_raw_parts(text, len as usize) };
    let mut t = [Word::Zero; SCRATCH];
    let n = spell(s, &mut t);
    unsafe { write_indices(&t[..n], out, cap) }
}

/// Render a word-index list (`words`, `n` entries, as written by the
/// builders) as a plain ASCII Morse string into `out` (`cap` bytes).
/// Out-of-range indices are skipped. Returns the byte count written, or -1
/// for NULL / negative arguments.
///
/// # Safety
/// `words` points to `n` readable `i32`s; `out` to `cap` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_announce_morse(
    words: *const i32,
    n: c_int,
    out: *mut u8,
    cap: c_int,
) -> c_int {
    if words.is_null() || out.is_null() || n < 0 || cap < 0 {
        return -1;
    }
    let src = unsafe { core::slice::from_raw_parts(words, n as usize) };
    let mut t = [Word::Zero; SCRATCH];
    let mut k = 0usize;
    for &idx in src {
        if k >= SCRATCH {
            break;
        }
        if let Ok(i) = u16::try_from(idx) {
            if let Some(w) = Word::from_index(i) {
                t[k] = w;
                k += 1;
            }
        }
    }
    let dst = unsafe { core::slice::from_raw_parts_mut(out, cap as usize) };
    to_morse(&t[..k], dst) as c_int
}

/// Write word `index`'s ASCII label (its Morse text / clip file-name stem)
/// into `out` (`cap` bytes, not NUL-terminated). Returns the byte count, or
/// -1 for a bad index / NULL / negative `cap`.
///
/// # Safety
/// `out` points to `cap` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_announce_word_label(index: c_int, out: *mut u8, cap: c_int) -> c_int {
    if out.is_null() || cap < 0 {
        return -1;
    }
    let Ok(i) = u16::try_from(index) else {
        return -1;
    };
    let Some(w) = Word::from_index(i) else {
        return -1;
    };
    let label = w.label().as_bytes();
    let dst = unsafe { core::slice::from_raw_parts_mut(out, cap as usize) };
    let n = label.len().min(dst.len());
    dst[..n].copy_from_slice(&label[..n]);
    n as c_int
}

/// The number of words in the vocabulary (the voice pack's clip-slot count).
#[no_mangle]
pub extern "C" fn sbx_announce_word_count() -> c_int {
    c_int::from(Word::COUNT)
}

/// Check a voice-pack header in `buf` (`len` bytes) for a file of `file_len`
/// bytes. On success fills `*out_rate` (PCM sample rate) and `*out_words`
/// (clip-slot count) and returns 0; on a bad header returns a negative
/// `SBX_VPK_E_*` code. `out_rate`/`out_words` may be NULL.
///
/// # Safety
/// `buf` points to `len` readable bytes; `out_rate`/`out_words` are NULL or
/// writable.
#[no_mangle]
pub unsafe extern "C" fn sbx_vpk_check(
    buf: *const u8,
    len: c_int,
    file_len: u64,
    out_rate: *mut u32,
    out_words: *mut u16,
) -> c_int {
    if buf.is_null() || len < 0 {
        return -1;
    }
    let b = unsafe { core::slice::from_raw_parts(buf, len as usize) };
    match VoicePack::parse(b, file_len) {
        Ok(p) => {
            if let Some(r) = unsafe { out_rate.as_mut() } {
                *r = p.sample_rate();
            }
            if let Some(w) = unsafe { out_words.as_mut() } {
                *w = p.word_count();
            }
            0
        }
        Err(e) => -vpk_err_code(e),
    }
}

/// Where word `index`'s clip lies in the file. On a present clip fills
/// `*out_off` (absolute file offset) and `*out_len` (bytes) and returns 1;
/// returns 0 if there is no clip for that word (fall back to Morse); returns
/// a negative `SBX_VPK_E_*` code if the header itself is bad.
///
/// # Safety
/// `buf` points to `len` readable bytes; `out_off`/`out_len` are NULL or
/// writable.
#[no_mangle]
pub unsafe extern "C" fn sbx_vpk_clip(
    buf: *const u8,
    len: c_int,
    file_len: u64,
    index: c_int,
    out_off: *mut u64,
    out_len: *mut u32,
) -> c_int {
    if buf.is_null() || len < 0 || index < 0 {
        return -1;
    }
    let b = unsafe { core::slice::from_raw_parts(buf, len as usize) };
    let p = match VoicePack::parse(b, file_len) {
        Ok(p) => p,
        Err(e) => return -vpk_err_code(e),
    };
    let i = match u16::try_from(index) {
        Ok(i) => i,
        Err(_) => return 0,
    };
    match p.clip(i) {
        Some(c) => {
            if let Some(o) = unsafe { out_off.as_mut() } {
                *o = c.file_offset;
            }
            if let Some(l) = unsafe { out_len.as_mut() } {
                *l = c.len;
            }
            1
        }
        None => 0,
    }
}

fn vpk_err_code(e: announce::pack::PackError) -> c_int {
    use announce::pack::PackError::*;
    match e {
        Short => 1,
        BadMagic => 2,
        BadVersion => 3,
        BadWordCount => 4,
        BadCrc => 5,
        BadFileLength => 6,
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn freq_indices_through_c() {
        let mut out = [0i32; 16];
        let n = unsafe { sbx_announce_freq(14_074_000, out.as_mut_ptr(), 16) };
        assert_eq!(n, 7);
        // 1 4 . 0 7 4 MHZ
        assert_eq!(
            &out[..7],
            &[
                i32::from(Word::One.index()),
                i32::from(Word::Four.index()),
                i32::from(Word::Point.index()),
                i32::from(Word::Zero.index()),
                i32::from(Word::Seven.index()),
                i32::from(Word::Four.index()),
                i32::from(Word::Megahertz.index()),
            ]
        );
        assert_eq!(
            unsafe { sbx_announce_freq(0, core::ptr::null_mut(), 16) },
            -1
        );
    }

    #[test]
    fn morse_through_c_matches_crate() {
        let mut idx = [0i32; 16];
        let n = unsafe { sbx_announce_smeter(9, 20, idx.as_mut_ptr(), 16) };
        let mut s = [0u8; 32];
        let m = unsafe { sbx_announce_morse(idx.as_ptr(), n, s.as_mut_ptr(), 32) };
        assert_eq!(&s[..m as usize], b"S9+20 DB");
    }

    #[test]
    fn word_label_and_count_through_c() {
        assert_eq!(sbx_announce_word_count(), i32::from(Word::COUNT));
        let mut buf = [0u8; 8];
        let n =
            unsafe { sbx_announce_word_label(i32::from(Word::Usb.index()), buf.as_mut_ptr(), 8) };
        assert_eq!(&buf[..n as usize], b"USB");
        assert_eq!(
            unsafe { sbx_announce_word_label(-1, buf.as_mut_ptr(), 8) },
            -1
        );
        assert_eq!(
            unsafe { sbx_announce_word_label(i32::from(Word::COUNT), buf.as_mut_ptr(), 8) },
            -1
        );
    }

    #[test]
    fn spell_through_c() {
        let mut out = [0i32; 16];
        let n = unsafe { sbx_announce_spell(b"W1BAW".as_ptr(), 5, out.as_mut_ptr(), 16) };
        assert_eq!(n, 5);
        assert_eq!(out[0], i32::from(Word::W.index()));
        assert_eq!(out[1], i32::from(Word::One.index()));
        assert_eq!(
            unsafe { sbx_announce_spell(core::ptr::null(), 5, out.as_mut_ptr(), 16) },
            -1
        );
    }

    /// Build a minimal pack in a std Vec and read it back through the C ABI.
    #[test]
    fn vpk_header_and_clip_through_c() {
        extern crate std;
        use announce::pack::{crc32, FIXED_HEADER, MAGIC, VERSION};
        use std::vec::Vec;

        // Two words: a 4-byte clip, then an empty slot.
        let clips: [&[u8]; 2] = [b"abcd", b""];
        let mut hdr = Vec::new();
        hdr.extend_from_slice(&MAGIC);
        hdr.extend_from_slice(&VERSION.to_le_bytes());
        hdr.extend_from_slice(&(clips.len() as u16).to_le_bytes());
        hdr.extend_from_slice(&8000u32.to_le_bytes());
        hdr.extend_from_slice(&0u32.to_le_bytes());
        let mut blob = Vec::new();
        for c in clips {
            hdr.extend_from_slice(&(blob.len() as u32).to_le_bytes());
            hdr.extend_from_slice(&(c.len() as u32).to_le_bytes());
            blob.extend_from_slice(c);
        }
        let crc = crc32(0, &hdr);
        hdr.extend_from_slice(&crc.to_le_bytes());
        let mut file = hdr.clone();
        file.extend_from_slice(&blob);
        let file_len = file.len() as u64;
        let _ = FIXED_HEADER; // documented constant, used by the format

        let mut rate = 0u32;
        let mut words = 0u16;
        let rc = unsafe {
            sbx_vpk_check(
                hdr.as_ptr(),
                hdr.len() as c_int,
                file_len,
                &mut rate,
                &mut words,
            )
        };
        assert_eq!(rc, 0);
        assert_eq!(rate, 8000);
        assert_eq!(words, 2);

        let (mut off, mut len) = (0u64, 0u32);
        let got = unsafe {
            sbx_vpk_clip(
                hdr.as_ptr(),
                hdr.len() as c_int,
                file_len,
                0,
                &mut off,
                &mut len,
            )
        };
        assert_eq!(got, 1);
        assert_eq!(len, 4);
        assert_eq!(&file[off as usize..][..4], b"abcd");

        // Empty slot -> 0 (Morse fallback).
        let got = unsafe {
            sbx_vpk_clip(
                hdr.as_ptr(),
                hdr.len() as c_int,
                file_len,
                1,
                &mut off,
                &mut len,
            )
        };
        assert_eq!(got, 0);

        // A corrupted magic -> negative error.
        let mut bad = hdr.clone();
        bad[0] = b'X';
        assert_eq!(
            unsafe {
                sbx_vpk_check(
                    bad.as_ptr(),
                    bad.len() as c_int,
                    file_len,
                    core::ptr::null_mut(),
                    core::ptr::null_mut(),
                )
            },
            -2
        );
    }
}
