# LOG SEND, the sending half (cloud/b4-log-upload, then b4-logsend-radio)

docs/LOGGING_DESIGN.md C3, C4 and B4: the logged contacts signed on the radio
and sent to LoTW. The cloud branch (to `9dd70108`) made the pieces; the merge
into `b4-logsend-radio` found that no piece called another on a radio, and
made the sender. This page says what there is now. Loading a certificate is
[b4-log-cert.md](b4-log-cert.md).

Made-up certificates and Q-prefix calls only; nothing has contacted LoTW or
any other service; no GPL/LGPL/AGPL source read (TQSL included); no transmit
code changed, and the sending code names no transmit entry point.

## What happens when SEND is touched

Wi-Fi joined, Sending and LoTW ON, a certificate loaded, the time known:

1. The page has read `LOG.ADI` and `LOG.STA` already (in the app's worker) and
   shows how many contacts wait, are in doubt, taken, refused and held. The
   HELD list has each one's reason.
2. SEND asks for the certificate's passphrase on the radio's own keys. One
   press takes the contacts of one certificate, 10 files of 100 at most.
3. The worker opens the seal, signs, writes each file to
   `\SHACKBOX\LOGS\TQ8`, and notes it and its contacts as SIGNED in `LOG.STA`,
   in one append. From then on they are never put in another file. STOP is
   looked at before each contact.
4. The key and the passphrase are zeroed. Only then is the connection made:
   `lotw.arrl.org`, port 443, TLS, the server's certificate checked.
5. If the module can not check the server, **nothing is sent**, and nobody can
   allow it. The page names the signed file and where it is, and says that it
   can be uploaded on the LoTW web site from a PC. It also says why, with the
   module's error number. If the module had no root certificate to check it by
   and SET > WLAN Set > Root certificates is OFF, the page says that and has
   the key **WLAN SET**, which leaves the app for that page
   ([b4-wifi-roots.md](b4-wifi-roots.md)).
6. The contacts are marked SENT in `LOG.STA`, on the card, before the first
   byte goes. LoTW's answer makes them taken or refused.
7. No answer, a cut line, the power gone in between: in doubt. The same file
   goes once more an hour later at the next SEND, then only after TRY AGAIN.
   The contacts are never signed anew meanwhile. LoTW ignores a contact that
   it has already, so a second copy of a file does no harm.

## Signed and not sent

**SIGN TO CARD** does steps 1 to 3 and stops there: no Wi-Fi, no switch. It
needs the clock, for the file's name and the certificate's end.

A signed file waits on the card, over a power-off too, and needs no passphrase
again. SEND sends those that wait before it signs anything new. **FILES** (there
only when one waits) lists them, 32 at most, and those in doubt:

- **TRY AGAIN**: that same file now, with the same checks as SEND.
- **MARK AS SENT**, asked twice: the owner uploaded it himself. Its contacts
  get SENT for the rest of the radio and BYHAND for this app; the page counts
  them as "Sent by you". It is never sent, and they are never signed again
  unless one is edited in something that LoTW gets.
- **SIGN ANEW** in place of TRY AGAIN, only for a file that is not on the card
  any more: its contacts wait again. Nothing else brings them back, because
  the file may have been moved to a PC and uploaded there.

## CHECK LINK

Connects to `lotw.arrl.org` as step 4 does, looks if the server was checked,
and closes. It gives the connection not one byte, and asks for no switch, no
certificate and no passphrase; Wi-Fi and the time are needed. It says YES (by
ShackBox's root, or by the module alone) or NO with the reason and the module's
error number. `logsend link` on the console asks for the same, over USB only;
`logsend` shows how the last one ended.

## The switches

All OFF: a new card, another radio's card, after a settings reset, and when
the card did not take a change. They are in `LOGSEND.CFG`, which counts only
while the radio's own settings (byte 921, `logsend_set`) have the tag that is
in the file, a new one (1 to 255) at every change. So a card with its switches
ON is OFF in a radio that never set any, in one that did (it has another tag;
once in 255 it is the same: one byte is what there is), and so is an older
copy of the card's file in the same radio. `ls_run_with()` hands the switches to the
worker, which looks at them again before each connection. The byte that was
once "Server not checked" in `LOGSEND.CFG` is written 0 and not read.

**QRZ, eQSL, Club Log, HamQTH and Wavelog are not in this version.** Their
request builders and answer readers are here and tested
(`logsend_send.c`), and nothing calls them on a radio: each needs a password
or a key sent, so a checked link, and a page to type it in. The SEND page
says that instead of showing switches that do nothing.

## The files

| File | What |
|---|---|
| `logsend_rows.c` | a log record to LoTW's fields; why it is held; where it was made (the place stored at LOAD: grid, state, county, zones) |
| `logsend_queue.c` | the gate and the never-sent rules; `LOG.STA`'s lines |
| `logsend_run.c` | the worker's jobs: look, sign, send, one file, mark, sign anew, try again |
| `logsend_net.c` | one POST over `wifi/tcp_stream.c` |
| `logsend_sendui.c` | the SEND screens and the switches |
| `logsend_send.c` | `LOGSEND.CFG`; the other five services' requests (not used yet) |

`LOG.STA` is the library's file (docs/LOGGING_DESIGN.md C2), so its lines are
the library's: `S|id|rev|SERVICE|STATE|yyyymmdd*HH`. Five more kinds are
this app's and other readers skip them: `K` the sum of a contact as it was
sent, `N` what the service said, `Q` a service stopped or cleared, `G` a
contact in a signed file (SIGNED, or BYHAND), `B` a file and how it stands.

## Never sent

A repeater, internet, EchoLink or IRLP contact; one whose time was typed or
held and not confirmed; one with no matching certificate, or after the
certificate's end; one with no known place; a mode LoTW does not have; a
satellite contact without both the satellite's name and `SAT`; a certificate
loaded without its public half (`Cn.DER`: load it again).

## What the merge found in the cloud branch

- No sender: `ls_lotw_build` was named in this page and was not there; SEND
  showed a note. `tcp_stream.c` was not linked, so a card app had only
  `kit_wifi.c`'s stand-ins.
- `LOG.STA` in a format of its own, in CONFIG, that neither the LOG app nor
  the library could read, with the services numbered differently.
- The card read from the screen's task, 64 bytes at a time into the stack:
  the driver writes whole sectors of 512.
- Contacts older than the certificate refused though inside its QSO dates:
  every log after a renewal.
- The logbook's mode names (DATA, DIGITALVOICE, Q65, ...) refused as unknown.
- The switches outlived a settings reset.

## Tests

`test_logsend_run` (the log to LoTW's answer on FAT16 and FAT32 images with
the real library and a server that is not there; a power cut at every write
of signing, sending and marking; nothing signed or sent twice; no secret on the wire, on the card or in RAM),
`test_logsend_flow` (the screens, every way out of each), `test_logsend_queue`,
`test_logsend_send`, `test_cert_card`; `tools/test_sim_logsend.py` for the
pictures. No test has a way to a real service: the PC tests stand in for
`tcp_stream_*`, and the simulator's never connects.

On the radio: docs/BETA4_RADIO_TESTS.md section 8. **The first real upload is
the owner's own** (B4.7), never a session's.
