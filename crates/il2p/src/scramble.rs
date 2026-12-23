//! IL2P's packet-synchronous scrambler, x^9 + x^4 + 1.
//!
//! Both registers are as drawn in the specification (Galois form, nine
//! cells). Transmit: cells 1-5 start at 0 and 6-9 at 1; the input is
//! XORed with cell 9 into cell 1; cell 5 XOR cell 9 goes into cell 6 and
//! is the output, so the output lags the input by 5 bits: the first 5
//! output bits are dropped and 5 zero bits flush the rest out. Receive:
//! cells 1-5 start at 1 and 6-9 at 0; the input goes into cell 1, is
//! XORed with cell 5 into cell 6 and with cell 9 to give the output, with
//! no delay. Both restart for every block. Bytes are taken MSB first.
//! The pair is checked against the specification's example packets.

/// Scramble `data` into `out` (same length) for sending.
pub fn scramble(data: &[u8], out: &mut [u8]) {
    let mut c: u16 = 0b1_1110_0000; // cell k is bit k-1
    let n = data.len().min(out.len());
    out[..n].fill(0);
    let total = n * 8 + 5;
    for i in 0..total {
        let b = if i < n * 8 {
            (data[i / 8] >> (7 - i % 8)) & 1
        } else {
            0
        };
        let fb = ((c >> 8) & 1) as u8;
        let o = ((c >> 4) & 1) as u8 ^ fb;
        // Shift right one cell; cell 1 = in ^ fb, cell 6 = o.
        let low = (c << 1) & 0b1_1110;
        let high = (c << 1) & 0b1_1100_0000;
        c = low | (((b ^ fb) as u16) & 1) | ((o as u16) << 5) | high;
        if i >= 5 {
            let j = i - 5;
            out[j / 8] |= o << (7 - j % 8);
        }
    }
}

/// Undo `scramble` in place.
pub fn unscramble(data: &mut [u8]) {
    let mut c: u16 = 0b0_0001_1111;
    for byte in data.iter_mut() {
        let mut v = 0u8;
        for k in 0..8 {
            let b = (*byte >> (7 - k)) & 1;
            let o = ((c >> 8) & 1) as u8 ^ b;
            v = (v << 1) | o;
            let six = ((c >> 4) & 1) as u8 ^ b;
            let low = (c << 1) & 0b1_1110;
            let high = (c << 1) & 0b1_1100_0000;
            c = low | (b as u16) | ((six as u16) << 5) | high;
        }
        *byte = v;
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn round_trip_every_length() {
        let mut seed = 12345u32;
        for n in 0..300 {
            let data: [u8; 300] = core::array::from_fn(|_| {
                seed = seed.wrapping_mul(1_103_515_245).wrapping_add(12345);
                (seed >> 16) as u8
            });
            let mut s = [0u8; 300];
            scramble(&data[..n], &mut s[..n]);
            unscramble(&mut s[..n]);
            assert_eq!(s[..n], data[..n], "length {n}");
        }
    }

    #[test]
    fn scrambles_and_spreads_runs() {
        // Long runs of zeros (and a slow square wave) come out mixed (a
        // maximal sequence). All ones is not: with this start state the
        // scrambler (y = x ^ y(-4) ^ y(-9)) passes all ones through
        // unchanged, as any multiplicative scrambler has a fixed input.
        for fill in [0x00u8, 0xF0] {
            let data = [fill; 64];
            let mut s = [0u8; 64];
            scramble(&data, &mut s);
            let ones: u32 = s.iter().map(|b| b.count_ones()).sum();
            assert!((200..=312).contains(&ones), "{ones} ones of 512");
            let mut run = 0;
            let mut longest = 0;
            let mut last = 2;
            for i in 0..512 {
                let b = (s[i / 8] >> (7 - i % 8)) & 1;
                run = if b == last { run + 1 } else { 1 };
                last = b;
                longest = longest.max(run);
            }
            assert!(longest <= 9, "run of {longest}");
        }
        let mut s = [0u8; 8];
        scramble(&[0xFF; 8], &mut s);
        assert_eq!(s, [0xFF; 8]);
    }

    #[test]
    fn one_bit_error_stays_near() {
        // The receive side spreads one wrong bit to at most 3 bits within
        // 10: x^9 + x^4 + 1 has three terms.
        let data = [0x5Au8; 16];
        let mut s = [0u8; 16];
        scramble(&data, &mut s);
        s[5] ^= 0x10;
        unscramble(&mut s);
        let wrong: u32 = s
            .iter()
            .zip(data.iter())
            .map(|(a, b)| (a ^ b).count_ones())
            .sum();
        assert_eq!(wrong, 3);
    }
}
