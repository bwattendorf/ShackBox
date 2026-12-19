# MENU > DIGITAL > FIELD DAY: a log shared across the tent

Every IC-705 running ShackBox on the same Wi-Fi network keeps the same
Field Day log, the same dupe list and the same score. A contact logged on
one radio shows up on all the others within a few seconds.

**This page logs only.** It reads the radio's frequency and mode when you
log, and never keys the radio, tunes it or changes a transmit setting.

## Using it

1. Join every radio to the same Wi-Fi network (SET > WLAN Set; the network
   console does not need to be on).
2. Open MENU > DIGITAL > FIELD DAY and touch **NODE**. Give each radio its
   own number, 1 to 255 (up to 16 radios in one network). The others then
   send this radio the log they hold. The node is kept in the settings:
   next time the page opens with it already set.
3. **LOG**: type their call sign, then their class and section as
   `2A CT`. It is logged with the radio's frequency (band) and mode, and
   GPS time when the GPS has a fix. A dupe is said, and logged but scores
   no points.
4. **CHECK**: type a call sign to see if it is a dupe on this band and mode
   before calling them.
5. **STRIKE**: strikes out this radio's newest contact (a mistake). The
   strike is itself an entry and goes to the others.

The info line shows the node, the frequency, the mode group (CW, PH for any
voice mode including digital voice, DG for RTTY) and the network state. The
tally line shows contacts, CW / phone / digital counts, dupes, struck-out
contacts and points before the power multiplier (phone 1, CW and digital 2).
The rows show the newest entries first, as `node-number frequency mode call
class section`.

## How it stays in step

Each radio numbers its own entries 1, 2, 3 ... Every 5 seconds each radio
broadcasts a STATUS saying how many entries of every node it holds; a radio
that is missing some asks for them. Messages may be lost, doubled or come
out of order; the gaps are filled from the STATUS messages. The rules and
the messages are shackbox-modes' `fdnet` (UDP port 52705, broadcast to the
network's broadcast address).

The network runs only while the page is open. Closed, nothing is sent or
heard; opened again, the others send what was missed.

**Numbering after a restart.** This radio's highest own entry number is
written to the card (SETTINGS.BIN, with the node) after each contact,
strike-out, and own entry heard back from the others. When the page opens
the library is told it, so the next contact is numbered after the ones the
others already hold, at once: LOG and STRIKE never wait for the others.

## Limits, said plainly

- **The log itself is in RAM only.** Only the node and this radio's last
  entry number go to the card. A radio that restarts gets the log back from
  the others, but if every radio is turned off, the log is gone. Keep a paper log or export from a PC logger
  as a backup until a card copy is added.
- **Setting NODE again starts this radio's log over** (the others send it
  back). Do not give two radios the same node number: their entries would
  clash.
- **Sections are not checked against the ARRL/RAC list**: any 2 to 4
  letters (or DX) are taken.
- **Power multiplier and bonuses** are not counted here (the score is
  points before them).
- **RAM**: the log (up to 1024 entries, about 42 KB) is lent from the heap
  only while the page is open (the network on), and given back when it
  closes; the library's own static log is not linked. If the heap has no
  room the page says so and the network stays off. Closed and opened
  again, the log starts empty and the others send it back.
- **Not tested on radios yet.** The firmware's side is host tested
  (`src/tests/test_fd_net.c`) and the library on the PC with simulated
  lossy networks of up to four nodes. Whether the Wi-Fi module passes
  broadcasts both ways has to be checked on two radios.

## To check on the radios (no transmitting needed)

1. Two radios on one Wi-Fi network, nodes 1 and 2: a contact logged on one
   shows on the other within about 5 s.
2. Log the same call on the same band and mode on both: the later one
   shows DUPE on both.
3. Close the page on one, log on the other, open it again: the missed
   contacts arrive.
4. Restart one radio and open the page (the node is kept): log a contact
   at once; it is numbered after its earlier ones on the others too, and
   its earlier contacts come back.
5. A third radio with no GPS: contacts log with time 0 and still sync.
