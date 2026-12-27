//! The receivers and the way sound reaches them, on made-up sound.
mod common;
use common::*;
use shackbox_beside::clock::{hhmm, unix_ms, Timeline};
use shackbox_beside::listen::{Heard, Listener, Sound, HELL_KEEP};
use shackbox_beside::pcm::{recorder, wav_head, Format, Mono, Side};
use shackbox_beside::{feed, page};
use std::io::Read;
use std::sync::{mpsc, Mutex};

/// 2026-12-25 20:08 UTC, the first minute of `common::wwv`, in ms since 1970.
const WWV_START: i64 = 1_798_229_280_000;

/// The receivers are bigger than a test thread's stack in a debug build.
fn roomy<T: Send>(f: impl FnOnce() -> T + Send) -> T {
    std::thread::scope(|s| {
        std::thread::Builder::new()
            .stack_size(32 << 20)
            .spawn_scoped(s, f)
            .expect("thread")
            .join()
            .expect("no panic")
    })
}

/// Push it all, the first sample at `at`, and end.
fn heard(x: &[i16], rate: u32, recording: bool, at: i64) -> Heard {
    roomy(|| {
        let mut l = Listener::new(rate, recording, 980).expect("rate");
        for (i, c) in x.chunks(rate as usize / 50).enumerate() {
            l.push(c, at + 20 * i as i64);
        }
        l.end();
        l.heard().clone()
    })
}

#[test]
fn wwv_gives_the_time_and_how_far_the_clock_is_off() {
    // at two rates, with the computer 1.5 s fast and 0.7 s slow
    for (rate, off) in [(48_000, 1_500), (12_000, -700)] {
        let x = to_i16(&wwv(4, rate, 4000.0, 300.0));
        let t = heard(&x, rate, false, WWV_START + off).wwv.expect("a time");
        assert!(
            ["2026-12-25 20:10", "2026-12-25 20:11"].contains(&t.utc.as_str()),
            "{t:?}"
        );
        assert!(t.dst && !t.leap_warning && t.ut1_dsec == 2, "{t:?}");
        let ahead = t.clock_ahead_ms.expect("two minutes agree");
        assert!((ahead - off).abs() <= 60, "{ahead} for {off}");
    }
}

#[test]
fn a_recording_says_nothing_about_the_clock() {
    let x = to_i16(&wwv(4, RATE, 4000.0, 300.0));
    let t = heard(&x, RATE, true, 0).wwv.expect("a time");
    assert!(t.agree >= 2 && t.clock_ahead_ms.is_none());
}

#[test]
fn one_minute_alone_does_not_judge_the_clock() {
    let x = to_i16(&wwv(2, RATE, 4000.0, 300.0));
    if let Some(t) = heard(&x, RATE, false, WWV_START).wwv {
        assert!(t.agree < 2 && t.clock_ahead_ms.is_none(), "{t:?}");
    }
}

/// How well the picture fits `text`, 1 at best: the ink in each column against
/// the ink that column should have, at the place where it fits best. How high
/// the letters sit does not matter, as it does not to an eye. (Whether letters
/// can be read in noise is tested in `crates/hell`.)
fn fits(h: &Heard, text: &str) -> f64 {
    let got: Vec<f64> = (h.hell.iter())
        .map(|c| c.iter().map(|v| f64::from(*v)).sum())
        .collect();
    let want: Vec<f64> = (text.bytes())
        .flat_map(|c| {
            let g = hell::font::glyph(c).expect("in the font");
            (0..7usize).map(move |x| {
                let ink = g.iter().filter(|r| x < 5 && **r >> (4 - x) & 1 == 1);
                ink.count() as f64
            })
        })
        .collect();
    let fit = |g: &[f64]| {
        let n = want.len() as f64;
        let (mg, mw) = (g.iter().sum::<f64>() / n, want.iter().sum::<f64>() / n);
        let (mut gw, mut gg, mut ww) = (0.0, 0.0, 0.0);
        for (g, w) in g.iter().zip(&want) {
            gw += (g - mg) * (w - mw);
            gg += (g - mg) * (g - mg);
            ww += (w - mw) * (w - mw);
        }
        gw / (gg * ww).sqrt().max(1.0)
    };
    got.windows(want.len()).map(fit).fold(0.0, f64::max)
}

#[test]
fn hell_gives_the_right_picture() {
    let text = "CQ CQ DE K1ABC K1ABC PSE K";
    for rate in [12_000, 24_000] {
        let h = heard(
            &to_i16(&hell(text, rate, 980.0, 6000.0, 600.0)),
            rate,
            true,
            0,
        );
        let (right, wrong) = (fits(&h, text), fits(&h, "THE QUICK BROWN FOX JUMPS"));
        assert!(right > 0.8 && wrong < 0.6, "{rate}: {right:.2} {wrong:.2}");
    }
    // another tone is not the one listened to
    let far = heard(
        &to_i16(&hell(text, RATE, 2400.0, 6000.0, 600.0)),
        RATE,
        true,
        0,
    );
    assert!(fits(&far, text) < 0.6);
}

fn jt_minute(at: f64, seconds: f64) -> Vec<i16> {
    let mut b = noise(seconds, RATE, 1000.0, 3);
    add_jt65(&mut b, "CQ K1ABC FN42", 1270.5, at + 1.0, 150.0);
    add_jt9(&mut b, "CQ G4ABC IO91", 3100.0, at + 1.0, 100.0);
    add_jt9(&mut b, "W9XYZ K1ABC -15", 1897.0, at + 1.2, 100.0);
    to_i16(&b)
}

#[test]
fn jt65_and_jt9_at_the_same_time_each_once() {
    let h = heard(&jt_minute(0.0, 60.0), RATE, true, 0);
    let got: Vec<_> = (h.jt.iter())
        .map(|l| (l.mode, l.hz, l.text.as_str(), l.time.as_str()))
        .collect();
    assert_eq!(
        got,
        [
            ("JT65", 1270, "CQ K1ABC FN42", "+00:00"),
            ("JT9", 1897, "W9XYZ K1ABC -15", "+00:00"),
            ("JT9", 3100, "CQ G4ABC IO91", "+00:00"),
        ]
    );
}

#[test]
fn live_sound_starts_in_the_middle_of_a_minute() {
    // begins 20 s before 20:09: the messages are in the minute after it
    let at = WWV_START + 40_000;
    let h = heard(&jt_minute(20.0, 80.0), RATE, false, at);
    assert_eq!(h.jt_minutes, 1, "the part minute is not tried");
    assert_eq!(h.jt.len(), 3, "{:?}", h.jt);
    assert!(h.jt.iter().all(|l| l.time == "20:09"));
    assert!(h.jt.iter().all(|l| l.dt_s.abs() < 0.4), "{:?}", h.jt);
}

#[test]
fn a_gap_throws_the_minute_away() {
    let x = jt_minute(0.0, 60.0);
    let h = roomy(|| {
        let mut l = Listener::new(RATE, false, 980).expect("rate");
        for (i, c) in x.chunks(240).enumerate() {
            if i == 1000 {
                l.gap();
            }
            l.push(c, WWV_START + 20 * i as i64);
        }
        l.end();
        l.heard().clone()
    });
    assert!(h.jt.is_empty() && h.jt_minutes == 0);
}

#[test]
fn noise_and_silence_say_nothing() {
    let h = heard(&to_i16(&noise(125.0, RATE, 1000.0, 9)), RATE, true, 0);
    assert_eq!((h.jt.len(), h.jt_minutes, h.wwv.is_none()), (0, 2, true));
    let quiet = roomy(|| {
        let mut l = Listener::new(RATE, true, 980).expect("rate");
        l.push(&[0; 36_000], 0);
        l.heard().clone()
    });
    assert_eq!((quiet.sound, quiet.hell.len()), (Sound::Silent, 0));
    assert!(!quiet.wwv_signal);
}

#[test]
fn how_loud_it_is() {
    let at = |v: i16| {
        roomy(move || {
            let mut l = Listener::new(48_000, true, 980).expect("rate");
            l.push(&vec![v; 24_000], 0);
            l.heard().sound
        })
    };
    assert_eq!(at(3), Sound::Silent);
    assert_eq!(at(3_000), Sound::Good);
    assert_eq!(at(i16::MAX), Sound::TooLoud);
    assert_eq!(at(i16::MIN), Sound::TooLoud);
}

#[test]
fn wav_heads() {
    let f = Format {
        rate: 48_000,
        channels: 2,
    };
    let good = wav(&[1, 2, 3, 4], 48_000, 2);
    let mut r = good.as_slice();
    assert_eq!(wav_head(&mut r), Ok((f, 8)));
    assert_eq!(r.len(), 8, "left at the samples");
    // a part we do not know, of an odd length, is stepped over
    let mut odd = good[..12].to_vec();
    odd.extend(b"LIST\x03\0\0\0abc\0");
    odd.extend(&good[12..]);
    assert_eq!(wav_head(&mut odd.as_slice()), Ok((f, 8)));
    let mut float = good.clone();
    float[20] = 3;
    for (what, b) in [
        ("44100", wav(&[0; 4], 44_100, 1)),
        ("channels", wav(&[0; 6], 48_000, 3)),
        ("16-bit", float),
        ("not a WAV", b"hello, this is text".to_vec()),
        ("cut short", good[..30].to_vec()),
        ("cut short", Vec::new()),
    ] {
        let e = wav_head(&mut b.as_slice()).expect_err(what);
        assert!(e.contains(what), "{e}");
    }
}

#[test]
fn sides_and_bytes_in_any_pieces() {
    let b: Vec<u8> = [100i16, -50, 300, 500]
        .iter()
        .flat_map(|v| v.to_le_bytes())
        .collect();
    for (side, want) in [
        (Side::Left, [100, 300]),
        (Side::Right, [-50, 500]),
        (Side::Both, [25, 400]),
    ] {
        for n in 1..=8 {
            let mut m = Mono::new(
                Format {
                    rate: 48_000,
                    channels: 2,
                },
                side,
            );
            let got: Vec<i16> = b.chunks(n).flat_map(|c| m.push(c)).collect();
            assert_eq!(got, want, "{side:?} in pieces of {n}");
        }
    }
}

#[test]
fn a_recorder_gets_the_device_name_as_one_argument() {
    let name = "USB Audio CODEC; rm -rf /";
    for (os, program) in [
        ("linux", "arecord"),
        ("windows", "ffmpeg"),
        ("macos", "ffmpeg"),
    ] {
        let (p, args) = recorder(os, name);
        assert_eq!(p, program);
        assert_eq!(args.iter().filter(|a| a.contains(name)).count(), 1, "{os}");
        assert!(args.iter().any(|a| a == "48000"));
    }
}

#[test]
fn time_follows_the_soonest_lump() {
    let mut t = Timeline::default();
    let now = 1_000_000;
    // 100 ms lumps that arrive 0 to 80 ms late
    for i in 0..50i64 {
        let late = if i == 3 { 0 } else { 20 + i * 7 % 61 };
        let (at, gap) = t.block(1200, 12_000, now + (i + 1) * 100 + late);
        assert!(!gap);
        if i >= 3 {
            assert!((at - (now + i * 100)).abs() <= 2, "{i}: {at}");
        }
    }
    // five seconds go missing
    let (at, gap) = t.block(1200, 12_000, now + 5_100 + 5_000);
    assert!(gap);
    assert_eq!(at, now + 10_000);
}

#[test]
fn dates() {
    let tc = |year, day_of_year, hour, minute| wwv::code::TimeCode {
        year,
        day_of_year,
        month: 1,
        day: 1,
        hour,
        minute,
        dst1: false,
        dst2: false,
        leap_warning: false,
        ut1_positive: true,
        ut1_dsec: 0,
        confidence: 100,
    };
    assert_eq!(unix_ms(&tc(1970, 1, 0, 0)), 0);
    assert_eq!(unix_ms(&tc(2000, 61, 0, 0)), 951_868_800_000); // 1 March 2000
    assert_eq!(unix_ms(&tc(2026, 359, 20, 8)), WWV_START);
    assert_eq!(hhmm(WWV_START), "20:08");
}

/// Gives some sound, then fails, as a cable that is pulled out.
struct Pulled(Vec<u8>);
impl Read for Pulled {
    fn read(&mut self, b: &mut [u8]) -> std::io::Result<usize> {
        if self.0.is_empty() {
            return Err(std::io::Error::other("device gone"));
        }
        let n = b.len().min(self.0.len());
        b[..n].copy_from_slice(&self.0[..n]);
        self.0.drain(..n);
        Ok(n)
    }
}

#[test]
fn a_source_that_fails_is_told() {
    let f = Format {
        rate: 12_000,
        channels: 1,
    };
    let (to, from) = mpsc::sync_channel(feed::AHEAD);
    let n = feed::read(Pulled(vec![1; 24_000]), u64::MAX, f, Side::Left, || 0, &to);
    assert_eq!(n, 24_000);
    drop(to);
    let shared = Mutex::new(Heard::default());
    let told = &shared;
    roomy(move || {
        let l = Listener::new(12_000, true, 980).expect("rate");
        feed::hear(&from, l, 12_000, false, told);
    });
    let h = shared.into_inner().expect("whole");
    assert_eq!(h.sound, Sound::Ended);
    assert!(h.trouble.expect("told").contains("device gone"));
}

#[test]
fn the_page_tells_it() {
    let x = to_i16(&hell("K", RATE, 980.0, 6000.0, 600.0));
    let mut h = heard(&x, RATE, true, 0);
    h.trouble = Some("a \"quoted\" \\ name".into());
    let get = |p: &str| {
        let r = page::respond(
            &format!("GET {p} HTTP/1.1\r\nHost: localhost\r\n\r\n"),
            None,
            &h,
        );
        assert!(r.starts_with("HTTP/1.1 200"), "{p}");
        r.split_once("\r\n\r\n").expect("body").1.to_string()
    };
    assert!(get("/heard.json").contains(r#""trouble":"a \"quoted\" \\ name""#));
    assert!(get("/state.json").contains("Sound only"));
    let cols = |s: &str| s.split('"').nth(5).map_or(0, |c| c.len() / 14) as u64;
    let n = h.hell_count;
    assert!(n > 5);
    assert_eq!(cols(&get("/hell.json?from=0")), n);
    assert_eq!(cols(&get(&format!("/hell.json?from={}", n - 2))), 2);
    assert_eq!(cols(&get(&format!("/hell.json?from={n}"))), 0);
    assert_eq!(
        cols(&get(&format!("/hell.json?from={}", n + 9))),
        n,
        "started again"
    );
    assert_eq!(cols(&get("/hell.json?from=x")), n);
    // only the last columns are kept, and asking for older ones gives those
    h.hell = std::iter::repeat_n([0; 14], HELL_KEEP).collect();
    h.hell_count = 1_000_000;
    assert_eq!(cols(&page::hell_json(&h, 3)), HELL_KEEP as u64);
}

/// The WSJT project's sample `130610_2343.wav` (SourceForge, wsjt/samples/
/// JT9+JT65), used in place and never copied here:
/// `JT_SAMPLE=/path/130610_2343.wav cargo test -p shackbox-beside -- --ignored`
#[test]
#[ignore = "needs a recording that is not in the repository"]
fn a_real_recording() {
    let name = std::env::var("JT_SAMPLE").expect("JT_SAMPLE");
    let b = std::fs::read(name).expect("file");
    let mut r = b.as_slice();
    let (f, n) = wav_head(&mut r).expect("wav");
    let x = Mono::new(f, Side::Left).push(&r[..n as usize]);
    let h = heard(&x, f.rate, true, 0);
    for l in &h.jt {
        println!("{l:?}");
    }
    for mode in ["JT65", "JT9"] {
        assert!(
            h.jt.iter().filter(|l| l.mode == mode).count() >= 3,
            "{mode}"
        );
    }
}
