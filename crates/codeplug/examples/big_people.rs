//! A CODEPLUG.BIN of made-up people, for the firmware's own test of a
//! look-up in a big file (firmware/src/tests/test_stn_card.c):
//! `cargo run --release -p codeplug --example big_people -- OUT.BIN 100000`
//!
//! Person i: call Q<i % 10><letter><i / 260>, DMR ID 1000000 + 7 i, NXDN ID
//! for each fifth, name "Person <i>", "Town <i % 100>, ST, Testland". The
//! first is also a private DMR contact, "OWN CONTACT".

use codeplug::compile;
use codeplug::{
    bands::{Bands, Region},
    Book, Channel, Dest, Files, Group, Options, Person, Problem, Sink, Store, Zone, MAX_CHANNELS,
    MAX_DESTS, MAX_RXGROUPS, MAX_ZONES,
};

fn main() {
    let mut args = std::env::args().skip(1);
    let (Some(out), Some(n)) = (
        args.next(),
        args.next().and_then(|n| n.parse::<usize>().ok()),
    ) else {
        eprintln!("usage: big_people OUT.BIN COUNT");
        std::process::exit(2);
    };
    let mut ch = vec![Channel::EMPTY; MAX_CHANNELS];
    let mut ds = vec![Dest::EMPTY; MAX_DESTS];
    let mut gr = vec![Group::EMPTY; MAX_RXGROUPS];
    let mut zn = vec![Zone::EMPTY; MAX_ZONES];
    let mut pp = vec![Person::EMPTY; n.max(1)];
    let mut book = Book::new(Store {
        channels: &mut ch,
        dests: &mut ds,
        groups: &mut gr,
        zones: &mut zn,
        people: &mut pp,
    });
    let mut rec = codeplug::csv::Record::new();
    let mut problems = 0;
    codeplug::load(
        &Files {
            dests: b"NAME,MODE,ID,TYPE,NETWORK,MODULE,HOST,PORT\r\nOWN CONTACT,DMR,1000000,PRIVATE,,,,\r\n",
            ..Files::default()
        },
        &mut book,
        &Options::new(Bands::new(Region::Us)),
        &mut rec,
        &mut |p: Problem| {
            problems += 1;
            eprintln!("destinations, line {}: {}", p.line, p.why.text());
        },
    );
    for i in 0..n {
        let call = format!(
            "Q{}{}{}",
            i % 10,
            (b'A' + (i / 10 % 26) as u8) as char,
            i / 260
        );
        let id = (1_000_000 + i * 7).to_string();
        let nx = if i % 5 == 0 {
            (i % 65_000 + 1).to_string()
        } else {
            String::new()
        };
        let name = format!("Person {i}");
        let town = format!("Town {}", i % 100);
        let f: [&[u8]; 8] = [
            call.as_bytes(),
            id.as_bytes(),
            nx.as_bytes(),
            b"",
            name.as_bytes(),
            town.as_bytes(),
            b"ST",
            b"Testland",
        ];
        if book.add_person(&f, i as u32 + 2).is_err() {
            eprintln!("person {i} refused");
            std::process::exit(1);
        }
    }
    let mut put = |_: Problem| problems += 1;
    book.finish(&mut Sink::new(&mut put));
    let mut scratch = vec![0u64; compile::scratch_len(&book)];
    let mut bin = vec![0u8; compile::size(&book)];
    match compile::compile(&book, &mut scratch, &mut bin) {
        Ok(len) => std::fs::write(&out, &bin[..len]).expect("written"),
        Err(_) => {
            eprintln!("not compiled");
            std::process::exit(1);
        }
    }
    eprintln!(
        "{out}: {} people, {} bytes, {problems} problem(s)",
        book.people().len(),
        bin.len()
    );
}
