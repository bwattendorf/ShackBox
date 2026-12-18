//! Receiver and follower together on a simulated radio: a control
//! channel and a voice channel as discriminator audio, the "radio" feeding
//! whichever frequency the follower asks for. Made-up system values.
mod common;
use common::*;
use p25trunk::demod::Receiver;
use p25trunk::trunk::{Event, Trunk, TuneKind};

const CC: u32 = 853_000_000;
const BASE: u32 = 851_006_250;
const NAC: u16 = 0x3C3;
const FS: usize = 24_000;

fn ms(n: usize) -> usize {
    n * FS / 1000
}

/// A call granted on the control channel.
#[derive(Clone, Copy)]
struct Grant {
    tg: u16,
    /// channel number (identifier 1)
    n: u16,
    svc: u8,
    from_ms: usize,
    to_ms: usize,
}

/// Control channel audio for `secs`, granting `g.tg` on channel
/// 0x1000|`g.n` (grant, then updates) between `g.from_ms` and `g.to_ms`.
fn control(secs: usize, g: &Grant, ch: Chan, rng: &mut Rng) -> Vec<i16> {
    let Grant {
        tg,
        n,
        svc,
        from_ms,
        to_ms,
    } = *g;
    let mut d = random_dibits(100, rng);
    let mut k = 0;
    let mut granted = false;
    while d.len() < secs * 4800 {
        let t_ms = d.len() * 1000 / 4800;
        let calling = t_ms >= from_ms && t_ms < to_ms;
        let first = calling && !granted;
        granted |= calling;
        let blocks: Vec<[u8; 10]> = match (k % 3, calling) {
            (_, true) if first => vec![grant(svc, 0x1000 | n, tg, 0x00ABCD)],
            (0, true) => vec![grant(svc, 0x1000 | n, tg, 0x00ABCD)],
            (_, true) => vec![grant_update(0x1000 | n, tg, 0, 0)],
            (0, false) => vec![
                iden_vu(1, BASE, 12_500, false),
                net_status(0x12345, 0x3A1, 0x1000 | 160),
                rfss_status(0x3A1, 1, 2, 0x1000 | 160),
            ],
            (1, false) => vec![adj_status(0x3A1, 1, 3, 0x1000 | 200)],
            _ => vec![[0x2F, 0x00, 0, 0, 0, 0, 0, 0, 0, 0]],
        };
        d.extend(tsdu(NAC, &blocks, rng));
        k += 1;
    }
    modulate(&d, ch, rng)
}

/// Voice channel audio: noise, then a call from `from_ms` to `to_ms`
/// (stand-in HDU and LDUs, then terminators), then noise.
fn voice(secs: usize, from_ms: usize, to_ms: usize, ch: Chan, rng: &mut Rng) -> Vec<i16> {
    let noise = Chan {
        cnr_db: Some(-20.0),
        ..ch
    };
    let mut out = modulate(&random_dibits(from_ms * 48 / 10, rng), noise, rng);
    let mut d = ldu(NAC, 0, rng);
    let mut k = 0;
    while (from_ms + d.len() * 1000 / 4800) < to_ms {
        d.extend(ldu(NAC, if k % 2 == 0 { 5 } else { 10 }, rng));
        k += 1;
    }
    for _ in 0..3 {
        d.extend(tdu(NAC, rng));
    }
    out.extend(modulate(&d, ch, rng));
    let left = (secs * FS).saturating_sub(out.len());
    out.extend(modulate(&random_dibits(left / 5 + 10, rng), noise, rng));
    out
}

struct Run {
    events: Vec<(usize, Event)>,
    tunes: Vec<(usize, u32, TuneKind)>,
}

fn simulate(
    cc_audio: &[i16],
    v_audio: &[i16],
    vfreq: u32,
    algid: Option<u8>,
    t: &mut Trunk,
) -> Run {
    let mut rx = Receiver::new();
    let mut freq = 0u32;
    let mut run = Run {
        events: vec![],
        tunes: vec![],
    };
    t.start(0);
    let n = cc_audio.len().min(v_audio.len());
    for i in 0..n {
        let now = (i * 1000 / FS) as u32;
        if i % 24 == 0 {
            t.poll(now);
            if let Some(tu) = t.take_tune() {
                freq = tu.freq_hz;
                rx.reset();
                run.tunes.push((i * 1000 / FS, tu.freq_hz, tu.kind));
            }
            while let Some(e) = t.next_event() {
                run.events.push((i * 1000 / FS, e));
            }
        }
        let s = if freq == CC {
            cc_audio[i]
        } else if freq == vfreq {
            v_audio[i]
        } else {
            0
        };
        if let Some(f) = rx.push(s) {
            t.on_frame(f, now);
            // the firmware's voice decoder reports the algorithm on a header
            if let (Some(a), p25trunk::demod::Frame::Nid { duid: 0 | 5, .. }) = (algid, f) {
                if freq == vfreq {
                    t.on_voice_algid(a, 0x0042, now);
                }
            }
        }
    }
    run
}

fn follower(tg: u16) -> Trunk {
    let mut t = Trunk::new();
    t.add_control(CC);
    t.add_talkgroup(tg, 1, false);
    t
}

#[test]
fn clear_call_followed_and_back() {
    let mut rng = Rng(21);
    let ch = Chan {
        offset_hz: 250.0,
        cnr_db: Some(14.0),
        clock_ppm: 30.0,
        ..Chan::default()
    };
    let vf = BASE + 37 * 12_500;
    let cca = control(
        7,
        &Grant {
            tg: 100,
            n: 37,
            svc: 0,
            from_ms: 1500,
            to_ms: 4500,
        },
        ch,
        &mut rng,
    );
    let va = voice(
        7,
        1500,
        4300,
        Chan {
            offset_hz: -300.0,
            ..ch
        },
        &mut rng,
    );
    let mut t = follower(100);
    let r = simulate(&cca, &va, vf, Some(0x80), &mut t);
    println!("tunes {:?}", r.tunes);
    for e in &r.events {
        println!("{e:?}");
    }
    // control, voice, control
    assert_eq!(
        r.tunes.iter().map(|x| x.2).collect::<Vec<_>>(),
        vec![TuneKind::Control, TuneKind::Voice, TuneKind::Control]
    );
    assert_eq!(r.tunes[1].1, vf);
    assert!(
        r.tunes[1].0 >= 1500 && r.tunes[1].0 < 1700,
        "tuned soon after the grant"
    );
    assert!(r.events.iter().any(|(_, e)| *e
        == Event::CallStart {
            tg: 100,
            freq_hz: vf
        }));
    let end = r
        .events
        .iter()
        .find(|(_, e)| matches!(e, Event::CallEnd { .. }))
        .unwrap();
    assert_eq!(
        end.1,
        Event::CallEnd {
            tg: 100,
            clean: true
        }
    );
    // terminators at about 4.3 s, then 2 s of hang
    assert!(end.0 >= 6200 && end.0 < 6500, "ended at {}", end.0);
    assert!(r.events.iter().any(|(_, e)| matches!(
        e,
        Event::ControlFound {
            freq_hz: CC,
            nac: NAC
        }
    )));
    assert!(r
        .events
        .iter()
        .any(|(_, e)| matches!(e, Event::Unknown { .. })));
    assert!(t.iden(1).is_some());
    assert_eq!(t.site().wacn, 0x12345);
}

#[test]
fn encrypted_voice_left_at_once() {
    let mut rng = Rng(22);
    let ch = Chan {
        cnr_db: Some(16.0),
        ..Chan::default()
    };
    let vf = BASE + 12 * 12_500;
    let cca = control(
        6,
        &Grant {
            tg: 100,
            n: 12,
            svc: 0,
            from_ms: 1000,
            to_ms: 4000,
        },
        ch,
        &mut rng,
    );
    let va = voice(6, 1000, 3800, ch, &mut rng);
    let mut t = follower(100);
    let r = simulate(&cca, &va, vf, Some(0x84), &mut t);
    let kinds: Vec<_> = r.tunes.iter().map(|x| x.2).collect();
    assert_eq!(
        kinds,
        vec![TuneKind::Control, TuneKind::Voice, TuneKind::Control],
        "{:?}",
        r.tunes
    );
    assert!(
        r.tunes[2].0 - r.tunes[1].0 < 500,
        "left within half a second"
    );
    assert!(r.events.iter().any(|(_, e)| *e
        == Event::Encrypted {
            tg: 100,
            algid: 0x84,
            kid: 0x42
        }));
    assert_eq!(t.counts().encrypted, 1);
}

#[test]
fn encrypted_grant_never_tuned() {
    let mut rng = Rng(23);
    let ch = Chan {
        cnr_db: Some(16.0),
        ..Chan::default()
    };
    let cca = control(
        4,
        &Grant {
            tg: 100,
            n: 12,
            svc: 0x40,
            from_ms: 1000,
            to_ms: 3000,
        },
        ch,
        &mut rng,
    );
    let va = vec![0i16; cca.len()];
    let mut t = follower(100);
    let r = simulate(&cca, &va, BASE + 12 * 12_500, None, &mut t);
    assert_eq!(r.tunes.len(), 1);
    assert!(r
        .events
        .iter()
        .any(|(_, e)| matches!(e, Event::Encrypted { tg: 100, .. })));
}

#[test]
fn control_channel_lost_hunts() {
    let mut rng = Rng(24);
    let ch = Chan {
        cnr_db: Some(16.0),
        ..Chan::default()
    };
    let mut cca = control(
        6,
        &Grant {
            tg: 1,
            n: 1,
            svc: 0,
            from_ms: 99_000,
            to_ms: 99_000,
        },
        ch,
        &mut rng,
    );
    // the control channel fades away after 1 s
    let fade = Chan {
        cnr_db: Some(-20.0),
        ..Chan::default()
    };
    for (i, x) in modulate(&random_dibits(4800 * 6, &mut rng), fade, &mut rng)
        .into_iter()
        .enumerate()
    {
        if i >= ms(1000) && i < cca.len() {
            cca[i] = x;
        }
    }
    let mut t = Trunk::new();
    t.add_control(CC);
    t.add_control(CC + 25_000);
    let r = simulate(&cca, &vec![0; cca.len()], 0, None, &mut t);
    assert!(r.events.iter().any(|(_, e)| *e == Event::ControlLost));
    let lost = r.tunes.iter().find(|x| x.1 == CC + 25_000).unwrap();
    assert!(lost.0 >= 3900 && lost.0 < 4200, "hunting at {}", lost.0);
}
