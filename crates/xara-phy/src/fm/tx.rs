use super::code::{BINS, Codec, Phasors, phasors, record_key, tables};
use super::constellation::constellation;
use super::ctrl::data_lead_in;
use super::level::{Level, Record, qam_pilot};
use crate::dat::marker_map;
use crate::fm::level::FmBandwidth;
use crate::fx::F64Ext;
use crate::ofdm::{self, Layout};
use crate::prelude::*;
use crate::stream::Pieces;
use alloc::sync::Arc;
use num_complex::Complex64;

pub use crate::ofdm::{NCP, NFFT, NWIN};
pub const PRE_SIGNAL_SYMBOLS: usize = 42;
pub const PRE_SIGNAL_BIN: usize = 32;
pub const TUNE_BIN: usize = 32;
pub const TUNE_BACKOFF_DB: f64 = 5.007;

pub type Row = [Complex64; BINS];

pub fn symbol_map(l: &Level, other: &[u16]) -> Vec<Vec<bool>> {
    marker_map(other, l.nc(), l.layout.markers as usize, l.nsym())
}

pub fn frame_rows(l: &Level, other: &[u16], p: &Phasors, tx: &[u8]) -> Vec<Row> {
    let map = symbol_map(l, other);
    let layout = Layout {
        spf: l.spf(),
        bps: l.layout.bps,
        n: l.n(),
        qam: l.is_qam(),
        cst: constellation(l.layout.bps),
        map: &map,
    };
    let mut rows = vec![[Complex64::default(); BINS]; l.nsym()];
    layout.cells(l.bins(), qam_pilot, tx, |_, b, r, cell| {
        rows[r][b] = cell * p.at(b, r).conj()
    });
    rows
}

pub fn lead_rows(l: &Level, n: usize, rand: &mut dyn FnMut(u32) -> u32) -> Vec<Row> {
    let cst = constellation(l.layout.bps);
    let mut rows = vec![[Complex64::default(); BINS]; n];
    for b in l.bins() {
        for row in rows.iter_mut() {
            row[b] = cst[rand(cst.len() as u32) as usize];
        }
    }
    rows
}

pub fn pre_signal_rows() -> Vec<Row> {
    let mut r = [Complex64::default(); BINS];
    r[PRE_SIGNAL_BIN] = Complex64::new(0.0, -7.2);
    vec![r; PRE_SIGNAL_SYMBOLS]
}

pub fn synth(rows: &[Row], scale: f64) -> Vec<f64> {
    ofdm::synth(0, rows.iter().map(|row| &row[..]), scale)
}

pub fn tune_block(drive_db: f64) -> Vec<f64> {
    let a = core::f64::consts::SQRT_2 * crate::dsp::db_amp(drive_db - TUNE_BACKOFF_DB);
    (0..NFFT)
        .map(|n| a * (2.0 * core::f64::consts::PI * (TUNE_BIN * n) as f64 / NFFT as f64).fcos())
        .collect()
}

pub const CONNECT_LEAD_IN: usize = data_lead_in(23);
pub const IDLE_BEACON_LEAD_IN: usize = 9;

#[derive(Clone, Copy, Debug, PartialEq)]
pub struct TxOptions {
    pub drive_db: f64,
    pub pre_signal: bool,
}

impl Default for TxOptions {
    fn default() -> Self {
        Self {
            drive_db: 0.0,
            pre_signal: false,
        }
    }
}

pub struct Modulator {
    pub bw: FmBandwidth,
    pub codec: Codec,
}

impl Modulator {
    pub fn new(bw: FmBandwidth) -> Self {
        Self {
            bw,
            codec: Codec::new(bw),
        }
    }

    pub fn level(&self, record: Record) -> Level {
        self.bw.level(record)
    }

    pub fn encode(&self, record: Record, frame: &[u8]) -> Vec<u8> {
        self.codec.encode(record, frame)
    }

    pub fn rows(&self, record: Record, key: u32, frames: &[&[u8]]) -> Vec<Row> {
        let l = self.level(record);
        let p = phasors(record_key(record, key));
        let other = &tables(self.bw)[record.index()].other;
        frames
            .iter()
            .flat_map(|f| frame_rows(&l, other, &p, &self.encode(record, f)))
            .collect()
    }

    pub fn transmission(
        &self,
        record: Record,
        key: u32,
        frames: &[&[u8]],
        lead: usize,
        opt: TxOptions,
        rand: &mut dyn FnMut(u32) -> u32,
    ) -> Vec<f64> {
        crate::stream::collect(self.transmission_pieces(record, key, frames, lead, opt, rand))
    }

    /// [`Self::transmission`] a row at a time (ShackBox port, see
    /// [`crate::stream`]): the random lead-in draws and the frame encoding
    /// happen now, each frame's rows are made when its turn comes, and
    /// each row's samples as it is sent, then clipped as XARA clipped.
    pub fn transmission_pieces(
        &self,
        record: Record,
        key: u32,
        frames: &[&[u8]],
        lead: usize,
        opt: TxOptions,
        rand: &mut dyn FnMut(u32) -> u32,
    ) -> crate::stream::Map<RowPieces, fn(f64) -> f64> {
        let l = self.level(record);
        let mut head = if opt.pre_signal {
            pre_signal_rows()
        } else {
            Vec::new()
        };
        head.extend(lead_rows(&l, lead, rand));
        let txs: Vec<Vec<u8>> = frames.iter().map(|f| self.encode(record, f)).collect();
        let g = l.gain(opt.drive_db) / f64::from(l.amp_norm);
        let total = head.len() + txs.len() * l.nsym();
        let other: &'static [u16] = &tables(self.bw)[record.index()].other;
        let p = RowPieces {
            synth: ofdm::Synth::new(0, total, g),
            total,
            head_len: head.len(),
            head,
            txs,
            l,
            other,
            p: phasors(record_key(record, key)),
            frame: Vec::new(),
            next: 0,
        };
        crate::stream::Map(p, clip)
    }
}

fn clip(v: f64) -> f64 {
    v.clamp(-1.0, 1.0)
}

/// FM data transmission rows, made a frame at a time and sent a row at a
/// time.
pub struct RowPieces {
    synth: ofdm::Synth,
    total: usize,
    head_len: usize,
    head: Vec<Row>,
    txs: Vec<Vec<u8>>,
    l: Level,
    other: &'static [u16],
    p: Arc<Phasors>,
    /// Rows of the frame being sent.
    frame: Vec<Row>,
    next: usize,
}

impl Pieces for RowPieces {
    fn len(&self) -> usize {
        self.total * (NFFT + NCP)
    }

    fn next_piece(&mut self, out: &mut Vec<f64>) -> bool {
        let i = self.next;
        if i >= self.total {
            return false;
        }
        self.next += 1;
        if let Some(row) = self.head.get(i) {
            self.synth.row(row, out);
            return true;
        }
        let nsym = self.l.nsym().max(1);
        let (f, r) = ((i - self.head_len) / nsym, (i - self.head_len) % nsym);
        if r == 0 {
            self.head = Vec::new();
            self.frame = self
                .txs
                .get(f)
                .map_or_else(Vec::new, |tx| frame_rows(&self.l, self.other, &self.p, tx));
        }
        let zero = [Complex64::default(); BINS];
        self.synth.row(self.frame.get(r).unwrap_or(&zero), out);
        true
    }
}

pub fn to_i16(x: &[f64]) -> Vec<i16> {
    x.iter()
        .map(|&v| (v * 32767.0).fround_ties_even() as i16)
        .collect()
}
