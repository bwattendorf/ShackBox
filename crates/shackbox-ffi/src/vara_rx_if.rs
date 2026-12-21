//! C interface for the receive-only VARA HF monitor (see
//! `include/shackbox_vara_rx.h`). Nothing here transmits or connects.
//!
//! 12 kHz receive audio is pushed in; tone-shift bursts are reported at
//! once (detect only), and `sbx_vara_rx_work()`, called from a low-priority
//! task, decodes kept frames or advances the search for VARA's two seeds.
//! The learned seeds are saved into, and loaded from, a caller's buffer (a
//! file on the SD card) so that a restart does not search again.
//!
//! The monitor (about 235 kB) is in the receivers' shared work area
//! (`rxmode_if`): claim it for VARA first. Integers and pointers only; one
//! task.

use crate::rxmode_if;
use core::ffi::c_int;
use vara::frame::{callsign_frame, data};
use vara::seeds::Phase;
use vara::store::{load_seeds, save_seeds, SEEDS_BYTES};
use vara::{Event, Guess};

pub const SBX_VARA_EV_BURST: u8 = 1;
pub const SBX_VARA_EV_FRAME: u8 = 2;
pub const SBX_VARA_EV_SEEDS: u8 = 3;
pub const SBX_VARA_EV_SEARCH_FAILED: u8 = 4;

pub const SBX_VARA_GUESS_UNKNOWN: u8 = 0;
pub const SBX_VARA_GUESS_LEVEL1: u8 = 1;
pub const SBX_VARA_GUESS_LEVEL2OR3: u8 = 2;
pub const SBX_VARA_GUESS_CALLSIGN: u8 = 3;
pub const SBX_VARA_GUESS_CONTROL: u8 = 4;

/// Frame flags.
pub const SBX_VARA_F_CHECKSUM_OK: u8 = 1;
pub const SBX_VARA_F_FULL: u8 = 2;
pub const SBX_VARA_F_COMPRESSED: u8 = 4;
/// The frame after a CQ: `call` is the caller.
pub const SBX_VARA_F_CALLSIGN: u8 = 8;
/// A connection's first data frame: `call` is the caller.
pub const SBX_VARA_F_HEADER: u8 = 16;

/// Bytes `sbx_vara_rx_seeds_save` writes.
pub const SBX_VARA_SEEDS_BYTES: u32 = SEEDS_BYTES as u32;

/// One event (all integers).
#[repr(C)]
pub struct VaraEvent {
    /// `SBX_VARA_EV_*`.
    pub kind: u8,
    /// Frame: row of the 500 Hz table (1, 2, 3, or 15 for a callsign frame).
    pub level: u8,
    /// Burst: `SBX_VARA_GUESS_*`.
    pub guess: u8,
    /// Burst: distinct tone bins it used.
    pub tones: u8,
    /// Frame: pilots that lined up, of 24.
    pub pilots: u8,
    /// Frame: `SBX_VARA_F_*`.
    pub flags: u8,
    /// Frame: bytes in `bytes` (checksum included).
    pub len: u8,
    /// Frame: where the payload is in `bytes`, and its length.
    pub payload_at: u8,
    pub payload_len: u8,
    pub _pad: [u8; 1],
    /// Tuning offset from 1500 Hz, tenths of a hertz.
    pub offset_dhz: i16,
    /// Start, milliseconds of audio since `sbx_vara_rx_start`.
    pub at_ms: u32,
    /// Burst: length, milliseconds.
    pub dur_ms: u32,
    /// Seeds: the two generator states learned.
    pub table_seed: u32,
    pub white_seed: u32,
    /// Frame: the decoded bytes.
    pub bytes: [u8; 40],
    /// Frame: the caller's callsign (see the flags), NUL-terminated.
    pub call: [u8; 12],
    /// Frame: the payload as text, anything unprintable as '.',
    /// NUL-terminated.
    pub text: [u8; 48],
}

/// Where the monitor stands (all integers).
#[repr(C)]
pub struct VaraStatus {
    /// 1 if the seeds are known (decoding), 0 if they are being learned.
    pub have_seeds: u8,
    /// Seed search: 0 idle, 1 scanning table states, 2 decoding the kept
    /// frames, 3 scanning whitening states, 4 checking, 5 done.
    pub phase: u8,
    /// Level being searched (1 to 3).
    pub level: u8,
    /// Best pilot agreement so far, of 24.
    pub best_pilots: u8,
    /// Progress through the phase, 0 to 1000.
    pub progress: u16,
    pub _pad: u16,
    pub bursts: u32,
    pub kept: u32,
    pub frames: u32,
    pub dropped: u32,
    pub undecoded: u32,
    pub events_lost: u32,
    /// Seconds of audio since `sbx_vara_rx_start`.
    pub seconds: u32,
}

const MS_PER_SAMPLE_X3: u64 = 4; // 1000 / 750 = 4 / 3

fn ms(samples: u64) -> u32 {
    (samples * MS_PER_SAMPLE_X3 / 3).min(u32::MAX as u64) as u32
}

/// Begin monitoring: forgets the audio, the bursts, the events and the
/// seeds. 0, or -1 if VARA does not hold the work area
/// (`sbx_rxmode_claim(SBX_RXMODE_VARA)`).
#[no_mangle]
pub extern "C" fn sbx_vara_rx_start() -> c_int {
    match rxmode_if::vara() {
        Some(rx) => {
            rx.reset();
            rx.forget_seeds();
            0
        }
        None => -1,
    }
}

/// Feed 12 kHz signed 16-bit mono receive audio, upper sideband, the
/// signal centred on 1500 Hz (any chunk size). Detection only: cheap.
/// Ignored while VARA does not hold the work area.
///
/// # Safety
/// `samples` points to `n` readable values.
#[no_mangle]
pub unsafe extern "C" fn sbx_vara_rx_push(samples: *const i16, n: u32) {
    if samples.is_null() {
        return;
    }
    let x = unsafe { core::slice::from_raw_parts(samples, n as usize) };
    if let Some(rx) = rxmode_if::vara() {
        rx.push(x);
    }
}

/// Decode kept frames, or advance the seed search, by up to `budget`
/// units (a unit is one table state, 256 whitening states, or one
/// decode). Call from a low-priority task. 1 if there is more to do, 0 if
/// not, -1 if VARA does not hold the work area.
#[no_mangle]
pub extern "C" fn sbx_vara_rx_work(budget: u32) -> c_int {
    match rxmode_if::vara() {
        Some(rx) => rx.work(budget) as c_int,
        None => -1,
    }
}

/// The audio has stopped: end a burst under way and keep it for
/// `sbx_vara_rx_work`.
#[no_mangle]
pub extern "C" fn sbx_vara_rx_flush() {
    if let Some(rx) = rxmode_if::vara() {
        rx.flush();
    }
}

/// The next event, oldest first: 1 written to `out`, 0 none, -1 VARA does
/// not hold the work area or `out` is null.
///
/// # Safety
/// `out` is null or valid for one write.
#[no_mangle]
pub unsafe extern "C" fn sbx_vara_rx_next_event(out: *mut VaraEvent) -> c_int {
    let (Some(o), Some(rx)) = (unsafe { out.as_mut() }, rxmode_if::vara()) else {
        return -1;
    };
    let Some(e) = rx.next_event() else { return 0 };
    *o = VaraEvent {
        kind: 0,
        level: 0,
        guess: 0,
        tones: 0,
        pilots: 0,
        flags: 0,
        len: 0,
        payload_at: 0,
        payload_len: 0,
        _pad: [0],
        offset_dhz: 0,
        at_ms: 0,
        dur_ms: 0,
        table_seed: 0,
        white_seed: 0,
        bytes: [0; 40],
        call: [0; 12],
        text: [0; 48],
    };
    match e {
        Event::Burst(b) => {
            o.kind = SBX_VARA_EV_BURST;
            o.guess = match b.guess {
                Guess::Level1 => SBX_VARA_GUESS_LEVEL1,
                Guess::Level2or3 => SBX_VARA_GUESS_LEVEL2OR3,
                Guess::Callsign => SBX_VARA_GUESS_CALLSIGN,
                Guess::Control => SBX_VARA_GUESS_CONTROL,
                Guess::Unknown => SBX_VARA_GUESS_UNKNOWN,
            };
            o.tones = b.tones;
            o.offset_dhz = b.offset_dhz;
            o.at_ms = ms(b.at);
            o.dur_ms = ms(b.samples as u64);
        }
        Event::Frame(d) => {
            o.kind = SBX_VARA_EV_FRAME;
            o.level = d.level;
            o.pilots = d.pilots;
            o.offset_dhz = d.offset_dhz;
            o.at_ms = ms(d.at);
            let f = d.frame.as_slice();
            let n = f.len().min(o.bytes.len());
            o.bytes[..n].copy_from_slice(&f[..n]);
            o.len = n as u8;
            o.flags = if d.checksum_ok {
                SBX_VARA_F_CHECKSUM_OK
            } else {
                0
            };
            if d.level == vara::format::CALLSIGN_ROW as u8 {
                if let Some((c, _)) = callsign_frame(f) {
                    o.flags |= SBX_VARA_F_CALLSIGN;
                    copy_text(&mut o.call, c.as_bytes());
                }
            } else if let Some(p) = data(f) {
                o.flags |= if p.full { SBX_VARA_F_FULL } else { 0 }
                    | if p.compressed {
                        SBX_VARA_F_COMPRESSED
                    } else {
                        0
                    };
                if let Some(h) = p.header {
                    o.flags |= SBX_VARA_F_HEADER;
                    copy_text(&mut o.call, h.caller.as_bytes());
                }
                // The payload starts the frame.
                o.payload_at = 0;
                o.payload_len = p.payload.len().min(n) as u8;
                copy_text(&mut o.text, p.payload);
            }
        }
        Event::Seeds(t, w) => {
            o.kind = SBX_VARA_EV_SEEDS;
            o.table_seed = t;
            o.white_seed = w;
        }
        Event::SearchFailed => o.kind = SBX_VARA_EV_SEARCH_FAILED,
    }
    1
}

/// `src` into `dst` as NUL-terminated printable text ('.' for the rest).
fn copy_text(dst: &mut [u8], src: &[u8]) {
    let n = src.len().min(dst.len().saturating_sub(1));
    for (d, &s) in dst.iter_mut().zip(&src[..n]) {
        *d = if (0x20..0x7F).contains(&s) { s } else { b'.' };
    }
    if let Some(z) = dst.get_mut(n) {
        *z = 0;
    }
}

/// The monitor's state for the screen: 0, or -1 if VARA does not hold the
/// work area or `out` is null.
///
/// # Safety
/// `out` is null or valid for one write.
#[no_mangle]
pub unsafe extern "C" fn sbx_vara_rx_status(out: *mut VaraStatus) -> c_int {
    let (Some(o), Some(rx)) = (unsafe { out.as_mut() }, rxmode_if::vara()) else {
        return -1;
    };
    let (phase, level, progress, best) = rx.search_state();
    let s = rx.stats();
    *o = VaraStatus {
        have_seeds: rx.seeds().is_some() as u8,
        phase: match phase {
            Phase::Idle => 0,
            Phase::Scan => 1,
            Phase::Settle => 2,
            Phase::White => 3,
            Phase::Resolve => 4,
            Phase::Done => 5,
        },
        level,
        best_pilots: best,
        progress,
        _pad: 0,
        bursts: s.bursts,
        kept: s.kept,
        frames: s.frames,
        dropped: s.dropped,
        undecoded: s.undecoded,
        events_lost: s.events_lost,
        seconds: (rx.baseband_samples() / 750).min(u32::MAX as u64) as u32,
    };
    0
}

/// Write the learned seeds into `buf` (`cap` bytes; they take
/// `SBX_VARA_SEEDS_BYTES`) to keep on the SD card. The bytes written, 0 if
/// the seeds are not known yet, -1 if `buf` is null or short or VARA does
/// not hold the work area.
///
/// # Safety
/// `buf` is null or valid for `cap` writes.
#[no_mangle]
pub unsafe extern "C" fn sbx_vara_rx_seeds_save(buf: *mut u8, cap: u32) -> c_int {
    let Some(rx) = rxmode_if::vara() else {
        return -1;
    };
    if buf.is_null() || (cap as usize) < SEEDS_BYTES {
        return -1;
    }
    let Some((t, w)) = rx.seeds() else { return 0 };
    let out = unsafe { core::slice::from_raw_parts_mut(buf, cap as usize) };
    save_seeds(t, w, out) as c_int
}

/// Use seeds saved by `sbx_vara_rx_seeds_save` (`len` bytes at `buf`):
/// frames are then decoded without a search. 0, or -1 if the bytes are
/// short, damaged or from another format generation (learn again), or VARA
/// does not hold the work area; nothing changes then.
///
/// # Safety
/// `buf` is null or valid for `len` reads.
#[no_mangle]
pub unsafe extern "C" fn sbx_vara_rx_seeds_load(buf: *const u8, len: u32) -> c_int {
    let Some(rx) = rxmode_if::vara() else {
        return -1;
    };
    if buf.is_null() {
        return -1;
    }
    let b = unsafe { core::slice::from_raw_parts(buf, len as usize) };
    match load_seeds(b) {
        Some((t, w)) if rx.set_seeds(t, w) => 0,
        _ => -1,
    }
}

/// Forget the seeds and learn them again from what is heard next (say
/// after a VARA update changed them).
#[no_mangle]
pub extern "C" fn sbx_vara_rx_forget_seeds() {
    if let Some(rx) = rxmode_if::vara() {
        rx.forget_seeds();
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    /// A level-1 frame of `text` as 12 kHz audio after a second of
    /// silence, built here from the crate's own tables and code with known
    /// seeds (as crates/vara/tests/common does).
    fn level1(text: &[u8], table: u32, white: u32) -> Vec<i16> {
        use vara::format::{END_MARK, GRAY, ROWS_500};
        use vara::tables::{generate, whitening, FskLevel, Seen};
        let mut seen = Seen::new();
        let mut lv = FskLevel::new();
        assert!(generate(&ROWS_500, 1, table, &mut seen, &mut lv));
        let len = lv.frame_bytes();
        // Text, the end mark, zeros, control 0 (not full), checksum.
        let mut frame = text.to_vec();
        frame.push(END_MARK);
        frame.resize(len - 2, 0);
        let c = vara::crc::crc16(&frame);
        frame.extend_from_slice(&c.to_be_bytes());
        let (n, k) = (lv.n as usize, lv.k as usize);
        let mut w = vec![0u8; k];
        whitening(white, &mut w);
        let info: Vec<u8> = (0..k)
            .map(|i| ((frame[i / 8] >> (7 - i % 8)) & 1) ^ w[i])
            .collect();
        let mut coded = vec![0u8; n];
        assert!(
            vara::turbo::encode(&info, &lv.turbo[..k], lv.period as usize, &mut coded).is_some()
        );
        let onair: Vec<u8> = (0..n).map(|i| coded[lv.channel[i] as usize]).collect();
        let bps = lv.bps as usize;
        let mut bins = vec![(lv.first as usize + lv.last as usize) / 2];
        let mut d = 0;
        for s in 0..lv.used_symbols() {
            if let Some(p) = lv.pilot_at.iter().position(|&p| p as usize == s) {
                bins.push(lv.tone(s, lv.pilot_value[p] as usize));
                continue;
            }
            let v = (0..bps).fold(0usize, |v, b| {
                (v << 1) | onair.get(d * bps + b).copied().unwrap_or(0) as usize
            });
            bins.push(lv.tone(s, GRAY[v] as usize));
            d += 1;
        }
        let mut audio = vec![0i16; 12_000];
        let mut phase = 0.0f64;
        for &b in &bins {
            let f = b as f64 * 3000.0 / lv.sps as f64;
            for _ in 0..lv.sps as usize * 4 {
                audio.push((8000.0 * phase.sin()) as i16);
                phase += 2.0 * std::f64::consts::PI * f / 12_000.0;
            }
        }
        audio.extend(std::iter::repeat_n(0, 12_000));
        audio
    }

    #[test]
    fn the_structs_are_laid_out_as_the_header_says() {
        assert_eq!(core::mem::size_of::<VaraEvent>(), 128);
        assert_eq!(core::mem::offset_of!(VaraEvent, at_ms), 12);
        assert_eq!(core::mem::offset_of!(VaraEvent, bytes), 28);
        assert_eq!(core::mem::offset_of!(VaraEvent, text), 80);
        assert_eq!(core::mem::size_of::<VaraStatus>(), 36);
        assert_eq!(core::mem::offset_of!(VaraStatus, seconds), 32);
        assert_eq!(SBX_VARA_SEEDS_BYTES, 18);
    }

    #[test]
    fn frames_come_out_as_integers_and_seeds_go_to_a_buffer_and_back() {
        let _g = rxmode_if::TEST_LOCK
            .lock()
            .unwrap_or_else(|e| e.into_inner());
        let table = vara::rng::Rnd::seeded(4321).state;
        let white = vara::rng::Rnd::seeded(777).state;
        let audio = level1(b"CQ W1BAW", table, white);
        std::thread::Builder::new()
            .stack_size(16 << 20)
            .spawn(move || {
                for m in 1..=4 {
                    rxmode_if::sbx_rxmode_release(m);
                }
                // Without the work area: nothing.
                assert_eq!(sbx_vara_rx_start(), -1);
                assert_eq!(sbx_vara_rx_work(10), -1);
                let mut ev = core::mem::MaybeUninit::<VaraEvent>::zeroed();
                assert_eq!(unsafe { sbx_vara_rx_next_event(ev.as_mut_ptr()) }, -1);

                assert_eq!(rxmode_if::sbx_rxmode_claim(rxmode_if::SBX_RXMODE_VARA), 0);
                assert_eq!(sbx_vara_rx_start(), 0);
                let mut buf = [0u8; 32];
                // No seeds yet.
                assert_eq!(unsafe { sbx_vara_rx_seeds_save(buf.as_mut_ptr(), 32) }, 0);
                // Seeds from "the SD card".
                assert_eq!(vara::store::save_seeds(table, white, &mut buf), SEEDS_BYTES);
                let mut bad = buf;
                bad[9] ^= 4;
                assert_eq!(unsafe { sbx_vara_rx_seeds_load(bad.as_ptr(), 32) }, -1);
                assert_eq!(unsafe { sbx_vara_rx_seeds_load(buf.as_ptr(), 10) }, -1);
                assert_eq!(unsafe { sbx_vara_rx_seeds_load(buf.as_ptr(), 32) }, 0);

                for c in audio.chunks(500) {
                    unsafe { sbx_vara_rx_push(c.as_ptr(), c.len() as u32) };
                    sbx_vara_rx_work(16);
                }
                sbx_vara_rx_flush();
                while sbx_vara_rx_work(4096) == 1 {}
                let mut kinds = Vec::new();
                let mut frame = None;
                while unsafe { sbx_vara_rx_next_event(ev.as_mut_ptr()) } == 1 {
                    let e = unsafe { ev.assume_init_read() };
                    kinds.push(e.kind);
                    if e.kind == SBX_VARA_EV_FRAME {
                        frame = Some(e);
                    } else if e.kind == SBX_VARA_EV_BURST {
                        assert_eq!(e.guess, SBX_VARA_GUESS_LEVEL1);
                        assert!((5000..5600).contains(&e.dur_ms), "{}", e.dur_ms);
                    }
                }
                assert_eq!(kinds, [SBX_VARA_EV_BURST, SBX_VARA_EV_FRAME]);
                let f = frame.unwrap();
                assert_eq!(f.level, 1);
                assert_eq!(f.flags & SBX_VARA_F_CHECKSUM_OK, SBX_VARA_F_CHECKSUM_OK);
                assert_eq!(f.flags & SBX_VARA_F_FULL, 0);
                assert_eq!(f.payload_len, 8);
                assert_eq!(&f.text[..9], b"CQ W1BAW\0");
                assert_eq!(&f.bytes[..8], b"CQ W1BAW");
                assert!((900..1100).contains(&f.at_ms), "{}", f.at_ms);

                let mut st = core::mem::MaybeUninit::<VaraStatus>::zeroed();
                assert_eq!(unsafe { sbx_vara_rx_status(st.as_mut_ptr()) }, 0);
                let st = unsafe { st.assume_init() };
                assert_eq!((st.have_seeds, st.frames, st.bursts), (1, 1, 1));
                // The seeds go back out as they came in.
                let mut out = [0u8; 32];
                assert_eq!(
                    unsafe { sbx_vara_rx_seeds_save(out.as_mut_ptr(), 32) },
                    SEEDS_BYTES as c_int
                );
                assert_eq!(out[..SEEDS_BYTES], buf[..SEEDS_BYTES]);
                assert_eq!(unsafe { sbx_vara_rx_seeds_save(out.as_mut_ptr(), 4) }, -1);
                sbx_vara_rx_forget_seeds();
                assert_eq!(unsafe { sbx_vara_rx_seeds_save(out.as_mut_ptr(), 32) }, 0);
                assert_eq!(rxmode_if::sbx_rxmode_release(rxmode_if::SBX_RXMODE_VARA), 0);
            })
            .unwrap()
            .join()
            .unwrap();
    }
}
