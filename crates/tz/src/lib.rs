//! Local time from a GPS position, for ShackBox's automatic UTC offset.
//!
//! - [`file`]: the baked time-zone table (`TZ.BIN`, made by
//!   `tools/tzbake` from Natural Earth's public-domain maps; format in
//!   docs/TZ_FORMAT.md): a position gives a [`Zone`], its standard offset
//!   and daylight-saving rule. The table is read through a [`file::Source`]
//!   (the SD card), a few hundred bytes a lookup.
//! - [`rules`]: the daylight-saving rules built in (United States and
//!   Canada, European Union and neighbours, south-east Australia, New
//!   Zealand) and the offset at a given UTC time.
//!
//! Places whose daylight-saving rules are not built in report their
//! standard offset with `known = false`, so the screen can say so. The
//! table is coarse (0.1 degree rows, 0.05 degree columns, about 10 km):
//! near a zone line the answer can be the neighbour's, and the operator's
//! manual offset should stay available. `no_std`, no allocation, no
//! floating point.
#![cfg_attr(not(test), no_std)]

pub mod file;
pub mod rules;

/// Daylight-saving rule of a place.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Rule {
    /// No daylight-saving time.
    None,
    /// United States and Canada: second Sunday of March 02:00 local to
    /// first Sunday of November 02:00 local.
    Us,
    /// European Union and neighbours: last Sunday of March to last Sunday
    /// of October, both at 01:00 UTC.
    Eu,
    /// South-east Australia: first Sunday of October 02:00 to first Sunday
    /// of April 03:00 local.
    Au,
    /// New Zealand: last Sunday of September 02:00 to first Sunday of
    /// April 03:00 local.
    Nz,
    /// The place keeps daylight-saving time by a rule not built in.
    Unknown,
}

impl Rule {
    /// From the table's rule byte.
    pub fn from_code(c: u8) -> Option<Rule> {
        Some(match c {
            0 => Rule::None,
            1 => Rule::Us,
            2 => Rule::Eu,
            3 => Rule::Au,
            4 => Rule::Nz,
            255 => Rule::Unknown,
            _ => return None,
        })
    }

    /// The table's rule byte.
    pub fn code(self) -> u8 {
        match self {
            Rule::None => 0,
            Rule::Us => 1,
            Rule::Eu => 2,
            Rule::Au => 3,
            Rule::Nz => 4,
            Rule::Unknown => 255,
        }
    }
}

/// A place's time zone.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Zone {
    /// Standard (winter) offset from UTC, minutes, east positive.
    pub std_min: i16,
    pub rule: Rule,
}
