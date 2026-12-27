//! Sound in: a WAV file, or raw samples from a recorder program. All of it
//! ends up as one channel of 16-bit samples.

use std::io::{self, Read};

/// What the decoders take.
pub const RATE: u32 = 12_000;
/// Rates that turn into [`RATE`] cleanly.
pub const RATES: [u32; 5] = [8_000, 12_000, 16_000, 24_000, 48_000];

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Format {
    pub rate: u32,
    pub channels: u16,
}

impl Format {
    /// What a recorder is asked for: a USB sound device's own rate.
    pub const LIVE: Format = Format {
        rate: 48_000,
        channels: 2,
    };

    pub fn check(self) -> Result<Format, String> {
        if !RATES.contains(&self.rate) {
            return Err(format!(
                "the sound is at {} samples a second; 8000, 12000, 16000, 24000 or 48000 is needed",
                self.rate
            ));
        }
        if !(1..=2).contains(&self.channels) {
            return Err(format!(
                "the sound has {} channels; 1 or 2 is needed",
                self.channels
            ));
        }
        Ok(self)
    }
}

/// Which side of a stereo sound to listen to. Whether the IC-7110 puts its
/// two receivers on the two sides is not public.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub enum Side {
    #[default]
    Left,
    Right,
    Both,
}

impl Side {
    pub fn from_name(s: &str) -> Option<Side> {
        match s {
            "left" => Some(Side::Left),
            "right" => Some(Side::Right),
            "both" => Some(Side::Both),
            _ => None,
        }
    }
}

fn u16_at(b: &[u8], i: usize) -> Option<u16> {
    Some(u16::from_le_bytes(b.get(i..i + 2)?.try_into().ok()?))
}

fn u32_at(b: &[u8], i: usize) -> Option<u32> {
    Some(u32::from_le_bytes(b.get(i..i + 4)?.try_into().ok()?))
}

/// Read a WAV file's head. The reader is left at the first sample; the
/// number is the length of the samples in bytes.
pub fn wav_head(r: &mut impl Read) -> Result<(Format, u64), String> {
    let short = |_: io::Error| "the WAV file is cut short".to_string();
    let mut riff = [0u8; 12];
    r.read_exact(&mut riff).map_err(short)?;
    if !riff.starts_with(b"RIFF") || !riff.ends_with(b"WAVE") {
        return Err("this is not a WAV file".into());
    }
    let mut format = None;
    loop {
        let mut head = [0u8; 8];
        r.read_exact(&mut head).map_err(short)?;
        let len = u32_at(&head, 4).unwrap_or(0);
        if head.starts_with(b"data") {
            let f: Format = format.ok_or("the WAV file does not say what its samples are")?;
            return Ok((f.check()?, u64::from(len)));
        }
        // parts are padded to an even length
        let padded = u64::from(len) + u64::from(len & 1);
        let mut part = r.by_ref().take(padded);
        if head.starts_with(b"fmt ") {
            let mut b = Vec::new();
            part.read_to_end(&mut b).map_err(short)?;
            let (Some(tag), Some(channels), Some(rate), Some(bits)) =
                (u16_at(&b, 0), u16_at(&b, 2), u32_at(&b, 4), u16_at(&b, 14))
            else {
                return Err("the WAV file is cut short".into());
            };
            // FFFE is the longer form of the same thing
            if !(tag == 1 || tag == 0xFFFE) || bits != 16 {
                return Err("only 16-bit PCM WAV files can be read".into());
            }
            format = Some(Format { rate, channels });
        } else {
            io::copy(&mut part, &mut io::sink()).map_err(short)?;
        }
    }
}

/// Bytes, in any pieces, to one channel of samples.
pub struct Mono {
    channels: u16,
    side: Side,
    rest: Vec<u8>,
}

impl Mono {
    pub fn new(f: Format, side: Side) -> Self {
        Mono {
            channels: f.channels,
            side,
            rest: Vec::new(),
        }
    }

    pub fn push(&mut self, b: &[u8]) -> Vec<i16> {
        self.rest.extend_from_slice(b);
        let frame = usize::from(self.channels.max(1)) * 2;
        let whole = self.rest.len() / frame * frame;
        let out = self
            .rest
            .chunks_exact(frame)
            .map(|f| {
                let left = u16_at(f, 0).unwrap_or(0) as i16;
                let right = u16_at(f, 2).map_or(left, |v| v as i16);
                match self.side {
                    Side::Left => left,
                    Side::Right => right,
                    Side::Both => ((i32::from(left) + i32::from(right)) / 2) as i16,
                }
            })
            .collect();
        self.rest.drain(..whole);
        out
    }
}

/// The program that records from a sound device, and its arguments. It writes
/// [`Format::LIVE`] to its output. It is started directly, not by a shell, so
/// a device name is never run as a command.
pub fn recorder(os: &str, device: &str) -> (&'static str, Vec<String>) {
    let ffmpeg = |input: &[&str]| {
        let mut a = vec!["-hide_banner", "-loglevel", "error", "-nostdin"];
        a.extend_from_slice(input);
        a.extend_from_slice(&["-ac", "2", "-ar", "48000", "-f", "s16le", "-"]);
        a.into_iter().map(String::from).collect()
    };
    match os {
        "windows" => {
            let name = format!("audio={device}");
            (
                "ffmpeg",
                ffmpeg(&["-f", "dshow", "-audio_buffer_size", "50", "-i", &name]),
            )
        }
        "macos" => {
            let name = format!(":{device}");
            ("ffmpeg", ffmpeg(&["-f", "avfoundation", "-i", &name]))
        }
        _ => (
            "arecord",
            [
                "-q", "-D", device, "-t", "raw", "-f", "S16_LE", "-r", "48000", "-c", "2", "-F",
                "20000",
            ]
            .map(String::from)
            .to_vec(),
        ),
    }
}
