#![allow(clippy::unwrap_used, clippy::expect_used, clippy::indexing_slicing)]
//! The two-receiver rules, on both radios.

use receivers::audio::RouteErr;
use receivers::{
    Desc, Receivers, Refused, Router, RxId, Silent, TuneRec, Tuning, IC705, IC7110, RX_MAIN, RX_SUB,
};

fn at(hz: u32) -> Tuning {
    Tuning {
        hz,
        mode: 1,
        filter: 1,
        data: 0,
        dv: false,
    }
}
fn dv(hz: u32) -> Tuning {
    Tuning { dv: true, ..at(hz) }
}
const HF: u32 = 14_074_000;
const SIX: u32 = 50_313_000;
const TWO: u32 = 144_390_000;
const SEVENTY: u32 = 432_100_000;

fn two(main: Tuning, sub: Tuning) -> Receivers {
    let mut r = Receivers::new(IC7110, main).unwrap();
    r.tune(RX_SUB, sub).unwrap();
    r
}
fn yes(_: u32) -> Result<(), u32> {
    Ok(())
}

#[test]
fn a_one_receiver_radio_refuses_the_second_everywhere() {
    let mut r = Receivers::new(IC705, at(HF)).unwrap();
    assert_eq!(r.count(), 1);
    let no = Refused::NoSuchReceiver;
    for id in [RX_SUB, RxId(2), RxId(255)] {
        assert_eq!(r.tuning(id), Err(no));
        assert_eq!(r.tune(id, at(TWO)), Err(no));
        assert_eq!(r.s_meter(id), Err(no));
        assert_eq!(r.put_s_meter(id, 9), Err(no));
        assert_eq!(r.silent(id), Err(no));
        assert_eq!(r.set_tx_receiver(id), Err(no));
        assert_eq!(r.ask_tx(id, yes), Err(no));
        assert_eq!(
            Router::<2>::new().listen(0, id, &r),
            Err(RouteErr::Refused(no))
        );
    }
    assert_eq!(r.swap(), Err(no));
    // and none of it moved the main receiver or keyed
    assert_eq!(r.tuning(RX_MAIN), Ok(at(HF)));
    assert!(!r.transmitting());
}

#[test]
fn a_third_receiver_does_not_exist_on_the_ic7110_either() {
    let mut r = two(at(HF), at(TWO));
    assert_eq!(r.count(), 2);
    assert_eq!(r.tune(RxId(2), at(HF)), Err(Refused::NoSuchReceiver));
}

#[test]
fn a_wrong_count_in_a_description_is_held_to_what_exists() {
    for (n, want) in [(0u8, 1usize), (1, 1), (2, 2), (3, 2), (255, 2)] {
        assert_eq!(
            Desc {
                receivers: n,
                ..IC7110
            }
            .count(),
            want
        );
    }
}

#[test]
fn tuning_one_leaves_the_other() {
    let mut r = two(at(HF), at(TWO));
    r.tune(RX_SUB, at(SEVENTY)).unwrap();
    assert_eq!(r.tuning(RX_MAIN), Ok(at(HF)));
    r.tune(RX_MAIN, at(SIX)).unwrap();
    assert_eq!(r.tuning(RX_SUB), Ok(at(SEVENTY)));
}

#[test]
fn a_refused_frequency_changes_nothing() {
    let mut r = two(at(HF), at(TWO));
    r.put_s_meter(RX_MAIN, 77).unwrap();
    for hz in [0, 29_999, 200_000_000, 399_999_999, 470_000_001, u32::MAX] {
        assert_eq!(r.tune(RX_MAIN, at(hz)), Err(Refused::OutOfRange), "{hz}");
    }
    for hz in [30_000, 199_999_999, 400_000_000, 470_000_000] {
        assert!(r.desc().can_tune(hz), "{hz}");
    }
    assert_eq!(r.tuning(RX_MAIN), Ok(at(HF)));
    assert_eq!(r.s_meter(RX_MAIN), Ok(Some(77)));
    assert!(Receivers::new(IC705, at(300_000_000)).is_err());
}

#[test]
fn icoms_dualwatch_pairs() {
    // one of HF/50/70 with one of 144/430, in either place
    for low in [HF, SIX, 70_200_000] {
        for high in [TWO, SEVENTY] {
            assert_eq!(two(at(low), at(high)).silent(RX_SUB), Ok(None));
            assert_eq!(two(at(high), at(low)).silent(RX_SUB), Ok(None));
        }
    }
    // not 144 with 430, not HF with 50: Sub silent, Main never
    for (a, b) in [
        (TWO, SEVENTY),
        (SEVENTY, TWO),
        (HF, SIX),
        (SIX, HF),
        (HF, HF),
    ] {
        let r = two(at(a), at(b));
        assert_eq!(r.silent(RX_SUB), Ok(Some(Silent::SameSide)), "{a} {b}");
        assert_eq!(r.silent(RX_MAIN), Ok(None));
    }
}

#[test]
fn sub_comes_back_when_main_leaves_its_side() {
    let mut r = two(at(SEVENTY), at(TWO));
    assert_eq!(r.silent(RX_SUB), Ok(Some(Silent::SameSide)));
    r.tune(RX_MAIN, at(HF)).unwrap();
    assert_eq!(r.silent(RX_SUB), Ok(None));
    assert_eq!(r.tuning(RX_SUB), Ok(at(TWO)), "it kept its place");
}

#[test]
fn one_digital_voice_decoder() {
    assert_eq!(
        two(dv(HF), dv(TWO)).silent(RX_SUB),
        Ok(Some(Silent::DvBusy))
    );
    assert_eq!(two(dv(HF), dv(TWO)).silent(RX_MAIN), Ok(None));
    assert_eq!(two(at(HF), dv(TWO)).silent(RX_SUB), Ok(None));
    assert_eq!(two(dv(HF), at(TWO)).silent(RX_SUB), Ok(None));
}

#[test]
fn s_meters_never_mix_or_go_stale() {
    let mut r = two(at(HF), at(TWO));
    assert_eq!(r.s_meter(RX_MAIN), Ok(None), "no reading yet is not zero");
    r.put_s_meter(RX_MAIN, 120).unwrap();
    assert_eq!(r.s_meter(RX_SUB), Ok(None), "Main's reading is not Sub's");
    r.put_s_meter(RX_SUB, 33).unwrap();
    assert_eq!(
        (r.s_meter(RX_MAIN), r.s_meter(RX_SUB)),
        (Ok(Some(120)), Ok(Some(33)))
    );
    r.tune(RX_SUB, at(SEVENTY)).unwrap();
    assert_eq!(r.s_meter(RX_SUB), Ok(None), "that was another frequency");
    assert_eq!(r.s_meter(RX_MAIN), Ok(Some(120)));
    // muted: no reading, and one given meanwhile is not kept
    r.put_s_meter(RX_SUB, 40).unwrap();
    r.tune(RX_MAIN, at(TWO)).unwrap();
    assert_eq!(r.s_meter(RX_SUB), Ok(None));
    r.put_s_meter(RX_SUB, 99).unwrap();
    r.tune(RX_MAIN, at(HF)).unwrap();
    assert_eq!(r.s_meter(RX_SUB), Ok(None));
}

#[test]
fn swap_moves_the_whole_receiver() {
    let mut r = two(at(HF), dv(TWO));
    r.put_s_meter(RX_MAIN, 10).unwrap();
    r.put_s_meter(RX_SUB, 20).unwrap();
    r.swap().unwrap();
    assert_eq!(
        (r.tuning(RX_MAIN), r.tuning(RX_SUB)),
        (Ok(dv(TWO)), Ok(at(HF)))
    );
    assert_eq!(
        (r.s_meter(RX_MAIN), r.s_meter(RX_SUB)),
        (Ok(Some(20)), Ok(Some(10)))
    );
    assert_eq!(r.tx_receiver(), RX_MAIN);
    assert_eq!(r.tx_hz(), Ok(TWO), "what would go on the air moved with it");
}

fn gather(router: &Router<3>, rx: RxId, r: &Receivers) -> Vec<usize> {
    let mut got = vec![];
    let n = router.feed(rx, &[1, 2, 3], r, |slot, s| {
        assert_eq!(s, &[1, 2, 3]);
        got.push(slot);
    });
    assert_eq!(n, got.len());
    got
}

#[test]
fn audio_goes_to_who_asked_for_that_receiver() {
    let mut r = two(at(HF), at(TWO));
    let mut a = Router::<3>::new();
    assert!(gather(&a, RX_MAIN, &r).is_empty());
    a.listen(0, RX_MAIN, &r).unwrap();
    a.listen(1, RX_SUB, &r).unwrap();
    a.listen(2, RX_MAIN, &r).unwrap();
    assert_eq!(a.listen(3, RX_MAIN, &r), Err(RouteErr::NoSlot));
    assert_eq!(gather(&a, RX_MAIN, &r), [0, 2]);
    assert_eq!(gather(&a, RX_SUB, &r), [1]);
    assert!(gather(&a, RxId(2), &r).is_empty());

    // Sub muted: nothing, not zeros and not Main's sound
    r.tune(RX_MAIN, at(SEVENTY)).unwrap();
    assert!(gather(&a, RX_SUB, &r).is_empty());
    assert_eq!(gather(&a, RX_MAIN, &r), [0, 2]);

    // changing one's mind moves, it does not add
    a.listen(1, RX_MAIN, &r).unwrap();
    assert!(!a.wanted(RX_SUB));
    a.stop(0);
    a.stop(0);
    a.stop(99);
    assert_eq!(gather(&a, RX_MAIN, &r), [1, 2]);
}

#[test]
fn nothing_is_heard_while_transmitting() {
    let mut r = two(at(HF), at(TWO));
    let mut a = Router::<3>::new();
    a.listen(0, RX_MAIN, &r).unwrap();
    a.listen(1, RX_SUB, &r).unwrap();
    r.put_s_meter(RX_SUB, 50).unwrap();
    r.ask_tx(RX_MAIN, yes).unwrap();
    for id in [RX_MAIN, RX_SUB] {
        assert_eq!(r.silent(id), Ok(Some(Silent::Transmitting)));
        assert_eq!(r.s_meter(id), Ok(None));
        assert!(gather(&a, id, &r).is_empty());
    }
    r.end_tx();
    assert_eq!(gather(&a, RX_SUB, &r), [1]);
    assert_eq!(r.s_meter(RX_SUB), Ok(None), "not the reading from before");
}

#[test]
fn a_radio_known_to_hear_in_transmit_keeps_its_other_receiver() {
    let d = Desc {
        hears_in_tx: true,
        ..IC7110
    };
    let mut r = Receivers::new(d, at(HF)).unwrap();
    r.tune(RX_SUB, at(TWO)).unwrap();
    r.ask_tx(RX_MAIN, yes).unwrap();
    assert_eq!(r.silent(RX_MAIN), Ok(Some(Silent::Transmitting)));
    assert_eq!(r.silent(RX_SUB), Ok(None));
}

#[test]
fn an_app_on_sub_cannot_key_mains_frequency() {
    let mut r = two(at(HF), at(TWO));
    let mut asked = false;
    let got = r.ask_tx(RX_SUB, |_| {
        asked = true;
        Ok(())
    });
    assert_eq!(got, Err(Refused::NotTheTransmitter));
    assert!(!asked && !r.transmitting());
}

#[test]
fn the_guard_is_always_asked_about_the_transmit_frequency() {
    let mut r = two(at(HF), at(TWO));
    for split in [None, Some(14_080_000), Some(27_185_000)] {
        r.set_split(split).unwrap();
        let mut seen = vec![];
        assert_eq!(
            r.ask_tx(RX_MAIN, |hz| {
                seen.push(hz);
                Err(7)
            }),
            Err(Refused::Guard(7))
        );
        assert_eq!(seen, [split.unwrap_or(HF)]);
        assert!(!r.transmitting(), "a no from the guard keys nothing");
    }
    r.set_split(None).unwrap();
    assert_eq!(r.ask_tx(RX_MAIN, yes), Ok(HF));
}

#[test]
fn only_one_transmission_and_it_cannot_be_moved() {
    let mut r = two(at(HF), at(TWO));
    r.ask_tx(RX_MAIN, yes).unwrap();
    let no = Refused::Transmitting;
    assert_eq!(r.ask_tx(RX_MAIN, yes), Err(no));
    assert_eq!(r.ask_tx(RX_SUB, yes), Err(no));
    assert_eq!(r.tune(RX_MAIN, at(HF + 100)), Err(no));
    assert_eq!(r.swap(), Err(no));
    assert_eq!(r.set_split(Some(HF)), Err(no));
    assert_eq!(r.set_tx_receiver(RX_MAIN), Err(no));
    assert_eq!(r.tx_hz(), Ok(HF));
    // the receiver that is not on the air may move
    r.tune(RX_SUB, at(SEVENTY)).unwrap();
    r.end_tx();
    r.end_tx();
    r.tune(RX_MAIN, at(HF + 100)).unwrap();
}

#[test]
fn which_receiver_transmits() {
    let mut r = two(at(HF), at(TWO));
    assert_eq!(r.set_tx_receiver(RX_SUB), Err(Refused::NotTheTransmitter));
    assert_eq!(r.tx_receiver(), RX_MAIN);
    // a radio without Icom's limit: the base radio may choose, and then an
    // app on Main is the one refused
    let mut r = Receivers::new(
        Desc {
            tx_main_only: false,
            ..IC7110
        },
        at(HF),
    )
    .unwrap();
    r.tune(RX_SUB, at(TWO)).unwrap();
    r.set_tx_receiver(RX_SUB).unwrap();
    assert_eq!(r.ask_tx(RX_MAIN, yes), Err(Refused::NotTheTransmitter));
    assert_eq!(r.ask_tx(RX_SUB, yes), Ok(TWO));
}

#[test]
fn the_tune_record_old_and_new() {
    let rec = TuneRec {
        hz: 144_390_000,
        mode: 5,
        filter: 2,
        data: 1,
        rx: RX_SUB,
    };
    let b = rec.encode();
    assert_eq!(TuneRec::decode(&b), Some(rec));
    // an old writer's 7 bytes mean the main receiver, the rest the same
    assert_eq!(
        TuneRec::decode(&b[..7]),
        Some(TuneRec { rx: RX_MAIN, ..rec })
    );
    // a later writer's extra bytes are skipped
    let mut long = b.to_vec();
    long.extend([9, 9, 9]);
    assert_eq!(TuneRec::decode(&long), Some(rec));
    for n in 0..7 {
        assert_eq!(TuneRec::decode(&b[..n]), None);
    }
}

#[test]
fn a_tune_record_for_a_receiver_that_is_not_there_is_ignored() {
    let sub = TuneRec {
        hz: TWO,
        mode: 5,
        filter: 1,
        data: 0,
        rx: RX_SUB,
    };
    assert!(sub.fits(&IC7110));
    assert!(!sub.fits(&IC705));
    assert!(TuneRec { rx: RX_MAIN, ..sub }.fits(&IC705));
    assert!(!TuneRec {
        hz: 300_000_000,
        ..sub
    }
    .fits(&IC7110));
    assert!(!TuneRec {
        rx: RxId(255),
        ..sub
    }
    .fits(&IC7110));
}

/// Any run of calls, on both radios: a receiver is never both silent and
/// giving audio or a reading, keying happens only through a guard that said
/// yes, and the frequency on the air never moves.
#[test]
fn random_runs_keep_the_rules() {
    let mut x: u64 = 0x9E37_79B9_7F4A_7C15;
    let mut rnd = move || {
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
        (x >> 16) as u32
    };
    let hz = [HF, SIX, TWO, SEVENTY, 300_000_000, 98_100_000];
    for desc in [IC705, IC7110] {
        let mut r = Receivers::new(desc, at(HF)).unwrap();
        let mut air: Option<u32> = None;
        for _ in 0..200_000 {
            let id = RxId((rnd() % 3) as u8);
            let f = hz[(rnd() % 6) as usize];
            let ok = rnd() % 2 == 0;
            match rnd() % 7 {
                0 | 1 => {
                    let _ = r.tune(id, Tuning { dv: ok, ..at(f) });
                }
                2 => {
                    let _ = r.swap();
                }
                3 => {
                    let _ = r.put_s_meter(id, (rnd() % 256) as u16);
                }
                4 => {
                    let mut said = None;
                    let got = r.ask_tx(id, |h| {
                        said = Some(h);
                        if ok {
                            Ok(())
                        } else {
                            Err(1)
                        }
                    });
                    if let Ok(h) = got {
                        assert!(ok && said == Some(h) && air.is_none() && id == RX_MAIN);
                        air = Some(h);
                    }
                }
                5 => {
                    let _ = r.set_split(ok.then_some(f));
                }
                _ => {
                    r.end_tx();
                    air = None;
                }
            }
            assert_eq!(r.transmitting(), air.is_some());
            if let Some(h) = air {
                assert_eq!(r.tx_hz(), Ok(h));
            }
            for i in 0..desc.count() as u8 {
                if r.silent(RxId(i)).unwrap().is_some() {
                    assert_eq!(r.s_meter(RxId(i)), Ok(None));
                }
            }
            if air.is_none() {
                assert_eq!(r.silent(RX_MAIN), Ok(None), "Main is never muted by Sub");
            }
        }
    }
}
