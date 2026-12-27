//! The update planner: a state machine that decides, step by step, what
//! the firmware does on the card, and checks every downloaded byte. It
//! never touches the network or the card itself: the firmware asks
//! [`Planner::next`] for the next [`Action`], carries it out, and reports
//! back ([`Planner::done`], or [`Planner::data`] / [`Planner::file_end`]
//! / [`Planner::download_failed`] while downloading).
//!
//! The rules (docs/UPDATE_MANIFEST.md, "Install"):
//! - a manifest is only used if its signature is by a trusted key;
//! - nothing starts without the operator's touch ([`Planner::start`]),
//!   and never on low battery or while transmitting;
//! - every file is downloaded to a temporary name and checked (size and
//!   SHA-256) as it arrives; one bad, short or long file and every
//!   temporary file is deleted at once and nothing is installed;
//! - only when every file has passed are they swapped in, each replaced
//!   file kept beside it (`.P..`) to go back to; the signed manifest is
//!   saved first as `PENDING.TXT`, which marks a swap in progress, so a
//!   power cut at any point is undone by [`Planner::recover`] at the next
//!   start;
//! - what each replaced file was (its size and SHA-256, or that there was
//!   none) is written to `KEPT.TXT` before the swap, so there is always a
//!   way back, also from a radio's first online update, and a kept copy is
//!   checked when it is made and before it is put back;
//! - [`Planner::rollback`] puts the kept previous version back. A file that
//!   could not be put back stops it before its bookkeeping: `PENDING.TXT`
//!   stays, and the next start tries again;
//! - [`Planner::recover`] and [`Planner::trial_rollback`], which run
//!   without the operator, leave alone a file the owner put on the card
//!   by hand.

use crate::manifest::{
    self, Channel, Entry, Manifest, MfError, MAX_FILES, MAX_KEYS, MODEL_MAX, PATH_MAX,
};
use core::mem::MaybeUninit;
use core::ptr::addr_of_mut;
use webptt::sha256::Sha256;

/// The signed manifest of an install in progress (the "swap" marker).
pub const PENDING: &[u8] = b"SHACKBOX/UPDATE/PENDING.TXT";
/// The signed manifest of the installed release.
pub const INSTALLED: &[u8] = b"SHACKBOX/UPDATE/INSTALLD.TXT";
/// The signed manifest of the release kept to go back to.
pub const PREVIOUS: &[u8] = b"SHACKBOX/UPDATE/PREVIOUS.TXT";
/// The signed manifest of a core-program install (APP.BIN / DSPPROG.BIN)
/// that is on trial: written as the swap commits and present until the
/// new build confirms a good start ([`Planner::confirm`]) or is put back
/// ([`Planner::rollback`] / [`Planner::recover`]). While it is on the
/// card the new build is live but not yet trusted (H1): the firmware
/// confirms it after a clean start, or reverts to the kept old version if
/// the new build does not start well.
pub const TRIAL: &[u8] = b"SHACKBOX/UPDATE/TRIAL.TXT";
/// The firmware's count of the trial's starts that did not end well. The
/// planner only deletes it, together with [`TRIAL`].
pub const TRYCOUNT: &[u8] = b"SHACKBOX/UPDATE/TRYCOUNT.TXT";
/// What the files were that an install replaced ([`Planner::kept_text`]):
/// written before the swap, read again to go back.
pub const KEPT: &[u8] = b"SHACKBOX/UPDATE/KEPT.TXT";
/// A cut update was undone, but a file of the new version may be left
/// ([`Reason::Leftover`]): there before PENDING goes, so that no cut loses it.
/// Its text says nothing; the firmware deletes it once an install or a way
/// back has worked.
pub const MIXED: &[u8] = b"SHACKBOX/UPDATE/MIXED.TXT";
/// Longest `KEPT.TXT`.
pub const KEPT_MAX: usize = 5120;
/// The way back's bookkeeping step that deletes KEPT, the last one: the only
/// one whose failure is harmless.
const RB_KEPT: usize = 5;
const KEPT_MAGIC: &[u8] = b"SBXKEPT 1 ";

/// Seconds between automatic checks (when the setting is ON).
pub const AUTO_EVERY_S: u32 = 24 * 60 * 60;

/// The radio's state that may stop an update.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Cond {
    /// The battery (or supply) is high enough for a whole install.
    pub battery_ok: bool,
    /// The radio is transmitting.
    pub transmitting: bool,
}

impl Cond {
    fn refusal(self) -> Option<Reason> {
        if self.transmitting {
            Some(Reason::Transmitting)
        } else if !self.battery_ok {
            Some(Reason::LowBattery)
        } else {
            None
        }
    }
}

/// What the operator agreed to on the offer screen.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Consent {
    /// Install a release that is older than, or the same as, the one
    /// running.
    pub older_or_same: bool,
    /// Install a release from the other channel (beta / release).
    pub other_channel: bool,
}

/// How an offered release compares with the one installed.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Verdict {
    /// Newer, same channel: may be installed with a touch.
    Newer,
    /// The same release: a reinstall needs `Consent::older_or_same`.
    Same,
    /// Older: needs `Consent::older_or_same`.
    Older,
    /// Newer or not, from the other channel: needs `Consent::other_channel`
    /// (and `older_or_same` if it is not newer).
    OtherChannel,
    /// The installed release is below the manifest's `min-seq`: refused,
    /// whatever the operator says (an intermediate release is needed).
    TooOld,
}

/// Why an update stopped or was refused.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Reason {
    None,
    /// A file's SHA-256 did not match.
    BadHash,
    /// A file was longer than the manifest says.
    TooLong,
    /// A download was cut off (shorter than the manifest says, or the
    /// connection ended).
    Cut,
    LowBattery,
    Transmitting,
    /// A card action failed.
    CardError,
    /// The operator stopped it.
    Aborted,
    /// Rollback: a kept file is missing or damaged, so the previous
    /// version cannot be put back whole; nothing was changed.
    NotRestorable,
    /// Recovery, done: but nothing on the card said what the files were, and
    /// a file of the new release is still there (a new app or map, say).
    Leftover,
    /// APP.BIN or DSPPROG.BIN on the card is not the update's: the owner
    /// copied another there by hand. The update's marks were dropped and
    /// the files left as they are.
    Replaced,
}

/// Why a call was refused.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum PlanError {
    /// The manifest was refused (nothing was downloaded).
    Manifest(MfError),
    /// Another update, rollback or recovery is under way.
    Busy,
    /// No release is on offer.
    NoOffer,
    /// See [`Verdict::TooOld`].
    TooOld,
    /// The manifest is for another radio model (M1): refused, nothing
    /// downloaded.
    WrongModel,
    /// Older or same release, and the operator did not agree to it.
    NeedsOlderConsent,
    /// Other channel, and the operator did not agree to it.
    NeedsChannelConsent,
    LowBattery,
    Transmitting,
    /// Rollback: there is no previous release on the card to go back to.
    NothingToRollBack,
    /// The call does not fit what the planner is waiting for.
    Unexpected,
}

/// Where the planner stands.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum State {
    Idle,
    /// A release is on offer, waiting for the operator.
    Offer,
    /// Working: call [`Planner::next`].
    Busy,
    /// Stopped with nothing installed ([`Planner::reason`] says why); the
    /// offer stands, [`Planner::start`] retries.
    Failed,
    /// Installed (or rolled back); the radio was asked to restart.
    Done,
    /// The planner put the old version back after a failed swap; nothing
    /// new is installed. [`Planner::reason`] says why.
    RolledBack,
    /// A card action failed while putting files back: the card may hold a
    /// mix of versions, each file whole. `PENDING` stays, so the next
    /// start's [`Planner::recover`] tries again; if that keeps failing the
    /// operator must copy the card with a card reader (stock firmware
    /// still starts: hold POWER).
    Broken,
}

/// What the firmware should do next.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Kind {
    /// Nothing to do (see [`Planner::state`]).
    None,
    /// Download file `index` of the manifest (`size` bytes) and write it
    /// to `path` (replacing any file of that name), feeding every byte to
    /// [`Planner::data`] and ending with [`Planner::file_end`] or
    /// [`Planner::download_failed`]. The URL is the firmware's business.
    Download,
    /// Delete `path` if it is there; done(true) also when it was not.
    Delete,
    /// Delete `path2` if it is there, then rename `path` to `path2`;
    /// done(false) if `path` is missing or anything fails.
    Rename,
    /// As `Rename` when `path` is there; when it is not, nothing, and
    /// done(true).
    MoveIfExists,
    /// Answer done(true) if `path` is there, done(false) if not.
    Exists,
    /// Re-read file `index` from the card at `path` (`size` bytes) and feed
    /// every byte to [`Planner::verify_data`], then [`Planner::verify_end`]
    /// (or [`Planner::verify_failed`] on a card error). The planner checks
    /// the bytes that actually landed on the card against the signed
    /// manifest's SHA-256 (H2): a card that stored wrong or short data
    /// (a fake-capacity card, a FAT write-back fault) is caught here even
    /// though the download's own hash of the received bytes passed.
    Verify,
    /// Write the exact manifest bytes given to [`Planner::offer`] to
    /// `path` (replacing it) and flush the card before done(true): it is
    /// the marker a power cut is recovered from.
    SavePending,
    /// Restart the radio (after done(true) or at once).
    Restart,
    /// Read the file at `path`, whatever its size, and feed every byte to
    /// [`Planner::verify_data`], then [`Planner::verify_end`];
    /// [`Planner::verify_missing`] if there is no such file, or
    /// [`Planner::verify_failed`] if it cannot be read.
    Hash,
    /// Answer done(true) if the file at `path` was written by the updater
    /// itself (the date and time it gives its files), done(false) if by
    /// anybody else, or [`Planner::verify_failed`] if that cannot be read.
    Ours,
    /// Write [`Planner::kept_text`] to `path` (replacing it) and flush.
    SaveKept,
    /// Copy `path` to `path2`, replacing it in one step; `path` stays.
    /// done(false) if `path` is missing or anything fails (`path2` is then
    /// as it was).
    Copy,
}

/// One card action. Paths are card paths, `/` between folders.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Action {
    pub kind: Kind,
    path: [u8; PATH_MAX],
    plen: u8,
    path2: [u8; PATH_MAX],
    plen2: u8,
    /// File index (Download).
    pub index: u8,
    /// Expected size (Download).
    pub size: u32,
}

impl Action {
    const NONE: Action = Action {
        kind: Kind::None,
        path: [0; PATH_MAX],
        plen: 0,
        path2: [0; PATH_MAX],
        plen2: 0,
        index: 0,
        size: 0,
    };

    fn new(kind: Kind, a: &[u8], b: &[u8]) -> Action {
        let mut x = Action {
            kind,
            ..Action::NONE
        };
        if let Some(d) = x.path.get_mut(..a.len()) {
            d.copy_from_slice(a);
            x.plen = a.len() as u8;
        }
        if let Some(d) = x.path2.get_mut(..b.len()) {
            d.copy_from_slice(b);
            x.plen2 = b.len() as u8;
        }
        x
    }

    pub fn path(&self) -> &[u8] {
        self.path.get(..usize::from(self.plen)).unwrap_or(&[])
    }

    pub fn path2(&self) -> &[u8] {
        self.path2.get(..usize::from(self.plen2)).unwrap_or(&[])
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum Phase {
    Download,
    /// Re-read every downloaded temporary file from the card and check its
    /// SHA-256 before the swap (H2); a mismatch cleans up, nothing installed.
    VerifyNew,
    /// Delete every temporary file and PENDING, then Failed.
    Cleanup,
    /// Delete PREVIOUS and the old kept files, note what each file about to
    /// be replaced is (KEPT), then save PENDING.
    PreSwap,
    Swap,
    Commit,
    /// Re-read every installed file from the card and check its SHA-256
    /// after the swap (H2); a mismatch rolls back to the old version.
    VerifyInst,
    /// Rollback: check every kept file is there and whole.
    RbCheck,
    /// Rollback: INSTALLED becomes PENDING (the marker).
    RbMark,
    /// Without the operator: did the owner replace a core file by hand?
    Owner,
    /// Put the kept files back.
    Rollback,
    /// The owner did: drop the marks, leave the files.
    Drop,
    /// Are the core files on the card those of the release on trial?
    Trial,
    /// The new build started well: delete the TRIAL marker, keep the new
    /// release (and the kept old one for a manual GO BACK).
    Confirm,
    Restart,
    Stopped,
}

/// Where the work on one file stands, in the phases that read before they
/// decide.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum Sub {
    /// Read the file in place.
    Live,
    /// The file in place is not one we know: whose is it?
    Ours,
    /// Read the kept copy.
    Kept,
    /// Put the kept copy back.
    Put,
    /// Read what was put back.
    After,
    /// Delete the kept copy: the file is back.
    DropKept,
    /// The old release had no such file: delete it.
    Remove,
}

/// What a file was before the install.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum Old {
    /// Not known (no KEPT and no earlier manifest).
    Unknown,
    /// There was none.
    Absent,
    File {
        size: u32,
        sha: [u8; 32],
    },
}

/// What a [`Kind::Hash`] found.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum Seen {
    Missing,
    Unreadable,
    File { size: u32, sha: [u8; 32] },
}

fn is_old(seen: Seen, old: Old) -> bool {
    match (seen, old) {
        (Seen::Missing, Old::Absent) => true,
        (Seen::File { size, sha }, Old::File { size: s, sha: h }) => size == s && sha == h,
        _ => false,
    }
}

fn is_new(seen: Seen, e: &Entry) -> bool {
    matches!(seen, Seen::File { size, sha } if size == e.size && sha == e.sha256)
}

enum Step {
    Act(Action),
    Skip,
    End,
}

/// The planner. About 7 KB; one per radio, used from one task.
pub struct Planner {
    keys: [[u8; 32]; MAX_KEYS],
    nkeys: usize,
    model: [u8; MODEL_MAX],
    model_len: usize,
    installed_seq: u32,
    channel: Channel,
    auto: bool,
    last_check: Option<u32>,
    state: State,
    reason: Reason,
    phase: Phase,
    step: usize,
    out: bool,
    /// The release on offer / being installed / being taken out.
    new: Option<Manifest>,
    verdict: Verdict,
    /// The release to go back to, when known.
    base: Option<Manifest>,
    /// Rollback ends with a restart (operator rollback, recovery).
    restart_after: bool,
    /// The operator did not ask: a file the owner put there by hand stays.
    keep_owner: bool,
    /// INSTALLED is on the card (recovery).
    have_installed: bool,
    /// Recovery (true) or a trial (false) drops its marks (Phase::Drop).
    drop_all: bool,
    sub: Sub,
    /// The file in place is the new release's, whole.
    live_new: bool,
    /// This file's kept copy cannot be used.
    kept_bad: bool,
    /// Putting back: a kept app or map could not be read.
    unread: bool,
    /// Recovery with no word of what the files were: one of the new
    /// release is still there, and may not belong.
    mixed: bool,
    /// KEPT is this install's: a cleanup deletes it.
    kept_ours: bool,
    /// SHA-256 of `new`'s manifest: what KEPT is tied to.
    id: [u8; 32],
    /// What the files of `new` were before it.
    old: [Old; MAX_FILES],
    /// A KEPT text read by [`Planner::set_kept`]: whose, and how many files.
    kept_id: Option<[u8; 32]>,
    kept_n: usize,
    got: u32,
    done_bytes: u64,
    hash: Sha256,
}

fn file_at(m: &Option<Manifest>, i: usize) -> Option<&Entry> {
    m.as_ref().and_then(|m| m.files().get(i))
}

/// Text put together in a caller's buffer; `ok` false once it did not fit.
struct Out<'a> {
    buf: &'a mut [u8],
    n: usize,
    ok: bool,
}

impl Out<'_> {
    fn put(&mut self, b: &[u8]) {
        match self.buf.get_mut(self.n..self.n + b.len()) {
            Some(d) => {
                d.copy_from_slice(b);
                self.n += b.len();
            }
            None => self.ok = false,
        }
    }

    fn hex(&mut self, b: &[u8; 32]) {
        const D: &[u8; 16] = b"0123456789abcdef";
        for x in b {
            let hi = D.get(usize::from(x >> 4)).copied().unwrap_or(b'0');
            let lo = D.get(usize::from(x & 15)).copied().unwrap_or(b'0');
            self.put(&[hi, lo]);
        }
    }

    fn num(&mut self, mut v: u32) {
        let mut d = [0u8; 10];
        let mut i = d.len();
        loop {
            i -= 1;
            if let Some(x) = d.get_mut(i) {
                *x = b'0' + (v % 10) as u8;
            }
            v /= 10;
            if v == 0 {
                break;
            }
        }
        self.put(d.get(i..).unwrap_or(&[]));
    }
}

fn unhex(s: &[u8]) -> Option<[u8; 32]> {
    let digit = |c: u8| match c {
        b'0'..=b'9' => Some(c - b'0'),
        b'a'..=b'f' => Some(c - b'a' + 10),
        _ => None,
    };
    let mut o = [0u8; 32];
    if s.len() != 64 {
        return None;
    }
    for (d, p) in o.iter_mut().zip(s.chunks_exact(2)) {
        *d = (digit(*p.first()?)? << 4) | digit(*p.get(1)?)?;
    }
    Some(o)
}

fn unnum(s: &[u8]) -> Option<u32> {
    if s.is_empty() || s.len() > 10 {
        return None;
    }
    s.iter().try_fold(0u32, |v, &c| {
        if c.is_ascii_digit() {
            v.checked_mul(10)?.checked_add(u32::from(c - b'0'))
        } else {
            None
        }
    })
}

/// Read a KEPT text: the manifest it belongs to, and its files into `old`
/// (their number returned). Its last line is the SHA-256 of all before it,
/// so a cut or damaged one is refused.
fn parse_kept(b: &[u8], old: &mut [Old; MAX_FILES]) -> Option<([u8; 32], usize)> {
    let at = b.len().checked_sub(4 + 64 + 1)?;
    let (head, tail) = (b.get(..at)?, b.get(at..)?);
    if !tail.starts_with(b"sum ") || !tail.ends_with(b"\n") || !head.ends_with(b"\n") {
        return None;
    }
    let mut h = Sha256::new();
    h.update(head);
    if h.finish() != unhex(tail.get(4..68)?)? {
        return None;
    }
    let mut lines = head.get(..head.len() - 1)?.split(|&c| c == b'\n');
    let id = unhex(lines.next()?.strip_prefix(KEPT_MAGIC)?)?;
    let mut n = 0;
    for l in lines {
        let d = old.get_mut(n)?;
        *d = if l == b"-" {
            Old::Absent
        } else {
            let sp = l.iter().position(|&c| c == b' ')?;
            Old::File {
                size: unnum(l.get(..sp)?)?,
                sha: unhex(l.get(sp + 1..)?)?,
            }
        };
        n += 1;
    }
    Some((id, n))
}

fn sha(b: &[u8]) -> [u8; 32] {
    let mut h = Sha256::new();
    h.update(b);
    h.finish()
}

impl Planner {
    /// `keys`: the trusted release public keys built into the firmware
    /// (at most [`MAX_KEYS`]); `model`: this build's radio model (e.g.
    /// `IC-705`), so a release signed for another model is refused (M1); a
    /// name longer than [`MODEL_MAX`] is no model, so nothing is accepted;
    /// `installed_seq` and `channel`: the running release; `auto_check`:
    /// the SET switch for a daily check (OFF by default).
    pub fn new(
        keys: &[[u8; 32]],
        model: &[u8],
        installed_seq: u32,
        channel: Channel,
        auto_check: bool,
    ) -> Self {
        let mut slot = MaybeUninit::uninit();
        Self::init_in(&mut slot, keys, model, installed_seq, channel, auto_check);
        // SAFETY: init_in writes every field.
        unsafe { slot.assume_init() }
    }

    /// Make the same planner as `new` in `slot`, in place: about 7 KB, more
    /// than a small task's stack has left, so the firmware's is never built
    /// on one (its remote task's 8 KB overflowed so, 2026-12-25).
    pub fn init_in<'a>(
        slot: &'a mut MaybeUninit<Self>,
        keys: &[[u8; 32]],
        model: &[u8],
        installed_seq: u32,
        channel: Channel,
        auto_check: bool,
    ) -> &'a mut Self {
        let mut md = [0u8; MODEL_MAX];
        let mlen = if model.len() > MODEL_MAX {
            0 // refused, never cut to another model's name: no manifest has an empty one
        } else {
            model.len()
        };
        if let (Some(d), Some(s)) = (md.get_mut(..mlen), model.get(..mlen)) {
            d.copy_from_slice(s);
        }
        let p = slot.as_mut_ptr();
        // SAFETY: p points at the slot's memory, aligned for Self; every
        // field (`every_field` names them all; arrays one element at a
        // time) is written once through raw pointers, so the whole value is
        // initialised before assume_init_mut.
        unsafe {
            let dst = addr_of_mut!((*p).keys).cast::<[u8; 32]>();
            for i in 0..MAX_KEYS {
                dst.add(i).write(keys.get(i).copied().unwrap_or([0; 32]));
            }
            addr_of_mut!((*p).nkeys).write(keys.len().min(MAX_KEYS));
            addr_of_mut!((*p).model).write(md);
            addr_of_mut!((*p).model_len).write(mlen);
            addr_of_mut!((*p).installed_seq).write(installed_seq);
            addr_of_mut!((*p).channel).write(channel);
            addr_of_mut!((*p).auto).write(auto_check);
            addr_of_mut!((*p).last_check).write(None);
            addr_of_mut!((*p).state).write(State::Idle);
            addr_of_mut!((*p).reason).write(Reason::None);
            addr_of_mut!((*p).phase).write(Phase::Stopped);
            addr_of_mut!((*p).step).write(0);
            addr_of_mut!((*p).out).write(false);
            addr_of_mut!((*p).new).write(None);
            addr_of_mut!((*p).verdict).write(Verdict::Newer);
            addr_of_mut!((*p).base).write(None);
            addr_of_mut!((*p).restart_after).write(false);
            addr_of_mut!((*p).keep_owner).write(false);
            addr_of_mut!((*p).have_installed).write(false);
            addr_of_mut!((*p).drop_all).write(false);
            addr_of_mut!((*p).sub).write(Sub::Live);
            addr_of_mut!((*p).live_new).write(false);
            addr_of_mut!((*p).kept_bad).write(false);
            addr_of_mut!((*p).unread).write(false);
            addr_of_mut!((*p).mixed).write(false);
            addr_of_mut!((*p).kept_ours).write(false);
            addr_of_mut!((*p).id).write([0; 32]);
            let old = addr_of_mut!((*p).old).cast::<Old>();
            for i in 0..MAX_FILES {
                old.add(i).write(Old::Unknown);
            }
            addr_of_mut!((*p).kept_id).write(None);
            addr_of_mut!((*p).kept_n).write(0);
            addr_of_mut!((*p).got).write(0);
            addr_of_mut!((*p).done_bytes).write(0);
            addr_of_mut!((*p).hash).write(Sha256::new());
            slot.assume_init_mut()
        }
    }

    /// Does not compile when a field is added: then write it in `init_in`
    /// too.
    #[allow(dead_code)]
    fn every_field(self) {
        let Planner {
            keys: _,
            nkeys: _,
            model: _,
            model_len: _,
            installed_seq: _,
            channel: _,
            auto: _,
            last_check: _,
            state: _,
            reason: _,
            phase: _,
            step: _,
            out: _,
            new: _,
            verdict: _,
            base: _,
            restart_after: _,
            keep_owner: _,
            have_installed: _,
            drop_all: _,
            sub: _,
            live_new: _,
            kept_bad: _,
            unread: _,
            mixed: _,
            kept_ours: _,
            id: _,
            old: _,
            kept_id: _,
            kept_n: _,
            got: _,
            done_bytes: _,
            hash: _,
        } = self;
    }

    fn keys(&self) -> &[[u8; 32]] {
        self.keys.get(..self.nkeys).unwrap_or(&[])
    }

    /// `base` read where it lies; `None` (and false) without a good one.
    fn read_base(&mut self, b: Option<&[u8]>) -> bool {
        let keys = self.keys.get(..self.nkeys).unwrap_or(&[]);
        match b {
            Some(b) => manifest::read_slot(b, keys, &mut self.base).is_ok(),
            None => {
                self.base = None;
                false
            }
        }
    }

    fn model(&self) -> &[u8] {
        self.model.get(..self.model_len).unwrap_or(&[])
    }

    pub fn state(&self) -> State {
        self.state
    }

    pub fn reason(&self) -> Reason {
        self.reason
    }

    pub fn verdict(&self) -> Verdict {
        self.verdict
    }

    /// The release on offer (or being installed).
    pub fn offered(&self) -> Option<&Manifest> {
        self.new.as_ref()
    }

    /// Bytes checked so far and in all, while downloading.
    pub fn progress(&self) -> (u64, u64) {
        (
            self.done_bytes + u64::from(self.got),
            self.new.as_ref().map_or(0, Manifest::total),
        )
    }

    pub fn set_auto_check(&mut self, on: bool) {
        self.auto = on;
    }

    /// Is an automatic check due (setting ON and a day since the last
    /// check)? `now_s` is any seconds clock (it may wrap). A check the
    /// operator asks for needs no permission.
    pub fn check_due(&self, now_s: u32) -> bool {
        self.auto
            && !matches!(self.state, State::Busy)
            && self
                .last_check
                .is_none_or(|t| now_s.wrapping_sub(t) >= AUTO_EVERY_S)
    }

    fn idle(&self) -> bool {
        !matches!(self.state, State::Busy)
    }

    /// A manifest fetched from the update server. `installed`: the signed
    /// manifest of the running release from the card (`INSTALLED`), if
    /// any, so a failed swap can remove files the old release did not
    /// have. The signature is checked before anything else; nothing is
    /// downloaded here.
    pub fn offer(
        &mut self,
        bytes: &[u8],
        installed: Option<&[u8]>,
        now_s: u32,
    ) -> Result<Verdict, PlanError> {
        if !self.idle() {
            return Err(PlanError::Busy);
        }
        self.last_check = Some(now_s);
        let mut m = Manifest::EMPTY;
        manifest::read_to(bytes, self.keys(), &mut m).map_err(PlanError::Manifest)?;
        // The model is signed, so a release for another radio cannot be
        // offered here, whatever the network does (M1).
        if m.model() != self.model() {
            return Err(PlanError::WrongModel);
        }
        let verdict = if self.installed_seq < m.min_seq {
            Verdict::TooOld
        } else if m.channel != self.channel {
            Verdict::OtherChannel
        } else if m.seq > self.installed_seq {
            Verdict::Newer
        } else if m.seq == self.installed_seq {
            Verdict::Same
        } else {
            Verdict::Older
        };
        self.read_base(installed);
        manifest::put(&mut self.new, &m);
        self.id = sha(bytes);
        self.verdict = verdict;
        self.state = State::Offer;
        self.reason = Reason::None;
        self.phase = Phase::Stopped;
        Ok(verdict)
    }

    /// The operator touched INSTALL (or RETRY after a failure).
    pub fn start(&mut self, cond: Cond, consent: Consent) -> Result<(), PlanError> {
        if !matches!(self.state, State::Offer | State::Failed) {
            return Err(if self.state == State::Busy {
                PlanError::Busy
            } else {
                PlanError::NoOffer
            });
        }
        let Some(m) = self.new.as_ref() else {
            return Err(PlanError::NoOffer);
        };
        if cond.transmitting {
            return Err(PlanError::Transmitting);
        }
        if !cond.battery_ok {
            return Err(PlanError::LowBattery);
        }
        if self.verdict == Verdict::TooOld {
            return Err(PlanError::TooOld);
        }
        if m.channel != self.channel && !consent.other_channel {
            return Err(PlanError::NeedsChannelConsent);
        }
        if m.seq <= self.installed_seq && !consent.older_or_same {
            return Err(PlanError::NeedsOlderConsent);
        }
        self.state = State::Busy;
        self.reason = Reason::None;
        self.kept_ours = false;
        self.begin(Phase::Download);
        self.done_bytes = 0;
        self.got = 0;
        self.hash = Sha256::new();
        Ok(())
    }

    /// The operator stopped the download. Refused once the swap has begun
    /// (it is short, and stopping it half way is what must not happen).
    pub fn abort(&mut self) -> Result<(), PlanError> {
        if self.state != State::Busy || self.phase != Phase::Download {
            return Err(PlanError::Unexpected);
        }
        self.cleanup(Reason::Aborted);
        Ok(())
    }

    fn begin(&mut self, p: Phase) {
        self.phase = p;
        self.step = 0;
        self.unread = false;
        self.out = false;
        self.first_sub();
    }

    /// The next file (or bookkeeping step) of the phase.
    fn next_step(&mut self) {
        self.step += 1;
        if self.phase == Phase::Rollback && self.step == self.n() && self.unread {
            // Before the bookkeeping: the next start reads it again.
            return self.stop(State::Broken, Reason::CardError);
        }
        self.first_sub();
    }

    fn first_sub(&mut self) {
        self.sub = if self.phase == Phase::RbCheck {
            Sub::Kept
        } else {
            Sub::Live
        };
        self.live_new = false;
        self.kept_bad = false;
        self.got = 0;
        self.hash = Sha256::new();
    }

    fn go(&mut self, s: Sub) {
        self.sub = s;
        self.got = 0;
        self.hash = Sha256::new();
    }

    /// Stop with nothing (more) done.
    fn stop(&mut self, st: State, why: Reason) {
        self.state = st;
        self.reason = why;
        self.begin(Phase::Stopped);
    }

    fn old_at(&self, i: usize) -> Old {
        self.old.get(i).copied().unwrap_or(Old::Unknown)
    }

    fn core_at(&self, i: usize) -> bool {
        file_at(&self.new, i).is_some_and(Entry::is_core)
    }

    /// What KEPT.TXT must hold for the install under way, into `out`: its
    /// length, or None (it does not fit).
    ///
    /// `SBXKEPT 1 <SHA-256 of the manifest>`, then a line for each of its
    /// files in order, `<size> <SHA-256>` of the file it replaced or `-`
    /// for none, then `sum <SHA-256 of all before this line>`.
    pub fn kept_text(&self, out: &mut [u8]) -> Option<usize> {
        let mut o = Out {
            buf: out,
            n: 0,
            ok: true,
        };
        o.put(KEPT_MAGIC);
        o.hex(&self.id);
        o.put(b"\n");
        for i in 0..self.n() {
            match self.old_at(i) {
                Old::File { size, sha } => {
                    o.num(size);
                    o.put(b" ");
                    o.hex(&sha);
                    o.put(b"\n");
                }
                Old::Absent => o.put(b"-\n"),
                Old::Unknown => return None,
            }
        }
        let h = sha(o.buf.get(..o.n)?);
        o.put(b"sum ");
        o.hex(&h);
        o.put(b"\n");
        o.ok.then_some(o.n)
    }

    /// The card's KEPT.TXT, before [`Planner::rollback`],
    /// [`Planner::trial_rollback`] or [`Planner::recover`]: false if it is
    /// not a whole one (it is then not used). Used only if it belongs to
    /// the manifest they are given.
    pub fn set_kept(&mut self, text: &[u8]) -> bool {
        self.kept_id = None;
        if !self.idle() {
            return false;
        }
        match parse_kept(text, &mut self.old) {
            Some((id, n)) => {
                self.kept_id = Some(id);
                self.kept_n = n;
                true
            }
            None => false,
        }
    }

    /// What `new`'s files were before it: KEPT's word if it is this
    /// manifest's, else what the earlier manifest says.
    fn know_old(&mut self) {
        let n = self.n();
        let kept = self.kept_id.take() == Some(self.id) && self.kept_n == n;
        if !kept {
            for i in 0..n {
                let o = match (file_at(&self.new, i), self.base.as_ref()) {
                    (Some(e), Some(b)) => match b.find(e.path()) {
                        Some(f) => Old::File {
                            size: f.size,
                            sha: f.sha256,
                        },
                        None => Old::Absent,
                    },
                    _ => Old::Unknown,
                };
                if let Some(d) = self.old.get_mut(i) {
                    *d = o;
                }
            }
        }
    }

    fn cleanup(&mut self, why: Reason) {
        self.reason = why;
        self.begin(Phase::Cleanup);
    }

    fn rollback_in_session(&mut self, why: Reason) {
        // The swap was this session's: what is in place is ours.
        self.reason = why;
        self.restart_after = false;
        self.keep_owner = false;
        self.begin(Phase::Rollback);
    }

    fn n(&self) -> usize {
        self.new.as_ref().map_or(0, |m| m.files().len())
    }

    fn at(&self, phase: Phase, step: usize) -> Step {
        let n = self.n();
        let new = &self.new;
        let tmp = |i: usize| file_at(new, i).map(Entry::temp_path);
        let prv = |i: usize| file_at(new, i).map(Entry::prev_path);
        let cur = |i: usize| file_at(new, i).map(Entry::path);
        let act = |k: Kind, a: Option<([u8; PATH_MAX], usize)>, b: &[u8]| match a {
            Some((p, l)) => Step::Act(Action::new(k, p.get(..l).unwrap_or(&[]), b)),
            None => Step::End,
        };
        let hash = |a: Option<&[u8]>| match a {
            Some(p) => Step::Act(Action::new(Kind::Hash, p, &[])),
            None => Step::End,
        };
        match phase {
            Phase::Download => match (file_at(new, step), tmp(step)) {
                (Some(e), Some((p, l))) => {
                    let mut a = Action::new(Kind::Download, p.get(..l).unwrap_or(&[]), &[]);
                    a.index = step as u8;
                    a.size = e.size;
                    Step::Act(a)
                }
                _ => Step::End,
            },
            Phase::VerifyNew => match (file_at(new, step), tmp(step)) {
                (Some(e), Some((p, l))) => {
                    let mut a = Action::new(Kind::Verify, p.get(..l).unwrap_or(&[]), &[]);
                    a.index = step as u8;
                    a.size = e.size;
                    Step::Act(a)
                }
                _ => Step::End,
            },
            Phase::VerifyInst => match (file_at(new, step), cur(step)) {
                (Some(e), Some(c)) => {
                    let mut a = Action::new(Kind::Verify, c, &[]);
                    a.index = step as u8;
                    a.size = e.size;
                    Step::Act(a)
                }
                _ => Step::End,
            },
            Phase::Cleanup => {
                if step < n {
                    act(Kind::Delete, tmp(step), &[])
                } else if step == n {
                    Step::Act(Action::new(Kind::Delete, PENDING, &[]))
                } else if step == n + 1 && self.kept_ours {
                    Step::Act(Action::new(Kind::Delete, KEPT, &[]))
                } else {
                    Step::End
                }
            }
            Phase::PreSwap => {
                if step == 0 {
                    Step::Act(Action::new(Kind::Delete, PREVIOUS, &[]))
                } else if step == 1 {
                    Step::Act(Action::new(Kind::Delete, KEPT, &[]))
                } else if step < n + 2 {
                    act(Kind::Delete, prv(step - 2), &[])
                } else if step < 2 * n + 2 {
                    hash(cur(step - n - 2))
                } else if step == 2 * n + 2 {
                    Step::Act(Action::new(Kind::SaveKept, KEPT, &[]))
                } else if step == 2 * n + 3 {
                    Step::Act(Action::new(Kind::SavePending, PENDING, &[]))
                } else {
                    Step::End
                }
            }
            Phase::Swap => {
                let i = step / 3;
                if i >= n {
                    return Step::End;
                }
                let (Some(c), Some((p, pl)), Some((t, tl))) = (cur(i), prv(i), tmp(i)) else {
                    return Step::End;
                };
                let kept = p.get(..pl).unwrap_or(&[]);
                match step % 3 {
                    0 => Step::Act(Action::new(Kind::MoveIfExists, c, kept)),
                    // The copy is checked before the file it was made
                    // from goes: it is the only way back.
                    1 if self.old_at(i) == Old::Absent => Step::Skip,
                    1 => hash(Some(kept)),
                    _ => Step::Act(Action::new(Kind::Rename, t.get(..tl).unwrap_or(&[]), c)),
                }
            }
            Phase::Commit => {
                // A core-program install (APP.BIN / DSPPROG.BIN) leaves a
                // TRIAL marker so the new build must prove it starts well;
                // it is written before the final rename, so it is present
                // whenever INSTALLD.TXT is the new release (H1).
                let trial = self.new.as_ref().is_some_and(Manifest::installs_core);
                match step {
                    0 => Step::Act(Action::new(Kind::MoveIfExists, INSTALLED, PREVIOUS)),
                    1 if trial => Step::Act(Action::new(Kind::SavePending, TRIAL, &[])),
                    1 => Step::Skip,
                    2 => Step::Act(Action::new(Kind::Rename, PENDING, INSTALLED)),
                    _ => Step::End,
                }
            }
            Phase::RbCheck => match (cur(step), prv(step)) {
                (Some(c), Some((p, l))) => {
                    // A file the previous release did not have was not kept.
                    if self.old_at(step) == Old::Absent {
                        Step::Skip
                    } else if self.sub == Sub::Live {
                        hash(Some(c))
                    } else {
                        hash(p.get(..l))
                    }
                }
                _ => Step::End,
            },
            Phase::RbMark => match step {
                0 => Step::Act(Action::new(Kind::Rename, INSTALLED, PENDING)),
                _ => Step::End,
            },
            Phase::Owner | Phase::Trial => match cur(step) {
                Some(_) if !self.core_at(step) => Step::Skip,
                // Nothing to tell the owner's file by: as it always was.
                Some(_) if phase == Phase::Owner && self.old_at(step) == Old::Unknown => Step::Skip,
                Some(c) if self.sub == Sub::Ours => Step::Act(Action::new(Kind::Ours, c, &[])),
                c => hash(c),
            },
            Phase::Rollback => {
                if step < n {
                    let (Some(c), Some((p, l))) = (cur(step), prv(step)) else {
                        return Step::End;
                    };
                    let kept = p.get(..l).unwrap_or(&[]);
                    if self.old_at(step) == Old::Unknown && self.sub != Sub::After {
                        return Step::Act(Action::new(Kind::MoveIfExists, kept, c));
                    }
                    match self.sub {
                        Sub::Live | Sub::After => hash(Some(c)),
                        Sub::Ours => Step::Act(Action::new(Kind::Ours, c, &[])),
                        Sub::Kept => hash(Some(kept)),
                        Sub::Put => Step::Act(Action::new(Kind::Copy, kept, c)),
                        Sub::DropKept => Step::Act(Action::new(Kind::Delete, kept, &[])),
                        Sub::Remove => Step::Act(Action::new(Kind::Delete, c, &[])),
                    }
                } else if step < 2 * n {
                    act(Kind::Delete, tmp(step - n), &[])
                } else {
                    // Every file is back. PENDING goes last but for KEPT
                    // (which nothing reads without it): until then a cut
                    // or a failure is done again at the next start.
                    match step - 2 * n {
                        0 => Step::Act(Action::new(Kind::MoveIfExists, PREVIOUS, INSTALLED)),
                        1 => Step::Act(Action::new(Kind::Delete, TRIAL, &[])),
                        2 => Step::Act(Action::new(Kind::Delete, TRYCOUNT, &[])),
                        3 if self.mixed => Step::Act(Action::new(Kind::SavePending, MIXED, &[])),
                        3 => Step::Skip,
                        4 => Step::Act(Action::new(Kind::Delete, PENDING, &[])),
                        RB_KEPT => Step::Act(Action::new(Kind::Delete, KEPT, &[])),
                        _ => Step::End,
                    }
                }
            }
            Phase::Drop => {
                let first = if self.drop_all { n } else { 0 };
                if step < first {
                    return act(Kind::Delete, tmp(step), &[]);
                }
                match step - first {
                    0 => Step::Act(Action::new(Kind::Delete, TRIAL, &[])),
                    1 => Step::Act(Action::new(Kind::Delete, TRYCOUNT, &[])),
                    2 if !self.drop_all => Step::End,
                    // The release installed before is still the one on
                    // record; without a record, PENDING's is the last known
                    // (its KEPT still leads back by hand).
                    2 if self.have_installed => Step::Act(Action::new(Kind::Delete, PENDING, &[])),
                    2 => Step::Act(Action::new(Kind::Rename, PENDING, INSTALLED)),
                    _ => Step::End,
                }
            }
            Phase::Confirm => match step {
                0 => Step::Act(Action::new(Kind::Delete, TRIAL, &[])),
                _ => Step::End,
            },
            Phase::Restart => match step {
                0 => Step::Act(Action::new(Kind::Restart, &[], &[])),
                _ => Step::End,
            },
            Phase::Stopped => Step::End,
        }
    }

    /// The end of a phase.
    fn finish_phase(&mut self, cond: Cond) {
        match self.phase {
            Phase::Download => match cond.refusal() {
                Some(r) => self.cleanup(r),
                None => {
                    // Re-read every temporary file from the card and check
                    // it against the signed manifest before the swap (H2).
                    self.got = 0;
                    self.hash = Sha256::new();
                    self.begin(Phase::VerifyNew);
                }
            },
            Phase::VerifyNew => {
                self.kept_ours = true;
                self.begin(Phase::PreSwap);
            }
            Phase::Cleanup => {
                // A cleared half-saved PENDING (recover) offers nothing.
                self.state = if self.new.is_some() {
                    State::Failed
                } else {
                    State::Idle
                };
                self.begin(Phase::Stopped);
            }
            Phase::PreSwap => self.begin(Phase::Swap),
            // Re-read every installed file from the card and check it
            // against the signed manifest after the swap (H2), while
            // PENDING still marks it: a mismatch, or a power cut here,
            // goes back to the old version.
            Phase::Swap => self.begin(Phase::VerifyInst),
            Phase::VerifyInst => self.begin(Phase::Commit),
            Phase::Commit => {
                self.restart_after = true;
                self.begin(Phase::Restart);
            }
            Phase::RbCheck => self.begin(Phase::RbMark),
            Phase::RbMark | Phase::Owner => self.begin(Phase::Rollback),
            Phase::Trial => self.stop(State::Idle, Reason::None),
            Phase::Drop => self.stop(State::Idle, Reason::Replaced),
            Phase::Rollback => {
                if self.restart_after {
                    if self.mixed {
                        self.reason = Reason::Leftover;
                    }
                    self.begin(Phase::Restart);
                } else {
                    self.state = State::RolledBack;
                    self.begin(Phase::Stopped);
                }
            }
            Phase::Confirm => {
                self.state = State::Idle;
                self.begin(Phase::Stopped);
            }
            Phase::Restart => {
                self.state = State::Done;
                self.begin(Phase::Stopped);
            }
            Phase::Stopped => {}
        }
    }

    /// The next card action. Ask again after each one is reported; while
    /// one is outstanding the same action is returned. `cond` is checked
    /// before and between downloads: low battery or transmitting stops the
    /// update (temporary files deleted, nothing installed).
    pub fn next(&mut self, cond: Cond) -> Action {
        for _ in 0..(4 * MAX_FILES + 16) {
            if self.state != State::Busy {
                return Action::NONE;
            }
            if self.phase == Phase::Download && !self.out {
                if let Some(r) = cond.refusal() {
                    self.cleanup(r);
                }
            }
            match self.at(self.phase, self.step) {
                Step::Act(a) => {
                    self.out = true;
                    return a;
                }
                Step::Skip => self.step += 1,
                Step::End => self.finish_phase(cond),
            }
        }
        Action::NONE
    }

    /// The result of the outstanding action (not a download).
    pub fn done(&mut self, ok: bool) -> Result<(), PlanError> {
        if self.state != State::Busy
            || !self.out
            || self.phase == Phase::Download
            || self.is_verifying()
        {
            return Err(PlanError::Unexpected);
        }
        self.out = false;
        match self.phase {
            // A failed TRIAL delete is harmless: the new release is kept,
            // only the marker lingers, and the next start's trial check
            // deletes it again.
            Phase::Cleanup | Phase::Restart | Phase::Confirm => self.step += 1,
            Phase::PreSwap => {
                if ok {
                    self.step += 1;
                } else {
                    // Nothing swapped yet: delete what was downloaded.
                    self.cleanup(Reason::CardError);
                }
            }
            Phase::Swap | Phase::Commit => {
                if ok {
                    self.step += 1;
                } else {
                    self.rollback_in_session(Reason::CardError);
                }
            }
            Phase::RbMark => {
                if ok {
                    self.step += 1;
                } else {
                    self.stop(State::Idle, Reason::CardError);
                }
            }
            Phase::Owner => {
                if ok {
                    self.next_step();
                } else {
                    self.drop_marks(true);
                }
            }
            Phase::Rollback if self.step < self.n() => self.rollback_done(ok),
            Phase::Rollback => {
                // KEPT left behind is harmless: it is tied to a manifest
                // that is no longer installed.
                if ok || self.step == 2 * self.n() + RB_KEPT {
                    self.next_step();
                } else {
                    self.stop(State::Broken, Reason::CardError);
                }
            }
            Phase::Drop => {
                if ok {
                    self.step += 1;
                } else if self.drop_all {
                    self.stop(State::Broken, Reason::CardError);
                } else {
                    self.stop(State::Idle, Reason::CardError);
                }
            }
            Phase::Download
            | Phase::VerifyNew
            | Phase::VerifyInst
            | Phase::RbCheck
            | Phase::Trial
            | Phase::Stopped => return Err(PlanError::Unexpected),
        }
        Ok(())
    }

    /// The owner replaced a core file by hand: his files stay, the
    /// update's marks go.
    fn drop_marks(&mut self, all: bool) {
        self.drop_all = all;
        self.begin(Phase::Drop);
    }

    /// An action on one file while putting the old release back.
    fn rollback_done(&mut self, ok: bool) {
        if self.sub == Sub::Ours {
            match (ok, self.kept_bad) {
                // Ours, and nothing whole to put in its place.
                (true, true) => self.stop(State::Broken, Reason::CardError),
                (true, false) => self.put_back(),
                (false, _) if self.core_at(self.step) => self.drop_marks(true),
                (false, _) => self.next_step(),
            }
        } else if self.sub == Sub::DropKept {
            // A kept copy left behind is harmless.
            self.next_step();
        } else if !ok {
            // Stop at the first file that could not be put back, before the
            // bookkeeping: PENDING stays, and the next start goes on here.
            self.stop(State::Broken, Reason::CardError);
        } else if self.sub == Sub::Put || self.old_at(self.step) == Old::Unknown {
            self.go(Sub::After);
        } else {
            self.next_step();
        }
    }

    /// The file in place must go: the old one back, or none.
    fn put_back(&mut self) {
        self.go(if self.old_at(self.step) == Old::Absent {
            Sub::Remove
        } else {
            Sub::Kept
        });
    }

    /// What a [`Kind::Hash`] action found.
    fn seen(&mut self, seen: Seen) {
        self.out = false;
        let n = self.n();
        let Some(e) = file_at(
            &self.new,
            match self.phase {
                Phase::PreSwap => self.step.wrapping_sub(n + 2),
                Phase::Swap => self.step / 3,
                _ => self.step,
            },
        )
        .copied() else {
            return self.stop(State::Broken, Reason::CardError);
        };
        let new = is_new(seen, &e);
        match self.phase {
            Phase::PreSwap => {
                let o = match seen {
                    Seen::Missing => Old::Absent,
                    Seen::File { size, sha } => Old::File { size, sha },
                    Seen::Unreadable => return self.cleanup(Reason::CardError),
                };
                if let Some(d) = self.old.get_mut(self.step - n - 2) {
                    *d = o;
                }
                self.next_step();
            }
            Phase::Swap => {
                if is_old(seen, self.old_at(self.step / 3)) {
                    self.next_step();
                } else {
                    self.rollback_in_session(Reason::CardError);
                }
            }
            Phase::RbCheck => {
                if is_old(seen, self.old_at(self.step)) {
                    self.next_step();
                } else if self.sub == Sub::Kept {
                    self.go(Sub::Live); // perhaps never replaced, or back already
                } else {
                    self.stop(State::Idle, Reason::NotRestorable);
                }
            }
            Phase::Trial => match seen {
                _ if new => self.next_step(),
                Seen::Unreadable => self.stop(State::Idle, Reason::CardError),
                _ => self.drop_marks(false),
            },
            Phase::Owner => match seen {
                _ if new || is_old(seen, self.old_at(self.step)) => self.next_step(),
                Seen::Missing => self.next_step(),
                // Not read is not "not ours": the marks stay, and the next
                // start looks again.
                Seen::Unreadable => self.stop(State::Broken, Reason::CardError),
                _ => self.go(Sub::Ours),
            },
            Phase::Rollback => self.rollback_seen(seen, new),
            _ => {}
        }
    }

    fn rollback_seen(&mut self, seen: Seen, new: bool) {
        if self.old_at(self.step) == Old::Unknown {
            if seen == Seen::Unreadable {
                return self.stop(State::Broken, Reason::CardError);
            }
            self.mixed |= new;
            return self.next_step();
        }
        // A file that cannot be read decides nothing about itself. A core
        // file stops here; an app or a map waits for the next start while
        // the rest goes back.
        if seen == Seen::Unreadable
            && (self.sub == Sub::Kept || self.sub == Sub::Live && self.keep_owner)
        {
            if self.core_at(self.step) {
                return self.stop(State::Broken, Reason::CardError);
            }
            self.unread = true;
            return self.next_step();
        }
        let good = is_old(seen, self.old_at(self.step));
        match self.sub {
            Sub::Live => {
                self.live_new = new;
                if good && seen == Seen::Missing {
                    self.next_step();
                } else if good {
                    self.go(Sub::DropKept);
                } else if new || seen == Seen::Missing || !self.keep_owner {
                    self.put_back();
                } else {
                    self.go(Sub::Ours);
                }
            }
            Sub::Kept if good => self.go(Sub::Put),
            Sub::Kept => {
                // No whole copy to put back. The new one stays where it does
                // no harm (an app, a map); a core file must match the
                // rest, unless the owner put it there by hand.
                self.kept_bad = true;
                if self.live_new && !self.core_at(self.step) {
                    self.next_step();
                } else if self.live_new && self.keep_owner {
                    self.go(Sub::Ours);
                } else {
                    self.stop(State::Broken, Reason::CardError);
                }
            }
            _ if good => self.go(Sub::DropKept),
            // What was just put back does not read back: the kept copy is
            // still there for the next start.
            _ => self.stop(State::Broken, Reason::CardError),
        }
    }

    /// Is a download still wanted? False once a byte was refused (too
    /// long, low battery, transmitting): stop sending and call `next`.
    pub fn is_downloading(&self) -> bool {
        self.downloading().is_some()
    }

    fn downloading(&self) -> Option<Entry> {
        if self.state == State::Busy && self.phase == Phase::Download && self.out {
            file_at(&self.new, self.step).copied()
        } else {
            None
        }
    }

    /// Bytes of the file being downloaded, in order. A file longer than
    /// the manifest says, low battery or transmitting stops the update at
    /// once (temporary files deleted, nothing installed).
    pub fn data(&mut self, chunk: &[u8], cond: Cond) -> Result<(), PlanError> {
        let Some(e) = self.downloading() else {
            return Err(PlanError::Unexpected);
        };
        if let Some(r) = cond.refusal() {
            self.fail_download(r);
            return Ok(());
        }
        let len = u32::try_from(chunk.len()).unwrap_or(u32::MAX);
        match self.got.checked_add(len) {
            Some(g) if g <= e.size => {
                self.got = g;
                self.hash.update(chunk);
                Ok(())
            }
            _ => {
                self.fail_download(Reason::TooLong);
                Ok(())
            }
        }
    }

    fn fail_download(&mut self, why: Reason) {
        self.got = 0;
        self.hash = Sha256::new();
        self.cleanup(why);
    }

    /// The file's download ended: its size and SHA-256 are checked now.
    pub fn file_end(&mut self) -> Result<(), PlanError> {
        let Some(e) = self.downloading() else {
            return Err(PlanError::Unexpected);
        };
        if self.got != e.size {
            self.fail_download(Reason::Cut);
            return Ok(());
        }
        let h = core::mem::take(&mut self.hash).finish();
        if !webptt::sha256::same(&h, &e.sha256) {
            self.fail_download(Reason::BadHash);
            return Ok(());
        }
        self.done_bytes += u64::from(self.got);
        self.got = 0;
        self.out = false;
        self.step += 1;
        Ok(())
    }

    /// The connection or the card write failed during a download.
    pub fn download_failed(&mut self) -> Result<(), PlanError> {
        if self.downloading().is_none() {
            return Err(PlanError::Unexpected);
        }
        self.fail_download(Reason::Cut);
        Ok(())
    }

    /// Is a card file still being read for a [`Kind::Verify`] or
    /// [`Kind::Hash`] action? False once a byte was over the expected size:
    /// stop reading and call [`Planner::verify_end`].
    pub fn is_verifying(&self) -> bool {
        self.verifying().is_some() || self.hashing()
    }

    /// The outstanding action is a [`Kind::Hash`].
    fn hashing(&self) -> bool {
        self.state == State::Busy
            && self.out
            && matches!(self.at(self.phase, self.step), Step::Act(a) if a.kind == Kind::Hash)
    }

    fn verifying(&self) -> Option<Entry> {
        if self.state == State::Busy
            && matches!(self.phase, Phase::VerifyNew | Phase::VerifyInst)
            && self.out
        {
            file_at(&self.new, self.step).copied()
        } else {
            None
        }
    }

    /// Bytes read back from the card for a [`Kind::Verify`] or
    /// [`Kind::Hash`] action, in order. More than the manifest says ends a
    /// verify at once as a mismatch (H2).
    pub fn verify_data(&mut self, chunk: &[u8]) -> Result<(), PlanError> {
        let room = match self.verifying() {
            Some(e) => e.size,
            None if self.hashing() => u32::MAX,
            None => return Err(PlanError::Unexpected),
        };
        let len = u32::try_from(chunk.len()).unwrap_or(u32::MAX);
        match self.got.checked_add(len) {
            Some(g) if g <= room => {
                self.got = g;
                self.hash.update(chunk);
                Ok(())
            }
            // (more than 4 GB cannot come from a FAT file)
            _ if self.hashing() => {
                self.seen(Seen::Unreadable);
                Ok(())
            }
            _ => {
                self.fail_verify();
                Ok(())
            }
        }
    }

    /// There is no file at a [`Kind::Hash`] action's path.
    pub fn verify_missing(&mut self) -> Result<(), PlanError> {
        if !self.hashing() {
            return self.verify_failed();
        }
        self.seen(Seen::Missing);
        Ok(())
    }

    /// The card file's read-back ended: its size and SHA-256 are checked
    /// against the signed manifest now. A mismatch keeps the old version
    /// and installs nothing (before the swap) or rolls back (after it).
    pub fn verify_end(&mut self) -> Result<(), PlanError> {
        if self.hashing() {
            let sha = core::mem::take(&mut self.hash).finish();
            self.seen(Seen::File {
                size: self.got,
                sha,
            });
            return Ok(());
        }
        let Some(e) = self.verifying() else {
            return Err(PlanError::Unexpected);
        };
        let h = core::mem::take(&mut self.hash).finish();
        if self.got != e.size || !webptt::sha256::same(&h, &e.sha256) {
            self.fail_verify();
            return Ok(());
        }
        self.got = 0;
        self.hash = Sha256::new();
        self.out = false;
        self.step += 1;
        Ok(())
    }

    /// The card file could not be read for a [`Kind::Verify`] action (the
    /// same as a mismatch), a [`Kind::Hash`] or a [`Kind::Ours`].
    pub fn verify_failed(&mut self) -> Result<(), PlanError> {
        if self.hashing() {
            self.seen(Seen::Unreadable);
            return Ok(());
        }
        if self.state == State::Busy && self.out && self.sub == Sub::Ours {
            // Whose it is cannot be told: change nothing, try next start.
            self.stop(State::Broken, Reason::CardError);
            return Ok(());
        }
        if self.verifying().is_none() {
            return Err(PlanError::Unexpected);
        }
        self.fail_verify();
        Ok(())
    }

    /// A verify mismatch: nothing installed (before the swap) or the old
    /// version put back (after it). Always [`Reason::BadHash`].
    fn fail_verify(&mut self) {
        self.got = 0;
        self.hash = Sha256::new();
        self.out = false;
        if self.phase == Phase::VerifyInst {
            self.rollback_in_session(Reason::BadHash);
        } else {
            self.cleanup(Reason::BadHash);
        }
    }

    /// The operator asked to go back to the previous release. `installed`
    /// is the card's `INSTALLED`, which must verify; `previous` its
    /// `PREVIOUS`, or empty. What the files were comes from KEPT.TXT
    /// ([`Planner::set_kept`]) or else from `previous`, so a radio's first
    /// online update, with no earlier manifest, can be gone back from too.
    /// First every kept file is checked to be there and whole (if one is
    /// not, nothing changes), then the kept files are put back and the
    /// radio restarts.
    pub fn rollback(
        &mut self,
        installed: &[u8],
        previous: &[u8],
        cond: Cond,
    ) -> Result<(), PlanError> {
        self.go_back(installed, previous, cond, false)
    }

    /// The same without the operator: the release on trial did not start
    /// well. A file the owner has replaced by hand since stays.
    pub fn trial_rollback(
        &mut self,
        installed: &[u8],
        previous: &[u8],
        cond: Cond,
    ) -> Result<(), PlanError> {
        self.go_back(installed, previous, cond, true)
    }

    fn go_back(
        &mut self,
        installed: &[u8],
        previous: &[u8],
        cond: Cond,
        keep_owner: bool,
    ) -> Result<(), PlanError> {
        if !self.idle() {
            return Err(PlanError::Busy);
        }
        if cond.transmitting {
            return Err(PlanError::Transmitting);
        }
        if !cond.battery_ok {
            return Err(PlanError::LowBattery);
        }
        let mut new = Manifest::EMPTY;
        if manifest::read_to(installed, self.keys(), &mut new).is_err() {
            return Err(PlanError::NothingToRollBack);
        }
        let mut base = Manifest::EMPTY;
        let base = manifest::read_to(previous, self.keys(), &mut base)
            .is_ok()
            .then_some(&base);
        if new.model() != self.model() || base.is_some_and(|b| b.model() != self.model()) {
            return Err(PlanError::WrongModel);
        }
        // The last refusal, with an offer (if any) still as it was: is
        // there anything to go back to? KEPT's word counts if it is this
        // release's and a file was another before; else PREVIOUS's.
        let id = sha(installed);
        let kept = self.kept_id == Some(id)
            && self.kept_n == new.files().len()
            && new.files().iter().enumerate().any(|(i, e)| {
                !matches!(self.old_at(i), Old::File { size, sha } if size == e.size && sha == e.sha256)
            });
        let prev = base.is_some_and(|b| {
            new.files().iter().any(|e| {
                b.find(e.path())
                    .is_none_or(|f| f.size != e.size || f.sha256 != e.sha256)
            })
        });
        if !kept && !prev {
            return Err(PlanError::NothingToRollBack);
        }
        if !kept {
            self.kept_id = None;
        }
        manifest::put(&mut self.new, &new);
        match base {
            Some(b) => manifest::put(&mut self.base, b),
            None => self.base = None,
        }
        self.id = id;
        self.know_old();
        self.mixed = false;
        self.state = State::Busy;
        self.reason = Reason::None;
        self.restart_after = true;
        self.keep_owner = keep_owner;
        self.begin(Phase::RbCheck);
        Ok(())
    }

    /// At a start with a release on trial (`trial`: the card's `TRIAL`):
    /// are APP.BIN and DSPPROG.BIN still that release's? If the owner has
    /// copied others over them, the trial is over: its marks are deleted,
    /// the files stay, and [`Planner::reason`] is [`Reason::Replaced`].
    pub fn trial_check(&mut self, trial: &[u8]) -> Result<(), PlanError> {
        if !self.idle() {
            return Err(PlanError::Busy);
        }
        let mut m = Manifest::EMPTY;
        manifest::read_to(trial, self.keys(), &mut m).map_err(PlanError::Manifest)?;
        manifest::put(&mut self.new, &m);
        self.base = None;
        self.state = State::Busy;
        self.reason = Reason::None;
        self.restart_after = false;
        self.begin(Phase::Trial);
        Ok(())
    }

    /// The new build has started well: keep it and drop the TRIAL marker
    /// (H1). The kept old release and `PREVIOUS` stay, so the operator can
    /// still GO BACK by hand. Called by the firmware once the radio has
    /// run cleanly for a while after a core-program install; refused while
    /// another job is under way.
    pub fn confirm(&mut self) -> Result<(), PlanError> {
        if !self.idle() {
            return Err(PlanError::Busy);
        }
        self.new = None;
        self.base = None;
        self.state = State::Busy;
        self.reason = Reason::None;
        self.restart_after = false;
        self.begin(Phase::Confirm);
        Ok(())
    }

    /// At every start, if `PENDING` is on the card: a swap (or a rollback)
    /// was cut off. `pending` is that file; `installed` and `previous` the
    /// other two if present; KEPT.TXT, if there, was given to
    /// [`Planner::set_kept`]. The kept files are put back (each only where
    /// the old file is not in place already), the bookkeeping is mended and
    /// the radio restarts. If the owner has meanwhile copied an APP.BIN or
    /// DSPPROG.BIN of his own there, the files stay and only the marks go
    /// ([`Reason::Replaced`], no restart). With neither KEPT.TXT nor an
    /// earlier manifest the kept files still go back, but what the new
    /// release added stays ([`Reason::Leftover`]). The caller must not call
    /// this when one of the four files is there and cannot be read. If
    /// `pending` does not verify (it was cut off while being saved, so no
    /// file had been swapped yet) it is only deleted. Runs whatever the
    /// battery: it is short, and another cut is recovered the same way.
    /// The model is not checked: these are the card's own old files, and
    /// putting them back is right whatever radio it came from.
    pub fn recover(
        &mut self,
        pending: &[u8],
        installed: Option<&[u8]>,
        previous: Option<&[u8]>,
    ) -> Result<(), PlanError> {
        if !self.idle() {
            return Err(PlanError::Busy);
        }
        if !self.read_base(installed) {
            self.read_base(previous);
        }
        self.state = State::Busy;
        self.reason = Reason::None;
        self.kept_ours = false;
        self.mixed = false;
        let keys = self.keys.get(..self.nkeys).unwrap_or(&[]);
        match manifest::read_slot(pending, keys, &mut self.new) {
            Ok(()) => {
                self.id = sha(pending);
                self.know_old();
                self.restart_after = true;
                self.keep_owner = true;
                self.have_installed = installed.is_some();
                self.begin(Phase::Owner);
            }
            Err(_) => {
                self.new = None;
                self.base = None;
                // Cleanup with no files: only PENDING is deleted, then Failed.
                self.cleanup(Reason::None);
                self.restart_after = false;
            }
        }
        Ok(())
    }
}
