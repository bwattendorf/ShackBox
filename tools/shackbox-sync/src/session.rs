//! The PC side of the companion protocol (`docs/LOGSYNC.md` section 5,
//! draft 1) over any byte stream (a TCP connection from the radio, or a
//! test's pipe).
//!
//! The radio connects and speaks first (HELLO). Pairing ([`pair`]) proves
//! the one-time code and derives the pairing key; later sessions
//! ([`sync`]) authenticate with it and then pull, in pieces, the contacts
//! above the PC's marker. Each piece is checked whole (frame tag, replay,
//! ADIF records, numbers) before anything is stored; it is written to the
//! disk, and only then acknowledged, so the radio's marker never passes
//! what the PC holds and a dropped link loses nothing: the next session
//! asks again from the PC's marker. Records the PC already has are never
//! stored twice. Confirmations waiting for the radio go out at the end
//! (CONFIRM, then DONE); they count as delivered once the radio answers
//! DONE.

use crate::store::{Pairing, Store};
use crate::{random, Error};
use awards::adif::Reader;
use awards::sync::proto::{
    self, auth_proof, check_proof, encode, pair_key, pair_proof, paired_proof, session_key, Claim,
    FrameError, Hello, Kind, Offer, Receiver, Request, HEAD, MAX_PAYLOAD, TAG,
};
use std::io::{Read, Write};

/// ERROR codes the PC sends (the draft leaves them open).
pub mod code {
    /// A RECORDS frame whose contacts are not valid ADIF or numbers.
    pub const MALFORMED: u8 = 1;
    /// A frame that breaks the protocol (kind, order, length, replay).
    pub const PROTOCOL: u8 = 2;
}

/// Frames over a byte stream: one side's sending sequence and receiving
/// state.
pub struct Link<S: Read + Write> {
    stream: S,
    rx: Receiver,
    buf: Vec<u8>,
    key: Option<[u8; 32]>,
    seq: u32,
}

/// A received frame, copied out of the read buffer.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Got {
    pub kind: Kind,
    pub seq: u32,
    pub authenticated: bool,
    pub payload: Vec<u8>,
}

impl<S: Read + Write> Link<S> {
    pub fn new(stream: S) -> Self {
        Link {
            stream,
            rx: Receiver::new(),
            buf: Vec::new(),
            key: None,
            seq: 0,
        }
    }

    /// From here on, frames both ways are authenticated with `key`.
    pub fn open(&mut self, key: [u8; 32]) {
        self.key = Some(key);
        self.rx.open(key);
    }

    /// The encoded bytes of the next frame (and its sequence number used).
    pub fn frame(&mut self, kind: Kind, payload: &[u8]) -> Result<Vec<u8>, Error> {
        let mut out = vec![0u8; HEAD + payload.len() + TAG];
        // Before a session frames carry 0; in a session they count up from 1.
        let seq = if self.key.is_some() {
            self.seq = self.seq.wrapping_add(1);
            self.seq
        } else {
            0
        };
        let n = encode(kind, seq, payload, self.key.as_ref(), &mut out)
            .map_err(|e| Error::Protocol(format!("cannot encode {kind:?}: {e:?}")))?;
        out.truncate(n);
        Ok(out)
    }

    pub fn send(&mut self, kind: Kind, payload: &[u8]) -> Result<(), Error> {
        let f = self.frame(kind, payload)?;
        self.write_raw(&f)
    }

    /// Bytes as they are (the simulated radio uses this to misbehave).
    pub fn write_raw(&mut self, bytes: &[u8]) -> Result<(), Error> {
        self.stream
            .write_all(bytes)
            .and_then(|_| self.stream.flush())
            .map_err(link_error)
    }

    /// The next frame, checked: tag, session, no replay.
    pub fn recv(&mut self) -> Result<Got, Error> {
        loop {
            match self.rx.take(&self.buf) {
                Ok((f, used)) => {
                    let got = Got {
                        kind: f.kind,
                        seq: f.seq,
                        authenticated: f.authenticated,
                        payload: f.payload.to_vec(),
                    };
                    self.buf.drain(..used);
                    return Ok(got);
                }
                Err(FrameError::NeedMore) => {}
                Err(e) => return Err(Error::Protocol(format!("bad frame: {e:?}"))),
            }
            let mut tmp = [0u8; 4096];
            let n = match self.stream.read(&mut tmp) {
                Ok(0) => return Err(Error::Closed),
                Ok(n) => n,
                Err(e) => return Err(link_error(e)),
            };
            self.buf.extend_from_slice(tmp.get(..n).unwrap_or(&[]));
            // A frame can never be longer than this: anything more is junk.
            if self.buf.len() > 2 * (HEAD + MAX_PAYLOAD + TAG) {
                return Err(Error::Protocol("too many bytes without a frame".into()));
            }
        }
    }

    /// Send ERROR if a session is open (an unauthenticated ERROR is not
    /// allowed); either way the caller then drops the link.
    pub fn send_error(&mut self, c: u8) {
        if self.key.is_some() {
            let _ = self.send(Kind::Error, &[c]);
        }
    }

    pub fn into_inner(self) -> S {
        self.stream
    }
}

/// A dropped connection reads as [`Error::Closed`]; anything else (a
/// time-out, say) stays an i/o error.
fn link_error(e: std::io::Error) -> Error {
    use std::io::ErrorKind as K;
    match e.kind() {
        K::UnexpectedEof | K::ConnectionReset | K::ConnectionAborted | K::BrokenPipe => {
            Error::Closed
        }
        _ => Error::Io(e),
    }
}

/// Check that a frame is of the kind wanted (an ERROR from the radio is
/// reported as such).
fn want(g: &Got, kind: Kind) -> Result<(), Error> {
    if g.kind == kind {
        return Ok(());
    }
    if g.kind == Kind::Error {
        return Err(Error::Refused(format!(
            "the radio sent ERROR {}",
            g.payload.first().copied().unwrap_or(0)
        )));
    }
    Err(Error::Protocol(format!(
        "expected {kind:?}, got {:?}",
        g.kind
    )))
}

/// Pair with the radio that has just connected. `code` is the one-time
/// code the radio shows; `pc_id` this PC's id (kept from an earlier
/// pairing, or new). The caller saves the result.
pub fn pair<S: Read + Write>(
    link: &mut Link<S>,
    code: &str,
    pc_id: [u8; 8],
) -> Result<Pairing, Error> {
    let code = code.trim();
    if code.is_empty() {
        return Err(Error::Config("no pairing code".into()));
    }
    let g = link.recv()?;
    want(&g, Kind::Hello)?;
    let hello = Hello::parse(&g.payload).ok_or_else(|| Error::Protocol("bad HELLO".into()))?;
    let mut pn = [0u8; 16];
    random(&mut pn)?;
    let claim = Claim {
        pc_id,
        nonce: pn,
        proof: pair_proof(code.as_bytes(), &hello.nonce, &pn),
    };
    link.send(Kind::Pair, &claim.to_bytes())?;
    let g = match link.recv() {
        Ok(g) => g,
        Err(Error::Closed) => {
            return Err(Error::Refused(
                "the radio closed the link: wrong code, or pairing not started on the radio".into(),
            ))
        }
        Err(e) => return Err(e),
    };
    want(&g, Kind::Paired)?;
    let key = pair_key(code.as_bytes(), &hello.radio_id, &pc_id, &hello.nonce, &pn);
    if !check_proof(&paired_proof(&key, &pn), &g.payload) {
        return Err(Error::Refused(
            "the radio's answer does not match this code: not paired".into(),
        ));
    }
    Ok(Pairing {
        radio_id: hello.radio_id,
        pc_id,
        key,
    })
}

/// What a sync session did.
#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct Report {
    /// The radio's OFFER: first and last number it holds, and how many
    /// above the PC's marker.
    pub offer: Option<(u32, u32, u32)>,
    /// RECORDS frames taken.
    pub frames: u32,
    /// Contacts stored this session.
    pub stored: u32,
    /// Contacts the radio sent again that the PC already had (not stored).
    pub already: u32,
    /// The marker at the end.
    pub marker: u32,
    /// Confirmations the radio took.
    pub confirms: u32,
}

/// One checked RECORDS frame.
#[derive(Debug, PartialEq, Eq)]
pub struct Batch {
    /// The records above the marker, each ending in a newline.
    pub text: Vec<u8>,
    /// Their numbers.
    pub ids: Vec<u32>,
    /// Records at or below the marker (sent again; skipped).
    pub already: u32,
}

/// Check a RECORDS payload whole against the PC's marker. Every record
/// must be complete ADIF ending in `<EOR>`, carry a contact number in the
/// frame's range, a call and a date, and the numbers must rise; nothing
/// but white space may follow the last record; the frame's last number
/// must be its last record's.
pub fn check_records(payload: &[u8], marker: u32) -> Result<Batch, String> {
    let (first, last, text) =
        proto::parse_records(payload).ok_or("RECORDS header bad (first above last, or short)")?;
    let mut r = Reader::new(text);
    let mut prev = 0u32;
    let mut start = 0usize;
    let mut out = Batch {
        text: Vec::new(),
        ids: Vec::new(),
        already: 0,
    };
    let mut count = 0u32;
    while let Some(q) = r.next_record() {
        let end = r.pos();
        count += 1;
        if q.id == 0 {
            return Err(format!("record {count} has no APP_SHACKBOX_ID"));
        }
        if q.id < first || q.id > last {
            return Err(format!(
                "contact {} outside the frame's {first}..={last}",
                q.id
            ));
        }
        if q.id <= prev {
            return Err(format!("contact {} after {prev}", q.id));
        }
        if q.base.call.is_empty() || q.base.date == 0 {
            return Err(format!("contact {} has no call or date", q.id));
        }
        prev = q.id;
        let rec = text.get(start..end).unwrap_or(&[]);
        start = end;
        if q.id <= marker {
            out.already += 1;
            continue;
        }
        let rec = rec
            .iter()
            .position(|&b| b == b'<')
            .and_then(|i| rec.get(i..))
            .unwrap_or(rec);
        out.text.extend_from_slice(rec);
        out.text.push(b'\n');
        out.ids.push(q.id);
    }
    if count == 0 {
        return Err("RECORDS with no whole record".into());
    }
    let rest = text.get(start..).unwrap_or(&[]);
    if !rest.iter().all(u8::is_ascii_whitespace) {
        return Err("bytes after the last whole record (a record cut short or bad ADIF)".into());
    }
    if prev != last {
        return Err(format!("frame says last {last}, last record is {prev}"));
    }
    Ok(out)
}

/// RECORDS frames in a row that bring nothing new before the PC gives up
/// on a radio that keeps resending.
const MAX_STALE: u32 = 3;

/// One sync session with a paired radio that has just connected.
pub fn sync<S: Read + Write>(
    link: &mut Link<S>,
    store: &mut Store,
    pairing: &Pairing,
    chunk: u16,
) -> Result<Report, Error> {
    let mut rep = Report {
        marker: store.state.marker,
        ..Report::default()
    };
    let g = link.recv()?;
    want(&g, Kind::Hello)?;
    let hello = Hello::parse(&g.payload).ok_or_else(|| Error::Protocol("bad HELLO".into()))?;
    if hello.radio_id != pairing.radio_id {
        return Err(Error::Refused(format!(
            "radio {} is not the one paired ({})",
            crate::hex(&hello.radio_id),
            crate::hex(&pairing.radio_id)
        )));
    }
    if !hello.paired {
        return Err(Error::Refused(
            "the radio says it is not paired: pair again".into(),
        ));
    }
    let mut pn = [0u8; 16];
    random(&mut pn)?;
    let claim = Claim {
        pc_id: pairing.pc_id,
        nonce: pn,
        proof: auth_proof(&pairing.key, &hello.nonce, &pn),
    };
    link.send(Kind::Auth, &claim.to_bytes())?;
    link.open(session_key(&pairing.key, &hello.nonce, &pn));
    let g = match link.recv() {
        Ok(g) => g,
        Err(Error::Closed) => {
            return Err(Error::Refused(
                "the radio closed the link at AUTH (paired with another PC since?)".into(),
            ))
        }
        Err(e) => return Err(e),
    };
    want(&g, Kind::AuthOk)?;

    let g = link.recv()?;
    want(&g, Kind::Offer)?;
    let offer = Offer::parse(&g.payload).ok_or_else(|| Error::Protocol("bad OFFER".into()))?;
    rep.offer = Some((offer.first, offer.last, offer.pending));

    let chunk = chunk.clamp(256, crate::config::MAX_CHUNK);
    let mut stale = 0u32;
    let mut acked = None;
    while store.state.marker < offer.last {
        let req = Request {
            after: store.state.marker,
            max_bytes: chunk,
        };
        link.send(Kind::Request, &req.to_bytes())?;
        let g = link.recv()?;
        match g.kind {
            Kind::Records => {}
            // The radio has nothing more to send.
            Kind::Done => break,
            _ => {
                link.send_error(code::PROTOCOL);
                want(&g, Kind::Records)?;
            }
        }
        rep.frames += 1;
        let batch = match check_records(&g.payload, store.state.marker) {
            Ok(b) => b,
            Err(why) => {
                link.send_error(code::MALFORMED);
                return Err(Error::Protocol(format!("malformed RECORDS: {why}")));
            }
        };
        rep.already += batch.already;
        match batch.ids.last() {
            Some(&last) => {
                store.append(&batch.text, last)?;
                rep.stored += batch.ids.len() as u32;
                stale = 0;
            }
            None => {
                stale += 1;
                if stale >= MAX_STALE {
                    link.send_error(code::PROTOCOL);
                    return Err(Error::Protocol(
                        "the radio keeps sending contacts the PC already has".into(),
                    ));
                }
            }
        }
        rep.marker = store.state.marker;
        link.send(Kind::Ack, &proto::ack_payload(store.state.marker))?;
        acked = Some(store.state.marker);
    }
    // A link that dropped after the PC stored a frame but before its ACK
    // arrived left the radio's marker behind: tell it where the PC is.
    let m = store.state.marker;
    if m > 0 && m <= offer.last && acked != Some(m) {
        link.send(Kind::Ack, &proto::ack_payload(m))?;
    }

    // Confirmations back to the radio, 255 a frame at most.
    let items: Vec<(u32, u8)> = store.state.pending.iter().map(|(&k, &v)| (k, v)).collect();
    for part in items.chunks(255) {
        let mut p = vec![0u8; 1 + part.len() * 5];
        let n = proto::confirm_payload(part, &mut p)
            .ok_or_else(|| Error::Protocol("cannot build CONFIRM".into()))?;
        link.send(Kind::Confirm, p.get(..n).unwrap_or(&[]))?;
    }
    link.send(Kind::Done, &[])?;
    let g = link.recv()?;
    want(&g, Kind::Done)?;
    store.delivered(&items)?;
    rep.confirms = items.len() as u32;
    rep.marker = store.state.marker;
    Ok(rep)
}
