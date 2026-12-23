//! The other streaming decoders on random audio: SSTV (VIS and lines),
//! WEFAX, Hell (four receivers), CW and the skimmer, RTTY, PSK, Olivia,
//! the mode detector, dPMR, CTCSS/DCS, 9600 G3RUH and 1200 BPSK packet,
//! VARA (receive only), ARDOP, P25 trunking, the audio scope. Each must
//! return on any audio, fed in any chunk sizes.
#![allow(clippy::unwrap_used)]

use std::hint::black_box;

struct Bars(usize);
impl sstv::Image for Bars {
    fn line(&mut self, y: usize, rgb: &mut [u8]) {
        for (i, p) in rgb.iter_mut().enumerate() {
            *p = ((i * 7 + y * 3 + self.0) % 256) as u8;
        }
    }
}

/// The start of every SSTV mode at 12 kHz: leader, VIS and a few lines.
fn sstv_starts() -> Vec<Vec<i16>> {
    sstv::ALL_MODES
        .iter()
        .map(|&m| {
            let mut e = sstv::Encoder::new();
            assert!(e.start(m, 12_000));
            let mut img = Bars(0);
            std::iter::from_fn(|| e.next_sample(&mut img))
                .take(12_000 * 4)
                .collect()
        })
        .collect()
}

#[test]
fn sstv_decoder() {
    fuzzkit::audio_from("sstv_rx", 1_000_000, sstv_starts(), 12_000 * 6, |x, rng| {
        let mut d = Box::new(sstv::Decoder::new());
        d.set_modes(rng.u32());
        fuzzkit::feed(x, rng, |c| {
            d.push(c, |e| {
                if let sstv::Event::Line { rgb, .. } = e {
                    let _ = black_box(rgb.len());
                }
            })
        });
        let _ = black_box((d.mode(), d.line(), d.busy(), d.tuning_dhz()));
    });
}

#[test]
fn wefax_and_hell() {
    fuzzkit::audio("wefax_rx", 1_000_000, 12_000 * 8, |x, rng| {
        let mut d = Box::new(wefax::Decoder::new());
        fuzzkit::feed(x, rng, |c| {
            d.push(c, |e| {
                let _ = black_box(e);
            })
        });
    });
    fuzzkit::audio("hell_rx", 1_000_000, 8_000 * 6, |x, rng| {
        let tone = 300.0 + rng.unit() * 2500.0;
        let mut a = hell::decoder::Decoder::new(8000, tone);
        let mut b = hell::tall::TallDecoder::new(8000, tone);
        let mut c = Box::new(hell::picture::PictureRx::new(
            8000,
            tone,
            hell::picture::Keying::Fsk {
                blank_hz: tone + 245.0,
            },
        ));
        let mut f = hell::fm::FmDecoder::with_speed(
            245.0,
            rng.one_in(2),
            if rng.one_in(2) {
                hell::Speed::Slow
            } else {
                hell::Speed::Feld
            },
        );
        fuzzkit::feed(x, rng, |s| {
            a.push(s, &mut |col| {
                let _ = black_box(col);
            });
            b.push(s, &mut |col| {
                let _ = black_box(col);
            });
            c.push(s, &mut |col| {
                let _ = black_box(col);
            });
            f.push(s, &mut |col| {
                let _ = black_box(col);
            });
        });
    });
}

#[test]
fn cw_rtty_psk_olivia() {
    fuzzkit::audio("cw_rx", 1_000_000, 8_000 * 8, |x, rng| {
        let mut d = Box::new(cw::decoder::Decoder::new(8000, 300.0 + rng.unit() * 1500.0));
        fuzzkit::feed(x, rng, |c| {
            d.push(c, &mut |t| {
                let _ = black_box(t);
            })
        });
    });
    fuzzkit::audio("rtty_rx", 1_000_000, 12_000 * 6, |x, rng| {
        let baud = *rng
            .pick(&[
                rtty::Baud::B45_45,
                rtty::Baud::B50,
                rtty::Baud::B75,
                rtty::Baud::B100,
            ])
            .unwrap();
        let mut d = Box::new(rtty::decoder::Decoder::new(
            12_000,
            baud,
            2125.0,
            170.0,
            rng.one_in(2),
        ));
        fuzzkit::feed(x, rng, |c| {
            d.push(c, &mut |ch| {
                let _ = black_box(ch);
            })
        });
    });
    fuzzkit::audio("psk_rx", 1_000_000, 8_000 * 6, |x, rng| {
        let mode = *rng
            .pick(&[psk::Mode::Psk31, psk::Mode::Psk63, psk::Mode::Psk125])
            .unwrap();
        let mut d = Box::new(psk::rx::Receiver::new(mode, 8000, 1000).unwrap());
        let mut out = [0u8; 64];
        fuzzkit::feed(x, rng, |c| {
            d.push(c);
            while d.read(&mut out) > 0 {}
        });
    });
    fuzzkit::audio("olivia_rx", 1_000_000, 8_000 * 10, |x, rng| {
        let mut d = Box::new(olivia::rx::Receiver::new());
        // random modes and centres too: refused ones leave it unconfigured
        let mode = olivia::Mode::from_c(
            *rng.pick(&[0i32, 1, 2, 4, 8, 16, 32, 64, 128, 3, -8])
                .unwrap(),
            *rng.pick(&[0i32, 125, 250, 500, 1000, 2000, 4000, 7, -1])
                .unwrap(),
        );
        let centre = *rng.pick(&[0u32, 500, 1500, 3000, 5999, u32::MAX]).unwrap();
        if !mode.is_some_and(|m| d.configure(m, centre)) {
            assert!(d.configure(olivia::Mode::O8_500, 1500));
        }
        let mut out = [0u8; 64];
        fuzzkit::feed(x, rng, |c| {
            d.push(c);
            while d.read(&mut out) > 0 {}
        });
    });
}

#[test]
fn detector_and_skimmer() {
    fuzzkit::audio("detect", 1_000_000, 12_000 * 8, |x, rng| {
        let mut d = Box::new(detect::Detector::new());
        fuzzkit::feed(x, rng, |c| {
            let _ = black_box(d.push(c));
        });
    });
    fuzzkit::audio("skimmer", 1_000_000, 12_000 * 4, |x, rng| {
        let mut d = Box::new(skimmer::Skimmer::new());
        fuzzkit::feed(x, rng, |c| d.push(c));
    });
}

#[test]
fn dpmr_tones_packet_p25() {
    fuzzkit::audio("dpmr_rx", 1_000_000, 24_000 * 3, |x, rng| {
        let mut d = Box::new(dpmr::rx::Receiver::new());
        fuzzkit::feed(x, rng, |c| d.push(c));
    });
    fuzzkit::audio("tonesq", 1_000_000, 8_000 * 3, |x, rng| {
        let mut a = Box::new(tonesq::ctcss::Ctcss::new(8000).unwrap());
        let mut b = Box::new(tonesq::dcs::Dcs::new(8000).unwrap());
        fuzzkit::feed(x, rng, |c| {
            a.push(c);
            b.push(c);
        });
    });
    fuzzkit::audio("g3ruh_bpsk", 1_000_000, 48_000 * 2, |x, rng| {
        let mut g = Box::new(g3ruh::rx::Receiver::new(48_000).unwrap());
        let mut p = Box::new(bpsk1200::rx::Receiver::new(48_000, 1500, rng.one_in(2)).unwrap());
        let mut out = [0u8; 400];
        fuzzkit::feed(x, rng, |c| {
            g.push(c);
            p.push(c);
            while let Some(n) = g.read_frame(&mut out) {
                assert!(n <= out.len());
            }
            while let Some(n) = p.read_frame(&mut out) {
                assert!(n <= out.len());
            }
        });
    });
    fuzzkit::audio("p25_demod", 1_000_000, 48_000 * 2, |x, rng| {
        let mut d = Box::new(p25trunk::demod::Receiver::new());
        fuzzkit::feed(x, rng, |c| {
            for &s in c {
                let _ = black_box(d.push(s));
            }
        });
    });
}

#[test]
fn vara_and_ardop_receivers() {
    fuzzkit::audio("vara_rx", 1_000_000, 12_000 * 6, |x, rng| {
        let mut d = Box::new(vara::rx::Receiver::new());
        fuzzkit::feed(x, rng, |c| d.push(c));
    });
    fuzzkit::audio("ardop_rx", 1_000_000, 12_000 * 6, |x, rng| {
        let mut d = Box::new(ardop::rx::Demodulator::new());
        fuzzkit::feed(x, rng, |c| {
            d.push(c, &mut |f| {
                let _ = black_box(f);
            })
        });
    });
}

#[test]
fn audio_scope_settings() {
    fuzzkit::run(
        fuzzkit::Config::new("ascope", 3000),
        |rng: &mut fuzzkit::Rng| {
            let c = ascope::Config {
                rate: *rng
                    .pick(&[0, 7999, 8000, 12_000, 48_000, 48_001, u32::MAX])
                    .unwrap(),
                span_hz: rng.u32() % 30_000,
                width: rng.below(600),
                top_db: rng.u32() as i32 % 200,
                range_db: rng.u32() as i32 % 200,
                avg: rng.u32() % 40,
            };
            (c, fuzzkit::gen_audio(rng, 12_000))
        },
        |(c, x): &(ascope::Config, Vec<i16>), rng| {
            if let Some(mut s) = ascope::Scope::new(*c).map(Box::new) {
                let mut line = [0u8; 600];
                fuzzkit::feed(x, rng, |p| {
                    s.push(p);
                    while let Some(n) = s.read_line(&mut line) {
                        assert!(n <= line.len());
                    }
                });
            }
        },
        |(c, x): &(ascope::Config, Vec<i16>)| format!("{c:?}, {} samples", x.len()),
    );
}
