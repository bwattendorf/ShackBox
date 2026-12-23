//! Yaesu GS-232A / GS-232B computer-control command set.
//!
//! Commands are short ASCII strings ended with a carriage return, the same
//! for the A and the B controller; only the position *reply* differs
//! between them, and [`parse`] reads both. Sources, read for the format
//! only (plain ASCII command descriptions, written here in our own code):
//!
//! - GS-232A manual (Yaesu), e.g. <https://www.qsl.net/on7eq/pdf/GS232A.pdf>
//!   (read 2026-12-22): `C` replies `+0aaa`, `C2` replies `+0aaa+0eee`.
//! - GS-232B manual (Yaesu), e.g.
//!   <https://manuals.plus/m/fd6d92896b6f5bde6b56dac87ff8b23d41b0b7e8635ee4b7c151a3c7f481f5ad>
//!   (read 2026-12-22): `C2` replies `AZ=aaa EL=eee`; `P36`/`P45` select
//!   the 360- or 450-degree azimuth range.
//!
//! Every builder writes ASCII bytes into the caller's buffer and returns
//! the length, or `None` if the buffer is too small. Azimuth is clamped to
//! 0..=450 degrees and elevation to 0..=180 before formatting (the tracker
//! enforces the real soft limits); the GS-232 carries whole degrees, so a
//! centidegree target is rounded to the nearest degree.

use crate::{cdeg_to_deg_round, AzEl};

/// Largest azimuth the three-digit field can hold and the protocol allows.
const AZ_MAX_DEG: i32 = 450;
/// Largest elevation.
const EL_MAX_DEG: i32 = 180;

/// Copy `bytes` to the front of `out`; length, or `None` if too small.
fn put(out: &mut [u8], bytes: &[u8]) -> Option<usize> {
    let dst = out.get_mut(..bytes.len())?;
    dst.copy_from_slice(bytes);
    Some(bytes.len())
}

/// Write three zero-padded decimal digits of `n` (0..=999) at the start of
/// `dst`, which must be at least 3 bytes. Returns `None` otherwise.
fn deg3(dst: &mut [u8], n: i32) -> Option<()> {
    let n = n.clamp(0, 999) as u32;
    let d = dst.get_mut(..3)?;
    d[0] = b'0' + ((n / 100) % 10) as u8;
    d[1] = b'0' + ((n / 10) % 10) as u8;
    d[2] = b'0' + (n % 10) as u8;
    Some(())
}

/// `S` — stop all motion.
pub fn stop(out: &mut [u8]) -> Option<usize> {
    put(out, b"S\r")
}
/// `A` — stop azimuth rotation.
pub fn stop_az(out: &mut [u8]) -> Option<usize> {
    put(out, b"A\r")
}
/// `E` — stop elevation rotation.
pub fn stop_el(out: &mut [u8]) -> Option<usize> {
    put(out, b"E\r")
}
/// `R` — rotate azimuth clockwise.
pub fn az_cw(out: &mut [u8]) -> Option<usize> {
    put(out, b"R\r")
}
/// `L` — rotate azimuth counter-clockwise.
pub fn az_ccw(out: &mut [u8]) -> Option<usize> {
    put(out, b"L\r")
}
/// `U` — raise elevation.
pub fn el_up(out: &mut [u8]) -> Option<usize> {
    put(out, b"U\r")
}
/// `D` — lower elevation.
pub fn el_down(out: &mut [u8]) -> Option<usize> {
    put(out, b"D\r")
}
/// `C` — ask for the current azimuth.
pub fn read_az(out: &mut [u8]) -> Option<usize> {
    put(out, b"C\r")
}
/// `B` — ask for the current elevation.
pub fn read_el(out: &mut [u8]) -> Option<usize> {
    put(out, b"B\r")
}
/// `C2` — ask for the current azimuth and elevation.
pub fn read_azel(out: &mut [u8]) -> Option<usize> {
    put(out, b"C2\r")
}
/// `P36` — set the 360-degree azimuth range (GS-232B).
pub fn range_360(out: &mut [u8]) -> Option<usize> {
    put(out, b"P36\r")
}
/// `P45` — set the 450-degree azimuth range (GS-232B).
pub fn range_450(out: &mut [u8]) -> Option<usize> {
    put(out, b"P45\r")
}

/// `Xn` — set the azimuth rotation speed, `n` 1 (slowest) to 4 (fastest).
/// `n` is clamped into 1..=4.
pub fn speed(n: u8, out: &mut [u8]) -> Option<usize> {
    let n = n.clamp(1, 4);
    put(out, &[b'X', b'0' + n, b'\r'])
}

/// `Maaa` — turn the azimuth to `az_cdeg` (rounded to a whole degree,
/// clamped to 0..=450).
pub fn set_az(az_cdeg: i32, out: &mut [u8]) -> Option<usize> {
    let az = cdeg_to_deg_round(az_cdeg).clamp(0, AZ_MAX_DEG);
    let o = out.get_mut(..5)?;
    o[0] = b'M';
    deg3(o.get_mut(1..4)?, az)?;
    o[4] = b'\r';
    Some(5)
}

/// `Waaa eee` — turn the azimuth to `t.az_cdeg` and the elevation to
/// `t.el_cdeg` (each rounded to a whole degree and clamped).
pub fn set_azel(t: AzEl, out: &mut [u8]) -> Option<usize> {
    let az = cdeg_to_deg_round(t.az_cdeg).clamp(0, AZ_MAX_DEG);
    let el = cdeg_to_deg_round(t.el_cdeg).clamp(0, EL_MAX_DEG);
    let o = out.get_mut(..9)?;
    o[0] = b'W';
    deg3(o.get_mut(1..4)?, az)?;
    o[4] = b' ';
    deg3(o.get_mut(5..8)?, el)?;
    o[8] = b'\r';
    Some(9)
}

/// A position read from a controller reply. Either field is `None` when the
/// reply did not carry it (a `C` reply gives azimuth only, `B` elevation
/// only, `C2` both).
#[derive(Clone, Copy, Debug, PartialEq, Eq, Default)]
pub struct Reply {
    pub az_cdeg: Option<i32>,
    pub el_cdeg: Option<i32>,
}

/// Read consecutive ASCII decimal digits of `b` starting at `i`; the value
/// (as whole degrees) and the index just past the last digit, or `None`
/// if there is no digit at `i`.
fn read_uint(b: &[u8], i: usize) -> Option<(i32, usize)> {
    let mut j = i;
    let mut v: i32 = 0;
    let mut any = false;
    while let Some(&c) = b.get(j) {
        if c.is_ascii_digit() {
            v = v.saturating_mul(10).saturating_add((c - b'0') as i32);
            any = true;
            j += 1;
        } else {
            break;
        }
    }
    any.then_some((v, j))
}

/// Find the first occurrence of the two-letter tag `tag` (e.g. `b"AZ"`)
/// followed by `=`, case-insensitively, and read the number after it.
/// Degrees as centidegrees.
fn tagged(b: &[u8], tag: [u8; 2]) -> Option<i32> {
    let mut i = 0;
    while i + 2 < b.len() {
        let c0 = b.get(i).copied()?.to_ascii_uppercase();
        let c1 = b.get(i + 1).copied()?.to_ascii_uppercase();
        let eq = b.get(i + 2).copied()?;
        if c0 == tag[0] && c1 == tag[1] && eq == b'=' {
            // Skip the '=', then any leading '+' or whitespace.
            let mut j = i + 3;
            while matches!(b.get(j), Some(b'+') | Some(b' ')) {
                j += 1;
            }
            return read_uint(b, j).map(|(v, _)| v * 100);
        }
        i += 1;
    }
    None
}

/// Parse a GS-232A or GS-232B position reply.
///
/// Handles the GS-232B `AZ=aaa` / `AZ=aaa EL=eee` / `EL=eee` forms and the
/// GS-232A `+0aaa` / `+0aaa+0eee` forms, ignoring surrounding spaces and
/// CR/LF. With only an untagged `+0nnn` number present (a bare `C` or `B`
/// reply, which carry the same shape), the value is returned as `az_cdeg`;
/// a caller that issued `B` should read it as the elevation.
pub fn parse(reply: &[u8]) -> Reply {
    let az = tagged(reply, *b"AZ");
    let el = tagged(reply, *b"EL");
    if az.is_some() || el.is_some() {
        return Reply {
            az_cdeg: az,
            el_cdeg: el,
        };
    }
    // Untagged GS-232A form: numbers each introduced by '+'.
    let mut nums = [None, None];
    let mut n = 0;
    let mut i = 0;
    while let Some(&c) = reply.get(i) {
        if c == b'+' {
            if let Some((v, j)) = read_uint(reply, i + 1) {
                if let Some(slot) = nums.get_mut(n) {
                    *slot = Some(v * 100);
                    n += 1;
                }
                i = j;
                continue;
            }
        }
        i += 1;
    }
    Reply {
        az_cdeg: nums[0],
        el_cdeg: nums[1],
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    /// Run a builder into a fresh buffer and return its bytes as a string.
    fn built(f: impl FnOnce(&mut [u8]) -> Option<usize>) -> Built {
        let mut b = [0u8; 16];
        let n = f(&mut b).expect("builder wrote");
        Built { buf: b, len: n }
    }

    /// A tiny owned-bytes holder so a test can compare without a borrow
    /// tangle (no allocation needed, this is a test).
    struct Built {
        buf: [u8; 16],
        len: usize,
    }
    impl Built {
        fn as_str(&self) -> &str {
            core::str::from_utf8(&self.buf[..self.len]).unwrap()
        }
    }

    #[test]
    fn simple_commands() {
        assert_eq!(built(stop).as_str(), "S\r");
        assert_eq!(built(stop_az).as_str(), "A\r");
        assert_eq!(built(stop_el).as_str(), "E\r");
        assert_eq!(built(az_cw).as_str(), "R\r");
        assert_eq!(built(az_ccw).as_str(), "L\r");
        assert_eq!(built(el_up).as_str(), "U\r");
        assert_eq!(built(el_down).as_str(), "D\r");
        assert_eq!(built(read_az).as_str(), "C\r");
        assert_eq!(built(read_el).as_str(), "B\r");
        assert_eq!(built(read_azel).as_str(), "C2\r");
        assert_eq!(built(range_360).as_str(), "P36\r");
        assert_eq!(built(range_450).as_str(), "P45\r");
    }

    #[test]
    fn speed_clamps() {
        assert_eq!(built(|o| speed(1, o)).as_str(), "X1\r");
        assert_eq!(built(|o| speed(4, o)).as_str(), "X4\r");
        assert_eq!(built(|o| speed(0, o)).as_str(), "X1\r");
        assert_eq!(built(|o| speed(9, o)).as_str(), "X4\r");
    }

    #[test]
    fn set_az_formats_three_digits() {
        assert_eq!(built(|o| set_az(0, o)).as_str(), "M000\r");
        assert_eq!(built(|o| set_az(18000, o)).as_str(), "M180\r");
        assert_eq!(built(|o| set_az(45000, o)).as_str(), "M450\r");
        // Rounds to nearest degree and clamps above 450.
        assert_eq!(built(|o| set_az(4499, o)).as_str(), "M045\r");
        assert_eq!(built(|o| set_az(4550, o)).as_str(), "M046\r");
        assert_eq!(built(|o| set_az(99999, o)).as_str(), "M450\r");
        assert_eq!(built(|o| set_az(-100, o)).as_str(), "M000\r");
    }

    #[test]
    fn set_azel_formats_both() {
        assert_eq!(
            built(|o| set_azel(AzEl::from_deg(123, 45), o)).as_str(),
            "W123 045\r"
        );
        assert_eq!(
            built(|o| set_azel(AzEl::from_deg(360, 90), o)).as_str(),
            "W360 090\r"
        );
        // Elevation clamped to 180.
        assert_eq!(
            built(|o| set_azel(AzEl::from_deg(5, 200), o)).as_str(),
            "W005 180\r"
        );
    }

    #[test]
    fn buffer_too_small() {
        let mut b = [0u8; 1];
        assert_eq!(stop(&mut b), None);
        assert_eq!(set_azel(AzEl::from_deg(1, 1), &mut b), None);
        let mut b2 = [0u8; 4];
        assert_eq!(set_az(10, &mut b2), None); // needs 5
    }

    #[test]
    fn parse_gs232a_azimuth_only() {
        let r = parse(b"+0180\r");
        assert_eq!(r.az_cdeg, Some(18000));
        assert_eq!(r.el_cdeg, None);
    }

    #[test]
    fn parse_gs232a_azel() {
        let r = parse(b"+0180+0045\r\n");
        assert_eq!(r.az_cdeg, Some(18000));
        assert_eq!(r.el_cdeg, Some(4500));
    }

    #[test]
    fn parse_gs232b_azel() {
        let r = parse(b"AZ=180 EL=045\r");
        assert_eq!(r.az_cdeg, Some(18000));
        assert_eq!(r.el_cdeg, Some(4500));
    }

    #[test]
    fn parse_gs232b_azimuth_only() {
        let r = parse(b"AZ=359\r");
        assert_eq!(r.az_cdeg, Some(35900));
        assert_eq!(r.el_cdeg, None);
    }

    #[test]
    fn parse_gs232b_elevation_only() {
        let r = parse(b"EL=012\r");
        assert_eq!(r.az_cdeg, None);
        assert_eq!(r.el_cdeg, Some(1200));
    }

    #[test]
    fn parse_overlap_azimuth() {
        // A 450-range controller can report past 360.
        let r = parse(b"+0400\r");
        assert_eq!(r.az_cdeg, Some(40000));
    }

    #[test]
    fn parse_rejects_junk() {
        assert_eq!(parse(b""), Reply::default());
        assert_eq!(parse(b"\r\n?"), Reply::default());
        assert_eq!(parse(b"garbage"), Reply::default());
    }

    #[test]
    fn parse_tolerates_whitespace_and_case() {
        let r = parse(b"  az=90   el=10  \r\n");
        assert_eq!(r.az_cdeg, Some(9000));
        assert_eq!(r.el_cdeg, Some(1000));
    }
}
