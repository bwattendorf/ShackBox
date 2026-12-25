//! The PC side of CI-V for a stock IC-7110: what a ShackBox program next to
//! the radio may ask it, and how to read the answers.
//!
//! Only behind the `ic7110` feature: `tools/shackbox-beside` turns it on, no
//! radio build does. Not tried on a
//! radio: the tests use frames made up from Icom's IC-7110 CI-V reference
//! guide (docs/PROVENANCE.md).
//!
//! **A list of what is allowed, not of what is forbidden.** The IC-705's
//! refusals ([`crate::guard`]) do not carry over: command numbers mean other
//! things here. [`check`] passes only the reads written down below, and by
//! default nothing else. Three things can be switched on in a [`Policy`]:
//! tuning, visiting the Sub band, and the scope. There is no switch for
//! transmit, settings, memories, power or service commands, so no caller
//! can ask for them. The IC-705's refusals are applied on top all the same.

pub mod bands;
pub mod meter;
pub mod scope;
pub mod visit;

use crate::bcd;
use crate::command::Mode;
use crate::frame::{Frame, BROADCAST, NG, OK};
use crate::guard;
use crate::CONTROLLER_ADDR;

/// The IC-7110's default CI-V address.
pub const ADDR: u8 = 0xBA;

/// What may be changed on the radio. All off by default: reading only.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Policy {
    /// Set the selected band's frequency and mode.
    pub tune: bool,
    /// Select the Sub band and go back ([`visit::Visit`] does it safely).
    /// It moves the focus on the radio's own screen.
    pub sub_visit: bool,
    /// Turn the scope and its output on or off, and pick its band.
    pub scope: bool,
}

/// Why a frame is not sent.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum No {
    /// Not on the list. No policy allows it.
    NotListed,
    /// Allowed with [`Policy::tune`].
    Tune,
    /// Allowed with [`Policy::sub_visit`].
    SubVisit,
    /// Allowed with [`Policy::scope`].
    Scope,
    /// Refused by the rules shared with the IC-705.
    Guard,
    /// Not a frame CI-V can carry.
    Malformed,
}

/// Commands that are a read with nothing after them.
const READ_BARE: &[u8] = &[0x02, 0x03, 0x04, 0x0C, 0x0F, 0x10, 0x11];

/// Commands that are a read with exactly one sub command byte after them.
/// The same with data after it writes, so the length is checked too.
const READ_SUB: &[(u8, &[u8])] = &[
    (0x07, &[0xD2]),
    (
        0x14,
        &[
            0x01, 0x02, 0x03, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F,
            0x12, 0x15, 0x16, 0x17, 0x19,
        ],
    ),
    (
        0x15,
        &[0x01, 0x02, 0x05, 0x07, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16],
    ),
    // 5C (GPS TX mode) is described as "sets" only: left out
    (
        0x16,
        &[
            0x02, 0x12, 0x22, 0x32, 0x40, 0x41, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x4B,
            0x4C, 0x4F, 0x50, 0x56, 0x57, 0x58, 0x59, 0x5B, 0x5D, 0x66,
        ],
    ),
    (0x19, &[0x00]),
    (0x1A, &[0x03, 0x04, 0x06]),
    (0x1B, &[0x00, 0x01, 0x02, 0x07]),
    (0x1C, &[0x00, 0x01, 0x02, 0x03]),
    (0x1E, &[0x00, 0x02]),
    (0x21, &[0x00, 0x01, 0x02]),
    (0x25, &[0x00, 0x01]),
    (0x26, &[0x00, 0x01]),
    (0x27, &[0x10, 0x11, 0x12]),
];

/// The `1A 05` settings a program may read: the ones that say whether the
/// radio is set up safely beside a computer. Every other one stays private.
pub const SETTINGS: &[(u16, &str)] = &[
    (43, "time-out timer"),
    (111, "USB audio: AF or IF"),
    (113, "USB audio follows the squelch"),
    (128, "modulation input in data mode"),
    (130, "a USB control line can key the radio"),
    (131, "a USB control line can key CW"),
    (132, "a USB control line can key RTTY"),
    (139, "CI-V echo, RF unit's USB"),
    (140, "CI-V echo, controller's USB"),
    (189, "automatic firmware update"),
];

fn setting_listed(hi: u8, lo: u8) -> bool {
    bcd::bcd2_to_u16(&[hi, lo]).is_some_and(|n| SETTINGS.iter().any(|s| s.0 == n))
}

fn mode_byte(m: u8) -> bool {
    Mode::from_code(m).is_some()
}

fn filter_byte(f: u8) -> bool {
    (1..=3).contains(&f)
}

/// A frequency the radio can receive.
fn hz_bytes(b: &[u8]) -> bool {
    bcd::bcd_to_freq(b).is_some_and(bands::receives)
}

/// May this be sent? `payload` is everything after the command byte.
pub fn check(cmd: u8, payload: &[u8], policy: Policy) -> Result<(), No> {
    if Frame::new(ADDR, CONTROLLER_ADDR, cmd, payload).is_none() || cmd == OK || cmd == NG {
        return Err(No::Malformed);
    }
    if guard::forbidden(cmd, payload).is_some() {
        return Err(No::Guard);
    }
    let when = |on: bool, no: No| if on { Ok(()) } else { Err(no) };
    match (cmd, payload) {
        (c, []) if READ_BARE.contains(&c) => Ok(()),
        (c, [s])
            if READ_SUB
                .iter()
                .any(|(cc, subs)| *cc == c && subs.contains(s)) =>
        {
            Ok(())
        }
        (0x1A, [0x05, hi, lo]) if setting_listed(*hi, *lo) => Ok(()),
        // a numbered transmit band edge, 1..
        (0x1E, [0x01, n]) if bcd::bcd1(*n).is_some_and(|n| n > 0) => Ok(()),

        (0x05, hz) if hz_bytes(hz) => when(policy.tune, No::Tune),
        (0x06, [m]) if mode_byte(*m) => when(policy.tune, No::Tune),
        (0x06, [m, f]) if mode_byte(*m) && filter_byte(*f) => when(policy.tune, No::Tune),
        (0x07, [0xD0 | 0xD1]) => when(policy.sub_visit, No::SubVisit),
        (0x27, [0x10..=0x12, 0x00 | 0x01]) => when(policy.scope, No::Scope),
        _ => Err(No::NotListed),
    }
}

/// The one way to make a frame for the radio: refused ones do not exist.
pub fn frame(cmd: u8, payload: &[u8], policy: Policy) -> Result<Frame, No> {
    check(cmd, payload, policy)?;
    Frame::new(ADDR, CONTROLLER_ADDR, cmd, payload).ok_or(No::Malformed)
}

/// Tune the selected band (`05`).
pub fn set_hz(hz: u64, policy: Policy) -> Result<Frame, No> {
    let b = bcd::freq_to_bcd(hz).ok_or(No::Malformed)?;
    frame(0x05, &b, policy)
}

/// Main or Sub.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Band {
    Main,
    Sub,
}

impl Band {
    fn from_byte(b: u8) -> Option<Band> {
        match b {
            0 => Some(Band::Main),
            1 => Some(Band::Sub),
            _ => None,
        }
    }
}

/// An answer, or something the radio said by itself.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Reply {
    Ok,
    Ng,
    /// The **selected** band's frequency; which band that is, the radio does
    /// not say. `pushed`: sent by itself (`00`), not an answer.
    Hz {
        hz: u64,
        pushed: bool,
    },
    /// The selected band's mode and filter.
    Mode {
        mode: Mode,
        filter: Option<u8>,
        pushed: bool,
    },
    /// Main band only: frequency of the selected (0) or unselected (1) VFO.
    VfoHz {
        unselected: bool,
        hz: u64,
    },
    Selected(Band),
    Dualwatch(bool),
    /// Noise or S-meter squelch open.
    SquelchOpen(bool),
    /// `15 xx` with a level: 02 S-meter, 11 power, 12 SWR, 13 ALC, 14 COMP,
    /// 15 volts, 16 amps. [`meter`] turns them into units.
    Meter {
        which: u8,
        raw: u16,
    },
    Transmitting(bool),
    TxHz(u64),
    /// The radio's default address: BA is an IC-7110.
    Id(u8),
    /// A well-formed frame from the radio that this list does not read.
    Other,
}

fn on_off(b: u8) -> Option<bool> {
    match b {
        0 => Some(false),
        1 => Some(true),
        _ => None,
    }
}

/// Read a frame from the bus. `None`: not from this radio, not for us (our
/// own echo comes back too), or its data makes no sense.
pub fn read(f: &Frame) -> Option<Reply> {
    let ours = f.to == CONTROLLER_ADDR;
    if f.from != ADDR || !(ours || f.to == BROADCAST) {
        return None;
    }
    let level = |b: &[u8]| bcd::bcd2_to_u16(b).filter(|v| *v <= 255);
    match (f.cmd, f.payload()) {
        (OK, []) if ours => Some(Reply::Ok),
        (NG, []) if ours => Some(Reply::Ng),
        (OK | NG, _) => None,
        (c @ (0x00 | 0x03), b) => Some(Reply::Hz {
            hz: bcd::bcd_to_freq(b)?,
            pushed: c == 0x00,
        }),
        (c @ (0x01 | 0x04), [m, rest @ ..]) => {
            let filter = match rest {
                [] => None,
                [f] if filter_byte(*f) => Some(*f),
                _ => return None,
            };
            Some(Reply::Mode {
                mode: Mode::from_code(*m)?,
                filter,
                pushed: c == 0x01,
            })
        }
        (0x07, [0xD2, b]) => Some(Reply::Selected(Band::from_byte(*b)?)),
        (0x15, [0x01, b]) => Some(Reply::SquelchOpen(on_off(*b)?)),
        (0x15, [s @ (0x02 | 0x11..=0x16), b @ ..]) => Some(Reply::Meter {
            which: *s,
            raw: level(b)?,
        }),
        (0x16, [0x59, b]) => Some(Reply::Dualwatch(on_off(*b)?)),
        (0x19, [0x00, id]) => Some(Reply::Id(*id)),
        (0x1C, [0x00, b]) | (0x24, [0x01, b]) => Some(Reply::Transmitting(on_off(*b)?)),
        (0x1C, [0x03, b @ ..]) => Some(Reply::TxHz(bcd::bcd_to_freq(b)?)),
        (0x25, [v, b @ ..]) => Some(Reply::VfoHz {
            unselected: on_off(*v)?,
            hz: bcd::bcd_to_freq(b)?,
        }),
        _ => Some(Reply::Other),
    }
}
