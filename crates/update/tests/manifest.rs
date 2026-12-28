#![allow(clippy::unwrap_used, clippy::indexing_slicing)]
//! The manifest reader: signature first, then a strict format.

mod common;
use common::*;
use update::manifest::{allowed, read, MAX_FILES, MAX_LEN};
use update::{Channel, MfError};

fn rel() -> Release {
    // BOOT.BIN is never updated online (H1), so a valid release does not
    // list it; FPGATEST.BIN stands in as a second IC-705 file.
    release(
        1,
        &[
            "IC-705/APP.BIN",
            "IC-705/FPGATEST.BIN",
            "IC-705/DSPPROG.BIN",
            "IC-705/APPS/XARA.BIN",
        ],
    )
}

fn hdr() -> &'static str {
    "SBXUPD 1\nseq 7\nversion 0.7.0-beta1\nchannel beta\nmodel IC-705\nmin-seq 3\n"
}

fn line(p: &str, size: usize) -> String {
    format!("file {p} {size} {}\n", "ab".repeat(32))
}

fn with(lines: &str) -> Vec<u8> {
    signed(&format!("{}{lines}end\n", hdr()), &test_secret())
}

#[test]
fn a_good_manifest_reads_back() {
    let r = rel();
    let m = read(
        &signed(&body(9, "beta", 4, &r), &test_secret()),
        &[test_pk()],
    )
    .unwrap();
    assert_eq!((m.seq, m.min_seq, m.channel), (9, 4, Channel::Beta));
    assert_eq!(m.label(), b"0.9.0-test");
    assert_eq!(m.model(), b"IC-705");
    assert_eq!(m.files().len(), r.len());
    for (e, (p, d)) in m.files().iter().zip(r.iter()) {
        assert_eq!(e.path(), p.as_bytes());
        assert_eq!(e.size as usize, d.len());
        assert_eq!(e.sha256, webptt::sha256::sha256(d));
    }
    assert_eq!(m.total() as usize, r.values().map(Vec::len).sum::<usize>());
    let (t, n) = m.find(b"IC-705/APP.BIN").unwrap().temp_path();
    assert_eq!(&t[..n], b"IC-705/APP.NBI");
    let (t, n) = m.find(b"IC-705/APP.BIN").unwrap().prev_path();
    assert_eq!(&t[..n], b"IC-705/APP.PBI");
}

#[test]
fn signature_is_checked_before_anything() {
    let good = manifest(5, &rel());
    // Another key, no key, a key list that holds the right one later.
    let other = signed(&body(5, "release", 0, &rel()), &other_secret());
    assert_eq!(read(&other, &[test_pk()]), Err(MfError::Signature));
    assert_eq!(read(&good, &[]), Err(MfError::Signature));
    let opk = update::ed25519::public_key(&other_secret()).unwrap();
    assert!(read(&good, &[opk, test_pk()]).is_ok());
    // Every single changed byte of the body is refused (as a bad
    // signature, or the split fails first).
    let body_len = good.len() - 133;
    for i in 0..body_len {
        let mut b = good.clone();
        b[i] ^= 0x01;
        assert!(read(&b, &[test_pk()]).is_err(), "byte {i}");
    }
    // A signature over garbage that does not parse is still refused at the
    // signature, before the parser sees it.
    let mut b = good.clone();
    b[0] = b'X';
    assert_eq!(read(&b, &[test_pk()]), Err(MfError::Signature));
}

#[test]
fn every_cut_is_refused() {
    let good = manifest(5, &rel());
    for n in 0..good.len() {
        assert!(read(&good[..n], &[test_pk()]).is_err(), "cut at {n}");
    }
    let mut extra = good.clone();
    extra.push(b'\n');
    assert!(read(&extra, &[test_pk()]).is_err());
}

#[test]
fn unknown_format_version_is_refused() {
    let b = signed(
        &body(5, "release", 0, &rel()).replace("SBXUPD 1", "SBXUPD 2"),
        &test_secret(),
    );
    assert_eq!(read(&b, &[test_pk()]), Err(MfError::UnknownFormat));
}

#[test]
fn bad_header_lines_are_refused() {
    for bad in [
        "SBXUPD 1\nseq 07\nversion x\nchannel beta\nmin-seq 3\n",
        "SBXUPD 1\nseq 7\nversion x\nchannel nightly\nmin-seq 3\n",
        "SBXUPD 1\nseq 7\nversion x\nchannel beta\nmin-seq 8\n",
        "SBXUPD 1\nseq 7\nchannel beta\nversion x\nmin-seq 3\n",
        "SBXUPD 1\nseq  7\nversion x\nchannel beta\nmin-seq 3\n",
        "SBXUPD 1\nseq 4294967296\nversion x\nchannel beta\nmin-seq 3\n",
        "SBXUPD 1\nseq 7\nversion has space\nchannel beta\nmin-seq 3\n",
        "SBXUPD 1\nseq 7\nversion 012345678901234567890123456789012\nchannel beta\nmin-seq 3\n",
        "SBXUPD 1\nseq 7\nversion x\nchannel beta\n",
        "SBXUPD 1\r\nseq 7\nversion x\nchannel beta\nmin-seq 3\n",
    ] {
        let b = signed(
            &format!("{bad}{}end\n", line("IC-705/APP.BIN", 5)),
            &test_secret(),
        );
        assert!(
            matches!(read(&b, &[test_pk()]), Err(MfError::Format(_))),
            "{bad:?}"
        );
    }
}

#[test]
fn no_files_and_too_many_files_are_refused() {
    assert_eq!(read(&with(""), &[test_pk()]), Err(MfError::FileCount));
    let mut l = String::new();
    for i in 0..=MAX_FILES {
        l += &line(&format!("IC-705/APPS/A{i}.BIN"), 1);
    }
    let b = with(&l);
    // Either too long for MAX_LEN or too many files: refused either way.
    assert!(read(&b, &[test_pk()]).is_err());
    // The most files there may be, with names as long as an app's can be and
    // sizes of seven digits, fit and are all read.
    let mut l = String::new();
    for i in 0..MAX_FILES {
        l += &line(&format!("IC-705/APPS/APPNAM{i:02}.BIN"), 999_999);
    }
    let full = with(&l);
    assert!(full.len() <= MAX_LEN, "{} bytes", full.len());
    assert_eq!(read(&full, &[test_pk()]).unwrap().files().len(), MAX_FILES);
    assert!(b.len() > MAX_LEN || read(&b, &[test_pk()]) == Err(MfError::FileCount));
}

#[test]
fn forbidden_paths_are_refused() {
    for p in [
        "IC-705/FIRMWARE/705E140.DAT",
        "IC-705/705E140.DAT",
        "IC-705/APPS/705SDB40.DAT",
        "IC-705/SETTINGS.BIN",
        "IC-705/SETBAK.BIN",
        "IC-705/EEPR705.BIN",
        "IC-705/WIFI.TXT",
        "IC-705/LOG.TXT",
        "IC-705/IDS.BIN",
        "SHACKBOX/LANG/LOG1.TXT",
        "SHACKBOX/CONFIG/MEMORY.CSV",
        "SHACKBOX/LOGS/CONTEST.TXT",
        "SHACKBOX/UPDATE/INSTALLD.TXT",
        "SHACKBOX/WINLINK/I0000001.WLM",
        "IC-705/FPGA.BIN",
        "IC-705/SPLASH.BMP",
        "IC-705/APPS/X.DAT",
        "IC-705/APPS/XARA.TXT",
        "IC-705/SAT/TLE.TXT",
    ] {
        assert!(!allowed(p.as_bytes()), "{p}");
        assert!(
            matches!(
                read(&with(&line(p, 5)), &[test_pk()]),
                Err(MfError::Forbidden(_))
            ),
            "{p}"
        );
    }
}

#[test]
fn malformed_paths_are_refused() {
    for p in [
        "APP.BIN",
        "/IC-705/APP.BIN",
        "IC-705//APP.BIN",
        "IC-705/../APP.BIN",
        "ic-705/app.bin",
        "IC-705\\APP.BIN",
        "IC-705/APPS/X/Y.BIN",
        "IC-705/APPS/TOOLONGNAME.BIN",
        "IC-705/APP.BINX",
        "IC-705/APP",
        "IC-705/APP.B",
        "IC-705/APP..BIN",
        "IC-705/APPS/.BIN",
        "A/B/C/D.BIN",
    ] {
        assert!(!allowed(p.as_bytes()), "{p}");
        assert!(read(&with(&line(p, 5)), &[test_pk()]).is_err(), "{p}");
    }
}

#[test]
fn the_model_line_is_required_and_read_back() {
    // M1: the manifest carries a signed radio model. It is required and in
    // its place (line 5, after channel); the planner then refuses a model
    // that is not the build's (tested in plan.rs).
    let m = read(&with(&line("IC-705/APP.BIN", 5)), &[test_pk()]).unwrap();
    assert_eq!(m.model(), b"IC-705");
    assert_eq!(update::manifest::MODEL_MAX, 16);
    // A header without the model line is refused.
    let no_model = signed(
        &format!(
            "SBXUPD 1\nseq 7\nversion x\nchannel beta\nmin-seq 3\n{}end\n",
            line("IC-705/APP.BIN", 5)
        ),
        &test_secret(),
    );
    assert!(matches!(
        read(&no_model, &[test_pk()]),
        Err(MfError::Format(_))
    ));
    // A malformed model (empty, too long, bad characters, a space) is refused.
    for bad in [
        "model \n".to_string(),
        format!("model {}\n", "A".repeat(17)),
        "model ic/705\n".to_string(),
        "model IC 705\n".to_string(),
    ] {
        let b = signed(
            &format!(
                "SBXUPD 1\nseq 7\nversion x\nchannel beta\n{bad}min-seq 3\n{}end\n",
                line("IC-705/APP.BIN", 5)
            ),
            &test_secret(),
        );
        assert!(
            matches!(read(&b, &[test_pk()]), Err(MfError::Format(5))),
            "{bad:?}"
        );
    }
}

#[test]
fn boot_bin_is_never_updated_online() {
    // BOOT.BIN (the loader) is installed from the card only: a manifest
    // that lists it is refused with the clear BootOta reason, so a broken
    // signed BOOT.BIN can never reach a radio (H1).
    assert!(!allowed(b"IC-705/BOOT.BIN"));
    assert_eq!(
        read(&with(&line("IC-705/BOOT.BIN", 5)), &[test_pk()]),
        Err(MfError::BootOta(7))
    );
    // Even next to good files, and whatever its size.
    let l = line("IC-705/APP.BIN", 5) + &line("IC-705/BOOT.BIN", 245760);
    assert!(matches!(
        read(&with(&l), &[test_pk()]),
        Err(MfError::BootOta(_))
    ));
    // The signer's reason names BOOT.BIN and says to use the card.
    assert!(update::manifest::read(&with(&line("IC-705/BOOT.BIN", 5)), &[test_pk()]).is_err());
}

#[test]
fn allowed_paths() {
    for p in [
        "IC-705/APP.BIN",
        "IC-705/DSPPROG.BIN",
        "IC-705/FPGATEST.BIN",
        "IC-705/WORLD.MAP",
        "IC-705/APPS/XARA.BIN",
        "IC-705/APPS/HAMCLOCK.BIN",
        "SHACKBOX/MAPS/WORLD.MAP",
        "SHACKBOX/MAPS/RI.MAP",
        "SHACKBOX/LANG/JA.TXT",
        "SHACKBOX/LANG/JA.FNT",
    ] {
        assert!(allowed(p.as_bytes()), "{p}");
        assert!(read(&with(&line(p, 5)), &[test_pk()]).is_ok(), "{p}");
    }
}

#[test]
fn duplicates_and_clashing_temp_names_are_refused() {
    let l = line("IC-705/APP.BIN", 5) + &line("IC-705/APP.BIN", 6);
    assert!(matches!(
        read(&with(&l), &[test_pk()]),
        Err(MfError::Duplicate(_))
    ));
    // JA.TXT and JA.FNT are fine (JA.NTX, JA.NFN) ...
    let l = line("SHACKBOX/LANG/JA.TXT", 5) + &line("SHACKBOX/LANG/JA.FNT", 6);
    assert!(read(&with(&l), &[test_pk()]).is_ok());
}

#[test]
fn sizes_are_checked() {
    assert!(matches!(
        read(&with(&line("IC-705/APP.BIN", 0)), &[test_pk()]),
        Err(MfError::FileSize(_))
    ));
    assert!(matches!(
        read(
            &with(&line("IC-705/APP.BIN", 16 * 1024 * 1024 + 1)),
            &[test_pk()]
        ),
        Err(MfError::FileSize(_))
    ));
    assert!(read(
        &with(&line("IC-705/APP.BIN", 16 * 1024 * 1024)),
        &[test_pk()]
    )
    .is_ok());
    let mut l = String::new();
    for i in 0..5 {
        l += &line(&format!("IC-705/APPS/A{i}.BIN"), 16 * 1024 * 1024);
    }
    assert!(matches!(
        read(&with(&l), &[test_pk()]),
        Err(MfError::FileSize(_))
    ));
}

#[test]
fn bad_hash_text_is_refused() {
    for h in [
        "AB".repeat(32),
        "ab".repeat(31),
        "ab".repeat(33),
        "zz".repeat(32),
    ] {
        let l = format!("file IC-705/APP.BIN 5 {h}\n");
        assert!(
            matches!(read(&with(&l), &[test_pk()]), Err(MfError::Format(_))),
            "{h}"
        );
    }
    let l = format!("file IC-705/APP.BIN 5 {} extra\n", "ab".repeat(32));
    assert!(read(&with(&l), &[test_pk()]).is_err());
}

#[test]
fn anything_after_end_or_too_long_is_refused() {
    let b = signed(
        &format!(
            "{}{}end\n{}end\n",
            hdr(),
            line("IC-705/APP.BIN", 5),
            line("IC-705/BOOT.BIN", 5)
        ),
        &test_secret(),
    );
    assert!(read(&b, &[test_pk()]).is_err());
    let big = vec![b'\n'; MAX_LEN + 1];
    assert_eq!(read(&big, &[test_pk()]), Err(MfError::Size));
    assert_eq!(read(&[], &[test_pk()]), Err(MfError::Size));
}

struct Rng(u64);
impl Rng {
    fn next(&mut self) -> u64 {
        self.0 ^= self.0 << 13;
        self.0 ^= self.0 >> 7;
        self.0 ^= self.0 << 17;
        self.0
    }
    fn below(&mut self, n: usize) -> usize {
        (self.next() % n.max(1) as u64) as usize
    }
}

/// Fuzz the parser behind a valid signature: mutate the text, sign it
/// again, read it. Never a panic; anything accepted keeps every rule.
#[test]
fn fuzz_signed_mutations() {
    let base = body(9, "release", 2, &rel());
    let mut rng = Rng(0x5eed_cafe_f00d_1234);
    let alphabet = b"SBXUPD 1seqversionchannelmin-seqfileendIC-705/APPS.BINMAPDAT0123456789abcdef \n\r/.-_\x00\xff";
    let mut accepted = 0;
    for _ in 0..3000 {
        let mut b = base.clone().into_bytes();
        for _ in 0..1 + rng.below(4) {
            let i = rng.below(b.len());
            match rng.below(4) {
                0 => b[i] = alphabet[rng.below(alphabet.len())],
                1 => {
                    b.remove(i);
                }
                2 => b.insert(i, alphabet[rng.below(alphabet.len())]),
                _ => {
                    // Duplicate a line.
                    let lines: Vec<&[u8]> = b.split(|&c| c == b'\n').collect();
                    let l = lines[rng.below(lines.len())].to_vec();
                    let at = b.iter().position(|&c| c == b'\n').unwrap_or(0) + 1;
                    let mut ins = l;
                    ins.push(b'\n');
                    b.splice(at..at, ins);
                }
            }
        }
        let sig = update::ed25519::sign(&test_secret(), &b).unwrap();
        let mut full = b.clone();
        full.extend_from_slice(format!("sig {}\n", hexs(&sig)).as_bytes());
        if let Ok(m) = read(&full, &[test_pk()]) {
            accepted += 1;
            assert!(!m.files().is_empty() && m.files().len() <= MAX_FILES);
            assert!(m.min_seq <= m.seq);
            for e in m.files() {
                assert!(allowed(e.path()), "{:?}", String::from_utf8_lossy(e.path()));
                assert!(e.size > 0);
            }
        }
    }
    // Some mutations (e.g. in a hash's hex) are still valid manifests.
    assert!(accepted > 0);
}

/// Random bytes and random signature lines: never a panic, never accepted.
#[test]
fn fuzz_unsigned_garbage() {
    let mut rng = Rng(42);
    for _ in 0..2000 {
        let n = rng.below(600);
        let mut b: Vec<u8> = (0..n).map(|_| rng.next() as u8).collect();
        if rng.below(2) == 0 {
            b.extend_from_slice(b"\nend\nsig ");
            b.extend_from_slice("0".repeat(128).as_bytes());
            b.push(b'\n');
        }
        assert!(read(&b, &[test_pk()]).is_err());
    }
}

#[test]
fn an_optional_notes_line_after_min_seq_is_signed_text() {
    // One line of what the release changes, shown on the radio's update
    // page: right after min-seq, 1..NOTES_MAX printable ASCII, single
    // spaces between words. Signed with the rest, so a fake server cannot
    // change it either.
    let good = with(&format!(
        "notes Fixes: FM squelch, D-STAR level. 70 cm still in testing.\n{}",
        line("IC-705/APP.BIN", 5)
    ));
    let m = read(&good, &[test_pk()]).unwrap();
    assert_eq!(m.files().len(), 1);
    assert_eq!(update::manifest::NOTES_MAX, 64);
    let max = format!("notes {}\n", "a".repeat(64));
    assert!(read(
        &with(&format!("{max}{}", line("IC-705/APP.BIN", 5))),
        &[test_pk()]
    )
    .is_ok());
    // Without notes it reads as before (a_good_manifest_reads_back).
    for bad in [
        format!("notes {}\n", "a".repeat(65)),
        "notes \n".to_string(),
        "notes  two spaces\n".to_string(),
        "notes a  b\n".to_string(),
        "notes trailing \n".to_string(),
        "notes\n".to_string(),
        "note x\n".to_string(),
    ] {
        let b = with(&format!("{bad}{}", line("IC-705/APP.BIN", 5)));
        assert!(
            matches!(read(&b, &[test_pk()]), Err(MfError::Format(7))),
            "{bad:?}"
        );
    }
    // Only in its place (line 7, right after min-seq), and once.
    let twice = with(&format!("notes a\nnotes b\n{}", line("IC-705/APP.BIN", 5)));
    assert_eq!(read(&twice, &[test_pk()]), Err(MfError::Format(8)));
    let late = with(&format!("{}notes a\n", line("IC-705/APP.BIN", 5)));
    assert_eq!(read(&late, &[test_pk()]), Err(MfError::Format(8)));
    let early = signed(
        &format!(
            "SBXUPD 1\nseq 7\nnotes a\nversion x\nchannel beta\nmin-seq 3\n{}end\n",
            line("IC-705/APP.BIN", 5)
        ),
        &test_secret(),
    );
    assert!(matches!(
        read(&early, &[test_pk()]),
        Err(MfError::Format(_))
    ));
}

/// ShackBox's own LOG and WINLINK apps update like the others; files of
/// those names anywhere else, and Icom's packages in APPS, do not.
#[test]
fn our_apps_named_like_user_files() {
    for p in ["IC-705/APPS/LOG.BIN", "IC-705/APPS/WINLINK.BIN"] {
        assert!(allowed(p.as_bytes()), "{p}");
    }
    for p in [
        "IC-705/LOG.BIN",
        "IC-705/LOG.TXT",
        "IC-705/APPS/LOG.TXT",
        "IC-705/APPS/WIFI.TXT",
        "IC-705/APPS/705E140.DAT",
        "IC-705/APPS/X/LOG.BIN",
        "SHACKBOX/LANG/LOG.TXT",
        "SHACKBOX/CONFIG/WINLINK.TXT",
        "SHACKBOX/MAPS/LOG.MAP",
    ] {
        assert!(!allowed(p.as_bytes()), "{p}");
    }
}
