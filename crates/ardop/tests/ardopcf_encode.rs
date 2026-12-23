//! Our frame encoder against ardopcf's own: every frame type we build,
//! byte for byte.
//!
//! `ARDOPCF` is the output of a probe program linked against the object
//! files of ardopcf 1.0.4.1.3 (commit e27af04, MIT, built locally
//! 2026-12-16) that calls its encoders (`EncodeFSKData`, `EncodePSKData`,
//! `EncodeARQConRequest`, `EncodePing`, `Encode4FSKIDFrame`,
//! `EncodeConACKwTiming`, `EncodePingAck`, `EncodeDATAACK`,
//! `EncodeDATANAK`, `Encode4FSKControl`) on fixed inputs and prints, per
//! frame, its length, the FNV-1a 64-bit hash of its bytes and, for frames
//! of 18 bytes or fewer, the bytes. See docs/PROVENANCE.md.
//!
//! Inputs: data byte i = (37 i + 5) mod 256, session ID 0x5A, full frames
//! (even types) and a third full (odd types); ConReq from N0CALL to
//! N1CALL-3 for ardopcf's bandwidth settings 0..7 (200F, 500F, 1000F,
//! 2000F, 200M, 500M, 1000M, 2000M); Ping N0CALL to N1CALL-3; ID N0CALL-7
//! FN42hl; ConAck with a 250 ms leader; PingAck S:N 5 dB quality 80; ACK
//! quality 90; NAK quality 50.

use ardop::encode::Encoded;
use ardop::frames::{Bandwidth, BandwidthSetting};
use ardop::station::{Grid, StationId};

const ARDOPCF: &str = "\
data 48 16 25 44229eaefd93dbf5 
data 49 5 25 6c93b542afa945ee 
data 42 16 29 f51061f199fea5e7 
data 43 5 29 52a96747db05ab2c 
data 40 64 101 11899222605efca8 
data 41 21 101 05dcc3afa4552039 
data 44 108 149 8bb2af7b0b1bef19 
data 45 36 149 b4ca53adff265e5d 
data 46 128 197 b8589aa58520e739 
data 47 42 197 154a9b7e8901b8e6 
data 4c 32 45 2fc353f2c3bdcd2d 
data 4d 10 45 59cfad35cb7b97d4 
data 4a 64 85 47320fdbd77edd20 
data 4b 21 85 3a508030acf589b0 
data 50 128 200 1df492407c04dc51 
data 51 42 200 c7e735f6782802b2 
data 52 216 296 e0aafd5b2f7b64cd 
data 53 72 296 d226292e435673c2 
data 54 256 392 b289f13821d418d0 
data 55 85 392 56d3f79e2b98d45e 
data 60 256 398 2f27212637e590f3 
data 61 85 398 46d9f7b91d26e136 
data 62 432 590 87d57f97fb16f559 
data 63 144 590 dc809a6152e00268 
data 64 512 782 8e33c051a9589ce7 
data 65 170 782 1c3cd135543e2ad1 
data 70 512 794 7b87112cba1ae387 
data 71 170 794 050cc14f61a837f3 
data 72 864 1178 53a1f77840264b2f 
data 73 288 1178 9430d45188af3906 
data 74 1024 1562 75b971089aed792f 
data 75 341 1562 c12d79971ce0e7d1 
conreq 0 18 c7f84ba439a4ec42 35cab908e1b2c010b918e1b2c01348c67b14
conreq 1 18 431ea9d8a429dc98 36c9b908e1b2c010b918e1b2c01348c67b14
conreq 2 18 70b3fa6f26cb101e 37c8b908e1b2c010b918e1b2c01348c67b14
conreq 3 18 00c2a712ffc77f98 38c7b908e1b2c010b918e1b2c01348c67b14
conreq 4 18 31b1f90e964edaaa 31ceb908e1b2c010b918e1b2c01348c67b14
conreq 5 18 2e56ee1719193660 32cdb908e1b2c010b918e1b2c01348c67b14
conreq 6 18 5e44d00e509dba2e 33ccb908e1b2c010b918e1b2c01348c67b14
conreq 7 18 5f77b55c7b1cbd70 34cbb908e1b2c010b918e1b2c01348c67b14
ping 18 c724d77ac1144038 3ec1b908e1b2c010b918e1b2c01348c67b14
id 18 7dbfbd554d4e80b3 30cfb908e1b2c0179ae512a2c000123d25af
conack 39 5 02e69493e84979fa 3963191919
conack 3a 5 4a21c7e4cff91170 3a60191919
conack 3b 5 f546fc982b010bae 3b61191919
conack 3c 5 556a48cc0e4cfda0 3c66191919
pingack 5 5b5f867e71a224e3 3dc27d7d7d
ack90 2 0aaa0407b7036bd7 faa0
nak50 2 082b6807b4e51adf 065c
ctrl 23 2 07c94707b4921871 2379
ctrl 24 2 07b84a07b483aa57 247e
ctrl 29 2 07dd4507b4a2be15 2973
ctrl 2c 2 07d35207b49a7fa7 2c76
ctrl 2d 2 07d05107b498481d 2d77
ctrl 2e 2 07da4007b4a07fbf 2e74";

fn fnv(b: &[u8]) -> u64 {
    let mut h: u64 = 0xcbf2_9ce4_8422_2325;
    for &x in b {
        h ^= x as u64;
        h = h.wrapping_mul(0x0100_0000_01b3);
    }
    h
}

fn line(what: &str, e: &Encoded) -> String {
    let b = e.as_slice();
    let mut s = format!("{what} {} {:016x} ", b.len(), fnv(b));
    if b.len() <= 18 {
        for x in b {
            s.push_str(&format!("{x:02x}"));
        }
    }
    s
}

#[test]
fn every_frame_type_encodes_as_ardopcf_does() {
    let data: Vec<u8> = (0..1100usize).map(|i| (i * 37 + 5) as u8).collect();
    let full = [
        (0x48u8, 16usize),
        (0x42, 16),
        (0x40, 64),
        (0x44, 108),
        (0x46, 128),
        (0x4C, 32),
        (0x4A, 64),
        (0x50, 128),
        (0x52, 216),
        (0x54, 256),
        (0x60, 256),
        (0x62, 432),
        (0x64, 512),
        (0x70, 512),
        (0x72, 864),
        (0x74, 1024),
    ];
    let mut ours = vec![];
    let mut e = Encoded::new();
    for (t, cap) in full {
        for odd in 0..2u8 {
            let n = if odd == 1 { cap / 3 } else { cap };
            assert_eq!(e.data(t + odd, 0x5A, &data[..n]), Ok(n));
            ours.push(line(&format!("data {:02x} {n}", t + odd), &e));
        }
    }
    let me = StationId::parse(b"N0CALL").unwrap();
    let them = StationId::parse(b"N1CALL-3").unwrap();
    let bws = [
        Bandwidth::B200,
        Bandwidth::B500,
        Bandwidth::B1000,
        Bandwidth::B2000,
    ];
    for i in 0..8 {
        e.con_req(
            BandwidthSetting {
                bandwidth: bws[i % 4],
                forced: i < 4,
            },
            &me,
            &them,
        );
        ours.push(line(&format!("conreq {i}"), &e));
    }
    e.ping(&me, &them);
    ours.push(line("ping", &e));
    e.id(
        &StationId::parse(b"N0CALL-7").unwrap(),
        &Grid::parse(b"FN42hl").unwrap(),
    );
    ours.push(line("id", &e));
    for (i, bw) in bws.iter().enumerate() {
        e.con_ack(*bw, 250, 0x5A);
        ours.push(line(&format!("conack {:02x}", 0x39 + i), &e));
    }
    e.ping_ack(5, 80);
    ours.push(line("pingack", &e));
    e.ack(90, 0x5A);
    ours.push(line("ack90", &e));
    e.nak(50, 0x5A);
    ours.push(line("nak50", &e));
    for t in [0x23u8, 0x24, 0x29, 0x2C, 0x2D, 0x2E] {
        e.control(t, 0x5A).unwrap();
        ours.push(line(&format!("ctrl {t:02x}"), &e));
    }
    let theirs: Vec<&str> = ARDOPCF.lines().map(str::trim).collect();
    assert_eq!(ours.len(), theirs.len());
    for (o, t) in ours.iter().zip(&theirs) {
        assert_eq!(o.trim_end(), *t);
    }
}
