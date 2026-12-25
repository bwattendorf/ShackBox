//! APRS messaging (crates/aprs msg + msgbox, the merged aprs-msg work):
//! the `:` message-field parser, the message/ack builders, and the
//! inbox/outbox state machine driven with random source calls, info
//! fields, clocks and tokens. Junk, truncated and bit-flipped input must
//! never panic, hang or place anything past the fixed boxes. Made-up calls
//! only; nothing transmits.
#![allow(clippy::unwrap_used, dead_code)]

use aprs::msg::{self, Id, Reply};
use aprs::msgbox::{MsgBox, Token};
use std::hint::black_box;

fn info_seeds() -> Vec<&'static [u8]> {
    vec![
        b":W1BAW-9  :hi there{01",
        b":W1BAW-9  :ack01",
        b":W1BAW-9  :rej01}AA",
        b":ALL      :a general message",
        b":BLN1     :a bulletin",
        b":BLN4WX   :weather bulletin",
        b":BLNA     :an announcement",
        b":NWS-FIRE :a weather service bulletin{ref",
        b":W1BAW-9  :PARM.A,B,C",
        b":K1ABC    :{05",
        b":W1BAW-9  :",
    ]
}

#[test]
fn message_field_parse_and_build() {
    let seeds = info_seeds();
    fuzzkit::bytes("aprsmsg_parse", 400_000, &seeds, 400, |b| {
        if let Some(m) = msg::parse(b) {
            // Reading the parsed parts must not panic.
            let _ = black_box((m.addressee.len(), &m.kind));
        }
        // The builders take caller text; a long text or a tiny buffer must
        // give an error, never a panic or an overrun.
        for cap in [0usize, 1, 10, 40, 300] {
            let mut out = vec![0u8; cap];
            if let Ok(n) = msg::build_message(
                b,
                b,
                Some(&Id::new(b"07").unwrap()),
                Reply::Capable,
                &mut out,
            ) {
                assert!(n <= cap);
            }
            if let Some(id) = Id::new(b.get(..2).unwrap_or(b)) {
                if let Ok(n) = msg::build_ack(b, &id, Reply::None, false, &mut out) {
                    assert!(n <= cap);
                }
            }
        }
        // Id::new on the first bytes.
        let _ = black_box(Id::new(b));
    });
}

#[test]
fn msgbox_state_machine() {
    let srcs: Vec<&[u8]> = vec![b"K1ABC-1", b"N0CALL-7", b"W1BAW-9", b"", b"VE3XYZ"];
    let seeds = info_seeds();
    fuzzkit::run(
        fuzzkit::Config::new("aprsmsg_box", 120_000),
        {
            let seeds: Vec<Vec<u8>> = seeds.iter().map(|s| s.to_vec()).collect();
            let srcs: Vec<Vec<u8>> = srcs.iter().map(|s| s.to_vec()).collect();
            move |rng: &mut fuzzkit::Rng| {
                let n = rng.range(1, 40);
                let events: Vec<Event> = (0..n)
                    .map(|_| match rng.below(8) {
                        0 => Event::Send(
                            srcs[rng.below(srcs.len())].clone(),
                            fuzzkit::gen_bytes(rng, &seeds, 80),
                        ),
                        1 => Event::Tick,
                        2 => Event::Expire,
                        3 => Event::Sent(rng.u32()),
                        4 => Event::Refused(rng.u32()),
                        _ => Event::Rx(
                            srcs[rng.below(srcs.len())].clone(),
                            fuzzkit::gen_bytes(rng, &seeds, 120),
                        ),
                    })
                    .collect();
                events
            }
        },
        |events: &Vec<Event>, _| {
            let mut mb = Box::new(MsgBox::new());
            mb.set_call(b"W1BAW-9");
            let mut now = 0u32;
            for ev in events {
                now = now.wrapping_add(1000);
                match ev {
                    Event::Rx(src, info) => {
                        let _ = black_box(mb.receive(src, info, now));
                    }
                    Event::Send(to, text) => {
                        let _ = black_box(mb.send(to, text, now));
                    }
                    Event::Tick => {
                        if let Some(f) = mb.tick(now) {
                            let _ = black_box(f.bytes().len());
                        }
                    }
                    Event::Expire => mb.expire(now),
                    Event::Sent(t) => {
                        let _ = black_box(mb.sent(Token(*t), now));
                    }
                    Event::Refused(t) => {
                        let _ = black_box(mb.refused(Token(*t), now));
                    }
                }
                // Read every accessor: nothing may panic or report a slot
                // it cannot return.
                let _ = black_box((mb.in_count(), mb.unread_count(), mb.acks_pending()));
                for i in 0..aprs::msgbox::INBOX + 2 {
                    let _ = black_box(mb.in_get(i).is_some());
                }
                for i in 0..aprs::msgbox::OUTBOX + 2 {
                    let _ = black_box(mb.out_get(i).is_some());
                }
                for i in 0..aprs::msgbox::BOARD + 2 {
                    let _ = black_box(mb.post_get(i).is_some());
                }
                // Threads: count, each correspondent, its items.
                let tc = mb.thread_count();
                assert!(tc <= aprs::msgbox::THREADS_MAX);
                for k in 0..tc + 1 {
                    if let Some(who) = mb.thread_call(k) {
                        let len = mb.thread_len(&who);
                        let _ = black_box(mb.thread_unread(&who));
                        for i in 0..len + 1 {
                            let _ = black_box(mb.thread_item(&who, i).is_some());
                        }
                    }
                }
            }
        },
        |events: &Vec<Event>| {
            events
                .iter()
                .map(|e| match e {
                    Event::Rx(s, i) => format!("rx {} {}", show(s), show(i)),
                    Event::Send(s, i) => format!("send {} {}", show(s), show(i)),
                    Event::Tick => "tick".into(),
                    Event::Expire => "expire".into(),
                    Event::Sent(t) => format!("sent {t}"),
                    Event::Refused(t) => format!("refused {t}"),
                })
                .collect::<Vec<_>>()
                .join("\n")
        },
    );
}

#[derive(Clone)]
enum Event {
    Rx(Vec<u8>, Vec<u8>),
    Send(Vec<u8>, Vec<u8>),
    Tick,
    Expire,
    Sent(u32),
    Refused(u32),
}

fn show(b: &[u8]) -> String {
    String::from_utf8_lossy(b).escape_debug().to_string()
}
