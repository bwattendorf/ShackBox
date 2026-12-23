//! The one real recording: Wikimedia Commons `Acars_sample.ogg` (public
//! domain, released by its uploader; one block received on 130.025 MHz
//! in 2006). Not in this repository: fetch it from
//! https://upload.wikimedia.org/wikipedia/commons/3/3d/Acars_sample.ogg ,
//! convert it to a 12 kHz mono 16-bit WAV (for example
//! `ffmpeg -i Acars_sample.ogg -ac 1 -ar 12000 acars_12k.wav`) and run
//!
//! `ACARS_WAV=/path/acars_12k.wav cargo test -p acars --test real_audio -- --ignored`
//!
//! (default path: `/root/acars-fixture/acars_12k.wav`).

mod common;

#[test]
#[ignore = "needs the Commons recording converted to 12 kHz WAV (see the file's docs)"]
fn the_commons_sample_decodes_with_a_good_bcs() {
    let path =
        std::env::var("ACARS_WAV").unwrap_or_else(|_| "/root/acars-fixture/acars_12k.wav".into());
    let bytes = std::fs::read(&path).unwrap_or_else(|e| panic!("{path}: {e}"));
    let audio = common::wav_12k_mono(&bytes);
    // Feed it as a stream, then a little silence.
    let mut rx = acars::rx::Receiver::new();
    let mut got = Vec::new();
    for c in audio.chunks(160).chain(std::iter::once(&[0i16; 1200][..])) {
        rx.push(c, &mut |m| got.push(common::Owned::from(m)));
    }
    for m in &got {
        println!("{m:?}");
    }
    assert_eq!(got.len(), 1, "{:?}", rx.stats());
    let m = &got[0];
    assert!(
        m.bcs_ok,
        "the BCS (CRC-16/KERMIT over Mode..ETX with parity) must pass"
    );
    assert_eq!(m.parity_errors, 0);
    assert_eq!(m.mode, b'2');
    assert_eq!(&m.address, b"B-18722");
    assert_eq!(m.ack, 0x15, "NAK");
    assert_eq!(&m.label, b"B9");
    assert_eq!(m.block_id, b'2');
    assert_eq!(m.msg_no.as_deref(), Some(&b"L05A"[..]));
    assert_eq!(m.flight.as_deref(), Some(&b"CI5118"[..]));
    assert!(
        m.text.starts_with(b"L05ACI5118/"),
        "{}",
        String::from_utf8_lossy(&m.text)
    );
    assert!(m.complete);
    assert_eq!(rx.stats().blocks.failed, 0);

    // The same with the stream started a few samples later, and upside
    // down (the decoder must not depend on either).
    for skip in 1..10 {
        for flip in [false, true] {
            let a: Vec<i16> = audio[skip..]
                .iter()
                .map(|&v| if flip { v.saturating_neg() } else { v })
                .chain([0i16; 1200])
                .collect();
            let (got, st) = common::decode(&a);
            assert_eq!(got.len(), 1, "skip {skip} flip {flip}: {st:?}");
            assert!(got[0].bcs_ok && got[0].address == *b"B-18722" && got[0].label == *b"B9");
        }
    }
}
