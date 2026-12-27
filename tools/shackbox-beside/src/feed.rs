//! From a source of sound to the page: one side reads, so that nothing waits
//! while a minute is being decoded, and the other listens.

use crate::clock::Timeline;
use crate::listen::{Heard, Listener};
use crate::pcm::{Format, Mono, Side, RATE};
use std::io::Read;
use std::sync::mpsc::{Receiver, RecvTimeoutError, SyncSender};
use std::sync::{Mutex, PoisonError};
use std::time::Duration;

/// Blocks the reader may be ahead: about 20 seconds of live sound.
pub const AHEAD: usize = 1_000;
/// Live sound that stays away this long is reported.
const SILENCE: Duration = Duration::from_secs(3);

pub struct Block {
    pub samples: Vec<i16>,
    /// The computer's time (ms since 1970) when they were read.
    pub now: i64,
}

/// Read samples until the end, `limit` bytes at most. Ends early when nobody
/// listens any more. Gives the number of bytes read.
pub fn read(
    r: impl Read,
    limit: u64,
    f: Format,
    side: Side,
    now: impl Fn() -> i64,
    to: &SyncSender<Result<Block, String>>,
) -> u64 {
    let mut r = r.take(limit);
    let mut mono = Mono::new(f, side);
    // 20 ms
    let mut buf = vec![0u8; f.rate as usize / 50 * usize::from(f.channels) * 2];
    let mut all = 0;
    loop {
        match r.read(&mut buf) {
            Ok(0) => return all,
            Ok(n) => {
                all += n as u64;
                let samples = mono.push(buf.get(..n).unwrap_or(&[]));
                let now = now();
                if to.send(Ok(Block { samples, now })).is_err() {
                    return all;
                }
            }
            Err(e) if e.kind() == std::io::ErrorKind::Interrupted => {}
            Err(e) => {
                let _ = to.send(Err(format!("the sound stopped: {e}")));
                return all;
            }
        }
    }
}

/// Listen until the source ends, and keep `shared` up to date.
pub fn hear(
    from: &Receiver<Result<Block, String>>,
    mut l: Listener,
    rate: u32,
    live: bool,
    shared: &Mutex<Heard>,
) {
    let show = |l: &Listener| {
        *shared.lock().unwrap_or_else(PoisonError::into_inner) = l.heard().clone();
    };
    let mut time = Timeline::default();
    let (mut samples, mut unseen) = (0u64, 0usize);
    show(&l);
    loop {
        match from.recv_timeout(SILENCE) {
            Ok(Ok(b)) => {
                let at = if live {
                    let (at, gap) = time.block(b.samples.len(), rate, b.now);
                    if gap {
                        l.gap();
                    }
                    at
                } else {
                    i64::try_from(samples * 1000 / u64::from(rate.max(1))).unwrap_or(i64::MAX)
                };
                samples += b.samples.len() as u64;
                unseen += b.samples.len();
                l.push(&b.samples, at);
                // ten times a second is enough for the page
                if unseen >= rate.max(RATE) as usize / 10 {
                    unseen = 0;
                    show(&l);
                }
            }
            Ok(Err(why)) => l.trouble(why),
            Err(RecvTimeoutError::Timeout) => {
                l.waiting();
                show(&l);
            }
            Err(RecvTimeoutError::Disconnected) => break,
        }
    }
    l.end();
    show(&l);
}
