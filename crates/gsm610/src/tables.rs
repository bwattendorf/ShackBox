//! The numeric constant tables of GSM 06.10, from clause 5.4 of the ETSI
//! standard (3GPP TS 46.010). These are the specification's own tables,
//! transcribed from the published standard, not from any implementation.
//!
//! Arrays are 0-indexed; where the spec numbers a table `[1..8]` the
//! element here at index `i` is the spec's element `i+1`.

/// Table 5.1: slope `A` for the Log.-Area-Ratio quantisation (`[1..8]`).
pub const A: [i16; 8] = [20480, 20480, 20480, 20480, 13964, 15360, 8534, 9036];
/// Table 5.1: offset `B` for the Log.-Area-Ratio quantisation (`[1..8]`).
pub const B: [i16; 8] = [0, 0, 2048, -2560, 94, -1792, -341, -1144];
/// Table 5.1: minimum LARc code `MIC` (`[1..8]`).
pub const MIC: [i16; 8] = [-32, -32, -16, -16, -8, -8, -4, -4];
/// Table 5.1: maximum LARc code `MAC` (`[1..8]`).
pub const MAC: [i16; 8] = [31, 31, 15, 15, 7, 7, 3, 3];
/// Table 5.2: inverse of `A` for decoding the LARc (`[1..8]`).
pub const INVA: [i16; 8] = [13107, 13107, 13107, 13107, 19223, 17476, 31454, 29708];

/// Table 5.3a: LTP gain decision levels (used when quantising the gain).
pub const DLB: [i16; 4] = [6554, 16384, 26214, 32767];
/// Table 5.3b: LTP gain quantising/reconstruction levels (used when
/// decoding the gain code `bc`).
pub const QLB: [i16; 4] = [3277, 11469, 21299, 32767];

/// Table 5.4: the RPE block weighting filter (11 symmetric FIR taps).
pub const H: [i16; 11] = [-134, -374, 0, 2054, 5741, 8192, 5741, 2054, 0, -374, -134];

/// Table 5.5: normalising factors for the APCM quantiser mantissa.
pub const NRFAC: [i16; 8] = [29128, 26215, 23832, 21846, 20165, 18725, 17476, 16384];
/// Table 5.6: the APCM inverse-quantiser mantissa factors.
pub const FAC: [i16; 8] = [18431, 20479, 22527, 24575, 26623, 28671, 30719, 32767];

/// Bit width of each transmitted LARc parameter (`[1..8]`), from the bit
/// allocation table (clause 1.1). Equal to `log2(MAC - MIC + 1)`.
pub const LARC_BITS: [u8; 8] = [6, 6, 5, 5, 4, 4, 3, 3];
