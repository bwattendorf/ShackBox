//! A fixed-size jitter buffer for 20 ms voice frames. Incoming media
//! arrives bunched and out of order over UDP; the player wants one frame
//! every 20 ms in timestamp order. This holds a few frames, releases them
//! in order once a target delay has passed, drops frames that arrive too
//! late to play and duplicates, and never allocates.
//!
//! Timestamps are the IAX millisecond call timestamps. The buffer is told
//! the current play clock (also call milliseconds) and hands back the frame
//! whose turn it is, or signals silence (a gap) when the next expected
//! frame has not arrived in time.

/// The largest media payload a slot holds: one 20 ms G.711 frame at 8 kHz
/// is 160 bytes; 320 leaves room for a longer frame.
pub const MAX_PAYLOAD: usize = 320;

/// One buffered frame.
#[derive(Clone, Copy)]
struct Slot {
    timestamp: u32,
    len: usize,
    data: [u8; MAX_PAYLOAD],
    used: bool,
}

impl Slot {
    const fn empty() -> Self {
        Slot {
            timestamp: 0,
            len: 0,
            data: [0; MAX_PAYLOAD],
            used: false,
        }
    }
}

/// Why a [`JitterBuffer::push`] did not store a frame.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum PushResult {
    /// Stored.
    Ok,
    /// Already played past this timestamp (arrived too late).
    Late,
    /// A frame with this timestamp is already held.
    Duplicate,
    /// The payload is larger than [`MAX_PAYLOAD`].
    TooBig,
    /// The buffer is full and this frame is not newer than the oldest held.
    Full,
}

/// What [`JitterBuffer::pop`] returns for the current play time.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum PopResult {
    /// A frame is ready; `len` bytes were copied into the caller's buffer,
    /// and it carried `timestamp`.
    Frame { timestamp: u32, len: usize },
    /// The next frame's play time has not arrived yet: play nothing.
    NotYet,
    /// The next expected frame never came in time: play silence (a gap),
    /// and the buffer has advanced past it.
    Gap,
    /// Nothing is buffered and the clock has caught up: idle.
    Empty,
}

/// A jitter buffer of `N` slots. The target delay (in milliseconds) is how
/// long a frame waits after its timestamp before it may play; raise it on a
/// jittery link, lower it for less delay.
pub struct JitterBuffer<const N: usize> {
    slots: [Slot; N],
    /// The timestamp of the next frame to play; `None` until the first
    /// frame plays.
    next_ts: Option<u32>,
    /// Milliseconds a frame waits past its timestamp before playing.
    target_delay: u32,
    /// Nominal spacing between frames (20 ms for 8 kHz voice), used to step
    /// `next_ts` over a gap.
    frame_ms: u32,
    /// Offset from the play clock to call timestamps, learned from the
    /// first frame: `play_clock + skew` is comparable to a timestamp.
    skew: Option<i64>,
}

impl<const N: usize> JitterBuffer<N> {
    /// A new buffer with the given target delay and frame spacing, both in
    /// milliseconds. For AllStar voice use `frame_ms = 20`.
    pub fn new(target_delay_ms: u32, frame_ms: u32) -> Self {
        JitterBuffer {
            slots: [Slot::empty(); N],
            next_ts: None,
            target_delay: target_delay_ms,
            frame_ms: frame_ms.max(1),
            skew: None,
        }
    }

    /// How many frames are held.
    pub fn len(&self) -> usize {
        self.slots.iter().filter(|s| s.used).count()
    }

    /// Whether no frames are held.
    pub fn is_empty(&self) -> bool {
        !self.slots.iter().any(|s| s.used)
    }

    /// Store a frame with its call timestamp. `now_ms` is the current play
    /// clock, used once to learn the clock-to-timestamp offset.
    pub fn push(&mut self, timestamp: u32, payload: &[u8], now_ms: u32) -> PushResult {
        if payload.len() > MAX_PAYLOAD {
            return PushResult::TooBig;
        }
        if self.skew.is_none() {
            // The first frame should become playable after target_delay:
            // timestamp ~= (now + target_delay) + skew.
            self.skew = Some(timestamp as i64 - now_ms as i64 - self.target_delay as i64);
        }
        if let Some(next) = self.next_ts {
            if ts_before(timestamp, next) {
                return PushResult::Late;
            }
        }
        // Duplicate?
        if self
            .slots
            .iter()
            .any(|s| s.used && s.timestamp == timestamp)
        {
            return PushResult::Duplicate;
        }
        // A free slot, else evict the oldest if this frame is newer.
        if let Some(slot) = self.slots.iter_mut().find(|s| !s.used) {
            store(slot, timestamp, payload);
            return PushResult::Ok;
        }
        // Full: find the oldest held frame.
        let mut oldest_idx = 0usize;
        let mut oldest_ts = u32::MAX;
        let mut first = true;
        for (i, s) in self.slots.iter().enumerate() {
            if first || ts_before(s.timestamp, oldest_ts) {
                oldest_ts = s.timestamp;
                oldest_idx = i;
                first = false;
            }
        }
        if ts_before(oldest_ts, timestamp) {
            store(&mut self.slots[oldest_idx], timestamp, payload);
            PushResult::Ok
        } else {
            PushResult::Full
        }
    }

    /// Hand back the frame to play at `now_ms`, copying its bytes into
    /// `out`. See [`PopResult`].
    pub fn pop(&mut self, now_ms: u32, out: &mut [u8]) -> PopResult {
        let Some(skew) = self.skew else {
            return PopResult::Empty;
        };
        // The timestamp that is "due" now.
        let due_ts = (now_ms as i64 + skew) as u32;

        // On the very first pop, start at the oldest held frame once it is
        // due.
        if self.next_ts.is_none() {
            let Some(oldest) = self.oldest_ts() else {
                return PopResult::Empty;
            };
            if ts_before(due_ts, oldest) {
                return PopResult::NotYet;
            }
            self.next_ts = Some(oldest);
        }

        let next = match self.next_ts {
            Some(t) => t,
            None => return PopResult::Empty,
        };

        // Not time for the next frame yet.
        if ts_before(due_ts, next) {
            return PopResult::NotYet;
        }

        // Is the next expected frame here?
        if let Some(idx) = self
            .slots
            .iter()
            .position(|s| s.used && s.timestamp == next)
        {
            let n = self.slots[idx].len.min(out.len());
            out[..n].copy_from_slice(&self.slots[idx].data[..n]);
            let ts = self.slots[idx].timestamp;
            self.slots[idx].used = false;
            self.next_ts = Some(next.wrapping_add(self.frame_ms));
            return PopResult::Frame {
                timestamp: ts,
                len: n,
            };
        }

        // The next frame is missing. If nothing is buffered, idle; else it
        // is a gap we must skip so later frames can play.
        if self.is_empty() {
            PopResult::Empty
        } else {
            self.next_ts = Some(next.wrapping_add(self.frame_ms));
            PopResult::Gap
        }
    }

    fn oldest_ts(&self) -> Option<u32> {
        let mut oldest: Option<u32> = None;
        for s in self.slots.iter().filter(|s| s.used) {
            oldest = Some(match oldest {
                Some(o) if ts_before(o, s.timestamp) => o,
                _ => s.timestamp,
            });
        }
        oldest
    }
}

fn store(slot: &mut Slot, timestamp: u32, payload: &[u8]) {
    slot.timestamp = timestamp;
    slot.len = payload.len();
    slot.data[..payload.len()].copy_from_slice(payload);
    slot.used = true;
}

/// Is timestamp `a` before `b`, treating them as 32-bit values that wrap?
/// (`a - b` as a signed 32-bit difference is negative.)
fn ts_before(a: u32, b: u32) -> bool {
    (a.wrapping_sub(b) as i32) < 0
}
