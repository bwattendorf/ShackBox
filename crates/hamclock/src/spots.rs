//! The stations the radio's decoders place on the map: one entry per call
//! and source, the newest report kept, the oldest entry given up when the
//! table is full.

use crate::grid;

/// Longest call kept (a call with prefix and suffix, e.g. `VE3/K1ABC/P`).
pub const MAX_CALL: usize = 12;
/// Longest mode text (`FT8`, `DMR`, `D-STAR`, `C4FM`...).
pub const MAX_MODE: usize = 8;

/// Which decoder heard it.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Source {
    Ft8,
    Ft4,
    Wspr,
    Aprs,
    /// Digital voice (D-STAR, DMR, YSF, P25, NXDN, M17, dPMR): the mode
    /// text says which.
    Dv,
}

impl Source {
    /// The C interface's numbers: 1 FT8, 2 FT4, 3 WSPR, 4 APRS, 5 DV.
    pub fn from_code(c: i32) -> Option<Source> {
        Some(match c {
            1 => Source::Ft8,
            2 => Source::Ft4,
            3 => Source::Wspr,
            4 => Source::Aprs,
            5 => Source::Dv,
            _ => return None,
        })
    }

    /// Its name in the feed.
    pub fn name(self) -> &'static str {
        match self {
            Source::Ft8 => "FT8",
            Source::Ft4 => "FT4",
            Source::Wspr => "WSPR",
            Source::Aprs => "APRS",
            Source::Dv => "DV",
        }
    }
}

/// How the station's place is known.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Fix {
    /// A position it sent (APRS, D-STAR DPRS, GPS data): exact.
    Pos,
    /// The middle of the grid square it sent.
    Grid,
    /// A point in its call's country or district (no position sent).
    Prefix,
}

impl Fix {
    pub fn name(self) -> &'static str {
        match self {
            Fix::Pos => "pos",
            Fix::Grid => "grid",
            Fix::Prefix => "prefix",
        }
    }
}

/// One heard station.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Spot {
    call: [u8; MAX_CALL],
    call_len: u8,
    grid: [u8; 8],
    grid_len: u8,
    mode: [u8; MAX_MODE],
    mode_len: u8,
    /// Microdegrees.
    pub lat_e6: i32,
    pub lon_e6: i32,
    pub fix: Fix,
    pub src: Source,
    /// Frequency heard on, kHz (0 unknown).
    pub khz: u32,
    /// Signal-to-noise in dB as the decoder reports it.
    pub snr: Option<i8>,
    /// When heard, on the caller's clock (seconds).
    pub heard: u32,
}

fn call_ok(c: u8) -> bool {
    c.is_ascii_alphanumeric() || c == b'/' || c == b'-'
}

fn mode_ok(c: u8) -> bool {
    c.is_ascii_alphanumeric() || c == b'-'
}

fn pos_ok(lat_e6: i32, lon_e6: i32) -> bool {
    (-90_000_000..=90_000_000).contains(&lat_e6) && (-180_000_000..=180_000_000).contains(&lon_e6)
}

impl Spot {
    /// A station placed at its grid square's middle. `None` for a call or
    /// locator that is not valid (calls: 1-12 of A-Z, 0-9, `/`, `-`;
    /// lower case is raised).
    pub fn at_grid(call: &[u8], g: &[u8], src: Source, heard: u32) -> Option<Spot> {
        let (lat, lon) = grid::centre(g)?;
        let mut s = Spot::blank(call, src, heard, lat, lon, Fix::Grid)?;
        s.grid[..g.len()].copy_from_slice(g);
        // Field letters upper, subsquare letters lower: FN31pr.
        for (i, c) in s.grid[..g.len()].iter_mut().enumerate() {
            *c = if i < 2 {
                c.to_ascii_uppercase()
            } else {
                c.to_ascii_lowercase()
            };
        }
        s.grid_len = g.len() as u8;
        Some(s)
    }

    /// A station at a position (`fix` [`Fix::Pos`] or [`Fix::Prefix`]).
    /// Its grid is worked out from the position for `Pos`.
    pub fn at_pos(
        call: &[u8],
        lat_e6: i32,
        lon_e6: i32,
        fix: Fix,
        src: Source,
        heard: u32,
    ) -> Option<Spot> {
        if fix == Fix::Grid {
            return None;
        }
        let mut s = Spot::blank(call, src, heard, lat_e6, lon_e6, fix)?;
        if fix == Fix::Pos {
            let g = grid::from_pos(lat_e6, lon_e6)?;
            s.grid[..6].copy_from_slice(&g);
            s.grid_len = 6;
        }
        Some(s)
    }

    fn blank(
        call: &[u8],
        src: Source,
        heard: u32,
        lat_e6: i32,
        lon_e6: i32,
        fix: Fix,
    ) -> Option<Spot> {
        if call.is_empty()
            || call.len() > MAX_CALL
            || !call.iter().all(|&c| call_ok(c))
            || !pos_ok(lat_e6, lon_e6)
        {
            return None;
        }
        let mut c = [0u8; MAX_CALL];
        for (d, s) in c.iter_mut().zip(call) {
            *d = s.to_ascii_uppercase();
        }
        Some(Spot {
            call: c,
            call_len: call.len() as u8,
            grid: [0; 8],
            grid_len: 0,
            mode: [0; MAX_MODE],
            mode_len: 0,
            lat_e6,
            lon_e6,
            fix,
            src,
            khz: 0,
            snr: None,
            heard,
        })
    }

    /// Set the mode text (printable letters, digits and `-`, at most 8; a
    /// longer or odd one is left out). Returns the spot for chaining.
    pub fn with_mode(mut self, m: &[u8]) -> Spot {
        if m.len() <= MAX_MODE && m.iter().all(|&c| mode_ok(c)) {
            self.mode[..m.len()].copy_from_slice(m);
            self.mode_len = m.len() as u8;
        }
        self
    }

    /// Set the frequency (kHz) and SNR.
    pub fn with_signal(mut self, khz: u32, snr: Option<i8>) -> Spot {
        self.khz = khz;
        self.snr = snr;
        self
    }

    pub fn call(&self) -> &[u8] {
        &self.call[..usize::from(self.call_len)]
    }

    /// The locator, empty when not known (prefix-placed stations).
    pub fn grid(&self) -> &[u8] {
        &self.grid[..usize::from(self.grid_len)]
    }

    /// The mode text; the source's name when none was set.
    pub fn mode(&self) -> &[u8] {
        if self.mode_len == 0 {
            self.src.name().as_bytes()
        } else {
            &self.mode[..usize::from(self.mode_len)]
        }
    }
}

/// Up to `N` stations.
pub struct Spots<const N: usize> {
    s: [Option<Spot>; N],
}

impl<const N: usize> Default for Spots<N> {
    fn default() -> Self {
        Self::new()
    }
}

impl<const N: usize> Spots<N> {
    pub const fn new() -> Self {
        Spots { s: [None; N] }
    }

    pub fn clear(&mut self) {
        self.s = [None; N];
    }

    pub fn len(&self) -> usize {
        self.s.iter().flatten().count()
    }

    pub fn is_empty(&self) -> bool {
        self.len() == 0
    }

    /// Add a report. The same call from the same source replaces its entry
    /// (unless this report is older than the one kept); otherwise a free
    /// place, else the oldest entry is given up.
    pub fn add(&mut self, spot: Spot) {
        if let Some(e) = self
            .s
            .iter_mut()
            .flatten()
            .find(|e| e.call() == spot.call() && e.src == spot.src)
        {
            if spot.heard >= e.heard {
                *e = spot;
            }
            return;
        }
        if let Some(e) = self.s.iter_mut().find(|e| e.is_none()) {
            *e = Some(spot);
            return;
        }
        let oldest = self.s.iter_mut().flatten().min_by_key(|e| e.heard);
        if let Some(e) = oldest {
            if spot.heard >= e.heard {
                *e = spot;
            }
        }
    }

    /// Forget entries heard more than `max_age` seconds before `now`.
    pub fn expire(&mut self, now: u32, max_age: u32) {
        for e in self.s.iter_mut() {
            if e.is_some_and(|s| now.saturating_sub(s.heard) > max_age) {
                *e = None;
            }
        }
    }

    /// The entries, newest first, into `out` (indices into the table);
    /// returns how many.
    pub fn newest_first(&self, out: &mut [u16; N]) -> usize {
        let mut n = 0;
        for (i, e) in self.s.iter().enumerate() {
            if e.is_some() {
                out[n] = i as u16;
                n += 1;
            }
        }
        let heard = |i: u16| self.s[usize::from(i)].map_or(0, |s| s.heard);
        // Insertion sort: stable, and the table is small.
        for k in 1..n {
            let mut j = k;
            while j > 0 && heard(out[j]) > heard(out[j - 1]) {
                out.swap(j, j - 1);
                j -= 1;
            }
        }
        n
    }

    /// The entry at table index `i`.
    pub fn get(&self, i: usize) -> Option<&Spot> {
        self.s.get(i).and_then(Option::as_ref)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn ft8(call: &[u8], g: &[u8], t: u32) -> Spot {
        Spot::at_grid(call, g, Source::Ft8, t).unwrap()
    }

    #[test]
    fn spots_are_checked_and_cleaned() {
        let s = Spot::at_grid(b"k1abc", b"fn42AB", Source::Ft8, 5).unwrap();
        assert_eq!(s.call(), b"K1ABC");
        assert_eq!(s.grid(), b"FN42ab");
        assert_eq!(s.mode(), b"FT8");
        assert_eq!(s.fix, Fix::Grid);
        assert!(Spot::at_grid(b"", b"FN42", Source::Ft8, 0).is_none());
        assert!(Spot::at_grid(b"K1ABC\"", b"FN42", Source::Ft8, 0).is_none());
        assert!(Spot::at_grid(b"K1ABCDEFGHIJK", b"FN42", Source::Ft8, 0).is_none());
        assert!(Spot::at_grid(b"K1ABC", b"ZZ00", Source::Ft8, 0).is_none());
        assert!(Spot::at_pos(b"K1ABC", 91_000_000, 0, Fix::Pos, Source::Aprs, 0).is_none());
        assert!(Spot::at_pos(b"K1ABC", 0, 0, Fix::Grid, Source::Aprs, 0).is_none());
        let p = Spot::at_pos(
            b"N0CALL-9",
            41_500_000,
            -73_000_000,
            Fix::Pos,
            Source::Aprs,
            0,
        )
        .unwrap();
        assert_eq!(p.grid(), b"FN31mm");
        let d = Spot::at_pos(
            b"K1ABC",
            41_500_000,
            -73_000_000,
            Fix::Prefix,
            Source::Dv,
            0,
        )
        .unwrap()
        .with_mode(b"D-STAR");
        assert_eq!(d.grid(), b"");
        assert_eq!(d.mode(), b"D-STAR");
        assert_eq!(
            d.with_mode(b"bad mode").mode(),
            b"D-STAR",
            "an odd mode text is left out"
        );
    }

    #[test]
    fn same_call_and_source_replaces_older() {
        let mut t: Spots<4> = Spots::new();
        t.add(ft8(b"K1ABC", b"FN42", 10));
        t.add(ft8(b"K1ABC", b"FN43", 20));
        assert_eq!(t.len(), 1);
        t.add(ft8(b"K1ABC", b"FN44", 15));
        assert_eq!(
            t.get(0).unwrap().grid(),
            b"FN43",
            "an older report does not replace a newer one"
        );
        // Same call, another source: its own entry.
        t.add(Spot::at_grid(b"K1ABC", b"FN42", Source::Wspr, 30).unwrap());
        assert_eq!(t.len(), 2);
    }

    #[test]
    fn a_full_table_gives_up_its_oldest() {
        let mut t: Spots<3> = Spots::new();
        t.add(ft8(b"N0AAA", b"FN42", 30));
        t.add(ft8(b"N0BBB", b"FN42", 10));
        t.add(ft8(b"N0CCC", b"FN42", 20));
        t.add(ft8(b"N0DDD", b"FN42", 40));
        let mut o = [0u16; 3];
        let n = t.newest_first(&mut o);
        let calls: Vec<&[u8]> = o[..n]
            .iter()
            .map(|&i| t.get(usize::from(i)).unwrap().call())
            .collect();
        assert_eq!(calls, [&b"N0DDD"[..], b"N0AAA", b"N0CCC"]);
        // A report older than everything kept is not let in.
        t.add(ft8(b"N0EEE", b"FN42", 5));
        assert!(!(0..3).any(|i| t.get(i).unwrap().call() == b"N0EEE"));
    }

    #[test]
    fn expiry() {
        let mut t: Spots<4> = Spots::new();
        t.add(ft8(b"N0AAA", b"FN42", 100));
        t.add(ft8(b"N0BBB", b"FN42", 500));
        t.expire(1000, 600);
        assert_eq!(t.len(), 1);
        assert_eq!(t.get(1).unwrap().call(), b"N0BBB");
        t.expire(1100, 600);
        assert_eq!(t.len(), 1, "exactly max_age old is kept");
        t.clear();
        assert!(t.is_empty());
    }
}
