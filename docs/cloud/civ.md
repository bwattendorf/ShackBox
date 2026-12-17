# cloud/civ: Icom CI-V (radio side)

Built by a cloud session on 2026-12-17 with no radio. PC-tested only.
Not merged into master; Bruce's local session reviews and merges.

## What was built

- `crates/civ` (no_std, no allocation, no dependencies):
  - `frame`: frames `FE FE to from cmd [sub] [data] FD`, OK `FB`, NG
    `FA`; a byte-at-a-time parser (extra preamble bytes accepted, a new
    preamble mid-frame restarts, `FC` jammer drops the frame and is
    reported as a collision, short/overlong frames reported as junk,
    payload up to 80 bytes); `EchoCheck` compares the one-wire bus echo
    against the frame just sent and reports a collision on the first
    wrong byte or a jammer.
  - `bcd`: 5-byte frequency (least significant first), 2-byte levels and
    memory numbers (most significant first), bad digits refused.
  - `command`: decode to a `Command`, and `TABLE` listing every handled
    and every refused command. Handled: 03/04 read frequency/mode, 05/06
    set, 19 00 ID, 1C 00 TX/RX status (read only), 25/26 selected and
    unselected VFO frequency and mode/data/filter, 1A 06 data mode,
    14 0A RF POWER, 15 02 S-meter, 1A 00 memory read/write/clear, and
    (added later the same day) 07 00/01/A0/B0 VFO A, B, A=B, exchange
    and 0F split read and set (00/01; the duplex codes are answered NG).
  - `mem`: the IC-705 `1A 00` 68-byte memory record; frequency, mode,
    filter, data and name interpreted, tone/DTCS/offset/D-STAR bytes kept
    as received so a read-modify-write keeps them.
  - `responder`: a `Radio` trait and a `Responder`/`Station` (parser,
    responder, 512-byte output queue; `Station` is 664 bytes). Frames for
    other addresses, from address 00 and our own echo are ignored.
    Transceive frames (00/01 to address 00) can be queued.
  - `model`: a model radio for tests, holding the protected settings.
- **Safety, by construction**: the `Radio` trait has no method that keys
  the radio or changes the transmit switch, power cap or band limits.
  These are always answered NG without calling the radio: PTT set
  (1C 00 xx), tuner (1C 01 xx), CW send (17), voice send (28), VOX
  (16 46 xx), TX power setting (24 00 xx), user TX band edges (1E 03),
  every setting write (1A 05 ...), DV data send (22 00). Everything not
  in the table is NG too (default deny). RF POWER writes go to the radio,
  which must clamp them to Max transmit power as it does the knob.
- `crates/shackbox-ffi`: `src/civ_if.rs`, `include/shackbox_civ.h`
  (`sbx_civ_init/set_ops/push/read/transceive_freq/transceive_mode/
  counts`; the radio is a table of C callbacks, any may be NULL),
  `c/test_civ.c`. Integers and pointers only; `abi_guard` covers both
  files.

## Tests that ran (all pass)

- `cargo test --workspace --release` (after merging tonight's master):
  128 test binaries, 787 passed, 0 failed, 21 ignored (other crates'
  real-recording tests); 27 in `crates/civ/tests/civ.rs`.
- `cargo clippy --workspace --all-targets`: no warnings.
- `cargo build --release -p shackbox-ffi --target armv7a-none-eabihf`: ok.
- `make -C crates/shackbox-ffi/c test` (with a clone of Open705 for
  `modes.h`): every C test passes, `test_civ` included (19 frames: read
  and set frequency and mode, PTT read and refused set, setting write and
  band-edge write refused, RF POWER 255 clamped by the callback to the
  cap, S-meter, memory blank/write/read back byte for byte/clear,
  VFO B, split on and read back, collision, own echo, transceive).

`crates/civ/tests/civ.rs`:
- BCD: known values (14.074, 145.5, 470 MHz; 0255), bad digits and
  lengths refused, 100 000 random frequencies and all 0..9999 round trip.
- Frames: layout matches the reference guide's example
  (`FE FE A4 E0 03 FD`), framing bytes refused in payloads; 20 000 random
  frames with noise before them parse back exactly; extra preamble,
  jammer mid-frame, short, overlong and restarted frames.
- Echo check: whole echo, every single changed byte, a jammer; two
  senders on a wired-AND bus: the loser sees the collision.
- Memory record: byte positions of group, channel, frequency, mode,
  offset, UR call and name; round trip; malformed records refused.
- Responder: reference example reply for 03; frequency/mode set and
  read, out-of-range and bad BCD refused; ID, 25/26, 1A 06, S-meter;
  RF POWER at 0..255 always ends at or below the cap and never moves
  the cap; memory write/read/clear, blank, no such group, unreceivable
  frequency; PTT read in RX and TX, set refused both ways (a CI-V "RX"
  does not unkey either).
- Protected settings: every refused command; all 10 000 `1A 05` codes
  with four kinds of values (40 000 writes) refused; every command byte
  x every sub byte x six data bytes (378 000 frames); 300 000 random
  frames and 2 000 000 random raw bytes: the transmit switch, power cap
  and band limits never change, the model never transmits, RF POWER
  never exceeds the cap.
- VFO and split: select B (03 then reads B), exchange, A=B, back to A;
  split read/set/read; duplex codes NG; a radio without VFO/split
  support answers NG; the protected settings unchanged.
- Streaming: the same replies whatever the chunk size (200 random
  splits); a full output queue drops whole frames (46 of 100 replies
  kept, 54 counted dropped); transceive frames; each `TABLE` row decodes
  as listed.

## Not done / not tested

- **Never tried against a real program (CHIRP, wfview, WSJT-X, hamlib)
  or a real radio.** CHIRP has no IC-705 driver at all; WSJT-X and
  wfview may use more commands than this (1A 05 reads, scope 27, power
  on/off 18, transceive 00/01 from the PC, duplex 0F 10-12, meters other
  than S); these are answered NG today. Testing against those programs as black boxes
  is the next step.
- The memory record positions and the 25/26 layouts are from a garbled
  text copy of Icom's guide and memory: check against the PDF.
- Band edges (02, 1E 00/01), memory mode select (08), duplex, levels
  other than RF POWER, meters other than S, transceive from the PC.
- No firmware wiring: needs the USB port to show a CI-V serial port next
  to the console (the firmware's job; not touched here). The firmware's
  `set_rf_power` callback must clamp to the cap; that is the firmware's
  code, not tested here.
