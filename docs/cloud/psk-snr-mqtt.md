# cloud/psk-snr-mqtt

Branch `cloud/psk-snr-mqtt`, from `b3-int`. Library / tests / docs only
(no `firmware/`, `site/` or `CLAUDE.md`). Started 2026-12-24 from the
beta.4 cloud task: PSKReporter's granted SNR template, and an MQTT client
for the "who heard me" route PSKReporter's author recommended.

Background (CLAUDE.md "ANSWERED", Philip Gladstone, 2026-12-24): happy for
ShackBox to report; SNR without IMD = "a template that does not include
the IMD attribute"; who-heard-me = "connect to mqtt.pskreporter.info and
subscribe to all reports of your callsign". Features stay OFF by default;
the real server is used only after the test-port / radio checks the
firmware still has to do.

## Built

### SNR template without the IMD attribute (`crates/pskreport`)
- `Layout::Snr` / `Layout::SnrLoc` already encoded the page's SNR
  descriptor with the IMD attribute left out; this branch confirms that is
  what PSKReporter's author asked for and strengthens the coverage:
  - `tests/encode.rs::complete_snr_datagram_with_descriptors`: a whole SNR
    datagram byte for byte (header, receiver template, the `0x9995` SNR
    template, the receiver record and one SNR sender record), hand-derived
    from the format and matched against the encoder.
  - The existing `snr_descriptor_is_the_pages_without_imd` and
    `records_with_snr_and_locator` byte-exact tests stay.
- Comments (`encode.rs`, `report.rs`) and `docs/PROVENANCE.md` updated from
  "contact the author first" to the granted status. `set_snr_template`
  stays **OFF by default**; nothing about the pacing or the datagram bytes
  changed.

### MQTT 3.1.1 client crate (`crates/mqtt`, new)
- `packet.rs`: control-packet codec, QoS 0, written from the OASIS MQTT
  3.1.1 wire format. Encoders `connect`, `subscribe`, `unsubscribe`,
  `publish`, `pingreq`, `disconnect` (into a caller buffer); `decode`
  reads one incoming packet (CONNACK, SUBACK, UNSUBACK, PUBLISH, PINGRESP)
  or reports that more bytes are needed. Rejects QoS > 0 PUBLISH, bad
  reserved flags, non-UTF-8 topics and over-long length prefixes.
- `client.rs`: a connection state machine the firmware drives (it owns the
  socket and the clock). `service()` returns Open / Send / Close / Wait;
  `socket_opened` / `socket_closed` / `received` drive it. Keep-alive
  (PINGREQ at half the interval, close if no PINGRESP), CONNACK/SUBACK
  timeouts, and a reconnect backoff that doubles 5 s → 300 s with jitter
  and resets on a good subscription. Incoming PUBLISH goes to a callback.
- `PSKR_HOST` / `PSKR_PORT_TCP` (1883) / `PSKR_PORT_TLS` (1884) constants.
- No network code; no floats; `no_std`, allocation-free.

### Who-heard-me MQTT parser (`crates/heardmap/src/mqtt.rs`, new)
- `subscribe_topic(call, out)`: builds `pskr/filter/v2/+/+/<CALL>/#` (call
  upper-cased and validated, `/` → `.`).
- `parse(topic, payload, collector)`: reads a broker message (the
  `pskr/filter/v2/...` topic and the one-line JSON payload) into a map
  spot for the **receiver** (`rc`/`rl`, the station that heard us), using
  `t_tx` when present else `t`, reusing `Collector`/`jsonrow` alongside the
  retrieve-XML path in `psk.rs`. Rejects non-`v2` topics and non-flat-JSON.
- Format read as data from <https://mqtt.pskreporter.info/>; fixtures use
  made-up calls/grids (the page's sample has real calls). Added to the
  heardmap fuzz test; `PROVENANCE.md` rows added for the OASIS spec and the
  broker format.

## Tested (host, release)
- `cargo test -p mqtt`: 26 pass (byte-exact packet vectors; full
  connect→subscribe→deliver session; publish-before-subscribe ignored;
  CONNACK/SUBACK failure and timeout closes; ping timeout; backoff grows
  and caps; partial-tail kept; malformed stream errors).
- `cargo test -p heardmap`: 46 pass (incl. the new MQTT parse tests and the
  extended fuzz: random bytes, structured alphabet, flip-and-truncate of
  the MQTT payload — no panic, no loop, no overrun).
- `cargo test -p pskreport`: 25 pass (incl. the new complete SNR datagram).
- `clippy --all-targets` clean on all three; each builds for
  `armv7a-none-eabihf` (`mqtt`, `heardmap` checked).

## Not done (for the firmware / laptop)
- No firmware wiring and no `shackbox-ffi` C interface for the MQTT client
  or the parser (the firmware owns the TCP/TLS socket, the DNS, the clock
  and the subscribe loop; it feeds `received`/`service` and hands each
  PUBLISH to `heardmap::mqtt::parse`). The SNR template still needs the
  firmware to call `set_snr_template` only when the operator turns SNR on.
- TLS (port 1884) is the firmware's Wi-Fi module's job; root certs are
  issue #108.
- Nothing connects to any broker or server here, and nothing was tested on
  a radio. Both features ship OFF by default.
