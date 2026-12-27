# Field Day web endpoints (for the firmware)

The Field Day page (`web/fieldday.html`, `.js`, `.css`) is read-only and
asks the radio's web server for two JSON answers. Both are written by the
library into the caller's buffer, are whole JSON or nothing, and are paged
by `?from=N` so a small buffer always works. Nothing on the page logs,
voids, claims or keys the radio.

Built and PC-tested on branch `cloud/fd-rate` (2026-12-20); not yet in the
firmware and never run on a radio. See also `docs/cloud/fd-web.md` (the
feed) and `docs/cloud/fd-rate.md` (this change).

## Shared input

Both calls take the same `struct sbx_fdnet_feed_in`
(`include/shackbox_fdnet.h`): `utc` (now, from the radio clock), the
station call, transmitters, class letter, section, highest power in mW,
natural power, the bonus claims and the heard list. The log answer does
not use `heard`. Fill it once per request in the web task.

## 1. `GET /fieldday/feed.json[?from=N]` (score board and dupe sheet)

- Library: `sbx_fdnet_feed_json(in, from, buf, cap)`, or
  `sbx_fdnet_feed_json_in(work, in, from, buf, cap)` for a log in lent
  memory.
- Buffer: at least `SBX_FDNET_FEED_HEAD_MAX + SBX_FDNET_FEED_CALL_MAX`
  (8192 + 611) bytes; more means fewer pages.
- Shape and fields: `docs/cloud/fd-web.md`, plus the rate meter added
  here: `score.rate10`, `score.rate60` and the same two on each station,
  counting contacts (not dupes, not struck out) made in the 600 and 3600
  seconds before `utc`. A contact time up to 60 s after `utc` (another
  station's clock a little ahead) counts as made now; further ahead it is
  not counted. Per-station rates add up to the score's. The page shows
  "--" when a radio's feed has no rate fields (older builds).
- Paging: `worked.next` is the `from` of the next page; no `next` on the
  last one.

## 2. `GET /fieldday/log.json[?from=N]` (the log for download)

- Library: `sbx_fdnet_log_json(in, from, buf, cap)` or
  `sbx_fdnet_log_json_in(work, in, from, buf, cap)`
  (`fdnet::export::log_json`).
- Query: `from`, an entry index (arrival order, 0-based) as given by the
  previous page's `next`; 0 or absent for the first page. A `from` past
  the end gives an empty last page.
- Answer (one line, no whitespace; spaces added here):

```text
{"v":1,"utc":1797600000,"me":1,
 "club":{"power_mw":100000,"natural":false,"call":"N0CALL","class":"3A","section":"CT"},
 "total":226,"entries":11,"from":0,
 "qsos":[[1,1,1797596000,14030,"CW","K1ABC","2A","CT",1],
         [1,2,1797597000,7200,"PH","K1ABC","2A","CT",1]],
 "next":2}
```

  - `v` 1; `utc`, `me`, `club` as the feed (`call`, `class`, `section`
    left out when not set or not valid).
  - `total`: the claimed score (QSO points x power multiplier + bonus),
    on the first page only (`from` 0).
  - `entries`: entries held (contacts and voids); `from`: this page's
    first entry.
  - `qsos`: each live contact from `from` on, in arrival order:
    `[node, entry number, time (s since 1970), kHz, mode, call, their
    class, their section, counts]`; mode `CW`, `PH` or `DG` (the log keeps
    only the mode group); counts 1, or 0 for a dupe. Struck-out contacts
    are left out; dupes are kept (contest logs are sent with them).
  - `next`: the `from` for the next page; left out on the last page. A
    page always ends on a whole contact and always holds at least one
    when any are left, so every page makes progress.
- Limits: the head (all before `qsos`) is at most `SBX_FDNET_LOG_HEAD_MAX`
  (320) bytes, one contact at most `SBX_FDNET_LOG_QSO_MAX` (75), the
  ending at most 20; a buffer of 320 + 75 + 20 = 415 bytes always gives a
  page. A real contact is about 50 bytes (the example's are 48 to 56), so a
  4 kB buffer should carry about 75 contacts a page (estimated, not
  measured on the radio).
- Cost: the first page's `total` is a pass over the whole log (about
  n^2 / 2 comparisons, as `sbx_fdnet_tally`); every contact listed costs
  a pass over the log for its dupe state (about n). Serve it from the web
  task, never the radio or audio tasks.

## Answers and errors (both endpoints)

| Library returns | HTTP answer |
|---|---|
| > 0 | `200`, `Content-Type: application/json`, `Cache-Control: no-store`, the bytes |
| 0 (buffer too small) | `500` (a firmware bug: the buffer is below the limits above) |
| -2 (transmitters not 1..99 or class letter not A..F) | `500`, "Field Day setup incomplete" |
| -4 (`in` or `out` NULL) | `500` |
| `SBX_FDNET_BAD_WORK` (-9, lent-memory log not made or freed) | `503`, "Field Day log not open" |
| `from` not a whole number 0..4294967295 | `400` (parse it in the firmware; never pass a negative or a text) |

The page treats any non-200 answer, or a page it cannot read, as a failed
download (it says so and keeps nothing); for the feed it keeps showing the
last good board.

## What the page does with the log

It asks for `/fieldday/log.json` (`?log=` on the page's URL points
elsewhere), follows `next` until there is none (at most 1100 pages),
checks every page (format, order, each contact's fields and band) and
then builds, in the browser:

- Cabrillo 3.0, CR LF lines: `START-OF-LOG: 3.0`, `CONTEST: ARRL-FD`,
  `CALLSIGN`, `LOCATION` (our section), `CATEGORY-POWER` (QRP up to 5 W,
  LOW up to 100 W, HIGH above), `CLAIMED-SCORE`, `CREATED-BY: ShackBox`,
  one `QSO:` line per contact as `contest::cabrillo::write_qso` writes it
  (exchange sent = our class and section, received = theirs; no
  transmitter number), `END-OF-LOG:`. Saved as `<CALL>-fieldday.log`.
- ADIF as `logbook::adif` writes it: its header, then CALL, QSO_DATE,
  TIME_ON, BAND, FREQ, MODE, STATION_CALLSIGN per contact. Saved as
  `<CALL>-fieldday.adi`.

Both match `fdnet::export::write_cabrillo` / `write_adif` byte for byte
(golden files `web/test/fieldday.cbr` and `fieldday.adi`, checked by
`crates/fdnet/tests/export.rs` and `web/test/fieldday.test.js`).

Known limits: the log keeps only the mode group, so phone is written as
SSB (ADIF MODE SSB, Cabrillo PH) even for FM contacts, and digital as
DATA (Cabrillo DG); DATA is not, as far as checked, an ADIF mode
enumeration value, so a logging program may flag it. The Cabrillo
header carries no CATEGORY-OPERATOR / -STATION / -TRANSMITTER lines
(ARRL's Field Day entry form takes the class itself); edit them in if a
checker wants them.

## Firmware to-do

Done so far (branch `cloud/rc1-07-contest`, PC-tested, NOT on a radio):

- `firmware/src/include/shackbox_fdnet.h` synced with the crate header, so
  the firmware has the feed API (it had outgrown the firmware copy).
- `app/fd_net.c` `fd_net_feed_json()` / `fd_net_log_json()`
  (`fd_net.h`, `struct fd_net_station`): fill `sbx_fdnet_feed_in` from the
  station's own fields and the heard list and run it over the shared log;
  `-3` off the network, `-2` a bad setup. This is the one call the web
  route makes. `src/tests/test_fd_net.c` (PC library) covers it; a
  stand-in in `sim/fake_fdnet.c` keeps the other builds linking.

Left for the laptop (needs the ARM build and a radio's Wi-Fi):

1. Route `GET /fieldday/feed.json` and `/fieldday/log.json` in
   `wifi/web.c` next to the HamClock feed, parse `from` (400 on anything
   but a whole number), call `fd_net_feed_json` / `fd_net_log_json` with a
   buffer (the HamClock feed's, or a 4 kB one), answer per the table
   above, one request at a time.
2. **Where the station's class, section and power come from.** The feed
   needs them, but the networked FIELD DAY page (`fd_ui`) does not keep
   them (it keeps the node and logs each contact's exchange). The contest
   page keeps the operator's class, section and power (its setup) and the
   bonus claims; share those (or add a small FIELD DAY setup), then fill
   `struct fd_net_station` from them. A decision for Bruce.
3. Serve the `fieldday.html`, `.js`, `.css` (now in `web/`) gzipped like
   the other pages: move them to `wifi/`, add their `web_gz.py` pack
   rules, a `.S`, the `extern` symbols and `WEB_GZ_CHECK` entries, as
   `hamclock_page` has.
