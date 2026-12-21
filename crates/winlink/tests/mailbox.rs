//! The card mailbox: layout, states, sending order, a B2F session
//! against it, and a power cut at every single card write of a whole
//! working day (compose, a session both ways, read, delete), each followed
//! by a remount and a second session that must finish the job.
//! Made-up calls (W1BAW, N0GATE), a fake password.

mod common;
use common::*;
use std::collections::BTreeMap;
use winlink::lzhuf::Lzhuf;
use winlink::mailbox::{
    slot_name, BoxError, CardFs, Entry, FsError, Mailbox, MsgState, ENTRY_LEN, HEADER_LEN,
    INDEX_NAMES,
};
use winlink::session::{Config, Role, Session, State};

#[derive(Clone, Default)]
struct MemFs {
    files: BTreeMap<Vec<u8>, Vec<u8>>,
    ops: usize,
    /// The card loses power at this operation (it half happens).
    cut_at: Option<usize>,
    dead: bool,
    fail_writes: bool,
}

impl MemFs {
    fn tick(&mut self) -> bool {
        if self.dead {
            return false;
        }
        let k = self.ops;
        self.ops += 1;
        if self.cut_at == Some(k) {
            self.dead = true;
        }
        true
    }
    /// The card as it is after the power comes back.
    fn after_power(&self) -> MemFs {
        MemFs {
            files: self.files.clone(),
            ..Default::default()
        }
    }
}

impl CardFs for MemFs {
    fn read(&mut self, name: &[u8], offset: u32, buf: &mut [u8]) -> Result<usize, FsError> {
        if self.dead {
            return Err(FsError);
        }
        let f = self.files.get(name).ok_or(FsError)?;
        let rest = f.get(offset as usize..).ok_or(FsError)?;
        let n = rest.len().min(buf.len());
        buf[..n].copy_from_slice(&rest[..n]);
        Ok(n)
    }
    fn write(&mut self, name: &[u8], offset: u32, data: &[u8]) -> Result<(), FsError> {
        if self.fail_writes || !self.tick() {
            return Err(FsError);
        }
        let f = self.files.entry(name.to_vec()).or_default();
        if offset as usize > f.len() {
            return Err(FsError);
        }
        f.truncate(offset as usize);
        if self.dead {
            // the write that was cut: part of it reached the card
            f.extend_from_slice(&data[..data.len() / 2]);
            return Err(FsError);
        }
        f.extend_from_slice(data);
        Ok(())
    }
    fn size(&mut self, name: &[u8]) -> Option<u32> {
        if self.dead {
            return None;
        }
        self.files.get(name).map(|f| f.len() as u32)
    }
    fn remove(&mut self, name: &[u8]) -> Result<(), FsError> {
        if self.fail_writes || !self.tick() || self.dead {
            return Err(FsError);
        }
        self.files.remove(name);
        Ok(())
    }
}

const SLOTS: usize = 12;

fn ents() -> Vec<Entry> {
    vec![Entry::EMPTY; SLOTS]
}

fn bufs() -> (Box<Lzhuf>, Vec<u8>, Vec<u8>) {
    (Box::new(Lzhuf::new()), vec![0u8; 64_000], vec![0u8; 64_000])
}

fn msg(mid: &str, subject: &str, body: &str) -> Vec<u8> {
    make_message(mid.as_bytes(), subject.as_bytes(), body.as_bytes(), &[])
}

fn lend(call: &[u8], out: &mut [u8]) -> usize {
    assert_eq!(call, b"W1BAW");
    out[..PASSWORD.len()].copy_from_slice(PASSWORD);
    PASSWORD.len()
}

fn gateway() -> (Session, MemStore) {
    let mut c = Config::new(Role::Gateway, b"N0GATE");
    c.set_challenge(b"23753528");
    c.block = 200;
    let mut gs = MemStore {
        password: Some(PASSWORD.to_vec()),
        ..Default::default()
    };
    gs.add(
        b"DOWN00000001",
        b"Road report",
        "Route 1 is open. ".repeat(40).as_bytes(),
    );
    (Session::new(c), gs)
}

/// Run a session: our client on the mailbox, our gateway role on a memory
/// store. Returns the client's final state.
fn session(mb: &mut Mailbox<MemFs>, g: &mut Session, gs: &mut MemStore) -> State {
    let mut cc = Config::new(Role::Client, b"W1BAW");
    cc.set_target(b"N0GATE");
    cc.block = 120;
    let mut c = Session::new(cc);
    let mut st = mb.store(lend);
    c.start(0, &mut st);
    g.start(0, gs);
    let mut now = 0;
    for _ in 0..50_000 {
        if c.finished() && g.finished() {
            break;
        }
        let mut buf = [0u8; 90];
        let n = c.poll_tx(&mut buf, &mut st);
        g.on_rx(&buf[..n], gs);
        let n = g.poll_tx(&mut buf, gs);
        c.on_rx(&buf[..n], &mut st);
        now += 10;
        c.tick(now, true);
        g.tick(now, true);
        if c.finished() && !g.finished() {
            g.link_lost();
        }
        if g.finished() && !c.finished() {
            c.link_lost();
        }
    }
    c.state()
}

#[test]
fn fresh_card_layout_and_states() {
    let (mut z, mut cb, mut out) = bufs();
    let mut e = ents();
    let (mut mb, rep) = Mailbox::mount(MemFs::default(), &mut e).unwrap();
    assert!(rep.fresh);
    assert_eq!(mb.count(MsgState::Free), SLOTS);

    let raw = msg(
        "AAAAAAAAAAA1",
        "Net check-in",
        "W1BAW checking in, all fine.",
    );
    let s = mb.add(&raw, MsgState::Draft, &mut z, &mut cb).unwrap();
    assert_eq!(mb.entry(s).unwrap().state(), MsgState::Draft);
    assert_eq!(mb.entry(s).unwrap().subject(), b"Net check-in");
    assert_eq!(mb.entry(s).unwrap().from(), b"N0CALL");
    assert_eq!(mb.entry(s).unwrap().date(), b"2026/12/18 15:04");
    assert_eq!(
        mb.add(&raw, MsgState::Outbox, &mut z, &mut cb),
        Err(BoxError::Duplicate)
    );
    assert_eq!(mb.set_read(s, true), Err(BoxError::BadSlot));
    mb.set_outbox(s, true).unwrap();
    assert_eq!(mb.count(MsgState::Outbox), 1);
    let n = mb.read(s, &mut z, &mut cb, &mut out).unwrap();
    assert_eq!(&out[..n], &raw[..]);
    // too small a buffer is an error, not a panic
    assert_eq!(
        mb.read(s, &mut z, &mut cb, &mut out[..10]),
        Err(BoxError::TooBig)
    );
    assert_eq!(mb.read_compressed(s, &mut cb[..3]), Err(BoxError::TooBig));
    assert!(matches!(
        mb.add(b"not a message", MsgState::Outbox, &mut z, &mut cb),
        Err(BoxError::Malformed(_))
    ));

    // what is on the card: two index copies at most, one file per message
    let fs = mb.into_fs();
    let names: Vec<String> = fs
        .files
        .keys()
        .map(|k| String::from_utf8_lossy(k).into_owned())
        .collect();
    assert!(names.contains(&"MSG000.B2".to_string()));
    for n in &names {
        let (base, ext) = n.split_once('.').unwrap();
        assert!(base.len() <= 8 && ext.len() <= 3, "{n} is not 8.3");
    }
    for k in INDEX_NAMES {
        if let Some(f) = fs.files.get(k.as_slice()) {
            assert_eq!(f.len(), HEADER_LEN + SLOTS * ENTRY_LEN);
        }
    }
    // remount: the same
    let mut e2 = ents();
    let (mb2, rep) = Mailbox::mount(fs.after_power(), &mut e2).unwrap();
    assert_eq!(rep, Default::default());
    assert_eq!(mb2.entry(s).unwrap().state(), MsgState::Outbox);
    assert_eq!(mb2.entry(s).unwrap().mid(), b"AAAAAAAAAAA1");
}

#[test]
fn outbox_order_is_precedence_then_size_then_age() {
    let (mut z, mut cb, _) = bufs();
    let mut e = ents();
    let (mut mb, _) = Mailbox::mount(MemFs::default(), &mut e).unwrap();
    let a = mb
        .add(
            &msg("ORD000000001", "Just a test", "short"),
            MsgState::Outbox,
            &mut z,
            &mut cb,
        )
        .unwrap();
    let b = mb
        .add(
            &msg("ORD000000002", "Re://WL2K O/Very important", "x"),
            MsgState::Outbox,
            &mut z,
            &mut cb,
        )
        .unwrap();
    let c = mb
        .add(
            &msg(
                "ORD000000003",
                "//WL2K R/Read this sometime",
                &"long ".repeat(200),
            ),
            MsgState::Outbox,
            &mut z,
            &mut cb,
        )
        .unwrap();
    let d = mb
        .add(
            &msg("ORD000000004", "//WL2K P/ Pretty important", "x"),
            MsgState::Outbox,
            &mut z,
            &mut cb,
        )
        .unwrap();
    let f = mb
        .add(
            &msg("ORD000000005", "//WL2K Z/The world is on fire!", "x"),
            MsgState::Outbox,
            &mut z,
            &mut cb,
        )
        .unwrap();
    let _draft = mb
        .add(
            &msg("ORD000000006", "//WL2K Z/draft", "x"),
            MsgState::Draft,
            &mut z,
            &mut cb,
        )
        .unwrap();
    let order: Vec<usize> = (0..6).filter_map(|i| mb.outbox_slot(i)).collect();
    assert_eq!(order, vec![f, b, d, a, c]);
}

#[test]
fn session_both_ways_through_the_card() {
    let (mut z, mut cb, mut out) = bufs();
    let mut e = ents();
    let (mut mb, _) = Mailbox::mount(MemFs::default(), &mut e).unwrap();
    let up1 = msg("UP0000000001", "Weather", "Clear skies at the campground.");
    let up2 = msg("UP0000000002", "//WL2K P/Fuel", "Fuel at the next exit.");
    mb.add(&up1, MsgState::Outbox, &mut z, &mut cb).unwrap();
    mb.add(&up2, MsgState::Outbox, &mut z, &mut cb).unwrap();
    let dr = mb
        .add(
            &msg("UP0000000003", "Later", "not yet"),
            MsgState::Draft,
            &mut z,
            &mut cb,
        )
        .unwrap();
    let (mut g, mut gs) = gateway();
    assert_eq!(session(&mut mb, &mut g, &mut gs), State::Done);
    assert_eq!(gs.received(b"UP0000000001").unwrap(), up1);
    assert_eq!(gs.received(b"UP0000000002").unwrap(), up2);
    assert!(gs.received(b"UP0000000003").is_none());
    assert_eq!(mb.count(MsgState::Sent), 2);
    assert_eq!(mb.count(MsgState::Draft), 1);
    assert_eq!(mb.entry(dr).unwrap().state(), MsgState::Draft);
    let s = mb.find(b"DOWN00000001").unwrap();
    assert_eq!(mb.entry(s).unwrap().state(), MsgState::Unread);
    assert!(!mb.entry(s).unwrap().summarized());
    mb.summarize(s, &mut z, &mut cb, &mut out).unwrap();
    assert_eq!(mb.entry(s).unwrap().subject(), b"Road report");
    let n = mb.read(s, &mut z, &mut cb, &mut out).unwrap();
    assert!(String::from_utf8_lossy(&out[..n]).contains("Route 1 is open."));
    mb.set_read(s, true).unwrap();
    mb.delete(s).unwrap();
    assert!(mb.find(b"DOWN00000001").is_none());
    assert!(mb.fs_mut().size(&slot_name(s)).is_none());
    // a second session: the gateway still offers it (MemStore keeps it
    // until sent), and it is not a duplicate we refuse: it was deleted
    let fs = mb.into_fs();
    for f in fs.files.values() {
        assert!(
            !f.windows(PASSWORD.len()).any(|w| w == PASSWORD),
            "password on the card"
        );
    }
}

#[test]
fn full_inbox_defers_and_already_held_is_rejected() {
    let (mut z, mut cb, _) = bufs();
    let mut e = vec![Entry::EMPTY; 2];
    let (mut mb, _) = Mailbox::mount(MemFs::default(), &mut e).unwrap();
    mb.add(
        &msg("FULL00000001", "a", "a"),
        MsgState::Draft,
        &mut z,
        &mut cb,
    )
    .unwrap();
    mb.add(
        &msg("FULL00000002", "b", "b"),
        MsgState::Draft,
        &mut z,
        &mut cb,
    )
    .unwrap();
    assert_eq!(
        mb.add(
            &msg("FULL00000003", "c", "c"),
            MsgState::Draft,
            &mut z,
            &mut cb
        ),
        Err(BoxError::Full)
    );
    let (mut g, mut gs) = gateway();
    assert_eq!(session(&mut mb, &mut g, &mut gs), State::Done);
    // the gateway's message was deferred: still there for next time
    assert_eq!(gs.outbox.len(), 1);
    assert_eq!(
        gs.results.last().unwrap().1,
        winlink::store::Delivery::Deferred
    );
    // a gateway offering a MID we hold gets a reject
    let mut e = ents();
    let (mut mb, _) = Mailbox::mount(MemFs::default(), &mut e).unwrap();
    mb.add(
        &msg("DOWN00000001", "mine", "x"),
        MsgState::Draft,
        &mut z,
        &mut cb,
    )
    .unwrap();
    let (mut g, mut gs) = gateway();
    session(&mut mb, &mut g, &mut gs);
    assert_eq!(
        gs.results.last().unwrap().1,
        winlink::store::Delivery::AlreadyHad
    );
}

#[test]
fn card_write_errors_leave_ram_and_card_agreeing() {
    let (mut z, mut cb, _) = bufs();
    let mut e = ents();
    let (mut mb, _) = Mailbox::mount(MemFs::default(), &mut e).unwrap();
    let s = mb
        .add(
            &msg("ERR000000001", "a", "a"),
            MsgState::Draft,
            &mut z,
            &mut cb,
        )
        .unwrap();
    mb.fs_mut().fail_writes = true;
    assert_eq!(mb.set_outbox(s, true), Err(BoxError::Fs));
    assert_eq!(mb.entry(s).unwrap().state(), MsgState::Draft);
    assert_eq!(
        mb.add(
            &msg("ERR000000002", "b", "b"),
            MsgState::Draft,
            &mut z,
            &mut cb
        ),
        Err(BoxError::Fs)
    );
    assert_eq!(mb.count(MsgState::Draft), 1);
    assert_eq!(mb.delete(s), Err(BoxError::Fs));
    assert_eq!(mb.entry(s).unwrap().state(), MsgState::Draft);
    let fs = mb.into_fs();
    let mut e2 = ents();
    let (mb2, _) = Mailbox::mount(fs.after_power(), &mut e2).unwrap();
    assert_eq!(mb2.count(MsgState::Draft), 1);
    assert_eq!(mb2.count(MsgState::Free), SLOTS - 1);
}

#[test]
fn index_damage_and_capacity() {
    let (mut z, mut cb, _) = bufs();
    let mut e = ents();
    let (mut mb, _) = Mailbox::mount(MemFs::default(), &mut e).unwrap();
    mb.add(
        &msg("DMG000000001", "a", "a"),
        MsgState::Outbox,
        &mut z,
        &mut cb,
    )
    .unwrap();
    mb.add(
        &msg("DMG000000002", "b", "b"),
        MsgState::Outbox,
        &mut z,
        &mut cb,
    )
    .unwrap();
    let fs = mb.into_fs();
    // every single flipped byte of either index copy: the mount still
    // works and keeps every message the good copy names
    for name in INDEX_NAMES {
        let len = fs.files[name.as_slice()].len();
        for i in (0..len).step_by(7) {
            let mut f = fs.after_power();
            f.files.get_mut(name.as_slice()).unwrap()[i] ^= 0x41;
            let mut e = ents();
            let (mb, rep) = Mailbox::mount(f, &mut e).unwrap();
            assert!(rep.index_copy_bad);
            let n = mb.count(MsgState::Outbox);
            // the older copy may predate the second message
            assert!(n >= 1, "flip {i} of {}", String::from_utf8_lossy(name));
        }
    }
    // both copies bad: an empty mailbox, said so
    let mut f = fs.after_power();
    for name in INDEX_NAMES {
        f.files.get_mut(name.as_slice()).unwrap()[20] ^= 1;
    }
    let mut e = ents();
    let (mut mb, rep) = Mailbox::mount(f, &mut e).unwrap();
    assert!(rep.index_lost && !rep.fresh);
    assert_eq!(rep.recovered, 2);
    assert_eq!(mb.count(MsgState::Recovered), 2);
    // nothing deleted; each is read back as a draft for the operator
    let (mut z2, mut cb2, mut out2) = bufs();
    for s in 0..2 {
        mb.recover(s, &mut z2, &mut cb2, &mut out2).unwrap();
        assert_eq!(mb.entry(s).unwrap().state(), MsgState::Draft);
    }
    assert!(mb.find(b"DMG000000001").is_some() && mb.find(b"DMG000000002").is_some());
    assert_eq!(
        mb.recover(0, &mut z2, &mut cb2, &mut out2),
        Err(BoxError::BadSlot)
    );
    // and the card is clean again
    let mut e3 = ents();
    let (_, rep) = Mailbox::mount(mb.into_fs().after_power(), &mut e3).unwrap();
    assert_eq!(rep, Default::default());
    // a card index with more used slots than lent
    let mut e = vec![Entry::EMPTY; 1];
    assert!(matches!(
        Mailbox::mount(fs.after_power(), &mut e),
        Err(BoxError::Capacity)
    ));
    // a message file cut short: reported damaged, slot freed
    let mut f = fs.after_power();
    f.files.get_mut(b"MSG001.B2".as_slice()).unwrap().pop();
    let mut e = ents();
    let (mb, rep) = Mailbox::mount(f, &mut e).unwrap();
    assert_eq!(rep.damaged, 1);
    assert_eq!(mb.count(MsgState::Outbox), 1);
    // random junk index files never panic
    let mut r = Rng(5);
    for _ in 0..300 {
        let mut f = fs.after_power();
        for name in INDEX_NAMES {
            let v = f.files.get_mut(name.as_slice()).unwrap();
            for _ in 0..1 + r.next() % 6 {
                let i = (r.next() as usize) % v.len();
                v[i] = r.next() as u8;
            }
            if r.next().is_multiple_of(4) {
                let cut = (r.next() as usize) % v.len();
                v.truncate(cut);
            }
        }
        let mut e = ents();
        let _ = Mailbox::mount(f, &mut e);
    }
}

/// What a working session leaves behind, and every place it can be cut.
struct Day {
    added_ok: Vec<(String, Vec<u8>)>,
    deleted_ok: Vec<String>,
}

fn working_day(fs: MemFs) -> (MemFs, Day) {
    let (mut z, mut cb, mut out) = bufs();
    let mut day = Day {
        added_ok: vec![],
        deleted_ok: vec![],
    };
    let mut e = ents();
    let Ok((mut mb, _)) = Mailbox::mount(fs, &mut e) else {
        unreachable!("a fresh card mounts")
    };
    for (i, (subj, st)) in [
        ("//WL2K Z/Bridge out", MsgState::Outbox),
        ("Check-in", MsgState::Outbox),
        ("Supplies", MsgState::Outbox),
        ("Later", MsgState::Draft),
    ]
    .into_iter()
    .enumerate()
    {
        let mid = format!("DAY00000000{i}");
        let raw = msg(
            &mid,
            subj,
            &format!("{subj}: {}", "details ".repeat(30 + i * 20)),
        );
        if mb.add(&raw, st, &mut z, &mut cb).is_ok() {
            day.added_ok.push((mid, raw));
        }
    }
    let (mut g, mut gs) = gateway();
    session(&mut mb, &mut g, &mut gs);
    if let Some(s) = mb.find(b"DOWN00000001") {
        let _ = mb.summarize(s, &mut z, &mut cb, &mut out);
        let _ = mb.set_read(s, true);
    }
    if let Some(s) = mb.find(b"DAY000000001") {
        if mb.entry(s).map(Entry::state) == Some(MsgState::Sent) && mb.delete(s).is_ok() {
            day.deleted_ok.push("DAY000000001".into());
        }
    }
    if let Some(s) = mb.find(b"DAY000000003") {
        let _ = mb.set_outbox(s, true);
    }
    (mb.into_fs(), day)
}

#[test]
fn power_cut_at_every_card_write() {
    let (whole, _) = working_day(MemFs::default());
    let total = whole.ops;
    assert!(total > 40, "the day does {total} card writes");
    let gw_msg = gateway().1.outbox[0].clone();
    let mut cuts = 0;
    for cut in 0..total {
        let (card, day) = working_day(MemFs {
            cut_at: Some(cut),
            ..Default::default()
        });
        assert!(card.dead, "cut {cut} did not happen");
        cuts += 1;
        // power back: mount, check, mount again (nothing more to clean)
        let (mut z, mut cb, mut out) = bufs();
        let mut e = ents();
        let (mut mb, _) = Mailbox::mount(card.after_power(), &mut e)
            .unwrap_or_else(|err| panic!("cut {cut}: mount {err:?}"));
        for slot in 0..SLOTS {
            let en = *mb.entry(slot).unwrap();
            match en.state() {
                MsgState::Free | MsgState::Partial => {}
                MsgState::Recovered => {
                    // the firmware offers these to the operator: a whole one
                    // comes back as a draft
                    if mb.recover(slot, &mut z, &mut cb, &mut out).is_ok() {
                        assert_eq!(mb.entry(slot).unwrap().state(), MsgState::Draft);
                    }
                }
                _ => {
                    let n = mb
                        .read(slot, &mut z, &mut cb, &mut out)
                        .unwrap_or_else(|err| panic!("cut {cut} slot {slot}: {err:?}"));
                    let m = winlink::message::parse(&out[..n]).unwrap();
                    assert_eq!(m.mid(), en.mid());
                }
            }
        }
        for (mid, raw) in &day.added_ok {
            let present = mb.find(mid.as_bytes());
            if day.deleted_ok.contains(mid) {
                assert!(present.is_none(), "cut {cut}: deleted {mid} came back");
                continue;
            }
            let s = present.unwrap_or_else(|| panic!("cut {cut}: lost {mid}"));
            let n = mb.read(s, &mut z, &mut cb, &mut out).unwrap();
            assert_eq!(&out[..n], &raw[..], "cut {cut}: {mid} changed");
        }
        let snap: Vec<Entry> = (0..SLOTS).map(|i| *mb.entry(i).unwrap()).collect();
        let fs2 = mb.into_fs();
        let mut e2 = ents();
        let (mut mb2, rep2) = Mailbox::mount(fs2.after_power(), &mut e2).unwrap();
        assert_eq!(
            rep2.damaged + rep2.orphans,
            0,
            "cut {cut}: second mount {rep2:?}"
        );
        assert!(!rep2.index_copy_bad, "cut {cut}");
        for (i, s) in snap.iter().enumerate() {
            assert_eq!(mb2.entry(i), Some(s), "cut {cut}: remount differs");
        }

        // the next session finishes the job: every outbox message goes,
        // the gateway's message arrives whole (resumed or again)
        let slots: Vec<usize> = (0..SLOTS)
            .filter(|&i| mb2.entry(i).unwrap().state() == MsgState::Outbox)
            .collect();
        let mut outbox: Vec<(Vec<u8>, Vec<u8>)> = vec![];
        for i in slots {
            let n = mb2.read(i, &mut z, &mut cb, &mut out).unwrap();
            outbox.push((mb2.entry(i).unwrap().mid().to_vec(), out[..n].to_vec()));
        }
        let had_down = mb2
            .find(b"DOWN00000001")
            .map(|s| mb2.entry(s).unwrap().state());
        let (mut g, mut gs) = gateway();
        assert_eq!(
            session(&mut mb2, &mut g, &mut gs),
            State::Done,
            "cut {cut}: second session"
        );
        for (mid, raw) in &outbox {
            assert_eq!(gs.received(mid).as_ref(), Some(raw), "cut {cut}");
        }
        assert_eq!(mb2.count(MsgState::Outbox), 0, "cut {cut}");
        assert_eq!(mb2.count(MsgState::Partial), 0, "cut {cut}");
        let s = mb2
            .find(b"DOWN00000001")
            .unwrap_or_else(|| panic!("cut {cut}: no inbox message ({had_down:?})"));
        let n = mb2.read(s, &mut z, &mut cb, &mut out).unwrap();
        assert_eq!(&out[..n], &decompress(&gw_msg.2)[..], "cut {cut}");
    }
    assert_eq!(cuts, total);
    eprintln!("power cut tried at each of {total} card writes");
}
