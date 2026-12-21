//! The Winlink outbox and inbox on the SD card: one folder,
//! `\SHACKBOX\WINLINK`, holding an index (two copies) and one file per
//! message. The library decides what goes where; the firmware does the
//! file I/O through [`CardFs`]. Layout and crash rules in
//! docs/WINLINK_CARD.md.
//!
//! ```text
//! \SHACKBOX\WINLINK\INDEX.A     the index, written in turn with INDEX.B
//! \SHACKBOX\WINLINK\INDEX.B
//! \SHACKBOX\WINLINK\MSG000.B2   message in slot 0, B2 compressed
//! \SHACKBOX\WINLINK\MSG001.B2   ...                    (8.3 names only)
//! ```
//!
//! **Crash safety** (a power cut at any write): a message's file is
//! written whole before the index names it; the index is written to the
//! copy that is *not* the newest good one, so a cut leaves that one bad
//! (its CRC-32 fails) and the other, older copy is used at the next
//! [`Mailbox::mount`]. Checks at mount: every message the index names has
//! a file of the length recorded (else it is reported damaged and its
//! slot freed); the file of a free slot (left by a cut before its index
//! commit) is removed. A message being received keeps its bytes (state
//! [`MsgState::Partial`]) and the next session resumes it.
//!
//! The index in RAM is the caller's: a slice of [`Entry`] (160 bytes each,
//! byte arrays only, so any buffer the C side lends will do).
//!
//! The account password never touches the card: [`Mailbox::store`] takes
//! a lender that is asked only when a gateway challenges.

use crate::crc::Crc32;
use crate::lzhuf::{self, Lzhuf};
use crate::message::{self, MID_LEN};
use crate::store::{Answer, Delivery, OutInfo, Store, TITLE_MAX};

/// The folder on the card (the firmware's sd_paths entry; names given to
/// [`CardFs`] are inside it).
pub const FOLDER: &str = "\\SHACKBOX\\WINLINK";
/// The two copies of the index.
pub const INDEX_NAMES: [&[u8; 7]; 2] = [b"INDEX.A", b"INDEX.B"];
/// Bytes of one index record (and of one [`Entry`]).
pub const ENTRY_LEN: usize = 160;
/// Bytes of the index header.
pub const HEADER_LEN: usize = 16;
/// Most slots an index can have (file names have three digits).
pub const MAX_SLOTS: usize = 1000;
/// Largest compressed message the mailbox takes by default (bigger offers
/// are deferred). The card has room; this bounds one file and the
/// buffers a caller needs to read a message back.
pub const DEFAULT_MAX_CSIZE: u32 = 120_000;

const MAGIC: &[u8; 4] = b"WLIX";
const VERSION: u8 = 1;
const FROM_MAX: usize = 24;

/// A card operation failed (no card, card error, file missing).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct FsError;

/// File I/O on the card, inside [`FOLDER`]. Every call must be complete
/// (written through to the card) when it returns `Ok`.
pub trait CardFs {
    /// Read from byte `offset` of `name` into `buf`; the count read (short
    /// only at the end of the file). Err if the file is missing or the
    /// card fails.
    fn read(&mut self, name: &[u8], offset: u32, buf: &mut [u8]) -> Result<usize, FsError>;
    /// Make `name` its first `offset` bytes followed by `data` (so offset 0
    /// creates or replaces the file). `offset` is never past the end.
    fn write(&mut self, name: &[u8], offset: u32, data: &[u8]) -> Result<(), FsError>;
    /// The file's length, or None if it does not exist.
    fn size(&mut self, name: &[u8]) -> Option<u32>;
    /// Delete the file (Ok if it was not there).
    fn remove(&mut self, name: &[u8]) -> Result<(), FsError>;
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum BoxError {
    /// The card failed.
    Fs,
    /// No free slot.
    Full,
    /// A message with this MID is already in the mailbox.
    Duplicate,
    /// The message does not read as a Winlink message.
    Malformed(message::MsgError),
    /// Bigger than the mailbox takes, or than a caller's buffer.
    TooBig,
    /// No such slot, or not in a state that allows this.
    BadSlot,
    /// Compression failed, or stored data does not decompress (damaged).
    Data,
    /// The index on the card has more slots than the caller lent.
    Capacity,
}

/// Where a message stands.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum MsgState {
    Free = 0,
    /// Written, not to be sent yet.
    Draft = 1,
    /// Waiting to go.
    Outbox = 2,
    /// The other side took it (or already had it).
    Sent = 3,
    /// Received, not read.
    Unread = 4,
    /// Received and read.
    Read = 5,
    /// Being received; kept for a resume.
    Partial = 6,
    /// A message file found after both index copies were lost: its MID and
    /// state are unknown until [`Mailbox::recover`] reads it.
    Recovered = 7,
}

impl MsgState {
    fn from_u8(v: u8) -> Option<MsgState> {
        Some(match v {
            0 => MsgState::Free,
            1 => MsgState::Draft,
            2 => MsgState::Outbox,
            3 => MsgState::Sent,
            4 => MsgState::Unread,
            5 => MsgState::Read,
            6 => MsgState::Partial,
            7 => MsgState::Recovered,
            _ => return None,
        })
    }
}

/// One index record, exactly as on the card (little-endian numbers):
///
/// | bytes | field |
/// |---|---|
/// | 0 | state ([`MsgState`]) |
/// | 1 | precedence (0 flash .. 3 routine) |
/// | 2 | MID length |
/// | 3 | flags (bit 0: summary filled in) |
/// | 4..16 | MID |
/// | 16..20 | uncompressed size |
/// | 20..24 | compressed size (the file's length when whole) |
/// | 24..28 | sequence number (order of arrival or writing) |
/// | 28..44 | date `YYYY/MM/DD HH:MM` (or zeros) |
/// | 44 | From length, 45..69 From (cut to 24) |
/// | 69 | subject length, 70..150 subject (cut to 80) |
/// | 150..160 | reserved, zero |
#[derive(Clone, Copy, PartialEq, Eq)]
#[repr(C)]
pub struct Entry {
    pub b: [u8; ENTRY_LEN],
}

impl core::fmt::Debug for Entry {
    fn fmt(&self, f: &mut core::fmt::Formatter<'_>) -> core::fmt::Result {
        f.debug_struct("Entry")
            .field("state", &self.state())
            .field("mid", &self.mid())
            .field("csize", &self.csize())
            .finish()
    }
}

fn get4(b: &[u8], at: usize) -> u32 {
    let mut a = [0u8; 4];
    if let Some(s) = b.get(at..at + 4) {
        a.copy_from_slice(s);
    }
    u32::from_le_bytes(a)
}

fn put4(b: &mut [u8], at: usize, v: u32) {
    if let Some(d) = b.get_mut(at..at + 4) {
        d.copy_from_slice(&v.to_le_bytes());
    }
}

fn put_str(b: &mut [u8], len_at: usize, at: usize, max: usize, s: &[u8]) {
    let n = s.len().min(max);
    if let Some(l) = b.get_mut(len_at) {
        *l = n as u8;
    }
    if let Some(d) = b.get_mut(at..at + max) {
        d.fill(0);
        if let (Some(d), Some(s)) = (d.get_mut(..n), s.get(..n)) {
            d.copy_from_slice(s);
        }
    }
}

fn get_str(b: &[u8], len_at: usize, at: usize, max: usize) -> &[u8] {
    let n = (b.get(len_at).copied().unwrap_or(0) as usize).min(max);
    b.get(at..at + n).unwrap_or(&[])
}

impl Entry {
    pub const EMPTY: Entry = Entry { b: [0; ENTRY_LEN] };

    pub fn state(&self) -> MsgState {
        MsgState::from_u8(self.b[0]).unwrap_or(MsgState::Free)
    }
    fn set_state(&mut self, s: MsgState) {
        self.b[0] = s as u8;
    }
    pub fn precedence(&self) -> u8 {
        self.b[1]
    }
    pub fn mid(&self) -> &[u8] {
        get_str(&self.b, 2, 4, MID_LEN)
    }
    pub fn summarized(&self) -> bool {
        self.b[3] & 1 != 0
    }
    pub fn size(&self) -> u32 {
        get4(&self.b, 16)
    }
    pub fn csize(&self) -> u32 {
        get4(&self.b, 20)
    }
    pub fn seq(&self) -> u32 {
        get4(&self.b, 24)
    }
    /// `YYYY/MM/DD HH:MM`, or empty if not known yet.
    pub fn date(&self) -> &[u8] {
        let d = self.b.get(28..44).unwrap_or(&[]);
        if d.first() == Some(&0) {
            &[]
        } else {
            d
        }
    }
    pub fn from(&self) -> &[u8] {
        get_str(&self.b, 44, 45, FROM_MAX)
    }
    pub fn subject(&self) -> &[u8] {
        get_str(&self.b, 69, 70, TITLE_MAX)
    }

    /// A record read from the card that makes sense (lengths in range,
    /// known state, reserved bytes zero).
    fn sane(&self) -> bool {
        MsgState::from_u8(self.b[0]).is_some()
            && self.b[1] <= 3
            && (self.b[2] as usize) <= MID_LEN
            && (self.b[44] as usize) <= FROM_MAX
            && (self.b[69] as usize) <= TITLE_MAX
            && self.b.get(150..).is_some_and(|r| r.iter().all(|&c| c == 0))
            && (matches!(self.state(), MsgState::Free | MsgState::Recovered) || self.b[2] > 0)
    }

    fn summarize(&mut self, m: &message::Message) {
        self.b[1] = message::precedence(m.subject()) as u8;
        if let Some(d) = m.date() {
            if let Some(dst) = self.b.get_mut(28..44) {
                dst.copy_from_slice(&d.text());
            }
        }
        put_str(&mut self.b, 44, 45, FROM_MAX, m.from());
        put_str(&mut self.b, 69, 70, TITLE_MAX, m.subject());
        self.b[3] |= 1;
    }
}

/// The file name of slot `i`: `MSGnnn.B2`.
pub fn slot_name(i: usize) -> [u8; 9] {
    let mut n = *b"MSG000.B2";
    let i = i % MAX_SLOTS;
    n[3] = b'0' + (i / 100) as u8;
    n[4] = b'0' + (i / 10 % 10) as u8;
    n[5] = b'0' + (i % 10) as u8;
    n
}

/// What [`Mailbox::mount`] found.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct MountReport {
    /// Neither index copy was there: an empty mailbox.
    pub fresh: bool,
    /// An index copy was present but bad (a cut commit; the other was used).
    pub index_copy_bad: bool,
    /// Copies were present but none good: the index was rebuilt from the
    /// message files found, each as [`MsgState::Recovered`] (see
    /// [`Mailbox::recover`]); nothing is deleted.
    pub index_lost: bool,
    /// Message files found that way.
    pub recovered: u16,
    /// Messages whose file was missing or the wrong length: slots freed.
    pub damaged: u16,
    /// Files of free slots removed (left by a cut before an index commit).
    pub orphans: u16,
}

/// The mailbox: the caller's index slice and the card.
pub struct Mailbox<'a, F: CardFs> {
    fs: F,
    ents: &'a mut [Entry],
    generation: u32,
    seq: u32,
    max_csize: u32,
}

/// Which index copy a generation is written to.
fn copy_for(generation: u32) -> &'static [u8] {
    INDEX_NAMES[(generation % 2) as usize]
}

impl<'a, F: CardFs> Mailbox<'a, F> {
    /// Read the index from the card into `ents` (its length is the number
    /// of slots), check every message file, and clean up after a cut.
    pub fn mount(mut fs: F, ents: &'a mut [Entry]) -> Result<(Self, MountReport), BoxError> {
        let ents_len = ents.len().min(MAX_SLOTS);
        let ents = ents.get_mut(..ents_len).ok_or(BoxError::Capacity)?;
        let mut rep = MountReport::default();
        let mut best: Option<(u32, usize)> = None;
        let mut present = 0;
        for (k, name) in INDEX_NAMES.iter().enumerate() {
            match check_copy(&mut fs, name.as_slice(), ents_len) {
                CopyCheck::Missing => {}
                CopyCheck::Bad => {
                    present += 1;
                    rep.index_copy_bad = true;
                }
                CopyCheck::TooMany => return Err(BoxError::Capacity),
                CopyCheck::Good(g) => {
                    present += 1;
                    if best.is_none_or(|(bg, _)| g > bg) {
                        best = Some((g, k));
                    }
                }
            }
        }
        for e in ents.iter_mut() {
            *e = Entry::EMPTY;
        }
        let mut generation = 0;
        match best {
            Some((g, k)) => {
                generation = g;
                let name = INDEX_NAMES.get(k).map(|n| n.as_slice()).unwrap_or(&[]);
                let mut hdr = [0u8; HEADER_LEN];
                read_exact(&mut fs, name, 0, &mut hdr)?;
                let nrec = u16::from_le_bytes([hdr[6], hdr[7]]) as usize;
                for (i, e) in ents.iter_mut().enumerate().take(nrec) {
                    let off = (HEADER_LEN + i * ENTRY_LEN) as u32;
                    read_exact(&mut fs, name, off, &mut e.b)?;
                    if !e.sane() {
                        *e = Entry::EMPTY;
                        rep.damaged += 1;
                    }
                }
            }
            None => {
                rep.fresh = present == 0;
                rep.index_lost = present > 0;
            }
        }
        let mut mb = Mailbox {
            fs,
            ents,
            generation,
            seq: 0,
            max_csize: DEFAULT_MAX_CSIZE,
        };
        let mut changed = false;
        if rep.index_lost {
            // keep every message file: list it for the operator to recover
            for i in 0..mb.ents.len() {
                let name = slot_name(i);
                if let Some(len) = mb.fs.size(&name) {
                    if let Some(e) = mb.ents.get_mut(i) {
                        *e = Entry::EMPTY;
                        e.set_state(MsgState::Recovered);
                        put4(&mut e.b, 20, len);
                    }
                    rep.recovered += 1;
                }
            }
            changed = true;
        }
        // check every file against the index
        for i in 0..mb.ents.len() {
            let Some(e) = mb.ents.get(i).copied() else {
                continue;
            };
            mb.seq = mb.seq.max(e.seq());
            let name = slot_name(i);
            let st = e.state();
            match st {
                MsgState::Free => {
                    if mb.fs.size(&name).is_some() && mb.fs.remove(&name).is_ok() {
                        rep.orphans += 1;
                    }
                }
                MsgState::Partial | MsgState::Recovered => {}
                _ => {
                    let ok =
                        e.csize() as usize >= lzhuf::HEADER && mb.fs.size(&name) == Some(e.csize());
                    if !ok {
                        if let Some(x) = mb.ents.get_mut(i) {
                            *x = Entry::EMPTY;
                        }
                        let _ = mb.fs.remove(&name);
                        rep.damaged += 1;
                        changed = true;
                    }
                }
            }
        }
        if changed || rep.index_copy_bad {
            // write the cleaned index (and replace the bad copy)
            mb.commit()?;
        }
        Ok((mb, rep))
    }

    /// The largest compressed message accepted (offers above are deferred).
    pub fn set_max_csize(&mut self, n: u32) {
        self.max_csize = n;
    }

    pub fn slots(&self) -> usize {
        self.ents.len()
    }

    pub fn entry(&self, slot: usize) -> Option<&Entry> {
        self.ents.get(slot)
    }

    /// How many messages are in `state`.
    pub fn count(&self, state: MsgState) -> usize {
        self.ents.iter().filter(|e| e.state() == state).count()
    }

    /// The generation of the last index written (for tests and diagnostics).
    pub fn generation(&self) -> u32 {
        self.generation
    }

    /// Give the card back (unmount).
    pub fn into_fs(self) -> F {
        self.fs
    }

    pub fn fs_mut(&mut self) -> &mut F {
        &mut self.fs
    }

    /// The slot holding `mid` (any state but free).
    pub fn find(&self, mid: &[u8]) -> Option<usize> {
        if mid.is_empty() {
            return None;
        }
        self.ents
            .iter()
            .position(|e| e.state() != MsgState::Free && e.mid() == mid)
    }

    /// Write the index to the copy that is not the newest good one.
    fn commit(&mut self) -> Result<(), BoxError> {
        let g = self.generation.wrapping_add(1);
        let name = copy_for(g);
        let nrec = self.ents.len() as u16;
        let mut hdr = [0u8; HEADER_LEN];
        hdr[..4].copy_from_slice(MAGIC);
        hdr[4] = VERSION;
        hdr[6..8].copy_from_slice(&nrec.to_le_bytes());
        hdr[8..12].copy_from_slice(&g.to_le_bytes());
        let mut crc = Crc32::new();
        crc.update(&hdr[..12]);
        for e in self.ents.iter() {
            crc.update(&e.b);
        }
        hdr[12..16].copy_from_slice(&crc.value().to_le_bytes());
        self.fs.write(name, 0, &hdr).map_err(|_| BoxError::Fs)?;
        for (i, e) in self.ents.iter().enumerate() {
            let off = (HEADER_LEN + i * ENTRY_LEN) as u32;
            self.fs.write(name, off, &e.b).map_err(|_| BoxError::Fs)?;
        }
        self.generation = g;
        Ok(())
    }

    /// Change one entry and commit; on failure the entry goes back as it
    /// was, so RAM and card agree.
    fn update(&mut self, slot: usize, f: impl FnOnce(&mut Entry)) -> Result<(), BoxError> {
        let old = *self.ents.get(slot).ok_or(BoxError::BadSlot)?;
        if let Some(e) = self.ents.get_mut(slot) {
            f(e);
        }
        let r = self.commit();
        if r.is_err() {
            if let Some(e) = self.ents.get_mut(slot) {
                *e = old;
            }
        }
        r
    }

    fn next_seq(&mut self) -> u32 {
        self.seq = self.seq.wrapping_add(1);
        self.seq
    }

    fn free_slot(&self) -> Option<usize> {
        self.ents.iter().position(|e| e.state() == MsgState::Free)
    }

    /// Put a message written with [`message::Writer`] in the mailbox as a
    /// draft or in the outbox: it is read for its MID, subject, sender and
    /// date, compressed (with `z`, into the caller's `cbuf`) and written to
    /// a free slot, then the index is committed. Returns the slot.
    pub fn add(
        &mut self,
        raw: &[u8],
        state: MsgState,
        z: &mut Lzhuf,
        cbuf: &mut [u8],
    ) -> Result<usize, BoxError> {
        if !matches!(state, MsgState::Draft | MsgState::Outbox) {
            return Err(BoxError::BadSlot);
        }
        let m = message::parse(raw).map_err(BoxError::Malformed)?;
        if self.find(m.mid()).is_some() {
            return Err(BoxError::Duplicate);
        }
        let size = u32::try_from(raw.len()).map_err(|_| BoxError::TooBig)?;
        let n = lzhuf::compress(z, raw, cbuf).map_err(|e| match e {
            lzhuf::Error::OutputFull => BoxError::TooBig,
            _ => BoxError::Data,
        })?;
        let c = cbuf.get(..n).ok_or(BoxError::Data)?;
        let csize = n as u32;
        if csize > self.max_csize {
            return Err(BoxError::TooBig);
        }
        let slot = self.free_slot().ok_or(BoxError::Full)?;
        self.fs
            .write(&slot_name(slot), 0, c)
            .map_err(|_| BoxError::Fs)?;
        let seq = self.next_seq();
        self.update(slot, |e| {
            *e = Entry::EMPTY;
            e.set_state(state);
            put_str(&mut e.b, 2, 4, MID_LEN, m.mid());
            put4(&mut e.b, 16, size);
            put4(&mut e.b, 20, csize);
            put4(&mut e.b, 24, seq);
            e.summarize(&m);
        })?;
        Ok(slot)
    }

    /// A draft goes to the outbox (or an outbox message back to drafts).
    pub fn set_outbox(&mut self, slot: usize, send: bool) -> Result<(), BoxError> {
        let (from, to) = if send {
            (MsgState::Draft, MsgState::Outbox)
        } else {
            (MsgState::Outbox, MsgState::Draft)
        };
        if self.ents.get(slot).map(Entry::state) != Some(from) {
            return Err(BoxError::BadSlot);
        }
        self.update(slot, |e| e.set_state(to))
    }

    /// An inbox message read (or back to unread).
    pub fn set_read(&mut self, slot: usize, read: bool) -> Result<(), BoxError> {
        let st = self.ents.get(slot).map(Entry::state);
        if !matches!(st, Some(MsgState::Unread | MsgState::Read)) {
            return Err(BoxError::BadSlot);
        }
        let to = if read {
            MsgState::Read
        } else {
            MsgState::Unread
        };
        self.update(slot, |e| e.set_state(to))
    }

    /// Delete a message (any state): the index first, then the file (a file
    /// left by a failed delete is removed at the next mount).
    pub fn delete(&mut self, slot: usize) -> Result<(), BoxError> {
        if self
            .ents
            .get(slot)
            .map(Entry::state)
            .unwrap_or(MsgState::Free)
            == MsgState::Free
        {
            return Err(BoxError::BadSlot);
        }
        self.update(slot, |e| *e = Entry::EMPTY)?;
        let _ = self.fs.remove(&slot_name(slot));
        Ok(())
    }

    /// The compressed bytes of a whole message into `cbuf`; their length.
    pub fn read_compressed(&mut self, slot: usize, cbuf: &mut [u8]) -> Result<usize, BoxError> {
        let e = *self.ents.get(slot).ok_or(BoxError::BadSlot)?;
        if matches!(
            e.state(),
            MsgState::Free | MsgState::Partial | MsgState::Recovered
        ) {
            return Err(BoxError::BadSlot);
        }
        let n = e.csize() as usize;
        let dst = cbuf.get_mut(..n).ok_or(BoxError::TooBig)?;
        read_exact(&mut self.fs, &slot_name(slot), 0, dst)?;
        Ok(n)
    }

    /// A whole message, decompressed into `out` (its length); `cbuf` holds
    /// the compressed bytes meanwhile. Damaged data is an error, never a
    /// panic.
    pub fn read(
        &mut self,
        slot: usize,
        z: &mut Lzhuf,
        cbuf: &mut [u8],
        out: &mut [u8],
    ) -> Result<usize, BoxError> {
        let n = self.read_compressed(slot, cbuf)?;
        let c = cbuf.get(..n).ok_or(BoxError::Data)?;
        let (_, size) = lzhuf::header(c).ok_or(BoxError::Data)?;
        if size as usize > out.len() {
            return Err(BoxError::TooBig);
        }
        lzhuf::decompress(z, c, out).map_err(|_| BoxError::Data)
    }

    /// Read a [`MsgState::Recovered`] message: if it decompresses and reads
    /// as a message (and its MID is not already in the mailbox), it gets
    /// its MID and list fields back and becomes a draft (the operator then
    /// decides: send it, or delete it). A damaged one stays recovered.
    pub fn recover(
        &mut self,
        slot: usize,
        z: &mut Lzhuf,
        cbuf: &mut [u8],
        out: &mut [u8],
    ) -> Result<(), BoxError> {
        let e = *self.ents.get(slot).ok_or(BoxError::BadSlot)?;
        if e.state() != MsgState::Recovered {
            return Err(BoxError::BadSlot);
        }
        let n = e.csize() as usize;
        let dst = cbuf.get_mut(..n).ok_or(BoxError::TooBig)?;
        read_exact(&mut self.fs, &slot_name(slot), 0, dst)?;
        let c = cbuf.get(..n).ok_or(BoxError::Data)?;
        let (_, size) = lzhuf::header(c).ok_or(BoxError::Data)?;
        if size as usize > out.len() {
            return Err(BoxError::TooBig);
        }
        let len = lzhuf::decompress(z, c, out).map_err(|_| BoxError::Data)?;
        let raw = out.get(..len).ok_or(BoxError::Data)?;
        let m = message::parse(raw).map_err(BoxError::Malformed)?;
        if self.find(m.mid()).is_some() {
            return Err(BoxError::Duplicate);
        }
        let seq = self.next_seq();
        self.update(slot, |e| {
            e.set_state(MsgState::Draft);
            put_str(&mut e.b, 2, 4, MID_LEN, m.mid());
            put4(&mut e.b, 16, len as u32);
            put4(&mut e.b, 24, seq);
            e.summarize(&m);
        })
    }

    /// Fill in the list fields (sender, subject, date, precedence) of a
    /// received message from its text. Call after a `Received` event.
    pub fn summarize(
        &mut self,
        slot: usize,
        z: &mut Lzhuf,
        cbuf: &mut [u8],
        out: &mut [u8],
    ) -> Result<(), BoxError> {
        let n = self.read(slot, z, cbuf, out)?;
        let raw = out.get(..n).ok_or(BoxError::Data)?;
        let m = message::parse(raw).map_err(BoxError::Malformed)?;
        let s: &mut Entry = self.ents.get_mut(slot).ok_or(BoxError::BadSlot)?;
        let old = *s;
        s.summarize(&m);
        if let Err(e) = self.commit() {
            if let Some(x) = self.ents.get_mut(slot) {
                *x = old;
            }
            return Err(e);
        }
        Ok(())
    }

    /// The `index`th outbox message in sending order: precedence first
    /// (flash, immediate, priority, routine), then smaller first, then
    /// older first (wl2k-go's order).
    pub fn outbox_slot(&self, index: usize) -> Option<usize> {
        let key = |i: usize| {
            let e = self.ents.get(i)?;
            (e.state() == MsgState::Outbox).then(|| (e.precedence(), e.csize(), e.seq(), i))
        };
        let mut last: Option<(u8, u32, u32, usize)> = None;
        for _ in 0..=index {
            let mut best: Option<(u8, u32, u32, usize)> = None;
            for i in 0..self.ents.len() {
                let Some(k) = key(i) else { continue };
                if last.is_some_and(|l| k <= l) {
                    continue;
                }
                if best.is_none_or(|b| k < b) {
                    best = Some(k);
                }
            }
            last = Some(best?);
        }
        last.map(|l| l.3)
    }

    /// This mailbox as the session's [`Store`], with `password` lending the
    /// account password when a gateway challenges (copy it into the
    /// buffer, return its length; 0 for none). The password is never
    /// written to the card.
    pub fn store<'m, P: PasswordLender>(&'m mut self, password: P) -> BoxStore<'m, 'a, F, P> {
        BoxStore { mb: self, password }
    }
}

enum CopyCheck {
    Missing,
    Bad,
    TooMany,
    Good(u32),
}

fn read_exact<F: CardFs>(
    fs: &mut F,
    name: &[u8],
    off: u32,
    buf: &mut [u8],
) -> Result<(), BoxError> {
    match fs.read(name, off, buf) {
        Ok(n) if n == buf.len() => Ok(()),
        _ => Err(BoxError::Fs),
    }
}

/// Check one index copy by streaming it through the CRC.
fn check_copy<F: CardFs>(fs: &mut F, name: &[u8], cap: usize) -> CopyCheck {
    let Some(len) = fs.size(name) else {
        return CopyCheck::Missing;
    };
    let mut hdr = [0u8; HEADER_LEN];
    if read_exact(fs, name, 0, &mut hdr).is_err() || &hdr[..4] != MAGIC || hdr[4] != VERSION {
        return CopyCheck::Bad;
    }
    let nrec = u16::from_le_bytes([hdr[6], hdr[7]]) as usize;
    if nrec > MAX_SLOTS || len as usize != HEADER_LEN + nrec * ENTRY_LEN {
        return CopyCheck::Bad;
    }
    let mut crc = Crc32::new();
    crc.update(&hdr[..12]);
    let mut rec = [0u8; ENTRY_LEN];
    let mut used_beyond = false;
    for i in 0..nrec {
        if read_exact(fs, name, (HEADER_LEN + i * ENTRY_LEN) as u32, &mut rec).is_err() {
            return CopyCheck::Bad;
        }
        crc.update(&rec);
        if i >= cap && rec[0] != 0 {
            used_beyond = true;
        }
    }
    if crc.value() != get4(&hdr, 12) {
        return CopyCheck::Bad;
    }
    if used_beyond {
        return CopyCheck::TooMany;
    }
    CopyCheck::Good(get4(&hdr, 8))
}

/// Lends the account password of `call` for one secure login: copy it
/// into `out`, return its length (0: none). Any closure of that shape is
/// one.
pub trait PasswordLender {
    fn lend(&mut self, call: &[u8], out: &mut [u8]) -> usize;
}

impl<T: FnMut(&[u8], &mut [u8]) -> usize> PasswordLender for T {
    fn lend(&mut self, call: &[u8], out: &mut [u8]) -> usize {
        self(call, out)
    }
}

/// A [`Mailbox`] as the B2F session's [`Store`].
pub struct BoxStore<'m, 'a, F: CardFs, P> {
    mb: &'m mut Mailbox<'a, F>,
    password: P,
}

impl<F: CardFs, P: PasswordLender> Store for BoxStore<'_, '_, F, P> {
    fn outbox_len(&mut self) -> usize {
        self.mb.count(MsgState::Outbox)
    }

    fn outbox_info(&mut self, index: usize) -> Option<OutInfo> {
        let e = self.mb.ents.get(self.mb.outbox_slot(index)?)?;
        Some(OutInfo::new(e.mid(), e.size(), e.csize(), e.subject()))
    }

    fn outbox_read(&mut self, mid: &[u8], offset: u32, buf: &mut [u8]) -> usize {
        let Some(slot) = self.mb.find(mid) else {
            return 0;
        };
        let Some(e) = self.mb.ents.get(slot) else {
            return 0;
        };
        let left = e.csize().saturating_sub(offset) as usize;
        let want = buf.len().min(left);
        let Some(dst) = buf.get_mut(..want) else {
            return 0;
        };
        self.mb.fs.read(&slot_name(slot), offset, dst).unwrap_or(0)
    }

    fn outbox_result(&mut self, mid: &[u8], result: Delivery) {
        if result == Delivery::Deferred {
            return;
        }
        if let Some(slot) = self.mb.find(mid) {
            if self.mb.ents.get(slot).map(Entry::state) == Some(MsgState::Outbox) {
                // on a failed commit it stays in the outbox: proposed
                // again next time, and the other side says it has it
                let _ = self.mb.update(slot, |e| e.set_state(MsgState::Sent));
            }
        }
    }

    fn inbox_offer(&mut self, mid: &[u8], size: u32, csize: u32) -> Answer {
        if mid.is_empty() || mid.len() > MID_LEN {
            return Answer::Reject;
        }
        if (csize as usize) < lzhuf::HEADER || csize > self.mb.max_csize {
            return Answer::Defer;
        }
        if let Some(slot) = self.mb.find(mid) {
            let Some(e) = self.mb.ents.get(slot).copied() else {
                return Answer::Defer;
            };
            if e.state() != MsgState::Partial {
                return Answer::Reject;
            }
            let kept = self.mb.fs.size(&slot_name(slot)).unwrap_or(0);
            if e.csize() == csize && e.size() == size && kept > 0 && kept < csize {
                return Answer::Resume(kept);
            }
            // a different message under the same MID, or nothing useful
            // kept: start this slot again
            return match self.mb.update(slot, |e| {
                put4(&mut e.b, 16, size);
                put4(&mut e.b, 20, csize);
            }) {
                Ok(()) => Answer::Accept,
                Err(_) => Answer::Defer,
            };
        }
        let Some(slot) = self.mb.free_slot() else {
            return Answer::Defer;
        };
        let seq = self.mb.next_seq();
        match self.mb.update(slot, |e| {
            *e = Entry::EMPTY;
            e.set_state(MsgState::Partial);
            put_str(&mut e.b, 2, 4, MID_LEN, mid);
            put4(&mut e.b, 16, size);
            put4(&mut e.b, 20, csize);
            put4(&mut e.b, 24, seq);
        }) {
            Ok(()) => Answer::Accept,
            Err(_) => Answer::Defer,
        }
    }

    fn inbox_write(&mut self, mid: &[u8], offset: u32, data: &[u8]) -> bool {
        let Some(slot) = self.mb.find(mid) else {
            return false;
        };
        let Some(e) = self.mb.ents.get(slot) else {
            return false;
        };
        if e.state() != MsgState::Partial {
            return false;
        }
        let end = offset as u64 + data.len() as u64;
        if end > e.csize() as u64 {
            return false;
        }
        self.mb.fs.write(&slot_name(slot), offset, data).is_ok()
    }

    fn inbox_read(&mut self, mid: &[u8], offset: u32, buf: &mut [u8]) -> usize {
        let Some(slot) = self.mb.find(mid) else {
            return 0;
        };
        self.mb.fs.read(&slot_name(slot), offset, buf).unwrap_or(0)
    }

    fn inbox_done(&mut self, mid: &[u8], ok: bool) {
        let Some(slot) = self.mb.find(mid) else {
            return;
        };
        if self.mb.ents.get(slot).map(Entry::state) != Some(MsgState::Partial) {
            return;
        }
        if ok {
            let seq = self.mb.next_seq();
            // on a failed commit it stays Partial; the next offer starts it
            // again (the kept length is then the whole message)
            let _ = self.mb.update(slot, |e| {
                e.set_state(MsgState::Unread);
                put4(&mut e.b, 24, seq);
            });
        } else if self.mb.update(slot, |e| *e = Entry::EMPTY).is_ok() {
            let _ = self.mb.fs.remove(&slot_name(slot));
        }
    }

    fn password(&mut self, call: &[u8], out: &mut [u8]) -> usize {
        self.password.lend(call, out).min(out.len())
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn names_are_8_3() {
        assert_eq!(&slot_name(0), b"MSG000.B2");
        assert_eq!(&slot_name(42), b"MSG042.B2");
        assert_eq!(&slot_name(999), b"MSG999.B2");
        for n in INDEX_NAMES {
            let (base, ext) = n.split_at(5);
            assert!(base.len() <= 8 && ext.len() <= 4);
        }
    }

    #[test]
    fn entry_is_plain_bytes() {
        assert_eq!(core::mem::size_of::<Entry>(), ENTRY_LEN);
        assert_eq!(core::mem::align_of::<Entry>(), 1);
        assert!(Entry::EMPTY.sane());
    }
}
