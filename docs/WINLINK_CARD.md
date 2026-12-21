# Winlink mail on the SD card

The card layout of ShackBox's Winlink outbox and inbox
(`crates/winlink/src/mailbox.rs`, C interface `sbx_wlbox_*` in
`include/shackbox_winlink.h`). Designed here; nothing in it comes from
another program.

## Folder

Everything is in `\SHACKBOX\WINLINK` (8.3 names only: the firmware's FAT
code has no long names). The library names files inside the folder; the
firmware prepends the folder (one `sd_paths` entry) and does the I/O.

| File | What |
|---|---|
| `INDEX.A`, `INDEX.B` | the index, two copies written in turn |
| `MSGnnn.B2` | the message in slot `nnn` (000..999), B2 compressed (LZHUF with its CRC-16 and length header, exactly the bytes B2F sends) |

The account password is never on the card.

## Index file

A 16-byte header, then one 160-byte record per slot (all numbers
little-endian):

| Bytes | Header field |
|---|---|
| 0..4 | `WLIX` |
| 4 | version, 1 |
| 5 | zero |
| 6..8 | number of records |
| 8..12 | generation (one more at every commit) |
| 12..16 | CRC-32 (IEEE) of header bytes 0..12 and every record |

| Bytes | Record field |
|---|---|
| 0 | state: 0 free, 1 draft, 2 outbox, 3 sent, 4 unread, 5 read, 6 partial (being received), 7 recovered |
| 1 | precedence: 0 flash, 1 immediate, 2 priority, 3 routine (from `//WL2K Z/O/P/R` in the subject) |
| 2 | MID length (1..12; 0 only for free or recovered) |
| 3 | flags: bit 0 = list fields filled in |
| 4..16 | MID |
| 16..20 | uncompressed size |
| 20..24 | compressed size: the file's length once whole |
| 24..28 | sequence number (newest highest) |
| 28..44 | date `YYYY/MM/DD HH:MM` UTC, or zeros |
| 44 | From length, 45..69 From (first 24 bytes) |
| 69 | subject length, 70..150 subject (first 80 bytes) |
| 150..160 | reserved, zero |

The index in RAM is the same bytes, lent by the caller (160 bytes a slot;
64 slots = 10 240 bytes).

## Writes and power cuts

The firmware's `write(name, offset, data)` makes the file its first
`offset` bytes followed by `data` (offset 0 creates or replaces it). Each
call must be on the card when it returns.

- A new message: its file is written whole first, then the index.
- The index: written to the copy that is *not* the newest good one
  (generation odd: `INDEX.B`, even: `INDEX.A`). A cut leaves that copy
  failing its CRC; the other one, one change older, is used.
- Delete: the index first, then the file.
- Receiving: the slot is marked partial in the index when the message is
  accepted; its bytes go to the file as they arrive; it becomes unread
  only after the whole message has passed its checks. A cut keeps the
  bytes, and the next session asks the gateway to resume (`FS !offset`);
  the CRC over kept and new bytes catches damage, and then it starts again.
- Mount checks every listed message's file length (wrong or missing:
  reported damaged, slot freed) and removes files of free slots (left by a
  cut between a file write and the index commit).
- Both copies bad: nothing is deleted. Every `MSGnnn.B2` found is listed as
  *recovered*; `sbx_wlbox_recover` reads it back as a draft for the
  operator to send or delete.
- A card write that fails (not a cut) leaves the RAM index as it was, so
  RAM and card agree; the call returns an error.

Tested by cutting the power at each of the 395 card writes of a working
day (four messages written, a session both ways, read, delete) and then
running a second session (`crates/winlink/tests/mailbox.rs`).

## Sending order

Outbox messages go by precedence (flash, immediate, priority, routine),
then smaller first, then older first (the order wl2k-go uses, from
Winlink's published precedence rules).
