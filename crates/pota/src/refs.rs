//! POTA park references and lists of them.
//!
//! The form is ADIF's POTARef, `xxxx-nnnnn[@yyyyyy]` (ADIF 3.1.4 and
//! later; docs/PROVENANCE.md): a program prefix of 1 to 4 letters and
//! digits (a letter among them), a dash, the park number in 4 or 5
//! digits, and optionally `@` and a location (ISO 3166-2 style, such as
//! `US-WY`) for a park that crosses a state or province line. Examples:
//! `US-1234`, `K-0059` (the US prefix before 2024-03-20), `VE-5082@CA-AB`,
//! `US-10012`. Only the form is checked; [`crate::parkfile`] looks a park
//! up.

use core::cmp::Ordering;

/// Characters in a reference at most: 4 + 1 + 5 + 1 + 6.
pub const REF_MAX: usize = 17;

/// One reference, upper case, as typed (trimmed).
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Ref {
    buf: [u8; REF_MAX],
    len: u8,
}

/// The parts of a reference.
struct Parts<'a> {
    prefix: &'a [u8],
    number: u32,
    region: &'a [u8],
}

fn split(r: &[u8]) -> Option<Parts<'_>> {
    let dash = r.iter().position(|&b| b == b'-')?;
    let prefix = r.get(..dash)?;
    let rest = r.get(dash + 1..)?;
    let (digits, region) = match rest.iter().position(|&b| b == b'@') {
        Some(at) => {
            let region = rest.get(at + 1..)?;
            if region.is_empty() {
                return None;
            }
            (rest.get(..at)?, region)
        }
        None => (rest, &[][..]),
    };
    let prefix_ok = (1..=4).contains(&prefix.len())
        && prefix
            .iter()
            .all(|b| b.is_ascii_uppercase() || b.is_ascii_digit())
        && prefix.iter().any(u8::is_ascii_uppercase);
    let digits_ok = (4..=5).contains(&digits.len()) && digits.iter().all(u8::is_ascii_digit);
    let region_ok = region.is_empty()
        || ((2..=6).contains(&region.len())
            && region.first().is_some_and(u8::is_ascii_uppercase)
            && region
                .iter()
                .all(|b| b.is_ascii_uppercase() || b.is_ascii_digit() || *b == b'-'));
    if !(prefix_ok && digits_ok && region_ok) {
        return None;
    }
    let number = digits
        .iter()
        .fold(0u32, |n, b| n * 10 + u32::from(b - b'0'));
    Some(Parts {
        prefix,
        number,
        region,
    })
}

impl Ref {
    pub const fn empty() -> Self {
        Ref {
            buf: [0; REF_MAX],
            len: 0,
        }
    }

    /// A reference from text: spaces around ignored, made upper case.
    /// `None` if it is not of the POTARef form.
    pub fn parse(s: &[u8]) -> Option<Ref> {
        let s = s.trim_ascii();
        if s.is_empty() || s.len() > REF_MAX {
            return None;
        }
        let mut r = Ref::empty();
        let dst = r.buf.get_mut(..s.len())?;
        dst.copy_from_slice(s);
        dst.make_ascii_uppercase();
        r.len = s.len() as u8;
        split(r.as_bytes())?;
        Some(r)
    }

    pub fn as_bytes(&self) -> &[u8] {
        self.buf.get(..usize::from(self.len)).unwrap_or(&[])
    }

    pub fn as_str(&self) -> &str {
        core::str::from_utf8(self.as_bytes()).unwrap_or("")
    }

    pub fn is_empty(&self) -> bool {
        self.len == 0
    }

    /// The reference without its `@location`: what MY_SIG_INFO and
    /// SIG_INFO carry in POTA's own ADIF examples.
    pub fn park(&self) -> &[u8] {
        let b = self.as_bytes();
        match b.iter().position(|&c| c == b'@') {
            Some(at) => b.get(..at).unwrap_or(b),
            None => b,
        }
    }

    /// The park order used by park files: prefix (bytes), then the park
    /// number as a number, then the location. So `US-0999` < `US-1001` <
    /// `US-10000`.
    pub fn order(&self, other: &Ref) -> Ordering {
        match (split(self.as_bytes()), split(other.as_bytes())) {
            (Some(a), Some(b)) => a
                .prefix
                .cmp(b.prefix)
                .then(a.number.cmp(&b.number))
                .then(a.region.cmp(b.region)),
            _ => self.as_bytes().cmp(other.as_bytes()),
        }
    }
}

impl Default for Ref {
    fn default() -> Self {
        Self::empty()
    }
}

/// Why a list of references was refused.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum ListError {
    /// An item is not a reference.
    Bad,
    /// More than the list holds.
    TooMany,
}

/// Up to `N` references, no repeats, in the order given.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct RefList<const N: usize> {
    items: [Ref; N],
    n: u8,
}

impl<const N: usize> RefList<N> {
    pub const fn new() -> Self {
        RefList {
            items: [Ref::empty(); N],
            n: 0,
        }
    }

    /// From ADIF's POTARefList (comma separated, spaces around items
    /// ignored); empty text gives an empty list. A repeat is dropped.
    pub fn parse(s: &[u8]) -> Result<Self, ListError> {
        let mut l = Self::new();
        if s.trim_ascii().is_empty() {
            return Ok(l);
        }
        for item in s.split(|&b| b == b',') {
            let r = Ref::parse(item).ok_or(ListError::Bad)?;
            l.push(r)?;
        }
        Ok(l)
    }

    /// Add `r` (a repeat is ignored).
    pub fn push(&mut self, r: Ref) -> Result<(), ListError> {
        if r.is_empty() {
            return Err(ListError::Bad);
        }
        if self.contains(&r) {
            return Ok(());
        }
        let slot = self
            .items
            .get_mut(usize::from(self.n))
            .ok_or(ListError::TooMany)?;
        *slot = r;
        self.n += 1;
        Ok(())
    }

    pub fn len(&self) -> usize {
        usize::from(self.n)
    }

    pub fn is_empty(&self) -> bool {
        self.n == 0
    }

    pub fn as_slice(&self) -> &[Ref] {
        self.items.get(..usize::from(self.n)).unwrap_or(&[])
    }

    pub fn contains(&self, r: &Ref) -> bool {
        self.as_slice().iter().any(|x| x == r)
    }

    /// The same references in any order?
    pub fn same_set(&self, other: &Self) -> bool {
        self.n == other.n && self.as_slice().iter().all(|r| other.contains(r))
    }
}

impl<const N: usize> Default for RefList<N> {
    fn default() -> Self {
        Self::new()
    }
}
