# The Bluetooth module's frames

The IC-705's Bluetooth module (IC1131, Hosiden HRM1016) runs its own
firmware. The main CPU talks to it over SCIF4 (about 77 kbaud, 8N1) in
frames like CI-V:

    FE F1 cmd data.. FD

F1 addresses the module and its answers; data bytes FA..FF go as FF and
the byte's low nibble. Frames with another address carry a paired data
device's CI-V (not handled by ShackBox). Wiring and start-up:
`src/drivers/bt.c`.

Where this comes from:

- **[HW]** seen on the radio with ShackBox (2026-12-12, the owner's PTT
  headset): 00, 01, 07, 08, 0C, 0E, 0F, 12, 15, 16, 17, 18, 1A, 1B, 1E,
  1F, 20, 21.
- **[FW]** read from how stock firmware 1.41 builds each frame it sends
  (one function per command, each filling the send buffer after `F1`) and
  takes each it gets (a table by command); the search, pairing and
  question frames below are only from there and have **not been seen on
  the radio yet**. Nothing of Icom's is in this repository: the image was
  decoded locally with `decoder/` from the owner's own update file, and
  only the frames' layout is written down here.
- **[manual]** Icom's IC-705 Basic Manual, specifications: Bluetooth
  profiles HFP, HSP, SPP and GATT (serial, Low Energy); up to 5 paired
  devices, headsets and data devices at most 4 of them.

Stock's own words for these (strings in its image): SEARCH HEADSET,
SEARCH DATA DEVICE, Now Searching..., Re-search, Enter the PIN code.,
Enter the following passkey on, Enter the following passkey., Confirm the
following passkey is, Pairing is completed., Pairing failed.,
<<Pairing Reception>>.

## Search (ShackBox: SEARCH, `bt scan`)

| | frame | |
|---|---|---|
| to it | `02 m` | search; stock sends m = 0 from SEARCH HEADSET, m = 1 from SEARCH DATA DEVICE, then waits 20 s |
| from it | `02 addr(6) class(3) name(..16)` | a device found; name until FD, at most 16 |
| from it | `03 s` | the search ended |
| to it | `04` | stop the search (stock, on its STOP, then waits 125 ms) |

Stock keeps every `02` in a list of 10 (address, class, name) with no
class test; a name starting `ICOM BT-` is marked as Icom's, and in the
data device search every entry is marked a data device. So a device
missing from stock's list was not reported by the module for that m, or
not heard at all. Whether the module itself leaves devices out (by class
or profile) for m 0 or 1, and what other m do, is not known.

No signal strength (RSSI) is in the frame.

## Pairing (ShackBox: PAIR, `bt pair N`)

| | frame | |
|---|---|---|
| to it | `05 addr(6) class(3)` | pair with a device found (stock then waits 22.5 s) |
| from it | `06 addr(6) t [up to 6 bytes]` | it asks: t 0 a PIN; t 1 and 2 a passkey (6 bytes, shown; stock has one screen for each) |
| to it | `06 00 PIN..` | t 0: yes, with the PIN's digits (up to 16) |
| to it | `06 00` / `06 01` | t 1, 2: yes / no; `06 01` also no to a PIN |
| from it | `05 s x addr(6) class(3) [1 byte] name(16)` | the pairing ended; s 0 taken for paired [inferred] |

Then `0C` reads the paired list again (one `0C i n kind addr class .. name`
per device, [HW]).

## Other commands stock sends [FW]

`00` (off), `01 b`, `02 b`, `04`, `05`, `06`, `07 p addr auto` (connect),
`08 a b addr` (disconnect), `09 b`, `0A b`, `0B`, `0C`, `0D addr`, `0E b`,
`0F`, `10`, `11`, `12`, `13 name(..16)` (its name), `14`, `18 b b b b`,
`1A addr`, `1B addr`, `1C addr b`, `1D addr b`, `24`..`28 b`, `29`, `35 b`,
`80 b`, `81 data..`, `83`, `84`, `85 b`.

Stock takes from it: `00`..`03`, `05`..`08`, `0C`..`23`, `27`..`29` and
`82`. `82` carries up to 60 bytes of data, kept in a ring of 4, and `81`
sends data the other way: a data channel (the SPP / GATT serial device's
data). None of them looks like a keyboard's (HID) reports.

## A Bluetooth keyboard: what is known

- The manual's profiles are HFP, HSP, SPP and GATT serial: no HID.
- No frame stock sends or takes carries key reports; the one data channel
  (`81` / `82`) is the data device's serial link.
- Stock has a screen for a passkey to type on the other device ("Enter the
  following passkey on"), which is what pairing a keyboard looks like, so
  the module's pairing may accept a keyboard; whether it would then carry
  anything from it is not known.
- Stock 1.40's search did not list the owner's keyboard (in pairing
  mode, next to the radio, twice; it listed a headset only; which search,
  headset or data device, is not known).

- On the radio with ShackBox (search and pairing as above): `bt scan
  20` found the keyboard in the data device search only (02 01), class
  00 25 40; `bt pair` ended `05 00` with no question asked; the paired
  list (0C) then had it, kind 01; after a restart the module answered
  `0E 01` with its address (its data device partner) but connected only
  the headset, and nothing came while keys were pressed.
- Next: `bt connect N [P] [A]` sends stock's connect (`07 P addr A`) to
  it; see below.

So **HID over this module is unproven, and unlikely**: a keyboard input
path is not built. The tests below find out whether the module hears the
keyboard at all, and whether a pairing gets anywhere; if a keyboard ever
pairs and something comes in a frame ShackBox does not know, `bt log on`
shows it.

## Testing on the radio (the owner's laptop session)

Console over USB (or Wi-Fi). Addresses in the log and on the console show
as `xx:xx:xx:xx:` and the last 2 bytes; the page shows them whole.

1. `bt st`: on 1, started 1. If not: `bt on`, wait 10 s.
2. `bt log on` (every frame to the log, addresses masked).
3. Keyboard in pairing mode, next to the radio.
4. `bt scan 20` (02 00 for 20 s, then 02 01 for 20 s). Wait 45 s.
5. `bt found`: each device, its class and kind. Is the keyboard there
   (kind keyboard, class xx 05 40 or xx 05 c0), in which search (0, 1)?
6. If it is not there: `bt scan 30 0`, then `bt scan 30 1`, `bt found`
   after each; then, for research only, `bt scan 15 2` and `bt scan 15 3`
   (m values stock never sends; the module may answer with an error or
   nothing). Note what `bt found` and the log say.
7. If it is there as N: `bt pair N`, then `bt found` every few seconds.
   When it says "it asks (type 1 or 2): ... 123456", type those digits
   on the keyboard and Enter, then `bt accept` (for type 0: `bt accept
   0000` or the keyboard's PIN). Wait for "last pairing".
8. `bt off`, `bt on`, wait 10 s, `bt st`: is the keyboard in the paired
   list (SET > Bluetooth Set, PAIRED)? Press keys on it for a minute with
   `bt log on`.
9. `bt log off`, then get the log (`python3 tools/ic705_update.py --get
   LOG.TXT`) and send it: the `BT <` / `BT >` lines, `BT found`, `BT
   asks`, `BT pairing` lines.

### A connect to the paired keyboard

Stock's connect is `07 p addr auto` (0x20016b90). Its p: 4 for a paired
entry of kind 4, 2 for kind 2, else 0, 1 or 2 from two more bytes of the
entry; its auto: 1 from its start-up's connects (ours to the headset:
`07 00 addr 01`), 3 from its other caller. What p and auto mean is a
guess. Its answer: `07 00 ..` connected, `07 01 20 ..` not.

1. `bt connect`: the paired list, numbered, with each one's kind byte.
2. `bt connect N` (p 1, auto 1), the keyboard's number. The headset is
   left alone and every frame from the module is logged until `bt
   disconnect N` or `bt off`. Wait 15 s; type on the keyboard; `bt
   connect` (its 07 answer, connected, frames new to us, 82 count).
3. `bt disconnect N`, then the same with `bt connect N 2`, `bt connect N
   0`, `bt connect N 1 3`, `bt connect N 2 3`.
4. `log`: the `BT <` lines after each `BT: console connect`; an 82 with 8
   bytes (or 9, starting a1) after a key would be a keyboard report.

Frames ShackBox does not know, 82 among them, are logged in full from
each start without `bt log on` (200 at most).

The same on the screen: SET > Bluetooth Set, SEARCH (STOP ends it),
touch the keyboard, PAIR, then the status line's passkey and YES.

The radio's headset connects stay off while a search or pairing runs; the
module is never asked to transmit anything on the radio's RF side, and
nothing here keys the radio.
