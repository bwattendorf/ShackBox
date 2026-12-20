//! The PC's files, in the companion's folder:
//!
//! - `log.adi`: every contact pulled from the radio, as the radio sent it,
//!   in contact-number order, each once. Appended and flushed to the disk
//!   *before* the radio is told it is stored.
//! - `state.txt`: the sync marker (highest contact number stored), each
//!   service's upload marker, the LoTW report date, confirmations waiting
//!   for the radio and those already delivered. Replaced whole (written to
//!   a temporary file, flushed, renamed).
//! - `pairing.txt`: the radio's id, this PC's id and the pairing key (a
//!   secret: never printed).
//!
//! If the program stops between writing `log.adi` and `state.txt`, the
//! next start takes the marker from the log itself (the highest number in
//! it), so nothing is asked for twice; a record cut short at the end of
//! `log.adi` is dropped (it was never acknowledged, so the radio sends it
//! again).

use crate::{hex, unhex, Error};
use awards::adif::Reader;
use awards::AwardQso;
use std::collections::BTreeMap;
use std::fs::{self, File, OpenOptions};
use std::io::Write;
use std::path::{Path, PathBuf};

#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct State {
    /// Highest contact number stored in `log.adi`.
    pub marker: u32,
    /// Per service ("lotw", "clublog", "qrz", "eqsl"): highest contact
    /// number handed over successfully.
    pub uploaded: BTreeMap<String, u32>,
    /// LoTW's `APP_LoTW_LASTQSL` from the last report, to ask from.
    pub lotw_last_qsl: String,
    /// Confirmations (contact number, QSL bits) not yet delivered to the
    /// radio.
    pub pending: BTreeMap<u32, u8>,
    /// Confirmations the radio has taken.
    pub delivered: BTreeMap<u32, u8>,
}

impl State {
    pub fn parse(text: &str) -> Result<State, Error> {
        let mut s = State::default();
        for (i, line) in text.lines().enumerate() {
            let bad = || Error::Store(format!("state.txt line {}", i + 1));
            let line = line.trim();
            if line.is_empty() || line.starts_with('#') {
                continue;
            }
            let mut w = line.split_whitespace();
            match w.next() {
                Some("marker") => {
                    s.marker = w.next().and_then(|v| v.parse().ok()).ok_or_else(bad)?
                }
                Some("uploaded") => {
                    let name = w.next().ok_or_else(bad)?;
                    let n = w.next().and_then(|v| v.parse().ok()).ok_or_else(bad)?;
                    s.uploaded.insert(name.to_string(), n);
                }
                Some("lotw_last_qsl") => {
                    s.lotw_last_qsl = line
                        .get("lotw_last_qsl".len()..)
                        .unwrap_or("")
                        .trim()
                        .to_string()
                }
                Some(k @ ("pending" | "delivered")) => {
                    let id = w.next().and_then(|v| v.parse().ok()).ok_or_else(bad)?;
                    let q = w.next().and_then(|v| v.parse().ok()).ok_or_else(bad)?;
                    if k == "pending" {
                        s.pending.insert(id, q);
                    } else {
                        s.delivered.insert(id, q);
                    }
                }
                _ => return Err(bad()),
            }
        }
        Ok(s)
    }

    pub fn to_text(&self) -> String {
        let mut t = String::from("# shackbox-sync state; written by the program\n");
        t += &format!("marker {}\n", self.marker);
        for (k, v) in &self.uploaded {
            t += &format!("uploaded {k} {v}\n");
        }
        if !self.lotw_last_qsl.is_empty() {
            t += &format!("lotw_last_qsl {}\n", self.lotw_last_qsl);
        }
        for (k, v) in &self.pending {
            t += &format!("pending {k} {v}\n");
        }
        for (k, v) in &self.delivered {
            t += &format!("delivered {k} {v}\n");
        }
        t
    }

    pub fn uploaded(&self, service: &str) -> u32 {
        self.uploaded.get(service).copied().unwrap_or(0)
    }
}

/// The pairing with one radio.
#[derive(Clone, PartialEq, Eq)]
pub struct Pairing {
    pub radio_id: [u8; 8],
    pub pc_id: [u8; 8],
    pub key: [u8; 32],
}

impl std::fmt::Debug for Pairing {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        write!(
            f,
            "Pairing {{ radio_id: {}, pc_id: {}, key: ***, fingerprint: {:08x} }}",
            hex(&self.radio_id),
            hex(&self.pc_id),
            self.fingerprint()
        )
    }
}

impl Pairing {
    pub fn fingerprint(&self) -> u32 {
        awards::sync::proto::fingerprint(&self.key)
    }

    fn to_text(&self) -> String {
        format!(
            "# shackbox-sync pairing; the key is a secret: never share this file\nradio_id = {}\npc_id = {}\nkey = {}\n",
            hex(&self.radio_id),
            hex(&self.pc_id),
            hex(&self.key)
        )
    }

    fn parse(text: &str) -> Result<Pairing, Error> {
        let m = crate::kv::parse(text)?;
        let bad = |n: &str| Error::Store(format!("pairing.txt: bad or missing {n}"));
        Ok(Pairing {
            radio_id: m
                .get("radio_id")
                .and_then(|v| unhex(v))
                .ok_or_else(|| bad("radio_id"))?,
            pc_id: m
                .get("pc_id")
                .and_then(|v| unhex(v))
                .ok_or_else(|| bad("pc_id"))?,
            key: m
                .get("key")
                .and_then(|v| unhex(v))
                .ok_or_else(|| bad("key"))?,
        })
    }
}

pub struct Store {
    dir: PathBuf,
    pub state: State,
}

/// A record's text in `log.adi`: its number and its bytes.
pub struct Record {
    pub id: u32,
    pub text: Vec<u8>,
}

impl Store {
    /// Open (or make) the folder; recover as the module notes say.
    pub fn open(dir: &Path) -> Result<Store, Error> {
        fs::create_dir_all(dir)?;
        let state = match fs::read_to_string(dir.join("state.txt")) {
            Ok(t) => State::parse(&t)?,
            Err(e) if e.kind() == std::io::ErrorKind::NotFound => State::default(),
            Err(e) => return Err(e.into()),
        };
        let mut s = Store {
            dir: dir.to_path_buf(),
            state,
        };
        let (last, whole) = s.scan_log()?;
        let log = s.log_path();
        if let Ok(meta) = fs::metadata(&log) {
            if meta.len() > whole as u64 {
                // A record cut short (a stop during the append): drop it.
                let f = OpenOptions::new().write(true).open(&log)?;
                f.set_len(whole as u64)?;
                f.sync_all()?;
            }
        }
        if last > s.state.marker {
            s.state.marker = last;
            s.save()?;
        }
        Ok(s)
    }

    pub fn dir(&self) -> &Path {
        &self.dir
    }

    pub fn log_path(&self) -> PathBuf {
        self.dir.join("log.adi")
    }

    fn read_log(&self) -> Result<Vec<u8>, Error> {
        match fs::read(self.log_path()) {
            Ok(b) => Ok(b),
            Err(e) if e.kind() == std::io::ErrorKind::NotFound => Ok(Vec::new()),
            Err(e) => Err(e.into()),
        }
    }

    /// Highest number in the log and the length of its whole records
    /// (trailing white space included).
    fn scan_log(&self) -> Result<(u32, usize), Error> {
        let text = self.read_log()?;
        let mut r = Reader::new(&text);
        let mut last = 0u32;
        let mut end = 0usize;
        while let Some(q) = r.next_record() {
            if q.id <= last {
                return Err(Error::Store(format!(
                    "log.adi: contact {} after {} (not in order)",
                    q.id, last
                )));
            }
            last = q.id;
            end = r.pos();
        }
        let rest = text.get(end..).unwrap_or(&[]);
        let ws = rest.iter().take_while(|b| b.is_ascii_whitespace()).count();
        Ok((last, end + ws))
    }

    /// Append whole records (already checked: numbers above the marker, in
    /// order, ending at `last`), flush them to the disk, then move the
    /// marker. Only after this returns may the radio be told.
    pub fn append(&mut self, text: &[u8], last: u32) -> Result<(), Error> {
        if last <= self.state.marker {
            return Err(Error::Store(format!(
                "append through {last} at marker {}",
                self.state.marker
            )));
        }
        let mut f = OpenOptions::new()
            .create(true)
            .append(true)
            .open(self.log_path())?;
        f.write_all(text)?;
        f.sync_all()?;
        self.state.marker = last;
        self.save()
    }

    /// Write `state.txt` whole.
    pub fn save(&self) -> Result<(), Error> {
        write_whole(&self.dir.join("state.txt"), self.state.to_text().as_bytes())
    }

    /// Every contact in the log, in order.
    pub fn contacts(&self) -> Result<Vec<AwardQso>, Error> {
        let text = self.read_log()?;
        let mut r = Reader::new(&text);
        let mut v = Vec::new();
        while let Some(q) = r.next_record() {
            v.push(q);
        }
        Ok(v)
    }

    /// Every record's text, in order.
    pub fn records(&self) -> Result<Vec<Record>, Error> {
        let text = self.read_log()?;
        let mut r = Reader::new(&text);
        let mut v = Vec::new();
        let mut start = 0usize;
        while let Some(q) = r.next_record() {
            let end = r.pos();
            let rec = text.get(start..end).unwrap_or(&[]);
            let rec = rec
                .iter()
                .position(|&b| b == b'<')
                .and_then(|i| rec.get(i..))
                .unwrap_or(rec);
            v.push(Record {
                id: q.id,
                text: rec.to_vec(),
            });
            start = end;
        }
        Ok(v)
    }

    pub fn pairing(&self) -> Result<Option<Pairing>, Error> {
        match fs::read_to_string(self.dir.join("pairing.txt")) {
            Ok(t) => Pairing::parse(&t).map(Some),
            Err(e) if e.kind() == std::io::ErrorKind::NotFound => Ok(None),
            Err(e) => Err(e.into()),
        }
    }

    pub fn save_pairing(&self, p: &Pairing) -> Result<(), Error> {
        write_whole(&self.dir.join("pairing.txt"), p.to_text().as_bytes())
    }

    /// Queue a confirmation for the radio (bits added to any already
    /// queued). Nothing is queued if the radio already has these bits.
    pub fn queue_confirm(&mut self, id: u32, bits: u8) {
        let had = self.state.delivered.get(&id).copied().unwrap_or(0);
        let new = bits & !had;
        if id != 0 && new != 0 {
            *self.state.pending.entry(id).or_insert(0) |= new;
        }
    }

    /// The radio has taken these confirmations.
    pub fn delivered(&mut self, items: &[(u32, u8)]) -> Result<(), Error> {
        for &(id, bits) in items {
            *self.state.delivered.entry(id).or_insert(0) |= bits;
            if let Some(p) = self.state.pending.get_mut(&id) {
                *p &= !bits;
                if *p == 0 {
                    self.state.pending.remove(&id);
                }
            }
        }
        self.save()
    }
}

/// Write a file whole: a temporary file beside it, flushed, renamed over.
/// On Unix the file is made readable by its owner only (it may hold a
/// key).
pub fn write_whole(path: &Path, data: &[u8]) -> Result<(), Error> {
    let tmp = path.with_extension("tmp");
    {
        let mut f = File::create(&tmp)?;
        owner_only(&f)?;
        f.write_all(data)?;
        f.sync_all()?;
    }
    fs::rename(&tmp, path)?;
    Ok(())
}

#[cfg(unix)]
fn owner_only(f: &File) -> Result<(), Error> {
    use std::os::unix::fs::PermissionsExt;
    f.set_permissions(fs::Permissions::from_mode(0o600))?;
    Ok(())
}

#[cfg(not(unix))]
fn owner_only(_f: &File) -> Result<(), Error> {
    Ok(())
}
