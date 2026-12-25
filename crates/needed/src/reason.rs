//! Why a contact does not count for an award: one stable reason code with
//! English text. The numbers never change (they cross the C interface and
//! may be stored); the firmware supplies the Japanese text for each number.

/// The reason a contact does not count toward an award.
///
/// The discriminants are stable: the firmware keys its English and Japanese
/// strings off the number. `None` (0) means the contact counts.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
#[repr(u16)]
pub enum Reason {
    /// The contact counts (not a "does not count" reason).
    None = 0,
    /// Made through a land repeater (ADIF `PROP_MODE` RPT).
    ViaRepeater = 1,
    /// Made through a hotspot, reflector, EchoLink, IRLP or other internet
    /// link (INTERNET, ECH, IRL).
    ViaLink = 2,
    /// Digital voice counts as Phone, not as a Digital contact.
    DigitalVoiceIsPhone = 3,
    /// On 60 m, which counts for no ARRL award.
    SixtyMeters = 4,
    /// A satellite contact; it counts only for the Satellite award.
    SatelliteOnlyForSatAward = 5,
    /// On HF; this award (VUCC, FFMA) starts at 6 m.
    Hf = 6,
    /// On a band this award does not count.
    BandNotInAward = 7,
    /// Before the first day the award counts.
    BeforeFirstDay = 8,
    /// After the last day the award counts.
    AfterLastDay = 9,
    /// Confirmed, but not in a way this award accepts.
    ConfirmNotAccepted = 10,
    /// Our operating position is outside the award's location circle.
    OutsideLocationCircle = 11,
    /// A ship (maritime mobile) or aircraft (aeronautical mobile) station,
    /// which this award does not count.
    ShipOrAircraft = 12,
    /// A cross-band contact, which this award does not count.
    CrossBand = 13,
    /// A cross-mode contact (we and they used different modes).
    CrossMode = 14,
    /// The state (US administrative subdivision) is not known.
    StateNotKnown = 15,
    /// Not this award's unit (no entity, not a US state, a deleted entity
    /// for a current-only award, no reference, and the like).
    NotThisUnit = 16,
    /// The contact's mode is not the mode this award variant counts (added
    /// beyond the order's sixteen: a plain mode-variant mismatch, e.g. a CW
    /// contact against the Phone award; English and Japanese as usual).
    ModeNotInAward = 17,
    /// The contact is not usable at all (bad call, date or time).
    BadContact = 18,
}

impl Reason {
    /// The stable number.
    pub fn code(self) -> u16 {
        self as u16
    }

    /// Short English text (the firmware supplies the Japanese by number).
    pub fn text(self) -> &'static str {
        match self {
            Reason::None => "counts",
            Reason::ViaRepeater => "via repeater",
            Reason::ViaLink => "via hotspot, reflector or internet link",
            Reason::DigitalVoiceIsPhone => "digital voice counts as Phone, not Digital",
            Reason::SixtyMeters => "60 m counts for no award",
            Reason::SatelliteOnlyForSatAward => "satellite counts only for the satellite award",
            Reason::Hf => "on HF; this award starts at 6 m",
            Reason::BandNotInAward => "band not in this award",
            Reason::BeforeFirstDay => "before the award's first day",
            Reason::AfterLastDay => "after the award's last day",
            Reason::ConfirmNotAccepted => "confirmation not accepted",
            Reason::OutsideLocationCircle => "outside the location circle",
            Reason::ShipOrAircraft => "a ship or aircraft station",
            Reason::CrossBand => "a cross-band contact",
            Reason::CrossMode => "a cross-mode contact",
            Reason::StateNotKnown => "state not known",
            Reason::NotThisUnit => "not this award's unit",
            Reason::ModeNotInAward => "mode not in this award",
            Reason::BadContact => "not a usable contact",
        }
    }
}
