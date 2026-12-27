//! An app's life on the made-up radio.

use kit::fake::{with, Card};
use kit::shell::key;
use kit::sim::{file, noise, Sim};
use kit::{card, App, Clock, Ctl, Gfx, Text};
use std::mem::MaybeUninit;

#[derive(Default)]
struct Toy {
    starts: u32,
    stops: u32,
    samples: usize,
    jumps: u32,
    next: u32,
    seconds: Vec<(u32, u32)>,
    pressed: Vec<usize>,
}

impl App for Toy {
    const NAME: &'static str = "TOY";
    const HELP: &'static [&'static str] = &["THE HELP PAGE", "SECOND LINE"];
    const BUTTONS: usize = 4;
    const STACK: u32 = 8192;
    fn init(slot: &mut MaybeUninit<Self>) -> &mut Self {
        slot.write(Toy::default())
    }
    fn start(&mut self, _: &mut Ctl) {
        self.starts += 1;
    }
    fn stop(&mut self, _: &mut Ctl) {
        self.stops += 1;
    }
    fn audio(&mut self, _: &mut Ctl, at: u32, x: &[i16]) {
        if self.samples > 0 && at != self.next {
            self.jumps += 1;
        }
        self.next = at + x.len() as u32;
        self.samples += x.len();
    }
    fn second(&mut self, _: &mut Ctl, at: u32, t: &Clock) {
        self.seconds.push((at, t.of_day()));
    }
    fn press(&mut self, c: &mut Ctl, b: usize) {
        self.pressed.push(b);
        match b {
            0 => c.tune(14_078_000),
            1 => c.tune(10_000_000),
            2 => c.card(card::append("TOY.TXT", b"line\r\n")),
            _ => c.set(c"level", 7),
        }
    }
    fn button(&self, i: usize, w: &mut Text<12>) -> bool {
        w.put(["14.078", "10.000", "WRITE", "SET"][i]);
        i == 0
    }
    fn status(&self, _: &Ctl, line: &mut Text<41>) {
        line.put("ALL IS WELL");
    }
    fn draw(&mut self, _: &mut Gfx, _: bool) {}
}

type S = Sim<Toy, 16384>;

fn app(s: &mut S) -> &mut Toy {
    // SAFETY: one thread here.
    unsafe { s.shell.app_for_tests() }
}

fn open() -> S {
    let mut s = S::new();
    with(|r| {
        r.settings.insert(c"level".into(), 3);
    });
    s.open();
    s
}

#[test]
fn opens_gets_the_sound_and_the_seconds_and_leaves() {
    let mut s = open();
    assert!(with(|r| r.shown));
    s.hear(&noise(12.0, 500.0, 1));
    let a = app(&mut s);
    assert!((143_000..=144_000).contains(&a.samples), "{}", a.samples);
    assert_eq!(a.jumps, 0);
    assert!(a.seconds.len() >= 11);
    for w in a.seconds.windows(2) {
        assert_eq!(w[1].1 - w[0].1, 1);
        assert!((w[1].0 - w[0].0).abs_diff(12_000) < 300);
    }
    s.page("kit_toy");
    s.exit();
    assert!(!with(|r| r.shown || r.grabbed));
    let a = app(&mut s);
    assert_eq!((a.starts, a.stops), (1, 1));
    // Again: the same thread, a new start.
    s.open();
    assert!(with(|r| r.shown && r.threads == 1));
    assert_eq!(app(&mut s).starts, 2);
}

#[test]
fn the_frequency_comes_back_unless_the_dial_was_turned() {
    let mut s = open();
    s.button(0);
    s.button(1);
    s.hear(&noise(0.1, 100.0, 1));
    assert_eq!(with(|r| r.freq), 10_000_000);
    s.exit();
    assert_eq!(with(|r| r.freq), 7_100_000);
    s.open();
    s.button(0);
    s.hear(&noise(0.1, 100.0, 1));
    with(|r| r.freq = 14_080_000);
    s.exit();
    assert_eq!(with(|r| r.freq), 14_080_000);
    // Never tuned: never touched.
    let n = with(|r| r.tunes.len());
    s.open();
    s.exit();
    assert_eq!(with(|r| r.tunes.len()), n);
}

#[test]
fn keys_leave_or_close_the_help_page() {
    let mut s = open();
    s.help();
    s.page("kit_help");
    assert_eq!(s.key(key::EXIT), 0);
    assert!(with(|r| r.shown && !r.grabbed), "only the help page closed");
    assert_eq!(s.key(key::EXIT), 0);
    assert!(!with(|r| r.shown || r.grabbed));
    // Away: every key is the radio's.
    assert_eq!(s.key(key::EXIT), key::EXIT);
    s.open();
    assert_eq!(s.key(0x10), 0x10);
    assert!(with(|r| r.shown));
    // MENU opens the radio's menu, and we are out of its way.
    assert_eq!(s.key(key::MENU), key::MENU);
    assert!(!with(|r| r.shown || r.grabbed));
}

#[test]
fn touches_are_kept_from_the_radio_only_while_the_finger_is_down() {
    let mut s = open();
    with(|r| r.grabs.clear());
    s.button(3);
    assert_eq!(
        with(|r| (r.grabs.contains(&true), r.grabbed)),
        (true, false)
    );
    assert_eq!(app(&mut s).pressed, [3]);
    // The setting is saved on leaving, once.
    assert_eq!(with(|r| r.saves), 0);
    s.exit();
    assert_eq!(with(|r| (r.saves, r.settings[c"level"])), (1, 7));
    s.open();
    s.exit();
    assert_eq!(with(|r| r.saves), 1);
}

#[test]
fn the_app_list_goes_first() {
    let mut s = S::new();
    with(|r| r.launcher = true);
    s.open();
    assert!(!with(|r| r.shown));
    with(|r| (r.launcher, r.overlay_ok) = (false, false));
    s.open();
    assert!(!with(|r| r.shown));
    with(|r| r.overlay_ok = true);
    s.open();
    assert!(with(|r| r.shown));
}

#[test]
fn says_when_no_sound_comes() {
    let mut s = open();
    s.no_sound(5);
    s.page("kit_no_sound");
    assert_eq!(s.shell.status_for_tests(), "NO SOUND COMES FROM THE RADIO");
    s.hear(&noise(3.0, 100.0, 1));
    assert_eq!(s.shell.status_for_tests(), "ALL IS WELL");
}

#[test]
fn says_when_the_sound_has_the_wrong_speed_and_keeps_it_from_the_app() {
    let mut s = open();
    s.speed = 44_100;
    s.hear(&noise(25.0, 100.0, 1));
    let line = s.shell.status_for_tests();
    assert!(line.starts_with("WRONG SOUND SPEED: 110"), "{line}");
    s.page("kit_wrong_speed");
    let had = app(&mut s).samples;
    s.hear(&noise(3.0, 100.0, 1));
    assert_eq!(app(&mut s).samples, had);
    s.speed = 48_000;
    s.hear(&noise(25.0, 100.0, 1));
    assert_eq!(s.shell.status_for_tests(), "ALL IS WELL");
}

#[test]
fn says_when_the_card_is_missing_or_full() {
    let mut s = open();
    with(|r| r.card = Card::Missing);
    s.button(2);
    assert_eq!(s.shell.status_for_tests(), "NO SD CARD: NOTHING IS SAVED");
    with(|r| r.card = Card::Room(2));
    s.button(2);
    assert_eq!(s.shell.status_for_tests(), "SD CARD FULL OR BAD: NOT SAVED");
    s.page("kit_card_full");
    with(|r| r.card = Card::Good);
    s.button(2);
    assert_eq!(s.shell.status_for_tests(), "ALL IS WELL");
    assert_eq!(file("TOY.TXT").unwrap(), b"liline\r\n");
    assert_eq!(with(|r| r.most_open), 1);
}

#[test]
fn a_busy_thread_does_not_hold_the_radio() {
    let mut s = open();
    s.hear(&noise(0.5, 100.0, 1));
    s.thread = false;
    s.hear(&noise(3.0, 100.0, 1));
    // EXIT works at once although the app's thread is busy.
    assert_eq!(s.shell.key(key::EXIT), 0);
    s.no_sound(1);
    assert!(!with(|r| r.shown || r.grabbed));
    s.thread = true;
    s.open();
    s.hear(&noise(1.0, 100.0, 1));
    assert!(with(|r| r.shown));
}

#[test]
fn a_slow_thread_sees_the_jump() {
    let mut s = open();
    s.hear(&noise(0.5, 100.0, 1));
    s.thread = false;
    s.hear(&noise(3.0, 100.0, 1));
    s.thread = true;
    s.hear(&noise(0.5, 100.0, 1));
    assert_eq!(app(&mut s).jumps, 1);
}

#[test]
fn no_thread_is_said_and_can_be_left() {
    let mut s = S::new();
    with(|r| r.thread_ok = false);
    s.open();
    assert!(with(|r| r.shown));
    s.page("kit_no_room");
    s.touch(100, 100);
    s.no_sound(1);
    assert!(!with(|r| r.shown || r.grabbed));
}
