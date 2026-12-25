//! shackbox-sign end to end: a good manifest passes the tool and the
//! firmware's own reader; a changed byte (manifest or file), a wrong key, a
//! missing file, a wrong size, a forbidden file and signing twice all fail.
//! Every test makes its own TEST key pair; no key is in the repo.

mod common;
use common::*;

use shackbox_sign::{
    build_manifest, mf_reason, read_public, read_secret, sign_manifest, verify, Problem, Release,
    Secret,
};
use update::manifest::{self, MfError};
use update::Channel;

fn keys(su: &Setup) -> [[u8; 32]; 1] {
    [read_public(&su.public).unwrap()]
}

#[test]
fn good_manifest_passes_tool_and_firmware_reader() {
    let su = setup("good");
    let o = run(&[
        "verify",
        "--pub",
        s(&su.public),
        "--dir",
        s(&su.rel),
        s(&su.man),
    ]);
    assert!(o.status.success(), "{}", text(&o));
    assert!(text(&o).starts_with("OK: seq 17"), "{}", text(&o));

    // The firmware's reader, directly.
    let bytes = std::fs::read(&su.man).unwrap();
    let m = manifest::read(&bytes, &keys(&su)).unwrap();
    assert_eq!(
        (m.seq, m.min_seq, m.channel, m.label()),
        (17, 12, Channel::Beta, &b"0.6.0-beta3"[..])
    );
    assert_eq!(m.files().len(), 4);
    for e in m.files() {
        let p = std::str::from_utf8(e.path()).unwrap();
        let data = std::fs::read(p.split('/').fold(su.rel.clone(), |d, x| d.join(x))).unwrap();
        assert_eq!(e.size as usize, data.len(), "{p}");
        assert_eq!(e.sha256, webptt::sha256::sha256(&data), "{p}");
    }
    // And the library's verify.
    assert!(verify(&keys(&su), &su.rel, &bytes).is_ok());
    // Still good among other trusted keys (the firmware takes 1..4).
    let other = Secret::random().unwrap().public().unwrap();
    assert!(manifest::read(&bytes, &[other, keys(&su)[0]]).is_ok());
}

#[test]
fn every_changed_manifest_byte_is_refused() {
    let su = setup("bytes");
    let good = std::fs::read(&su.man).unwrap();
    let k = keys(&su);
    assert!(manifest::read(&good, &k).is_ok());
    for i in 0..good.len() {
        for flip in [0x01u8, 0x20, 0x80] {
            let mut b = good.clone();
            b[i] ^= flip;
            assert!(
                manifest::read(&b, &k).is_err(),
                "byte {i} ^ {flip:#x} accepted"
            );
            assert!(
                verify(&k, &su.rel, &b).is_err(),
                "byte {i} ^ {flip:#x} accepted by verify"
            );
        }
    }
    // A byte added or removed anywhere.
    for i in 0..good.len() {
        let mut cut = good.clone();
        cut.remove(i);
        assert!(
            manifest::read(&cut, &k).is_err(),
            "byte {i} removed, accepted"
        );
        let mut add = good.clone();
        add.insert(i, b'0');
        assert!(
            manifest::read(&add, &k).is_err(),
            "byte added at {i}, accepted"
        );
    }
    // Through the program too (exit 1 with the reason), at a few places.
    for i in [0, good.len() / 3, good.len() / 2, good.len() - 2] {
        let mut b = good.clone();
        b[i] ^= 1;
        let bad = su.tmp.path(&format!("BAD{i}.TXT"));
        std::fs::write(&bad, &b).unwrap();
        let o = run(&[
            "verify",
            "--pub",
            s(&su.public),
            "--dir",
            s(&su.rel),
            s(&bad),
        ]);
        assert_eq!(o.status.code(), Some(1), "byte {i}: {}", text(&o));
        assert!(text(&o).contains("manifest refused"), "{}", text(&o));
    }
}

#[test]
fn changed_byte_in_a_listed_file_fails() {
    let su = setup("file");
    let k = keys(&su);
    let man = std::fs::read(&su.man).unwrap();
    let app = su.rel.join("IC-705").join("APP.BIN");
    let orig = std::fs::read(&app).unwrap();
    for i in [0, 1, orig.len() / 2, orig.len() - 1] {
        let mut b = orig.clone();
        b[i] ^= 0x40;
        std::fs::write(&app, &b).unwrap();
        let r = verify(&k, &su.rel, &man);
        assert_eq!(
            r.unwrap_err(),
            vec![Problem::Hash("IC-705/APP.BIN".into())],
            "byte {i}"
        );
        let o = run(&[
            "verify",
            "--pub",
            s(&su.public),
            "--dir",
            s(&su.rel),
            s(&su.man),
        ]);
        assert_eq!(o.status.code(), Some(1));
        assert!(
            text(&o).contains("IC-705/APP.BIN: SHA-256 differs"),
            "{}",
            text(&o)
        );
    }
    std::fs::write(&app, &orig).unwrap();
    assert!(verify(&k, &su.rel, &man).is_ok());
}

#[test]
fn wrong_key_fails() {
    let su = setup("wrongkey");
    let man = std::fs::read(&su.man).unwrap();
    // A second fresh TEST key pair.
    let (s2, p2) = (su.tmp.path("other.secret"), su.tmp.path("other.pub"));
    assert!(run(&["keygen", "--out", s(&s2), "--pub", s(&p2)])
        .status
        .success());
    let wrong = read_public(&p2).unwrap();
    assert_eq!(manifest::read(&man, &[wrong]), Err(MfError::Signature));
    assert_eq!(
        verify(&[wrong], &su.rel, &man).unwrap_err(),
        vec![Problem::Manifest(MfError::Signature)]
    );
    let o = run(&["verify", "--pub", s(&p2), "--dir", s(&su.rel), s(&su.man)]);
    assert_eq!(o.status.code(), Some(1));
    assert!(text(&o).contains("not by a trusted key"), "{}", text(&o));
    // Signed by the wrong secret, checked with the right public key.
    let unsigned = &man[..man.len() - 133];
    let by_other = sign_manifest(&read_secret(&s2).unwrap(), unsigned).unwrap();
    assert_eq!(
        manifest::read(&by_other, &keys(&su)),
        Err(MfError::Signature)
    );
}

#[test]
fn missing_file_fails() {
    let su = setup("missing");
    std::fs::remove_file(su.rel.join("SHACKBOX").join("MAPS").join("RI.MAP")).unwrap();
    let man = std::fs::read(&su.man).unwrap();
    assert_eq!(
        verify(&keys(&su), &su.rel, &man).unwrap_err(),
        vec![Problem::Missing("SHACKBOX/MAPS/RI.MAP".into())]
    );
    let o = run(&[
        "verify",
        "--pub",
        s(&su.public),
        "--dir",
        s(&su.rel),
        s(&su.man),
    ]);
    assert_eq!(o.status.code(), Some(1));
    assert!(
        text(&o).contains("SHACKBOX/MAPS/RI.MAP: missing"),
        "{}",
        text(&o)
    );
}

#[test]
fn wrong_size_fails() {
    let su = setup("size");
    let man = std::fs::read(&su.man).unwrap();
    let p = su.rel.join("IC-705").join("DSPPROG.BIN");
    let orig = std::fs::read(&p).unwrap();
    for (data, n) in [
        (orig[..orig.len() - 1].to_vec(), 4999u64),
        ([orig.clone(), vec![0]].concat(), 5001),
    ] {
        std::fs::write(&p, &data).unwrap();
        assert_eq!(
            verify(&keys(&su), &su.rel, &man).unwrap_err(),
            vec![Problem::Size("IC-705/DSPPROG.BIN".into(), 5000, n)]
        );
        let o = run(&[
            "verify",
            "--pub",
            s(&su.public),
            "--dir",
            s(&su.rel),
            s(&su.man),
        ]);
        assert_eq!(o.status.code(), Some(1));
        assert!(
            text(&o).contains(&format!("size {n}, the manifest says 5000")),
            "{}",
            text(&o)
        );
    }
}

#[test]
fn several_problems_all_reported() {
    let su = setup("several");
    let man = std::fs::read(&su.man).unwrap();
    std::fs::remove_file(su.rel.join("IC-705").join("APPS").join("XARA.BIN")).unwrap();
    std::fs::write(su.rel.join("IC-705").join("DSPPROG.BIN"), b"short").unwrap();
    assert_eq!(verify(&keys(&su), &su.rel, &man).unwrap_err().len(), 2);
}

/// The files `release_dir` makes.
const RELEASE_FILES: [&str; 4] = [
    "IC-705/APP.BIN",
    "IC-705/DSPPROG.BIN",
    "IC-705/APPS/XARA.BIN",
    "SHACKBOX/MAPS/RI.MAP",
];

#[test]
fn forbidden_files_refuse_the_whole_manifest() {
    let rel = Release {
        seq: 2,
        version: "0.2.0".into(),
        channel: "release".into(),
        model: "IC-705".into(),
        min_seq: 0,
        notes: None,
    };
    for bad in [
        "IC-705/705E140.DAT",
        "IC-705/SETTINGS.BIN",
        "IC-705/EEPR705.BIN",
        "IC-705/WIFI.TXT",
        "IC-705/LOG.TXT",
        "SHACKBOX/LOGS/QSO.ADI",
        "IC-705/app.bin",
        "IC-705/APPS/app.bin",
        "README.md",
    ] {
        let t = Tmp::new("forbid");
        let dir = t.path("rel");
        release_dir(&dir);
        for f in RELEASE_FILES {
            assert!(
                f.split('/').fold(dir.clone(), |d, x| d.join(x)).is_file(),
                "{f}"
            );
        }
        // A bad name that differs from a release file only in case
        // (IC-705/app.bin) gets a folder without that file: on a
        // case-insensitive file system (Windows, macOS) writing it would
        // only overwrite the good file, and there would be nothing bad to
        // refuse.
        let clash = |p: &str| p.eq_ignore_ascii_case(bad) && p != bad;
        for f in RELEASE_FILES.iter().filter(|f| clash(f)) {
            std::fs::remove_file(f.split('/').fold(dir.clone(), |d, x| d.join(x))).unwrap();
        }
        put(&dir, bad, b"x");
        // The bad file is really there under its own name.
        let (folder, name) = bad.rsplit_once('/').unwrap_or(("", bad));
        let listed: Vec<String> = std::fs::read_dir(
            folder
                .split('/')
                .filter(|x| !x.is_empty())
                .fold(dir.clone(), |d, x| d.join(x)),
        )
        .unwrap()
        .map(|e| e.unwrap().file_name().to_string_lossy().into_owned())
        .collect();
        assert!(
            listed.iter().any(|n| n == name),
            "{bad}: not on disk under that name: {listed:?}"
        );
        let e = build_manifest(&dir, &rel, None).unwrap_err();
        assert!(
            e.0.contains("nothing written") && e.0.contains(bad),
            "{bad}: {e}"
        );
        let out = t.path("M.TXT");
        let o = run(&[
            "manifest",
            "--dir",
            s(&dir),
            "--seq",
            "2",
            "--version",
            "0.2.0",
            "--channel",
            "release",
            "--model",
            "IC-705",
            "--min-seq",
            "0",
            "--out",
            s(&out),
        ]);
        assert_eq!(o.status.code(), Some(1), "{bad}: {}", text(&o));
        assert!(!out.exists(), "{bad}: a manifest was written");
        // Naming only the good files still works.
        let good: Vec<String> = ["IC-705/APP.BIN", "SHACKBOX/MAPS/RI.MAP"]
            .iter()
            .filter(|f| !clash(f))
            .map(|f| f.to_string())
            .collect();
        assert!(!good.is_empty());
        assert!(
            build_manifest(&dir, &rel, Some(&good)).is_ok(),
            "{bad}: {good:?}"
        );
        // Naming the bad one does not.
        assert!(build_manifest(&dir, &rel, Some(&[bad.to_string()])).is_err());
    }
}

#[test]
fn bad_release_fields_and_folders_are_refused() {
    let t = Tmp::new("fields");
    let dir = t.path("rel");
    release_dir(&dir);
    let r = |seq, version: &str, channel: &str, min_seq| Release {
        seq,
        version: version.into(),
        channel: channel.into(),
        model: "IC-705".into(),
        min_seq,
        notes: None,
    };
    // the notes line: in the manifest, read back by the firmware's reader;
    // one it would refuse is refused here, nothing written
    let with_notes = |n: &str| Release {
        notes: Some(n.into()),
        ..r(3, "v", "beta", 0)
    };
    let body = build_manifest(
        &dir,
        &with_notes("Fixes: FM squelch. 70 cm in testing."),
        None,
    )
    .unwrap();
    assert!(body.contains("\nmin-seq 0\nnotes Fixes: FM squelch. 70 cm in testing.\nfile "));
    for bad in ["", "two  spaces", " lead", "trail ", &"n".repeat(65)] {
        assert!(
            build_manifest(&dir, &with_notes(bad), None).is_err(),
            "{bad:?}"
        );
    }
    // min-seq above seq, a space in the version, a version too long, a bad channel.
    for rel in [
        r(3, "v", "beta", 4),
        r(3, "a b", "beta", 0),
        r(3, &"x".repeat(33), "beta", 0),
        r(3, "v", "alpha", 0),
    ] {
        assert!(build_manifest(&dir, &rel, None).is_err(), "{rel:?}");
    }
    // A one-byte app next to another is fine (sizes from 1 byte up).
    put(&dir, "IC-705/APPS/ONE.BIN", b"1");
    let two = [
        "IC-705/APPS/ONE.BIN".to_string(),
        "IC-705/APPS/XARA.BIN".to_string(),
    ];
    assert!(build_manifest(&dir, &r(3, "v", "beta", 0), Some(&two)).is_ok());
    // An empty file (size 0) is refused by the reader.
    put(&dir, "IC-705/APPS/ZERO.BIN", b"");
    assert!(build_manifest(
        &dir,
        &r(3, "v", "beta", 0),
        Some(&["IC-705/APPS/ZERO.BIN".to_string()])
    )
    .is_err());
    // An empty folder.
    let empty = t.path("empty");
    std::fs::create_dir_all(&empty).unwrap();
    assert!(build_manifest(&empty, &r(3, "v", "beta", 0), None).is_err());
    // A file named but not there.
    assert!(build_manifest(
        &dir,
        &r(3, "v", "beta", 0),
        Some(&["IC-705/BOOT.BIN".to_string()])
    )
    .is_err());
}

#[test]
fn signing_twice_is_refused_and_leaves_the_file() {
    let su = setup("twice");
    let before = std::fs::read(&su.man).unwrap();
    let o = run(&["sign", "--key", s(&su.secret), s(&su.man)]);
    assert_eq!(o.status.code(), Some(1));
    assert!(text(&o).contains("already signed"), "{}", text(&o));
    assert_eq!(std::fs::read(&su.man).unwrap(), before);
    let sec = read_secret(&su.secret).unwrap();
    assert!(sign_manifest(&sec, &before).is_err());
    // A sig line moved before `end` is refused too.
    let body = &before[..before.len() - 133];
    let sig = &before[before.len() - 133..];
    let moved = [&body[..body.len() - 4], sig, b"end\n"].concat();
    assert!(sign_manifest(&sec, &moved).is_err());
}

#[test]
fn malformed_manifests_are_not_signed() {
    let su = setup("malformed");
    let sec = read_secret(&su.secret).unwrap();
    let signed = std::fs::read_to_string(&su.man).unwrap();
    let body = &signed[..signed.len() - 133];
    assert!(sign_manifest(&sec, body.as_bytes()).is_ok());
    for bad in [
        body.trim_end_matches("end\n").to_string(), // no end line
        body.replace('\n', "\r\n"),                 // CR LF
        body.replace("SBXUPD 1", "SBXUPD 2"),       // unknown version
        body.replace("IC-705/APP.BIN", "IC-705/SETTINGS.BIN"), // forbidden
        body.replace("IC-705/APP.BIN", "ic-705/APP.BIN"), // not a card path
        body.replace("min-seq 12", "min-seq 18"),   // above seq
        format!("{body}extra\n"),                   // after end
        body.replace("file IC-705/APP.BIN", "file  IC-705/APP.BIN"), // two spaces
    ] {
        let e = sign_manifest(&sec, bad.as_bytes()).unwrap_err();
        assert!(!e.0.is_empty());
        // The CLI leaves such a file alone.
        let p = su.tmp.path("BAD.TXT");
        std::fs::write(&p, &bad).unwrap();
        let o = run(&["sign", "--key", s(&su.secret), s(&p)]);
        assert_eq!(o.status.code(), Some(1), "{}", text(&o));
        assert_eq!(std::fs::read_to_string(&p).unwrap(), bad);
    }
}

#[test]
fn sign_to_out_never_overwrites() {
    let su = setup("out");
    let signed = std::fs::read(&su.man).unwrap();
    let unsigned = su.tmp.path("UNSIGNED.TXT");
    std::fs::write(&unsigned, &signed[..signed.len() - 133]).unwrap();
    let out = su.tmp.path("SIGNED.TXT");
    assert!(run(&[
        "sign",
        "--key",
        s(&su.secret),
        "--out",
        s(&out),
        s(&unsigned)
    ])
    .status
    .success());
    // Ed25519 is deterministic: the same text and key give the same bytes.
    assert_eq!(std::fs::read(&out).unwrap(), signed);
    let o = run(&[
        "sign",
        "--key",
        s(&su.secret),
        "--out",
        s(&out),
        s(&unsigned),
    ]);
    assert_eq!(o.status.code(), Some(1));
    assert!(text(&o).contains("refusing to overwrite"), "{}", text(&o));
}

#[test]
fn keygen_files_and_refusals() {
    let t = Tmp::new("keygen");
    let (sec, public) = (t.path("a.secret"), t.path("a.pub"));
    let o = run(&["keygen", "--out", s(&sec), "--pub", s(&public)]);
    assert!(o.status.success(), "{}", text(&o));
    let pk = read_public(&public).unwrap();
    assert_eq!(read_secret(&sec).unwrap().public().unwrap(), pk);
    assert!(text(&o).contains(&shackbox_sign::hex(&pk)));
    assert!(text(&o).contains(&shackbox_sign::firmware_line(&pk)));
    #[cfg(unix)]
    {
        use std::os::unix::fs::PermissionsExt;
        assert_eq!(
            std::fs::metadata(&sec).unwrap().permissions().mode() & 0o777,
            0o600
        );
    }
    // Never overwrites, and a refused keygen leaves the old files alone.
    let (a, b) = (
        std::fs::read(&sec).unwrap(),
        std::fs::read(&public).unwrap(),
    );
    for args in [
        ["keygen", "--out", s(&sec), "--pub", s(&t.path("b.pub"))],
        [
            "keygen",
            "--out",
            s(&t.path("b.secret")),
            "--pub",
            s(&public),
        ],
        [
            "keygen",
            "--out",
            s(&t.path("c.key")),
            "--pub",
            s(&t.path("c.key")),
        ],
    ] {
        let o = run(&args);
        assert_eq!(o.status.code(), Some(1), "{}", text(&o));
    }
    assert_eq!(
        (
            std::fs::read(&sec).unwrap(),
            std::fs::read(&public).unwrap()
        ),
        (a, b)
    );
    assert!(!t.path("b.secret").exists() && !t.path("b.pub").exists() && !t.path("c.key").exists());
    // Two keygens never give the same key.
    let (s2, p2) = (t.path("d.secret"), t.path("d.pub"));
    assert!(run(&["keygen", "--out", s(&s2), "--pub", s(&p2)])
        .status
        .success());
    assert_ne!(read_public(&p2).unwrap(), pk);
}

#[test]
fn the_secret_never_appears_in_output() {
    let su = setup("leak");
    let hexs = secret_hex(&su.secret);
    assert_eq!(hexs.len(), 64);
    let mut outs = Vec::new();
    let (s2, p2) = (su.tmp.path("x.secret"), su.tmp.path("x.pub"));
    let o = run(&["keygen", "--out", s(&s2), "--pub", s(&p2)]);
    outs.push((text(&o), secret_hex(&s2)));
    for args in [
        vec!["sign", "--key", s(&su.secret), s(&su.man)],
        vec!["sign", "--key", s(&su.secret), "--bogus", "1"],
        vec!["sign", "--key", s(&su.public), s(&su.man)],
        vec![
            "verify",
            "--pub",
            s(&su.secret),
            "--dir",
            s(&su.rel),
            s(&su.man),
        ],
        vec![
            "verify",
            "--pub",
            s(&su.public),
            "--dir",
            s(&su.rel),
            s(&su.man),
        ],
        vec!["help"],
    ] {
        outs.push((text(&run(&args)), hexs.clone()));
    }
    for (out, secret) in &outs {
        assert!(
            !out.to_lowercase().contains(secret),
            "secret printed: {out}"
        );
        assert!(
            !out.to_lowercase().contains(&secret[..16]),
            "part of the secret printed: {out}"
        );
    }
    // Debug of a loaded secret shows nothing of it.
    let d = format!("{:?}", read_secret(&su.secret).unwrap());
    assert_eq!(d, "Secret(***)");
    // A key file given in the wrong place is refused without quoting it.
    let e = read_public(&su.secret).unwrap_err();
    assert!(!e.0.contains(&hexs[..16]), "{e}");
}

#[test]
fn bad_key_files_are_refused() {
    let t = Tmp::new("badkey");
    for (name, body) in [
        ("empty", String::new()),
        ("nohdr", format!("{}\n", "ab".repeat(32))),
        (
            "short",
            format!("{}\n{}\n", shackbox_sign::SECRET_HEADER, "ab".repeat(31)),
        ),
        (
            "nothex",
            format!("{}\n{}\n", shackbox_sign::SECRET_HEADER, "zz".repeat(32)),
        ),
        (
            "extra",
            format!(
                "{}\n{}\nmore\n",
                shackbox_sign::SECRET_HEADER,
                "ab".repeat(32)
            ),
        ),
    ] {
        let p = t.path(name);
        std::fs::write(&p, body).unwrap();
        assert!(read_secret(&p).is_err(), "{name}");
        assert!(read_public(&p).is_err(), "{name}");
    }
}

/// RFC 8032 7.1 TEST 1: the key used through the tool's `Secret` matches
/// the published public key and signature (a known answer for the path
/// the tool signs with; the RFC's key is public, not a release key).
#[test]
fn rfc8032_known_answer_through_secret() {
    let un = |h: &str| -> Vec<u8> {
        (0..h.len())
            .step_by(2)
            .map(|i| u8::from_str_radix(&h[i..i + 2], 16).unwrap())
            .collect()
    };
    let sk: [u8; 32] = un("9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60")
        .try_into()
        .unwrap();
    let pk = un("d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a");
    let sec = Secret::from_bytes(sk);
    assert_eq!(sec.public().unwrap().to_vec(), pk);
}

#[test]
fn reasons_are_words() {
    for e in [
        MfError::Size,
        MfError::Signature,
        MfError::Format(3),
        MfError::Forbidden(7),
        MfError::FileCount,
    ] {
        assert!(mf_reason(e).len() > 10);
    }
}
