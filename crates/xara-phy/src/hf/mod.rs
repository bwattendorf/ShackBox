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
use level::Bandwidth;
use core::f64::consts::PI;
use crate::sync::LazyLock;

pub use crate::phasor::Phasors;

static WHITE: LazyLock<Vec<u8>> = LazyLock::new(|| seq::whitening(seq::HF_SEED));
static PSK_PHASORS: LazyLock<Phasors> = LazyLock::new(|| phasors(seq::psk_phasor_index()));
static OFDM_PHASORS: LazyLock<Phasors> = LazyLock::new(|| phasors(seq::ofdm_phasor_index()));

fn phasors<const N: usize>(idx: Vec<[u8; N]>) -> Phasors {
    Phasors::new(&idx, |d| num_complex::Complex64::from_polar(1.0, 2.0 * PI * f64::from(d) / 128.0))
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
