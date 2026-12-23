use crate::crc::crc16_genibus;
use crate::fm::level::{FmBandwidth, Layout, Record};
use crate::hf::level::{Bandwidth, FSK_PILOTS, Level, Waveform};
use crate::prelude::*;
use crate::rnd::VbRnd;
use crate::sync::OnceLock;

const HF_PP: u32 = crate::hf::ofdm::PILOT_PERIOD;
const FM_PP: u32 = crate::fm::level::PILOT_PERIOD;

pub const TABLE_SEED: f64 = 43.0;
pub const FM_RECORD16_SEED: f64 = 77.0;

#[derive(Clone, Debug, PartialEq, Eq)]
pub struct RecordTables {
    pub chan: Vec<u32>,
    pub turbo: Vec<u32>,
    pub other: Vec<u16>,
}

pub(crate) fn marker_map(other: &[u16], nc: usize, markers: usize, nsym: usize) -> Vec<Vec<bool>> {
    other[nc * markers..]
        .chunks(nsym)
        .take(nc)
        .map(|r| r.iter().map(|&v| v != 0).collect())
        .collect()
}

fn perm(r: &mut VbRnd, n: u32) -> Vec<u32> {
    let mut used = vec![false; n as usize];
    let mut out = Vec::with_capacity(n as usize);
    while out.len() < n as usize {
        let v = r.draw(n);
        if !core::mem::replace(&mut used[v as usize], true) {
            out.push(v);
        }
    }
    out
}

fn fsk_other(r: &mut VbRnd, l: &Level) -> Vec<u16> {
    let Waveform::Fsk {
        symbols: s,
        first,
        last,
        step,
        ..
    } = l.waveform
    else {
        return Vec::new();
    };
    let nb = last - first + 1;
    let m = if step > 1 { nb / step + 1 } else { nb };
    let mut out: Vec<u16> = (0..s - 1)
        .map(|i| (first + u32::from(step > 1 && i % 2 == 0) + step * r.draw(m)) as u16)
        .collect();
    let inc = (s - 2) as f32 / FSK_PILOTS as f32;
    let mut acc = 1.0f32;
    let rows: Vec<u32> = (0..FSK_PILOTS)
        .map(|_| {
            acc += inc;
            acc as u32
        })
        .collect();
    out.extend(rows.iter().map(|&x| x as u16));
    let scale = (1u32 << l.bps) / 8;
    let mut pilot = vec![None; (s - 1) as usize];
    for &row in &rows {
        pilot[(row - 2) as usize] = Some(scale * r.draw(8));
    }
    for p in pilot {
        out.extend(match p {
            Some(v) => [1, v as u16],
            None => [0, 0],
        });
    }
    out
}

fn marker_rows(nc: u32, markers: u32, mut next: impl FnMut(u32) -> u32, gap: u32) -> Vec<Vec<u32>> {
    (0..nc)
        .map(|c| {
            let mut row: Vec<u32> = Vec::with_capacity(markers as usize);
            while row.len() < markers as usize {
                let v = next(c);
                if row.iter().all(|&w| v.abs_diff(w) > gap) {
                    row.push(v);
                }
            }
            row
        })
        .collect()
}

fn carrier_other(rows: Vec<Vec<u32>>, spf: u32) -> Vec<u16> {
    let mut out: Vec<u16> = rows.iter().flatten().map(|&v| v as u16).collect();
    for row in &rows {
        let mut m = vec![0u16; (spf - 1) as usize];
        for &v in row {
            m[(v - 2) as usize] = 1;
        }
        out.extend(m);
    }
    out
}

fn psk_other(r: &mut VbRnd, l: &Level) -> Vec<u16> {
    let (spf, first) = match l.waveform {
        Waveform::Ofdm { spf, first, .. } => (spf, first),
        _ => (l.spf(), 0),
    };
    let qam = l.is_qam();
    let rows = marker_rows(
        l.nc(),
        l.markers(),
        |c| {
            if qam {
                3 + (first + c) % 2 + HF_PP * r.draw((spf - 3) / HF_PP)
            } else {
                5 + r.draw(spf - 8)
            }
        },
        0,
    );
    carrier_other(rows, spf)
}

fn fm_other(r: &mut VbRnd, f: &Layout) -> Vec<u16> {
    let gap = if f.spf < 50 { 0 } else { 2 };
    let rows = marker_rows(
        f.nc,
        f.markers,
        |c| {
            if f.bps > 2 {
                3 + (f.first + f.step * c) % 2 + FM_PP * r.draw((f.spf - 3) / FM_PP)
            } else {
                3 + r.draw(f.spf - 2)
            }
        },
        gap,
    );
    carrier_other(rows, f.spf)
}

pub fn hf_tables(bw: Bandwidth) -> Vec<RecordTables> {
    let mut r = VbRnd::stream(TABLE_SEED);
    bw.table()
        .iter()
        .map(|l| {
            let chan = perm(&mut r, l.n());
            let turbo = perm(&mut r, l.k);
            let other = if l.is_fsk() {
                fsk_other(&mut r, l)
            } else {
                psk_other(&mut r, l)
            };
            debug_assert_eq!(other.len() as u32, l.other_len());
            RecordTables { chan, turbo, other }
        })
        .collect()
}

pub fn fm_tables(bw: FmBandwidth) -> Vec<RecordTables> {
    let mut r = VbRnd::stream(TABLE_SEED);
    bw.layouts()
        .iter()
        .enumerate()
        .map(|(i, f)| {
            if i == Record::Broadcast.index() {
                r = VbRnd::stream(FM_RECORD16_SEED);
            }
            let chan = perm(&mut r, f.n());
            let turbo = perm(&mut r, f.k);
            let other = fm_other(&mut r, f);
            RecordTables { chan, turbo, other }
        })
        .collect()
}

/// Runs `perm`'s draws without keeping the permutation: one bit per value
/// instead of four bytes (ShackBox port).
fn skip_perm(r: &mut VbRnd, n: u32) {
    let mut used = vec![0u64; (n as usize).div_ceil(64)];
    let mut left = n as usize;
    while left > 0 {
        let v = r.draw(n) as usize;
        let Some(w) = used.get_mut(v / 64) else {
            continue;
        };
        let bit = 1u64 << (v % 64);
        if *w & bit == 0 {
            *w |= bit;
            left -= 1;
        }
    }
}

#[derive(Clone, Copy)]
enum Family {
    Hf(Bandwidth),
    Fm(FmBandwidth),
}

impl Family {
    /// The generator's state where each record's draws begin: the same
    /// draws as [`hf_tables`] / [`fm_tables`], with nothing kept.
    fn starts(self) -> Vec<VbRnd> {
        let mut r = VbRnd::stream(TABLE_SEED);
        let mut out = Vec::with_capacity(RECORDS);
        for i in 0..RECORDS {
            match self {
                Family::Hf(bw) => {
                    out.push(r);
                    let l = &bw.table()[i];
                    skip_perm(&mut r, l.n());
                    skip_perm(&mut r, l.k);
                    let _ = if l.is_fsk() {
                        fsk_other(&mut r, l)
                    } else {
                        psk_other(&mut r, l)
                    };
                }
                Family::Fm(bw) => {
                    if i == Record::Broadcast.index() {
                        r = VbRnd::stream(FM_RECORD16_SEED);
                    }
                    out.push(r);
                    let f = &bw.layouts()[i];
                    skip_perm(&mut r, f.n());
                    skip_perm(&mut r, f.k);
                    let _ = fm_other(&mut r, f);
                }
            }
        }
        out
    }

    fn make(self, i: usize, mut r: VbRnd) -> RecordTables {
        match self {
            Family::Hf(bw) => {
                let l = &bw.table()[i];
                let chan = perm(&mut r, l.n());
                let turbo = perm(&mut r, l.k);
                let other = if l.is_fsk() {
                    fsk_other(&mut r, l)
                } else {
                    psk_other(&mut r, l)
                };
                RecordTables { chan, turbo, other }
            }
            Family::Fm(bw) => {
                let f = &bw.layouts()[i];
                let chan = perm(&mut r, f.n());
                let turbo = perm(&mut r, f.k);
                let other = fm_other(&mut r, f);
                RecordTables { chan, turbo, other }
            }
        }
    }
}

const RECORDS: usize = crate::hf::level::RECORDS;
static NO_TABLES: RecordTables = RecordTables {
    chan: Vec::new(),
    turbo: Vec::new(),
    other: Vec::new(),
};

/// One bandwidth's record tables, each made the first time it is asked for
/// (ShackBox port). XARA made all 17 records' tables at once and kept them;
/// a session only ever uses a few (the free levels and the control
/// records), and the paid levels' tables are the biggest. Indexing gives
/// the same tables as [`hf_tables`] / [`fm_tables`] (an index past the
/// last record gives empty tables, not a panic).
pub struct LazyTables {
    family: Family,
    starts: OnceLock<Vec<VbRnd>>,
    cells: [OnceLock<RecordTables>; RECORDS],
}

impl LazyTables {
    const fn new(family: Family) -> Self {
        Self {
            family,
            starts: OnceLock::new(),
            cells: [const { OnceLock::new() }; RECORDS],
        }
    }

    pub fn get(&self, i: usize) -> &RecordTables {
        let Some(cell) = self.cells.get(i) else {
            return &NO_TABLES;
        };
        cell.get_or_init(|| {
            let starts = self.starts.get_or_init(|| self.family.starts());
            starts
                .get(i)
                .map_or_else(|| NO_TABLES.clone(), |&r| self.family.make(i, r))
        })
    }

    /// How many records' tables have been made (for tests).
    pub fn made(&self) -> usize {
        self.cells.iter().filter(|c| c.get().is_some()).count()
    }
}

impl core::ops::Index<usize> for LazyTables {
    type Output = RecordTables;

    fn index(&self, i: usize) -> &RecordTables {
        self.get(i)
    }
}

static HF_LAZY: [LazyTables; 3] = [
    LazyTables::new(Family::Hf(Bandwidth::Hz500)),
    LazyTables::new(Family::Hf(Bandwidth::Hz2300)),
    LazyTables::new(Family::Hf(Bandwidth::Hz2750)),
];
static FM_LAZY: [LazyTables; 2] = [
    LazyTables::new(Family::Fm(FmBandwidth::Narrow)),
    LazyTables::new(Family::Fm(FmBandwidth::Wide)),
];

/// The HF tables for `bw`, made record by record as used.
pub fn hf_lazy(bw: Bandwidth) -> &'static LazyTables {
    &HF_LAZY[bw as usize]
}

/// The FM tables for `bw`, made record by record as used.
pub fn fm_lazy(bw: FmBandwidth) -> &'static LazyTables {
    &FM_LAZY[bw as usize]
}

fn put_perm(out: &mut Vec<u8>, p: &[u32]) {
    if p.len() > 65536 {
        out.extend(p.iter().flat_map(|v| v.to_be_bytes()[1..].to_vec()));
    } else {
        out.extend(p.iter().flat_map(|&v| (v as u16).to_be_bytes()));
    }
}

fn serialize(tables: &[RecordTables]) -> Vec<u8> {
    let mut out = Vec::new();
    for t in tables {
        put_perm(&mut out, &t.chan);
        put_perm(&mut out, &t.turbo);
        out.extend(t.other.iter().flat_map(|v| v.to_be_bytes()));
    }
    let crc = crc16_genibus(&out[..out.len() - 1]);
    out.extend(crc.to_be_bytes());
    out
}

pub fn hf_dat(bw: Bandwidth) -> Vec<u8> {
    serialize(&hf_tables(bw))
}

pub fn fm_dat(bw: FmBandwidth) -> Vec<u8> {
    serialize(&fm_tables(bw))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn lazy_tables_match_the_whole_set_record_by_record() {
        for bw in Bandwidth::ALL {
            let all = hf_tables(bw);
            let lazy = LazyTables::new(Family::Hf(bw));
            for i in [3, 0, 16, 1] {
                assert_eq!(lazy[i], all[i], "HF {bw:?} record {i}");
            }
            assert_eq!(lazy.made(), 4, "only the records asked for are made");
            assert!(lazy[RECORDS].chan.is_empty());
        }
        for bw in [FmBandwidth::Narrow, FmBandwidth::Wide] {
            let all = fm_tables(bw);
            let lazy = LazyTables::new(Family::Fm(bw));
            for i in [16, 2, 0, 15, 14] {
                assert_eq!(lazy[i], all[i], "FM {bw:?} record {i}");
            }
            assert_eq!(lazy.made(), 5);
        }
    }
}
