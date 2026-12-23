//! The CTCSS and DCS encoders in the FM frequency-path form.
//!
//! On FM the sub-audible CTCSS tone or DCS code is a small frequency
//! deviation added under the voice. Open705's SHARC FM-modulates a
//! frequency given at 24 kHz as Q15 of 4000 Hz ([`LINK_RATE`],
//! [`Q15_PER_HZ`]) — the same carrier the WSPR, FT4, Olivia, SSTV and
//! WEFAX transmitters already use — three samples to each 8 kHz mic
//! sample ([`SAMPLES_PER_MIC`]).
//!
//! These factories build the same phase-continuous generators as
//! [`crate::encode`], but at [`LINK_RATE`] and with the peak amplitude
//! set so the generator's output IS the frequency command: a peak
//! amplitude of `dev_hz * Q15_PER_HZ` makes a tone of `dev_hz` peak
//! deviation. So [`crate::encode::CtcssTx::fill`] and
//! [`crate::encode::DcsTx::fill`] produce 24 kHz Q15-of-4000-Hz frequency
//! samples instead of audio, with the same phase continuity, reverse
//! burst and turn-off code.
//!
//! The deviation is given in tenths of a hertz, so the firmware can set
//! the sub-audible level for the channel's width ([`DEFAULT_DEV_DHZ`] is
//! a wideband default; use less on a narrow channel). Nothing here keys a
//! radio: a caller still goes through the firmware's transmit check
//! (switch, power cap, SWR trip, watchdog).

use crate::dcs::Code;
use crate::encode::{CtcssTx, DcsTx};

/// Open705's FM frequency sample rate.
pub const LINK_RATE: u32 = 24_000;

/// Frequency samples per 8 kHz mic sample (`LINK_RATE / 8000`).
pub const SAMPLES_PER_MIC: u32 = 3;

/// Frequency units (Q15 of 4000 Hz) a hertz: a sample of value `v` is a
/// deviation of `v / Q15_PER_HZ` hertz.
pub const Q15_PER_HZ: f32 = 32768.0 / 4000.0;

/// Default peak sub-audible deviation, tenths of a hertz (750 Hz): about
/// 15 % of a ±5 kHz wideband system's peak. A narrow channel wants less;
/// the firmware sets it per channel width.
pub const DEFAULT_DEV_DHZ: u16 = 7500;

/// Largest deviation offered, tenths of a hertz (1500 Hz): a sub-audible
/// ceiling, well below the full ±4000 Hz the frequency scale could hold.
pub const MAX_DEV_DHZ: u16 = 15_000;

/// Peak frequency sample (Q15 of 4000 Hz) for a peak deviation of
/// `dev_dhz` tenths of a hertz; `None` if `dev_dhz` is 0 or above
/// [`MAX_DEV_DHZ`]. At `MAX_DEV_DHZ` the result is 12288, well inside an
/// `i16`.
pub fn dev_amp(dev_dhz: u16) -> Option<i16> {
    if dev_dhz == 0 || dev_dhz > MAX_DEV_DHZ {
        return None;
    }
    // dev_dhz <= 15000, so hz <= 1500 and a <= 12288.0: the saturating
    // cast never clips and never panics.
    let a = (f32::from(dev_dhz) / 10.0) * Q15_PER_HZ;
    Some(a as i16)
}

/// A CTCSS tone for the FM frequency path: tone `dhz` (one of the 50, in
/// tenths of a hertz) at `dev_dhz` tenths of a hertz peak deviation, as
/// 24 kHz Q15-of-4000-Hz samples. `None` if the tone or deviation is
/// refused. Phase continuous from a zero start; `reverse` gives the
/// closing reverse burst.
pub fn ctcss_fm(dhz: u16, dev_dhz: u16) -> Option<CtcssTx> {
    CtcssTx::new(LINK_RATE, dhz, dev_amp(dev_dhz)?)
}

/// A CTCSS tone for the FM frequency path at [`DEFAULT_DEV_DHZ`].
pub fn ctcss_fm_default(dhz: u16) -> Option<CtcssTx> {
    ctcss_fm(dhz, DEFAULT_DEV_DHZ)
}

/// A DCS code stream for the FM frequency path: `code` (any 9-bit code)
/// at `dev_dhz` tenths of a hertz peak deviation, as 24 kHz
/// Q15-of-4000-Hz samples. `None` if the deviation is refused. `turn_off`
/// gives the closing turn-off code.
pub fn dcs_fm(code: Code, dev_dhz: u16) -> Option<DcsTx> {
    DcsTx::new(LINK_RATE, code, dev_amp(dev_dhz)?)
}

/// A DCS code stream for the FM frequency path at [`DEFAULT_DEV_DHZ`].
pub fn dcs_fm_default(code: Code) -> Option<DcsTx> {
    dcs_fm(code, DEFAULT_DEV_DHZ)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn rate_is_three_per_eight_khz() {
        assert_eq!(LINK_RATE, SAMPLES_PER_MIC * 8000);
    }

    #[test]
    fn dev_amp_maps_hz_to_q15_and_refuses_edges() {
        assert_eq!(dev_amp(0), None);
        assert_eq!(dev_amp(MAX_DEV_DHZ + 1), None);
        // 750 Hz -> 750 * 32768/4000 = 6144.
        assert_eq!(dev_amp(7500), Some(6144));
        // The ceiling fits an i16.
        assert_eq!(dev_amp(MAX_DEV_DHZ), Some(12288));
    }

    #[test]
    fn factories_refuse_bad_params() {
        assert!(ctcss_fm(1500, DEFAULT_DEV_DHZ).is_none()); // not a tone
        assert!(ctcss_fm(1000, 0).is_none()); // no deviation
        assert!(dcs_fm(
            Code {
                code: 0o023,
                inverted: false
            },
            MAX_DEV_DHZ + 1
        )
        .is_none());
        assert!(ctcss_fm(1000, DEFAULT_DEV_DHZ).is_some());
        assert!(dcs_fm(
            Code {
                code: 0o023,
                inverted: false
            },
            DEFAULT_DEV_DHZ
        )
        .is_some());
    }
}
