# The web keyboard: typing into the radio from a phone or a computer

The radio's web page (`http://<radio>/`) links **Keyboard** in its top bar:
the page `/kbd`, in a new tab. Whatever is typed there goes into the text
field open on the radio: an on-screen keyboard's text area, or a call sign
or number popup. Open the field on the radio first; keys typed while no
field is open are dropped, never kept for the next one.

- Letters, digits and punctuation (printable ASCII), Backspace, Delete,
  the cursor keys, Home and End, Esc (the field's own close) and Enter.
- "A line at a time" sends a whole line when Enter is pressed, for a slow
  link.
- The page shows the field's name and its text; a password field's text
  shows as stars. Nothing typed is logged.
- The radio shows **WEB KBD** at the top right while a page is connected.
- The keys go behind the console password, as the rest of the web page
  (`POST /kbd/keys`, `GET /kbd/state`). With no `CONSOLE_PASSWORD` in
  `WIFI.TXT`, `/kbd` says only that the page is closed and both are `403`.
  (`POST /kbd/keys`, `GET /kbd/state`): the page logs in once (POST /login)
  and is authorised by its session cookie, so the password is never in a
  request URL (web-audit M1, docs/WEB_LOGIN.md).

## It never transmits by itself

Enter is the field's own OK only where that OK sends nothing on the air (a
setting, a call sign, a log entry, a password). Where OK would transmit
(the PSK, RTTY, Olivia and Hell lines, the BBS's send, the APRS beacon
timer, and any field not marked otherwise), the text is typed but Enter is
held back with a note on the radio and the page: press OK on the radio. That
touch then goes through tx_guard as always (SET > Function > Transmit, Max
TX Power, the watchdog). `tools/test_tx_paths.py` checks that no transmit
line is marked.

## Why not a Bluetooth keyboard

The radio's Bluetooth module finds and pairs a Bluetooth keyboard but will
not connect to it (it is not a keyboard host): see `docs/ic705/BT_FRAMES.md`
where that branch is merged. The web keyboard works with any phone or
computer on the same Wi-Fi.

Sources: `src/app/web_kbd.h` (the keys and the rules), `src/app/web_kbd_lv.h`
(the field on the screen), `src/wifi/kbd_page.html`, `src/wifi/web.c`.
