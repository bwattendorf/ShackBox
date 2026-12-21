//! How strongly the page draws a station or hotspot caller by its age, so
//! the radio and the page agree: full strength for [`FULL`] seconds, then
//! fading in a straight line to a quarter at [`GONE`], then not sent at all.

/// Seconds at full strength.
pub const FULL: u32 = 900;
/// From this age on, a station is left out of the feeds.
pub const GONE: u32 = 3600;
/// The strength just before [`GONE`], percent.
pub const FLOOR: u32 = 25;

/// Strength in percent (100 down to just above [`FLOOR`]), or `None` when
/// the station is [`GONE`] and must not be sent.
pub fn percent(age: u32) -> Option<u8> {
    if age >= GONE {
        return None;
    }
    if age <= FULL {
        return Some(100);
    }
    // 100 at FULL, FLOOR at GONE; rounded up so it never reaches the floor
    // before GONE. Fits in u32: (GONE - FULL) * 75 is small.
    let span = GONE - FULL;
    let drop = (age - FULL) * (100 - FLOOR) / span;
    u8::try_from(100 - drop).ok()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn full_then_fading_then_gone() {
        assert_eq!(percent(0), Some(100));
        assert_eq!(percent(FULL), Some(100));
        assert_eq!(percent(GONE - 1), Some(26));
        assert_eq!(percent(GONE), None);
        assert_eq!(percent(u32::MAX), None);
        let mut last = 101;
        for age in 0..GONE {
            let p = u32::from(percent(age).unwrap());
            assert!(p <= last && p > FLOOR, "age {age}: {p}");
            last = p;
        }
        // Halfway through the fade is about halfway between 100 and 25.
        assert_eq!(percent(FULL + (GONE - FULL) / 2), Some(63));
    }
}
