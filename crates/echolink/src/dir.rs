//! EchoLink directory / addressing server (TCP 5200): what is publicly known.
//!
//! The addressing server is reached on **TCP port 5200** at a regional
//! hostname such as `naeast.echolink.org`; a client logs in with a short
//! text record that begins with an `ONLINE` status string carrying the
//! program version and the station's location, and in return receives the
//! station directory. Those facts are from public prose (the operator's
//! "setting up a node" help and third-party guides, cited in
//! `docs/ECHOLINK_RESEARCH.md`), and only those facts are coded here.
//!
//! **What is NOT published outside GPL code, and is therefore left out
//! rather than invented:**
//! - the exact bytes framing the login record (any leading record-type
//!   byte, how the password is carried or obfuscated, the checksum and the
//!   terminator);
//! - the exact field layout of each directory entry in the reply.
//!
//! So this module builds the documented *plaintext* `ONLINE` status fields
//! for the operator to compare against a capture of their **own** account,
//! and defines the [`Entry`] the firmware will fill once the reply layout
//! is confirmed — it does not guess the delimiters. See the "What must be
//! captured" section of `docs/cloud/rc1-22-echolink.md`.

/// The directory / addressing server TCP port (public).
pub const PORT: u16 = 5200;

/// Regional addressing-server hostnames named in public prose. The firmware
/// picks one (or the operator types another in the card file); this crate
/// opens no socket.
pub mod server {
    /// North America, east.
    pub const NA_EAST: &str = "naeast.echolink.org";
    /// North America, west.
    pub const NA_WEST: &str = "nawest.echolink.org";
    /// Backup / server pool.
    pub const BACKUP: &str = "backup.echolink.org";
    /// Server pool round-robin name.
    pub const SERVERS: &str = "servers.echolink.org";
}

/// The documented `ONLINE` status a client presents at login, as plaintext
/// fields. The exact wire framing around these is unconfirmed (see the
/// module docs); this is the human-readable content, not the full record.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct Online<'a> {
    /// The operator's own, already-validated callsign (e.g. `Q9ABC`).
    pub call: &'a str,
    /// A short free-text location / description shown in the directory.
    pub location: &'a str,
    /// The client version string the directory shows (e.g. `ShackBox`).
    pub version: &'a str,
}

/// Write the documented `ONLINE` status text for `o` into `out` as ASCII,
/// returning the byte length. The form is `ONLINE<version>  <location>`
/// followed by the callsign, matching the publicly-described status string;
/// no password, checksum or framing byte is added here (those are
/// unconfirmed and belong to the firmware once captured). Non-ASCII and
/// control bytes in the fields are dropped so the line is always printable.
pub fn build_online(o: &Online, out: &mut [u8]) -> Result<usize, BuildError> {
    let mut w = Writer {
        out,
        n: 0,
        ok: true,
    };
    w.ascii(b"ONLINE");
    w.clean(o.version.as_bytes());
    w.ascii(b"  ");
    w.clean(o.location.as_bytes());
    w.ascii(b"  ");
    w.clean(o.call.as_bytes());
    if w.ok {
        Ok(w.n)
    } else {
        Err(BuildError::OutputTooSmall)
    }
}

/// Why [`build_online`] failed.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum BuildError {
    /// The output slice is too small.
    OutputTooSmall,
}

struct Writer<'a> {
    out: &'a mut [u8],
    n: usize,
    ok: bool,
}

impl Writer<'_> {
    fn push(&mut self, b: u8) {
        match self.out.get_mut(self.n) {
            Some(p) => {
                *p = b;
                self.n += 1;
            }
            None => self.ok = false,
        }
    }
    fn ascii(&mut self, s: &[u8]) {
        for &b in s {
            self.push(b);
        }
    }
    /// Copy only printable ASCII (0x20..=0x7E); drop the rest.
    fn clean(&mut self, s: &[u8]) {
        for &b in s {
            if (0x20..=0x7E).contains(&b) {
                self.push(b);
            }
        }
    }
}

/// The largest callsign ShackBox stores anywhere.
pub const CALL_MAX: usize = 16;
/// The largest directory description kept per entry.
pub const DESC_MAX: usize = 28;

/// One station from the directory reply. The firmware fills this once the
/// reply layout is confirmed from a capture; this crate defines the shape
/// (so the firmware and its tests agree) but does not parse the wire, whose
/// field delimiters are not published outside GPL code.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct Entry {
    /// Callsign (and any `-L`/`-R` suffix), ASCII, NUL-padded.
    pub call: [u8; CALL_MAX],
    /// Short description / location, ASCII, NUL-padded.
    pub desc: [u8; DESC_MAX],
    /// EchoLink node number.
    pub node: u32,
    /// IPv4 address as four octets, or all-zero if unknown.
    pub ip: [u8; 4],
    /// True if the station was listed as on the air / in use.
    pub busy: bool,
}

impl Default for Entry {
    fn default() -> Self {
        Entry {
            call: [0; CALL_MAX],
            desc: [0; DESC_MAX],
            node: 0,
            ip: [0; 4],
            busy: false,
        }
    }
}

impl Entry {
    /// Set the callsign from a string, keeping only printable ASCII and
    /// truncating to [`CALL_MAX`].
    pub fn set_call(&mut self, s: &str) {
        copy_clean(&mut self.call, s);
    }
    /// Set the description, keeping only printable ASCII, to [`DESC_MAX`].
    pub fn set_desc(&mut self, s: &str) {
        copy_clean(&mut self.desc, s);
    }
    /// The callsign as a `&str` up to the first NUL (ASCII, always valid).
    pub fn call_str(&self) -> &str {
        str_until_nul(&self.call)
    }
    /// The description as a `&str` up to the first NUL.
    pub fn desc_str(&self) -> &str {
        str_until_nul(&self.desc)
    }
}

fn copy_clean(dst: &mut [u8], s: &str) {
    for b in dst.iter_mut() {
        *b = 0;
    }
    let mut i = 0usize;
    for &b in s.as_bytes() {
        if (0x20..=0x7E).contains(&b) {
            match dst.get_mut(i) {
                Some(p) => {
                    *p = b;
                    i += 1;
                }
                None => break,
            }
        }
    }
}

fn str_until_nul(buf: &[u8]) -> &str {
    let end = buf.iter().position(|&b| b == 0).unwrap_or(buf.len());
    buf.get(..end)
        .and_then(|s| core::str::from_utf8(s).ok())
        .unwrap_or_default()
}
