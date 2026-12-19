use crate::prelude::*;
pub mod ctrl;
pub mod frame;
pub mod fsk;
pub mod level;
pub mod ofdm;
pub mod psk;
pub mod rx;
pub mod tx;

use crate::dat::{RecordTables, hf_tables};
use crate::seq;
use level::Bandwidth;
use core::f64::consts::PI;
use crate::sync::{LazyLock, OnceLock};

pub use crate::phasor::Phasors;

static TABLES: [OnceLock<Vec<RecordTables>>; 3] = [OnceLock::new(), OnceLock::new(), OnceLock::new()];
static WHITE: LazyLock<Vec<u8>> = LazyLock::new(|| seq::whitening(seq::HF_SEED));
static PSK_PHASORS: LazyLock<Phasors> = LazyLock::new(|| phasors(seq::psk_phasor_index()));
static OFDM_PHASORS: LazyLock<Phasors> = LazyLock::new(|| phasors(seq::ofdm_phasor_index()));

fn phasors<const N: usize>(idx: Vec<[u8; N]>) -> Phasors {
    Phasors::new(&idx, |d| num_complex::Complex64::from_polar(1.0, 2.0 * PI * f64::from(d) / 128.0))
}

pub fn tables(bw: Bandwidth) -> &'static [RecordTables] {
    TABLES[bw as usize].get_or_init(|| hf_tables(bw))
}

pub fn whitening() -> &'static [u8] {
    &WHITE
}

pub fn warm(bw: Bandwidth) {
    tables(bw);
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
