//! Bell 202 AFSK for line bytes that are already framed: FX.25 and IL2P.
//!
//! [`crate::afsk::Modulator`] sends an AX.25 frame: it adds the FCS and
//! stuffs bits, so it cannot send FX.25's correlation tag and codeblock
//! (unstuffed, between HDLC flags) or IL2P's sync word and blocks (no
//! stuffing, no NRZI, most significant bit first). This modulator takes
//! the bytes an encoder made (`fx25::tx::encode`, `il2p::tx::encode`) and
//! sends exactly those bits, with the preamble and postamble each format
//! asks for:
//!
//! | Framing | Bit order | Line coding | Preamble / postamble byte |
//! |---|---|---|---|
//! | [`Framing::Fx25`] | least significant first | NRZI (0 changes tone) | HDLC flag 0x7E |
//! | [`Framing::Il2p`] | most significant first | level (1 = mark 1200 Hz) | 0x55 |
//!
//! Sources: the FX.25 draft 0.01.06 (Stensat Group, 2006: "every byte
//! LSB first, NRZI as AX.25", flags around the block) and the IL2P draft
//! v0.6 (KK4HEJ, 2024: MSB first, no NRZI, no stuffing, an alternating
//! 0x55 preamble). Bell 202 tones: mark 1200 Hz, space 2200 Hz, 1200 baud.
//!
//! Output: the transmitter's frequency at 24 kHz as Q15 of
//! [`crate::DEV_FULL_HZ`] (Open705's `LINK_DEV_FULL`), what the
//! firmware's frequency path takes; over FM the audio tone is the
//! deviation, `dev * sin(tone phase)`. Integers only, no allocation;
//! the tones are phase continuous (both fit a 120-point table at 24 kHz).
//!
//! **Nothing here transmits.** It makes samples; a caller that keys must
//! go through the firmware's transmit check (Transmit switch, power cap,
//! SWR trip, watchdog) and stays bench-locked until Bruce's bench check.

use crate::SAMPLE_RATE;

/// Samples a bit at 24 kHz.
pub const SAMPLES_PER_BIT: u32 = SAMPLE_RATE / crate::afsk::BAUD; // 20
/// Longest packet held: IL2P's largest (`il2p::tx::OUT_MAX`, 1125 bytes)
/// and FX.25's (255 + 8) both fit.
pub const LINE_MAX: usize = 1152;
/// Most preamble or postamble bytes (1.6 s at 1200 baud).
pub const PAD_MAX: u16 = 240;
/// Deviation limits, Hz (the frequency path's full scale is 4000 Hz).
pub const DEV_MIN_HZ: u16 = 500;
pub const DEV_MAX_HZ: u16 = 3500;

const TABLE: usize = 120;
const MARK_STEP: usize = 6; // 1200 Hz at 24 kHz on 120 points
const SPACE_STEP: usize = 11; // 2200 Hz

/// How the bytes go on the line.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Framing {
    /// LSB first, NRZI, HDLC flags before and after.
    Fx25,
    /// MSB first, line level (1 = mark), 0x55 before and after.
    Il2p,
}

impl Framing {
    fn pad(self) -> u8 {
        match self {
            Framing::Fx25 => 0x7E,
            Framing::Il2p => 0x55,
        }
    }
}

/// Why a call was refused.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum LineError {
    /// A packet is still going out.
    Busy,
    /// Empty, or longer than [`LINE_MAX`].
    Length,
    /// Preamble, postamble or deviation out of range.
    Setting,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum Stage {
    Idle,
    Pre,
    Data,
    Post,
}

/// The modulator. All zero is not valid: build with [`LineModulator::new`].
pub struct LineModulator {
    sin: [i16; TABLE],
    buf: [u8; LINE_MAX],
    len: usize,
    framing: Framing,
    pre: u16,
    post: u16,
    dev_q15: i32,
    stage: Stage,
    left: u16,
    byte: usize,
    bit: u8,
    cur: u8,
    mark: bool,
    phase: usize,
    in_bit: u32,
    sent: u32,
}

impl LineModulator {
    /// A modulator for `framing`, 3 kHz deviation, 30 bytes of preamble
    /// (200 ms, a usual TXDELAY) and 2 after.
    pub fn new(framing: Framing) -> Self {
        let mut sin = [0i16; TABLE];
        for (i, s) in sin.iter_mut().enumerate() {
            let a = 2.0 * core::f32::consts::PI * i as f32 / TABLE as f32;
            *s = (libm::sinf(a) * 32767.0) as i16;
        }
        LineModulator {
            sin,
            buf: [0; LINE_MAX],
            len: 0,
            framing,
            pre: 30,
            post: 2,
            dev_q15: dev_q15(3000),
            stage: Stage::Idle,
            left: 0,
            byte: 0,
            bit: 0,
            cur: 0,
            mark: true,
            phase: 0,
            in_bit: 0,
            sent: 0,
        }
    }

    pub fn framing(&self) -> Framing {
        self.framing
    }

    /// Preamble and postamble bytes (1..=[`PAD_MAX`] each) and the peak
    /// deviation in Hz ([`DEV_MIN_HZ`]..=[`DEV_MAX_HZ`]). Refused while
    /// busy.
    pub fn configure(&mut self, pre: u16, post: u16, dev_hz: u16) -> Result<(), LineError> {
        if self.busy() {
            return Err(LineError::Busy);
        }
        if !(1..=PAD_MAX).contains(&pre)
            || !(1..=PAD_MAX).contains(&post)
            || !(DEV_MIN_HZ..=DEV_MAX_HZ).contains(&dev_hz)
        {
            return Err(LineError::Setting);
        }
        self.pre = pre;
        self.post = post;
        self.dev_q15 = dev_q15(dev_hz);
        Ok(())
    }

    /// Queue a packet the encoder already made.
    pub fn load(&mut self, bytes: &[u8]) -> Result<(), LineError> {
        self.load_with(|buf| {
            let dst = buf.get_mut(..bytes.len())?;
            dst.copy_from_slice(bytes);
            Some(bytes.len())
        })
    }

    /// Queue a packet written by `fill` straight into the modulator's
    /// buffer (no second copy): `fill` returns the length written, or
    /// `None` to refuse.
    pub fn load_with(
        &mut self,
        fill: impl FnOnce(&mut [u8]) -> Option<usize>,
    ) -> Result<(), LineError> {
        if self.busy() {
            return Err(LineError::Busy);
        }
        match fill(&mut self.buf) {
            Some(n) if n > 0 && n <= LINE_MAX => {
                self.len = n;
                self.stage = Stage::Pre;
                self.left = self.pre;
                self.byte = 0;
                self.bit = 0;
                self.cur = self.framing.pad();
                self.in_bit = 0;
                self.sent = 0;
                Ok(())
            }
            _ => {
                self.len = 0;
                Err(LineError::Length)
            }
        }
    }

    /// A packet is queued or going out.
    pub fn busy(&self) -> bool {
        self.stage != Stage::Idle
    }

    /// Drop what is left (the next sample is none).
    pub fn abort(&mut self) {
        self.stage = Stage::Idle;
    }

    /// Bits sent of the current or last packet (preamble included).
    pub fn bits_sent(&self) -> u32 {
        self.sent
    }

    /// Samples a packet of `len` bytes takes with the current settings.
    pub fn samples_for(&self, len: usize) -> u32 {
        let bytes = u32::from(self.pre) + u32::from(self.post) + len.min(LINE_MAX) as u32;
        bytes * 8 * SAMPLES_PER_BIT
    }

    /// The next line bit, or `None` at the end.
    fn next_bit(&mut self) -> Option<u8> {
        loop {
            match self.stage {
                Stage::Idle => return None,
                Stage::Pre | Stage::Post | Stage::Data => {
                    if self.bit == 8 {
                        self.bit = 0;
                        if !self.advance_byte() {
                            continue;
                        }
                    }
                    let b = match self.framing {
                        Framing::Fx25 => (self.cur >> self.bit) & 1,
                        Framing::Il2p => (self.cur >> (7 - self.bit)) & 1,
                    };
                    self.bit += 1;
                    return Some(b);
                }
            }
        }
    }

    /// Move to the next byte; false if the stage changed and the caller
    /// should look again (or it ended).
    fn advance_byte(&mut self) -> bool {
        match self.stage {
            Stage::Pre => {
                self.left = self.left.saturating_sub(1);
                if self.left == 0 {
                    self.stage = Stage::Data;
                    self.byte = 0;
                    self.cur = self.buf.first().copied().unwrap_or(0);
                } else {
                    self.cur = self.framing.pad();
                }
                true
            }
            Stage::Data => {
                self.byte += 1;
                if self.byte >= self.len {
                    self.stage = Stage::Post;
                    self.left = self.post;
                    self.cur = self.framing.pad();
                } else {
                    self.cur = self.buf.get(self.byte).copied().unwrap_or(0);
                }
                true
            }
            Stage::Post => {
                self.left = self.left.saturating_sub(1);
                if self.left == 0 {
                    self.stage = Stage::Idle;
                    false
                } else {
                    self.cur = self.framing.pad();
                    true
                }
            }
            Stage::Idle => false,
        }
    }

    /// The next frequency sample (Q15 of 4000 Hz), or `None` once the
    /// packet and its postamble are out.
    pub fn next_q15(&mut self) -> Option<i16> {
        if self.in_bit == 0 {
            let b = self.next_bit()?;
            self.sent = self.sent.saturating_add(1);
            match self.framing {
                Framing::Fx25 => {
                    if b == 0 {
                        self.mark = !self.mark;
                    }
                }
                Framing::Il2p => self.mark = b == 1,
            }
        }
        self.in_bit += 1;
        if self.in_bit >= SAMPLES_PER_BIT {
            self.in_bit = 0;
        }
        let step = if self.mark { MARK_STEP } else { SPACE_STEP };
        self.phase = (self.phase + step) % TABLE;
        let s = i32::from(self.sin.get(self.phase).copied().unwrap_or(0));
        Some(((s * self.dev_q15) >> 15) as i16)
    }

    /// Fill `out` with frequency samples; the count written (less than
    /// `out.len()` only at the end).
    pub fn fill(&mut self, out: &mut [i16]) -> usize {
        let mut n = 0;
        for o in out.iter_mut() {
            match self.next_q15() {
                Some(v) => {
                    *o = v;
                    n += 1;
                }
                None => break,
            }
        }
        n
    }
}

fn dev_q15(hz: u16) -> i32 {
    (i32::from(hz) * 32768 / 4000).min(32767)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn bits_of(m: &mut LineModulator) -> Vec<u8> {
        // Read the line bits back from the tone of each bit (no NRZI).
        let mut tones = Vec::new();
        let mut buf = [0i16; SAMPLES_PER_BIT as usize];
        loop {
            let n = m.fill(&mut buf);
            if n == 0 {
                break;
            }
            assert_eq!(n, buf.len(), "whole bits only");
            let crossings = buf.windows(2).filter(|w| (w[0] < 0) != (w[1] < 0)).count();
            // 1200 Hz: 2 crossings a bit; 2200 Hz: 3 or 4
            tones.push(u8::from(crossings <= 2));
        }
        tones
    }

    #[test]
    fn il2p_bits_are_msb_first_levels() {
        let mut m = LineModulator::new(Framing::Il2p);
        m.configure(1, 1, 3000).unwrap();
        m.load(&[0xF1, 0x00]).unwrap();
        let t = bits_of(&mut m);
        let want: Vec<u8> = [0x55u8, 0xF1, 0x00, 0x55]
            .iter()
            .flat_map(|b| (0..8).map(move |i| (b >> (7 - i)) & 1))
            .collect();
        assert_eq!(t, want);
    }

    #[test]
    fn fx25_bits_are_lsb_first_nrzi() {
        let mut m = LineModulator::new(Framing::Fx25);
        m.configure(1, 1, 3000).unwrap();
        m.load(&[0x0F]).unwrap();
        let tones = bits_of(&mut m);
        let mut mark = true;
        let mut want = Vec::new();
        for b in [0x7Eu8, 0x0F, 0x7E] {
            for i in 0..8 {
                if (b >> i) & 1 == 0 {
                    mark = !mark;
                }
                want.push(u8::from(mark));
            }
        }
        assert_eq!(tones, want);
    }

    #[test]
    fn refusals() {
        let mut m = LineModulator::new(Framing::Fx25);
        assert_eq!(m.load(&[]), Err(LineError::Length));
        assert_eq!(m.load(&[0u8; LINE_MAX + 1]), Err(LineError::Length));
        assert_eq!(m.configure(0, 1, 3000), Err(LineError::Setting));
        assert_eq!(m.configure(1, PAD_MAX + 1, 3000), Err(LineError::Setting));
        assert_eq!(m.configure(1, 1, DEV_MAX_HZ + 1), Err(LineError::Setting));
        assert_eq!(m.configure(1, 1, DEV_MIN_HZ - 1), Err(LineError::Setting));
        m.load(&[1, 2, 3]).unwrap();
        assert_eq!(m.load(&[1]), Err(LineError::Busy));
        assert_eq!(m.configure(1, 1, 3000), Err(LineError::Busy));
        m.abort();
        assert!(!m.busy());
        assert_eq!(m.next_q15(), None);
    }

    #[test]
    fn length_and_peak() {
        let mut m = LineModulator::new(Framing::Il2p);
        m.configure(5, 3, 2500).unwrap();
        let bytes = [0xA5u8; 40];
        m.load(&bytes).unwrap();
        let want = m.samples_for(bytes.len());
        let mut n = 0u32;
        let mut peak = 0i32;
        while let Some(v) = m.next_q15() {
            n += 1;
            peak = peak.max(i32::from(v).abs());
        }
        assert_eq!(n, want);
        assert_eq!(m.bits_sent(), want / SAMPLES_PER_BIT);
        // 2500 Hz of 4000 at full scale, within one table step
        let full = 2500 * 32768 / 4000;
        assert!(
            peak <= full && peak > full * 99 / 100,
            "peak {peak} vs {full}"
        );
    }
}
