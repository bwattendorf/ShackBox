use crate::prelude::*;
pub mod ctrl;
pub mod frame;
pub mod fsk;
pub mod level;
pub mod ofdm;
pub mod psk;
pub mod rx;
pub mod tx;

use crate::dat::{LazyTables, hf_lazy};
use crate::seq;
use crate::sync::LazyLock;
use core::f64::consts::PI;
use level::Bandwidth;

pub use crate::phasor::Phasors;

/// ShackBox port: XARA kept all 150 000 whitening bits (one a byte); a
/// frame reads only its first `k` (its information bits), so only as many
/// as the longest level's are made.
static WHITE: LazyLock<Vec<u8>> =
    LazyLock::new(|| seq::whitening_prefix(seq::HF_SEED, longest_k()));

fn longest_k() -> usize {
    Bandwidth::ALL
        .iter()
        .flat_map(|&bw| bw.levels().map(move |r| bw.level(r).k as usize))
        .max()
        .unwrap_or(0)
}
static PSK_PHASORS: LazyLock<Phasors> = LazyLock::new(|| phasors(seq::psk_phasor_index()));
static OFDM_PHASORS: LazyLock<Phasors> = LazyLock::new(|| phasors(seq::ofdm_phasor_index()));

fn phasors<const N: usize>(idx: Vec<[u8; N]>) -> Phasors {
    Phasors::new(&idx, |d| {
        num_complex::Complex64::from_polar(1.0, 2.0 * PI * f64::from(d) / 128.0)
    })
}

/// The record tables for `bw`; each record's are made when first used
/// (ShackBox port, see [`LazyTables`]).
pub fn tables(bw: Bandwidth) -> &'static LazyTables {
    hf_lazy(bw)
}

pub fn whitening() -> &'static [u8] {
    &WHITE
}

/// Makes the tables every session needs (the record tables are made as
/// each record is first used).
pub fn warm(_bw: Bandwidth) {
    whitening();
    psk_phasors();
    ofdm_phasors();
}

pub fn psk_phasors() -> &'static Phasors {
    &PSK_PHASORS
}

pub fn ofdm_phasors() -> &'static Phasors {
    &OFDM_PHASORS
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn whitening_kept_is_xaras_prefix_long_enough_for_every_level() {
        let full = seq::whitening(seq::HF_SEED);
        let kept = whitening();
        assert_eq!(kept, &full[..kept.len()]);
        for bw in Bandwidth::ALL {
            for r in bw.levels() {
                assert!(bw.level(r).k as usize <= kept.len(), "{bw:?} {r}");
            }
        }
        assert!(kept.len() < full.len());
    }
}
