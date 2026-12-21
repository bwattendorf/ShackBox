//! The activation log: contacts made from one or more parks, the count
//! toward a valid activation and POTA's duplicate rule.
//!
//! POTA's rules (docs.pota.app/docs/rules.html, read 2026-12-21, page last
//! modified 2026-11-12; docs/PROVENANCE.md):
//! - a valid activation is at least 10 contacts from one park in one UTC
//!   day;
//! - the upload tool rejects a duplicate, a QSO being unique by account,
//!   CALL, MODE (SUBMODE when given: it supersedes MODE), QSO_DATE, BAND,
//!   MY_SIG_INFO, SIG_INFO (and location for a park on a state line). The
//!   mode is the mode as logged: SSB and FM on one band are two contacts;
//! - a station cannot work itself;
//! - a multi-park activation needs a separate log for each park, and a
//!   park-to-park contact with an n-fer is logged once per their park
//!   (docs.pota.app/docs/activator_reference/park_2_park.html).
//!
//! So here a contact is made at a "site" (the set of parks we are
//! activating at that moment, one park or a two-fer or more). Each of the
//! site's parks gets the contact; in that park's upload file it becomes
//! one row per park of theirs (or one row with no SIG_INFO). A row whose
//! upload key is already in that park's day is a duplicate: kept in the
//! log (it happened), left out of the export, not counted. A contact is
//! marked a dupe when every row it makes is one.
//!
//! The count toward the 10 takes each (call, band, mode) once per park per
//! UTC day: a park-to-park contact with a two-fer is two upload rows but
//! one contact on the air, so the count is never above POTA's and the
//! page never says "valid" early.

use logbook::{band, Field, Qso};

use crate::refs::{ListError, Ref, RefList};

/// Parks of ours at once (a "five-fer" is the largest ADIF example).
pub const MY_REFS: usize = 6;
/// Parks of theirs in one park-to-park contact.
pub const THEIR_REFS: usize = 4;
/// Contacts needed for a valid activation.
pub const NEEDED: usize = 10;

pub type MyParks = RefList<MY_REFS>;
pub type TheirParks = RefList<THEIR_REFS>;

/// One contact as logged.
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub struct Contact {
    pub call: Field<13>,
    /// UTC date YYYYMMDD and time HHMMSS.
    pub date: u32,
    pub time: u32,
    /// Hz, 0 = not known (then `band` must be set).
    pub freq_hz: u32,
    /// ADIF band name ("20M").
    pub band: Field<6>,
    /// ADIF MODE ("CW", "SSB", "FM", "MFSK") and SUBMODE ("FT4", "USB").
    pub mode: Field<12>,
    pub submode: Field<16>,
    pub rst_sent: Field<4>,
    pub rst_rcvd: Field<4>,
    /// Their parks (park to park); empty for a hunter at home.
    pub their: TheirParks,
}

impl Contact {
    pub const fn new() -> Self {
        Contact {
            call: Field::new(),
            date: 0,
            time: 0,
            freq_hz: 0,
            band: Field::new(),
            mode: Field::new(),
            submode: Field::new(),
            rst_sent: Field::new(),
            rst_rcvd: Field::new(),
            their: RefList::new(),
        }
    }

    /// Set the frequency and the band that goes with it.
    pub fn set_freq(&mut self, hz: u32) {
        self.freq_hz = hz;
        self.band.set(band::name(hz).as_bytes());
    }

    /// The mode the dupe rule compares: SUBMODE when given, else MODE.
    pub fn dupe_mode(&self) -> &[u8] {
        if self.submode.is_empty() {
            self.mode.as_bytes()
        } else {
            self.submode.as_bytes()
        }
    }

    /// Same call, band, mode and UTC day (case already upper).
    fn same_qso(&self, o: &Contact) -> bool {
        self.call == o.call
            && self.date == o.date
            && self.band.as_bytes().eq_ignore_ascii_case(o.band.as_bytes())
            && self.dupe_mode().eq_ignore_ascii_case(o.dupe_mode())
    }

    /// One of this contact's upload rows: theirs `None` for no SIG_INFO.
    fn has_row(&self, theirs: Option<&Ref>) -> bool {
        match theirs {
            None => self.their.is_empty(),
            Some(r) => self.their.contains(r),
        }
    }
}

/// Why a contact (or a site) was refused.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Reject {
    BadCall,
    BadDate,
    BadTime,
    NoMode,
    /// No band: no frequency in a band and no band given.
    NoBand,
    /// No park of ours set (`set_site`).
    NoSite,
    /// Their call is our own (POTA: a station cannot work itself).
    SelfContact,
    /// A park reference is not of the POTARef form.
    BadRef,
    /// More parks than a list holds.
    TooManyRefs,
    /// The log is full.
    Full,
    /// Too many different sets of our parks in the log.
    SitesFull,
}

impl From<ListError> for Reject {
    fn from(e: ListError) -> Self {
        match e {
            ListError::Bad => Reject::BadRef,
            ListError::TooMany => Reject::TooManyRefs,
        }
    }
}

/// What `log` did with a contact.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Added {
    /// Its place in the log.
    pub index: usize,
    /// Every upload row it makes is already there: kept, not counted.
    pub dupe: bool,
}

/// A record kept in the log.
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub struct Entry {
    pub c: Contact,
    /// Index of its site (our parks at the time) in the log.
    pub site: u8,
    pub dupe: bool,
}

/// `N` contacts and up to `S` sites, all in one fixed block (lend it from
/// the heap while the page is open). All-zero bytes are an empty log.
pub struct Log<const N: usize, const S: usize> {
    sites: [MyParks; S],
    n_sites: u8,
    /// The current site, if `has_site`.
    site: u8,
    has_site: bool,
    station: Field<13>,
    entries: [Entry; N],
    len: usize,
}

impl<const N: usize, const S: usize> Log<N, S> {
    pub const fn new() -> Self {
        Log {
            sites: [RefList::new(); S],
            n_sites: 0,
            site: 0,
            has_site: false,
            station: Field::new(),
            entries: [Entry {
                c: Contact::new(),
                site: 0,
                dupe: false,
            }; N],
            len: 0,
        }
    }

    /// Forget every contact and site (the station call stays).
    pub fn clear(&mut self) {
        self.n_sites = 0;
        self.has_site = false;
        self.len = 0;
    }

    /// Our call, for the self-contact check (and STATION_CALLSIGN).
    pub fn set_station(&mut self, call: &[u8]) {
        self.station.set_upper(call.trim_ascii());
    }

    pub fn station(&self) -> &[u8] {
        self.station.as_bytes()
    }

    /// The parks we are activating from now on (one, or several at once).
    /// The same set as before reuses its site. Its site number.
    pub fn set_site(&mut self, parks: &MyParks) -> Result<u8, Reject> {
        if parks.is_empty() {
            return Err(Reject::BadRef);
        }
        let used = usize::from(self.n_sites);
        if let Some(i) = self
            .sites
            .iter()
            .take(used)
            .position(|s| s.same_set(parks))
        {
            let i = i as u8;
            self.site = i;
            self.has_site = true;
            return Ok(i);
        }
        let slot = self.sites.get_mut(used).ok_or(Reject::SitesFull)?;
        *slot = *parks;
        let i = self.n_sites;
        self.n_sites += 1;
        self.site = i;
        self.has_site = true;
        Ok(i)
    }

    /// The parks of the current site.
    pub fn current(&self) -> Option<&MyParks> {
        if self.has_site {
            self.site_parks(self.site)
        } else {
            None
        }
    }

    pub fn site_parks(&self, site: u8) -> Option<&MyParks> {
        self.sites
            .get(usize::from(site))
            .filter(|_| site < self.n_sites)
    }

    pub fn len(&self) -> usize {
        self.len
    }

    pub fn is_empty(&self) -> bool {
        self.len == 0
    }

    pub fn entries(&self) -> &[Entry] {
        self.entries.get(..self.len).unwrap_or(&[])
    }

    pub fn get(&self, i: usize) -> Option<&Entry> {
        self.entries().get(i)
    }

    /// Is `c` a record worth keeping?
    pub fn check(&self, c: &Contact) -> Result<(), Reject> {
        let mut q = Qso::new();
        q.call = c.call;
        q.date = c.date;
        q.time = c.time;
        q.mode.set(c.mode.as_bytes());
        q.validate().map_err(|e| match e {
            logbook::Reject::BadCall => Reject::BadCall,
            logbook::Reject::BadDate => Reject::BadDate,
            logbook::Reject::BadTime => Reject::BadTime,
            logbook::Reject::NoMode | logbook::Reject::Full => Reject::NoMode,
        })?;
        if c.band.is_empty() {
            return Err(Reject::NoBand);
        }
        if !self.station.is_empty() && base_call(c.call.as_bytes()) == base_call(self.station()) {
            return Err(Reject::SelfContact);
        }
        Ok(())
    }

    /// Would row (`park`, `theirs`) of `c` be a duplicate among the first
    /// `upto` entries?
    fn row_dupe(&self, upto: usize, park: &Ref, c: &Contact, theirs: Option<&Ref>) -> bool {
        self.entries().iter().take(upto).any(|e| {
            e.c.same_qso(c)
                && e.c.has_row(theirs)
                && self.site_parks(e.site).is_some_and(|s| s.contains(park))
        })
    }

    /// Every row `c` would make at `parks` already there (among the first
    /// `upto` entries)?
    fn all_dupe(&self, upto: usize, parks: &MyParks, c: &Contact) -> bool {
        parks.as_slice().iter().all(|p| {
            if c.their.is_empty() {
                self.row_dupe(upto, p, c, None)
            } else {
                c.their
                    .as_slice()
                    .iter()
                    .all(|t| self.row_dupe(upto, p, c, Some(t)))
            }
        })
    }

    /// Would `c`, made at the current site, be a duplicate? False with no
    /// site.
    pub fn is_dupe(&self, c: &Contact) -> bool {
        self.current()
            .is_some_and(|p| self.all_dupe(self.len, p, c))
    }

    /// Log `c` at the current site. A duplicate is kept and marked.
    pub fn log(&mut self, c: &Contact) -> Result<Added, Reject> {
        if !self.has_site {
            return Err(Reject::NoSite);
        }
        let site = self.site;
        self.check(c)?;
        let parks = *self.site_parks(site).ok_or(Reject::NoSite)?;
        let dupe = self.all_dupe(self.len, &parks, c);
        let index = self.len;
        let slot = self.entries.get_mut(index).ok_or(Reject::Full)?;
        *slot = Entry { c: *c, site, dupe };
        self.len += 1;
        Ok(Added { index, dupe })
    }

    /// Is entry `i`'s row (`park`, `theirs`) a duplicate of an earlier one?
    pub fn row_is_dupe(&self, i: usize, park: &Ref, theirs: Option<&Ref>) -> bool {
        match self.get(i) {
            Some(e) => self.row_dupe(i, park, &e.c, theirs),
            None => false,
        }
    }

    /// Contacts from `park` on UTC `date` that count toward the 10: each
    /// (call, band, mode) once.
    pub fn count(&self, date: u32, park: &Ref) -> usize {
        let es = self.entries();
        let at = |e: &Entry| e.c.date == date && self.site_parks(e.site).is_some_and(|s| s.contains(park));
        es.iter()
            .enumerate()
            .filter(|(i, e)| {
                at(e) && !es.iter().take(*i).any(|p| at(p) && p.c.same_qso(&e.c))
            })
            .count()
    }

    /// A valid activation of `park` on `date`?
    pub fn valid(&self, date: u32, park: &Ref) -> bool {
        self.count(date, park) >= NEEDED
    }

    /// The parks with contacts on `date`, each once, in first-use order:
    /// one upload file each. `k` = 0, 1, ...
    pub fn park_of_day(&self, date: u32, k: usize) -> Option<Ref> {
        let mut seen = 0;
        for (i, e) in self.entries().iter().enumerate() {
            if e.c.date != date {
                continue;
            }
            let Some(parks) = self.site_parks(e.site) else {
                continue;
            };
            for p in parks.as_slice() {
                let earlier = self.entries().iter().take(i).any(|x| {
                    x.c.date == date && self.site_parks(x.site).is_some_and(|s| s.contains(p))
                });
                if earlier {
                    continue;
                }
                if seen == k {
                    return Some(*p);
                }
                seen += 1;
            }
        }
        None
    }
}

impl<const N: usize, const S: usize> Default for Log<N, S> {
    fn default() -> Self {
        Self::new()
    }
}

/// The call without a portable prefix or suffix: the longest '/' part with
/// a digit ("W1BAW/P" -> "W1BAW", "VE3/W1BAW" -> "W1BAW").
fn base_call(c: &[u8]) -> &[u8] {
    c.split(|&b| b == b'/')
        .filter(|p| p.iter().any(u8::is_ascii_digit))
        .max_by_key(|p| p.len())
        .unwrap_or(c)
}
