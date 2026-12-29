//! GSM 06.10 full-rate (RPE-LTP) speech codec.
//!
//! A `no_std`, allocation-free, bit-exact implementation of the ETSI/3GPP
//! Full Rate speech transcoder (GSM 06.10, published as 3GPP TS 46.010 /
//! ETSI EN 300 961). It encodes 20 ms frames of 160 linear 13-bit PCM
//! samples (8 kHz) into 76 parameters (260 bits) and decodes them back to
//! 160 samples.
//!
//! The codec was written from the ETSI specification's normative fixed-point
//! description (clause 5, "Computational details") and its tables (clause
//! 5.4); the homing frames (clause 4) are used as a self-contained
//! known-answer test. No other GSM implementation (libgsm, SvxLink, the
//! ETSI reference C, or any other) was read or copied. See
//! `docs/cloud/gsm610.md` and `docs/PROVENANCE.md`.
//!
//! Everything is integer arithmetic (16- and 32-bit, saturating), so the
//! codec needs no floating point and crosses no C interface by value. All
//! fallible-looking steps saturate rather than panic, and every array
//! index is bounded, so a call cannot panic on malformed `Params` even in a
//! debug build.
//!
//! The intended consumer is EchoLink voice (GSM 06.10 is EchoLink's audio
//! codec); nothing here connects to a network or keys a radio. The on-the-
//! wire frame layout ([`Frame`]) follows the common 33-byte packing used by
//! the de-facto reference (a 4-bit `0xD` signature nibble followed by the
//! parameters in the specification's bit-allocation order); confirm it
//! against the specific peer before relying on it for interop.

#![no_std]
#![forbid(unsafe_code)]

mod fixed;
mod tables;

use fixed::{
    abs_s, add, div_s, l_add, l_mac, l_mult, l_shl, l_shr, l_sub, mult, mult_r, norm, shl, shr, sub,
};
use tables::{A, B, DLB, FAC, H, INVA, LARC_BITS, MAC, MIC, NRFAC, QLB};

/// Samples in one 20 ms frame.
pub const FRAME_SAMPLES: usize = 160;
/// Bytes in one packed frame ([`Frame`]).
pub const FRAME_BYTES: usize = 33;
/// The 4-bit signature nibble at the top of a packed frame.
pub const MAGIC: u8 = 0xD;

/// The coded parameters of one 5 ms sub-segment (40 samples).
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Sub {
    /// LTP lag `Nc` (40..=120 as produced by the encoder).
    pub nc: i16,
    /// LTP gain code `bc` (0..=3).
    pub bc: i16,
    /// RPE grid position `Mc` (0..=3).
    pub mc: i16,
    /// Block maximum code `xmaxc` (0..=63).
    pub xmaxc: i16,
    /// The 13 RPE pulse codes `xMc` (each 0..=7).
    pub xmc: [i16; 13],
}

/// The 76 coded parameters of one GSM 06.10 frame.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Params {
    /// The 8 quantised Log.-Area-Ratio codes `LARc` (transmitted,
    /// non-negative, offset by `MIC`).
    pub larc: [i16; 8],
    /// The four sub-segments.
    pub sub: [Sub; 4],
}

// ---- Shared LPC / LAR helpers (used by both encoder and decoder) --------

/// 5.2.6: one reflection coefficient to its Log.-Area Ratio.
fn r_to_lar(r: i16) -> i16 {
    let temp = abs_s(r);
    let t = if temp < 22118 {
        shr(temp, 1)
    } else if temp < 31130 {
        sub(temp, 11059)
    } else {
        shl(sub(temp, 26112), 2)
    };
    if r < 0 {
        sub(0, t)
    } else {
        t
    }
}

/// 5.2.7: quantise and code one Log.-Area Ratio, returning the transmitted
/// (non-negative) `LARc`.
fn quant_lar(lar: i16, i: usize) -> i16 {
    let mut temp = mult(A[i], lar);
    temp = add(temp, B[i]);
    temp = add(temp, 256);
    let mut larc = shr(temp, 9);
    if larc > MAC[i] {
        larc = MAC[i];
    }
    if larc < MIC[i] {
        larc = MIC[i];
    }
    sub(larc, MIC[i])
}

/// 5.2.8: decode one transmitted `LARc` back to the quantised LAR
/// (`LARpp`).
fn decode_lar(larc: i16, i: usize) -> i16 {
    let mut temp1 = shl(add(larc, MIC[i]), 10);
    let temp2 = shl(B[i], 1);
    temp1 = sub(temp1, temp2);
    temp1 = mult_r(INVA[i], temp1);
    add(temp1, temp1)
}

/// 5.2.9.1: interpolate the previous and current `LARpp` into `LARp` for
/// one of the four sample ranges (`rid` 0 = samples 0..12, 1 = 13..26,
/// 2 = 27..39, 3 = 40..159).
fn interpolate(prev: &[i16; 8], cur: &[i16; 8], rid: u8) -> [i16; 8] {
    let mut larp = [0i16; 8];
    let mut i = 0;
    while i < 8 {
        larp[i] = match rid {
            0 => add(add(shr(prev[i], 2), shr(cur[i], 2)), shr(prev[i], 1)),
            1 => add(shr(prev[i], 1), shr(cur[i], 1)),
            2 => add(add(shr(prev[i], 2), shr(cur[i], 2)), shr(cur[i], 1)),
            _ => cur[i],
        };
        i += 1;
    }
    larp
}

/// 5.2.9.2: one `LARp` to its reflection coefficient `rp`.
fn lar_to_rp(larp: &[i16; 8]) -> [i16; 8] {
    let mut rp = [0i16; 8];
    let mut i = 0;
    while i < 8 {
        let temp = abs_s(larp[i]);
        let t = if temp < 11059 {
            shl(temp, 1)
        } else if temp < 20070 {
            add(temp, 11059)
        } else {
            add(shr(temp, 2), 26112)
        };
        rp[i] = if larp[i] < 0 { sub(0, t) } else { t };
        i += 1;
    }
    rp
}

/// Decode `xmaxc` into the `(exp, mant)` pair used to normalise the RPE
/// block (the tail of 5.2.15, also 5.2.16). `mant` is returned in 0..=7.
fn decode_xmaxc(xmaxc: i16) -> (i16, i16) {
    let mut exp = 0i16;
    if xmaxc > 15 {
        exp = sub(shr(xmaxc, 3), 1);
    }
    let mut mant = sub(xmaxc, shl(exp, 3));
    if mant == 0 {
        exp = -4;
        mant = 15;
    } else {
        let mut itest = 0i16;
        let mut i = 0;
        while i < 3 {
            if mant > 7 {
                itest = 1;
            }
            if itest == 0 {
                mant = add(shl(mant, 1), 1);
                exp = sub(exp, 1);
            }
            i += 1;
        }
    }
    mant = sub(mant, 8);
    (exp, mant)
}

/// 5.2.16: APCM inverse quantisation of the 13 RPE pulse codes.
fn apcm_inverse(xmc: &[i16; 13], exp: i16, mant: i16) -> [i16; 13] {
    let fac = FAC[(mant & 7) as usize];
    let t2 = sub(6, exp);
    let t3 = shl(1, sub(t2, 1));
    let mut out = [0i16; 13];
    let mut i = 0;
    while i < 13 {
        let mut t = sub(shl(xmc[i], 1), 7);
        t = shl(t, 12);
        t = mult_r(fac, t);
        t = add(t, t3);
        out[i] = shr(t, t2);
        i += 1;
    }
    out
}

// ---- Encoder ------------------------------------------------------------

/// A GSM 06.10 encoder. One per audio stream; it carries filter state
/// across frames.
#[derive(Clone)]
pub struct Encoder {
    /// Offset-compensation state (previous input sample).
    z1: i16,
    /// Offset-compensation accumulator.
    l_z2: i32,
    /// Pre-emphasis state (previous offset-compensated sample).
    mp: i16,
    /// Previous frame's `LARpp`, for interpolation.
    lar_pp_prev: [i16; 8],
    /// Short-term analysis lattice state.
    u: [i16; 8],
    /// Reconstructed short-term residual history (last 120 samples).
    dp: [i16; 120],
}

impl Default for Encoder {
    fn default() -> Self {
        Self::new()
    }
}

impl Encoder {
    /// A fresh encoder with all state zeroed (the GSM reset state).
    pub const fn new() -> Self {
        Encoder {
            z1: 0,
            l_z2: 0,
            mp: 0,
            lar_pp_prev: [0; 8],
            u: [0; 8],
            dp: [0; 120],
        }
    }

    /// Reset all state to the initial (reset) condition.
    pub fn reset(&mut self) {
        *self = Encoder::new();
    }

    /// Encode one 20 ms frame of 160 PCM samples into its parameters.
    pub fn encode(&mut self, input: &[i16; FRAME_SAMPLES]) -> Params {
        // 5.2.1 downscaling, 5.2.2 offset compensation, 5.2.3 pre-emphasis.
        let mut s = [0i16; FRAME_SAMPLES];
        let mut k = 0;
        while k < FRAME_SAMPLES {
            let so = (((input[k] as i32) >> 3) << 2) as i16;
            // offset compensation (DC-notch high-pass, extended precision)
            let s1 = sub(so, self.z1);
            self.z1 = so;
            let l_s2_0 = (s1 as i32) << 15;
            let msp = (self.l_z2 >> 15) as i16;
            let lsp = l_sub(self.l_z2, (msp as i32) << 15);
            let temp = mult_r(lsp as i16, 32735);
            let l_s2 = l_add(l_s2_0, temp as i32);
            self.l_z2 = l_add(l_shr(l_mult(msp, 32735), 1), l_s2);
            let sof = (l_add(self.l_z2, 16384) >> 15) as i16;
            // pre-emphasis
            s[k] = add(sof, mult_r(self.mp, -28180));
            self.mp = sof;
            k += 1;
        }

        // 5.2.4 autocorrelation (with dynamic scaling) and 5.2.5 Schur.
        let r = autocorr_schur(&mut s);

        // 5.2.6 r -> LAR, 5.2.7 LAR -> LARc (transmitted), 5.2.8 LARc ->
        // LARpp (the encoder's own copy of what the decoder will use).
        let mut larc = [0i16; 8];
        let mut larpp = [0i16; 8];
        let mut i = 0;
        while i < 8 {
            let lar = r_to_lar(r[i]);
            larc[i] = quant_lar(lar, i);
            larpp[i] = decode_lar(larc[i], i);
            i += 1;
        }

        // 5.2.9/5.2.10 short-term analysis filter over the four ranges,
        // producing the residual d[0..159].
        let mut d = [0i16; FRAME_SAMPLES];
        let ranges: [(usize, usize, u8); 4] = [(0, 13, 0), (13, 27, 1), (27, 40, 2), (40, 160, 3)];
        for &(start, end, rid) in ranges.iter() {
            let larp = interpolate(&self.lar_pp_prev, &larpp, rid);
            let rp = lar_to_rp(&larp);
            let mut n = start;
            while n < end {
                let mut di = s[n];
                let mut sav = di;
                let mut j = 0;
                while j < 8 {
                    let temp = add(self.u[j], mult_r(rp[j], di));
                    di = add(di, mult_r(rp[j], self.u[j]));
                    self.u[j] = sav;
                    sav = temp;
                    j += 1;
                }
                d[n] = di;
                n += 1;
            }
        }
        self.lar_pp_prev = larpp;

        // The four sub-segments: LTP, weighting, RPE grid, APCM.
        let mut subs = [Sub::default(); 4];
        let mut j = 0;
        while j < 4 {
            subs[j] = self.encode_subframe(&d, j * 40);
            j += 1;
        }

        Params { larc, sub: subs }
    }

    /// One 40-sample sub-segment of the encoder (clauses 5.2.11 - 5.2.18).
    fn encode_subframe(&mut self, d: &[i16; FRAME_SAMPLES], base: usize) -> Sub {
        // 5.2.11 LTP lag and gain.
        let mut dmax = 0i16;
        let mut k = 0;
        while k < 40 {
            let a = abs_s(d[base + k]);
            if a > dmax {
                dmax = a;
            }
            k += 1;
        }
        let scal = if dmax == 0 {
            0
        } else {
            let t = norm((dmax as i32) << 16);
            if t > 6 {
                0
            } else {
                sub(6, t)
            }
        };
        let mut wt = [0i16; 40];
        k = 0;
        while k < 40 {
            wt[k] = shr(d[base + k], scal);
            k += 1;
        }
        // lag search 40..=120 (first maximum wins)
        let mut l_max = 0i32;
        let mut nc = 40i16;
        let mut lambda = 40i16;
        while lambda <= 120 {
            let mut acc = 0i32;
            k = 0;
            while k < 40 {
                let idx = (k as i32 - lambda as i32 + 120) as usize;
                acc = l_mac(acc, wt[k], self.dp[idx]);
                k += 1;
            }
            if acc > l_max {
                nc = lambda;
                l_max = acc;
            }
            lambda += 1;
        }
        l_max = l_shr(l_max, sub(6, scal));
        // power of the chosen history segment
        let mut l_power = 0i32;
        k = 0;
        while k < 40 {
            let idx = (k as i32 - nc as i32 + 120) as usize;
            let w = shr(self.dp[idx], 3);
            l_power = l_mac(l_power, w, w);
            k += 1;
        }
        // gain code
        let bc = if l_max <= 0 {
            0i16
        } else if l_max >= l_power {
            3
        } else {
            let t = norm(l_power);
            let rr = (l_shl(l_max, t) >> 16) as i16;
            let ss = (l_shl(l_power, t) >> 16) as i16;
            let mut b = 3i16;
            let mut i = 0;
            while i < 3 {
                if rr <= mult(ss, DLB[i]) {
                    b = i as i16;
                    break;
                }
                i += 1;
            }
            b
        };

        // 5.2.12 long-term analysis filtering -> residual e, and dpp (kept
        // for the reconstruction update).
        let bp = QLB[bc as usize];
        let mut dpp = [0i16; 40];
        let mut e = [0i16; 40];
        k = 0;
        while k < 40 {
            let idx = (k as i32 - nc as i32 + 120) as usize;
            dpp[k] = mult_r(bp, self.dp[idx]);
            e[k] = sub(d[base + k], dpp[k]);
            k += 1;
        }

        // 5.2.13 weighting filter -> x.
        let mut wtb = [0i16; 50];
        k = 0;
        while k < 40 {
            wtb[5 + k] = e[k];
            k += 1;
        }
        let mut x = [0i16; 40];
        k = 0;
        while k < 40 {
            let mut l_result = 8192i32;
            let mut i = 0;
            while i < 11 {
                l_result = l_mac(l_result, wtb[k + i], H[i]);
                i += 1;
            }
            l_result = l_add(l_result, l_result);
            l_result = l_add(l_result, l_result);
            x[k] = (l_result >> 16) as i16;
            k += 1;
        }

        // 5.2.14 RPE grid selection.
        let mut em = 0i32;
        let mut mc = 0i16;
        let mut m = 0i16;
        while m < 4 {
            let mut acc = 0i32;
            let mut i = 0;
            while i < 13 {
                let t = shr(x[m as usize + 3 * i], 2);
                acc = l_mac(acc, t, t);
                i += 1;
            }
            if acc > em {
                mc = m;
                em = acc;
            }
            m += 1;
        }
        let mut xm = [0i16; 13];
        let mut i = 0;
        while i < 13 {
            xm[i] = x[mc as usize + 3 * i];
            i += 1;
        }

        // 5.2.15 APCM quantisation.
        let mut xmax = 0i16;
        i = 0;
        while i < 13 {
            let a = abs_s(xm[i]);
            if a > xmax {
                xmax = a;
            }
            i += 1;
        }
        let mut exp = 0i16;
        let mut temp = shr(xmax, 9);
        let mut itest = 0i16;
        i = 0;
        while i < 6 {
            if temp <= 0 {
                itest = 1;
            }
            temp = shr(temp, 1);
            if itest == 0 {
                exp = add(exp, 1);
            }
            i += 1;
        }
        let xmaxc = add(shr(xmax, add(exp, 5)), shl(exp, 3));
        let (exp_n, mant_n) = decode_xmaxc(xmaxc);
        let t1 = sub(6, exp_n);
        let nrf = NRFAC[mant_n as usize];
        let mut xmc = [0i16; 13];
        i = 0;
        while i < 13 {
            let mut t = shl(xm[i], t1);
            t = mult(t, nrf);
            xmc[i] = add(shr(t, 12), 4);
            i += 1;
        }

        // 5.2.16/5.2.17 reconstruct the quantised RPE block (ep).
        let xmp = apcm_inverse(&xmc, exp_n, mant_n);
        let mut ep = [0i16; 40];
        i = 0;
        while i < 13 {
            ep[mc as usize + 3 * i] = xmp[i];
            i += 1;
        }

        // 5.2.18 update the reconstructed residual history.
        let mut dp_new = [0i16; 40];
        k = 0;
        while k < 40 {
            dp_new[k] = add(ep[k], dpp[k]);
            k += 1;
        }
        k = 0;
        while k < 80 {
            self.dp[k] = self.dp[k + 40];
            k += 1;
        }
        k = 0;
        while k < 40 {
            self.dp[80 + k] = dp_new[k];
            k += 1;
        }

        Sub {
            nc,
            bc,
            mc,
            xmaxc,
            xmc,
        }
    }
}

/// 5.2.4 + 5.2.5: autocorrelation of the pre-processed signal (modifying
/// `s` in place as the spec does) followed by the Schur recursion, giving
/// the 8 reflection coefficients.
fn autocorr_schur(s: &mut [i16; FRAME_SAMPLES]) -> [i16; 8] {
    // 5.2.4 scaling to avoid overflow.
    let mut smax = 0i16;
    let mut k = 0;
    while k < FRAME_SAMPLES {
        let a = abs_s(s[k]);
        if a > smax {
            smax = a;
        }
        k += 1;
    }
    let scalauto = if smax == 0 {
        0
    } else {
        sub(4, norm((smax as i32) << 16))
    };
    if scalauto > 0 {
        let temp = shr(16384, sub(scalauto, 1));
        k = 0;
        while k < FRAME_SAMPLES {
            s[k] = mult_r(s[k], temp);
            k += 1;
        }
    }

    // autocorrelation lags 0..8
    let mut l_acf = [0i32; 9];
    let mut lag = 0usize;
    while lag < 9 {
        let mut acc = 0i32;
        let mut i = lag;
        while i < FRAME_SAMPLES {
            acc = l_mac(acc, s[i], s[i - lag]);
            i += 1;
        }
        l_acf[lag] = acc;
        lag += 1;
    }

    // undo the scaling of s (it is reused by the short-term filter)
    if scalauto > 0 {
        k = 0;
        while k < FRAME_SAMPLES {
            s[k] = shl(s[k], scalauto);
            k += 1;
        }
    }

    let mut r = [0i16; 8];
    if l_acf[0] == 0 {
        return r;
    }

    // 5.2.5 normalise the autocorrelation into 16-bit ACF.
    let nrm = norm(l_acf[0]);
    let mut acf = [0i16; 9];
    let mut i = 0;
    while i < 9 {
        acf[i] = (l_shl(l_acf[i], nrm) >> 16) as i16;
        i += 1;
    }

    // Schur recursion.
    let mut p = [0i16; 9];
    let mut kk = [0i16; 9];
    i = 0;
    while i < 9 {
        p[i] = acf[i];
        i += 1;
    }
    i = 1;
    while i < 8 {
        kk[9 - i] = acf[i];
        i += 1;
    }
    let mut n = 1usize;
    while n <= 8 {
        if p[0] < abs_s(p[1]) {
            break;
        }
        let mut rn = div_s(abs_s(p[1]), p[0]);
        if p[1] > 0 {
            rn = sub(0, rn);
        }
        r[n - 1] = rn;
        if n == 8 {
            break;
        }
        p[0] = add(p[0], mult_r(p[1], rn));
        let mut m = 1usize;
        while m <= 8 - n {
            let pm1 = p[m + 1];
            let k9m = kk[9 - m];
            p[m] = add(pm1, mult_r(k9m, rn));
            kk[9 - m] = add(k9m, mult_r(pm1, rn));
            m += 1;
        }
        n += 1;
    }
    r
}

// ---- Decoder ------------------------------------------------------------

/// A GSM 06.10 decoder. One per audio stream; it carries filter state
/// across frames.
#[derive(Clone)]
pub struct Decoder {
    /// Previous frame's `LARpp`, for interpolation.
    lar_pp_prev: [i16; 8],
    /// Reconstructed short-term residual history (last 120 samples).
    drp: [i16; 120],
    /// Previous LTP lag, used when a received lag is out of range.
    nrp: i16,
    /// Short-term synthesis lattice state.
    v: [i16; 9],
    /// De-emphasis state.
    msr: i16,
}

impl Default for Decoder {
    fn default() -> Self {
        Self::new()
    }
}

impl Decoder {
    /// A fresh decoder with all state zeroed (the GSM reset state).
    pub const fn new() -> Self {
        Decoder {
            lar_pp_prev: [0; 8],
            drp: [0; 120],
            nrp: 40,
            v: [0; 9],
            msr: 0,
        }
    }

    /// Reset all state to the initial (reset) condition.
    pub fn reset(&mut self) {
        *self = Decoder::new();
    }

    /// Decode one frame of parameters back into 160 PCM samples.
    pub fn decode(&mut self, p: &Params) -> [i16; FRAME_SAMPLES] {
        // 5.2.8 decode the LARs.
        let mut larpp = [0i16; 8];
        let mut i = 0;
        while i < 8 {
            larpp[i] = decode_lar(p.larc[i], i);
            i += 1;
        }

        // 5.3.1 RPE decode + 5.3.2 LTP synthesis per sub-segment.
        let mut dr = [0i16; FRAME_SAMPLES];
        let mut j = 0;
        while j < 4 {
            let sb = &p.sub[j];
            let (exp, mant) = decode_xmaxc(sb.xmaxc);
            let xmp = apcm_inverse(&sb.xmc, exp, mant);
            let mut erp = [0i16; 40];
            let mc = (sb.mc & 3) as usize;
            let mut t = 0;
            while t < 13 {
                erp[mc + 3 * t] = xmp[t];
                t += 1;
            }
            let mut nr = sb.nc;
            if !(40..=120).contains(&nr) {
                nr = self.nrp;
            }
            self.nrp = nr;
            let brp = QLB[(sb.bc & 3) as usize];
            let mut k = 0;
            while k < 40 {
                let idx = (k as i32 - nr as i32 + 120) as usize;
                let dpp = mult_r(brp, self.drp[idx]);
                dr[j * 40 + k] = add(erp[k], dpp);
                k += 1;
            }
            // slide the history
            k = 0;
            while k < 80 {
                self.drp[k] = self.drp[k + 40];
                k += 1;
            }
            k = 0;
            while k < 40 {
                self.drp[80 + k] = dr[j * 40 + k];
                k += 1;
            }
            j += 1;
        }

        // 5.3.3 reflection coefficients + 5.3.4 short-term synthesis.
        let mut srsig = [0i16; FRAME_SAMPLES];
        let ranges: [(usize, usize, u8); 4] = [(0, 13, 0), (13, 27, 1), (27, 40, 2), (40, 160, 3)];
        for &(start, end, rid) in ranges.iter() {
            let larp = interpolate(&self.lar_pp_prev, &larpp, rid);
            let rp = lar_to_rp(&larp);
            let mut n = start;
            while n < end {
                let mut sri = dr[n];
                let mut i2 = 1usize;
                while i2 <= 8 {
                    let rr = rp[8 - i2];
                    sri = sub(sri, mult_r(rr, self.v[8 - i2]));
                    self.v[9 - i2] = add(self.v[8 - i2], mult_r(rr, sri));
                    i2 += 1;
                }
                srsig[n] = sri;
                self.v[0] = sri;
                n += 1;
            }
        }
        self.lar_pp_prev = larpp;

        // 5.3.5 de-emphasis, 5.3.6 upscaling, 5.3.7 truncation.
        let mut out = [0i16; FRAME_SAMPLES];
        let mut k = 0;
        while k < FRAME_SAMPLES {
            self.msr = add(srsig[k], mult_r(self.msr, 28180));
            let srop = add(self.msr, self.msr);
            out[k] = (((srop as i32) >> 3) << 3) as i16;
            k += 1;
        }
        out
    }
}

// ---- Frame packing ------------------------------------------------------

/// A packed 33-byte GSM 06.10 frame and the (de)serialisation between it
/// and [`Params`].
///
/// The layout is the common 33-byte form: a 4-bit `0xD` signature nibble
/// followed by the 260 payload bits in the specification's bit-allocation
/// order (LARc 1..8, then for each of the four sub-segments `Nc`, `bc`,
/// `Mc`, `xmaxc`, and the 13 `xMc`), each field packed most-significant-bit
/// first.
pub struct Frame;

struct BitWriter {
    buf: [u8; FRAME_BYTES],
    pos: usize,
}

impl BitWriter {
    fn new() -> Self {
        BitWriter {
            buf: [0; FRAME_BYTES],
            pos: 0,
        }
    }
    fn put(&mut self, val: u16, bits: u8) {
        let mut b = bits as i32;
        while b > 0 {
            b -= 1;
            let bit = ((val >> (b as u32)) & 1) as u8;
            let byte = self.pos >> 3;
            let off = 7 - (self.pos & 7);
            if byte < FRAME_BYTES {
                self.buf[byte] |= bit << off;
            }
            self.pos += 1;
        }
    }
}

struct BitReader<'a> {
    buf: &'a [u8; FRAME_BYTES],
    pos: usize,
}

impl<'a> BitReader<'a> {
    fn new(buf: &'a [u8; FRAME_BYTES]) -> Self {
        BitReader { buf, pos: 0 }
    }
    fn get(&mut self, bits: u8) -> u16 {
        let mut v = 0u16;
        let mut b = bits;
        while b > 0 {
            b -= 1;
            let byte = self.pos >> 3;
            let off = 7 - (self.pos & 7);
            let bit = if byte < FRAME_BYTES {
                (self.buf[byte] >> off) & 1
            } else {
                0
            };
            v = (v << 1) | bit as u16;
            self.pos += 1;
        }
        v
    }
}

impl Frame {
    /// Pack parameters into the 33-byte wire form.
    pub fn pack(p: &Params) -> [u8; FRAME_BYTES] {
        let mut w = BitWriter::new();
        w.put(MAGIC as u16, 4);
        let mut i = 0;
        while i < 8 {
            w.put(p.larc[i] as u16, LARC_BITS[i]);
            i += 1;
        }
        let mut j = 0;
        while j < 4 {
            let sb = &p.sub[j];
            w.put(sb.nc as u16, 7);
            w.put(sb.bc as u16, 2);
            w.put(sb.mc as u16, 2);
            w.put(sb.xmaxc as u16, 6);
            let mut t = 0;
            while t < 13 {
                w.put(sb.xmc[t] as u16, 3);
                t += 1;
            }
            j += 1;
        }
        w.buf
    }

    /// Unpack the 33-byte wire form into parameters. Every field is masked
    /// to its bit width, so any byte sequence decodes without panicking.
    pub fn unpack(buf: &[u8; FRAME_BYTES]) -> Params {
        let mut r = BitReader::new(buf);
        let _magic = r.get(4);
        let mut larc = [0i16; 8];
        let mut i = 0;
        while i < 8 {
            larc[i] = r.get(LARC_BITS[i]) as i16;
            i += 1;
        }
        let mut subs = [Sub::default(); 4];
        let mut j = 0;
        while j < 4 {
            let nc = r.get(7) as i16;
            let bc = r.get(2) as i16;
            let mc = r.get(2) as i16;
            let xmaxc = r.get(6) as i16;
            let mut xmc = [0i16; 13];
            let mut t = 0;
            while t < 13 {
                xmc[t] = r.get(3) as i16;
                t += 1;
            }
            subs[j] = Sub {
                nc,
                bc,
                mc,
                xmaxc,
                xmc,
            };
            j += 1;
        }
        Params { larc, sub: subs }
    }

    /// The 4-bit signature nibble of a packed frame (should be [`MAGIC`]).
    pub fn signature(buf: &[u8; FRAME_BYTES]) -> u8 {
        buf[0] >> 4
    }
}
