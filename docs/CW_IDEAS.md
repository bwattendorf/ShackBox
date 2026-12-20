# CW operating ideas for ShackBox's skimmer and CW page

Status: 2026-12-20, branch `cloud/cw-ideas`. Library parts built and
PC-tested in `crates/cwassist` (C interface `shackbox_cwassist.h`,
`sbx_cwa_*`). Nothing is in the firmware, and nothing has run on a radio.

## Where the ideas came from

Bruce's Ideas list item of 2026-12-20 (CLAUDE.md) points at a free
Windows CW program for the IC-705/905/9700 by IZ0JNY. It is GPL-3.0, so
its source was not opened. Only its public English user manual (the PDF
on its v1.6 release page) was read, as a feature survey. Everything below
is in our own words. Its name, wording, screens and layouts stay out of
ShackBox's code, UI, site and posts, and ShackBox's CW page is not a
copy of it.

The manual's main point for us is that the 705 sends only receive audio
over USB, with no IQ, so a PC program decodes only what is inside the
radio's CW filter (about 3 kHz). ShackBox has the same audio inside the
radio (the shared audio feed), and the same limit applies until the wide
IQ stream from VA3BPF's FPGA is usable.

## The safety rule for everything that sends

- Text from any helper goes to the keyer only through the firmware's
  `cw_key_send`, which asks `tx_guard`. Transmit is OFF by default and
  after a settings reset, Max TX power is capped at 1 %, and the SWR trip
  and watchdog apply.
- The operator presses SEND for each message. `crates/cwassist`'s contact
  helper hands out text only on `confirm(ticket)`, where the ticket
  belongs to the text that was on screen. Any change in between (a new
  call, a new setting, a step back) makes the ticket stale, and one press
  sends once.
- Nothing keys unattended. There is no timer, auto-repeat or "answer by
  itself". Decoded text only gives hints for the screen. It never moves a
  step, and it never becomes `{CALL}` unless the operator taps or types it.
- Alerts, the station list, the "next" key and the pile-up guess only
  inform or tune the receiver. Setting a split transmit frequency is the
  operator's choice, and sending still goes through `tx_guard`.

## The ideas

"PC" means it can be built and tested on the PC. "Radio" means it needs
the radio: the firmware page, real audio, or keying.

### 1. DX alert: tell me when a wanted station shows up

- **What:** the operator keeps a short list of wanted calls (a
  DXpedition, a friend). When the skimmer decodes one, the page flags it
  (a blinking row or marker, and a tap tunes to it). The flag stays while
  the station keeps being heard and stops after about two minutes of
  silence. A second kind of alert fires for any decoded call that would be
  a new one for the awards (by default a new DXCC entity).
- **Today:** `crates/skimmer` spots callsigns (confirmed twice, standing
  where calls stand). `crates/awards` answers "new one?"
  (`Awards::new_one`) from the operator's own prefix table.
- **Built:** `cwassist::alert`. It holds the wanted list (16 calls). It
  alerts once per run of sightings and again only after the quiet time.
  New-one alerts go through the `NewOne` hook (`AwardsCheck` wraps the
  award tracker and table, and `NoAwards` does nothing) with a choice of
  which `NEW_*` bits count. C: `sbx_cwa_want`, `sbx_cwa_heard`,
  `sbx_cwa_live`, `sbx_cwa_alert_mask`. The new-one bits are passed in
  from `sbx_awards_new_one`.
- **Missing:** the skimmer is not in the firmware yet (no CW skimmer page,
  and no skimmer on the radio's audio feed). Also missing are the
  wanted-list editor, the alert marker and its sound, and keeping the
  list on the card.
- **PC or radio:** logic PC (done). The page and real decodes need the
  radio.

### 2. The stations heard, ranked, with a "next" key

- **What:** a list of every CW station the skimmer has decoded: call,
  frequency, speed, strength, and whether it is wanted, new or already
  worked. A "next" key tunes to the next station in a chosen ranking:
  strongest first, newest first, or "unworked first" (wanted, then new
  ones, then not yet in the log on this band, then the rest). The key
  walks the list without repeating until every station has had a turn.
  A station that appears mid-walk comes up in its place. Stations not
  heard for ten minutes drop out.
- **Today:** the skimmer gives spots (offset, call, WPM, SNR) and
  per-channel text. The logbook and contest crates have dupe checks.
- **Built:** `cwassist::spots` (`SpotList<N>`: `heard`, `next`, `ranked`,
  `age`, `set_worked`, `restart`). `Heard::from_spot` converts a skimmer
  spot to a radio frequency with `Tuning` (dial, pitch, CW reverse).
  C: `sbx_cwa_heard`, `sbx_cwa_next`, `sbx_cwa_count`, `sbx_cwa_max_age`.
- **Missing:** the page and the tune-on-next. Filters are also missing:
  "only stations calling CQ" needs the skimmer to report why a call was
  sighted (after CQ or TEST), and "only new ones" is a simple filter on
  `new_bits`. "Worked on another band" is a third colour between new and
  dupe, and it is missing too.
- **PC or radio:** PC (ranking done). Tuning and the page need the radio.
  Tuning is receive only.

### 3. Hiding rows that are probably noise

- **What:** by default show only rows with a believable call or readable
  text. Hide scattered letters, runs of very short elements, a carrier
  read as repeating letters, and a beacon that repeats one block with no
  call. One switch shows everything for the weak ones.
- **Today:** the skimmer needs two sightings of a call in call position
  before spotting it, and the decoder has an SNR squelch.
- **Missing:** a per-channel "readability" score and the repeat and
  carrier filters. Not built.
- **PC or radio:** PC (synthetic audio and the real recordings in the
  ignored tests). Then check on real radio audio.

### 4. Pile-up: where is the DX listening?

- **What:** a DX working split listens somewhere up the band and often
  moves after each contact. The station that just got a report from the
  DX answers with its own report on the frequency the DX was listening
  on. So the skimmer hearing "599" or "5NN" away from the DX's own
  frequency marks the DX's listening spot. From the last few marks the
  page shows the previous mark, the last mark, the direction and step, and
  a guess for the next spot. It recognises listening in one place, moving
  up or down, and swinging back and forth.
- **Built:** `cwassist::pileup` (`report`, `guess`, `set_dx`; `is_report`
  and `has_report` for 599, 5NN, 59N and 5N9). The DX's own reports (on
  its frequency) are ignored. A caller repeating its report within 8 s
  counts once, and marks older than three minutes drop out.
  C: `sbx_cwa_pile_*`, `sbx_cwa_has_report`.
- **Missing:** wiring the skimmer channels' text into `has_report`, the
  page line, and the split. Setting VFO B and SPLIT and calling on the
  guessed frequency is transmit-side and goes through `tx_guard`. It
  waits for the CW bench checks. Only callers inside the passband are
  heard (keep the DX at the low edge of a wide filter).
- **PC or radio:** guess PC (done). Split and on-air use need the radio
  and Bruce.

### 5. Step-by-step contact helper with macros

- **What:** a contact is a short script: call CQ, give the report, sign
  off. Or answer a CQ, report, sign off. Or in a contest: CQ, the exchange
  with a serial number, thanks. The page shows the next message filled
  in. The operator presses SEND, and only then does it go to the keyer and
  the helper move one step. Back and skip are there for repeats and
  shortcuts. In a contest the serial number goes up only after the contact
  is logged. Cut numbers (5NN, T for 0) are a setting.
- **Today:** `crates/kmem` (keyer memories: `{MYCALL} {CALL} {RST} {NR}
  {NAME} ...`, cut numbers, prosigns as `<SK>`), the KEYER memories page
  (int14) sending through `cw_key_send`, and `crates/contest` (dupes,
  mults, rate, score, Cabrillo).
- **Built:** `cwassist::qso` (`QsoHelper`, `Script` with the Run, Answer
  and Contest defaults in our own wording). `prepare` changes nothing.
  `confirm(ticket)` sends once. Fields come only from `set_station`
  (my call, report, name, serial, cut) and `set_call` (a checked call). An
  empty or unknown field is an error, never half a message. `heard` gives
  screen hints only (my call, their call, a report, an ending).
  C: `sbx_cwa_qso_*`.
- **Missing:** the page (with SEND, BACK, SKIP and AGAIN keys) and logging
  at the end of the script (the page calls the logbook, then bumps the
  serial and calls `again`). Two more ideas are not built: speed marks
  inside a macro (a little faster for "TU"), and a one-key contest flow
  (the same key gives CQ, then the exchange, then thanks and log, still
  one press per message). Also missing: the KEYER SEND fix on the radio
  (the Fix item at the top of the Ideas list), which comes first.
- **PC or radio:** helper PC (done). Sending needs the radio, Transmit ON
  by the operator and the dummy load, with Bruce at the bench.

### 6. Weak-signal decoding check

- **What:** compare our decoder and skimmer with what an ear (or another
  decoder) reads, on real 705 audio: weak, fading, QRM, hand-sent.
- **Today:** `crates/cw` is measured on synthetic audio only (about 0.4 %
  wrong characters at 11 dB in 250 Hz, 4 % at 9 dB, 25 % at 7 dB). The
  skimmer was tested on synthetic audio and a few public recordings.
- **Missing:** recordings from the radio. Instant replay already saves a
  WAV (`SPEECH` held). Save a few minutes of a busy CW band to the card,
  then run them through ignored host tests, as the real-audio survey does.
  The other program uses a neural-network decoder (its manual credits an
  MIT-licensed web decoder by e04). That is a lead worth a separate look:
  check its licence file, model size and CPU against the Cortex-A9 and
  our RAM before reading any of it.
- **PC or radio:** recording needs the radio (receive only). Scoring is
  PC.

### 7. Smaller ideas noted

- **Tap a word to check it as a call:** validity plus country from the
  operator's prefix table (`awards::table`). Good for the CW page. PC.
- **Known-calls file:** highlight decoded calls found in a list of active
  calls on the card. The user brings the file. Ship none: the usual
  contest call lists have their own terms. PC.
- **Contest card:** QSOs, multipliers, last-hour rate and score are
  already in `crates/contest`, which the contest page (int13) uses. Check
  that the page shows all four.
- **Last minute of audio to a file for bug reports:** instant replay
  already does this.
- **Spots out to logging programs and DX-cluster spots on the scope:**
  over Wi-Fi, later (firmware and network; ties in with the log-sync PC
  companion).
- **Not for ShackBox:** transverter offsets (Bruce: no transverter
  support), PC driver and COM port setup (we are the radio).

## Part (1), the CI-V black-box test: what to measure

Not done here: it needs Bruce's radio and PC. CI-V never keys, and the PC
transmit path stays locked. Transmit stays OFF throughout.

1. With the other program connected over USB to the radio on **stock**
   firmware, capture the CI-V traffic (USB serial capture, or the
   program's own detailed log). Record every command it sends at start
   and while running, and the answers. Expect from its manual: radio and
   address discovery (it tries other addresses), mode set to CW, reads of
   keyer speed and CW pitch, frequency read and set, band changes, VFO B
   and SPLIT for its small split and pile-up split, transceive updates,
   and its keyer sending text (that last one must stay refused on
   ShackBox).
2. The same on **ShackBox** (CI-V over USB ON, Transmit OFF). Use the
   firmware's `civ` counters and the capture. For each command, note
   whether it answers OK, the value, or NG.
3. Table in docs/CIV.md: command, stock answer, ShackBox answer, what
   breaks in the program without it. Also note whether its audio decode
   works from ShackBox's USB audio (AF output, level).
4. Missing reads go into `crates/civ` with a test each (likely keyer
   speed and pitch, 1A 05 settings reads, 15 xx meters, 14 xx levels).
   Anything that writes a setting or keys stays refused (guard::RULES).
   Never send 1A D0..EF to a stock radio.
5. Note anything that differs between FPGA builds (stock vs VA3BPF's).
