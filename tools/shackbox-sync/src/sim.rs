//! A simulated radio: the radio's side of the companion protocol, built
//! from the same `awards` functions the firmware will use (the export since
//! a marker, the frames and the pairing keys), with faults that can be
//! switched on to test the PC side: a dropped link, a frame cut short, a
//! replayed frame, contacts sent again, malformed ADIF, a wrong pairing
//! answer.
//!
//! It follows the draft as the PC reads it: HELLO first; PAIR (only while
//! a code is shown) or AUTH; AUTH_OK and OFFER; REQUEST answered with
//! RECORDS from the export, or DONE when nothing is above the PC's number;
//! ACK moves the radio's marker; CONFIRM marks contacts; the PC's DONE is
//! answered with DONE. The real radio's code (in the firmware) is not
//! written yet.

use crate::session::Link;
use crate::{random, Error};
use awards::sync::export::export;
use awards::sync::proto::{
    self, auth_proof, check_proof, pair_key, pair_proof, paired_proof, session_key, Claim, Hello,
    Kind, Offer, Request,
};
use awards::AwardQso;
use std::collections::BTreeMap;
use std::io::{Read, Write};

#[derive(Clone, Debug, PartialEq, Eq)]
pub enum Fault {
    None,
    /// Close the link just after sending the n-th RECORDS frame (counted
    /// from 1), before its ACK arrives.
    DropAfterRecords(u32),
    /// Send only the first half of the n-th RECORDS frame, then close.
    CutRecords(u32),
    /// Send the n-th RECORDS frame twice, byte for byte (a replay).
    ReplayRecords(u32),
    /// Answer the n-th REQUEST from contact 1 again, in a new frame with a
    /// proper sequence number (contacts sent twice).
    ResendFromStart(u32),
    /// Answer every REQUEST from contact 1 (a radio stuck resending).
    AlwaysFromStart,
    /// Put these bytes as the ADIF of the n-th RECORDS frame.
    Malformed(u32, Vec<u8>),
    /// Take the PC's DONE and close without answering.
    NoDoneReply,
    /// Answer PAIR with a proof under the wrong key.
    BadPairedProof,
}

pub struct SimRadio {
    pub radio_id: [u8; 8],
    pub my_call: String,
    /// The radio's log, numbered.
    pub log: Vec<AwardQso>,
    /// The one-time code shown while pairing; `None` when not pairing.
    pub code: Option<String>,
    /// The PC it is paired with and the key.
    pub paired: Option<([u8; 8], [u8; 32])>,
    /// Highest contact number the PC has acknowledged.
    pub marker: u32,
    /// Confirmations taken from the PC.
    pub confirms: BTreeMap<u32, u8>,
    pub fault: Fault,
    /// RECORDS frames sent so far (all sessions).
    pub records_sent: u32,
    requests: u32,
}

impl SimRadio {
    pub fn new(radio_id: [u8; 8], my_call: &str, log: Vec<AwardQso>) -> Self {
        SimRadio {
            radio_id,
            my_call: my_call.to_string(),
            log,
            code: None,
            paired: None,
            marker: 0,
            confirms: BTreeMap::new(),
            fault: Fault::None,
            records_sent: 0,
            requests: 0,
        }
    }

    /// One connection, from HELLO to the end (or the fault).
    pub fn run<S: Read + Write>(&mut self, stream: S) -> Result<(), Error> {
        let mut link = Link::new(stream);
        let mut rn = [0u8; 16];
        random(&mut rn)?;
        let hello = Hello {
            radio_id: self.radio_id,
            nonce: rn,
            paired: self.paired.is_some(),
        };
        link.send(Kind::Hello, &hello.to_bytes())?;
        let g = link.recv()?;
        let claim = Claim::parse(&g.payload).ok_or_else(|| Error::Protocol("bad claim".into()))?;
        match g.kind {
            Kind::Pair => {
                let Some(code) = self.code.take() else {
                    return Err(Error::Refused("not pairing".into()));
                };
                if !check_proof(
                    &pair_proof(code.as_bytes(), &rn, &claim.nonce),
                    &claim.proof,
                ) {
                    return Err(Error::Refused("wrong code".into()));
                }
                let key = pair_key(
                    code.as_bytes(),
                    &self.radio_id,
                    &claim.pc_id,
                    &rn,
                    &claim.nonce,
                );
                self.paired = Some((claim.pc_id, key));
                let proof = if self.fault == Fault::BadPairedProof {
                    paired_proof(&[0u8; 32], &claim.nonce)
                } else {
                    paired_proof(&key, &claim.nonce)
                };
                link.send(Kind::Paired, &proof)?;
                return Ok(());
            }
            Kind::Auth => {
                let Some((pc_id, key)) = self.paired else {
                    return Err(Error::Refused("not paired".into()));
                };
                if claim.pc_id != pc_id
                    || !check_proof(&auth_proof(&key, &rn, &claim.nonce), &claim.proof)
                {
                    return Err(Error::Refused("unknown PC".into()));
                }
                link.open(session_key(&key, &rn, &claim.nonce));
                link.send(Kind::AuthOk, &[])?;
            }
            _ => return Err(Error::Protocol("expected PAIR or AUTH".into())),
        }
        let offer = Offer {
            first: self.log.iter().map(|q| q.id).min().unwrap_or(0),
            last: self.log.iter().map(|q| q.id).max().unwrap_or(0),
            pending: self.log.iter().filter(|q| q.id > self.marker).count() as u32,
        };
        link.send(Kind::Offer, &offer.to_bytes())?;
        loop {
            let g = link.recv()?;
            match g.kind {
                Kind::Request => {
                    let req = Request::parse(&g.payload)
                        .ok_or_else(|| Error::Protocol("bad REQUEST".into()))?;
                    if !self.answer(&mut link, req)? {
                        return Ok(());
                    }
                }
                Kind::Ack => {
                    let n = proto::parse_ack(&g.payload)
                        .ok_or_else(|| Error::Protocol("bad ACK".into()))?;
                    // Any number up to the last contact held: an ACK may
                    // finish a frame sent in an earlier session.
                    let top = self.log.iter().map(|q| q.id).max().unwrap_or(0);
                    if n > top {
                        return Err(Error::Protocol("ACK above the log".into()));
                    }
                    self.marker = self.marker.max(n);
                }
                Kind::Confirm => {
                    let items = proto::parse_confirm(&g.payload)
                        .ok_or_else(|| Error::Protocol("bad CONFIRM".into()))?;
                    for (id, bits) in items {
                        *self.confirms.entry(id).or_insert(0) |= bits;
                        if let Some(q) = self.log.iter_mut().find(|q| q.id == id) {
                            q.qsl |= bits;
                        }
                    }
                }
                Kind::Done => {
                    if self.fault != Fault::NoDoneReply {
                        link.send(Kind::Done, &[])?;
                    }
                    return Ok(());
                }
                Kind::Error => {
                    return Err(Error::Refused(format!(
                        "PC sent ERROR {}",
                        g.payload.first().copied().unwrap_or(0)
                    )))
                }
                k => return Err(Error::Protocol(format!("unexpected {k:?}"))),
            }
        }
    }

    /// Answer a REQUEST; false when the link is to be dropped (a fault).
    fn answer<S: Read + Write>(&mut self, link: &mut Link<S>, req: Request) -> Result<bool, Error> {
        self.requests += 1;
        let after = match self.fault {
            Fault::ResendFromStart(n) if n == self.requests => 0,
            Fault::AlwaysFromStart => 0,
            _ => req.after,
        };
        let mut adif = vec![0u8; req.max_bytes as usize];
        let ex = export(&self.log, after, self.my_call.as_bytes(), false, &mut adif)
            .map_err(|e| Error::Protocol(format!("export: {e:?}")))?;
        if ex.records == 0 {
            link.send(Kind::Done, &[])?;
            return Ok(true);
        }
        let first = self
            .log
            .iter()
            .map(|q| q.id)
            .filter(|&id| id > after)
            .min()
            .unwrap_or(after + 1);
        let n = self.records_sent + 1;
        let body: Vec<u8> = match &self.fault {
            Fault::Malformed(k, bytes) if *k == n => bytes.clone(),
            _ => adif.get(..ex.bytes).unwrap_or(&[]).to_vec(),
        };
        let mut p = vec![0u8; proto::MAX_PAYLOAD];
        let pl = proto::records_payload(first, ex.through, &body, &mut p)
            .ok_or_else(|| Error::Protocol("RECORDS too big".into()))?;
        let frame = link.frame(Kind::Records, p.get(..pl).unwrap_or(&[]))?;
        self.records_sent = n;
        match self.fault {
            Fault::CutRecords(k) if k == n => {
                link.write_raw(frame.get(..frame.len() / 2).unwrap_or(&[]))?;
                Ok(false)
            }
            Fault::DropAfterRecords(k) if k == n => {
                link.write_raw(&frame)?;
                Ok(false)
            }
            Fault::ReplayRecords(k) if k == n => {
                link.write_raw(&frame)?;
                link.write_raw(&frame)?;
                Ok(true)
            }
            _ => {
                link.write_raw(&frame)?;
                Ok(true)
            }
        }
    }
}
