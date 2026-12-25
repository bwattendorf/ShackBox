# cloud/aprs-msg: APRS messages, acks, bulletins, inbox and outbox

Branch `cloud/aprs-msg` (Bruce, 2026-12-20). Library and C glue only:
nothing in `firmware/`, nothing transmits. PC-tested only; never on a
radio, never against another vendor's station or software.

> **2026-12-24 (beta.4 session), added on the same branch:** conversation
> **threads per correspondent** over the existing message store, and the
> **APRS map page's message panel** (`web/`, mock data only). See the
> "Threads" and "Web message panel" sections at the end; the base below is
> unchanged.

## Built

- `crates/aprs/src/msg.rs`: parse and build the `:` data type.
  - Addressee: 9 characters, space padded; built in upper case (AX.25
    callsigns are), received ones compared without regard to case.
  - Text: 1..67 printable characters; building refuses `|`, `~`, `{` in
    messages and `|`, `~` in bulletins (`BuildError::Forbidden(c)`), and
    anything outside 0x20..0x7E. Received text over 67 is kept cut to 67.
  - Message number `{` + 1..5 letters/digits, case kept exactly. Anything
    after the last `{` that is not a well-formed number field stays text.
  - `ack`/`rej` + number. Text that merely starts with "ack" ("acknowledged")
    stays a message.
  - Reply-acks (APRS 1.1): `{MM}` (capable, nothing to ack), `{MM}AA`, and
    acks `ackMM}AA` (the received field echoed). `Reply::{None,Capable,Ack}`.
  - Bulletins `BLN0`..`BLN9`, group bulletins `BLNn` + up to 5 characters,
    announcements `BLNA`..`BLNZ`, `NWS-xxxxx` (the trailing `{...}` stays in
    the text: a reference, not a number), telemetry `PARM.` `UNIT.` `EQNS.`
    `BITS.` (classified, not shown).
  - Trailing CR/LF stripped. `parse` never panics (fuzzed).
- `crates/aprs/src/msgbox.rs`: `MsgBox`, fixed size, no allocation:
  inbox 16, outbox 8 (messages, bulletins, announcements), board 8
  (bulletins/announcements/NWS heard), 32 remembered messages for
  duplicate suppression, 8 acks waiting. **5204 bytes** on the Cortex-A9
  (4916 on the PC), all zero when new, so the static sits in `.bss`.
  - Outbox states: Queued, Waiting, Acked, Rejected, GaveUp, Cancelled, Done.
  - Message numbers: two base-36 characters `01`..`ZZ` (1..1295), wrapping
    to `01`, skipping any number still in the outbox. Two characters keep
    `{MM}AA` within the 5 characters old software reads after `{` (the
    reason the reply-ack scheme uses short numbers). `set_next_number` /
    `last_number` let the firmware keep the counter on the card.
  - Retries (spec ch. 2 "decay" pattern; numbers are our choice, on
    `Config`, refused outside limits, never under 30 s): 30, 60, 120, 240,
    480 s, then every 480 s; give up 480 s after the 7th send (~31 min).
    Ack, rej or a reply-ack (`{MM}AA` with AA ours) stops it at once; a rej
    reports Rejected; a late ack after give-up still marks it Acked.
  - Duplicates: kept 1 hour (longer than the whole retry span; the config
    refuses a shorter window). A copy is shown once; a numbered copy to us
    is acked again (spec: ack each copy), acks to the copies at least 30 s
    apart (queued for later, not dropped). After the window the same
    number counts as new (spec silent; numbers wrap). Unnumbered messages
    dedup by text and are never acked. ALL/QST/CQ: read, never acked.
  - Inbox full: the oldest READ message is dropped; if all are unread a
    numbered message to us gets a `rej` (and its retries get `rej` again),
    others are dropped. Never a crash.
  - Bulletins every 20 min ×12 (4 h), announcements every 4 h ×12 (2 days)
    (spec: "a few times an hour for a few hours" / "much less often,
    perhaps several days"). Never acked; received ones replace the same
    station's same line; board full drops oldest read, else oldest.
  - Our own frames heard back via a digipeater are ignored.
- `crates/shackbox-ffi`: `sbx_aprs_msg_*` (`include/shackbox_aprsmsg.h`,
  `src/aprsmsg_if.rs`), integers and pointers only (in the abi_guard
  list), struct layouts checked on both sides (87/92/96 bytes). Plus
  `sbx_aprs_send_info(info, len)` in `shackbox_aprs.h`: queue a ready info
  field as a UI frame from your call over your path (like
  `sbx_aprs_send_message`, it only queues on the modem).

## API order for the firmware, and where tx_guard sits

```
sbx_aprs_msg_init(my_call);                         /* at start, and on a call change */
sbx_aprs_msg_set_next_number(saved + 1);            /* optional, from the card */
on each frame heard (sbx_aprs_on_frame callback):
    sbx_aprs_msg_rx_tnc2(tnc2, len, now_ms, &slot); /* NEW -> beep/show; ACKED etc. -> update screen */
about once a second, in the APRS task:
    n = sbx_aprs_msg_tick(now_ms, info, sizeof info, &token);
    if (n > 0) {
        if (radio_tx_ask(<APRS message source>) allowed      /* tx_guard: Transmit ON, 1 % cap,
                                                                SWR trip, watchdog, its limits */
            && sbx_aprs_send_info(info, n) == 0)
            sbx_aprs_msg_sent(token, now_ms);
        else
            sbx_aprs_msg_refused(token, now_ms);              /* again in 15 s, not counted */
    }
operator: sbx_aprs_msg_send(to, text, now) / _bulletin / _announce / _cancel;
screens: _in_newest/_in_get/_in_read/_in_delete, _out_get, _post_get, _unread.
```

Retries and acks are automatic transmissions: in tx_guard they belong
with the other automatic sources (the Auto TX watchdog applies; acks are
replies the operator did not touch for). That decision and the tx_guard
source name are for the firmware session and Bruce.

## Tested (all on a PC)

- `crates/aprs/tests/msg.rs` (18): every spec example (ch. 13-14) parsed;
  padding and case; every byte 0..255 against the forbidden set, for
  messages and bulletins; length and number edges; reply-ack forms;
  malformed fields and number fields (never a panic); 5000 random round
  trips; 200 000 mutated inputs fuzzed.
- `crates/aprs/tests/msgbox.rs` (27): retry intervals by relations (each
  >= the last, >= 30 s, reaching the cap, given up after N and only after
  the last wait); ack, wrong-station ack, rej, reply-ack, an ack's reply
  field not settling our same-numbered message; lost ack then late ack
  (also after give-up); incoming acked and shown once with acks >= 30 s
  apart; unnumbered; after the dedup window; groups; own echo; full inbox
  (oldest read dropped, then rej), full outbox, full ack queue; number wrap
  skipping numbers in use; refused transmit not counted; stale tokens;
  bulletin and announcement schedules; board full; clock wrap; 100 000
  mutated packets fuzzed through receive + tick.
- `crates/aprs/tests/msg_modem.rs` (3): two stations, 4 messages each way,
  every frame through the real AFSK 1200 modulator, a noisy ideal
  discriminator, demodulator, HDLC and AX.25, with random whole-frame loss:
  0 % (8/8 acked, no duplicates), 30 % (6 seeds), 50 % (10 seeds). Each
  message is shown at most once, and exactly once whenever its sender got
  an ack (and always at 0-30 %); every sender ends Acked or GaveUp; the
  50 % runs produced duplicates that were suppressed. The 50 % run found a
  real bug (an ack's `}AA` was taken as an ack of our message AA), fixed.
- C: `crates/shackbox-ffi/c/test_aprsmsg.c` (send/tick/sent/refused/ack,
  incoming + ack + duplicate + ack spacing, bulletins, telemetry, not for
  us, own echo, outbox full, small buffer, number counter).

## Checks run (2026-12-20)

- `cargo test --workspace --release`: 2050 passed, 0 failed, 31 ignored
  (the ignored ones are the existing real-recording tests).
- `cargo clippy --workspace --all-targets -- -D warnings`: clean.
- `cargo build --release -p shackbox-ffi --target armv7a-none-eabihf`: ok.
  RAM against master d6e7714 (llvm-size of the static library): `.data`
  +0, `.bss` +5204 bytes (`aprsmsg_if::MB`, symbol type `b`); `.text`
  +41 622 bytes in the archive before the firmware's link drops unused code
  (not measured after linking).
- `make test` in `crates/shackbox-ffi/c` (all C tests, with an Open705
  develop clone for `modes.h`): exit 0, `test_aprsmsg: ok`.

## Not done

- Nothing in the firmware: no APRS message screen, no `on_frame` hook, no
  tx_guard source, no card file for the counter. Nothing ran on a radio.
- Never tested against other APRS software or a real station; the
  reply-ack interplay with old software is from the document only.
- Multi-line NTS radiograms, OBJECT/ITEM-in-message (APRS 1.2 proposals),
  UTF-8 text (1.2 proposal; we send printable ASCII only), the AA:
  auto-answer convention (1.1) and third-party (`}`) packets: not built.
- Telemetry definitions are recognised, not stored or applied.
- Messages addressed to us with a different SSID are not ours (exact
  call-SSID match, `-0` = no SSID).
- `.text` size after the firmware link and the time per tick on the ARM
  are not measured.

## Threads (conversation view, 2026-12-24)

Added to `crates/aprs/src/msgbox.rs` (no new state, nothing transmits):
a direct-message conversation view, keyed by the other station's exact
callsign-SSID.

- `thread_count()`, `thread_call(n)`: the correspondents who have a direct
  thread, newest activity first (by the newest shared `seq`); `n`-th call.
- `thread_len(who)`, `thread_item(who, i)`: a thread's messages, its inbox
  and outbox entries merged and ordered oldest first by `seq` (the one
  monotonic counter both tables share). `ThreadItem` carries the text,
  number, direction (`outgoing`), the inbox/outbox `slot`, the arrival
  time (`at`, incoming only), `unread` (incoming), and `state`/`tries`
  (outgoing; `state` is `None` for incoming).
- `thread_unread(who)`, `thread_mark_read(who)`.
- Left out of threads: bulletins, announcements, NWS and the ALL/QST/CQ
  group messages (broadcasts, not a 1:1 conversation).
- Computed on demand with fixed stack arrays (`THREADS_MAX = INBOX +
  OUTBOX`); allocation-free; no change to the static's size.

C interface (`sbx_aprs_msg_thread_*` in `shackbox_aprsmsg.h`,
`aprsmsg_if.rs`): count, `thread_call` (into a caller buffer, refused if
too small), `thread_len`, `thread_unread`, `thread_get`
(`sbx_aprs_msg_thread`, **84 bytes**, ints/pointers only, in the
abi_guard list), `thread_mark_read`.

Tested: `crates/aprs/tests/thread.rs` (7) — empty box; a thread merging
both directions oldest-first with the right direction, times and states;
newest-activity-first across two correspondents and a new word moving one
to the front; bulletins/announcements/group messages excluded; per-thread
unread and mark-read; the `slot` pointing back at the real inbox/outbox
entry; never more than `THREADS_MAX` correspondents under 40 senders. The
C `test_aprsmsg.c` has a thread block and the 84-byte static assert.

## Web message panel (2026-12-24)

- `web/aprsmsg.js`: the browser twin of `msg.rs` + the thread grouping.
  `parseInfo(info)` parses the `:` field (message / ack / rej / bulletin /
  announcement / NWS / telemetry, with the reply-ack forms) and returns
  `null`, never throwing, for anything malformed. `buildThreads(records,
  me)` groups direct messages per correspondent, newest first, each
  thread oldest first; bulletins, announcements and ALL/QST/CQ are left
  out, as in the library. Dual export (browser global / node `require`),
  no framework, no outside request.
- `web/aprsmap.html`: a **Msgs** button opens a panel over the map — a
  thread list (callsign, unread count, last line) and a chat view (in/out
  bubbles with the number, state and age). It reads `/aprs/messages.json`
  (`{ "messages": [ { src, info, at, outgoing, state, unread } ] }`) if the
  radio serves one; offline it shows a built-in mock conversation. The
  panel only shows messages — it never sends (no reply box).
- Tested: `node web/test/aprsmsg.test.js` (parse of every spec form, the
  reply-ack forms, "acknowledged" staying a message, malformed fields ->
  `null`; thread grouping, ordering, per-thread unread, and the
  exclusions). The page was opened in headless Chromium: the Msgs button
  shows two threads from the mock data and the chat view renders the
  in/out bubbles, no page errors.
- Not done: the firmware endpoint that would feed `/aprs/messages.json`
  (library-only session), a reply/compose box (sending stays the library's
  `send`, through tx_guard in the firmware), and any real APRS traffic.
