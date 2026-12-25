# cloud/fuzz-beta4: fuzz the beta.4 parsers, and the MQTT client / "who heard me" C interface

Branch `cloud/fuzz-beta4`, from `b3-int` (2026-12-24/25 session). Test,
library and C-glue only: nothing in `firmware/`, `site/` or `CLAUDE.md`,
nothing transmits or keys a radio. All PC-tested; nothing ran on a radio.
Made-up and random test data only; no personal email or call-specific
secrets.

## Merged in first

Merged into this branch before fuzzing (both library/web/docs only):

- `origin/cloud/psk-snr-mqtt`: the new `crates/mqtt` (an MQTT 3.1.1
  subscriber protocol: packets + a client state machine), `crates/heardmap`
  `mqtt.rs` (the PSKReporter MQTT spot parser and topic builder), and the
  PSKReporter SNR-without-IMD template. Merged clean.
- `origin/cloud/aprs-msg`: `crates/aprs` `msgbox.rs` (APRS messaging:
  inbox/outbox/threads), its `shackbox-ffi` glue, and the web map message
  panel. Merged clean.

After the merge, each crate's own tests pass: `cargo test -p mqtt -p
heardmap -p pskreport -p aprs --release` (mqtt 13+ / heardmap / pskreport
13 / aprs all green).

## Fuzz tests added (crates/fuzzkit)

New `fuzzkit` harness tests (seeded mutation of valid samples, bounded
time, a replayable seed on any panic or hang). New dev-deps added to
`crates/fuzzkit/Cargo.toml`: `mqtt`, `heardmap`, `netfinder`, `js8`,
`codeplug`, `chirp`.

- `tests/mqtt.rs` — the MQTT protocol (`crates/mqtt`) and the "who heard
  me" spot parsers (`crates/heardmap`):
  - `mqtt_decode`: `packet::decode` on mutated and random packet streams;
    checks each decode consumes >= 1 byte and never runs past the buffer.
  - `mqtt_client`: the `Client` state machine driven with random received
    streams and service/socket calls (a loop would trip the hang timer).
  - `mqtt_encode`: the CONNECT/SUBSCRIBE/UNSUBSCRIBE/PUBLISH encoders on
    fuzzed strings into buffers of every size (0 up).
  - `heardmap_mqtt`: `heardmap::mqtt::parse` with the topic and payload
    each independently fuzzed, plus `subscribe_topic` into every buffer
    size; checks the collector never overruns its 8-slot buffer.
  - `heardmap_rows`: `psk::parse`, `wspr::parse`, `jsonrow::object/parse_*`.
- `tests/js8.rs` (`crates/js8`): the frame codec (`code::check`,
  `payload`, `codeword`, `failed_checks`, `crc12`, `tones`), the message
  unpacker/renderer (`unpack_nodict`, `render` into a bounded `Text`), the
  message packers, the varicode callsign/grid/alphanumeric packers and
  command tables, the JSC dictionary reader (`Dict::open`, `word`,
  `lookup`), the JSC bit decoder (`decode_bits`, `decompress`, `compress`),
  and the piece assembler.
- `tests/netfinder.rs` (`crates/netfinder`): the CSV importer whole and
  fed in odd chunks, the field parsers (`parse_mhz/mode/days/time/zone`),
  the write-then-re-import round trip, and the schedule maths
  (`next_start`, `on_at`, `on_now`, `upcoming`, `events`, `next_event_at`)
  with fuzzed clocks (including i64 extremes) and a fuzzed radio zone (a
  loop would trip the hang timer).
- `tests/aprsmsg.rs` (`crates/aprs` msg + msgbox): the `:` message-field
  parser, the message/ack builders into every buffer size, and the
  inbox/outbox/threads state machine driven with random source calls, info
  fields, clocks and tokens; checks nothing is placed past the fixed boxes
  and the thread accessors never report a slot they cannot return.
- `tests/codeplug.rs` (`crates/codeplug`): the binary `CODEPLUG.BIN`
  reader read a block at a time (a valid file built with
  `compile::compile`, then mutated; also read through a source that cuts
  short after a fuzzed offset, for the read-error paths), with every
  accessor called on fuzzed indices/ids/calls/positions; the CSV
  tokenizer; the five-file `load`; and every importer (CHIRP, Icom
  repeater/memory, AnyTone, GD-77, DVRef, the people/destinations
  directory).

Run (default budget): `cargo test -p fuzzkit --release`. A long run, e.g.
`FUZZ_SECS=60 FUZZ_CASES=200000000 cargo test -p fuzzkit --release --test
codeplug`.

### Result

All 23 new fuzz tests pass. A longer campaign (about 25 s per test, and
60 s each on `mqtt_decode` and the codeplug reader queries — millions of
cases) found **no panic, hang or out-of-bounds read** in any of mqtt,
heardmap, js8, netfinder, codeplug or aprs messaging. No fixes were
needed, so no saved failing case: the parsers already refuse junk cleanly.

## C interface added (crates/shackbox-ffi)

The merged work left two pieces with no C interface. Both added here,
integers and pointers only, no float across the boundary; **no network
code** (the firmware owns the socket).

- The MQTT subscriber (`crates/mqtt`): new `src/mqtt_if.rs` and
  `include/shackbox_mqtt.h`. One subscriber in a module static, driven from
  the Wi-Fi task: `sbx_mqtt_init/start/socket_opened/socket_closed`,
  `sbx_mqtt_service` (returns an action — OPEN / SEND / CLOSE / WAIT — and
  its argument), `sbx_mqtt_received` (feeds bytes, hands each PUBLISH back
  through a callback, returns bytes consumed or a stream error),
  `sbx_mqtt_is_ready/is_connected`, and the broker host/ports. The client
  id and topic are copied into the module's static buffers (rejected if not
  UTF-8 or too long).
- The "who heard me" MQTT parser (`crates/heardmap`): added to
  `src/heard_if.rs` and `include/shackbox_heard.h`:
  `sbx_heard_mqtt_topic` (build the `pskr/filter/v2/+/+/CALL/#` subscribe
  topic) and `sbx_heard_parse_mqtt` (parse one MQTT spot's topic+payload
  into map spots, as `sbx_heard_parse_psk` parses a whole XML answer).

### C test

New `c/test_mqtt.c` (added to `c/Makefile`): drives the subscriber the way
the firmware would — init, OPEN, CONNECT, a hand-built CONNACK, SUBSCRIBE
(packet id read back from the bytes), SUBACK to READY, then a PUBLISH
carrying a made-up who-heard-me spot that fires the callback and is parsed
into one spot; two packets back to back; a partial packet (consumes
nothing, asks for more); a server-only packet type (a stream error); NULL
arguments refused; and the topic builder and spot parser on good and
garbage input. `make -C crates/shackbox-ffi/c test_mqtt` prints `ok mqtt`;
`test_heard` still prints `ok heard`. The 208 `shackbox-ffi` Rust unit
tests pass, and `cargo clippy` is clean on the touched crates.

## Not done / notes

- rustfmt: `b3-int` is not fully `cargo fmt`-clean under the pinned
  rustfmt 1.9.0 (many pre-existing `js8`/`mqtt`/`shackbox-ffi` files
  already differ), so the whole workspace was **not** reformatted; only the
  five new `fuzzkit` test files were run through `rustfmt`.
- These fuzz tests guard against panics, hangs and out-of-bounds reads on
  the host. They do not prove the firmware's own `Source`/`BlockRead`
  implementations (the real SD-card readers) behave on the ARM; that stays
  for the radio.
