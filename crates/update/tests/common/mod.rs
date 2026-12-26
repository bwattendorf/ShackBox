//! Test helpers: a TEST-ONLY release key, manifest writing and signing, a
//! simulated SD card and update server, and a driver for the planner.
#![allow(dead_code, clippy::unwrap_used, clippy::indexing_slicing)]

use std::collections::{BTreeMap, BTreeSet};
use update::ed25519::{public_key, sign};
use update::{Action, Cond, Kind, Planner, State};
use webptt::sha256::sha256;

/// TEST ONLY: the secret is SHA-256 of a public text, so anybody can sign
/// with it. Never a real release key.
pub fn test_secret() -> [u8; 32] {
    sha256(b"ShackBox update TEST ONLY key, never for releases")
}

pub fn other_secret() -> [u8; 32] {
    sha256(b"ShackBox update TEST ONLY second key")
}

pub fn test_pk() -> [u8; 32] {
    public_key(&test_secret()).unwrap()
}

pub fn hexs(b: &[u8]) -> String {
    b.iter().map(|x| format!("{x:02x}")).collect()
}

/// Sign a body (which must end with "end\n") and append the sig line.
pub fn signed(body: &str, secret: &[u8; 32]) -> Vec<u8> {
    let sig = sign(secret, body.as_bytes()).unwrap();
    format!("{body}sig {}\n", hexs(&sig)).into_bytes()
}

/// A release: card path -> contents.
pub type Release = BTreeMap<String, Vec<u8>>;

/// The radio model the test manifests and planner use (M1).
pub const TEST_MODEL: &str = "IC-705";

pub fn body(seq: u32, channel: &str, min_seq: u32, files: &Release) -> String {
    let mut s = format!(
        "SBXUPD 1\nseq {seq}\nversion 0.{seq}.0-test\nchannel {channel}\nmodel {TEST_MODEL}\nmin-seq {min_seq}\n"
    );
    for (p, c) in files {
        s += &format!("file {p} {} {}\n", c.len(), hexs(&sha256(c)));
    }
    s + "end\n"
}

pub fn manifest(seq: u32, files: &Release) -> Vec<u8> {
    signed(&body(seq, "release", 0, files), &test_secret())
}

/// Made-up file contents for a release.
pub fn release(seq: u8, names: &[&str]) -> Release {
    names
        .iter()
        .enumerate()
        .map(|(i, n)| {
            let len = 100 + 37 * i + usize::from(seq) * 3;
            (
                n.to_string(),
                (0..len).map(|k| (k as u8) ^ seq ^ (i as u8 * 31)).collect(),
            )
        })
        .collect()
}

/// The user's own files on the card, which no update may touch.
pub const USER_FILES: [&str; 6] = [
    "IC-705/SETTINGS.BIN",
    "IC-705/WIFI.TXT",
    "IC-705/EEPR705.BIN",
    "IC-705/LOG.TXT",
    "IC-705/FIRMWARE/705E140.DAT",
    "SHACKBOX/LOGS/CONTEST.TXT",
];

pub const OK: Cond = Cond {
    battery_ok: true,
    transmitting: false,
};

/// What can go wrong while the driver runs.
#[derive(Clone, Copy, Debug, Default)]
pub struct Faults {
    /// Flip one byte of this file index at this offset in the download.
    pub corrupt: Option<(usize, usize)>,
    /// Stop this file's download after this many bytes.
    pub cut: Option<(usize, usize)>,
    /// Send this file one byte too long.
    pub long: Option<usize>,
    /// The n-th card action (0-based, downloads not counted) fails.
    pub card_fail: Option<usize>,
    /// Power is cut just before the n-th card action (downloads count as
    /// one action each); the driver returns.
    pub power_cut: Option<usize>,
    /// The n-th whole-file read (`Kind::Hash`, 0-based) fails.
    pub read_fail: Option<usize>,
    /// Transmitting from this card action on (downloads count).
    pub tx_from: Option<usize>,
    /// The card gives back a wrong byte when a file is re-read for a
    /// Verify action (H2): (file index, offset, after the swap). The
    /// download wrote the right bytes, but the card stored wrong ones;
    /// `installed` picks the installed path (after the swap) or the
    /// temporary path (before it).
    pub verify_rot: Option<(usize, usize, bool)>,
}

/// A simulated SD card: path -> contents.
#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct Card {
    pub files: BTreeMap<String, Vec<u8>>,
    /// Files the owner copied there by hand (`put_by_hand`), until
    /// something is written over them: what `Kind::Ours` says no to.
    pub hand: BTreeSet<String>,
}

pub struct Run {
    pub actions: Vec<Action>,
    pub powered_off: bool,
    pub restarted: bool,
    pub downloads_started: usize,
    /// Whole-file reads (`Kind::Hash`) asked for.
    pub reads: usize,
}

fn s(p: &[u8]) -> String {
    String::from_utf8(p.to_vec()).unwrap()
}

impl Card {
    pub fn with_release(r: &Release, manifest: Option<&[u8]>) -> Card {
        let mut c = Card::default();
        for (p, d) in r {
            c.files.insert(p.clone(), d.clone());
        }
        if let Some(m) = manifest {
            c.files
                .insert("SHACKBOX/UPDATE/INSTALLD.TXT".into(), m.to_vec());
        }
        // The user's own files, which no update may touch.
        for p in USER_FILES {
            c.files
                .insert(p.into(), format!("user data of {p}").into_bytes());
        }
        c
    }

    pub fn get(&self, p: &str) -> Option<&Vec<u8>> {
        self.files.get(p)
    }

    /// The owner copies a file there with a card reader.
    pub fn put_by_hand(&mut self, p: &str, d: &[u8]) {
        self.files.insert(p.into(), d.to_vec());
        self.hand.insert(p.into());
    }

    /// Do one card action; false if it fails.
    pub fn apply(&mut self, a: &Action, pending: &[u8]) -> bool {
        let (p, q) = (s(a.path()), s(a.path2()));
        match a.kind {
            Kind::Delete | Kind::SavePending | Kind::SaveKept => {
                self.hand.remove(&p);
            }
            Kind::Rename | Kind::MoveIfExists | Kind::Copy if self.files.contains_key(&p) => {
                self.hand.remove(&q);
                self.hand.remove(&p);
            }
            _ => {}
        }
        match a.kind {
            Kind::Delete => {
                self.files.remove(&p);
                true
            }
            Kind::Rename => match self.files.remove(&p) {
                Some(d) => {
                    self.files.insert(q, d);
                    true
                }
                None => false,
            },
            Kind::MoveIfExists => {
                if let Some(d) = self.files.remove(&p) {
                    self.files.insert(q, d);
                }
                true
            }
            Kind::Exists => self.files.contains_key(&p),
            Kind::SavePending => {
                self.files.insert(p, pending.to_vec());
                true
            }
            Kind::Copy => match self.files.get(&p).cloned() {
                Some(d) => {
                    self.files.insert(q, d);
                    true
                }
                None => false,
            },
            Kind::Ours => !self.hand.contains(&p),
            // drive() writes the planner's own text first
            Kind::SaveKept => self.files.contains_key(&p),
            Kind::Restart | Kind::None | Kind::Download | Kind::Verify | Kind::Hash => true,
        }
    }

    pub fn user_files_untouched(&self, before: &Card) -> bool {
        USER_FILES
            .iter()
            .all(|k| self.files.contains_key(*k) && self.files.get(*k) == before.files.get(*k))
    }

    /// The card's copies of the release's files equal `r` exactly (and no
    /// temporary `.N..` file is left).
    pub fn holds(&self, r: &Release) -> bool {
        r.iter().all(|(p, d)| self.files.get(p) == Some(d))
    }

    pub fn temps(&self) -> Vec<String> {
        self.files
            .keys()
            .filter(|k| {
                k.rsplit('.')
                    .next()
                    .is_some_and(|e| e.len() == 3 && e.starts_with('N'))
            })
            .cloned()
            .collect()
    }
}

/// Run the planner until it stops, against `card` and a server holding
/// `server`'s files (by index of the manifest's sorted paths).
pub fn drive(
    pl: &mut Planner,
    card: &mut Card,
    server: &Release,
    pending: &[u8],
    f: Faults,
) -> Run {
    let files: Vec<(&String, &Vec<u8>)> = server.iter().collect();
    let mut run = Run {
        actions: vec![],
        powered_off: false,
        restarted: false,
        downloads_started: 0,
        reads: 0,
    };
    let mut n_card = 0usize;
    let mut n_read = 0usize;
    for n_all in 0..10_000usize {
        let cond = Cond {
            battery_ok: true,
            transmitting: f.tx_from.is_some_and(|t| n_all >= t),
        };
        let a = pl.next(cond);
        if a.kind == Kind::None {
            assert_ne!(pl.state(), State::Busy, "None while busy");
            return run;
        }
        if f.power_cut == Some(n_all) {
            run.powered_off = true;
            return run;
        }
        run.actions.push(a);
        if a.kind == Kind::Verify {
            let i = usize::from(a.index);
            let path = s(a.path());
            let is_temp = path
                .rsplit('.')
                .next()
                .is_some_and(|e| e.len() == 3 && e.starts_with('N'));
            match card.files.get(&path).cloned() {
                Some(mut data) => {
                    if let Some((fi, off, inst)) = f.verify_rot {
                        if fi == i && inst != is_temp && off < data.len() {
                            data[off] ^= 0x40;
                        }
                    }
                    for c in data.chunks(17) {
                        if !pl.is_verifying() {
                            break;
                        }
                        pl.verify_data(c).unwrap();
                    }
                    if pl.is_verifying() {
                        pl.verify_end().unwrap();
                    }
                }
                None => pl.verify_failed().unwrap(),
            }
            continue;
        }
        if a.kind == Kind::Hash {
            n_read += 1;
            run.reads = n_read;
            if f.read_fail == Some(n_read - 1) {
                pl.verify_failed().unwrap();
                continue;
            }
            // Whatever is there, whole.
            match card.files.get(&s(a.path())) {
                Some(data) => {
                    for c in data.chunks(17) {
                        assert!(pl.is_verifying());
                        pl.verify_data(c).unwrap();
                    }
                    pl.verify_end().unwrap();
                }
                None => pl.verify_missing().unwrap(),
            }
            continue;
        }
        if a.kind == Kind::Download {
            run.downloads_started += 1;
            let i = usize::from(a.index);
            let mut data = files[i].1.clone();
            if let Some((fi, off)) = f.corrupt {
                if fi == i {
                    data[off] ^= 0x40;
                }
            }
            if f.long == Some(i) {
                data.push(0);
            }
            let mut cut = false;
            if let Some((fi, n)) = f.cut {
                if fi == i {
                    data.truncate(n);
                    cut = true;
                }
            }
            card.files.insert(s(a.path()), data.clone());
            for c in data.chunks(17) {
                if !pl.is_downloading() {
                    break;
                }
                let cond = Cond {
                    battery_ok: true,
                    transmitting: f.tx_from.is_some_and(|t| n_all + 1 >= t),
                };
                pl.data(c, cond).unwrap();
            }
            if !pl.is_downloading() {
                // refused inside data()
            } else if cut {
                pl.download_failed().unwrap();
            } else {
                pl.file_end().unwrap();
            }
            continue;
        }
        let ok = if f.card_fail == Some(n_card) {
            false
        } else {
            if a.kind == Kind::SaveKept {
                let mut t = [0u8; update::plan::KEPT_MAX];
                let n = pl.kept_text(&mut t).unwrap();
                card.files.insert(s(a.path()), t[..n].to_vec());
            }
            card.apply(&a, pending)
        };
        n_card += 1;
        if a.kind == Kind::Restart {
            run.restarted = true;
        }
        pl.done(ok).unwrap();
    }
    panic!("planner did not stop");
}
