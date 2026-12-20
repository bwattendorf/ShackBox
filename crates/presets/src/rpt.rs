//! Presets from the repeater directory: the `N` nearest repeaters
//! (`repeaters::Nearest`, fed from the user's own list and the GPS
//! position) as "local repeater" presets.

use crate::{List, Mode, Page, Preset, Settings};
use repeaters::{Found, Nearest};

/// The radio mode for a directory mode; `None` for one the radio cannot
/// use (the directory's "other").
pub fn mode_for(m: repeaters::Mode) -> Option<Mode> {
    Some(match m {
        repeaters::Mode::Fm | repeaters::Mode::Nfm => Mode::Fm,
        repeaters::Mode::Dv => Mode::Dv,
        repeaters::Mode::Dmr => Mode::Dmr,
        repeaters::Mode::Ysf => Mode::Ysf,
        repeaters::Mode::P25 => Mode::P25,
        // Amateur NXDN repeaters run the 4800 bit/s narrow form.
        repeaters::Mode::Nxdn => Mode::Nxdn48,
        repeaters::Mode::M17 => Mode::M17,
        repeaters::Mode::Other => return None,
    })
}

/// A preset for one repeater: named `CALL 146.940`, tuned to its output
/// with its duplex offset and tone (DCS when its code is a valid octal
/// one), opening the main screen (FM) or the digital voice screen.
/// `None` when the repeater cannot become a preset (unknown mode, no
/// call, or a frequency, offset or tone the preset format refuses).
pub fn from_found(f: &Found) -> Option<Preset> {
    let r = &f.rpt;
    let mode = mode_for(r.mode)?;
    let call_len = r.call.iter().position(|c| *c == 0).unwrap_or(r.call.len());
    let call = r.call.get(..call_len)?;
    if call.is_empty() {
        return None;
    }
    // "CALL 146.940": the call (at most 10) a space and the MHz.
    let mut name = [0u8; crate::NAME_LEN];
    let mut n = 0;
    let mut push = |b: u8| {
        if let Some(d) = name.get_mut(n) {
            *d = if b == b';' { b'-' } else { b };
            n += 1;
        }
    };
    call.iter().for_each(|c| push(*c));
    push(b' ');
    let mhz = r.out_khz / 1000;
    let khz = r.out_khz % 1000;
    let mut digits = [0u8; 10];
    let mut i = digits.len();
    let mut u = mhz;
    loop {
        i -= 1;
        *digits.get_mut(i)? = b'0' + (u % 10) as u8;
        u /= 10;
        if u == 0 || i == 0 {
            break;
        }
    }
    digits.get(i..)?.iter().for_each(|c| push(*c));
    push(b'.');
    push(b'0' + (khz / 100) as u8);
    push(b'0' + (khz / 10 % 10) as u8);
    push(b'0' + (khz % 10) as u8);
    let page = if mode == Mode::Fm {
        Page::Main
    } else {
        Page::Dv
    };
    let mut p = Preset::new(name.get(..n)?, r.out_khz.checked_mul(1000)?, mode, 1, page)?;
    let duplex = if r.offset_khz == 0 {
        None
    } else {
        Some(r.offset_khz.checked_mul(1000)?)
    };
    if duplex.is_some_and(|d| d.unsigned_abs() > 20_000_000) {
        return None;
    }
    let tone = (r.tone_dhz != 0).then_some(r.tone_dhz);
    if tone.is_some_and(|t| !(600..=2600).contains(&t)) {
        return None;
    }
    let octal = |v: u16| v > 0 && v <= 777 && [v / 100, v / 10 % 10, v % 10].iter().all(|d| *d < 8);
    let dcs = (r.dcs != 0 && octal(r.dcs)).then_some(r.dcs);
    p.settings = Settings {
        duplex_hz: duplex,
        tone_dhz: tone,
        dcs,
        ..Settings::default()
    };
    Some(p)
}

/// Add up to `max` of the nearest repeaters, closest first, as presets.
/// Repeaters that cannot be a preset, or whose name is already in the
/// list, are skipped. How many were added.
pub fn add_nearest<const N: usize, const M: usize>(
    near: &Nearest<N>,
    list: &mut List<M>,
    max: usize,
) -> usize {
    let mut added = 0;
    for f in near.found() {
        if added >= max {
            break;
        }
        if let Some(p) = from_found(f) {
            if list.add(p).is_ok() {
                added += 1;
            }
        }
    }
    added
}
