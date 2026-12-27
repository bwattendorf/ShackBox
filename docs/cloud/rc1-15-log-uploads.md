# RC1 job 15: direct log uploads to QRZ, eQSL, Club Log, HamQTH and Wavelog

Branch `cloud/rc1-15-log-uploads` from `cloud/b4-rc-next` (c788235), for rc.2.
A cloud session, 2026-12-26: PC tests and the simulator only. **No ARM build, no
radio, and no real service was contacted by anything here.**

## In short

- LOG SEND sends contacts to the five services, one contact a request, at a
  touch. Each is OFF as delivered, and so is Sending, the switch above them.
- **Nothing can go out yet**, by design: the radio sends only to a server that
  it checked, and it has no root certificate for these servers. That is the
  laptop's step (below).
- **One service must give ShackBox a key first: Club Log.** Its page says so and
  offers nothing. No key was made up.
- Nothing that transmits was touched. No settings byte is used (`pad_j15` is
  free).

## The key to ask for: Club Log

Club Log gives an API key to each **program**, not to each user. The owner of
the program asks its helpdesk by e-mail (clublog.freshdesk.com, article 54910,
"API Keys") with a short overview of the use. Things to say:

- ShackBox, free and open source, firmware for the Icom IC-705;
- it uses `realtime.php` only: single contacts, at the operator's touch, at most
  100 a touch, one a second; it stops at the first refusal and at any 403;
- each user types their own application password;
- **the question:** Club Log blocks a key that it finds in a public repository.
  ShackBox's source and its program file are both public. How should an open
  program carry the key? Their pages do not say.

With a key: define `LS_CLUBLOG_KEY` on the command line of the
release build (`apps/logsend/logsend_rec.h`), never in a file here. Without it
the build sends nothing there. A key in LOGSEND.BIN can be read out of the file
by anybody: that is why the question must be answered first.

QRZ, eQSL, HamQTH and Wavelog need no key for the program. The user has their
own: QRZ a logbook API key (paid subscription), eQSL a user name and password,
HamQTH an API key (`hqk_...`), Wavelog a write key and a station number.

## What is built

**The queue and the journal are LOG SEND's.** `logsend_decide()` holds the same
contacts as before, and one more kind: a contact made under another call than the
login's (`LSH_OTHER_CALL`; not LoTW, which goes by its certificates). `LOG.STA`
has the same lines, under each service's own name.

**Never twice.**

1. The link is opened and the server checked (`TCP_STREAM_TLS`,
   `tcp_stream_checked()`).
2. `SENT` is written on the card. If that fails, nothing is sent.
3. Only then the first byte goes.
4. The answer makes it `DONE` (also for "I have it already"), `REFUSED`, or back
   to `WAITING` when the service said that it did not take it (429, a 500 of
   Club Log's, a wrong login).
5. No answer, or one not understood: it stays `SENT`, "in doubt". It never goes
   again by itself, only after the operator's TRY AGAIN.

A contact that a service has is not sent again when it is edited: these services
would keep both. The page counts those.

**When it stops by itself.** A login refused: at once, and nothing more goes
there until a new login or TRY AGAIN. Refused contacts: after the first at Club
Log, after three in a row at the others. Too many requests: at once. 100
contacts a press and service, one a second.

**What goes.** An allow-list of ADIF fields for each service (call, date, time,
band, frequency, mode, reports, grid, park or summit, own call; the own grid only
to QRZ and Wavelog). Never NAME, COMMENT or NOTES. Only contacts from the day the
service was switched ON; the whole log only if the owner says so, and not at Club
Log and HamQTH, whose pages say that this way is not for that.

**The logins** (`logsend_login.c`): one file, `\SHACKBOX\CONFIG\TQ8\LOGINS0.SEA`
or `LOGINS1.SEA`, sealed as a certificate's key is (`crates/tq8`: a passphrase,
50,000 rounds, AES-256, HMAC; random numbers from the Wi-Fi module). The new file
is written, read back and compared before the old one is overwritten. In the
clear are only the services and the call. `*.SEA` was already refused by `get`
and by the bug report tool. The passphrase is wiped before the first connection;
the logins, each request and each answer when they are used up; everything when
the page is left by any way.

**Reading answers.** `ls_http_answer()` looks at the status and the body, never
at the headers. The older reader took any "ok" in an answer as a yes, so
`Set-Cookie:` alone would have been one. The old HamQTH request
(`{"key":..,"adif":..}`) was wrong and is replaced by the one its page describes.
A service's words are shown and kept only if the login is not in them.

**Screens** (`logsend_svcui.c`): SEND > the row QRZ, eQSL, ...; the five; one of
them; HELD; LOGIN. English and Japanese.

**Shared files changed:**

- `wifi/tcp_stream.c`: its two rings are zeroed before they go back to the heap,
  and its stack buffer after a send over a checked link. Used by APP.BIN and
  every app with a link. A request with a login went through them.
- `apps/logsend/logsend_net.c`: `ls_net_post()` takes a host, port, path and extra
  headers. LoTW's request is the same, byte for byte.
- `crates/shackbox-ffi`: `sbx_tq8_seal_while()`, which seals any bytes and can be
  stopped. The header is copied to `firmware/src/include/`.
- `LOGSEND.CFG` is version 3 (the day each service was switched ON). Version 2 is
  read; an older LOG SEND reads version 3 as all OFF.

## New callbacks, for the stack check

The worker (`ls_task`, 8192 words; `apps/pages.mk`, `LOGSEND_JOBS`, all added):

| Called through | Functions |
|---|---|
| `ls_job_start(fn)` | `ls_rec_run_look`, `ls_rec_run_send`, `ls_rec_run_again`, `ls_rec_run_save`, `ls_rec_run_forget` |
| the library's `go` | `rec_go` |
| `ls_net_post()`'s `begin` | `rec_begin` |
| `log_through()`'s record callback | `rec_record` |
| `lsr_sta()`'s line callback | `rec_sta` |
| `sbx_logj_read()`'s callback | `rec_read` |
| `logsend_seal_random()`'s source | `random_in` (was there, now reached from the worker's new job too) |
| the table of request builders in `ls_req_build()` | `body_qrz`, `body_eqsl`, `body_clublog`, `body_hamqth`, `body_wavelog` |

The deepest new path is likely `ls_rec_run_save` or `ls_rec_run_send` > the
library's PBKDF2 and AES (as `ls_run_sign` has). `sbx_tq8_seal_while` holds a
128-byte secret and the key schedule on the stack.

The card's task, through `ls_on_card()`: `c_logins_load`, `c_logins_save`,
`c_logins_forget` (`logsend_rec.c`). Their buffers are static; they call
`fat_wipe`, `fat_write`, `fat_load`. **These are not in `LOGSEND_JOBS`**: check
that task's margin for them.

The screen's task (LVGL events and keyboard answers): `on_one`, `on_phrase`,
`on_send_all`, `on_forget`, `on_switch`, `on_send_one`, `on_list`, `on_again`,
`on_login`, `on_more`, `on_field`, `on_typed`, `on_save`, `on_first`,
`on_second`, `go_save` (`logsend_svcui.c`) and `on_others`
(`logsend_sendui.c`). The largest local there is a line of text, `LANG_LINE_MAX` + 96 = 576 bytes, as
on SEND's own page.

No `strncpy`. The worker's and the card's new code have no large local; their
buffers are static.

## Tests

Everything ran against made-up servers on the PC: the tests stand in for
`tcp_stream.h`, so no test has a way to a network. Logins, calls (Q prefix) and
answers are made up.

| Test | Checks | Failed | What it is for |
|---|---:|---:|---|
| `test_logsend_rec` (new) | 33,674 | 0 | the five from a card image to a server and back: each contact at most once over answers, silence, a broken line, STOP at every step and a power cut at every write; nothing sent with a switch OFF, no login, an unchecked server or no Club Log key; the login file with a power cut at every write and every byte damaged; no login left on the card in the clear, in `LOG.STA` or in RAM |
| `test_logsend_send` | 3,103 | 0 | each service's request and every kind of answer |
| `test_logsend_flow` | 6,737 (5,272 before) | 0 | the screens: all OFF as delivered, a login typed and left by six ways at four steps |
| `test_logsend_run` | 13,183 (12,670 before) | 0 | LoTW's sending, as it was |
| `test_logsend_queue` | 321 (310 before) | 0 | the queue's reasons |
| `test_tcp_stream` | 197 | 0 | the rings are zeros when they go back |
| `test_cert_card`, `_job`, `_load` | 5,595 | 0 | unchanged |
| `test_sim_logsend.py` | 454 | 0 | 17 new pictures in English and in Japanese: nothing off the screen or over other text |
| `test_tx_paths.py` | 84,089 | 0 | not changed |
| `cargo test -p tq8 -p shackbox-ffi` | 377 tests | 0 | 1 ignored, as before; clippy clean for this change |
| `test_services.mjs`, `test_ideas.mjs` | 133, 1,261 | 0 | `docs/SERVICES.md` and the site agree |

The whole `make test`: 26,289,217 checks, 5 failed. Four of them fail on the
unchanged branch too (26,249,990 checks, 4 failed there): `test_meter_draw`,
`test_layout_mem`, `test_cert_page` and `test_format_subset`
(`apps/js8/js8_app.c:312`). The fifth, `test_sd_paths`, was this job's (the
User-Agent looked like a card path). It is fixed and passes alone, 262 checks;
the whole run was not repeated after that one-line change.

To see that the new test catches mistakes, the code was broken on purpose in four
ways (no `SENT` before sending, the login left in a service's words, no wiping at
the end, "in doubt" sent again): each failed 10 to 2,420 checks. The test also
found a real mistake in this job's first version: a saved login could not be
opened again.

Not run: the ARM build, the stack check on it, the rest of the workspace's cargo
tests, and the C tests that need an Open705 checkout. Rust 1.97.0 could not be
downloaded here; the installed stable (cargo 1.100.1) was used.

## Not done

- **Nothing was tried on a radio or at a real service.** The answers come from the
  services' own pages.
- **Wavelog's answers are not described** in its documentation. Only a 2xx with
  `"created"` in it is a yes; anything not understood is "in doubt", so the worst
  case is a contact that needs TRY AGAIN. See a real server's answer first.
- No automatic sending: always a touch and the passphrase.
- No confirmations are read back from these services.
- Editing or deleting a contact on the radio does not change it at a service.
- Wavelog's newer API (v2) is not used.

## What the merge needs

1. **Rebuild the library** for the ARM: `sbx_tq8_seal_while` is new. LOGSEND.BIN
   does not link without it.
2. **The ARM build**: LOGSEND.BIN's size, its RAM (about 21 KB of new static data
   by the PC's sizes), and the stack check with the callbacks above.
3. **Root certificates.** `logbook.qrz.com`, `www.eqsl.cc`, `clublog.org` and
   `www.hamqth.com` are not in `tools/ca_roots/roots.json` nor
   `wifi_roots_der.h`. This session could not see their chains and did not guess.
   On the laptop: look at each chain (a TLS connection, no request sent), compare
   the root's SHA-256 with its owner's page, add the hosts and any new root, and
   run `test_tls_roots`. Until then SEND ends "could not check that the server is
   the real one", with nothing sent.
4. **Bruce decides: Wavelog's root.** The server is the owner's own, so no host
   can be listed. One way: let that host be checked by the ISRG Root X1 that is in
   the radio already (Let's Encrypt), and say so on the page. Servers with another
   root would stay out.
5. **Bruce asks Club Log** for the key (above).
6. Set `SBX_MODES_HOST_LIB` when running `make test`. Without it
   `test_logsend_run`, `_flow`, `_rec`, `test_cert_card` and others print
   "skipped", as before this job: the Makefile reads the variable before its own
   default is set.
7. Likely merge conflicts: `ui/lang/en.txt`, `ja.txt` and the generated tables
   (run `python3 tools/lang.py gen` again), `src/Makefile`, `apps/pages.mk`,
   `docs/SERVICES.md` with `site/services/index.html`, `docs/BETA4_RADIO_TESTS.md`.
8. The radio steps 28 to 35 in `docs/BETA4_RADIO_TESTS.md`. 28 to 34 need no root
   certificate and no account.

Worth knowing: the Wi-Fi log names the host of each link, so a Wavelog server's
name is in `LOG.TXT` (never the login or key). Pressing PTT or pulling the card
ends an upload, as it does LoTW's.

## Seen, not changed

- `make sim` does not link on `cloud/b4-rc-next`: `app/aprs_map.c` and
  `app/js8_inbox.c` call functions that the simulator's sources do not have. For
  the pictures here LOGSEND-sim was linked with the library's PC build and an empty
  stand-in for the map drawing; neither is committed.
- The old `ls_http_reply()`, `ls_http_request()` and `ls_send_one()` in
  `logsend_send.c` are called only by their test now.
