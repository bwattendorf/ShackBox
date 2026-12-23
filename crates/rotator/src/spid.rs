//! SPID ROT2PROG rotator protocol (Alfa Radio MD-01/MD-02 and compatible).
//!
//! A command is a 13-byte frame `0x57 <10 payload> <K> 0x20`; the
//! controller answers a status or set with a 12-byte position frame.
//! Source, read for the frame format only (and rebuilt here in our own
//! code): the "Rot2Prog protocol version 2.0" document and the Onsala
//! Space Observatory ROT2PROG notes,
//! <https://salsa.oso.chalmers.se/Rot2Prog_protocol_version_2.0.pdf> and
//! <https://salsa.oso.chalmers.se/technical/rot2prog> (both read
//! 2026-12-22). Two frame resolutions are documented and both are built
//! here:
//!
//! - [`Res::Std`]: four digits per axis plus a resolution byte per axis
//!   (`ph`/`pv`, pulses per degree; the document's worked example uses 10,
//!   giving 0.1-degree steps). Commands `0x2F` set, `0x1F` status.
//! - [`Res::Hi`]: five digits per axis, a fixed 0.01-degree step and no
//!   resolution byte; the position reply starts with `0x58` instead of
//!   `0x57`. Commands `0x5F` set, `0x6F` status.
//!
//! In both, the value sent for an angle is `(degrees + 360) * scale`, so a
//! four- or five-digit field never goes negative. The **command** digits
//! are ASCII (`0x30`..`0x39`); the controller's **reply** digits are the
//! raw values `0`..`9` (the v2.0 document prints them as ASCII, but the
//! Onsala notes state the hardware returns raw digits — this parser reads
//! them raw). `STOP` (`0x0F`) is the same frame for either resolution.
//!
//! Nothing here has been tried against a real controller.

use crate::AzEl;

const START: u8 = 0x57;
const RESP_START_STD: u8 = 0x57;
const RESP_START_HI: u8 = 0x58;
const END: u8 = 0x20;

const K_STOP: u8 = 0x0F;
const K_STATUS_STD: u8 = 0x1F;
const K_SET_STD: u8 = 0x2F;
const K_SET_HI: u8 = 0x5F;
const K_STATUS_HI: u8 = 0x6F;

/// The degree offset the protocol adds so the field is never negative.
const OFFSET_DEG: i64 = 360;

/// Protocol frame resolution.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Res {
    /// Four-digit fields with a per-axis resolution byte (pulses per
    /// degree). [`Res::STD`] uses 10 (0.1-degree steps), the value in the
    /// Rot2Prog v2.0 document.
    Std { ph: u8, pv: u8 },
    /// Five-digit fields, fixed 0.01-degree steps, reply starts `0x58`.
    Hi,
}

impl Res {
    /// The standard 0.1-degree resolution (`ph = pv = 10`).
    pub const STD: Res = Res::Std { ph: 10, pv: 10 };
}

/// Clamp to the az/el a rotator can take, so the scaled value fits its
/// digit field: azimuth 0..=450 degrees, elevation 0..=180 degrees.
fn clamp(t: AzEl) -> AzEl {
    AzEl {
        az_cdeg: t.az_cdeg.clamp(0, 45000),
        el_cdeg: t.el_cdeg.clamp(0, 18000),
    }
}

/// Scaled field value `(deg + 360) * scale` from centidegrees, rounded to
/// the nearest step, for a `scale` of pulses per degree.
fn scaled(cdeg: i32, scale: u8) -> i64 {
    let scale = scale as i64;
    let cdeg = cdeg as i64;
    // (cdeg/100 + 360) * scale = (cdeg*scale)/100 + 360*scale, rounded.
    (cdeg * scale + 50) / 100 + OFFSET_DEG * scale
}

/// Write `n` ASCII decimal digits of `value` into `dst` (which must hold at
/// least `n`). `None` if `value` does not fit `n` digits or `dst` is short.
fn ascii_digits(dst: &mut [u8], value: i64, n: usize) -> Option<()> {
    if value < 0 {
        return None;
    }
    let slot = dst.get_mut(..n)?;
    let mut v = value;
    for i in (0..n).rev() {
        if let Some(b) = slot.get_mut(i) {
            *b = b'0' + (v % 10) as u8;
        }
        v /= 10;
    }
    // Anything left over means `value` had more than `n` digits.
    if v != 0 {
        None
    } else {
        Some(())
    }
}

/// Copy `frame` to the front of `out`; length, or `None` if `out` is short.
fn put(out: &mut [u8], frame: &[u8]) -> Option<usize> {
    let dst = out.get_mut(..frame.len())?;
    dst.copy_from_slice(frame);
    Some(frame.len())
}

/// A 13-byte control frame (STOP or STATUS): start, ten zero payload
/// bytes, the command byte, end.
fn control(k: u8) -> [u8; 13] {
    let mut f = [0u8; 13];
    f[0] = START;
    f[11] = k;
    f[12] = END;
    f
}

/// `STOP` (`0x0F`) — stop all motion. Returns the length or `None` if `out`
/// is too small (needs 13 bytes).
pub fn stop(out: &mut [u8]) -> Option<usize> {
    put(out, &control(K_STOP))
}

/// `STATUS` — ask for the current position. The command byte follows the
/// resolution (`0x1F` for [`Res::Std`], `0x6F` for [`Res::Hi`]).
pub fn status(res: Res, out: &mut [u8]) -> Option<usize> {
    let k = match res {
        Res::Std { .. } => K_STATUS_STD,
        Res::Hi => K_STATUS_HI,
    };
    put(out, &control(k))
}

/// `SET` — turn to `t`. Returns the length (13) or `None` if `out` is too
/// small or the target does not fit the field for `res` (a bad `ph`/`pv`).
pub fn set(t: AzEl, res: Res, out: &mut [u8]) -> Option<usize> {
    let t = clamp(t);
    let mut f = [0u8; 13];
    f[0] = START;
    f[12] = END;
    match res {
        Res::Std { ph, pv } => {
            if ph == 0 || pv == 0 {
                return None;
            }
            ascii_digits(&mut f[1..5], scaled(t.az_cdeg, ph), 4)?;
            f[5] = ph;
            ascii_digits(&mut f[6..10], scaled(t.el_cdeg, pv), 4)?;
            f[10] = pv;
            f[11] = K_SET_STD;
        }
        Res::Hi => {
            ascii_digits(&mut f[1..6], scaled(t.az_cdeg, 100), 5)?;
            ascii_digits(&mut f[6..11], scaled(t.el_cdeg, 100), 5)?;
            f[11] = K_SET_HI;
        }
    }
    put(out, &f)
}

/// One raw digit (`0`..`9`), or `None` if the byte is out of range.
fn digit(b: u8) -> Option<i64> {
    (b <= 9).then_some(b as i64)
}

/// Read `n` consecutive raw digit bytes from `b[at..]` into one integer.
fn raw_number(b: &[u8], at: usize, n: usize) -> Option<i64> {
    let slot = b.get(at..at + n)?;
    let mut v: i64 = 0;
    for &byte in slot {
        v = v * 10 + digit(byte)?;
    }
    Some(v)
}

/// Degrees in centidegrees from a scaled reply value and its scale.
fn unscale(value: i64, scale: i64) -> i32 {
    // value = (deg + 360) * scale; deg_cdeg = value*100/scale - 36000,
    // rounded to the nearest centidegree.
    let cdeg = (value * 100 + scale / 2) / scale - OFFSET_DEG * 100;
    cdeg as i32
}

/// Parse a ROT2PROG position reply (12 bytes). The resolution is told from
/// the start byte: `0x57` is [`Res::Std`] (four digits plus a resolution
/// byte per axis), `0x58` is [`Res::Hi`] (five digits per axis). `None` on
/// a wrong length, start or end byte, a zero resolution byte, or a digit
/// byte outside `0`..`9`.
pub fn parse(frame: &[u8]) -> Option<AzEl> {
    if frame.len() != 12 || frame.get(11) != Some(&END) {
        return None;
    }
    match frame.first().copied()? {
        RESP_START_STD => {
            // 0x57 A1 A2 A3 A4 PH E1 E2 E3 E4 PV 0x20
            let ph = *frame.get(5)?;
            let pv = *frame.get(10)?;
            if ph == 0 || pv == 0 {
                return None;
            }
            let az = raw_number(frame, 1, 4)?;
            let el = raw_number(frame, 6, 4)?;
            Some(AzEl {
                az_cdeg: unscale(az, ph as i64),
                el_cdeg: unscale(el, pv as i64),
            })
        }
        RESP_START_HI => {
            // 0x58 A1..A5 E1..E5 0x20
            let az = raw_number(frame, 1, 5)?;
            let el = raw_number(frame, 6, 5)?;
            Some(AzEl {
                az_cdeg: unscale(az, 100),
                el_cdeg: unscale(el, 100),
            })
        }
        _ => None,
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn stop_frame() {
        let mut b = [0u8; 13];
        let n = stop(&mut b).unwrap();
        assert_eq!(n, 13);
        assert_eq!(&b[..], &[0x57, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x0F, 0x20]);
    }

    #[test]
    fn status_frames() {
        let mut b = [0u8; 13];
        status(Res::STD, &mut b).unwrap();
        assert_eq!(b[11], 0x1F);
        assert_eq!(&b[..6], &[0x57, 0, 0, 0, 0, 0]);
        assert_eq!(b[12], 0x20);
        status(Res::Hi, &mut b).unwrap();
        assert_eq!(b[11], 0x6F);
    }

    // The v2.0 document's own worked example: set motor 1 to 5.5 deg and
    // motor 2 to 10 deg at resolution 10.
    #[test]
    fn set_std_matches_document_example() {
        let mut b = [0u8; 13];
        set(
            AzEl {
                az_cdeg: 550,
                el_cdeg: 1000,
            },
            Res::STD,
            &mut b,
        )
        .unwrap();
        assert_eq!(
            &b[..],
            &[0x57, b'3', b'6', b'5', b'5', 0x0A, b'3', b'7', b'0', b'0', 0x0A, 0x2F, 0x20]
        );
    }

    // The Onsala worked example: set azimuth 5.54 deg, elevation 0 deg,
    // high-resolution (0.01 deg) frame.
    #[test]
    fn set_hi_matches_document_example() {
        let mut b = [0u8; 13];
        set(
            AzEl {
                az_cdeg: 554,
                el_cdeg: 0,
            },
            Res::Hi,
            &mut b,
        )
        .unwrap();
        assert_eq!(
            &b[..],
            &[0x57, b'3', b'6', b'5', b'5', b'4', b'3', b'6', b'0', b'0', b'0', 0x5F, 0x20]
        );
    }

    // The Onsala worked example reply, with raw (not ASCII) digit bytes.
    #[test]
    fn parse_hi_matches_document_example() {
        let frame = [0x58u8, 3, 6, 5, 5, 4, 3, 6, 0, 0, 0, 0x20];
        let p = parse(&frame).unwrap();
        assert_eq!(
            p,
            AzEl {
                az_cdeg: 554,
                el_cdeg: 0
            }
        );
    }

    #[test]
    fn parse_std_raw_digits() {
        // 36.0 deg az, 10.0 deg el at resolution 10: values 3960 and 3700.
        let frame = [RESP_START_STD, 3, 9, 6, 0, 10, 3, 7, 0, 0, 10, END];
        let p = parse(&frame).unwrap();
        assert_eq!(
            p,
            AzEl {
                az_cdeg: 3600,
                el_cdeg: 1000
            }
        );
    }

    #[test]
    fn parse_std_resolution_one() {
        // ph = pv = 1: value = deg + 360. 123 deg -> 483, 45 deg -> 405.
        let frame = [RESP_START_STD, 0, 4, 8, 3, 1, 0, 4, 0, 5, 1, END];
        let p = parse(&frame).unwrap();
        assert_eq!(
            p,
            AzEl {
                az_cdeg: 12300,
                el_cdeg: 4500
            }
        );
    }

    #[test]
    fn set_and_parse_round_trip_std() {
        for &az in &[0, 550, 9000, 18000, 35900, 45000] {
            for &el in &[0, 100, 4500, 9000, 18000] {
                let mut cmd = [0u8; 13];
                set(
                    AzEl {
                        az_cdeg: az,
                        el_cdeg: el,
                    },
                    Res::STD,
                    &mut cmd,
                )
                .unwrap();
                // Build the matching reply (same digits, raw, start 0x57).
                let mut rep = [0u8; 12];
                rep[0] = RESP_START_STD;
                for i in 0..4 {
                    rep[1 + i] = cmd[1 + i] - b'0';
                    rep[6 + i] = cmd[6 + i] - b'0';
                }
                rep[5] = 10;
                rep[10] = 10;
                rep[11] = END;
                let p = parse(&rep).unwrap();
                assert_eq!(p.az_cdeg, az, "az {az}");
                assert_eq!(p.el_cdeg, el, "el {el}");
            }
        }
    }

    #[test]
    fn set_and_parse_round_trip_hi() {
        for &az in &[0, 554, 9012, 18000, 44999, 45000] {
            for &el in &[0, 1, 4500, 18000] {
                let mut cmd = [0u8; 13];
                set(
                    AzEl {
                        az_cdeg: az,
                        el_cdeg: el,
                    },
                    Res::Hi,
                    &mut cmd,
                )
                .unwrap();
                let mut rep = [0u8; 12];
                rep[0] = RESP_START_HI;
                for i in 0..5 {
                    rep[1 + i] = cmd[1 + i] - b'0';
                    rep[6 + i] = cmd[6 + i] - b'0';
                }
                rep[11] = END;
                let p = parse(&rep).unwrap();
                assert_eq!(p.az_cdeg, az, "az {az}");
                assert_eq!(p.el_cdeg, el, "el {el}");
            }
        }
    }

    #[test]
    fn set_clamps_to_rotator_range() {
        let mut b = [0u8; 13];
        // Over-range az/el clamp to 450/180; no failure.
        set(
            AzEl {
                az_cdeg: 99999,
                el_cdeg: 99999,
            },
            Res::Hi,
            &mut b,
        )
        .unwrap();
        let p = parse_cmd_as_reply_hi(&b);
        assert_eq!(
            p,
            AzEl {
                az_cdeg: 45000,
                el_cdeg: 18000
            }
        );
        // Negatives clamp to zero.
        set(
            AzEl {
                az_cdeg: -500,
                el_cdeg: -1,
            },
            Res::Hi,
            &mut b,
        )
        .unwrap();
        let p = parse_cmd_as_reply_hi(&b);
        assert_eq!(
            p,
            AzEl {
                az_cdeg: 0,
                el_cdeg: 0
            }
        );
    }

    // Helper: read a Hi SET command's digits back as a position.
    fn parse_cmd_as_reply_hi(cmd: &[u8; 13]) -> AzEl {
        let mut rep = [0u8; 12];
        rep[0] = RESP_START_HI;
        for i in 0..5 {
            rep[1 + i] = cmd[1 + i] - b'0';
            rep[6 + i] = cmd[6 + i] - b'0';
        }
        rep[11] = END;
        parse(&rep).unwrap()
    }

    #[test]
    fn set_rejects_zero_resolution() {
        let mut b = [0u8; 13];
        assert_eq!(
            set(
                AzEl {
                    az_cdeg: 0,
                    el_cdeg: 0
                },
                Res::Std { ph: 0, pv: 10 },
                &mut b
            ),
            None
        );
        assert_eq!(
            set(
                AzEl {
                    az_cdeg: 0,
                    el_cdeg: 0
                },
                Res::Std { ph: 10, pv: 0 },
                &mut b
            ),
            None
        );
    }

    #[test]
    fn parse_rejects_bad_frames() {
        // Wrong length.
        assert_eq!(parse(&[0x57, 0, 0, 0x20]), None);
        // Wrong end byte.
        assert_eq!(parse(&[0x58, 3, 6, 0, 0, 0, 3, 6, 0, 0, 0, 0x00]), None);
        // Wrong start byte.
        assert_eq!(parse(&[0x59, 3, 6, 0, 0, 0, 3, 6, 0, 0, 0, 0x20]), None);
        // Digit byte out of 0..9.
        assert_eq!(parse(&[0x58, 10, 6, 0, 0, 0, 3, 6, 0, 0, 0, 0x20]), None);
        // Zero resolution byte in a Std reply.
        assert_eq!(parse(&[0x57, 0, 4, 8, 3, 0, 0, 4, 0, 5, 1, 0x20]), None);
    }

    #[test]
    fn buffer_too_small() {
        let mut b = [0u8; 12];
        assert_eq!(stop(&mut b), None);
        assert_eq!(
            set(
                AzEl {
                    az_cdeg: 0,
                    el_cdeg: 0
                },
                Res::Hi,
                &mut b
            ),
            None
        );
    }
}
