# rc1-04: call look-up online (QRZ, HamQTH) and the Heard Map's fetch

Job 04 of `docs/cloud/RC1_JOBS.md`, on branch `cloud/rc1-04-call-lookup` from
`cloud/b4-rc-next` (c7882357), for rc.2. A cloud session: host tests, the
simulator and library tests only. **No ARM firmware build, no radio, and nothing
was sent to QRZ, HamQTH, wspr.live or PSKReporter.** Commits as
`local <local@localhost>`.

**In short:** both fetches are built, OFF by default, and tested against made-up
servers. **LOOK UP can not answer on a radio yet:** nobody has established which
root certificates QRZ and HamQTH need, so the link is refused and nothing is sent
("What the merge needs", 1).

## What was there already, and is not rebuilt

- `crates/lookups`: the requests, the answers' readers, the pacing rules and the
  record of `LOOKUP.BIN`. `crates/heardmap`: the same for the Heard Map.
- The station page, its LOOK UP and SAVED keys, and the reading of `LOOKUP.BIN`.
- The Heard Map's planner, card format, drawing and settings byte (873).
- The checked TLS link (`tcp_stream.c`) and the root certificates' row.

Missing was what moves the bytes. Three more things stood in the way:

- None of the four servers had a root certificate mapped. The map had
  `wspr.live` and `report.pskreporter.info`; the library asks `db1.wspr.live`
  and `retrieve.pskreporter.info`.
- The Heard Map built HTTP/1.1 requests, which may be answered in chunks, and
  nothing here reads chunks.
- The library refuses a call not heard in the last 10 minutes, but
  `docs/IDEAS.md` wants LOOK UP "for a heard station or a typed call".

## What is built

| Part | Where |
|---|---|
| One HTTPS GET over a checked link, a step at a time | `app/net_get.c` |
| LOOK UP: QRZ, then HamQTH, the card's saved answers in front | `app/lookup_net.c`, `lookup_cfg.c` |
| The page follows the look-up and says how it ended (11 new reasons) | `app/stn_ui.c`, `stn_text.c` |
| The Heard Map's fetch, both sources on one map, `HEARD.BIN` written and read | `app/heard_run.c`, `heard.c` |
| SET > Function > Call Lookup (new), Heard Map (no longer greyed) | `app/menu_ui.c` |
| Console: `lookup` (new), `heard` | `app/ui_cmd.c` |
| English and Japanese words | `ui/lang/*.txt`, the tables generated |

How LOOK UP works, step by step: `firmware/docs/LOOKUPS.md`.

### OFF by default

- Call Lookup: settings byte 984, ON only for 0x5A. Heard Map: byte 873, the
  same. 0, an older file, a reset and a damaged byte are OFF.
- Both also need SET > WLAN Set > Root certificates ON, which is OFF as it comes.
- LOOK UP asks only when it is touched, one station at a time.
- The Heard Map asks each site every 5 minutes at most, less often after
  failures, and sends only the operator's own call.

### The passwords

- They are in `\SHACKBOX\CONFIG\LOOKUP.TXT`, typed on a PC, as `WIFI.TXT`'s and
  `HOTSPOT.TXT`'s are. There is no page for them: ShackBox's screen is also the
  web page's, and `test_secret_kbd.py` allows password keys in card apps only.
  The file is plain text, so whoever has the card can read it.
- `net_get.c` asks for the checked link and no other, asks once more before the
  first byte, and never follows a redirect.
- The request is wiped when it is sent, the login's copies when they are used,
  and `tcp_stream.c` now wipes its buffers before it gives them back.
- No password, user name or session key is in the log, the console, the screen
  or `LOOKUP.BIN`. `get LOOKUP.TXT` is refused over USB too, and the bug report
  tool drops the file.
- A refused login is not sent again until `LOOKUP.TXT` changes.

### Not touched

`tx_guard`, `radio.c`, the protections, the band plans and the locks. In
`tools/test_tx_paths.py` one check changed: LOOK UP's fixed answer was "no
checked link" and is now "not in a card app". New checks there hold the four new
files to: a checked link only, nothing that tunes, keys or sets.

## Test counts

`make -C firmware/src test`, with the library's PC build linked
(`SBX_MODES_HOST_LIB`):

| | Checks | Failed |
|---|---|---|
| `cloud/b4-rc-next`, untouched | 26,247,361 | 4 |
| this branch | 26,267,638 | 4, the same four |

The four are not this branch's: `test_meter_draw` and `test_layout_mem` stop with
status 86 on this machine, `test_cert_page` stops in Node, and
`test_format_subset` finds a `%-9s` in `apps/js8/js8_app.c:312`.

| Test | Checks | Failed |
|---|---|---|
| `test_net_get` (new) | 2,368 | 0 |
| `test_lookup_cfg` (new) | 19 | 0 |
| `test_lookup_net` (new: whole look-ups, made-up servers, a card image) | 14,719 | 0 |
| `test_heard_run` (new: the same for the Heard Map) | 148 | 0 |
| `test_heard` | 382 (was 317) | 0 |
| `test_stn_text` | 1,515 (was 1,339) | 0 |
| `test_transfer` (`get LOOKUP.TXT` refused) | 3,685 (was 3,645) | 0 |
| `test_tx_paths` | 84,091 (was 83,750) | 0 |
| `test_sim_station` (the simulator, see the end) | 146 | 0 |
| `cargo test -p lookups -p heardmap` (no Rust changed; Rust 1.100.1, not the pinned 1.97.0) | 96 | 0 |

Also passing: `test_ca_bundle`, `test_bug_scrub`, `test_services`, `test_ideas`,
`test_site`, `lang.py gen --check`. **Not run:** the ARM build with
`stack_depth.py` and the RAM margin, `test_label_fit` and the other simulator
tests, the rest of the Rust workspace. **No test contacts a real service:** the
Wi-Fi stream is replaced inside each test program.

The safety checks were tried by taking the protection out: without the server
check 7 checks of `test_lookup_net` and 3 of `test_net_get` fail; without the
wipe of the login file 2 fail; without the memory of a refused login 5 fail.

## For the stack check (the laptop's ARM build)

**New functions called through a pointer: one.**

| Function | Called by | In `tools/stack_calls.txt` |
|---|---|---|
| `cmd_lookup` (`app/ui_cmd.c`) | the console, from its command table, in the remote task | covered by `%ui_commands`; no new line |

**No other.** `net_get.c`, `lookup_net.c`, `lookup_cfg.c`, `heard.c` and
`heard_run.c` take no callback and make no call through a pointer (looked for in
their ARM code, compiled with clang). No function in them comes back to itself.

**Existing callbacks that go deeper now:**

| Function | Task | What is new under it |
|---|---|---|
| `on_look_up` (`stn_ui.c`, a key's event) | gui | `lookup_net_ask` |
| `on_tick` (`stn_ui.c`, a timer) | gui | `lookup_net_said`, `lookup_net_words`; 64 bytes more in `note_text` |
| `card_poll` (`main.c`, the remote task's `app_poll`) | remote | `lookup_net_poll`, `heard_run_poll` |

`heard_run_poll` left the Wi-Fi task, with 1,152 bytes of buffers that were on
its stack. Largest frames of the new code, by clang for the Cortex-A9 (gcc's will
differ, and the library's and the card's below them are not counted):
`lookup_net_poll` 408 bytes, `heard_run_poll` 192, `lookup_net_report` 152,
`ask_login` 136.

**Weak functions:** `stn_ui.c` has weak `lookup_net_ask`, `lookup_net_said` and
`lookup_net_words` for the card apps. `APP.BIN` must have `lookup_net.c`'s.

**Memory:** buffers are on the heap, only while something runs: LOOK UP about
9 KB (and 12 to 24 KB for a moment to write `LOOKUP.BIN`), the Heard Map about
40 KB, the link's own 8 KB. Kept once used: the library's rules, about 1 KB. New
.bss: about 0.4 KB. Code: 12.8 KB by clang for the
four files (3.5 KB of it `heard_run.c`, there before in part), without the
library's readers.

**The small library:** no `strncpy`; the new code calls only `memcpy`, `memset`,
`memcmp`, `strlen`, `strcmp`, `crc32` and `format` of `lib.c`.

## What is not done

- **Nothing seen on a radio**, and no real answer of any of the four services has
  been read: the library's samples are written from their documentation.
- **Automatic look-up of heard stations** (`docs/IDEAS.md`, its own switch): not
  built. Job 04 asks for the fetch, and this would send many more requests.
- **RadioID and aprs.fi**: not asked by LOOK UP.
- The day's count (500 requests a service) is in RAM: a restart begins again.
- An answer to LOOK UP is not shown in a card app; it says so.
- `site/manual/` is not rendered again from `docs/MANUAL.md`: the site changes at
  the release.

## What the merge needs

1. **The root certificates of QRZ and HamQTH** (without them LOOK UP only says
   "The Wi-Fi chip has no certificate that vouches for this server"). On the
   laptop, no login needed:

   ```
   openssl s_client -connect xmldata.qrz.com:443 -servername xmldata.qrz.com -showcerts </dev/null
   openssl s_client -connect www.hamqth.com:443 -servername www.hamqth.com -showcerts </dev/null
   ```

   The last issuer says the root. Add both hosts to `tools/ca_roots/roots.json`
   (and the root, if it is not one of the six), then
   `python3 tools/build_ca_bundle.py --c-header firmware/src/wifi/wifi_roots_der.h`
   and `python3 tools/test_ca_bundle.py`.
2. **The same look at `db1.wspr.live` and `retrieve.pskreporter.info`.** They are
   mapped to their sister hosts' roots (ISRG Root X1, GTS Root R4): a guess, not
   seen. A wrong one is refused and nothing is sent.
3. The ARM build: RAM margin, `stack_depth.py` for the remote and gui tasks.
4. Conflicts to expect with the other rc1 branches: `rtos/settings.h` (this job's
   bytes only), `menu_ui.c`'s row list, `ui_cmd.c`'s table (MAX_COMMANDS),
   `lib/log.h`'s secret slots 8 and 9, `sd_paths.*`. The language tables:
   take both sides of `en.txt` and `ja.txt`, then run `tools/lang.py gen`.
5. The radio steps: `docs/BETA4_RADIO_TESTS.md`, "LOOK UP online and the Heard Map".
6. Bruce's decisions: whether to register "ShackBox" as an agent name with QRZ
   (its specification asks developers to), and the courtesy notes to QRZ, HamQTH
   and wspr.live (`docs/SERVICES.md`: not sent).

Seen and left alone: `make sim` does not link on `cloud/b4-rc-next` either (the
APRS map and the JS8 inbox have no stand-ins there). The simulator tests here ran
with the real library linked in from the command line, nothing changed for it.
While the Heard Map's fetch runs, the online update may say that the link is in
use: try again.
