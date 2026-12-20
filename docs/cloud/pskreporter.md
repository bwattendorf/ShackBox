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

Sections 2..: see below (filled when the code is done).
