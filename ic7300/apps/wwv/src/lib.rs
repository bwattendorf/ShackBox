//! WWV: the time code of the US standard-time stations, and how far the
//! radio's own clock is off.
//!
//! The code comes once a minute on a 100 Hz tone under the voice, so the
//! radio must be in AM. The crate `wwv` reads it; here its minute mark is
//! put against the moment the radio's clock changes to a new second.
//!
//! The radio's clock holds local time in whole seconds and says nothing of
//! its zone. The zone is taken as the nearest quarter of an hour, so the
//! error shown is right up to seven minutes either way.
#![cfg_attr(target_os = "none", no_std)]

use core::mem::MaybeUninit;
use kit::gfx::{Rect, AMBER, BLACK, GREEN, GREY, WHITE};
use kit::{card, App, Clock, Ctl, Gfx, Text, RATE};
use wwv::{Receiver, TimeCode};

/// The stations, kHz.
const BANDS: [u32; 5] = [2_500, 5_000, 10_000, 15_000, 20_000];
const FILE: &str = "SBXWWV.TXT";
const DAY: i32 = 86_400;

/// The last time read, and the sample its minute began at.
#[derive(Clone, Copy)]
struct Mark {
    tc: TimeCode,
    at: u32,
    agree: u16,
}

pub struct Wwv {
    rx: Option<Receiver>,
    mark: Option<Mark>,
    /// The next sample wanted.
    at: u32,
    /// The radio's clock: tenths of a second ahead of the station, and its
    /// zone in quarters of an hour.
    off: Option<(i32, i32)>,
    freq: u32,
    saved: bool,
    shown: [Text<41>; 5],
}

/// The radio's clock against true time, both in tenths of a second since
/// midnight: (ahead, zone in quarters of an hour). Zones a day apart, such
/// as Hawaii's and UTC+14, show the same time; `same_date` (the radio's date
/// is the UTC date) tells them apart.
fn compare(radio: i32, utc: i32, same_date: bool) -> (i32, i32) {
    const QUARTER: i32 = 9_000;
    const HOUR: i32 = 36_000;
    let mut d = (radio - utc).rem_euclid(DAY * 10);
    let west = if d < 10 * HOUR - QUARTER / 2 {
        false
    } else if d > 14 * HOUR + QUARTER / 2 {
        true
    } else {
        // East of UTC it would be a day later than west of it.
        (utc + d >= DAY * 10) == same_date
    };
    if west {
        d -= DAY * 10;
    }
    let zone = (d + QUARTER / 2).div_euclid(QUARTER);
    (d - zone * QUARTER, zone)
}

impl Wwv {
    /// How far the radio's clock is ahead, tenths of a second, and its zone
    /// in quarters of an hour, once the time was read.
    pub fn offset(&self) -> Option<(i32, i32)> {
        self.off
    }

    /// Tenths of a second since the UTC midnight of the mark's day, at
    /// sample number `at`.
    fn utc(&self, at: u32) -> Option<i32> {
        let m = self.mark?;
        let since = at.wrapping_sub(m.at) as i32;
        let start = m.tc.hour as i32 * 3600 + m.tc.minute as i32 * 60;
        Some(start * 10 + since.div_euclid(RATE as i32 / 10))
    }

    fn zone_text(t: &mut Text<41>, zone: i32) {
        let q = zone.unsigned_abs();
        t.put("UTC").byte(if zone < 0 { b'-' } else { b'+' });
        t.two(q / 4).byte(b':').two(q % 4 * 15);
    }

    fn off_text(t: &mut Text<41>, off: i32) {
        t.put("RADIO CLOCK ");
        if off.abs() < 10 {
            t.put("IS RIGHT");
        } else {
            t.tenths(off.abs());
            t.put(if off > 0 { " S FAST" } else { " S SLOW" });
        }
    }

    fn save(&mut self, c: &mut Ctl) {
        let (Some(m), Some((off, zone))) = (self.mark, self.off) else {
            return;
        };
        let mut line = Text::<80>::new();
        line.zeros(m.tc.year as u32, 4).byte(b'-');
        line.two(m.tc.month as u32).byte(b'-').two(m.tc.day as u32);
        line.byte(b' ').two(m.tc.hour as u32).byte(b':');
        line.two(m.tc.minute as u32).put(" UTC ").freq(c.freq);
        line.put(" RADIO CLOCK ");
        line.put(if off < 0 { "-" } else { "+" }).tenths(off.abs());
        line.put(" S ");
        let mut z = Text::new();
        Self::zone_text(&mut z, zone);
        line.put(z.as_str()).put("\r\n");
        let r = card::append(FILE, line.as_bytes());
        self.saved = r.is_ok();
        c.card(r);
    }
}

impl App for Wwv {
    const NAME: &'static str = "WWV";
    const HELP: &'static [&'static str] = &[
        "READS THE TIME CODE OF WWV / WWVH.",
        "1 SET THE RADIO TO AM, FILTER WIDE.",
        "2 TOUCH 10 OR 15 MHZ BY DAY,",
        "  5 OR 2.5 BY NIGHT.",
        "3 WAIT 1 TO 2 MINUTES.",
        "THE CODE IS A LOW HUM UNDER THE VOICE.",
        "THEN IT SAYS HOW FAR THE RADIO'S CLOCK",
        "IS OFF. SET THE CLOCK IN ITS OWN MENU",
        "AT THE MINUTE THAT IS COUNTED DOWN.",
        "SAVE ADDS A LINE TO SBXWWV.TXT.",
        "THE APP NEVER SETS THE CLOCK OR SENDS.",
    ];
    const BUTTONS: usize = 6;
    const STACK: u32 = 8192;

    fn init(slot: &mut MaybeUninit<Self>) -> &mut Self {
        slot.write(Wwv {
            rx: None,
            mark: None,
            at: 0,
            off: None,
            freq: 0,
            saved: false,
            shown: [Text::new(); 5],
        })
    }

    fn start(&mut self, c: &mut Ctl) {
        self.rx = Receiver::new(RATE);
        self.mark = None;
        self.off = None;
        self.saved = false;
        self.freq = c.freq;
    }

    fn stop(&mut self, _: &mut Ctl) {}

    fn audio(&mut self, _: &mut Ctl, at: u32, x: &[i16]) {
        let Some(rx) = self.rx.as_mut() else { return };
        if at != self.at {
            rx.reset(); // sound was lost, or this is the first
        }
        self.at = at;
        // 10 ms at a time: the receiver's own step.
        for p in x.chunks(RATE as usize / 100) {
            self.at = self.at.wrapping_add(p.len() as u32);
            let now = self.at;
            let mark = &mut self.mark;
            rx.push(p, |d| {
                *mark = Some(Mark {
                    tc: d.tc,
                    at: now.wrapping_sub(d.since_ref_ms * (RATE / 1000)),
                    agree: d.agree,
                });
            });
        }
    }

    fn second(&mut self, c: &mut Ctl, at: u32, t: &Clock) {
        if c.freq != self.freq {
            // Another station, or none: start again, keep the time read.
            self.freq = c.freq;
            if let Some(rx) = self.rx.as_mut() {
                rx.reset();
            }
        }
        if let Some(utc) = self.utc(at) {
            // Past the UTC midnight the date read is yesterday's: the last
            // comparison stays for the minute until the next one.
            if utc < DAY * 10 {
                let same = self.mark.is_some_and(|m| m.tc.day == t.day);
                self.off = Some(compare(t.of_day() as i32 * 10, utc, same));
            }
        }
    }

    fn press(&mut self, c: &mut Ctl, b: usize) {
        match BANDS.get(b) {
            Some(&khz) => c.tune(khz * 1000),
            None => self.save(c),
        }
    }

    fn button(&self, i: usize, w: &mut Text<12>) -> bool {
        match BANDS.get(i) {
            Some(&khz) => {
                w.num(khz as i32 / 1000);
                if khz % 1000 != 0 {
                    w.put(".5");
                }
                w.put("M");
                self.freq == khz * 1000
            }
            None => {
                w.put(if self.saved { "SAVED" } else { "SAVE" });
                self.saved
            }
        }
    }

    fn status(&self, _: &Ctl, line: &mut Text<41>) {
        let Some(rx) = self.rx.as_ref() else { return };
        if let Some(m) = self.mark {
            let minutes = self.at.wrapping_sub(m.at) / (60 * RATE);
            if minutes > 1 {
                line.put("LAST READ ").num(minutes as i32);
                line.put(" MINUTES AGO");
            } else if m.agree > 1 {
                line.put("READ ").num(m.agree as i32);
                line.put(" TIMES IN A ROW: GOOD");
            } else {
                line.put("READ ONCE. WAIT FOR THE NEXT MINUTE");
            }
        } else if rx.synced() {
            line.put("MINUTE FOUND, READING IT (60 S)");
        } else {
            // The receiver can not tell a weak code from noise before this.
            line.put("LISTENING FOR THE CODE. RADIO IN AM?");
        }
    }

    fn draw(&mut self, g: &mut Gfx, all: bool) {
        let mut t = [Text::<41>::new(); 5];
        let mut ink = AMBER;
        if let Some(m) = self.mark {
            let s = self.utc(self.at).unwrap_or(0).div_euclid(10);
            let over = s >= DAY;
            let s = s.rem_euclid(DAY) as u32;
            t[0].two(s / 3600).byte(b':').two(s / 60 % 60);
            t[0].byte(b':').two(s % 60);
            // The date of the minute read; past midnight it waits for the
            // next one.
            if !over {
                t[1].zeros(m.tc.year as u32, 4).byte(b'-');
                t[1].two(m.tc.month as u32).byte(b'-');
                t[1].two(m.tc.day as u32).put("  DAY ");
                t[1].num(m.tc.day_of_year as i32);
            }
            if let Some((off, zone)) = self.off {
                Self::off_text(&mut t[2], off);
                ink = if off.abs() < 10 { GREEN } else { AMBER };
                Self::zone_text(&mut t[3], zone);
                let next = (s / 60 + 1) * 60;
                let local = (next as i32 + zone * 900).rem_euclid(DAY) as u32;
                t[3].put("  NEXT ").two(local / 3600).byte(b':');
                t[3].two(local / 60 % 60).put(":00 IN ");
                t[3].right((next - s) as i32, 2).put(" S");
            }
            t[4].put("UT1 ")
                .byte(if m.tc.ut1_positive { b'+' } else { b'-' });
            t[4].tenths(m.tc.ut1_dsec as i32).put(" S");
            t[4].put(if m.tc.dst2 { "  US SUMMER TIME" } else { "" });
            t[4].put(if m.tc.leap_warning {
                "  LEAP SECOND"
            } else {
                ""
            });
        } else {
            t[0].put("--:--:--");
            t[1].put("NO TIME READ YET");
            t[2].put("SET THE RADIO TO AM AND PICK A STATION");
        }
        const Y: [(u32, u32); 5] = [(42, 36), (82, 24), (110, 26), (138, 26), (166, 26)];
        for (i, (new, old)) in t.iter().zip(self.shown.iter_mut()).enumerate() {
            if !all && new == old {
                continue;
            }
            *old = *new;
            let (y, h) = Y[i];
            let r = Rect::new(0, y, kit::gfx::W, h);
            match i {
                0 => {
                    let time = Rect::new(120, y, 210, h);
                    g.label(time, new.as_str(), 4, WHITE, BLACK);
                    let utc = Rect::new(330, y, 60, h);
                    if all {
                        g.label(utc, "UTC", 2, GREY, BLACK);
                    }
                }
                2 => g.centred(r, new.as_str(), 2, ink, BLACK),
                _ => g.centred(r, new.as_str(), 2, GREY, BLACK),
            }
        }
    }
}

kit::app!(Wwv, 16384);

#[cfg(test)]
mod tests {
    use super::compare;

    #[test]
    fn the_zone_and_the_error_come_apart() {
        let h = 36_000;
        assert_eq!(compare(12 * h, 17 * h, true), (0, -20));
        assert_eq!(compare(12 * h + 32, 17 * h, true), (32, -20));
        assert_eq!(compare(12 * h - 700, 17 * h, true), (-700, -20));
        // Over midnight, either way.
        assert_eq!(compare(22 * h, 3 * h + 5, false), (-5, -20));
        assert_eq!(compare(5 * h, 20 * h, false), (0, 36));
        // India, Nepal, and a clock just behind UTC.
        assert_eq!(compare(5 * h + h / 2, 0, true), (0, 22));
        assert_eq!(compare(5 * h + h * 3 / 4, 0, true), (0, 23));
        assert_eq!(compare(24 * h - 5, 0, false), (-5, 0));
        // Hawaii and Kiritimati, a day apart, morning and evening UTC.
        assert_eq!(compare(10 * h, 20 * h, true), (0, -40));
        assert_eq!(compare(10 * h, 20 * h, false), (0, 56));
        assert_eq!(compare(16 * h, 2 * h, false), (0, -40));
        assert_eq!(compare(16 * h, 2 * h, true), (0, 56));
    }
}
