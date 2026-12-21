# cloud/pskreporter: PSKReporter spotting (library only)

Branch `cloud/pskreporter`, started 2026-12-20 by a cloud session. Library
crate `crates/pskreport` and its C interface (`shackbox_pskreport.h`,
`sbx_psk_rep_*`). No network code: the firmware sends the UDP packets.

## 1. What PSKReporter's documentation says

Source: PSKReporter's own developer page, https://pskreporter.info/pskdev.html
(Philip Gladstone), read 2026-12-20. Nothing else was read: no client
program's code (WSJT-X, JTDX, fldigi and the like are GPL and were not
opened). Below is our summary in our own words; the byte layouts were
rebuilt from the rules on that page and checked against its worked example.

### Server and port

- Reports go as UDP datagrams to `report.pskreporter.info`, port **4739**.
  Since August 2018 the bare name `pskreporter.info` no longer takes
  reports; the `report.` name must be used.
- Test listener: `pskreporter.info` port **14739**. It analyses each packet
  and shows the last few on the site's "packet analysis" page. Use it for
  the first tries from the radio.
- Every datagram from one session should come from the **same UDP source
  port** (the server keys its cached record formats on source IP and port).

### Packet format (IPFIX, RFC 5101, simplified)

All integers in network byte order (most significant byte first).

- Message header, 16 bytes: `00 0A` (version 10), total length (2 bytes),
  export time (Unix seconds, 4), sequence number (4), and a random
  identifier (4) that stays the same for the whole session (it helps the
  server tie packets together behind NAT and DHCP).
- Record format descriptors (IPFIX templates). Two are needed: one for the
  receiver record (an options template, set id 3, scope count 1) and one
  for the sender records (set id 2). Template ids are arbitrary values
  256..65535 that link a descriptor to its data set (the page uses 0x9992
  receiver and 0x9993 sender). Send them in the **first three datagrams**
  after start, then **at least once an hour**; the server caches them.
- Fields are enterprise-specific (enterprise number **30351**, the page
  author's), plus the standard `flowStartSeconds` (IE 150, 4 bytes):

  | id | field | kind |
  |----|-------|------|
  | 1 | senderCallsign | string |
  | 2 | receiverCallsign | string |
  | 3 | senderLocator | string |
  | 4 | receiverLocator | string |
  | 5 | frequency (Hz) | unsigned, 4 bytes in the standard descriptors (5 bytes possible above ~4.29 GHz) |
  | 6 | sNR | signed, 1 byte |
  | 7 | iMD | signed, 1 byte |
  | 8 | decoderSoftware | string (name and version; shown on the statistics page) |
  | 9 | antennaInformation | string (free text, shown on the map) |
  | 10 | mode | string, an ADIF MODE or SUBMODE value |
  | 11 | informationSource | 1 byte: low 2 bits 1 = automatically extracted, 2 = from a QSO, 3 = manual; bit 0x80 = test transmission |
  | 12..16 | persistentIdentifier, rigInformation, messageBits, deltaT, fractionalFrequency | not used by us |

- Strings use the variable-length form: one length byte, then the UTF-8
  (we send ASCII) bytes. **Each string at most 254 bytes.**
- Data: the **receiver record** first (one per datagram, in every
  datagram), then the block of **sender records**. Each set starts with
  its template id and its length (including the 4-byte set header and the
  padding) and is padded with zero bytes to a multiple of 4. No padding
  between sender records.
- The page gives four standard sender descriptors: (call, freq, mode,
  source, time), the same plus senderLocator, and two that add sNR **and**
  iMD. There is no standard descriptor with sNR but without iMD; the page
  says to contact the author for a descriptor that fits other software.
- Receiver descriptors: (call, locator, software) or the same plus
  antennaInformation.
- Sequence number: the page says it counts reports, not packets. Its two
  examples (sequence 1, then 4 after a datagram of one receiver record and
  two sender records) match RFC 5101's rule: the count of all data records
  sent before this message. We follow that, starting at 0.
- Size: the page estimates ~16 bytes a record and 80-90 records a
  datagram. We cap datagrams at 1400 bytes (fits a 1500-byte Ethernet/Wi-Fi
  MTU with IP and UDP headers).

### Pacing and duplicates (the rules)

- **At most one datagram every five minutes**, unless the packet is full.
  (We do not use the "unless full" exception: one datagram per five
  minutes at most, always; the rest waits.)
- Timed sends **must not be synchronised to the clock**. Timers may run
  from when the program started; if a send is timed from the last received
  signal, add randomisation to the five minutes. (FT8 decodes end at slot
  boundaries for everyone, so we always add a random delay.)
- **Each callsign at most once per five minutes**, and ideally once an
  hour if nothing changed (what counts as a change is up to the program;
  the page suggests a move to another band). We use: never within 5
  minutes; on the same band not within an hour.
- `informationSource` **must be 1** (automatically extracted) for a record
  to count. 0x80 marks a test transmission.
- `flowStartSeconds` is the time of the transmission. The page's "Existing
  software notes" flag programs that stamp a decode with the time it
  finished (that lands in the next slot): use the **start of the slot**.
- The same notes flag "wrong mode" (e.g. FT4 reported as FT8) and
  "repeats" (looped recordings): never report from played-back audio
  (instant replay, voice memories, recordings) and report the mode the
  decoder actually decoded.
- The callsign reported is the whole string after DE, with prefixes and
  suffixes; callsigns are case-insensitive.
- The server corrects a sender's clock if the header time is over a minute
  off the time of arrival, but the radio should still have the right time
  (GPS) before it sends.
- Locator update: a datagram with only a receiver record updates the
  station's locator. We do not send those.

### Terms, registration, permission

- The page asks for **no registration or key** to send reports. It does
  not publish terms of use for sending. It invites developers to implement
  the reporting protocol.
- For the retrieval API (not used here) the author reserves the right to
  rate-limit or block heavy users and asks for an `appcontact=` address.
- **Open point for Bruce:** our SNR. The standard descriptors carry SNR
  only together with IMD, and none of our decoders measures IMD. Options:
  (a) send no SNR (standard descriptors only; this is the default); (b) a
  descriptor with SNR and no IMD, which the page says to ask the author
  for. The crate builds (b) (`snr_template`, OFF by default) so that, if
  Bruce asks Philip Gladstone and he agrees (or gives ids/an order), it is
  one switch. Do not turn it on without that answer. Sending a made-up
  IMD value is not offered.
- Bruce decides before the firmware ever sends anything. Suggested first
  step: point the firmware at the test port 14739 with the test bit set
  and read the packet analysis page.

## 2. What was built

- `crates/pskreport` (`no_std`, no allocation, no floats, no panics):
  - `encode`: the datagram writer. Header, receiver descriptor (with or
    without antenna), sender descriptors, receiver record, sender sets,
    padding and lengths, into the caller's buffer, never more than 1400
    bytes. A string over 254 bytes or with non-printable bytes is refused.
  - `report::Reporter`: the operator's station (call, a 4- or
    6-character locator they choose, optional antenna text up to 64,
    software name up to 32), OFF by default; `add` a spot (call, sender
    locator if the decode had one, frequency, mode, SNR, slot start
    time); `poll` returns a datagram when one is due; `force_templates`
    after a new socket/network; counters.
  - `grid`: locator check and normalisation (`FN42hn`), and a locator
    from a GPS position in millionths of a degree (integer maths), for an
    operator who picks "from GPS" only.
- C interface `crates/shackbox-ffi/src/pskrep_if.rs`,
  `include/shackbox_pskreport.h` (`sbx_psk_rep_*`), host C test
  `c/test_pskreport.c` (in `make test`), in the `abi_guard` list.

Rules as built:

| Rule | How |
|------|-----|
| Off by default | Nothing is queued or sent until `enable(1)`; turning off drops the queue and the call memory |
| Own data only | Only the operator's call, typed locator, typed antenna, software name. No GPS position unless the firmware passes a GPS-made locator because the operator picked it |
| One datagram per 5 min at most | Next send = last send + 300 s + random 0..59 s. No early send when the queue is big: the rest waits for the next one |
| Not on the clock | First send 60 s + random 0..239 s after turning on; when a send was due and nothing waited, look again 30 s + random 0..59 s later (so a send never rides an FT8 slot edge). All times from the steady clock, not the wall clock |
| Call once per 5 min; same band once an hour | Call memory of 256 entries keyed by call; a spot inside 5 minutes of the last one for that call, or inside an hour on the same band, is refused (`Duplicate`). Bands: amateur bands wide enough for every region; elsewhere 1 MHz buckets |
| Descriptors | In the first three datagrams after turning on (or after `force_templates`, or a change of the SNR switch), then again when 3000 s have passed since they were last sent |
| informationSource | 1, or 0x81 with the test switch |
| Sequence number | Data records sent before this message (RFC 5101), from 0 |
| Bounded | Queue 128 spots; a full queue refuses new spots (`Full`, counted); a full call memory where every entry is under 5 minutes old refuses too |
| Time unknown | Spots with a start before 2024 are refused; `poll` sends nothing while the real time is before 2024; queued spots older than an hour are dropped, not sent |
| Bad decodes | Call signs must be 3..16 of A-Z, 0-9, '/', with a letter and a digit (hashed `<...>` FT8 calls are refused) |
| SNR | Not sent unless `snr_template` is on (see the open point above) |

Modes and their ADIF names: FT8 (also Scout), FT4, WSPR, JT65, JT9,
PSK31, PSK63, PSK125, CW, OLIVIA, RTTY.

## 3. What was tested (PC only)

- Known answers (`tests/encode.rs`): the page's complete example datagram
  (with descriptors, sequence 1) and the later one (without, sequence 4),
  byte for byte, with the page's two real calls replaced by made-up calls
  of the same length; the page's antenna receiver descriptor and its
  sender-with-locator descriptor (our template ids); our SNR descriptor =
  the page's SNR+IMD one with the iMD line removed; one SNR+locator record
  worked by hand; every buffer shorter than a datagram refused (never
  overrun); bad strings refused.
- Queue and pacing by relations (`tests/queue.rs`), read back by an
  independent IPFIX reader written in the test (it learns the layouts from
  the descriptors sent): off by default and off drops all; refusals;
  the same spot twice sent once; the 5-minute and 1-hour windows; six
  simulated hours with a station every 7 s and a burst at every 15 s slot
  edge: every gap between datagrams >= 300 s, the gaps vary, first send 1-5
  minutes after turning on, descriptors in the first three and then at
  least hourly, sequence numbers add up, one identifier, header time = the
  radio's time; 1000 spots at once: the queue never passes 128, 872
  counted as dropped, the 128 go out over several datagrams each <= 1400
  bytes; record contents (call, frequency, mode, locator, source 0x81 in
  test mode, slot start time, receiver call/locator/software/antenna); SNR
  only with the switch (clamped to -128..127); nothing sent while the time
  is unknown and old spots dropped; a too-small buffer is an error and
  keeps the spot; `force_templates`.
- Two mutants killed: the interval cut to 240 s (pacing and window tests
  fail), the sequence not counting the receiver record (sequence test
  fails). The tests use the page's numbers (300 s, 3600 s), not the
  crate's constants.
- Grid: normalisation and refusals, a made-up position, the corners, and
  every locator made on a grid of positions parses back.
- C: `test_pskreport.c` (refusals, one datagram with the expected strings,
  nothing for the next five minutes, counters, off, grid helper).

NOT tested: anything against PSKReporter's real server or its test
listener (this session has no route to send UDP there, and sending needs
Bruce's OK), real decoder output, the radio.

## 4. RAM and size

- State: in memory the caller lends, not a static (branch lib-lent,
  2026-12-20; before it, one static `Reporter`: 10 936 bytes of `.bss`
  with a 128-spot queue and a 256-call memory). The caller picks the
  queue and call-memory lengths: `sbx_psk_rep_work_size(queue, seen)`,
  `sbx_psk_rep_work_init(mem, len, queue, seen, random)`, the `*_in`
  calls, `sbx_psk_rep_work_done` before freeing. Same rules and the same
  datagrams for the spots that fit (tested against the whole reporter).
- `poll` keeps 128 bytes of flags on its stack and writes into the
  caller's 1400-byte buffer.
- Code: 11 192 bytes of functions on the ARM build (llvm-nm, opt-level
  "s", before the firmware's link drops anything unused).
- Checks that ran: `cargo test --workspace --release` (1610 passed, 0
  failed, 30 ignored; then the two touched crates again after the last
  change: 160 passed), `cargo clippy --workspace --all-targets -D
  warnings` (clean), the ARM build (`--target armv7a-none-eabihf -p
  shackbox-ffi`, clean), the C tests (`make -C crates/shackbox-ffi/c test
  OPEN705=../../../firmware`, all passed, `test_pskreport: ok`). `cargo
  fmt --check` was run on the new files only (the workspace has
  thousands of older formatting differences, not touched).

## 5. What the firmware needs

1. Bruce's decision to send at all (see "Terms" above), and whether to
   ask PSKReporter's author about the SNR descriptor.
2. A UDP socket on the Wi-Fi chip (SimpleLink), opened once per session
   and kept (same source port every time); DNS for
   `report.pskreporter.info`; send each non-zero `sbx_psk_rep_poll_in` result
   as one datagram; call `sbx_psk_rep_force_templates_in()` after the socket
   is re-opened or the radio joins another network. Call `poll` about once
   a second from the network task only while Wi-Fi is joined (spots wait
   otherwise; ones older than an hour are dropped).
3. Clocks: `mono_s` from the tick counter; `unix_s` from GPS/RTC, or 0
   when the time is not known (then nothing is sent).
4. SET page (part of the settings pass): PSKReporter OFF/ON (OFF by
   default and after a settings reset), call (default: My Station call),
   locator (typed, 4 or 6, the operator's choice) or "from GPS" (then
   `sbx_psk_rep_grid_from_e6` with the chosen length, refreshed when the
   square changes), antenna text, test mode OFF/ON; a status line with
   the counters and "next report in N s". Software string "ShackBox
   <version>" from the build.
5. Hooks, each decoder's results into `sbx_psk_rep_add_in` with the frequency
   = dial + audio offset and start = the slot start:
   FT8/FT4 (`ft8` receive, hashed calls refused here anyway; grid from the
   CQ/grid message when present), WSPR (call, grid, SNR; WSPR has no CRC,
   so add only decodes the receiver already accepts), JT65/JT9, PSK
   (calls from "DE call call"/CQ patterns: the page's duplicate check is
   seeing the call twice), CW skimmer (CQ/DE patterns only), Olivia, RTTY,
   Scout (FT8, every band it hops). Never from instant replay, voice
   memories or other recorded audio, and not while transmitting.
6. Nothing here transmits on the air; it is Wi-Fi only and does not go
   through tx_guard.
