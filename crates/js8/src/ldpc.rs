//! Belief-propagation (sum-product) decoding of JS8's LDPC(174,87) code.
//!
//! Soft values are log-likelihood ratios, positive meaning the bit is
//! probably 1 (as JS8Core's `belief_propagation`). Messages pass between the
//! 174 bit nodes and the 87 checks until every check holds, or the rounds
//! run out, or the failing checks stop falling (JS8Core's early stop: five
//! rounds without improvement, after ten, with more than 15 failing).

use crate::code::{failed_checks, CHECK_BITS, CHECK_LEN, M, N};
use crate::tables::BIT_CHECKS;

/// Where bit `n`'s `k`-th check keeps the bit among its own (the reverse
/// edge), derived from the tables.
const fn reverse_slots() -> [[u8; 3]; N] {
    let mut s = [[0u8; 3]; N];
    let mut n = 0;
    while n < N {
        let mut k = 0;
        while k < 3 {
            let m = BIT_CHECKS[n][k] as usize;
            let mut j = 0;
            while j < CHECK_LEN[m] as usize {
                if CHECK_BITS[m][j] as usize == n {
                    s[n][k] = j as u8;
                }
                j += 1;
            }
            k += 1;
        }
        n += 1;
    }
    s
}

const SLOT: [[u8; 3]; N] = reverse_slots();

/// For check `m`'s `j`-th bit, which of that bit's three checks `m` is.
const fn which_check() -> [[u8; 7]; M] {
    let mut w = [[0u8; 7]; M];
    let mut m = 0;
    while m < M {
        let mut j = 0;
        while j < CHECK_LEN[m] as usize {
            let n = CHECK_BITS[m][j] as usize;
            let mut k = 0;
            while k < 3 {
                if BIT_CHECKS[n][k] as usize == m {
                    w[m][j] = k as u8;
                }
                k += 1;
            }
            j += 1;
        }
        m += 1;
    }
    w
}

const WHICH: [[u8; 7]; M] = which_check();

/// Decode `llr` (174 values). The corrected bits if every check holds within
/// `max_iters` rounds. The all-zeros word (a codeword, but never a frame:
/// its CRC would not be zero) is refused.
pub fn decode(llr: &[f32; N], max_iters: u32) -> Option<[u8; N]> {
    let mut to_bit = [[0.0f32; 3]; N];
    let mut tanh_to_check = [[0.0f32; 7]; M];
    let mut bits = [0u8; N];
    let mut stalled = 0;
    let mut prev = 0usize;
    for iter in 0..=max_iters {
        let mut ones = 0;
        let mut post = [0.0f32; N];
        for n in 0..N {
            let t = llr[n] + to_bit[n][0] + to_bit[n][1] + to_bit[n][2];
            post[n] = t;
            bits[n] = (t > 0.0) as u8;
            ones += bits[n] as u32;
        }
        let failed = failed_checks(&bits);
        if failed == 0 {
            return if ones == 0 { None } else { Some(bits) };
        }
        if iter > 0 {
            stalled = if failed < prev { 0 } else { stalled + 1 };
            if stalled >= 5 && iter >= 10 && failed > 15 {
                return None;
            }
        }
        prev = failed;
        if iter == max_iters {
            break;
        }
        // Bit -> check: the bit's belief less what that check told it.
        for m in 0..M {
            for j in 0..CHECK_LEN[m] as usize {
                let n = CHECK_BITS[m][j] as usize;
                let k = WHICH[m][j] as usize;
                let v = post[n] - to_bit[n][k];
                tanh_to_check[m][j] = libm::tanhf(-v / 2.0);
            }
        }
        // Check -> bit: the product of the other bits' tanh.
        for n in 0..N {
            for k in 0..3 {
                let m = BIT_CHECKS[n][k] as usize;
                let me = SLOT[n][k] as usize;
                let mut p = 1.0f32;
                for (j, &t) in tanh_to_check[m][..CHECK_LEN[m] as usize].iter().enumerate() {
                    if j != me {
                        p *= t;
                    }
                }
                let p = p.clamp(-0.999_999, 0.999_999);
                to_bit[n][k] = 2.0 * libm::atanhf(-p);
            }
        }
    }
    None
}
