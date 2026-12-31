//! An app's life: started from the radio's app list, shown, touched, left.
//!
//! Leaving puts the radio back: the screen and the touches are the radio's
//! again at once, and the frequency is what it was before the app changed
//! it, unless the operator has turned the dial since. The mode is never
//! touched, as the SDK can not say what it was.

use crate::card::CardError;
use crate::decim::{Decimator, BLOCK};
use crate::gfx::{Gfx, Rect, AMBER, BLACK, DARK, GREEN, GREY, H, W, WHITE};
use crate::ring::Ring;
use crate::sys;
use crate::text::Text;
use crate::RATE;
use core::cell::UnsafeCell;
use core::ffi::CStr;
use core::mem::MaybeUninit;
use core::sync::atomic::{AtomicBool, AtomicU32, Ordering::*};

/// Keys of the radio (the SDK's numbers).
pub mod key {
    pub const MENU: u32 = 5;
    pub const FUNCTION: u32 = 6;
    pub const MSCOPE: u32 = 7;
    pub const QUICK: u32 = 8;
    pub const EXIT: u32 = 9;
}

/// The radio's own clock: local time, whole seconds.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Clock {
    pub sec: u8,
    pub min: u8,
    pub hour: u8,
    pub day: u8,
    pub month: u8,
    pub year: u16,
}

impl Clock {
    /// Seconds since midnight.
    pub fn of_day(&self) -> u32 {
        self.hour as u32 * 3600 + self.min as u32 * 60 + self.sec as u32
    }
}

/// An app. All of it runs in the app's own thread.
pub trait App: Sized {
    const NAME: &'static str;
    /// The help page: up to 11 lines of 38 characters.
    const HELP: &'static [&'static str];
    /// Buttons along the bottom, up to 6.
    const BUTTONS: usize;
    /// The thread's stack, bytes (1024 to 65536).
    const STACK: u32;

    /// Made once, in place, in memory that is all zeros.
    fn init(slot: &mut MaybeUninit<Self>) -> &mut Self;
    /// Each time the app is opened.
    fn start(&mut self, c: &mut Ctl);
    /// Each time it is left.
    fn stop(&mut self, c: &mut Ctl);
    /// 12 kHz audio. `at` is the first sample's number; a jump in it means
    /// lost samples.
    fn audio(&mut self, c: &mut Ctl, at: u32, x: &[i16]);
    /// The radio's clock went to a new second at sample number `at`.
    fn second(&mut self, c: &mut Ctl, at: u32, t: &Clock);
    fn press(&mut self, c: &mut Ctl, button: usize);
    /// A button's word, and whether it is lit.
    fn button(&self, i: usize, word: &mut Text<12>) -> bool;
    /// One line on how it goes.
    fn status(&self, c: &Ctl, line: &mut Text<41>);
    /// Draw what changed inside [`AREA`](crate::gfx::AREA); everything when `all`.
    fn draw(&mut self, g: &mut Gfx, all: bool);
}

/// What an app may ask of the radio.
#[derive(Default)]
pub struct Ctl {
    /// The radio's frequency, Hz.
    pub freq: u32,
    pub clock: Clock,
    tune: u32,
    save: bool,
    card: Option<CardError>,
}

impl Ctl {
    /// Tune the radio. The mode stays as it is.
    pub fn tune(&mut self, hz: u32) {
        self.tune = hz;
        self.freq = hz;
    }
    /// What the last write to the card came to: shown until one works.
    pub fn card(&mut self, r: Result<(), CardError>) {
        self.card = r.err();
    }
    pub fn setting(&self, k: &CStr) -> i32 {
        sys::setting(k)
    }
    /// Change a setting; it is written to the card when the app is left.
    pub fn set(&mut self, k: &CStr, v: i32) {
        let mut t = Text::<12>::new();
        t.num(v);
        self.save |= sys::setting_set(k, t.with_nul());
    }
}

/// Buttons in the title bar.
pub const HELP_AT: Rect = Rect::new(326, 0, 74, 36);
pub const EXIT_AT: Rect = Rect::new(404, 0, 76, 36);
const NAME_AT: Rect = Rect::new(0, 0, 100, 36);
const FREQ_AT: Rect = Rect::new(100, 0, 120, 36);
const CLOCK_AT: Rect = Rect::new(220, 0, 102, 36);
const STATUS_AT: Rect = Rect::new(0, 200, W, 24);

/// The app's button `i` of `n` along the bottom.
pub fn button_at(i: usize, n: usize) -> Rect {
    let w = (W + 4) / n.max(1) as u32;
    Rect::new(i as u32 * w, 226, w - 4, H - 226)
}

/// Kept by the app's thread.
struct Work<A> {
    app: MaybeUninit<A>,
    made: bool,
    open: bool,
    opening: u32,
    ctl: Ctl,
    at: u32,
    edge: u32,
    epoch: u32,
    draw_all: bool,
    /// Seconds until the one more whole picture after an opening: the app
    /// list's own words can land on the first.
    settle: u8,
    help: bool,
    // What the title bar shows.
    freq: u32,
    clock: Clock,
    line: Text<41>,
    line_ink: u32,
    words: [(Text<12>, bool); 6],
    // The audio against the clock.
    base: Option<(u32, u32)>,
    heard: u32,
    quiet: u32,
    rate: u32,
}

/// Kept by the radio's screen thread.
#[derive(Default)]
struct Front {
    started: bool,
    open: bool,
    shown: bool,
    down: bool,
    /// EXIT was kept from the radio: let go at the next tick.
    grabbed: bool,
    /// The "stopped" page is drawn.
    told: bool,
    sec: Option<Clock>,
    before: u32,
    set: u32,
}

/// One app and its memory. All zero bytes are a valid, idle one.
pub struct Shell<A: App, const N: usize> {
    ring: Ring<N>,
    decim: UnsafeCell<Decimator>,
    front: UnsafeCell<Front>,
    work: UnsafeCell<Work<A>>,
    /// The operator wants the app open.
    want: AtomicBool,
    /// It is (the thread may work and draw).
    live: AtomicBool,
    /// Openings so far: a busy thread can miss that it was left and opened
    /// again.
    openings: AtomicU32,
    /// The thread has drawn the first whole picture since the opening.
    drawn: AtomicBool,
    dead: AtomicBool,
    no_thread: AtomicBool,
    /// Press number and place: x, y in 16 bits each.
    press: AtomicU32,
    presses: AtomicU32,
    presses_seen: AtomicU32,
    /// EXIT pressed while the help page is open.
    help_open: AtomicBool,
    help_away: AtomicBool,
    /// The clock's last new second: a count, then what it was.
    edge: AtomicU32,
    edge_at: AtomicU32,
    edge_hms: AtomicU32,
    edge_ymd: AtomicU32,
    freq: AtomicU32,
    tune: AtomicU32,
}

// SAFETY: `decim` is used only by the audio interrupt, `front` only by the
// radio's screen thread (tick, touch, key, launch and stop all run there),
// `work` only by the app's own thread, of which there is one; the rest is
// atomic.
unsafe impl<A: App, const N: usize> Sync for Shell<A, N> {}

impl<A: App, const N: usize> Shell<A, N> {
    /// The audio interrupt. No floating point, nothing that waits.
    #[inline(always)]
    pub fn audio(&self, x: &[i16; BLOCK]) {
        if !self.live.load(Relaxed) {
            return;
        }
        // SAFETY: see Sync.
        let d = unsafe { &mut *self.decim.get() };
        d.push(x, |y| self.ring.put(y));
    }

    /// Opened from the radio's app list.
    pub fn launch(&self) {
        self.want.store(true, Release);
    }

    /// Leave, or taken out by the loader: the radio's own again, now.
    pub fn close(&self) {
        self.want.store(false, Release);
        // SAFETY: see Sync.
        self.hide(unsafe { &mut *self.front.get() });
    }

    fn hide(&self, f: &mut Front) {
        if !f.open {
            return;
        }
        f.open = false;
        f.shown = false;
        self.live.store(false, Release);
        sys::overlay_show(false);
        sys::input_grab(false);
        if f.set != 0 && sys::frequency() == f.set && f.before != f.set {
            sys::tune(f.before);
        }
        f.set = 0;
        self.tune.store(0, Release);
    }

    /// The radio's screen thread, many times a second.
    pub fn tick(&self, worker: sys::ThreadFn) {
        // SAFETY: see Sync.
        let f = unsafe { &mut *self.front.get() };
        if !self.want.load(Acquire) {
            self.hide(f);
            return;
        }
        if sys::launcher_open() {
            return;
        }
        if !f.open {
            // Not yet, when the app list is still going away: next time.
            if !sys::overlay_open() {
                return;
            }
            if !f.started {
                f.started = sys::thread_start(worker, A::STACK);
                self.no_thread.store(!f.started, Relaxed);
            }
            f.open = true;
            f.told = false;
            f.sec = None;
            self.presses_seen.store(self.presses.load(Relaxed), Relaxed);
            self.drawn.store(false, Relaxed);
            self.help_open.store(false, Relaxed);
            self.freq.store(sys::frequency(), Relaxed);
            let n = self.openings.load(Relaxed);
            self.openings.store(n.wrapping_add(1), Release);
            self.live.store(true, Release);
        }
        if self.dead.load(Relaxed) || self.no_thread.load(Relaxed) {
            if !f.told {
                f.told = true;
                f.shown = true;
                sad(self.dead.load(Relaxed));
                sys::overlay_show(true);
            }
            return;
        }
        if core::mem::take(&mut f.grabbed) && !f.down {
            sys::input_grab(false);
        }
        let hz = self.tune.swap(0, AcqRel);
        if hz != 0 {
            let was = sys::frequency();
            if f.set == 0 || was != f.set {
                f.before = was;
            }
            if sys::tune(hz) {
                f.set = hz;
            }
        }
        self.freq.store(sys::frequency(), Relaxed);
        let k = sys::clock();
        let t = Clock {
            sec: k.sec,
            min: k.min,
            hour: k.hour,
            day: k.day,
            month: k.month,
            year: k.year,
        };
        if f.sec != Some(t) {
            // The first one seen is somewhere inside its second.
            if f.sec.is_some() {
                let n = self.edge.load(Relaxed);
                self.edge.store(n.wrapping_add(1), Release);
                self.edge_at.store(self.ring.written(), Release);
                self.edge_hms.store(
                    (k.hour as u32) << 16 | (k.min as u32) << 8 | k.sec as u32,
                    Release,
                );
                self.edge_ymd.store(
                    (k.year as u32) << 16 | (k.month as u32) << 8 | k.day as u32,
                    Release,
                );
                self.edge.store(n.wrapping_add(2), Release);
            }
            f.sec = Some(t);
        }
        if !f.shown && self.drawn.load(Acquire) {
            f.shown = true;
            sys::overlay_show(true);
        }
    }

    /// The finger went down, moved or up.
    pub fn touch(&self) {
        // SAFETY: see Sync.
        let f = unsafe { &mut *self.front.get() };
        let at = sys::touch();
        if !f.shown || sys::launcher_open() {
            f.down = at.is_some();
            return;
        }
        let first = at.is_some() && !f.down;
        f.down = at.is_some();
        // While the finger is down the radio's own buttons, under our
        // picture, do not get it.
        sys::input_grab(f.down);
        let Some((x, y)) = at else { return };
        if !first {
            return;
        }
        if EXIT_AT.holds(x, y) || self.dead.load(Relaxed) || self.no_thread.load(Relaxed) {
            self.want.store(false, Release);
            return;
        }
        self.press.store(x << 16 | (y & 0xFFFF), Relaxed);
        let n = self.presses.load(Relaxed);
        self.presses.store(n.wrapping_add(1), Release);
    }

    /// A key of the radio: what it should do with it (0: nothing).
    pub fn key(&self, k: u32) -> u32 {
        // SAFETY: see Sync.
        let f = unsafe { &mut *self.front.get() };
        if !f.open || sys::launcher_open() {
            return k;
        }
        match k {
            key::EXIT => {
                sys::input_grab(true);
                f.grabbed = true;
                if self.help_open.swap(false, AcqRel) {
                    self.help_away.store(true, Release);
                } else {
                    self.want.store(false, Release);
                }
                0
            }
            // These open something of the radio's: out of its way.
            key::MENU | key::FUNCTION | key::MSCOPE | key::QUICK => {
                self.close();
                k
            }
            _ => k,
        }
    }

    /// The app's thread.
    pub fn run(&self) {
        while !sys::module_stopping() {
            self.work_once();
            sys::sleep_ms(if self.live.load(Relaxed) { 10 } else { 50 });
        }
        self.work_once();
    }

    /// From the panic handler, in the app's thread: stay out of the way, and
    /// let the tick say so. (The build checks that no other place panics.)
    pub fn died(&self) -> ! {
        self.dead.store(true, Release);
        sys::log(c"shackbox.stopped");
        loop {
            sys::sleep_ms(1000);
        }
    }

    /// One turn of the app's thread.
    pub fn work_once(&self) {
        // SAFETY: see Sync.
        let w = unsafe { &mut *self.work.get() };
        let live = self.live.load(Acquire);
        if !w.made {
            if !live {
                return;
            }
            sys::settings_load();
            A::init(&mut w.app);
            w.made = true;
        }
        // SAFETY: made above, or in an earlier turn.
        let app = unsafe { w.app.assume_init_mut() };
        let opening = self.openings.load(Acquire);
        if w.open && (!live || opening != w.opening) {
            w.open = false;
            app.stop(&mut w.ctl);
            w.ctl.tune = 0;
            if w.ctl.save && sys::settings_save() {
                w.ctl.save = false;
            }
        }
        if live && !w.open {
            w.open = true;
            w.opening = opening;
            w.at = self.ring.written();
            w.edge = self.edge.load(Acquire);
            w.draw_all = true;
            w.settle = 2;
            w.help = false;
            w.base = None;
            w.heard = w.at;
            w.quiet = 0;
            w.rate = RATE;
            w.ctl.card = None;
            w.ctl.freq = self.freq.load(Relaxed);
            w.ctl.clock = Clock::default();
            app.start(&mut w.ctl);
        }
        if !live {
            return;
        }
        let freq = self.freq.load(Relaxed);
        if w.ctl.tune == 0 && self.tune.load(Acquire) == 0 {
            w.ctl.freq = freq;
        }
        self.new_second(w);
        // Audio, up to a third of a second a turn so that a touch is seen.
        let app = unsafe { w.app.assume_init_mut() };
        let mut buf = [0i16; 240];
        for _ in 0..16 {
            let n = self.ring.read(&mut w.at, &mut buf);
            if n == 0 {
                break;
            }
            let first = w.at.wrapping_sub(n as u32);
            if rate_ok(w.rate) {
                app.audio(&mut w.ctl, first, buf.get(..n).unwrap_or(&[]));
            }
        }
        let n = self.presses.load(Acquire);
        if n != self.presses_seen.load(Relaxed) {
            self.presses_seen.store(n, Relaxed);
            let p = self.press.load(Relaxed);
            let (x, y) = (p >> 16, p & 0xFFFF);
            if HELP_AT.holds(x, y) || w.help {
                w.help = !w.help;
                w.draw_all = true;
            } else if let Some(i) = (0..A::BUTTONS).find(|&i| button_at(i, A::BUTTONS).holds(x, y))
            {
                app.press(&mut w.ctl, i);
            }
            self.help_open.store(w.help, Release);
        }
        if self.help_away.swap(false, AcqRel) && w.help {
            w.help = false;
            w.draw_all = true;
        }
        if w.ctl.tune != 0 {
            self.tune.store(w.ctl.tune, Release);
            w.ctl.tune = 0;
        }
        self.paint(w);
    }

    /// A new second of the radio's clock: for the app, and to check the
    /// audio's speed against it.
    fn new_second(&self, w: &mut Work<A>) {
        let e = self.edge.load(Acquire);
        if e == w.edge || e & 1 != 0 {
            return;
        }
        let at = self.edge_at.load(Acquire);
        let hms = self.edge_hms.load(Acquire);
        let ymd = self.edge_ymd.load(Acquire);
        if self.edge.load(Acquire) != e {
            return; // changed meanwhile: the next turn has it
        }
        w.edge = e;
        if w.settle > 0 {
            w.settle -= 1;
            w.draw_all |= w.settle == 0;
        }
        let t = Clock {
            sec: hms as u8,
            min: (hms >> 8) as u8,
            hour: (hms >> 16) as u8,
            day: ymd as u8,
            month: (ymd >> 8) as u8,
            year: (ymd >> 16) as u16,
        };
        w.ctl.clock = t;
        if at == w.heard {
            w.quiet = w.quiet.saturating_add(1);
        } else {
            w.quiet = 0;
        }
        w.heard = at;
        let now = t.of_day();
        match w.base {
            None => w.base = Some((at, now)),
            Some((at0, t0)) => {
                let s = (now + 86_400 - t0) % 86_400;
                if s > 60 {
                    w.base = Some((at, now)); // the clock was set
                } else if s >= 10 {
                    // Silence from the radio is said as such, not as a rate.
                    if w.quiet == 0 {
                        w.rate = at.wrapping_sub(at0) / s;
                    }
                    w.base = Some((at, now));
                }
            }
        }
        // SAFETY: made before this is called.
        let app = unsafe { w.app.assume_init_mut() };
        app.second(&mut w.ctl, at, &t);
    }

    fn paint(&self, w: &mut Work<A>) {
        if sys::launcher_open() {
            w.draw_all = true;
            return;
        }
        let epoch = sys::launcher_epoch();
        let all = core::mem::take(&mut w.draw_all) || epoch != w.epoch;
        w.epoch = epoch;
        // SAFETY: made before this is called.
        let app = unsafe { w.app.assume_init_mut() };
        let g = &mut Gfx(());
        if all {
            g.fill(Rect::new(0, 0, W, H), BLACK);
            g.label(NAME_AT, A::NAME, 2, WHITE, DARK);
            g.fill(Rect::new(NAME_AT.w, 0, W - NAME_AT.w, 36), DARK);
            g.button(HELP_AT, if w.help { "BACK" } else { "HELP" }, w.help);
            g.button(EXIT_AT, "EXIT", false);
        }
        if all || w.freq != w.ctl.freq {
            w.freq = w.ctl.freq;
            let mut t = Text::<16>::new();
            t.freq(w.freq);
            g.label(FREQ_AT, t.as_str(), 2, WHITE, DARK);
        }
        if all || w.clock != w.ctl.clock {
            w.clock = w.ctl.clock;
            let mut t = Text::<16>::new();
            let k = w.clock;
            t.two(k.hour as u32).byte(b':').two(k.min as u32);
            t.byte(b':').two(k.sec as u32);
            let ink = if k == Clock::default() { DARK } else { GREY };
            g.label(CLOCK_AT, t.as_str(), 2, ink, DARK);
        }
        if w.help {
            if all {
                for (i, line) in A::HELP.iter().take(11).enumerate() {
                    let r = Rect::new(4, 42 + i as u32 * 20, W - 8, 18);
                    g.label(r, line, 2, WHITE, BLACK);
                }
                self.drawn.store(true, Release);
            }
            return;
        }
        app.draw(g, all);
        let mut line = Text::<41>::new();
        let ink = if w.quiet >= 3 {
            line.put("NO SOUND COMES FROM THE RADIO");
            AMBER
        } else if !rate_ok(w.rate) {
            line.put("WRONG SOUND SPEED: ").num(w.rate as i32);
            line.put(", NOT 12000");
            AMBER
        } else if let Some(e) = w.ctl.card {
            line.put(match e {
                CardError::Missing => "NO SD CARD: NOTHING IS SAVED",
                CardError::Full => "SD CARD FULL OR BAD: NOT SAVED",
                CardError::Exists => "THAT FILE IS ON THE CARD ALREADY",
            });
            AMBER
        } else {
            app.status(&w.ctl, &mut line);
            GREEN
        };
        if all || line != w.line || ink != w.line_ink {
            w.line = line;
            w.line_ink = ink;
            g.label(STATUS_AT, line.as_str(), 2, ink, BLACK);
        }
        for (i, had) in w.words.iter_mut().enumerate().take(A::BUTTONS) {
            let mut t = Text::new();
            let lit = app.button(i, &mut t);
            if all || had.0 != t || had.1 != lit {
                *had = (t, lit);
                g.button(button_at(i, A::BUTTONS), t.as_str(), lit);
            }
        }
        if all {
            self.drawn.store(true, Release);
        }
    }
}

#[cfg(not(target_os = "none"))]
impl<A: App, const N: usize> Shell<A, N> {
    /// The app, for a test to look into.
    ///
    /// # Safety
    /// After the first opening, and with no other use of the app meanwhile.
    pub unsafe fn app_for_tests(&mut self) -> &mut A {
        unsafe { self.work.get_mut().app.assume_init_mut() }
    }
    /// The status line on the screen.
    pub fn status_for_tests(&mut self) -> String {
        self.work.get_mut().line.as_str().to_string()
    }
}

/// Within 2 % of 12 kHz.
fn rate_ok(rate: u32) -> bool {
    rate.abs_diff(RATE) <= RATE / 50
}

/// The app's thread is gone, or never came.
fn sad(dead: bool) {
    let g = &mut Gfx(());
    g.fill(Rect::new(0, 0, W, H), BLACK);
    let lines = if dead {
        ["THE APP HAS STOPPED", "THE RADIO ITSELF IS FINE"]
    } else {
        ["NO ROOM TO RUN THIS APP", "THE RADIO ITSELF IS FINE"]
    };
    for (i, s) in lines.iter().enumerate() {
        let r = Rect::new(20, 90 + 24 * i as u32, W - 40, 20);
        g.centred(r, s, 2, if i == 0 { AMBER } else { WHITE }, BLACK);
    }
    g.centred(
        Rect::new(20, 150, W - 40, 20),
        "TOUCH TO LEAVE, SWITCH OFF AND ON",
        2,
        GREY,
        BLACK,
    );
}
