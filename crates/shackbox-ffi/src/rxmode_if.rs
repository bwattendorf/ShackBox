//! One work area for the big receivers (see `include/shackbox_rxmode.h`).
//!
//! FT8, FT4 and WSPR receive each need hundreds of kB (the slot's audio
//! and spectrogram, or WSPR's two minutes of spectrogram), the VARA monitor
//! about 235 kB (its stored frames and seed search), JT65 and JT9 about
//! 900 and 800 kB (a minute's spectrogram), the Olivia receiver 74 kB, and
//! only one runs at a time. The mode
//! detector (262 kB: six seconds of audio and its transforms) shares it
//! too: it guesses the mode of what is heard while
//! none of the big receivers runs, and its user lets go when one is
//! wanted. So they share one static area, as large as the largest of
//! them, not the sum: a user claims it, uses it, and releases it.
//!
//! - `sbx_rxmode_claim(mode)` makes `mode` the area's only user and gives
//!   it a new receiver. While another mode holds it, it fails (-1) and
//!   changes nothing; claiming the mode that holds it again is a no-op (0).
//! - `sbx_rxmode_release(mode)` frees it, only if `mode` holds it.
//! - Every receive function checks the holder: FT8's functions do nothing
//!   (and `finish` returns -1) unless FT8 holds the area, and so on, so two
//!   receivers never see the same memory.
//!
//! Claim, use and release from one task (Open705: the mode's own task),
//! so a release cannot come while a call into the receiver is running.
//! The holder is an atomic, so two tasks racing to claim never both win.
//!
//! A new receiver is made in place: the area is filled with zero bytes (no
//! receiver is built on the stack and copied), which is a valid receiver
//! of each kind (their fields are integers, floats, bools, an optional
//! reference, and in the VARA monitor `repr(u8)` enums whose first variant
//! is zero), and the FT8 and FT4 ones are then given their protocol. The
//! Olivia receiver has enums and options whose zero bytes are not promised
//! to be valid, so it is made field by field in place
//! (`olivia::rx::Receiver::init_in`), also without the stack.

use core::cell::UnsafeCell;
use core::ffi::c_int;
use core::mem::{ManuallyDrop, MaybeUninit};
use core::sync::atomic::{AtomicU8, Ordering};

/// No one holds the area.
pub const SBX_RXMODE_NONE: c_int = 0;
pub const SBX_RXMODE_FT8: c_int = 1;
pub const SBX_RXMODE_FT4: c_int = 2;
pub const SBX_RXMODE_WSPR: c_int = 3;
pub const SBX_RXMODE_VARA: c_int = 4;
pub const SBX_RXMODE_DETECT: c_int = 5;
pub const SBX_RXMODE_JT65: c_int = 6;
pub const SBX_RXMODE_JT9: c_int = 7;
pub const SBX_RXMODE_OLIVIA: c_int = 8;
/// The last mode.
const LAST: c_int = SBX_RXMODE_OLIVIA;
/// Returned by claim while another mode holds the area, and by release
/// for a mode that does not hold it.
pub const SBX_RXMODE_BUSY: c_int = -1;
/// Not one of the modes above.
pub const SBX_RXMODE_BAD: c_int = -2;

pub(crate) type Ft8Rx = ft8::rx::Receiver;
pub(crate) type Ft4Rx = ft8::ft4::Receiver;
pub(crate) type WsprRx = wspr::rx::Receiver;
pub(crate) type VaraRx = vara::Receiver;
pub(crate) type Det = detect::Detector;
pub(crate) type Jt65Rx = jt65::rx::Receiver;
pub(crate) type Jt9Rx = jt9::rx::Receiver;
pub(crate) type OliviaRx = olivia::rx::Receiver;

/// All of them at the same address; as large and as aligned as the largest.
#[repr(C)]
union Area {
    ft8: ManuallyDrop<Ft8Rx>,
    ft4: ManuallyDrop<Ft4Rx>,
    wspr: ManuallyDrop<WsprRx>,
    vara: ManuallyDrop<VaraRx>,
    detect: ManuallyDrop<Det>,
    jt65: ManuallyDrop<Jt65Rx>,
    jt9: ManuallyDrop<Jt9Rx>,
    olivia: ManuallyDrop<OliviaRx>,
}

struct Shared(UnsafeCell<MaybeUninit<Area>>);
// Who may touch the memory is decided by OWNER (atomic); the memory itself
// is used by the holder's task only.
unsafe impl Sync for Shared {}

/// Zero bytes: in .bss, no flash.
static AREA: Shared = Shared(UnsafeCell::new(MaybeUninit::zeroed()));
static OWNER: AtomicU8 = AtomicU8::new(SBX_RXMODE_NONE as u8);

fn area() -> *mut Area {
    AREA.0.get().cast()
}

/// The FT8 receiver, while FT8 holds the area.
pub(crate) fn ft8() -> Option<&'static mut Ft8Rx> {
    if OWNER.load(Ordering::Acquire) != SBX_RXMODE_FT8 as u8 {
        return None;
    }
    // SAFETY: FT8 holds the area, so it holds an FT8 receiver (made in
    // claim) and no other mode's functions touch it; one task uses it.
    Some(unsafe { &mut (*area()).ft8 })
}

/// The FT4 receiver, while FT4 holds the area.
pub(crate) fn ft4() -> Option<&'static mut Ft4Rx> {
    if OWNER.load(Ordering::Acquire) != SBX_RXMODE_FT4 as u8 {
        return None;
    }
    // SAFETY: as for `ft8`.
    Some(unsafe { &mut (*area()).ft4 })
}

/// The WSPR receiver, while WSPR holds the area.
pub(crate) fn wspr() -> Option<&'static mut WsprRx> {
    if OWNER.load(Ordering::Acquire) != SBX_RXMODE_WSPR as u8 {
        return None;
    }
    // SAFETY: as for `ft8`.
    Some(unsafe { &mut (*area()).wspr })
}

/// The VARA monitor, while VARA holds the area.
pub(crate) fn vara() -> Option<&'static mut VaraRx> {
    if OWNER.load(Ordering::Acquire) != SBX_RXMODE_VARA as u8 {
        return None;
    }
    // SAFETY: as for `ft8`.
    Some(unsafe { &mut (*area()).vara })
}

/// The mode detector, while it holds the area.
pub(crate) fn detector() -> Option<&'static mut Det> {
    if OWNER.load(Ordering::Acquire) != SBX_RXMODE_DETECT as u8 {
        return None;
    }
    // SAFETY: as for `ft8`.
    Some(unsafe { &mut (*area()).detect })
}

/// The JT65 receiver, while JT65 holds the area.
pub(crate) fn jt65() -> Option<&'static mut Jt65Rx> {
    if OWNER.load(Ordering::Acquire) != SBX_RXMODE_JT65 as u8 {
        return None;
    }
    // SAFETY: as for `ft8`.
    Some(unsafe { &mut (*area()).jt65 })
}

/// The JT9 receiver, while JT9 holds the area.
pub(crate) fn jt9() -> Option<&'static mut Jt9Rx> {
    if OWNER.load(Ordering::Acquire) != SBX_RXMODE_JT9 as u8 {
        return None;
    }
    // SAFETY: as for `ft8`.
    Some(unsafe { &mut (*area()).jt9 })
}

/// The Olivia receiver, while Olivia holds the area.
pub(crate) fn olivia() -> Option<&'static mut OliviaRx> {
    if OWNER.load(Ordering::Acquire) != SBX_RXMODE_OLIVIA as u8 {
        return None;
    }
    // SAFETY: as for `ft8` (claim made it with `Receiver::init_in`).
    Some(unsafe { &mut (*area()).olivia })
}

/// Make `mode` (FT8 1, FT4 2, WSPR 3, VARA 4, the mode detector 5, JT65 6, JT9 7, Olivia 8) the work
/// area's user, with a new receiver. 0; -1 another mode holds it (nothing changes); -2 not a mode.
/// Claiming the mode that already holds it returns 0 and keeps its state.
#[no_mangle]
pub extern "C" fn sbx_rxmode_claim(mode: c_int) -> c_int {
    if !(SBX_RXMODE_FT8..=LAST).contains(&mode) {
        return SBX_RXMODE_BAD;
    }
    let m = mode as u8;
    match OWNER.compare_exchange(
        SBX_RXMODE_NONE as u8,
        m,
        Ordering::AcqRel,
        Ordering::Acquire,
    ) {
        Ok(_) => {}
        Err(held) if held == m => return 0,
        Err(_) => return SBX_RXMODE_BUSY,
    }
    // SAFETY: this call just took the area, so no one else uses it; zero
    // bytes are a valid receiver of each kind (see the module comment).
    unsafe { core::ptr::write_bytes(area().cast::<u8>(), 0, core::mem::size_of::<Area>()) };
    match mode {
        SBX_RXMODE_FT8 => {
            if let Some(rx) = ft8() {
                rx.start_as(&ft8::rx::FT8);
            }
        }
        SBX_RXMODE_FT4 => {
            if let Some(rx) = ft4() {
                rx.start_as(&ft8::ft4::FT4);
            }
        }
        SBX_RXMODE_OLIVIA => {
            // SAFETY: Olivia holds the area now; its memory is at the
            // union's start, aligned for every member, and init_in writes
            // every field before giving it out.
            let slot = unsafe { &mut *area().cast::<MaybeUninit<OliviaRx>>() };
            OliviaRx::init_in(slot);
        }
        _ => {} // WSPR's, VARA's, the detector's, JT65's and JT9's zeroed receivers are their new()
    }
    0
}

/// Free the work area if `mode` holds it: 0, or -1 (another mode or no one
/// holds it; nothing changes), -2 not a mode.
#[no_mangle]
pub extern "C" fn sbx_rxmode_release(mode: c_int) -> c_int {
    if !(SBX_RXMODE_FT8..=LAST).contains(&mode) {
        return SBX_RXMODE_BAD;
    }
    match OWNER.compare_exchange(
        mode as u8,
        SBX_RXMODE_NONE as u8,
        Ordering::AcqRel,
        Ordering::Acquire,
    ) {
        Ok(_) => 0,
        Err(_) => SBX_RXMODE_BUSY,
    }
}

/// The mode holding the work area, 0 none.
#[no_mangle]
pub extern "C" fn sbx_rxmode_owner() -> c_int {
    OWNER.load(Ordering::Acquire) as c_int
}

/// The work area's size, bytes.
#[no_mangle]
pub extern "C" fn sbx_rxmode_bytes() -> u32 {
    core::mem::size_of::<Area>() as u32
}

/// For tests across modules that claim the area: one at a time.
#[cfg(test)]
pub(crate) static TEST_LOCK: std::sync::Mutex<()> = std::sync::Mutex::new(());

#[cfg(test)]
mod tests {
    use super::*;

    fn lock() -> std::sync::MutexGuard<'static, ()> {
        TEST_LOCK.lock().unwrap_or_else(|e| e.into_inner())
    }

    fn free() {
        for m in SBX_RXMODE_FT8..=LAST {
            sbx_rxmode_release(m);
        }
    }

    #[test]
    fn the_area_is_the_largest_receiver_not_the_sum() {
        let sizes = [
            core::mem::size_of::<Ft8Rx>(),
            core::mem::size_of::<Ft4Rx>(),
            core::mem::size_of::<WsprRx>(),
            core::mem::size_of::<VaraRx>(),
            core::mem::size_of::<Det>(),
            core::mem::size_of::<Jt65Rx>(),
            core::mem::size_of::<Jt9Rx>(),
            core::mem::size_of::<OliviaRx>(),
        ];
        let max = *sizes.iter().max().unwrap();
        let bytes = sbx_rxmode_bytes() as usize;
        assert!(bytes >= max && bytes < max + 64, "{bytes} for {sizes:?}");
        assert!(bytes < sizes.iter().sum::<usize>() - sizes.iter().min().unwrap());
    }

    #[test]
    fn one_holder_at_a_time() {
        let _g = lock();
        free();
        assert_eq!(sbx_rxmode_owner(), SBX_RXMODE_NONE);
        assert!(ft8().is_none() && ft4().is_none() && wspr().is_none());

        assert_eq!(sbx_rxmode_claim(SBX_RXMODE_FT8), 0);
        assert_eq!(sbx_rxmode_owner(), SBX_RXMODE_FT8);
        assert!(ft8().is_some() && ft4().is_none() && wspr().is_none());
        // Another mode is refused and nothing changes.
        assert_eq!(sbx_rxmode_claim(SBX_RXMODE_WSPR), SBX_RXMODE_BUSY);
        assert_eq!(sbx_rxmode_claim(SBX_RXMODE_FT4), SBX_RXMODE_BUSY);
        assert_eq!(sbx_rxmode_owner(), SBX_RXMODE_FT8);
        // Nor can it release what it does not hold.
        assert_eq!(sbx_rxmode_release(SBX_RXMODE_WSPR), SBX_RXMODE_BUSY);
        assert_eq!(sbx_rxmode_owner(), SBX_RXMODE_FT8);
        // The holder claiming again is fine.
        assert_eq!(sbx_rxmode_claim(SBX_RXMODE_FT8), 0);

        assert_eq!(sbx_rxmode_release(SBX_RXMODE_FT8), 0);
        assert_eq!(sbx_rxmode_owner(), SBX_RXMODE_NONE);
        assert_eq!(sbx_rxmode_release(SBX_RXMODE_FT8), SBX_RXMODE_BUSY);
        assert_eq!(sbx_rxmode_claim(SBX_RXMODE_WSPR), 0);
        assert!(wspr().is_some() && ft8().is_none());
        assert!(vara().is_none());
        assert_eq!(sbx_rxmode_claim(SBX_RXMODE_VARA), SBX_RXMODE_BUSY);
        assert_eq!(sbx_rxmode_release(SBX_RXMODE_WSPR), 0);
        assert_eq!(sbx_rxmode_claim(SBX_RXMODE_VARA), 0);
        assert!(vara().is_some() && wspr().is_none() && ft8().is_none());
        assert_eq!(sbx_rxmode_release(SBX_RXMODE_VARA), 0);
    }

    #[test]
    fn anything_but_a_mode_is_refused() {
        let _g = lock();
        free();
        for m in [-1, 0, LAST + 1, 99, c_int::MIN] {
            assert_eq!(sbx_rxmode_claim(m), SBX_RXMODE_BAD, "{m}");
            assert_eq!(sbx_rxmode_release(m), SBX_RXMODE_BAD, "{m}");
        }
        assert_eq!(sbx_rxmode_owner(), SBX_RXMODE_NONE);
    }

    #[test]
    fn of_many_threads_claiming_at_once_exactly_one_wins() {
        let _g = lock();
        free();
        let wins: usize = std::thread::scope(|s| {
            let hs: Vec<_> = (0..12)
                .map(|i| s.spawn(move || sbx_rxmode_claim(1 + i % 3) == 0))
                .collect();
            hs.into_iter().map(|h| h.join().unwrap() as usize).sum()
        });
        // Claims by the winner's own mode also return 0: count the winners
        // as the threads of the mode that holds it.
        let owner = sbx_rxmode_owner();
        assert!((SBX_RXMODE_FT8..=SBX_RXMODE_WSPR).contains(&owner));
        assert_eq!(wins, 4, "the four threads of mode {owner}");
        free();
    }

    /// A slot of FT8 audio (two signals) with a little noise.
    fn ft8_audio() -> Vec<i16> {
        let mut a = vec![0.0f64; 15 * 12_000];
        for (text, f0, at) in [
            ("CQ K1ABC FN42", 1000.0, 6000),
            ("W1AW K1ABC -12", 1700.0, 7000),
        ] {
            let sym = ft8::symbols(&ft8::message::pack(text).unwrap());
            let mut phase = 0.0f64;
            for (k, &t) in sym.iter().enumerate() {
                let w = 2.0 * std::f64::consts::PI * (f0 + 6.25 * t as f64) / 12_000.0;
                for i in 0..1920 {
                    a[at + k * 1920 + i] += 2000.0 * phase.sin();
                    phase += w;
                }
            }
        }
        let mut x = 12345u32;
        a.iter()
            .map(|v| {
                x = x.wrapping_mul(1_103_515_245).wrapping_add(12345);
                (v + ((x >> 16) % 600) as f64 - 300.0) as i16
            })
            .collect()
    }

    /// The FT8 decodes of `audio` through the C functions, as raw spots.
    fn ft8_decode(audio: &[i16]) -> Vec<[u8; 52]> {
        use crate::ft8_if::*;
        assert_eq!(sbx_ft8_start(), 0);
        unsafe { sbx_ft8_push(audio.as_ptr(), audio.len() as u32) };
        let n = sbx_ft8_finish();
        (0..n)
            .map(|i| {
                let mut sp = core::mem::MaybeUninit::<Ft8Spot>::zeroed();
                assert_eq!(unsafe { sbx_ft8_spot(i, sp.as_mut_ptr()) }, 0);
                let sp = unsafe { sp.assume_init() };
                let mut b = [0u8; 52];
                b[..41].copy_from_slice(&sp.text);
                b[41..43].copy_from_slice(&sp.snr_db.to_le_bytes());
                b[43..47].copy_from_slice(&sp.freq_dhz.to_le_bytes());
                b[47..49].copy_from_slice(&sp.dt_ds.to_le_bytes());
                b
            })
            .collect()
    }

    /// The FT4 decodes of a cycle with one signal, through the C functions.
    fn ft4_decode() -> Vec<(Vec<u8>, i32, i16)> {
        use crate::ft4_if::*;
        let sym = ft8::ft4::symbols(&ft8::message::pack("W1AW K1ABC RR73").unwrap());
        let mut a = vec![0i16; 90_000];
        let mut phase = 0.0f64;
        for (k, &t) in sym.iter().enumerate() {
            let w = 2.0 * std::f64::consts::PI * (1500.0 + ft8::ft4::TONE_HZ as f64 * t as f64)
                / 12_000.0;
            for i in 0..576 {
                a[6000 + k * 576 + i] =
                    (2000.0 * phase.sin()) as i16 + ((i * 7919 + k * 31) % 400) as i16 - 200;
                phase += w;
            }
        }
        assert_eq!(sbx_ft4_start(), 0);
        unsafe { sbx_ft4_push(a.as_ptr(), a.len() as u32) };
        (0..sbx_ft4_finish())
            .map(|i| {
                let mut sp = core::mem::MaybeUninit::<crate::ft8_if::Ft8Spot>::zeroed();
                assert_eq!(unsafe { sbx_ft4_spot(i, sp.as_mut_ptr()) }, 0);
                let sp = unsafe { sp.assume_init() };
                (sp.text.to_vec(), sp.freq_dhz, sp.dt_ds)
            })
            .collect()
    }

    #[test]
    fn a_decode_after_another_mode_used_the_area_is_the_same_as_before() {
        let _g = lock();
        std::thread::Builder::new()
            .stack_size(16 << 20)
            .spawn(|| {
                free();
                let audio = ft8_audio();
                assert_eq!(sbx_rxmode_claim(SBX_RXMODE_FT8), 0);
                let first = ft8_decode(&audio);
                assert_eq!(first.len(), 2);
                assert_eq!(sbx_rxmode_release(SBX_RXMODE_FT8), 0);

                // WSPR writes its whole receiver over the same memory.
                assert_eq!(sbx_rxmode_claim(SBX_RXMODE_WSPR), 0);
                assert_eq!(crate::wsprrx_if::sbx_wsprrx_start(), 0);
                let noise: Vec<i16> = (0..120 * 12_000)
                    .map(|i: u32| ((i.wrapping_mul(2_654_435_761) >> 20) % 2000) as i16 - 1000)
                    .collect();
                unsafe { crate::wsprrx_if::sbx_wsprrx_push(noise.as_ptr(), noise.len() as u32) };
                assert_eq!(crate::wsprrx_if::sbx_wsprrx_seconds(), 119);
                assert!(crate::wsprrx_if::sbx_wsprrx_finish() >= 0);
                // FT8 cannot use it meanwhile.
                assert_eq!(crate::ft8_if::sbx_ft8_start(), -1);
                assert_eq!(sbx_rxmode_release(SBX_RXMODE_WSPR), 0);

                // FT4 over the same memory, twice, the same both times.
                assert_eq!(sbx_rxmode_claim(SBX_RXMODE_FT4), 0);
                let four = ft4_decode();
                assert_eq!(four.len(), 1);
                assert_eq!(sbx_rxmode_release(SBX_RXMODE_FT4), 0);

                // FT8 again: a new receiver, the same decodes to the bit.
                assert_eq!(sbx_rxmode_claim(SBX_RXMODE_FT8), 0);
                assert_eq!(ft8_decode(&audio), first);
                assert_eq!(sbx_rxmode_release(SBX_RXMODE_FT8), 0);

                assert_eq!(sbx_rxmode_claim(SBX_RXMODE_FT4), 0);
                assert_eq!(ft4_decode(), four);
                assert_eq!(sbx_rxmode_release(SBX_RXMODE_FT4), 0);
            })
            .unwrap()
            .join()
            .unwrap();
    }
}
