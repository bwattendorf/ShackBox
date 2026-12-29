//! One EchoLink contact: calling a station, its sound and ours, its end.
//!
//! No socket, clock, microphone or screen: the caller gives the datagrams
//! and the time, and takes away what is to be sent ([`Link::take`]).
//! **Nothing here keys a radio, and there is no way in or out for another
//! voice network's sound**: EchoLink's access policy (item 4) forbids
//! joining it to one, so there is only a microphone and a loudspeaker.
//!
//! It only calls out. A station that calls us gets no answer, so no port of
//! the operator's router has to be opened for that.
//!
//! The channel is half duplex: while the other side talks, a press of the
//! PTT is refused.

use crate::wire::{self, Control, Put, Sound, FRAME, FRAMES, OUT_MAX, PORT_CONTROL, PORT_SOUND};
use gsm610::{Decoder, Encoder, Frame, FRAME_SAMPLES};

/// Samples in a sound packet: 80 ms at 8 kHz.
pub const PACKET_SAMPLES: usize = FRAMES * FRAME_SAMPLES;
/// Between two calls while no answer comes.
pub const CALL_EVERY_MS: u32 = 2_000;
/// No answer that long: given up.
pub const CALL_MS: u32 = 20_000;
/// We say we are still there.
pub const ALIVE_EVERY_MS: u32 = 10_000;
/// Nothing from the other side that long: it is gone.
pub const LOST_MS: u32 = 50_000;
/// No sound that long: the other side let go.
pub const QUIET_MS: u32 = 500;
/// The longest talk.
pub const TALK_MS: u32 = 120_000;
/// No microphone that long: the talk ends.
pub const MIC_LOST_MS: u32 = 1_000;
/// The longest text kept, with its NUL.
pub const TEXT_MAX: usize = 256;

const QUEUE: usize = 6;

/// Where a contact is.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
#[repr(u8)]
pub enum Phase {
    /// None.
    Idle = 0,
    /// Called, no answer yet.
    Calling = 1,
    /// In contact.
    Up = 2,
}

/// Why there is none (any more).
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
#[repr(u8)]
pub enum End {
    /// There was none.
    None = 0,
    /// We ended it.
    Us = 1,
    /// No answer came.
    NoAnswer = 2,
    /// It said no.
    Refused = 3,
    /// It ended it.
    Them = 4,
    /// It went quiet.
    Lost = 5,
}

/// Why a talk does not start, or ended.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
#[repr(u8)]
pub enum Talk {
    /// It is on, or ended as it should.
    Ok = 0,
    /// Not in contact.
    NotUp = 1,
    /// The other side is talking.
    Wait = 2,
    /// It was as long as one may be.
    TooLong = 3,
    /// No sound came from the microphone.
    NoMic = 4,
}

#[derive(Clone, Copy)]
struct Out {
    port: u16,
    n: u16,
    b: [u8; OUT_MAX],
}

/// One contact.
pub struct Link {
    /// Where it is.
    pub phase: Phase,
    /// Why it ended.
    pub end: End,
    /// The operator is talking.
    pub talking: bool,
    /// Why not.
    pub why: Talk,
    /// The other side's call sign, NUL-ended.
    pub who: [u8; 16],
    /// Its name, NUL-ended.
    pub name: [u8; 32],
    /// The last text from it, its lines ended by `\n`, NUL-ended.
    pub text: [u8; TEXT_MAX],
    /// Counts the texts.
    pub texts: u32,
    /// Sound packets heard.
    pub heard: u32,
    /// ... sent.
    pub sent: u32,
    /// ... in a codec that is not built here.
    pub other_codec: u32,
    call: [u8; 16],
    my_name: [u8; 32],
    since: u32,
    said_at: u32,
    heard_at: u32,
    sound_at: u32,
    hearing: bool,
    talk_at: u32,
    mic_at: u32,
    sequence: u16,
    frames: [u8; FRAMES * FRAME],
    n_frames: usize,
    enc: Encoder,
    dec: Decoder,
    out: [Out; QUEUE],
    wr: usize,
    rd: usize,
}

fn copy(dst: &mut [u8], src: &[u8]) {
    let room = dst.len().saturating_sub(1);
    dst.fill(0);
    let mut p = Put::new(dst);
    p.text(src, room);
}

impl Link {
    /// Nothing going on.
    pub const fn new() -> Self {
        Link {
            phase: Phase::Idle,
            end: End::None,
            talking: false,
            why: Talk::NotUp,
            who: [0; 16],
            name: [0; 32],
            text: [0; TEXT_MAX],
            texts: 0,
            heard: 0,
            sent: 0,
            other_codec: 0,
            call: [0; 16],
            my_name: [0; 32],
            since: 0,
            said_at: 0,
            heard_at: 0,
            sound_at: 0,
            hearing: false,
            talk_at: 0,
            mic_at: 0,
            sequence: 0,
            frames: [0; FRAMES * FRAME],
            n_frames: 0,
            enc: Encoder::new(),
            dec: Decoder::new(),
            out: [Out {
                port: 0,
                n: 0,
                b: [0; OUT_MAX],
            }; QUEUE],
            wr: 0,
            rd: 0,
        }
    }

    fn send(&mut self, port: u16, build: impl FnOnce(&mut [u8]) -> Option<usize>) -> bool {
        if self.wr.wrapping_sub(self.rd) >= QUEUE {
            return false;
        }
        let Some(o) = self.out.get_mut(self.wr % QUEUE) else {
            return false;
        };
        let Some(n) = build(&mut o.b) else {
            return false;
        };
        o.port = port;
        o.n = n as u16;
        self.wr = self.wr.wrapping_add(1);
        true
    }

    /// The next datagram to send: its port and length, copied into `b`.
    pub fn take(&mut self, b: &mut [u8]) -> Option<(u16, usize)> {
        if self.rd == self.wr {
            return None;
        }
        let o = self.out.get(self.rd % QUEUE)?;
        self.rd = self.rd.wrapping_add(1);
        let n = o.n as usize;
        b.get_mut(..n)?.copy_from_slice(o.b.get(..n)?);
        Some((o.port, n))
    }

    fn say_who(&mut self, now: u32) {
        let (call, name) = (self.call, self.my_name);
        self.send(PORT_CONTROL, |b| {
            wire::sdes(
                b,
                crate::dir::until_nul(&call),
                crate::dir::until_nul(&name),
            )
        });
        self.said_at = now;
    }

    fn over(&mut self, end: End) {
        self.phase = Phase::Idle;
        self.end = end;
        self.hearing = false;
        if self.talking {
            self.talking = false;
            self.why = Talk::NotUp;
        }
        self.n_frames = 0;
    }

    /// Call the station the caller's socket goes to, as `call` and `name`.
    pub fn start(&mut self, call: &[u8], name: &[u8], now: u32) {
        copy(&mut self.call, call);
        copy(&mut self.my_name, name);
        self.over(End::None);
        self.phase = Phase::Calling;
        self.who = [0; 16];
        self.name = [0; 32];
        self.text = [0; TEXT_MAX];
        self.heard = 0;
        self.sent = 0;
        self.other_codec = 0;
        self.rd = self.wr;
        self.since = now;
        self.say_who(now);
    }

    /// End it. The other side is told twice: a datagram may be lost.
    pub fn stop(&mut self) {
        if self.phase == Phase::Idle {
            return;
        }
        self.over(End::Us);
        self.rd = self.wr;
        self.send(PORT_CONTROL, wire::bye);
        self.send(PORT_CONTROL, wire::bye);
    }

    /// A datagram from the station's control port.
    pub fn control(&mut self, p: &[u8], now: u32) {
        if self.phase == Phase::Idle {
            return;
        }
        match wire::control(p) {
            Control::Who(item) => {
                let (who, name) = wire::call_and_name(item);
                copy(&mut self.who, who);
                copy(&mut self.name, name);
                self.heard_at = now;
                if self.phase == Phase::Calling {
                    self.phase = Phase::Up;
                    self.sequence = 0;
                    self.enc = Encoder::new();
                    self.dec = Decoder::new();
                    self.why = Talk::Ok;
                    let (call, name) = (self.call, self.my_name);
                    self.send(PORT_SOUND, |b| {
                        let mut t = [0u8; 120];
                        let mut w = Put::new(&mut t);
                        w.all(b"Station ");
                        w.all(crate::dir::until_nul(&call));
                        w.b(b'\n');
                        w.all(crate::dir::until_nul(&name));
                        w.all(b"\nShackBox on an IC-705, microphone and speaker only\n");
                        let n = w.done()?;
                        wire::info(b, t.get(..n)?)
                    });
                }
            }
            Control::Bye => {
                let end = if self.phase == Phase::Calling {
                    End::Refused
                } else {
                    End::Them
                };
                self.over(end);
            }
            Control::Other => {}
        }
    }

    /// A datagram from the station's sound port. The samples it held are in
    /// `pcm`: [`PACKET_SAMPLES`] or 0.
    pub fn sound(&mut self, p: &[u8], now: u32, pcm: &mut [i16; PACKET_SAMPLES]) -> usize {
        if self.phase != Phase::Up {
            return 0;
        }
        match wire::sound_in(p) {
            Sound::Gsm(frames) => {
                self.heard_at = now;
                self.heard = self.heard.wrapping_add(1);
                if self.talking {
                    return 0;
                }
                self.sound_at = now;
                self.hearing = true;
                for (f, out) in frames
                    .chunks_exact(FRAME)
                    .zip(pcm.chunks_exact_mut(FRAME_SAMPLES))
                {
                    if let Ok(f) = f.try_into() {
                        out.copy_from_slice(&self.dec.decode(&Frame::unpack(f)));
                    }
                }
                return PACKET_SAMPLES;
            }
            Sound::Codec(_) => {
                self.heard_at = now;
                self.other_codec = self.other_codec.wrapping_add(1);
            }
            Sound::Info(t) | Sound::Chat(t) => {
                self.heard_at = now;
                self.keep_text(t);
            }
            Sound::Other => {}
        }
        0
    }

    fn keep_text(&mut self, t: &[u8]) {
        self.text = [0; TEXT_MAX];
        let mut n = 0;
        let mut last = b'\n';
        for &c in t {
            let c = if c == b'\r' { b'\n' } else { c };
            // no blank lines, and room for the NUL
            if !(wire::printable(c) || c == b'\n' && last != b'\n') || n >= TEXT_MAX - 1 {
                continue;
            }
            if let Some(d) = self.text.get_mut(n) {
                *d = c;
            }
            n += 1;
            last = c;
        }
        self.texts = self.texts.wrapping_add(1);
    }

    /// The time passing: every 100 ms or sooner.
    pub fn tick(&mut self, now: u32) {
        match self.phase {
            Phase::Idle => {}
            Phase::Calling => {
                if now.wrapping_sub(self.since) >= CALL_MS {
                    self.over(End::NoAnswer);
                    self.send(PORT_CONTROL, wire::bye);
                } else if now.wrapping_sub(self.said_at) >= CALL_EVERY_MS {
                    self.say_who(now);
                }
            }
            Phase::Up => {
                if now.wrapping_sub(self.heard_at) >= LOST_MS {
                    self.over(End::Lost);
                    self.send(PORT_CONTROL, wire::bye);
                    return;
                }
                if now.wrapping_sub(self.said_at) >= ALIVE_EVERY_MS {
                    self.say_who(now);
                }
                if self.hearing && now.wrapping_sub(self.sound_at) >= QUIET_MS {
                    self.hearing = false;
                    self.dec = Decoder::new();
                }
                if self.talking {
                    if now.wrapping_sub(self.talk_at) >= TALK_MS {
                        self.let_go(Talk::TooLong);
                    } else if now.wrapping_sub(self.mic_at) >= MIC_LOST_MS {
                        self.let_go(Talk::NoMic);
                    }
                }
            }
        }
    }

    /// The other side is talking now.
    pub fn hearing(&self) -> bool {
        self.hearing
    }

    /// The PTT pressed: true if the talk is on.
    pub fn press(&mut self, now: u32) -> bool {
        if self.talking {
            return true;
        }
        self.why = if self.phase != Phase::Up {
            Talk::NotUp
        } else if self.hearing {
            Talk::Wait
        } else {
            Talk::Ok
        };
        if self.why != Talk::Ok {
            return false;
        }
        self.talking = true;
        self.talk_at = now;
        self.mic_at = now;
        self.n_frames = 0;
        self.enc = Encoder::new();
        true
    }

    /// The PTT let go, or the talk ended for `why`: what is left is sent,
    /// silence after it to the end of the packet.
    pub fn let_go(&mut self, why: Talk) {
        if !self.talking {
            return;
        }
        while self.n_frames != 0 {
            self.frame(&[0; FRAME_SAMPLES]);
        }
        self.talking = false;
        self.why = why;
    }

    /// 20 ms from the microphone, 8 kHz.
    pub fn voice(&mut self, pcm: &[i16; FRAME_SAMPLES], now: u32) {
        if !self.talking || self.phase != Phase::Up {
            return;
        }
        self.mic_at = now;
        self.frame(pcm);
    }

    fn frame(&mut self, pcm: &[i16; FRAME_SAMPLES]) {
        let f = Frame::pack(&self.enc.encode(pcm));
        let at = self.n_frames * FRAME;
        if let Some(d) = self.frames.get_mut(at..at + FRAME) {
            d.copy_from_slice(&f);
        }
        self.n_frames += 1;
        if self.n_frames < FRAMES {
            return;
        }
        self.n_frames = 0;
        let (frames, sequence) = (self.frames, self.sequence);
        if self.send(PORT_SOUND, |b| wire::sound(b, sequence, &frames)) {
            self.sent = self.sent.wrapping_add(1);
        }
        self.sequence = self.sequence.wrapping_add(1);
    }

    /// A line of chat to the other side.
    pub fn chat(&mut self, line: &[u8]) -> bool {
        let call = self.call;
        self.phase == Phase::Up
            && self.send(PORT_SOUND, |b| {
                wire::chat(b, crate::dir::until_nul(&call), line)
            })
    }
}

impl Default for Link {
    fn default() -> Self {
        Link::new()
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::dir::until_nul;

    fn sent(l: &mut Link) -> Vec<(u16, Vec<u8>)> {
        let mut b = [0; OUT_MAX];
        let mut v = vec![];
        while let Some((p, n)) = l.take(&mut b) {
            v.push((p, b[..n].to_vec()));
        }
        v
    }
    fn who(call: &str) -> Vec<u8> {
        let mut b = [0; 200];
        let n = wire::sdes(&mut b, call.as_bytes(), b"Pat").unwrap();
        b[..n].to_vec()
    }
    fn end() -> Vec<u8> {
        let mut b = [0; 64];
        let n = wire::bye(&mut b).unwrap();
        b[..n].to_vec()
    }
    fn up(now: u32) -> Link {
        let mut l = Link::new();
        l.start(b"Q9ABC", b"Jo", now);
        l.control(&who("Q1DEMO-R"), now);
        assert_eq!(l.phase, Phase::Up);
        sent(&mut l);
        l
    }
    fn tone(from: usize) -> [i16; FRAME_SAMPLES] {
        core::array::from_fn(|i| {
            (8000.0 * ((from + i) as f64 * 700.0 * core::f64::consts::TAU / 8000.0).sin()) as i16
        })
    }

    #[test]
    fn a_call_and_its_answer() {
        let mut l = Link::new();
        l.start(b"Q9ABC", b"Jo", 0xFFFF_FF00); // the clock wraps on the way
        let s = sent(&mut l);
        assert_eq!((s.len(), s[0].0), (1, PORT_CONTROL));
        assert!(
            matches!(wire::control(&s[0].1), Control::Who(w) if wire::call_and_name(w).0 == b"Q9ABC")
        );
        l.tick(0xFFFF_FF00u32.wrapping_add(1999));
        assert!(sent(&mut l).is_empty());
        l.tick(0xFFFF_FF00u32.wrapping_add(2000));
        assert_eq!(sent(&mut l).len(), 1);
        l.control(b"rubbish", 3000);
        assert_eq!(l.phase, Phase::Calling);
        l.control(&who("*DEMO*"), 3000);
        assert_eq!(l.phase, Phase::Up);
        assert_eq!(
            (until_nul(&l.who), until_nul(&l.name)),
            (&b"*DEMO*"[..], &b"Pat"[..])
        );
        let s = sent(&mut l);
        assert_eq!((s.len(), s[0].0), (1, PORT_SOUND));
        assert!(
            matches!(wire::sound_in(&s[0].1), Sound::Info(t) if t.starts_with(b"Station Q9ABC\rJo\r"))
        );
        l.tick(12_999);
        l.tick(13_000);
        assert_eq!(sent(&mut l).len(), 1); // still there
    }

    #[test]
    fn every_way_it_ends() {
        let mut l = Link::new();
        l.start(b"Q9ABC", b"Jo", 0);
        l.control(&end(), 10);
        assert_eq!((l.phase, l.end), (Phase::Idle, End::Refused));
        l.start(b"Q9ABC", b"Jo", 0);
        sent(&mut l);
        l.tick(CALL_MS);
        assert_eq!((l.phase, l.end), (Phase::Idle, End::NoAnswer));
        assert_eq!(wire::control(&sent(&mut l)[0].1), Control::Bye);

        let mut l = up(0);
        l.press(1);
        l.control(&end(), 10);
        assert_eq!((l.end, l.talking), (End::Them, false));
        let mut l = up(0);
        l.tick(LOST_MS - 1);
        assert_eq!(l.phase, Phase::Up);
        l.tick(LOST_MS);
        assert_eq!((l.phase, l.end), (Phase::Idle, End::Lost));
        let mut l = up(0);
        l.stop();
        assert_eq!((l.phase, l.end), (Phase::Idle, End::Us));
        let s = sent(&mut l);
        assert_eq!(s.len(), 2);
        assert!(s
            .iter()
            .all(|(p, d)| *p == PORT_CONTROL && wire::control(d) == Control::Bye));
        // over: nothing that comes late starts it again
        l.control(&who("Q1DEMO-R"), 20);
        assert_eq!(l.phase, Phase::Idle);
        l.stop();
        assert!(sent(&mut l).is_empty());
    }

    #[test]
    fn nobody_can_call_us() {
        let mut l = Link::new();
        l.control(&who("Q1DEMO"), 5);
        l.tick(10);
        assert_eq!(l.phase, Phase::Idle);
        assert!(sent(&mut l).is_empty());
    }

    #[test]
    fn a_voice_goes_through_whole() {
        let (mut a, mut b) = (up(0), up(0));
        let mut pcm = [0; PACKET_SAMPLES];
        let mut got = vec![];
        assert!(a.press(0));
        for i in 0..50 {
            a.voice(&tone(i * FRAME_SAMPLES), i as u32 * 20);
            for (port, d) in sent(&mut a) {
                assert_eq!((port, d.len()), (PORT_SOUND, 144));
                assert_eq!(b.sound(&d, i as u32 * 20, &mut pcm), PACKET_SAMPLES);
                got.extend_from_slice(&pcm);
            }
        }
        a.let_go(Talk::Ok); // 50 frames: 12 packets and a half one
        let s = sent(&mut a);
        assert_eq!((s.len(), a.sent, b.heard), (1, 13, 12));
        assert_eq!(s[0].1[3], 12); // its number
        let rms = |x: &[i16]| {
            (x.iter().map(|&v| (v as f64).powi(2)).sum::<f64>() / x.len() as f64).sqrt()
        };
        let r = rms(&got[1600..]) / (8000.0 / 2f64.sqrt());
        assert!(r > 0.7 && r < 1.3, "{r}");
        assert!(b.hearing());
    }

    #[test]
    fn one_at_a_time() {
        let mut l = up(0);
        let mut p = [0; 200];
        let mut pcm = [0; PACKET_SAMPLES];
        let n = wire::sound(&mut p, 0, &[0xD0; FRAMES * FRAME]).unwrap();
        l.sound(&p[..n], 100, &mut pcm);
        assert!(!l.press(110));
        assert_eq!(l.why, Talk::Wait);
        l.tick(100 + QUIET_MS);
        assert!(!l.hearing() && l.press(700));
        // while we talk theirs is not played
        assert_eq!(l.sound(&p[..n], 710, &mut pcm), 0);
        assert!(!l.hearing() && l.talking);
        l.let_go(Talk::Ok);
        assert!(!l.talking);
        let mut l = Link::new();
        assert!(!l.press(0));
        assert_eq!(l.why, Talk::NotUp);
    }

    #[test]
    fn a_talk_has_its_limits() {
        let mut l = up(0);
        l.press(0);
        let mut t = 0;
        while l.talking {
            t += 20;
            l.voice(&[0; FRAME_SAMPLES], t);
            if t % 1000 == 0 {
                l.control(&who("Q1DEMO-R"), t);
            }
            l.tick(t);
            sent(&mut l);
        }
        assert_eq!((t, l.why, l.phase), (TALK_MS, Talk::TooLong, Phase::Up));
        l.press(t);
        l.tick(t + MIC_LOST_MS);
        assert_eq!((l.talking, l.why), (false, Talk::NoMic));
    }

    #[test]
    fn text_both_ways() {
        let mut l = up(0);
        let mut pcm = [0; PACKET_SAMPLES];
        assert!(l.chat(b"hello"));
        assert_eq!(sent(&mut l)[0].1, b"oNDATAQ9ABC>hello\r\n\0");
        l.sound(
            b"oNDATA\rCONF demo\r\rQ1DEMO-R\r\n->Q0CALL\r\0",
            5,
            &mut pcm,
        );
        assert_eq!(until_nul(&l.text), b"CONF demo\nQ1DEMO-R\n->Q0CALL\n");
        assert_eq!(l.texts, 1);
        let mut long = b"oNDATA\r".to_vec();
        long.extend([b'x'; 900]);
        long.push(0);
        l.sound(&long, 6, &mut pcm);
        assert_eq!(until_nul(&l.text).len(), TEXT_MAX - 1);
        assert!(!Link::new().chat(b"x"));
    }

    #[test]
    fn nobody_takes_the_datagrams() {
        let mut l = up(0);
        l.press(0);
        for i in 0..400 {
            l.voice(&[0; FRAME_SAMPLES], i * 20);
        }
        assert_eq!((sent(&mut l).len(), l.sent), (QUEUE, QUEUE as u32));
    }
}
