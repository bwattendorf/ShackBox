# Winlink

Winlink mail on the radio: MENU > PACKET > WINLINK (the mail) and
MENU > PACKET > WL GW (the gateway list). The protocol (B2F, its
LZHUF compression, the ;PQ:/;PR: login, the gateway list's reader and
card file) is ShackBox's library's (shackbox-modes `crates/winlink`,
`crates/wlgw`; `shackbox_winlink.h`, `shackbox_wlgw.h`). The firmware
keeps the mail on the card, runs the sessions and draws the pages. Since
beta.4 they are card apps, WINLINK.BIN and WLGW.BIN (docs/APPS.md): each joins
Wi-Fi itself, and nothing of them runs while ShackBox does.

**Not tried on a radio yet.** Everything below runs in the host tests
(`tests/test_wl_text.c`, `test_wl_run.c`, `test_wlgw_run.c`,
`test_tcp_stream.c`, `test_ardop.c`) and the simulator
(`sim/scripts/app_winlink.txt`, `app_wlgw.txt`); the radio checks are at the end.

## The mail (MENU > PACKET > WINLINK)

| key | |
|---|---|
| INBOX / OUTBOX / SENT | the box listed (newest first); a row opens the message |
| NEW | a new message: TO (call signs or `name@domain`, up to 4, `;` between), SUBJ, TEXT on the keyboard; SEND puts it in the outbox (it needs the GPS's time for its date); REQ puts the gateway list's request there instead (below) |
| ROUTE | the CMS over Wi-Fi, or an ARDOP gateway (its call typed) |
| PASS | your Winlink password, typed masked (below) |
| CONNECT / STOP | the session: the outbox goes, new mail comes into the inbox; the two lines show the state, the message under way and the counts |

A message read: DELETE; in the inbox, LIST reads a catalog reply's
gateways into the gateway list.

Messages bigger than 64 KB offered by the CMS are left there (deferred)
and come another time from a PC. The list keeps the newest 160 messages
of all boxes.

### On the card

`\SHACKBOX\WINLINK` (docs/SD_LAYOUT.md), one file a message:
`I0000042.WLM` inbox, `O0000007.WLM` outbox, `S0000007.WLM` sent (the
outbox file renamed once the gateway took it). Each is a 128-byte head
(the message ID, sizes, date, From/To, subject, CRC-32; `src/apps/winlink/wl_msg.h`)
and the message as Winlink sends it, LZHUF compressed. The folder is
private: it is your mail.

## Routes

1. **The CMS over Wi-Fi (TELNET)**: `cms.winlink.org` port 8772, plain TCP
   as Winlink's own telnet route is (Bruce, 2026-12-18: unencrypted login
   is acceptable). The radio answers `Callsign :` with your call (SET:
   FT8 call, console `ft8 call`) and `Password :` with `CMSTelnet` (the
   CMS's fixed telnet word, not your password), then the B2F session
   logs in with the ;PQ:/;PR: challenge. **No radio, nothing keyed.**
   The connection is `wifi/tcp_stream.c` (one long TCP connection both
   ways, its rings from the heap while open).
2. **An RMS gateway over ARDOP**: the B2F session over the ARDOP session's
   byte stream (`ardop.h` `ardop_data_*`). CONNECT on the WINLINK page
   opens the ARDOP session with `ardop_connect()`, exactly as ARDOP's own
   CONNECT: the operator's touch, Transmit ON, every ARDOP lock and
   TXG_SRC_ARDOP's limits (docs/TX_STATUS.md). **`GEN_TX_BENCH_ARDOP` is 1
   for the release candidate (Bruce, 2026-12-25): it keys behind Transmit
   ON and the ARDOP locks; the on-the-air bench check into a dummy load is
   still to be done, and `gen_tx lock ardop` shuts it until a restart.**
   When the mail is
   over the page ends the ARDOP session in order (DISC and the CW ID);
   STOP or closing the page does too.
   How a real gateway behaves, and the bench before the first one:
   docs/ARDOP_FIRST_CONTACT.md. A cut message is sent again whole (B2F's
   RESUME is not used). The hour's 240 frames are about 11 to 16 minutes of a
   busy session.
3. Other routes (VARA, Pactor, packet) are not built here: VARA runs on a
   PC (docs/USB_AUDIO.md, PC TX).

### Another modem

The page and the session know a modem only as `wl_modem`
(`src/apps/winlink/wl_link.h`): open, close, connect, disconnect, read, write,
state, speed, and why it ended. ARDOP's is `wl_link_ardop.c`. A new modem
writes its own `wl_link_NAME.c` and builds its own app with the WINLINK page
in it (`src/apps/pages.mk`, as WINLINK_PAGE and ARDOP's files do today).

**One app, one RAM.** The mail session and the modem run in the same card
app, each with its own buffers, and hand bytes over in memory. There is no
hand-over between two apps and no file between them: one app's RAM is gone
when the next one starts. So a modem must leave room for the session (about
22 KB from the heap while the page is open, and more while a message is
packed or read).

The order follows CLAUDE.md "More decisions": the CMS over Wi-Fi first
(no RF), ARDOP next, behind its locks.

## The gateway list (MENU > PACKET > WL GW)

The nearest first from the GPS's position (else the middle of your grid,
SET: FT8 grid), 16 at most: call, frequency, mode, distance (km) and
bearing; the lines above say where from and the list's age.

| key | |
|---|---|
| BAND | all, 80 m, 40 m, 30 m, 20 m, 17 m, 15 m, 10 m, 2 m, 70 cm |
| MODE | all, ARDOP, Pactor, VARA (HF and FM), packet |
| a row | **TUNE**: the receiver to the gateway's dial frequency (USB, or FM for VARA FM and VHF packet). Receive only: it never keys |
| REFRESH | the list fetched from Winlink's web API (below); STOP while it runs |
| IMPORT | `\SHACKBOX\CONFIG\WLGW.JSN` read (below) |
| SETUP | KEY (your API key, typed masked), AUTO ON/OFF, the hours between (12 h to 30 days), FORGET (the key removed) |

EXIT goes a step back, as the page's return key does: the key's keyboard
closed (what was typed is not kept), then SETUP back to the list, then out
of the app. SETUP is also a row of SET > App Settings (docs/MENUS.md):
opened from there, closing it goes back to that list.

The list is kept on the card as `\SHACKBOX\CONFIG\WLGW.BIN` (the
library's SBXWLGW1 format; Bruce, 2026-12-18: caching it is allowed). A
new list replaces it only when it was read whole (written as `WLGW.TMP`
first).

### Where a list comes from

- **REFRESH: Winlink's web API**, `POST https://api.winlink.org/gateway/status.json`
  with **your own API key** (each ham asks a Winlink administrator for
  one; ShackBox ships none and never uses another program's). Over Wi-Fi
  only. The API needs HTTPS: the Wi-Fi module (TI SimpleLink) makes the
  TLS connection and checks the server's certificate against its own
  store, with the GPS's date. If it cannot check the certificate the
  connection is refused **before the key is sent** ("not verified").
  **Untested on the radio**: whether the module's certificate store holds
  the root api.winlink.org uses is the first radio check. If it does not,
  use IMPORT.
- **IMPORT: `WLGW.JSN`**, the same answer saved on a PC: on the PC, with
  your key, `curl -d "key=YOURKEY&Mode=AnyAll&HistoryHours=48&ServiceCodes=PUBLIC"
  https://api.winlink.org/gateway/status.json > WLGW.JSN`, then copy it
  into `\SHACKBOX\CONFIG`. The file stays; IMPORT again after a new one.
- **Over the air: a catalog request.** NEW, REQ puts a message to
  `INQUIRY` with subject `REQUEST` and body `PUB_PACTOR` in the outbox;
  the CMS answers with mail. Open the reply in the inbox and touch LIST.
  **Untested against a real reply**: Winlink does not publish the reply's
  format (Bruce, 2026-12-18), so the reader (`src/apps/winlink/wl_cat.c`) is
  forgiving: a line is kept only when it has a call sign and a frequency
  inside the IC-705's amateur bands; a grid or latitude/longitude and a
  `[mode]` are read when there; every other line is skipped.

### Automatic refresh

SETUP: AUTO OFF by default (Bruce, 2026-12-18). When ON, the list is
fetched again when it is older than the hours set (24 by default, 12 at
least), only over Wi-Fi, only with a key, only while WL GATEWAYS is open,
and tried at most once in that time even when it fails.

## Secrets

- **Your Winlink password** is typed on the radio (PASS), kept in RAM
  only: never on the card, never in the log (`log_secret` masks it in
  any line), gone at EXIT or when you type an empty one. It is lent
  to the library only when the gateway's ;PQ: challenge comes; only the
  MD5 answer goes out, never the password.
- **Your API key** is typed on the radio (SETUP, KEY, masked) and saved in
  `\SHACKBOX\CONFIG\WINLINK.TXT` as `KEY=`, like the Wi-Fi password in
  WIFI.TXT: the screen only says "set" or "not set", the log masks it,
  and it is sent only to api.winlink.org, inside TLS. You may also type it
  into WINLINK.TXT on a PC.
- The CMS telnet word `CMSTelnet` is Winlink's public telnet login, not a
  secret.
- No key, password or real call is in the code, the tests or the logs;
  the tests use N0CALL and K1ABC and made-up grids.

`WINLINK.TXT`:

    KEY=
    AUTO_REFRESH=OFF
    REFRESH_HOURS=24

## Memory

The pages take their memory from the heap while open (the message list
about 22 KB, a job's buffers, the gateway list's about 14 KB, the TCP
connection's two 4 KB rings) and give it back when closed. The libraries'
own state is static.

## Radio checks

None of this has run on a radio. In order:

Wi-Fi, no RF:

- [ ] Card: a message written (NEW, SEND) lands as `O0000001.WLM` in
      `\SHACKBOX\WINLINK`; the list survives a restart.
- [ ] PASS typed; after a session: the password nowhere in
      `\SHACKBOX\LOG` (search for it).
- [ ] CONNECT over Wi-Fi with your account: "Logging in", then "Mail";
      the outbox message goes to SENT; mail sent to you from another
      station arrives in the inbox and reads correctly.
- [ ] A wrong password: "Refused: ..." and nothing else sent.
- [ ] Wi-Fi off mid-session: "Connection lost", the outbox message stays
      in OUTBOX.
- [ ] REFRESH with your own key: the TLS connection verified (if "not
      verified": the module's certificate store lacks the root; note the
      code shown and use IMPORT); the list's age "0 h"; distances
      plausible from the GPS's position.
- [ ] The key: SETUP shows "set" only; `\SHACKBOX\LOG` has no key; FORGET
      empties `KEY=` in WINLINK.TXT.
- [ ] IMPORT of a `WLGW.JSN` saved on a PC: the same list.
- [ ] AUTO ON, REFRESH_HOURS=12 on the card, the list over 12 h old: one
      refresh on opening the page with Wi-Fi up; none without Wi-Fi, none
      with AUTO OFF.
- [ ] A row: the receiver tunes to its dial (USB or FM); the TX lamp
      never lights.
- [ ] REQ: the catalog request goes at the next CONNECT; the reply's LIST:
      what was kept (note the reply's format for the reader).

ARDOP (only after the ARDOP bench checks pass: docs/ARDOP_FIRST_CONTACT.md,
part A; a second station as the gateway, both into dummy loads):

- [ ] ROUTE ARDOP, the gateway's call, CONNECT: ARDOP's CONNECT (the CW ID,
      ConReq), then the B2F login and the mail; then DISC and the ID.
- [ ] STOP mid-session: the transmitter off at once; the page says to
      identify by hand.
- [ ] The page closed mid-session: the session ended in order, the
      ARDOP task gone, `heap` as before.
