//! The AX.25 switch (several links), the web PTT gate (a request from the
//! network must never key without the right MAC), and the XARA frame
//! readers (KISS, CQ, HF and FM frame headers, text decompression).
#![allow(clippy::unwrap_used)]

use std::hint::black_box;

#[test]
fn ax25_switch() {
    use aprs::ax25::{encode_frame, Addr, CmdResp, Fields};
    let me = Addr::parse("W1BAW-1").unwrap();
    let mut seeds = Vec::new();
    for (i, call) in ["K1ABC", "K1ABC-1", "K1ABC-2", "K1ABC-3", "K1ABC-4"]
        .iter()
        .enumerate()
    {
        let src = Addr::parse(call).unwrap();
        for (ctl, info) in [
            (0x3Fu8, &b""[..]),
            ((i as u8) << 1, b"L\r"),
            (0x21, b""),
            (0x53, b""),
        ] {
            let mut out = [0u8; 300];
            let f = Fields {
                dst: &me,
                src: &src,
                digis: &[],
                cr: CmdResp::Command,
                control: ctl,
                pid: if ctl & 1 == 0 { Some(0xF0) } else { None },
                info,
            };
            if let Some(n) = encode_frame(&f, &mut out) {
                seeds.push(out[..n].to_vec());
            }
        }
    }
    fuzzkit::run(
        fuzzkit::Config::new("ax25_switch", 10_000),
        move |rng: &mut fuzzkit::Rng| {
            (0..rng.range(1, 60))
                .map(|_| fuzzkit::gen_bytes(rng, &seeds, 300))
                .collect::<Vec<_>>()
        },
        move |frames: &Vec<Vec<u8>>, rng| {
            let mut sw = Box::new(ax25link::switch::Switch::<4>::new());
            sw.set_call(me);
            sw.listen(true);
            let mut out = [0u8; 400];
            for f in frames {
                sw.rx_frame(f);
                sw.tick(rng.below(5000) as u32);
                while let Some(n) = sw.poll_tx(&mut out) {
                    assert!(n <= out.len());
                }
            }
        },
        |frames: &Vec<Vec<u8>>| {
            frames
                .iter()
                .map(|f| fuzzkit::show_bytes(f))
                .collect::<Vec<_>>()
                .join("\n")
        },
    );
}

#[test]
fn web_ptt_gate_never_keys_without_the_mac() {
    // random logins and commands from the network: never PTT
    fuzzkit::bytes("webptt_gate", 100_000, &[], 2000, |b| {
        let key = webptt::key_from_password(&[1; 16], b"made-up password");
        let mut g = webptt::Gate::new(Some(key), 1000, 30_000, 10_000);
        let mut now = 0u32;
        for (i, c) in b.chunks(53).enumerate() {
            now = now.wrapping_add(u32::from(c.first().copied().unwrap_or(0)) * 10);
            let _ = g.challenge(now, fuzzkit::arr::<16>(c.get(1..).unwrap_or(&[])));
            let _ = g.login(now, &fuzzkit::arr::<32>(c.get(17..).unwrap_or(&[])));
            let mac = fuzzkit::arr::<{ webptt::MAC_LEN }>(c.get(49..).unwrap_or(&[]));
            let _ = g.command(now, i as u32, c.get(2).copied().unwrap_or(0), &mac);
            assert!(!g.ptt(now), "random bytes keyed the web PTT");
            assert!(!g.logged_in(), "random bytes logged in");
        }
    });
}

#[test]
fn xara_frames() {
    fuzzkit::bytes(
        "xara_frames",
        50_000,
        &[b"\xC0\x00W1BAW\xC0", b"CQ W1BAW FN42"],
        600,
        |b| {
            let _ = black_box(xara_arq::kiss::decode(b));
            let _ = black_box(xara_arq::ax25::decode(b));
            for cmd in [
                xara_arq::kiss::Command::Ax25,
                xara_arq::kiss::Command::Ax25Long,
                xara_arq::kiss::Command::Generic,
            ] {
                let _ = black_box(xara_arq::ax25::parse(b, cmd));
            }
            let _ = black_box(xara_arq::cq::parse(b));
            for m in [0u8, 1, 0x55, 0xFF] {
                let _ = black_box(xara_arq::hf::frames::parse(b, m));
            }
            let _ = black_box(xara_arq::bits::Bits::unpack(b));
            let _ = black_box(xara_arq::textcomp::decompress(b));
            let _ = black_box(xara_phy::hf::frame::Header::parse(b));
            let _ = black_box(xara_phy::fm::frame::Record0::parse(b));
        },
    );
}
