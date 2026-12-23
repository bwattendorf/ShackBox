use super::level::{Level, Record};
use crate::dat::{LazyTables, RecordTables, fm_lazy};
use crate::decode::{FrameOut, decode_frame};
use crate::fec::{frame_bits, interleave, turbo_encode, whiten};
use crate::fm::level::FmBandwidth;
use crate::prelude::*;
use crate::rnd::VbRnd;
use crate::seq;
use crate::sync::{LazyLock, Mutex};
use crate::turbo::Decoder;
use core::f64::consts::PI;
use num_complex::Complex64;

pub const PHASOR_ROWS: usize = 201;
pub const BINS: usize = 128;

pub use crate::phasor::Phasors;

static WHITE: LazyLock<Vec<u8>> = LazyLock::new(|| seq::whitening(seq::FM_SEED));

/// The record tables for `bw`; each record's are made when first used
/// (ShackBox port, see [`LazyTables`]).
pub fn tables(bw: FmBandwidth) -> &'static LazyTables {
    fm_lazy(bw)
}

pub fn whitening() -> &'static [u8] {
    &WHITE
}

/// Makes the tables every session needs (the record tables are made as
/// each record is first used, for the bandwidth in use only).
pub fn warm() {
    whitening();
}

pub fn phase_indices(key: Option<u32>) -> Vec<[u8; PHASOR_ROWS]> {
    let mut r = match key {
        None => VbRnd::stream(seq::FM_SEED),
        Some(k) => {
            let mut r = VbRnd::new();
            r.seed_rnd(k);
            r
        }
    };
    (0..BINS)
        .map(|_| core::array::from_fn(|_| r.rand_int(32) as u8))
        .collect()
}

pub fn phasors(key: Option<u32>) -> Arc<Phasors> {
    static CACHE: Mutex<Vec<(Option<u32>, Arc<Phasors>)>> = Mutex::new(Vec::new());
    let mut c = CACHE.lock();
    if let Some((_, p)) = c.iter().find(|(k, _)| *k == key) {
        return p.clone();
    }
    let p: Arc<Phasors> = Arc::new(Phasors::new(&phase_indices(key), |d| {
        Complex64::from_polar(1.0, PI * f64::from(d) / 15.0)
    }));
    if c.len() >= 8 {
        c.remove(0);
    }
    c.push((key, p.clone()));
    p
}

pub const fn record_key(record: Record, key: u32) -> Option<u32> {
    if record.keyed() { Some(key) } else { None }
}

pub struct Codec {
    pub bw: FmBandwidth,
    turbo: Decoder,
    pub early: bool,
}

impl Codec {
    pub fn new(bw: FmBandwidth) -> Self {
        Self {
            bw,
            turbo: Decoder::default(),
            early: true,
        }
    }

    pub fn level(&self, record: Record) -> Level {
        self.bw.level(record)
    }

    pub fn tables(&self, record: Record) -> &'static RecordTables {
        &tables(self.bw)[record.index()]
    }

    pub fn encode(&self, record: Record, frame: &[u8]) -> Vec<u8> {
        encode(self.bw, record, frame)
    }

    pub fn decode(&self, record: Record, llr_tx: &[f64]) -> FrameOut {
        let l = self.level(record);
        let shape = (l.layout.k as usize, l.n(), l.puncture_period() as usize);
        decode_frame(
            &self.turbo,
            self.tables(record),
            shape,
            whitening(),
            self.early,
            llr_tx,
        )
    }
}

pub fn encode(bw: FmBandwidth, record: Record, frame: &[u8]) -> Vec<u8> {
    let l = bw.level(record);
    let t = &tables(bw)[record.index()];
    let mut info = frame_bits(frame, l.layout.k as usize);
    whiten(&mut info, whitening());
    interleave(
        &turbo_encode(&info, &t.turbo, l.puncture_period(), l.n()),
        &t.chan,
    )
}
