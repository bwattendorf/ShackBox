//! The smaller decoder (`SmallDecoder`, for a caller short of RAM) against
//! the full one: which modes fit each, and that for every mode that fits,
//! clean or under noise, both give exactly the same events.
use sstv::{
    Decoder, Encoder, Event, Image, Mode, SizedDecoder, SmallDecoder, ALL_MODES, ALL_MODES_MASK,
};

struct Ramp(usize);
impl Image for Ramp {
    fn line(&mut self, y: usize, rgb: &mut [u8]) {
        for x in 0..self.0 {
            rgb[x * 3] = (x * 255 / (self.0 - 1)) as u8;
            rgb[x * 3 + 1] = y as u8;
            rgb[x * 3 + 2] = if (x / 40) % 2 == 0 { 40 } else { 215 };
        }
    }
}

fn encode(mode: Mode) -> Vec<i16> {
    let mut e = Encoder::new();
    assert!(e.start(mode, 12_000));
    let mut p = Ramp(mode.width());
    let mut v = Vec::new();
    while let Some(s) = e.next_sample(&mut p) {
        v.push(s);
    }
    v.extend(std::iter::repeat_n(0, 1200));
    v
}

/// What a decoder reports, in order: (kind, mode or line, line bytes).
fn events<const B: usize, const W: usize>(
    d: &mut SizedDecoder<B, W>,
    x: &[i16],
) -> Vec<(u8, u16, Vec<u8>)> {
    let mut v = Vec::new();
    // Uneven pieces, as audio arrives.
    for c in x.chunks(733) {
        d.push(c, |e| {
            v.push(match e {
                Event::Start(m) => (0, u16::from(m.code()), Vec::new()),
                Event::Line { y, rgb } => (1, y, rgb.to_vec()),
                Event::End => (2, 0, Vec::new()),
                Event::Lost => (3, 0, Vec::new()),
            })
        });
    }
    v
}

fn bit(m: Mode) -> u32 {
    1 << (m.code() - 1)
}

fn lines(e: &[(u8, u16, Vec<u8>)]) -> usize {
    e.iter().filter(|e| e.0 == 1).count()
}

#[test]
fn the_full_decoder_fits_every_mode_and_the_small_one_the_shorter_320_wide_ones() {
    assert_eq!(Decoder::fitting(), ALL_MODES_MASK);
    // The 320-wide modes whose longest segment fits SMALL_BUF: Martin and
    // Scottie (incl. the 128-line M3/M4/S3/S4), Robot 36/72 and PD50. Scottie
    // DX, the wide PD modes (PD120/160/180/240) and Wraase SC2-180 do not.
    let small = [
        Mode::M1,
        Mode::M2,
        Mode::S1,
        Mode::S2,
        Mode::R36,
        Mode::R72,
        Mode::M3,
        Mode::M4,
        Mode::S3,
        Mode::S4,
        Mode::PD50,
    ];
    assert_eq!(
        SmallDecoder::fitting(),
        small.iter().fold(0, |a, m| a | bit(*m))
    );
    for m in ALL_MODES {
        assert!(Decoder::fits(m), "{}", m.name());
        assert_eq!(SmallDecoder::fits(m), small.contains(&m), "{}", m.name());
    }
    // Every bit asked for: only those that fit are in force.
    let mut d = SmallDecoder::new();
    assert_eq!(d.modes(), SmallDecoder::fitting());
    d.set_modes(ALL_MODES_MASK);
    assert_eq!(d.modes(), SmallDecoder::fitting());
    d.set_modes(bit(Mode::M2) | bit(Mode::PD90));
    assert_eq!(d.modes(), bit(Mode::M2));
    let mut f = Decoder::new();
    f.set_modes(ALL_MODES_MASK);
    assert_eq!(f.modes(), ALL_MODES_MASK);
}

#[test]
fn the_smaller_decoder_is_less_than_half_the_size() {
    let (full, small) = (
        core::mem::size_of::<Decoder>(),
        core::mem::size_of::<SmallDecoder>(),
    );
    assert!(small * 2 < full, "{small} against {full}");
}

#[test]
fn every_mode_that_fits_decodes_the_same_in_both() {
    let mut rng = 0x2545_f491_4f6c_dd1du64;
    for mode in ALL_MODES.into_iter().filter(|m| SmallDecoder::fits(*m)) {
        let clean = encode(mode);
        let noisy: Vec<i16> = clean
            .iter()
            .map(|&s| {
                rng = rng
                    .wrapping_mul(6364136223846793005)
                    .wrapping_add(1442695040888963407);
                let n = ((rng >> 33) % 2000) as i32 - 1000;
                (i32::from(s) / 2 + n).clamp(-32768, 32767) as i16
            })
            .collect();
        for x in [&clean, &noisy] {
            let a = events(&mut Decoder::new(), x);
            let b = events(&mut SmallDecoder::new(), x);
            assert_eq!(
                a.first().map(|e| (e.0, e.1)),
                Some((0, u16::from(mode.code()))),
                "{}",
                mode.name()
            );
            assert_eq!(lines(&a), mode.height(), "{}", mode.name());
            assert!(a == b, "{}: the two decoders differ", mode.name());
        }
    }
}

#[test]
fn a_mode_that_does_not_fit_starts_nothing() {
    for mode in ALL_MODES.into_iter().filter(|m| !SmallDecoder::fits(*m)) {
        let x = encode(mode);
        let mut full = Decoder::new();
        full.set_modes(ALL_MODES_MASK);
        assert_eq!(
            lines(&events(&mut full, &x)),
            mode.height(),
            "{}",
            mode.name()
        );
        let mut small = SmallDecoder::new();
        small.set_modes(ALL_MODES_MASK);
        assert!(events(&mut small, &x).is_empty(), "{}", mode.name());
        // A Martin picture right after is still read.
        assert_eq!(
            lines(&events(&mut small, &encode(Mode::M1))),
            256,
            "after {}",
            mode.name()
        );
    }
}

/// A decoder made in place over garbage (as in memory a task lends) works as
/// one from `new`, from a thread with a stack smaller than the decoder.
#[test]
fn a_decoder_made_in_place_decodes_as_one_from_new() {
    let x = encode(Mode::PD90);
    let want = events(&mut Decoder::new(), &x);
    let mut slot = Box::new(core::mem::MaybeUninit::<Decoder>::uninit());
    // SAFETY: bytes written over the whole slot, any value.
    unsafe {
        core::ptr::write_bytes(
            slot.as_mut_ptr().cast::<u8>(),
            0xa5,
            core::mem::size_of::<Decoder>(),
        )
    };
    let got = std::thread::Builder::new()
        .stack_size(16 * 1024)
        .spawn(move || {
            let d = Decoder::init_in(&mut slot);
            d.set_modes(ALL_MODES_MASK);
            // Only made on the small stack: the decoding is checked below.
            d.busy()
        })
        .expect("thread")
        .join()
        .expect("init_in ran out of stack");
    assert!(!got);
    let mut slot = Box::new(core::mem::MaybeUninit::<Decoder>::uninit());
    // SAFETY: as above.
    unsafe {
        core::ptr::write_bytes(
            slot.as_mut_ptr().cast::<u8>(),
            0x5a,
            core::mem::size_of::<Decoder>(),
        )
    };
    let d = Decoder::init_in(&mut slot);
    assert_eq!(events(d, &x), want);
    assert_eq!(lines(&want), Mode::PD90.height());
}
