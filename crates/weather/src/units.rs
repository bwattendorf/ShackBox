//! Display units. Values are kept in one set of fixed-point units inside
//! (tenths of a degree Celsius, tenths of km/h, tenths of hPa, metres) and
//! converted only for the screen, by the operator's choice in SET. The US
//! default is °F, mph, inHg and miles. Integer arithmetic, rounded to the
//! nearest (halves away from zero).

/// `n / d` rounded to the nearest, halves away from zero (`d` > 0).
pub(crate) fn div_round(n: i64, d: i64) -> i64 {
    if d <= 0 {
        return 0;
    }
    if n >= 0 {
        (n + d / 2) / d
    } else {
        -((-n + d / 2) / d)
    }
}

fn to_i32(v: i64) -> i32 {
    i32::try_from(v).unwrap_or(if v < 0 { i32::MIN } else { i32::MAX })
}

#[derive(Clone, Copy, Debug, PartialEq, Eq, Default)]
pub enum Temp {
    #[default]
    F,
    C,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq, Default)]
pub enum Speed {
    #[default]
    Mph,
    Kmh,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq, Default)]
pub enum Press {
    #[default]
    InHg,
    HPa,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq, Default)]
pub enum Dist {
    #[default]
    Miles,
    Km,
}

/// The operator's choice (kept per radio in one settings byte).
#[derive(Clone, Copy, Debug, PartialEq, Eq, Default)]
pub struct Units {
    pub temp: Temp,
    pub speed: Speed,
    pub press: Press,
    pub dist: Dist,
}

impl Units {
    /// The US default: °F, mph, inHg, miles.
    pub const US: Units = Units {
        temp: Temp::F,
        speed: Speed::Mph,
        press: Press::InHg,
        dist: Dist::Miles,
    };
    /// Metric: °C, km/h, hPa, km.
    pub const METRIC: Units = Units {
        temp: Temp::C,
        speed: Speed::Kmh,
        press: Press::HPa,
        dist: Dist::Km,
    };

    /// The settings byte: bit 0 °C, bit 1 km/h, bit 2 hPa, bit 3 km; 0 is
    /// the US default (so a settings file from before this byte existed,
    /// read as 0, gives the US default). Other bits are ignored.
    pub fn from_byte(b: u8) -> Units {
        Units {
            temp: if b & 1 != 0 { Temp::C } else { Temp::F },
            speed: if b & 2 != 0 { Speed::Kmh } else { Speed::Mph },
            press: if b & 4 != 0 { Press::HPa } else { Press::InHg },
            dist: if b & 8 != 0 { Dist::Km } else { Dist::Miles },
        }
    }

    pub fn to_byte(self) -> u8 {
        u8::from(self.temp == Temp::C)
            | u8::from(self.speed == Speed::Kmh) << 1
            | u8::from(self.press == Press::HPa) << 2
            | u8::from(self.dist == Dist::Km) << 3
    }

    /// A temperature (tenths of °C) in tenths of the chosen unit.
    pub fn temp_x10(self, c10: i16) -> i32 {
        match self.temp {
            Temp::C => i32::from(c10),
            Temp::F => to_i32(div_round(i64::from(c10) * 9, 5) + 320),
        }
    }

    pub fn temp_label(self) -> &'static str {
        match self.temp {
            Temp::C => "C",
            Temp::F => "F",
        }
    }

    /// A speed (tenths of km/h) in tenths of the chosen unit.
    pub fn speed_x10(self, kmh10: u16) -> i32 {
        match self.speed {
            Speed::Kmh => i32::from(kmh10),
            // 1 mile = 1.609344 km exactly.
            Speed::Mph => to_i32(div_round(i64::from(kmh10) * 1_000_000, 1_609_344)),
        }
    }

    pub fn speed_label(self) -> &'static str {
        match self.speed {
            Speed::Kmh => "km/h",
            Speed::Mph => "mph",
        }
    }

    /// A pressure (tenths of hPa) as (value, decimals): inHg in hundredths,
    /// hPa in tenths.
    pub fn press(self, hpa10: u16) -> (i32, u8) {
        match self.press {
            Press::HPa => (i32::from(hpa10), 1),
            // 1 inHg = 33.8639 hPa (at 0 °C).
            Press::InHg => (to_i32(div_round(i64::from(hpa10) * 100_000, 338_639)), 2),
        }
    }

    pub fn press_label(self) -> &'static str {
        match self.press {
            Press::HPa => "hPa",
            Press::InHg => "inHg",
        }
    }

    /// A distance (metres) in tenths of the chosen unit.
    pub fn dist_x10(self, m: u32) -> i32 {
        match self.dist {
            Dist::Km => to_i32(div_round(i64::from(m), 100)),
            Dist::Miles => to_i32(div_round(i64::from(m) * 10_000, 1_609_344)),
        }
    }

    pub fn dist_label(self) -> &'static str {
        match self.dist {
            Dist::Km => "km",
            Dist::Miles => "mi",
        }
    }
}

/// Tenths of °F to tenths of °C.
pub fn f10_to_c10(f10: i64) -> i64 {
    div_round((f10 - 320) * 5, 9)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn known_temperatures() {
        let us = Units::US;
        assert_eq!(us.temp_x10(0), 320);
        assert_eq!(us.temp_x10(1000), 2120);
        assert_eq!(us.temp_x10(-400), -400);
        assert_eq!(us.temp_x10(370), 986);
        assert_eq!(us.temp_x10(-178), 0); // -17.8 C is 0.0 F (to the tenth)
        assert_eq!(Units::METRIC.temp_x10(-123), -123);
        assert_eq!(f10_to_c10(320), 0);
        assert_eq!(f10_to_c10(2120), 1000);
        assert_eq!(f10_to_c10(-400), -400);
        assert_eq!(f10_to_c10(340), 11); // 34 F is 1.1 C
                                         // F -> C -> F returns the same tenth across the usual range.
        for f10 in (-600..=1300).step_by(10) {
            let c10 = i16::try_from(f10_to_c10(f10)).unwrap();
            assert!((i64::from(us.temp_x10(c10)) - f10).abs() <= 1, "{f10}");
        }
    }

    #[test]
    fn known_speeds_pressures_distances() {
        let us = Units::US;
        assert_eq!(us.speed_x10(1000), 621); // 100 km/h = 62.1 mph
        assert_eq!(us.speed_x10(1609), 1000); // 160.9 km/h = 100 mph
        assert_eq!(Units::METRIC.speed_x10(55), 55);
        assert_eq!(us.press(10_133), (2992, 2)); // 1013.3 hPa = 29.92 inHg
        assert_eq!(us.press(33_864), (10_000, 2)); // 3386.4 hPa = 100.00 inHg
        assert_eq!(Units::METRIC.press(10_133), (10_133, 1));
        assert_eq!(us.dist_x10(1_609), 10); // 1 mile
        assert_eq!(us.dist_x10(16_093), 100);
        assert_eq!(Units::METRIC.dist_x10(16_093), 161);
        assert_eq!(us.dist_x10(1_000_000), 6_214); // 1000 km = 621.4 mi
        assert!(us.dist_x10(u32::MAX) > 0);
    }

    #[test]
    fn rounding_is_symmetric() {
        assert_eq!(div_round(5, 10), 1);
        assert_eq!(div_round(-5, 10), -1);
        assert_eq!(div_round(4, 10), 0);
        assert_eq!(div_round(-4, 10), 0);
        assert_eq!(div_round(1, 0), 0);
    }

    #[test]
    fn settings_byte_round_trips_and_defaults_to_us() {
        assert_eq!(Units::from_byte(0), Units::US);
        assert_eq!(Units::default(), Units::US);
        assert_eq!(Units::from_byte(0x0f), Units::METRIC);
        for b in 0..16u8 {
            assert_eq!(Units::from_byte(b).to_byte(), b);
            assert_eq!(Units::from_byte(b | 0xf0), Units::from_byte(b));
        }
        assert_eq!(Units::US.temp_label(), "F");
        assert_eq!(Units::METRIC.speed_label(), "km/h");
        assert_eq!(Units::US.press_label(), "inHg");
        assert_eq!(Units::US.dist_label(), "mi");
    }
}
