//! C interface for the XARA modem (see `include/shackbox_xara.h`): one
//! VARA-compatible ARQ session (HF 500/2300/2750 Hz, or FM narrow/wide)
//! as a byte link, with its modulator and demodulator.
//!
//! XARA runs on a 48 kHz sample clock. Here HF audio is 12 kHz both ways
//! (resampled 4:1 inside), and FM uses Open705's 24 kHz paths: the
//! discriminator in (5 units a Hz) and frequency out (Q15 of 4000 Hz),
//! resampled 2:1 inside, with the modem's audio scaled to a set peak
//! deviation. The caller hands one block of receive samples and gets the
//! same number of transmit samples back each call; the samples are the
//! clock, so call it all the time the mode is on, keyed or not.
//!
//! Nothing here keys a radio: `sbx_xara_ptt()` says when the modem wants
//! the transmitter, and the firmware decides (transmit switch, power cap,
//! SWR trip, watchdog). XARA's paid (registered) speeds are not ported.
//!
//! XARA allocates: on the radio it uses the heap lent with
//! `sbx_xara_heap()` (`xara_heap`). Integers and pointers only; one task.

use crate::xara_heap;
use alloc::boxed::Box;
use alloc::collections::VecDeque;
use alloc::string::String;
use alloc::vec::Vec;
use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int, CStr};
use xara_arq::fm;
use xara_arq::hf;
use xara_arq::host::HostEvent;
use xara_arq::station::{self, Modem, Options, Report};
use xara_phy::fm::level::FmBandwidth;
use xara_phy::fx::F64Ext;
use xara_phy::hf::level::Bandwidth;

/// Heap a session in `mode` needs (bytes), or None for no such mode.
/// `tests/xara_cost.rs` fails if a station's high-water mark reaches
/// its mode's need, and `tests/xara_arena.rs` runs each mode in the
/// radio's own heap code lent exactly this, as two spans. Measured
/// high-water marks (docs/XARA_PORT.md): HF 2300/2750 1.6 MB, HF 500
/// 3.0 MB, FM 7.2 MB (64-bit PC sizes; the 32-bit radio's are lower).
pub const fn heap_need(mode: c_int) -> Option<usize> {
    match mode {
        2300 | 2750 => Some(2 << 20),
        500 => Some(7 << 19),
        MODE_FM_NARROW | MODE_FM_WIDE => Some(15 << 19),
        _ => None,
    }
}

/// The least heap `sbx_xara_heap` takes (bytes): what HF 2300/2750
/// need. A session in a mode that needs more is refused at
/// `sbx_xara_init` unless that much was lent.
pub const HEAP_MIN: usize = 2 << 20;

/// Receive data kept for `sbx_xara_read` (bytes) and events queued.
const RX_KEEP: usize = 16 * 1024;
const EVENTS_KEEP: usize = 32;

pub const MODE_FM_NARROW: c_int = 1;
pub const MODE_FM_WIDE: c_int = 2;

pub const ST_LISTEN: c_int = 0;
pub const ST_CONNECTING: c_int = 1;
pub const ST_CONNECTED: c_int = 2;
pub const ST_CLOSING: c_int = 3;

pub const EV_CONNECTED: c_int = 1;
pub const EV_DISCONNECTED: c_int = 2;
pub const EV_CONNECT_FAILED: c_int = 3;
pub const EV_TIMED_OUT: c_int = 4;
pub const EV_PTT_ON: c_int = 5;
pub const EV_PTT_OFF: c_int = 6;

/// Windowed-sinc FIR taps: cutoff `fc` (a fraction of the sample rate),
/// Blackman window, DC gain `gain`.
fn design(h: &mut [f64], fc: f64, gain: f64) {
    let n = h.len();
    let mid = (n - 1) as f64 / 2.0;
    for (i, v) in h.iter_mut().enumerate() {
        let m = i as f64 - mid;
        let x = 2.0 * core::f64::consts::PI * fc * m;
        let sinc = if m == 0.0 {
            2.0 * fc
        } else {
            x.fsin() / (core::f64::consts::PI * m)
        };
        let w = 2.0 * core::f64::consts::PI * i as f64 / (n - 1) as f64;
        *v = sinc * (0.42 - 0.5 * w.fcos() + 0.08 * (2.0 * w).fcos());
    }
    let s: f64 = h.iter().sum();
    if s != 0.0 {
        h.iter_mut().for_each(|v| *v *= gain / s);
    }
}

const TAPS: usize = 64;

/// Raise the rate `L` times (zero stuffing then the low-pass).
struct Up<const L: usize> {
    h: [f64; TAPS],
    x: [f64; TAPS],
    at: usize,
}

impl<const L: usize> Up<L> {
    fn new(fc: f64) -> Self {
        let mut h = [0.0; TAPS];
        design(&mut h, fc, L as f64);
        Self {
            h,
            x: [0.0; TAPS],
            at: 0,
        }
    }

    /// One input sample in, `L` out.
    fn push(&mut self, v: f64, out: &mut [f64; L]) {
        let k = TAPS / L;
        self.at = (self.at + 1) % k;
        self.x[self.at] = v;
        for (p, o) in out.iter_mut().enumerate() {
            let mut acc = 0.0;
            for j in 0..k {
                acc += self.h[p + j * L] * self.x[(self.at + k - j) % k];
            }
            *o = acc;
        }
    }
}

/// Lower the rate `M` times (the low-pass then every `M`th sample).
struct Down<const M: usize> {
    h: [f64; TAPS],
    x: [f64; TAPS],
    at: usize,
    phase: usize,
}

impl<const M: usize> Down<M> {
    fn new(fc: f64) -> Self {
        let mut h = [0.0; TAPS];
        design(&mut h, fc, 1.0);
        Self {
            h,
            x: [0.0; TAPS],
            at: 0,
            phase: 0,
        }
    }

    /// One input sample in; an output every `M`th.
    fn push(&mut self, v: f64) -> Option<f64> {
        self.at = (self.at + 1) % TAPS;
        self.x[self.at] = v;
        self.phase = (self.phase + 1) % M;
        if self.phase != 0 {
            return None;
        }
        Some(
            (0..TAPS)
                .map(|j| self.h[j] * self.x[(self.at + TAPS - j) % TAPS])
                .sum(),
        )
    }
}

enum Station {
    Hf(Box<station::hf::Station>),
    Fm(Box<station::fm::Station>),
}

/// One modem: the station, its resamplers and what the C side reads.
pub struct Link {
    st: Station,
    mycall: String,
    connected: bool,
    rx: VecDeque<u8>,
    events: VecDeque<c_int>,
    remote: String,
    snr_db10: i32,
    frames_rx: u32,
    up4: Up<4>,
    down4: Down<4>,
    up2: Up<2>,
    down2: Down<2>,
    /// FM peak deviation, Hz, for full-scale modem audio.
    dev_hz: f64,
    inbuf: Vec<f64>,
    outbuf: Vec<f64>,
}

/// Upper edge kept by the 12 kHz resampler (Hz at 48 kHz).
const HF_EDGE_HZ: f64 = 5000.0;
/// Upper edge kept by the 24 kHz resampler.
const FM_EDGE_HZ: f64 = 10_000.0;

impl Link {
    /// `mode` 500, 2300 or 2750 (HF bandwidth, Hz), or MODE_FM_NARROW /
    /// MODE_FM_WIDE. None for anything else or an empty call sign.
    pub fn new(mycall: &str, mode: c_int) -> Option<Self> {
        if mycall.is_empty()
            || mycall.len() > 10
            || !mycall
                .bytes()
                .all(|b| b.is_ascii_alphanumeric() || b == b'-')
        {
            return None;
        }
        let opts = Options::default();
        let st = match mode {
            500 | 2300 | 2750 => {
                let bw = match mode {
                    500 => Bandwidth::Hz500,
                    2300 => Bandwidth::Hz2300,
                    _ => Bandwidth::Hz2750,
                };
                Station::Hf(Box::new(station::hf::Station::new(
                    hf::Config::new(bw, mycall),
                    opts,
                )))
            }
            MODE_FM_NARROW | MODE_FM_WIDE => {
                let bw = if mode == MODE_FM_NARROW {
                    FmBandwidth::Narrow
                } else {
                    FmBandwidth::Wide
                };
                Station::Fm(Box::new(station::fm::Station::new(
                    fm::Config::new(bw, mycall),
                    opts,
                )))
            }
            _ => return None,
        };
        Some(Self {
            st,
            mycall: String::from(mycall),
            connected: false,
            rx: VecDeque::new(),
            events: VecDeque::new(),
            remote: String::new(),
            snr_db10: 0,
            frames_rx: 0,
            up4: Up::new(HF_EDGE_HZ / 48_000.0),
            down4: Down::new(HF_EDGE_HZ / 48_000.0),
            up2: Up::new(FM_EDGE_HZ / 48_000.0),
            down2: Down::new(FM_EDGE_HZ / 48_000.0),
            dev_hz: 3000.0,
            inbuf: Vec::new(),
            outbuf: Vec::new(),
        })
    }

    fn modem(&mut self) -> &mut dyn ModemDyn {
        match &mut self.st {
            Station::Hf(s) => s.as_mut(),
            Station::Fm(s) => s.as_mut(),
        }
    }

    fn modem_ref(&self) -> &dyn ModemDyn {
        match &self.st {
            Station::Hf(s) => s.as_ref(),
            Station::Fm(s) => s.as_ref(),
        }
    }

    pub fn is_hf(&self) -> bool {
        matches!(self.st, Station::Hf(_))
    }

    fn event(&mut self, e: c_int) {
        if self.events.len() >= EVENTS_KEEP {
            self.events.pop_front();
        }
        self.events.push_back(e);
    }

    fn reports(&mut self) {
        while let Some(r) = self.modem().pop_dyn() {
            match r {
                Report::Ptt(on) => self.event(if on { EV_PTT_ON } else { EV_PTT_OFF }),
                Report::Bitrate { tx: false, .. } => {
                    self.frames_rx = self.frames_rx.wrapping_add(1)
                }
                Report::Bitrate { .. } => {}
                Report::Host(h) => self.host(h),
            }
        }
    }

    fn host(&mut self, h: HostEvent) {
        match h {
            HostEvent::Connected {
                caller, answerer, ..
            } => {
                self.connected = true;
                self.remote = if caller == self.mycall {
                    answerer
                } else {
                    caller
                };
                self.event(EV_CONNECTED);
            }
            HostEvent::Disconnected => {
                self.connected = false;
                self.event(EV_DISCONNECTED);
            }
            HostEvent::UnableToConnect => self.event(EV_CONNECT_FAILED),
            HostEvent::TimedOut => {
                self.connected = false;
                self.event(EV_TIMED_OUT);
            }
            HostEvent::Data(d) => {
                for b in d {
                    if self.rx.len() >= RX_KEEP {
                        self.rx.pop_front();
                    }
                    self.rx.push_back(b);
                }
            }
            HostEvent::Sn(sn) => self.snr_db10 = (sn * 10.0).fround() as i32,
            _ => {}
        }
    }

    /// Runs the modem on the 48 kHz samples in `inbuf`, leaving its
    /// output in `outbuf`.
    fn run48(&mut self) {
        let mut out = core::mem::take(&mut self.outbuf);
        out.clear();
        out.resize(self.inbuf.len(), 0.0);
        let inp = core::mem::take(&mut self.inbuf);
        self.modem().process_dyn(&inp, &mut out);
        self.inbuf = inp;
        self.outbuf = out;
        self.reports();
    }

    /// HF: 12 kHz receive audio in, 12 kHz transmit audio out (same
    /// length). False in FM mode.
    pub fn hf_process(&mut self, rx: &[i16], tx: &mut [i16]) -> bool {
        if !self.is_hf() {
            return false;
        }
        self.inbuf.clear();
        let mut four = [0.0; 4];
        for &s in rx {
            self.up4.push(f64::from(s) / 32768.0, &mut four);
            self.inbuf.extend_from_slice(&four);
        }
        self.run48();
        let mut k = 0;
        for i in 0..self.outbuf.len() {
            if let Some(y) = self.down4.push(self.outbuf[i]) {
                if let Some(t) = tx.get_mut(k) {
                    *t = to_i16(y * 32767.0);
                }
                k += 1;
            }
        }
        true
    }

    /// FM: 24 kHz discriminator in (5 units a Hz), 24 kHz frequency out
    /// (Q15 of 4000 Hz). False in HF mode.
    pub fn fm_process(&mut self, disc: &[i16], freq: &mut [i16]) -> bool {
        if self.is_hf() {
            return false;
        }
        self.inbuf.clear();
        let mut two = [0.0; 2];
        for &s in disc {
            self.up2.push(f64::from(s) / 5.0 / self.dev_hz, &mut two);
            self.inbuf.extend_from_slice(&two);
        }
        self.run48();
        let mut k = 0;
        for i in 0..self.outbuf.len() {
            if let Some(y) = self.down2.push(self.outbuf[i]) {
                if let Some(t) = freq.get_mut(k) {
                    *t = to_i16(y * self.dev_hz / 4000.0 * 32768.0);
                }
                k += 1;
            }
        }
        true
    }

    pub fn set_deviation(&mut self, hz: c_int) {
        self.dev_hz = f64::from(hz.clamp(500, 3800));
    }

    pub fn connect(&mut self, target: &str) -> bool {
        let me = self.mycall.clone();
        let ok = self.modem().connect_dyn(&me, target);
        self.reports();
        ok
    }

    pub fn send(&mut self, data: &[u8]) -> usize {
        let n = self.modem().send_dyn(data);
        self.reports();
        n
    }

    pub fn read(&mut self, out: &mut [u8]) -> usize {
        let n = out.len().min(self.rx.len());
        for (o, b) in out.iter_mut().zip(self.rx.drain(..n)) {
            *o = b;
        }
        n
    }

    pub fn disconnect(&mut self) {
        self.modem().disconnect_dyn();
        self.reports();
    }

    pub fn abort(&mut self) {
        self.modem().abort_dyn();
        self.reports();
    }

    pub fn listen(&mut self, on: bool) {
        self.modem().set_listen_dyn(on);
        self.reports();
    }

    pub fn ptt(&self) -> bool {
        self.modem_ref().ptt_dyn()
    }

    pub fn pending(&self) -> usize {
        self.modem_ref().buffered_dyn()
    }

    pub fn next_event(&mut self) -> c_int {
        self.events.pop_front().unwrap_or(0)
    }

    pub fn state(&self) -> c_int {
        let (listen, closing) = match &self.st {
            Station::Hf(s) => {
                let st = s.state();
                (
                    st == hf::State::Listen,
                    matches!(st, hf::State::Qrt | hf::State::Closing),
                )
            }
            Station::Fm(s) => {
                let st = s.state();
                (st == fm::State::Listen, st == fm::State::Qrt)
            }
        };
        if listen {
            ST_LISTEN
        } else if closing {
            ST_CLOSING
        } else if self.connected {
            ST_CONNECTED
        } else {
            ST_CONNECTING
        }
    }

    /// Speed level now (1 = slowest).
    pub fn level(&self) -> c_int {
        match &self.st {
            Station::Hf(s) => s.session().level().get() as c_int,
            Station::Fm(s) => fm::adapt::as_level(s.session().level()).get() as c_int,
        }
    }
}

/// The parts of [`Modem`] used here, object safe.
trait ModemDyn {
    fn process_dyn(&mut self, input: &[f64], output: &mut [f64]);
    fn pop_dyn(&mut self) -> Option<Report>;
    fn connect_dyn(&mut self, mycall: &str, remote: &str) -> bool;
    fn send_dyn(&mut self, data: &[u8]) -> usize;
    fn disconnect_dyn(&mut self);
    fn abort_dyn(&mut self);
    fn set_listen_dyn(&mut self, on: bool);
    fn ptt_dyn(&self) -> bool;
    fn buffered_dyn(&self) -> usize;
}

impl<M: Modem> ModemDyn for M {
    fn process_dyn(&mut self, input: &[f64], output: &mut [f64]) {
        self.process(input, output)
    }
    fn pop_dyn(&mut self) -> Option<Report> {
        self.pop()
    }
    fn connect_dyn(&mut self, mycall: &str, remote: &str) -> bool {
        self.connect(mycall, remote)
    }
    fn send_dyn(&mut self, data: &[u8]) -> usize {
        self.send(data)
    }
    fn disconnect_dyn(&mut self) {
        self.disconnect()
    }
    fn abort_dyn(&mut self) {
        self.abort()
    }
    fn set_listen_dyn(&mut self, on: bool) {
        self.set_listen(on)
    }
    fn ptt_dyn(&self) -> bool {
        self.ptt()
    }
    fn buffered_dyn(&self) -> usize {
        self.buffered()
    }
}

fn to_i16(v: f64) -> i16 {
    v.fround().clamp(-32768.0, 32767.0) as i16
}

struct Global(UnsafeCell<Option<Link>>);
// SAFETY: one task only (see lib.rs).
unsafe impl Sync for Global {}
static S: Global = Global(UnsafeCell::new(None));

fn link() -> Option<&'static mut Link> {
    // SAFETY: single task, no re-entry.
    unsafe { (*S.0.get()).as_mut() }
}

/// # Safety
/// `p` is null or a NUL-terminated string.
unsafe fn text<'a>(p: *const c_char) -> Option<&'a str> {
    if p.is_null() {
        return None;
    }
    // SAFETY: caller passes a NUL-terminated string.
    unsafe { CStr::from_ptr(p) }.to_str().ok()
}

/// Lends `len` bytes at `mem` as XARA's heap (radio only; ignored on a
/// PC). 0, or -1 if smaller than `sbx_xara_heap_min()` or a session runs.
///
/// # Safety
/// `mem` must stay valid and unused by anything else from now on.
#[no_mangle]
pub unsafe extern "C" fn sbx_xara_heap(mem: *mut u8, len: u32) -> c_int {
    // SAFETY: as documented.
    unsafe { sbx_xara_heap2(mem, len, core::ptr::null_mut(), 0) }
}

/// Lends two spans as XARA's heap, which need not touch (radio only;
/// checked but not used on a PC). `mem2` may be null with `len2` 0 for
/// one span. 0, or -1 if together smaller than `sbx_xara_heap_min()`, if
/// they overlap, if a non-null span is too small to use, or if a session
/// runs. A single allocation must fit in one span.
///
/// # Safety
/// Both spans must stay valid and unused by anything else from now on.
#[no_mangle]
pub unsafe extern "C" fn sbx_xara_heap2(mem: *mut u8, len: u32, mem2: *mut u8, len2: u32) -> c_int {
    let Some(spans) = heap_spans(mem, len, mem2, len2) else {
        return -1;
    };
    if link().is_some() {
        return -1;
    }
    #[cfg(target_os = "none")]
    {
        // SAFETY: the caller lends the spans for good.
        if !unsafe { xara_heap::lend(spans.as_slice()) } {
            return -1;
        }
    }
    #[cfg(not(target_os = "none"))]
    let _ = spans.as_slice();
    0
}

/// The spans to lend, if they make a usable heap: at least `HEAP_MIN`
/// together, the first non-null, the second both null and empty or
/// neither, inside the address space, and no overlap. Allocates nothing:
/// it runs before the heap exists (on the radio every allocation fails
/// until a heap is lent, and a failed one stops the program).
fn heap_spans(mem: *mut u8, len: u32, mem2: *mut u8, len2: u32) -> Option<Spans> {
    let (len, len2) = (len as usize, len2 as usize);
    if mem.is_null() || len.checked_add(len2)? < HEAP_MIN || mem2.is_null() != (len2 == 0) {
        return None;
    }
    // Neither span may run past the end of the address space.
    let (a, a_end) = (mem as usize, (mem as usize).checked_add(len)?);
    let (b, b_end) = (mem2 as usize, (mem2 as usize).checked_add(len2)?);
    let mut spans = Spans {
        list: [(mem, len), (core::ptr::null_mut(), 0)],
        n: 1,
    };
    if !mem2.is_null() {
        if a < b_end && b < a_end {
            return None;
        }
        spans.list[1] = (mem2, len2);
        spans.n = 2;
    }
    Some(spans)
}

/// One or two spans to lend, held without the heap.
#[derive(Clone, Copy)]
struct Spans {
    list: [(*mut u8, usize); 2],
    n: usize,
}

impl Spans {
    fn as_slice(&self) -> &[(*mut u8, usize)] {
        self.list.get(..self.n).unwrap_or(&[])
    }

    #[cfg(test)]
    fn len(&self) -> usize {
        self.as_slice().len()
    }
}

/// The smallest span `sbx_xara_heap_add` takes (bytes).
pub const HEAP_SPAN_MIN: usize = 4096;

/// Whether `len` bytes at `mem` can be added to the heap: not null, at
/// least `HEAP_SPAN_MIN`, inside the address space.
fn add_span_ok(mem: *mut u8, len: u32) -> bool {
    !mem.is_null()
        && len as usize >= HEAP_SPAN_MIN
        && (mem as usize).checked_add(len as usize).is_some()
}

/// Adds `len` bytes at `mem` to the heap lent with `sbx_xara_heap` or
/// `sbx_xara_heap2` (radio only; checked but not used on a PC): RAM in
/// another place, which need not touch the rest, up to four spans in all
/// (XARA.BIN lends several pieces). What was lent stays lent;
/// `sbx_xara_init` checks the total against `sbx_xara_heap_need(mode)`.
/// 0, or -1 if null, smaller than 4096 bytes, overlapping a span lent,
/// before a heap was lent, with four spans held, or while a session runs.
///
/// # Safety
/// `mem` must stay valid and unused by anything else from now on.
#[no_mangle]
pub unsafe extern "C" fn sbx_xara_heap_add(mem: *mut u8, len: u32) -> c_int {
    if !add_span_ok(mem, len) || link().is_some() {
        return -1;
    }
    #[cfg(target_os = "none")]
    {
        // SAFETY: the caller lends the span for good.
        if !unsafe { xara_heap::lend_more(mem, len as usize) } {
            return -1;
        }
    }
    0
}

/// The least heap `sbx_xara_heap` takes (bytes).
#[no_mangle]
pub extern "C" fn sbx_xara_heap_min() -> u32 {
    HEAP_MIN as u32
}

/// Heap a session in `mode` needs (bytes; as `sbx_xara_init`'s mode),
/// 0 for no such mode.
#[no_mangle]
pub extern "C" fn sbx_xara_heap_need(mode: c_int) -> u32 {
    heap_need(mode).map_or(0, |n| n as u32)
}

/// Heap bytes in use now and at most since lent (0 on a PC).
///
/// # Safety
/// `peak` is null or points at a `u32`.
#[no_mangle]
pub unsafe extern "C" fn sbx_xara_heap_used(peak: *mut u32) -> u32 {
    let (used, max, _) = xara_heap::stats();
    if !peak.is_null() {
        // SAFETY: caller's pointer.
        unsafe { *peak = max as u32 };
    }
    used as u32
}

/// Whether the heap lent is enough for `mode` (always on a PC).
fn heap_ready(mode: c_int) -> bool {
    let Some(need) = heap_need(mode) else {
        return false;
    };
    !cfg!(target_os = "none") || xara_heap::stats().2 >= need
}

/// Starts the modem: `mycall` (letters, digits, '-'), `mode` 500, 2300 or
/// 2750 (HF bandwidth, Hz) or SBX_XARA_FM_NARROW / SBX_XARA_FM_WIDE.
/// Answers calls until `sbx_xara_listen(0)`. 0, or -1 (bad call or mode,
/// or on the radio less heap lent than `sbx_xara_heap_need(mode)`).
///
/// # Safety
/// `mycall` is null or a NUL-terminated string.
#[no_mangle]
pub unsafe extern "C" fn sbx_xara_init(mycall: *const c_char, mode: c_int) -> c_int {
    if !heap_ready(mode) {
        return -1;
    }
    // SAFETY: as documented.
    let Some(call) = (unsafe { text(mycall) }) else {
        return -1;
    };
    // SAFETY: single task.
    let slot = unsafe { &mut *S.0.get() };
    *slot = None;
    match Link::new(call, mode) {
        Some(l) => {
            *slot = Some(l);
            0
        }
        None => -1,
    }
}

/// Stops the modem and frees its memory.
#[no_mangle]
pub extern "C" fn sbx_xara_stop() {
    // SAFETY: single task.
    unsafe { *S.0.get() = None };
}

#[no_mangle]
pub extern "C" fn sbx_xara_listen(on: c_int) {
    if let Some(l) = link() {
        l.listen(on != 0);
    }
}

/// Calls `target`. 0, or -1 (not started, busy, bad call).
///
/// # Safety
/// `target` is null or a NUL-terminated string.
#[no_mangle]
pub unsafe extern "C" fn sbx_xara_connect(target: *const c_char) -> c_int {
    // SAFETY: as documented.
    let Some(t) = (unsafe { text(target) }) else {
        return -1;
    };
    if t.is_empty() || t.len() > 10 {
        return -1;
    }
    match link() {
        Some(l) => {
            if l.connect(t) {
                0
            } else {
                -1
            }
        }
        None => -1,
    }
}

#[no_mangle]
pub extern "C" fn sbx_xara_disconnect() {
    if let Some(l) = link() {
        l.disconnect();
    }
}

#[no_mangle]
pub extern "C" fn sbx_xara_abort() {
    if let Some(l) = link() {
        l.abort();
    }
}

/// Queues data to send; returns the bytes taken.
///
/// # Safety
/// `data` points at `n` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_xara_send(data: *const u8, n: c_int) -> c_int {
    let Some(l) = link() else { return 0 };
    if data.is_null() || n <= 0 {
        return 0;
    }
    // SAFETY: caller's buffer of n bytes.
    let d = unsafe { core::slice::from_raw_parts(data, n as usize) };
    l.send(d) as c_int
}

/// Copies received data out; returns the bytes copied.
///
/// # Safety
/// `out` has room for `max` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_xara_read(out: *mut u8, max: c_int) -> c_int {
    let Some(l) = link() else { return 0 };
    if out.is_null() || max <= 0 {
        return 0;
    }
    // SAFETY: caller's buffer.
    let o = unsafe { core::slice::from_raw_parts_mut(out, max as usize) };
    l.read(o) as c_int
}

/// Bytes queued and not yet acknowledged.
#[no_mangle]
pub extern "C" fn sbx_xara_tx_pending() -> c_int {
    link().map_or(0, |l| l.pending() as c_int)
}

/// SBX_XARA_ST_*, or -1 before init.
#[no_mangle]
pub extern "C" fn sbx_xara_state() -> c_int {
    link().map_or(-1, |l| l.state())
}

/// Next SBX_XARA_EV_*, 0 when none.
#[no_mangle]
pub extern "C" fn sbx_xara_event() -> c_int {
    link().map_or(0, Link::next_event)
}

/// The other station's call sign; returns its length.
///
/// # Safety
/// `out` has room for `max` bytes (a NUL is added when there is room).
#[no_mangle]
pub unsafe extern "C" fn sbx_xara_remote(out: *mut c_char, max: c_int) -> c_int {
    let Some(l) = link() else { return 0 };
    if out.is_null() || max <= 0 {
        return 0;
    }
    let b = l.remote.as_bytes();
    let n = b.len().min(max as usize - 1);
    // SAFETY: caller's buffer of max bytes; n + 1 <= max.
    unsafe {
        core::ptr::copy_nonoverlapping(b.as_ptr().cast::<c_char>(), out, n);
        *out.add(n) = 0;
    }
    n as c_int
}

/// Speed level in use (1 = slowest); 0 before init.
#[no_mangle]
pub extern "C" fn sbx_xara_level() -> c_int {
    link().map_or(0, |l| l.level())
}

/// Last signal-to-noise report, tenths of a dB.
#[no_mangle]
pub extern "C" fn sbx_xara_snr_db10() -> c_int {
    link().map_or(0, |l| l.snr_db10)
}

/// Frames heard (data frames decoded) since init.
#[no_mangle]
pub extern "C" fn sbx_xara_rx_frames() -> u32 {
    link().map_or(0, |l| l.frames_rx)
}

/// 1 while the modem wants the transmitter keyed. The firmware decides
/// whether to key (transmit switch, power cap, SWR trip, watchdog).
#[no_mangle]
pub extern "C" fn sbx_xara_ptt() -> c_int {
    link().map_or(0, |l| c_int::from(l.ptt()))
}

/// HF: `n` samples of 12 kHz receive audio in, `n` samples of 12 kHz
/// transmit audio out (silence when not keyed). 0, or -1 (not started,
/// FM mode, bad pointer).
///
/// # Safety
/// `rx` and `tx` point at `n` samples each.
#[no_mangle]
pub unsafe extern "C" fn sbx_xara_hf_process(rx: *const i16, tx: *mut i16, n: c_int) -> c_int {
    let Some(l) = link() else { return -1 };
    if rx.is_null() || tx.is_null() || n < 0 {
        return -1;
    }
    // SAFETY: caller's buffers of n samples.
    let (r, t) = unsafe {
        (
            core::slice::from_raw_parts(rx, n as usize),
            core::slice::from_raw_parts_mut(tx, n as usize),
        )
    };
    if l.hf_process(r, t) {
        0
    } else {
        -1
    }
}

/// FM: `n` samples of the 24 kHz discriminator (5 units a Hz) in, `n`
/// samples of 24 kHz frequency (Q15 of 4000 Hz) out. 0, or -1.
///
/// # Safety
/// `disc` and `freq` point at `n` samples each.
#[no_mangle]
pub unsafe extern "C" fn sbx_xara_fm_process(disc: *const i16, freq: *mut i16, n: c_int) -> c_int {
    let Some(l) = link() else { return -1 };
    if disc.is_null() || freq.is_null() || n < 0 {
        return -1;
    }
    // SAFETY: caller's buffers of n samples.
    let (d, f) = unsafe {
        (
            core::slice::from_raw_parts(disc, n as usize),
            core::slice::from_raw_parts_mut(freq, n as usize),
        )
    };
    if l.fm_process(d, f) {
        0
    } else {
        -1
    }
}

/// FM peak deviation for full-scale modem audio, 500..3800 Hz (3000 at
/// start).
#[no_mangle]
pub extern "C" fn sbx_xara_fm_deviation(hz: c_int) {
    if let Some(l) = link() {
        l.set_deviation(hz);
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn heap_min_is_what_the_smallest_mode_needs_and_no_mode_needs_less() {
        let modes = [500, 2300, 2750, MODE_FM_NARROW, MODE_FM_WIDE];
        let needs: Vec<usize> = modes.iter().filter_map(|&m| heap_need(m)).collect();
        assert_eq!(needs.len(), modes.len());
        assert_eq!(needs.iter().min(), Some(&HEAP_MIN));
        assert_eq!(heap_need(1000), None);
        assert_eq!(sbx_xara_heap_need(1000), 0);
        assert!(modes
            .iter()
            .all(|&m| sbx_xara_heap_need(m) as usize == heap_need(m).unwrap_or(0)));
    }

    #[test]
    fn heap_add_refuses_null_tiny_or_wrapping_spans() {
        let at = |n: usize| n as *mut u8;
        assert!(add_span_ok(at(0x1000), HEAP_SPAN_MIN as u32));
        assert!(!add_span_ok(core::ptr::null_mut(), 1 << 20));
        assert!(!add_span_ok(at(0x1000), HEAP_SPAN_MIN as u32 - 1));
        assert!(!add_span_ok(at(usize::MAX - 100), 1 << 20));
        // SAFETY: the PC only checks the span.
        assert_eq!(unsafe { sbx_xara_heap_add(at(0x1000), 1 << 20) }, 0);
        assert_eq!(
            unsafe { sbx_xara_heap_add(core::ptr::null_mut(), 1 << 20) },
            -1
        );
        assert_eq!(unsafe { sbx_xara_heap_add(at(0x1000), 16) }, -1);
    }

    #[test]
    fn heap_spans_take_two_apart_and_refuse_overlap_or_too_little() {
        let base = 0x1000_0000usize;
        let at = |o: usize| (base + o) as *mut u8;
        let (min, half) = (HEAP_MIN as u32, (HEAP_MIN / 2 + 4096) as u32);
        let null = core::ptr::null_mut();
        assert_eq!(heap_spans(at(0), min, null, 0).map(|s| s.len()), Some(1));
        assert_eq!(
            heap_spans(at(0), half, at(HEAP_MIN), half).map(|s| s.len()),
            Some(2)
        );
        assert_eq!(
            heap_spans(at(0), half, at(half as usize), half).map(|s| s.len()),
            Some(2)
        );
        // Overlap either way round, too little together, half-given span.
        assert!(heap_spans(at(0), half, at(half as usize / 2), half).is_none());
        assert!(heap_spans(at(half as usize / 2), half, at(0), half).is_none());
        assert!(heap_spans(at(0), min / 4, at(HEAP_MIN), min / 4).is_none());
        assert!(heap_spans(at(0), min - 1, null, 0).is_none());
        assert!(heap_spans(at(0), min, null, 16).is_none());
        assert!(heap_spans(null, 0, at(0), min).is_none());
        assert!(heap_spans(usize::MAX as *mut u8, min, at(0), min).is_none());
    }

    fn tone(f: f64, rate: f64, n: usize) -> Vec<f64> {
        (0..n)
            .map(|i| (2.0 * core::f64::consts::PI * f * i as f64 / rate).fsin())
            .collect()
    }

    fn rms(x: &[f64]) -> f64 {
        (x.iter().map(|v| v * v).sum::<f64>() / x.len() as f64).fsqrt()
    }

    #[test]
    fn resamplers_pass_the_band_and_stop_images() {
        for f in [300.0, 1500.0, 2900.0] {
            let mut up = Up::<4>::new(HF_EDGE_HZ / 48_000.0);
            let mut out = Vec::new();
            let mut four = [0.0; 4];
            for v in tone(f, 12_000.0, 4000) {
                up.push(v, &mut four);
                out.extend_from_slice(&four);
            }
            let r = rms(&out[1000..]);
            assert!(
                (r - core::f64::consts::FRAC_1_SQRT_2).abs() < 0.02,
                "{f} Hz up: rms {r}"
            );
            let mut down = Down::<4>::new(HF_EDGE_HZ / 48_000.0);
            let back: Vec<f64> = out.iter().filter_map(|&v| down.push(v)).collect();
            let r = rms(&back[500..]);
            assert!(
                (r - core::f64::consts::FRAC_1_SQRT_2).abs() < 0.03,
                "{f} Hz round trip: rms {r}"
            );
        }
        let mut down = Down::<4>::new(HF_EDGE_HZ / 48_000.0);
        let alias: Vec<f64> = tone(10_500.0, 48_000.0, 16_000)
            .iter()
            .filter_map(|&v| down.push(v))
            .collect();
        assert!(
            rms(&alias[500..]) < 0.01,
            "10.5 kHz must not fold into the 12 kHz band"
        );
    }

    #[test]
    fn bad_calls_and_modes_are_refused() {
        assert!(Link::new("", 2300).is_none());
        assert!(Link::new("N0CALL", 1000).is_none());
        assert!(Link::new("N0 CALL", 2300).is_none());
        assert!(Link::new("N0CALL", 500).is_some());
    }

    /// Two modems joined by their 12 kHz audio, A's transmit into B's
    /// receive and back, with a little noise.
    fn run_pair(a: &mut Link, b: &mut Link, ms: usize, mut each: impl FnMut(&mut Link, &mut Link)) {
        let blk = 120;
        let (mut ab, mut ba) = (vec![0i16; blk], vec![0i16; blk]);
        let mut seed = 1u32;
        let mut noise = || {
            seed = seed.wrapping_mul(1_103_515_245).wrapping_add(12_345);
            ((seed >> 16) as i32 % 64 - 32) as i16
        };
        for _ in 0..ms / 10 {
            let ra: Vec<i16> = ba.iter().map(|&v| v.saturating_add(noise())).collect();
            let rb: Vec<i16> = ab.iter().map(|&v| v.saturating_add(noise())).collect();
            assert!(a.hf_process(&ra, &mut ab));
            assert!(b.hf_process(&rb, &mut ba));
            each(a, b);
        }
    }

    #[test]
    fn hf_link_connects_and_carries_bytes_both_ways() {
        let mut a = Link::new("N0CALL", 2300).unwrap();
        let mut b = Link::new("K1ABC", 2300).unwrap();
        assert_eq!(a.state(), ST_LISTEN);
        assert!(a.connect("K1ABC"));
        assert_eq!(a.state(), ST_CONNECTING);
        let msg: Vec<u8> = (0..600u32).map(|i| (i * 7 + 3) as u8).collect();
        let reply = b"QSL 73".to_vec();
        let (mut got_b, mut got_a) = (Vec::new(), Vec::new());
        let mut sent = (false, false);
        let mut ptt_seen = false;
        let mut evs: Vec<c_int> = Vec::new();
        run_pair(&mut a, &mut b, 240_000, |a, b| {
            ptt_seen |= a.ptt();
            evs.extend(core::iter::from_fn(|| {
                Some(a.next_event()).filter(|&e| e != 0)
            }));
            if a.state() == ST_CONNECTED && !sent.0 {
                sent.0 = true;
                assert_eq!(a.send(&msg), msg.len());
            }
            if b.state() == ST_CONNECTED && !sent.1 {
                sent.1 = true;
                b.send(&reply);
            }
            let mut buf = [0u8; 256];
            let n = b.read(&mut buf);
            got_b.extend_from_slice(&buf[..n]);
            let n = a.read(&mut buf);
            got_a.extend_from_slice(&buf[..n]);
        });
        assert!(ptt_seen, "calling keys the transmitter");
        assert_eq!(a.remote, "K1ABC");
        assert_eq!(b.remote, "N0CALL");
        assert_eq!(got_b, msg, "A to B");
        assert_eq!(got_a, reply, "B to A");
        assert!(
            a.level() >= 1 && a.level() <= 4,
            "never above the unregistered levels: {}",
            a.level()
        );
        assert!(
            evs.contains(&EV_CONNECTED) && evs.contains(&EV_PTT_ON) && evs.contains(&EV_PTT_OFF),
            "{evs:?}"
        );
    }

    #[test]
    fn hf_call_to_nobody_gives_up() {
        let mut a = Link::new("N0CALL", 500).unwrap();
        let mut b = Link::new("K1ABC", 500).unwrap();
        b.listen(false);
        assert!(a.connect("K1ABC"));
        let mut failed = false;
        run_pair(&mut a, &mut b, 300_000, |a, _| {
            while let Some(e) = Some(a.next_event()).filter(|&e| e != 0) {
                failed |= e == EV_CONNECT_FAILED;
            }
        });
        assert!(failed, "a call nobody answers ends with connect failed");
        assert_eq!(a.state(), ST_LISTEN);
        assert!(!a.ptt());
    }

    #[test]
    fn fm_calls_key_the_frequency_path_within_its_range() {
        let mut a = Link::new("N0CALL", MODE_FM_NARROW).unwrap();
        assert!(
            !a.hf_process(&[0; 10], &mut [0; 10]),
            "HF audio refused in FM mode"
        );
        assert!(a.connect("K1ABC"));
        let mut peak = 0i32;
        let mut keyed = false;
        let mut out = vec![0i16; 240];
        for _ in 0..400 {
            assert!(a.fm_process(&[0; 240], &mut out));
            keyed |= a.ptt();
            peak = peak.max(out.iter().map(|&v| i32::from(v).abs()).max().unwrap_or(0));
        }
        assert!(keyed);
        // 3000 Hz peak deviation is 24576 in Q15 of 4000 Hz; allow the
        // resampler's overshoot.
        assert!(peak > 8000 && peak <= 27_000, "peak {peak}");
    }
}
