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
//! - [`Planner::rollback`] puts the kept previous version back.

use crate::manifest::{
    self, Channel, Entry, Manifest, MfError, MAX_FILES, MAX_KEYS, MODEL_MAX, PATH_MAX,
};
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
    /// Rollback: a kept file is missing, so the previous version cannot
    /// be put back whole; nothing was changed.
    NotRestorable,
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
    /// mix of versions. The operator must copy the card with a card
    /// reader (stock firmware still starts: hold POWER).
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
    /// Delete PREVIOUS and the old kept files, then save PENDING.
    PreSwap,
    Swap,
    Commit,
    /// Re-read every installed file from the card and check its SHA-256
    /// after the swap (H2); a mismatch rolls back to the old version.
    VerifyInst,
    /// Operator rollback: check every kept file is there.
    RbCheck,
    /// Operator rollback: INSTALLED becomes PENDING (the marker).
    RbMark,
    /// Put the kept files back.
    Rollback,
    /// The new build started well: delete the TRIAL marker, keep the new
    /// release (and the kept old one for a manual GO BACK).
    Confirm,
    Restart,
    Stopped,
}

enum Step {
    Act(Action),
    Skip,
    End,
}

/// The planner. About 6 KB; one per radio, used from one task.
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
    rb_errors: bool,
    got: u32,
    done_bytes: u64,
    hash: Sha256,
}

fn file_at(m: &Option<Manifest>, i: usize) -> Option<&Entry> {
    m.as_ref().and_then(|m| m.files().get(i))
}

impl Planner {
    /// `keys`: the trusted release public keys built into the firmware
    /// (at most [`MAX_KEYS`]); `model`: this build's radio model (e.g.
    /// `IC-705`), so a release signed for another model is refused (M1);
    /// `installed_seq` and `channel`: the running release; `auto_check`:
    /// the SET switch for a daily check (OFF by default).
    pub fn new(
        keys: &[[u8; 32]],
        model: &[u8],
        installed_seq: u32,
        channel: Channel,
        auto_check: bool,
    ) -> Self {
        let mut k = [[0u8; 32]; MAX_KEYS];
        let mut n = 0;
        for (d, s) in k.iter_mut().zip(keys.iter()) {
            *d = *s;
            n += 1;
        }
        let mut md = [0u8; MODEL_MAX];
        let mlen = model.len().min(MODEL_MAX);
        if let (Some(d), Some(s)) = (md.get_mut(..mlen), model.get(..mlen)) {
            d.copy_from_slice(s);
        }
        Planner {
            keys: k,
            nkeys: n,
            model: md,
            model_len: mlen,
            installed_seq,
            channel,
            auto: auto_check,
            last_check: None,
            state: State::Idle,
            reason: Reason::None,
            phase: Phase::Stopped,
            step: 0,
            out: false,
            new: None,
            verdict: Verdict::Newer,
            base: None,
            restart_after: false,
            rb_errors: false,
            got: 0,
            done_bytes: 0,
            hash: Sha256::new(),
        }
    }

    fn keys(&self) -> &[[u8; 32]] {
        self.keys.get(..self.nkeys).unwrap_or(&[])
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
        let m = manifest::read(bytes, self.keys()).map_err(PlanError::Manifest)?;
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
        self.base = installed.and_then(|b| manifest::read(b, self.keys()).ok());
        self.new = Some(m);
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
        self.out = false;
    }

    fn cleanup(&mut self, why: Reason) {
        self.reason = why;
        self.begin(Phase::Cleanup);
    }

    fn rollback_in_session(&mut self, why: Reason) {
        self.reason = why;
        self.restart_after = false;
        self.rb_errors = false;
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
                } else {
                    Step::End
                }
            }
            Phase::PreSwap => {
                if step == 0 {
                    Step::Act(Action::new(Kind::Delete, PREVIOUS, &[]))
                } else if step <= n {
                    act(Kind::Delete, prv(step - 1), &[])
                } else if step == n + 1 {
                    Step::Act(Action::new(Kind::SavePending, PENDING, &[]))
                } else {
                    Step::End
                }
            }
            Phase::Swap => {
                let i = step / 2;
                if i >= n {
                    return Step::End;
                }
                let (Some(c), Some((p, pl)), Some((t, tl))) = (cur(i), prv(i), tmp(i)) else {
                    return Step::End;
                };
                if step.is_multiple_of(2) {
                    Step::Act(Action::new(
                        Kind::MoveIfExists,
                        c,
                        p.get(..pl).unwrap_or(&[]),
                    ))
                } else {
                    Step::Act(Action::new(Kind::Rename, t.get(..tl).unwrap_or(&[]), c))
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
                    if self.base.as_ref().is_some_and(|b| b.find(c).is_none()) {
                        Step::Skip
                    } else {
                        Step::Act(Action::new(Kind::Exists, p.get(..l).unwrap_or(&[]), &[]))
                    }
                }
                _ => Step::End,
            },
            Phase::RbMark => match step {
                0 => Step::Act(Action::new(Kind::Rename, INSTALLED, PENDING)),
                _ => Step::End,
            },
            Phase::Rollback => {
                if step < n {
                    let (Some(c), Some((p, l))) = (cur(step), prv(step)) else {
                        return Step::End;
                    };
                    Step::Act(Action::new(
                        Kind::MoveIfExists,
                        p.get(..l).unwrap_or(&[]),
                        c,
                    ))
                } else if step < 2 * n {
                    let i = step - n;
                    match (cur(i), self.base.as_ref()) {
                        // Only when the release gone back to is known and
                        // did not have the file.
                        (Some(c), Some(b)) if b.find(c).is_none() => {
                            Step::Act(Action::new(Kind::Delete, c, &[]))
                        }
                        _ => Step::Skip,
                    }
                } else if step < 3 * n {
                    act(Kind::Delete, tmp(step - 2 * n), &[])
                } else if step == 3 * n {
                    Step::Act(Action::new(Kind::MoveIfExists, PREVIOUS, INSTALLED))
                } else if step == 3 * n + 1 {
                    Step::Act(Action::new(Kind::Delete, PENDING, &[]))
                } else if step == 3 * n + 2 {
                    // The trial marker, if a cut swap had reached it.
                    Step::Act(Action::new(Kind::Delete, TRIAL, &[]))
                } else {
                    Step::End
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
            Phase::VerifyNew => self.begin(Phase::PreSwap),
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
            Phase::Swap => self.begin(Phase::Commit),
            Phase::Commit => {
                // Re-read every installed file from the card and check it
                // against the signed manifest after the swap (H2); a
                // mismatch rolls back to the old version.
                self.got = 0;
                self.hash = Sha256::new();
                self.begin(Phase::VerifyInst);
            }
            Phase::VerifyInst => {
                self.restart_after = true;
                self.begin(Phase::Restart);
            }
            Phase::RbCheck => self.begin(Phase::RbMark),
            Phase::RbMark => self.begin(Phase::Rollback),
            Phase::Rollback => {
                if self.rb_errors {
                    self.state = State::Broken;
                    self.begin(Phase::Stopped);
                } else if self.restart_after {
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
            || matches!(
                self.phase,
                Phase::Download | Phase::VerifyNew | Phase::VerifyInst
            )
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
            Phase::RbCheck => {
                if ok {
                    self.step += 1;
                } else {
                    self.state = State::Idle;
                    self.reason = Reason::NotRestorable;
                    self.begin(Phase::Stopped);
                }
            }
            Phase::RbMark => {
                if ok {
                    self.step += 1;
                } else {
                    self.state = State::Idle;
                    self.reason = Reason::CardError;
                    self.begin(Phase::Stopped);
                }
            }
            Phase::Rollback => {
                if !ok {
                    self.rb_errors = true;
                }
                self.step += 1;
            }
            Phase::Download | Phase::VerifyNew | Phase::VerifyInst | Phase::Stopped => {
                return Err(PlanError::Unexpected)
            }
        }
        Ok(())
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

    /// Is a card file still being re-read for a [`Kind::Verify`] action?
    /// False once a byte was over the expected size: stop reading and call
    /// [`Planner::verify_end`].
    pub fn is_verifying(&self) -> bool {
        self.verifying().is_some()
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

    /// Bytes read back from the card for a [`Kind::Verify`] action, in
    /// order. More than the manifest says ends the verify at once as a
    /// mismatch (H2).
    pub fn verify_data(&mut self, chunk: &[u8]) -> Result<(), PlanError> {
        let Some(e) = self.verifying() else {
            return Err(PlanError::Unexpected);
        };
        let len = u32::try_from(chunk.len()).unwrap_or(u32::MAX);
        match self.got.checked_add(len) {
            Some(g) if g <= e.size => {
                self.got = g;
                self.hash.update(chunk);
                Ok(())
            }
            _ => {
                self.fail_verify();
                Ok(())
            }
        }
    }

    /// The card file's read-back ended: its size and SHA-256 are checked
    /// against the signed manifest now. A mismatch keeps the old version
    /// and installs nothing (before the swap) or rolls back (after it).
    pub fn verify_end(&mut self) -> Result<(), PlanError> {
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

    /// The card file could not be read for a [`Kind::Verify`] action: the
    /// same as a mismatch.
    pub fn verify_failed(&mut self) -> Result<(), PlanError> {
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
    /// and `previous` are the signed manifests from the card (`INSTALLED`
    /// and `PREVIOUS`); both must verify. First every kept file is
    /// checked to be there (if one is missing, nothing changes), then the
    /// kept files are put back and the radio restarts.
    pub fn rollback(
        &mut self,
        installed: &[u8],
        previous: &[u8],
        cond: Cond,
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
        let (Ok(new), Ok(base)) = (
            manifest::read(installed, self.keys()),
            manifest::read(previous, self.keys()),
        ) else {
            return Err(PlanError::NothingToRollBack);
        };
        self.new = Some(new);
        self.base = Some(base);
        self.state = State::Busy;
        self.reason = Reason::None;
        self.restart_after = true;
        self.rb_errors = false;
        self.begin(Phase::RbCheck);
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
    /// other two if present. The kept files are put back (each only if it
    /// is there), the bookkeeping is mended and the radio restarts. If
    /// `pending` does not verify (it was cut off while being saved, so no
    /// file had been swapped yet) it is only deleted. Runs whatever the
    /// battery: it is short, and another cut is recovered the same way.
    pub fn recover(
        &mut self,
        pending: &[u8],
        installed: Option<&[u8]>,
        previous: Option<&[u8]>,
    ) -> Result<(), PlanError> {
        if !self.idle() {
            return Err(PlanError::Busy);
        }
        let read = |b: Option<&[u8]>| b.and_then(|b| manifest::read(b, self.keys()).ok());
        let base = read(installed).or_else(|| read(previous));
        self.state = State::Busy;
        self.reason = Reason::None;
        self.rb_errors = false;
        match manifest::read(pending, self.keys()) {
            Ok(m) => {
                self.new = Some(m);
                self.base = base;
                self.restart_after = true;
                self.begin(Phase::Rollback);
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
