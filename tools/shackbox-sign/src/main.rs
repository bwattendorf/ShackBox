//! `shackbox-sign`: make, sign and check ShackBox update manifests.
//! Run `shackbox-sign help`. For an offline PC only (docs/RELEASE_KEY.md).

use std::path::PathBuf;
use std::process::ExitCode;

use shackbox_sign::{
    build_manifest, firmware_line, hex, keygen, read_public, read_secret, replace, sign_manifest,
    verify, write_new, Error, Release,
};

const HELP: &str = "\
shackbox-sign: the ShackBox release manifest tool (offline PC only)

  shackbox-sign keygen --out SECRET_FILE --pub PUBLIC_FILE
      Make a new Ed25519 release key pair from the system's random source.
      Never overwrites. The secret file is mode 0600 on Unix. Prints the
      public key and the line for the firmware's trusted-key table.

  shackbox-sign manifest --dir RELEASE_DIR --seq N --version V
                         --channel release|beta --model IC-705 --min-seq M
                         --out FILE [--notes TEXT] [CARD_PATH ...]
      Write the UNSIGNED manifest: every file under RELEASE_DIR (or only
      the card paths given, e.g. IC-705/APP.BIN), sizes and SHA-256.
      Refuses any path an update may not write (.DAT, settings, EEPROM
      backups, WIFI.TXT, logs ...). Never overwrites FILE. --notes: one
      line shown on the radio's update page (1-64 ASCII characters).

  shackbox-sign sign --key SECRET_FILE [--out FILE] MANIFEST
      Append the signature line. Without --out MANIFEST is replaced (old
      or new, never half). Refuses a signed or malformed manifest.

  shackbox-sign verify --pub PUBLIC_FILE [--pub ...] --dir RELEASE_DIR MANIFEST
      The firmware's own check of the signed manifest, then each listed
      file's size and SHA-256 in RELEASE_DIR. Exit 0 only if all pass.

Exit codes: 0 ok, 1 refused or a check failed, 2 wrong arguments.
";

enum Fail {
    Usage(String),
    Refused(String),
}

impl From<Error> for Fail {
    fn from(e: Error) -> Self {
        Fail::Refused(e.0)
    }
}

/// `--name value` options and plain arguments.
struct Args {
    opts: Vec<(String, String)>,
    plain: Vec<String>,
}

impl Args {
    fn parse(it: impl Iterator<Item = String>, known: &[&str]) -> Result<Args, Fail> {
        let mut a = Args {
            opts: Vec::new(),
            plain: Vec::new(),
        };
        let mut it = it.peekable();
        while let Some(s) = it.next() {
            if let Some(name) = s.strip_prefix("--") {
                if !known.contains(&name) {
                    return Err(Fail::Usage(format!("unknown option --{name}")));
                }
                let v = it
                    .next()
                    .ok_or_else(|| Fail::Usage(format!("--{name} needs a value")))?;
                a.opts.push((name.to_string(), v));
            } else {
                a.plain.push(s);
            }
        }
        Ok(a)
    }

    fn one(&self, name: &str) -> Result<Option<String>, Fail> {
        let mut v = self
            .opts
            .iter()
            .filter(|(n, _)| n == name)
            .map(|(_, v)| v.clone());
        let first = v.next();
        if v.next().is_some() {
            return Err(Fail::Usage(format!("--{name} given twice")));
        }
        Ok(first)
    }

    fn need(&self, name: &str) -> Result<String, Fail> {
        self.one(name)?
            .ok_or_else(|| Fail::Usage(format!("--{name} is needed")))
    }

    fn all(&self, name: &str) -> Vec<String> {
        self.opts
            .iter()
            .filter(|(n, _)| n == name)
            .map(|(_, v)| v.clone())
            .collect()
    }
}

fn number(name: &str, s: &str) -> Result<u32, Fail> {
    s.parse::<u32>()
        .map_err(|_| Fail::Usage(format!("--{name} must be a whole number 0..4294967295")))
}

fn run(cmd: &str, rest: impl Iterator<Item = String>) -> Result<(), Fail> {
    match cmd {
        "keygen" => {
            let a = Args::parse(rest, &["out", "pub"])?;
            if !a.plain.is_empty() {
                return Err(Fail::Usage("keygen takes no plain arguments".into()));
            }
            let pk = keygen(
                &PathBuf::from(a.need("out")?),
                &PathBuf::from(a.need("pub")?),
            )?;
            println!("public key: {}", hex(&pk));
            println!("firmware trusted-key line:");
            println!("{}", firmware_line(&pk));
            println!("Keep the secret file offline (docs/RELEASE_KEY.md).");
            Ok(())
        }
        "manifest" => {
            let a = Args::parse(
                rest,
                &[
                    "dir", "seq", "version", "channel", "model", "min-seq", "out", "notes",
                ],
            )?;
            let rel = Release {
                seq: number("seq", &a.need("seq")?)?,
                version: a.need("version")?,
                channel: a.need("channel")?,
                model: a.need("model")?,
                min_seq: number("min-seq", &a.need("min-seq")?)?,
                notes: a.one("notes")?,
            };
            if rel.channel != "release" && rel.channel != "beta" {
                return Err(Fail::Usage("--channel must be release or beta".into()));
            }
            let out = PathBuf::from(a.need("out")?);
            let files = if a.plain.is_empty() {
                None
            } else {
                Some(a.plain.as_slice())
            };
            let body = build_manifest(&PathBuf::from(a.need("dir")?), &rel, files)?;
            write_new(&out, body.as_bytes())?;
            println!(
                "wrote {} (unsigned, {} files)",
                out.display(),
                body.lines().filter(|l| l.starts_with("file ")).count()
            );
            Ok(())
        }
        "sign" => {
            let a = Args::parse(rest, &["key", "out"])?;
            let [m] = a.plain.as_slice() else {
                return Err(Fail::Usage("sign needs exactly one manifest file".into()));
            };
            let mpath = PathBuf::from(m);
            let text = std::fs::read(&mpath)
                .map_err(|e| Fail::Refused(format!("cannot read {}: {e}", mpath.display())))?;
            let secret = read_secret(&PathBuf::from(a.need("key")?))?;
            let signed = sign_manifest(&secret, &text)?;
            drop(secret);
            match a.one("out")? {
                Some(o) => write_new(&PathBuf::from(o), &signed)?,
                None => replace(&mpath, &signed)?,
            }
            println!("signed");
            Ok(())
        }
        "verify" => {
            let a = Args::parse(rest, &["pub", "dir"])?;
            let [m] = a.plain.as_slice() else {
                return Err(Fail::Usage("verify needs exactly one manifest file".into()));
            };
            let pubs = a.all("pub");
            if pubs.is_empty() || pubs.len() > update::manifest::MAX_KEYS {
                return Err(Fail::Usage("give 1 to 4 --pub files".into()));
            }
            let keys = pubs
                .iter()
                .map(|p| read_public(&PathBuf::from(p)))
                .collect::<Result<Vec<_>, _>>()?;
            let mpath = PathBuf::from(m);
            let text = std::fs::read(&mpath)
                .map_err(|e| Fail::Refused(format!("cannot read {}: {e}", mpath.display())))?;
            match verify(&keys, &PathBuf::from(a.need("dir")?), &text) {
                Ok(man) => {
                    println!(
                        "OK: seq {} version {} {} files, {} bytes",
                        man.seq,
                        String::from_utf8_lossy(man.label()),
                        man.files().len(),
                        man.total()
                    );
                    Ok(())
                }
                Err(problems) => {
                    let lines: Vec<String> = problems.iter().map(|p| p.to_string()).collect();
                    Err(Fail::Refused(format!("FAILED:\n  {}", lines.join("\n  "))))
                }
            }
        }
        "help" | "--help" | "-h" => {
            print!("{HELP}");
            Ok(())
        }
        other => Err(Fail::Usage(format!("unknown command {other}"))),
    }
}

fn main() -> ExitCode {
    let mut args = std::env::args().skip(1);
    let Some(cmd) = args.next() else {
        eprint!("{HELP}");
        return ExitCode::from(2);
    };
    match run(&cmd, args) {
        Ok(()) => ExitCode::SUCCESS,
        Err(Fail::Usage(m)) => {
            eprintln!("shackbox-sign: {m} (see `shackbox-sign help`)");
            ExitCode::from(2)
        }
        Err(Fail::Refused(m)) => {
            eprintln!("shackbox-sign: {m}");
            ExitCode::from(1)
        }
    }
}
