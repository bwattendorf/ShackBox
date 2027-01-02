# Scanner: SCAN > SCANNER (receive only)

A conventional scanner for listening to public safety, weather and other
channels: your own channel list, in groups (police, fire, EMS, weather,
any name you like), scanned with a priority channel, hold, lockout, skip
of a carrier that stays on too long, and a log of what was heard.

**Receive only.** The scanner never transmits. Its code names no transmit
entry point, changes no setting but its own groups and lockouts (below)
and touches neither SET > Function > Transmit nor the power cap; it only
tunes the receiver (`tools/test_tx_paths.py` checks this in the code).

**The law.** Scanner laws vary. Listening is legal in most of the US, but
some states restrict scanners in vehicles (often with an exemption for
licensed amateurs), some forbid using what you hear for a crime, and some
countries forbid listening to public safety radio at all, or passing on
what you hear. Check the law where you are before you use it. You are
responsible for how you use it.

**No list of stations is shipped.** ShackBox comes with no agency's or
repeater's frequencies (SOURCE's built-in sets, below, are the channels of
published band plans): you write your own list (from your own sources; RadioReference's data may not
be redistributed, so it is not included and there is no import from it).

The IC-705 receives about 30-200 MHz and 400-470 MHz, so VHF-high
(150-174 MHz) and UHF (450-470 MHz) systems are in reach; 700/800 MHz
systems are not.

Not tested yet on a radio: the host tests and the simulator only
(`sim/scripts/scanner.txt`).

## On the radio

MENU > RADIO > SCAN (or the SCAN key) has a **SCANNER** key under PROGRAM SCAN and
MEMORY SCAN. It opens the scanner's page and starts the scan:

- It scans what **SOURCE** says (next part); at first
  `\SHACKBOX\CONFIG\SCANNER.CSV` (below). With no such file it scans the
  memory channels (MENU > RADIO > MEMORY) that are in FM, AM or a digital mode, in
  groups by band.
- The top line says what it is doing: SCANNING, RECEIVING, PRIORITY (a
  signal on the priority channel), HOLD, ENCRYPTED: skipped, ALL GROUPS OFF.
  Under it the channel's name, frequency, mode and group (PRI on the
  priority channel), and for a digital call the IDs the decoder gives:
  `TG 100 from 1234567`. On a P25, DMR or NXDN channel that line also
  says the code heard (`NAC 293`, `CC 1 TS 2`, `RAN 5`) and what the
  signal is: VOICE (a call), DATA (the mode's frames, no voice: a
  control channel or data) or NO SYNC (a carrier open 1 s without the
  mode's frames: analog, or another mode, on that frequency). A channel
  with a CODE shows it after its group.
- One key per group: touch it to turn the group off (amber, struck through) or
  on again. While any is off a key at the right says how many, and turns
  them all on.
- With more than one list or set on, the line under the name says which one
  the channel is in, before its group (`FIRE: COUNTY`), and the group keys
  are one list's at a time: the key at their right has that list's name, and
  a touch shows the next one's.
- The last three receptions, newest first, and under them what is on, how
  many channels that is and how long a pass takes.
- **STOP** / **START**, **HOLD** (stay on the channel now), **SKIP** (leave
  it for a minute), **LOCKOUT** (never stop on it again), **UNLOCK n**
  (clear every lockout, the file's included).

Leaving the page leaves the scanner running: a chip at the top of the main
screen says SCANNER, or the channel's name on a signal. A touch on the chip,
or any key on the main screen (but the AF knob, which sets SQL as ever), stops
it, and its memory is given back.

Groups turned off, lockouts and UNLOCK are kept (below)
and come back the next time the scanner starts, after STOP / START or a
restart, as long as the list is the same. Only ADD changes a list's file.

The squelch decides what is a signal: turn SQL up until the noise is quiet
first (as for SCAN). On a digital channel its decoder decides.

### SOURCE (#261)

What is scanned, chosen on the page and kept over power off. The radio
never starts a scan by itself. Lists and built-in sets are each ON or OFF,
and all that are ON are one pass (next part); MEMORY and BAND are scanned
alone. **SETS** / **LISTS** changes between the two halves of the panel:

| key | |
|---|---|
| SCANNER | your first list, SCANNER.CSV (ON at first; with it alone on and no such file, the memories; the page says which) |
| the other names | your other lists, `CONFIG\SCAN\NAME.CSV` |
| + NEW | an empty list, its name typed |
| EDIT | RENAME or DELETE one of the other lists |
| MEMORY | the memories, in groups by band (`scanner_group_by_band`): HF, LOW VHF, AIR, 2 M, WX, VHF, 70 CM, UHF, those there are |
| BAND | every channel between two frequencies, `144-146/12.5` typed (MHz, MHz, kHz); 0.03-200 or 400-470 MHz, 2400 channels at most |
| 2 m FM, 70 cm FM, MARINE, AIRBAND; NOAA WX, FRS GMRS (US, Canada); PMR446 (UK, Europe) | the built-in sets, by the radio's region; a region not known goes by the first letter of SET > My Station's grid. Each set's published source is beside it in `scanner_sets.c` |

A band, and most of a set, is not written out as channels: channel i is
worked out (`struct scanner_band`), so 760 of them take 16 bytes and a bit
each for the lockouts. Those lockouts and groups last until the scanner
stops, and never replace the ones kept for your lists.

ADD puts a line at the end of a list (`csv_edit.c`): of the one that is on,
and with more than one on (or none) it asks which. The list is read as the
scanner reads it, with the new line after it, and nothing is written unless
it is then one channel longer. The new file is written whole as NAME.TMP,
the old one becomes NAME.OLD, then the new one gets the name;
`test_csv_edit` cuts the power at every write.

**Why a scanner may seem to hear only weather.** A weather transmitter
never stops. A busy carrier is left after 60 s and skipped for 60 s, so with
two of them in reach the first is due again as the second is left: in
`test_scanner_src`, two weather channels among six take 595 of 600 s.
Other causes: SCANNER.CSV holds only weather (the memories are not added to
it), the other groups were turned off (that is kept), or their lines were
skipped (the page counts them).

### Several lists, one pass (#293)

SCANNER.CSV is the first list and its format is the other lists' too. The
others are files in `\SHACKBOX\CONFIG\SCAN\`, one each, and the file's name
is the list's: 1 to 8 letters, digits, `-`, `_` or `~`. Put one there on a
PC, or make it with NEW. A list found on the card for the first time is OFF.

- **All that is ON is one pass**, SCANNER first, then the others, then the
  sets. Each list keeps its own groups, lockouts and times (its SET lines:
  the resume delay, the busy time and the others).
- **One priority channel for all**: the first one flagged, in that order.
- **A channel in two lists is scanned once** (the same frequency, mode and
  code): as the first list's whose group is on. Locked out in one list that
  is on, it is not scanned; the lockout is kept in the list it was made in.
- **MEMORY and BAND stay alone**: mixing them in was left out to keep this
  simple. Touch MEMORY again, or a list, and the lists and sets are as they
  were.
- **The pass time** is the channels now scanned at 150 ms each (6 to 7 a
  second, measured on a radio on the 2 m FM set). A list with long signals,
  codes or a longer `DWELL_MS` takes longer.
- **RENAME, DELETE**: not for SCANNER. DELETE asks once more (DELETE?), and
  the file stays on the card as `NAME.OLD`: name it `.CSV` again on a PC to
  have it back. An older `NAME.OLD` is replaced.
- **Trouble**: a list that cannot be read (no card, over 64 KB, a read
  error) is named on the page with the reason, the others are scanned, and
  its file, groups and lockouts stay. A new file is written whole under the
  name `.TMP`, then renamed.

| limit | |
|---|---|
| lists | 9: SCANNER and 8 more (of more files on the card, the first 8 of the alphabet; the radio's log says so) |
| in one list | 200 channels, 8 groups, 64 KB |
| lists together | 600 channels that are on; the sets and a band come on top |
| groups together | 96 |

A line past a limit is left out and counted ("Lines left out"); nothing is
taken out of a file.

Opening the page writes nothing into a list. What is ON, and each list's
groups and lockouts, are in `\SHACKBOX\CONFIG\SCAN\STATE.TXT`, ShackBox's own
file, written 2 s after the last change (as STATE.TMP, then renamed). If it
is lost or damaged, SCANNER alone is ON with every group on, and the lists
themselves are as before.

### How it scans

| | |
|---|---|
| each channel | tuned; left as soon as the DSP's readings say nothing is there, 100 ms to settle and 150 ms listening (the dwell) at the most, or longer for a tone squelch or late readings ("How fast it scans") |
| a signal | received while the squelch is open; 2 s after it shuts, on (the resume delay) |
| a digital channel | a signal is one the mode's decoder finds, whatever SQL is; 0.85 s for an empty one (below) |
| priority | the first channel, of all the lists that are on, flagged PRIORITY (in a group that is on, not locked out) is looked at every 2 s, also while another channel is being received or held; a signal there takes over |
| hold | stays on the channel; the priority channel is still looked at |
| SQL open | with SQL at 0 (in AM under 50 %, where the DSP's program has no carrier reading) the squelch is open on an empty channel too, so the scan stays there: the status line says "SQL open: push the AF knob, turn SQL up" |
| busy carrier | a carrier open 60 s without a break (not held) is left and skipped for 60 s |
| lockout | never stopped on |
| encrypted | a digital call the decoder flags encrypted is never decoded: ENCRYPTED: skipped is shown, logged, and the channel is skipped for 60 s (the skip time) |
| another code | a channel with a CODE: a call (or P25 data) with another code is not stopped on: OTHER CODE: skipped, not logged, the channel left for 10 s (held: it stays, not logged) |
| cellular | 824-849 and 869-894 MHz are never scanned (the file's line is skipped as `cellular`, a memory channel there is left out, and the scan never tunes one) |

Five of these times can be changed with SET lines in SCANNER.CSV
(next part): the dwell, the resume delay, the priority period, the busy
carrier time and the skip time.

Only P25's decoder flags encryption today; DMR, NXDN, D-STAR and YSF calls
are not checked (nothing marks them).

The IDs come from the radio's own decoders (the same as the call display):
DMR, NXDN and P25 give the unit (from) and talkgroup or unit (to) IDs.
Conventional scanning does not follow a trunked system; DMR Tier III, NXDN
Type-C and P25 Phase 1/2 trunk following are separate modes (below).

### How fast it scans

Until now each channel took fixed times (100 ms and 150 ms), stepped only
in the gui task's 100 ms tick. Measured on a radio on 2027-01-01: 0.31 s a
channel, 3.2 channels a second (the 2 m FM set, 92 channels, SQL 64 of 255,
nothing heard).

Now SCAN and SCANNER go by the DSP's readings (`app/scan_look.h`, about
100 a second). Each is dated by when the receiver was really on the
channel (`drivers/rx_look.h`): only one measured there, after the time it
takes to settle, counts. Two such readings that say "nothing here" and no
other: on. Anything else, and the channel gets its full time. A signal must
say so twice, or open the squelch, and a squelch still open from the
channel before no longer counts as one.

The full times stay where the readings cannot say: no readings (stock's
DSP program), SQL open on everything (SQL 0; AM with SQL under 50 % and a
DSP program without the carrier reading, below), SSB, CW and the digital
voice modes, the LO not locked, and a list with `DWELL_MS` over 150. With TSQL or DTCS a channel with a carrier is
given up to 600 ms for its tone, an empty one is left as any.

In the simulation (`tests/test_scan_fast.c`: the real scan code, DSP
receivers and squelch on made-up signals, the delays of the sub-CPU and the
front end guessed; NOT a radio), screen drawing 8 ms a loop:

| | fixed times | by the readings |
|---|---|---|
| empty FM channels, a second | 2.3 to 3.5 | 9.3 |
| empty AM channels (SQL 59 %), a second | 2.3 to 3.5 | 6.9 |
| empty AM channels (SQL 25 %), a second | stays on the first | 6.9 |
| AM signals 42 to 8 dB over the noise in 9 kHz (SQL 25 %): looks that missed one | | 0 of 126 |
| signals 40 to 7 dB over the noise in 15 kHz: looks that missed one | 0 of 92 | 0 of 161 |
| TSQL: looks that missed the right tone | 24 of 24 | 0 of 35 |

On a radio, 2027-01-01, by the readings: 6.7 and 6.8 channels a second on
the same 92-channel set (fixed times: 3.2), 127 of 135 left early; the
first reading of a channel 31 ms after the tune, the second 41 ms.

The slower the screen draws, the smaller the gain: the radio task, which
brings the readings, runs only while the gui task waits. In that
measurement it brought 30 readings a second, not the 100 of a radio left
on one channel: each channel changes nearly the whole screen, and all of
it was drawn again. Nothing was lost by that, the DSP's stream was only
read later (91 to 120 ms, the log's "read late"). So while a scan goes
from channel to channel the scope is now drawn about twice a second
(`SCAN_DRAW_MS`), the frequency, the meter and the keys about five times
(`SCAN_TEXT_MS`); on a signal, at a hold or at the scan's end everything
is drawn at once. The panel with the frequency and the meter, and the mode
and filter keys, were drawn again in every tick even with nothing new,
scan or no scan (`ui/layout.c`): no more. In the screen simulator the two
take the drawing for a hopping scan to about a quarter. What that does for
the channels a second on a radio is not measured yet.

In AM the reading is the carrier's (#288, `drivers/fm_sql.h`): SQL 20 to
30 % does for an airband scan what it does in FM. Before, AM's squelch was
open on everything below 50 %, and on an empty channel to about 60 %
(measured 2027-01-01), so the scan stayed on its first channel.

AM's part is not measured on a radio yet.

**Measuring it on the radio** (receive only, nothing saved; no `mw`
needed). The radio on its main screen, no scan running, the antenna on:

1. `fm 146.52 fm`, then `fm sql 64` (AM the same: `fm 118.0 am`).
2. `scan time 162.550 162.700 50`: a channel with a steady signal first
   (a weather station, a weak one is the better test), then an empty one
   near it, 50 tunes each. It prints the time from the tune to radio.hz,
   to the sub-CPU and to the first and second reading, at which reading
   the squelch opened, the last reading that was still wrong, and the value
   `SCAN_FM_MS` may have (in AM `SCAN_AM_MS`): take the larger of the two.
3. `scan time 162.550 446.0 50`: another band. Its figure less
   `SCAN_FM_MS` is `SCAN_JUMP_MS`.
4. A scan started, then `scan rate 20`: channels a second, how many were
   left early and how many took the full time, and how much of the time the
   screen took. Many at the full time with
   nothing heard: empty channels read as not empty; then `SCAN_FM_MS` is
   too short, or `SCAN_FM_EMPTY` too low for this radio's noise. A station
   that is on all the time and is missed in some passes: `SCAN_EMPTY_N`
   up by one.

The constants are in `app/scan_look.h`: `SCAN_FM_MS` 40, `SCAN_AM_MS` 75,
`SCAN_JUMP_MS` 60, `SCAN_EMPTY_N` 2, safe guesses until measured.

## SCANNER.CSV

A text file, one channel a line, written in any text editor or
spreadsheet (saved as CSV), at `\SHACKBOX\CONFIG\SCANNER.CSV`
(on a card from before, `\IC-705\SCANNER.CSV`: the radio moves it there once, at the first start, and leaves the old one as `SCANNER.OLD`; `docs/SD_LAYOUT.md`):

    # comments start with #; blank lines are skipped
    FREQUENCY,MODE,NAME,GROUP,PRIORITY,LOCKOUT
    155.100000,FM,County Fire Disp,FIRE,1,0
    155.200000,FM,Fire Tac 2,FIRE
    460.100000,P25,Police North,POLICE,0,0
    460.300000,DMR,Police Tac,POLICE,0,1
    162.550000,FM,Weather,WX
    151.100000,AM,"Ops, Yard",OTHER
    460.500000,P25,Shared North,POLICE,0,0,293
    460.600000,DMR,Shared Tac,POLICE,,,1/2
    460.700000,AUTO,Mixed Digital,POLICE
    SET,RESUME_S,4

(the frequencies above are made up.)

| column | |
|---|---|
| FREQUENCY | MHz, up to 6 decimals (`155.475`); or Hz without a point (`155475000`). Must be one the receiver covers |
| MODE | `FM` (also `NFM`), `AM`, `P25`, `DMR`, `NXDN` (9600), `NXDN-N` (4800, also `NXDN48`), `DV` (also `D-STAR`, `DSTAR`), `YSF`; or `AUTO` (also `DIGITAL`): the digital mode found on the air (below); any capitals |
| NAME | up to 16 characters (more are cut); in double quotes if it has a comma, `""` for a quote |
| GROUP | up to 10 characters, kept in capitals; empty is OTHER; at most 8 groups |
| PRIORITY | `1`, `Y`, `YES`: the priority channel (the first such one is used); `0`, `N`, `NO` or empty: not |
| LOCKOUT | `1`, `Y`, `YES`: locked out (not scanned until UNLOCK); `0`, `N`, `NO` or empty: not |
| CODE | digital channels of one mode only (not AUTO), empty for any: P25 the NAC in hex `000`..`FFF` (`293`, `0x293`); DMR the colour code `0`..`15`, and a timeslot after a slash (`1/2`: CC 1, slot 2); NXDN the RAN `1`..`63`. A call with another code is not stopped on (above) |

PRIORITY, LOCKOUT and CODE may be left off the line (empty columns
between are fine: `460.6,DMR,Tac,PD,,,1`).

**SET lines** change the scan's times for this list (anywhere in the
file; each `SET,NAME,number`):

| SET | | default | range |
|---|---|---|---|
| `DWELL_MS` | each channel listened to, ms, at the most; over 150: always in full | 150 | 50..5000 |
| `RESUME_S` | the resume delay after the squelch shuts, s | 2 | 0..60 |
| `PRIORITY_S` | the priority channel looked at every, s | 2 | 1..60 |
| `BUSY_S` | a carrier open this long is left, s (0: never) | 60 | 0, 10..3600 |
| `SKIP_S` | a busy carrier or an encrypted call skipped for, s | 60 | 5..3600 |

A SET line with a name not listed or a number out of range is a bad line
(the default stays). Firmware from before reads SET lines as bad lines
too, and the CODE column not at all. The header line (it starts
with FREQUENCY) is optional and skipped. At most 200 channels and 64 KB;
a line longer than 160 characters is skipped. A line that is not right
(a bad frequency, a cellular one, a mode not listed, a ninth group, a bad
flag, a bad code, a bad SET) is skipped
and counted: the page says how many (`Lines left out: 1`), and the
radio's log names the first ones.

### Groups and lockouts kept

What you turn off or lock out on the radio is not written into the list. For
your lists it is kept in `CONFIG\SCAN\STATE.TXT`, a line each; for the
memories in the program's settings (SETTINGS.BIN, bytes 352..381), where
SCANNER.CSV's was before several lists (taken over from there at the first
start with no STATE.TXT). Either way it is:

| | |
|---|---|
| groups | a bit for each of the 8 groups (on or off), with a check of the group names |
| lockouts | a bit for each of the 200 channels (locked out or not, the file's own included, so UNLOCK is kept too), with a check of the whole list |

At the next start each part is put back only if its check matches the
list just read:

- the same file: groups and lockouts as you left them;
- a channel added, taken out or moved, or its frequency, mode, group,
  PRIORITY or LOCKOUT changed: the lockouts made on the radio are
  dropped and the file's LOCKOUT column stands; the groups stay as you
  left them if their names are the same (a new NAME alone changes
  nothing);
- a group added, taken out or renamed: every group on again;
- the memory channels and every list work the same way, each on its own.

For a lockout that should last whatever you change, set LOCKOUT in the
file.

Why not the list itself: it is yours, written in an editor or spreadsheet
with comments, quotes and your own layout; writing it back from the radio
could lose some of that, or the whole file if the card is pulled in the
middle. 30 bytes hold a bit for every channel and group;
the checks (16 bits each) keep them from landing on a different list: an
edit is taken as a new list, never as the old lockouts on the wrong
channels. Settings files from before read these bytes as 0: nothing
kept, the scanner as its file says. SET > SD Card's settings copy
carries them too.

### Digital voice channels judged by the decoder (#295)

In the digital voice modes the squelch is always open (the audio is silent
without a call), so a scan that went by it stayed on an empty digital channel
until the 60 s limit. SCAN and SCANNER go by the mode's own decoder there
(`app/dv_look.c`): something is there once the decoder has its frames on this
channel, and gone 1 s after the last. SQL does not matter for them. A carrier
without the mode's frames (FM, another digital mode) is not stopped on.

Tested on the PC with the radio's decoders and SCANNER's own state machine
(`tests/test_dv_look.c`); not yet on a radio. Four channels, one with a call
of 6 s:

| | by the squelch (before) | by the decoder |
|---|---|---|
| tunes in 20 s | 1, for good on the first, empty one | 16 or 17 |
| a call already going on, heard after | never | 0.5 s at most on its channel |
| noise and FM voice, 2 minutes each, all seven modes | open all the time | never open |

An empty digital channel takes about 0.85 s (0.1 s settling, 0.7 s for the
decoder, the tune), not the 0.15 s of an FM one: D-STAR's sync comes once in
0.42 s. FM and AM channels in the same list stay as fast as they were. A weak
digital signal may need more than one pass.

**The decoder started again.** Left in the middle of a call, DMR, D-STAR, M17
and sometimes P25 go on with it for a while, and would stop the scan on the
next channel. So 60 ms after the scan has come to another channel in the same
mode it asks the voc task to start that mode's receiver from the beginning
(`voc_rx_anew`, `app/voc_anew.h`). It asks only while it is looking, never
while it receives, and not on the channel the radio was on when the scan
began. The voc task drops the ask, and does not keep it, while anything
transmits or is asked to, and while a repeater's answer, the hotspot (RELAY,
or its calls sent on the air) or the terminal mode uses the decoder; a scan
may then stop for some seconds on the channel after a call it left.

**Priority.** A priority channel in a digital mode takes 0.85 s for each look,
and a digital call being received is then silent for the look and up to 0.5 s
more, until its decoder has it again. With a digital list, a longer
`PRIORITY_S` or no priority channel is better.

FreeDV is not one of these modes: a scan still stays on it.

### AUTO channels: the digital mode found on the air

A channel whose MODE is `AUTO` (or `DIGITAL`) is for a frequency whose
digital mode you do not know, or that carries more than one. It is looked
at in FM, whose squelch says whether a carrier is there, as fast as any FM
channel (with SQL 0, or a tone squelch on, that cannot work). When its
squelch opens, the radio's own decoders are tried in turn, each for
0.6 s from when the radio is in its mode: P25, DMR, NXDN (9600), NXDN-N
(4800), YSF, D-STAR. The first whose frames it hears (P25 data units,
DMR bursts, three NXDN SACCHs with a good CRC, YSF FICHs, a D-STAR call
begun: a good header, or its data sync found again 21 frames on; none of
these on noise or FM audio, `app/scanner_found.c`) is kept for the rest of
the reception, and from then on it is the call display's as on any
channel of that mode: the unit and talkgroup IDs (P25, DMR, NXDN), the
code heard, VOICE / DATA / NO SYNC, ENCRYPTED: skipped (P25). The page
shows `AUTO DMR` (the mode found), and the log the mode found.

None of them in about 4 s (six tries): FM for the rest of the
reception (analog, or a mode the radio does not decode), shown and
logged as NO SYNC. The mode found is the first one tried at the next
reception, so a channel heard before is found at once. Held (HOLD), the
channel goes back to FM after a call, for the next one in any mode. The cost: up to
about 4 s of a call before its audio, and an analog channel marked AUTO
is muted that long every time: give analog channels FM.

Receive only: the search changes only the mode the receiver listens in,
through the same call as every tune. Decoded are only what the radio
decodes already, in the clear; an encrypted call is never decoded.
Trunked systems are followed by the separate trunk-following modes below
(P25 Phase 1/2, DMR Tier III, NXDN Type-C), not by conventional scanning.

## The heard log

Each reception is a line in `\SHACKBOX\LOGS\SCANLOG.CSV` (an older card's
`\IC-705\SCANLOG.CSV` is left as it was: the log starts afresh), written a few seconds
later. Past 64 KB the file becomes `SCANLOG1.CSV` (an older one deleted)
and a new SCANLOG.CSV begins, so the log never takes more than about
128 KB.

    utc,uptime_s,frequency_mhz,mode,group,name,seconds,unit_id,to_id,to_group,encrypted,code,kind
    2026-12-16T14:47:04Z,129,460.100000,P25,POLICE,"Police North",1,1234567,100,1,0,NAC 293,voice

`utc` is empty without the GPS's time; `uptime_s` is the radio's seconds
since it started; `unit_id`, `to_id`, `to_group` (1: a talkgroup) are
empty when the decoder gave none; `encrypted` is 1 for a call the decoder
flagged encrypted (never decoded); `code` the code heard (`NAC 293`,
`CC 1 TS 2`, `RAN 5`) and `kind` `voice`, `data` or `nosync` on P25, DMR
and NXDN channels (both empty otherwise). A log begun by firmware from
before keeps its old header line: the new lines have the two columns
more, at the end. The log may hold what you heard: treat
it as private (release and setup tools never pack or overwrite
SCANNER.CSV or the logs).

## Memory

The lists that are on, the scan's state and the log's buffer are one block of
24,264 bytes (`struct scanner_mem`; about 8.6 KB with one list only). It
comes from the heap while the scanner runs and is given back when it stops;
ADD takes about 24 KB more while it writes. With too little memory the page
says so and nothing is scanned. About 1 KB stays in RAM (the page's labels and the reception being
logged). The 2026-12-21 additions are about 3.8 KB of code and no .bss
(the codes, times and kind 2.9 KB, AUTO 0.9 KB; RAM free 26,664 ->
22,856 bytes with shackbox-modes 7a19fa386; the 32,768 floor is already
missed by that library on this firmware before them).

## Groups finished, digital codes (2026-12-21)

What phase 1 left, built in this order (host tests only, not yet on a
radio), receive only throughout:

1. **The cellular block.** 824-849 and 869-894 MHz are never scanned,
   whatever the receiver could do: a line of SCANNER.CSV there is skipped
   (reason `cellular`), a memory channel there is left out of the list,
   and the scan itself never tunes one (`scanner_hz_blocked()`, checked
   where a channel is chosen and again before each tune). The IC-705
   stops at 470 MHz today; this keeps the scanner safe on a build that
   reaches further.
2. **Times from the file.** `SET` lines in SCANNER.CSV set the dwell,
   resume delay, priority period, busy-carrier time and skip time (the
   ideas list's "scanner resume/priority/busy-skip times"); a bad value is
   a bad line, counted like any other.
3. **A code per digital channel.** A seventh column, CODE: the P25 NAC,
   the DMR colour code (and timeslot), the NXDN RAN. A call whose code is
   not the channel's is not stopped on (not logged, the channel left for
   10 s): two users of one frequency told apart, as a code squelch.
4. **What is on the channel.** The page shows the code heard (NAC, CC and
   TS, RAN) and whether the signal is VOICE (a call the decoder follows),
   DATA (the mode's frame sync, no voice call: a control channel or data)
   or NO SYNC (a carrier without the mode's sync: analog, or another
   mode). The heard log gains `code` and `kind` columns at the end.

Not in this round (needs the decoders, not the scanner): P25 Phase 2, a
CTCSS/DCS check on analog channels, decoding data content. No encrypted
voice is ever decoded.

## P25 Phase 1 trunk following (receive only)

Conventional scanning steps through a list of fixed channels. A trunked
system is different: calls move around a pool of frequencies, and a
control channel carries the messages that say which. P25 Phase 1 trunk
following (`src/app/p25_trunk.c`, `p25_trunk.h`) parks on the control
channel, reads its trunking messages, and when a call the operator wants
is granted it tunes to that voice frequency for the call and returns to
the control channel afterwards.

It is receive only. Nothing here keys, transmits or touches a transmit
setting; it only says where to tune. Encrypted calls are shown and
skipped, never decoded. **Every tune goes through `radio_can_tune`**, so a
frequency the receiver cannot reach is skipped and counted, never tuned —
in particular the US cellular blocks 824-849 and 869-894 MHz (47 CFR
15.121), and, on a radio that cannot reach 700/800 MHz at all (the IC-705
tops out near 470 MHz), the whole P25 800 MHz band. P25 on VHF high
(150-174 MHz) and UHF (450-470 MHz) is in reach; the 800 MHz option's
851.0-861.494 MHz window is reached only on a build that opens it, and the
cellular blocks stay refused there too.

### How it follows a call

The decoding and following are done by the P25 trunk follower in
shackbox-modes (`crates/p25trunk`, through `sbx_p25t_*` in
`include/shackbox_p25t.h`): C4FM from the FM discriminator, frame sync,
the network ID, and the trunking messages (TSBKs) — grants, grant
updates, the identifier-update (IDEN_UP) blocks that turn a grant's
channel number into a frequency, and the site-status messages. See that
crate for the signal path; nothing is duplicated here.

1. **Park and hunt.** `p25_trunk_start` asks the follower to tune the
   first control channel; if it goes quiet the follower hunts the rest of
   the list.
2. **Grant.** A group voice grant names a talkgroup and a channel. The
   channel is turned into a frequency with the IDEN_UP blocks heard on
   the control channel.
3. **Want?** The talkgroup is followed only if it is allowed (in the list
   and not denied, or any talkgroup when UNLISTED is on). Higher priority
   wins when two calls are granted at once.
4. **Tune.** If `radio_can_tune` accepts the voice frequency, the radio
   is tuned there (P25 mode) for the call; a refused frequency is skipped
   and counted. A Phase 2 (TDMA) grant, an encrypted grant, or a channel
   with no identifier yet is shown and not followed.
5. **Return.** When the call ends (a terminator, or no voice for the
   voice timeout) the radio returns to the control channel.

One receiver, so while on a call no other grants are seen.

### TRUNK.CSV

The control channels and the talkgroup allow/deny list are the operator's
own card file, read a piece at a time (`p25t_rd_*`), the same shape as
SCANNER.CSV. No frequencies or talkgroups are shipped. A line:

```
# a comment; a header line is skipped as a bad line and counted
CC,453.012500            a control channel (MHz, or Hz without a '.')
TG,1001                  follow talkgroup 1001 (priority 0)
TG,1002,5                ... with priority 5 (higher wins)
TG,1003,DENY             never follow talkgroup 1003 (also LOCKOUT / NO)
TG,1004,PRI,9            priority 9
NAC,293                  only this NAC (hex 000..FFF; 0x293 too)
UNLISTED,ON              follow talkgroups not in the list as well
SET,HANG_MS,2500         timers: HANG_MS, VOICE_MS, CC_LOST_MS, DWELL_MS
```

A bad line is skipped and counted (the first few kept with their line and
reason). A control channel in a cellular band or outside the receive
ranges is refused and counted, never added. Timers are each held within a
range (refused, not clamped).

### What is built and what is not

Built and host-tested (`src/tests/test_p25_trunk.c`, 91 checks): the
TRUNK.CSV reader (control channels, the talkgroup allow/deny/priority
list, NAC, UNLISTED and the timers; bad lines counted with their reasons;
a cellular or out-of-range control channel refused; the list full; a
too-long line), the follower driver's setup mapping into `sbx_p25t_*`,
and the `radio_can_tune` tune gate (grant -> tune -> return, a refused
frequency skipped and counted, hunting the control list, stop blocking
tunes, the discriminator feed passed through). The follower itself
(grant -> voice -> control from a synthetic TSBK stream made by our own
encoder, an encrypted call left at once, an encrypted grant never tuned,
the control channel lost and hunted) is tested end to end in
`crates/p25trunk/tests/e2e.rs`.

Not done (needs the radio build; left for the laptop): wiring the module
into `APP.BIN` (the Makefile `APP_SRC`), a TRUNK.CSV path in `sd_paths`,
the radio task feeding the discriminator and calling `p25_trunk_poll`, the
SCAN page's trunk mode and its screen, a console command, and the
settings. Nothing has run on a radio.

## DMR Tier III and NXDN Type-C trunk following (receive only)

The same park-and-follow idea for the two narrowband trunked families the
radio can hear below 470 MHz. Receive only, clear calls only: nothing keys,
encrypted calls are shown and skipped, every tune goes through
`radio_can_tune` (cellular and out-of-range frequencies refused and counted).

### What a control channel says, and the difference from P25

- **DMR Tier III** control channel (TSCC): CSBKs carry the aloha, the site
  broadcasts and the channel grants. The follower parks on the TSCC, and on a
  group or private *voice* grant for a wanted talkgroup it tunes to the
  payload channel (frequency **and timeslot**) for the call and returns.
  Data grants are shown, not followed. A DMR grant carries no privacy bit, so
  encryption is found on the payload channel's embedded Link Control
  (`dmr_lc_privacy`): when it reports a protected call the follower leaves.
- **NXDN Type-C** control channel: RCCH messages carry the site/service
  broadcasts and the voice/data channel assignments (VCALL_ASSGN). NXDN is
  single-slot FDMA, so there is no timeslot. A grant whose cipher field is set
  is skipped, and the traffic channel's own encryption indicator also leaves
  the call.
- Unlike P25 Phase 1, neither family reliably carries a channel/frequency
  relationship over the air, so the **band plan is the operator's file**
  (`base + (channel - offset) * spacing`, plus an exact table for the odd
  channels), not learned from the control channel.

### The code

The decoding and following are in shackbox-modes:

- `crates/trunkfollow`: the shared receive-only follower (control-channel
  list, wanted-talkgroup allow/deny/priority, grant -> voice -> control, the
  blocked and receive ranges, the timers) and the channel-plan resolver.
- `crates/dmrtrunk`: DMR Tier III CSBK decode (CRC, opcodes, the grant
  layout) over that follower, through `sbx_dmrt_*` in `include/shackbox_dmrt.h`.
- `crates/nxdntrunk`: NXDN Type-C RCCH decode over the same follower, through
  `sbx_nxdnt_*` in `include/shackbox_nxdnt.h`.

The firmware's existing DMR layer-2 (`src/modes/dmr_l2.*`: SYNC, Slot Type,
BPTC(196,96)) and NXDN receive already turn a control-channel burst into the
12-byte CSBK / 11-byte RCCH these crates read, so nothing is duplicated.

### TRUNK.CSV (extended)

The DMR/NXDN systems reuse the same card file as the P25 trunk follower, with
a line that names the system kind and the band plan. Proposed (the reader is
the laptop part, see below), on top of the P25 lines:

```
SYS,DMR                  the lines that follow are a DMR Tier III system
SYS,NXDN                 ... or an NXDN Type-C system
CC,453.012500            a control channel of the current system
PLAN,451.000000,25000,1  band plan: base freq, spacing Hz, channel at base
CHAN,5,460.000000        an exact channel->frequency entry (odd channels)
TG,1001                  follow talkgroup 1001 (priority 0; DENY/PRI as P25)
UNLISTED,ON              follow unlisted talkgroups too
SET,HANG_MS,2500         the timers (HANG_MS/VOICE_MS/CC_LOST_MS/DWELL_MS/RECENT_MS)
```

### What is built and what is not

Built and host-tested in shackbox-modes (no radio): the follower
(`crates/trunkfollow/tests/follow.rs`, 18 checks, plus the plan, 6), the DMR
CSBK decode and follower driver (`crates/dmrtrunk`, 8 + 8 + 6 checks, incl. a
20k-message fuzz that never panics and never tunes a blocked frequency), the
NXDN RCCH decode and driver (`crates/nxdntrunk`, 7 + 5 checks, incl. the same
fuzz), and the C interface for both (`crates/shackbox-ffi/tests/trunk_ffi_e2e.rs`,
a whole call through `sbx_dmrt_*` / `sbx_nxdnt_*`).

Not done (needs the radio build; left for the laptop): the firmware modules
that read the extended TRUNK.CSV and drive `sbx_dmrt_*` / `sbx_nxdnt_*` (like
`p25_trunk.c` does for P25), feeding the decoded CSBK/RCCH from the DMR/NXDN
receive and each `radio_can_tune` gate; the SCAN page's DMR/NXDN trunk mode
and screen; a console command; and the settings. And two values must be seen
on a real control channel: the DMR CSBK CRC mask (0xA5A5 vs 0x5A5A,
`sbx_dmrt_set_crc_alt`) and the NXDN RCCH CRC convention; the grant field
positions (DMR documented, NXDN modelled) must be confirmed against a real
grant. Nothing has run on a radio.

## The code

| file | |
|---|---|
| `src/app/scanner.c` | the list file, several lists as one pass and STATE.TXT's text (`src/tests/test_scanner_lists.c`), the scan, the log line, the groups and lockouts kept (no card, no radio: host tests `src/tests/test_scanner.c`) |
| `src/app/scanner_sets.c` | SOURCE's built-in sets and the band typed (`src/tests/test_scanner_src.c`) |
| `src/app/csv_edit.c` | a line of a list on the card changed or added, safe from a power cut (`src/tests/test_csv_edit.c`) |
| `src/app/dv_look.c` | a digital voice channel judged by its decoder (above; `src/tests/test_dv_look.c`) |
| `src/app/voc_anew.h` | the decoder started again on the next channel: the ask, and when it is dropped |
| `src/app/scanner_log.c` | the log appended and turned over (tested on a FAT16 image) |
| `src/app/scanner_file.c` | the remote task: the lists found and read, STATE.TXT, NEW / RENAME / DELETE / ADD (a card image with the power cut at every write, `test_scanner_lists.c`), the log written, the heap block |
| `src/app/scanner_ui.c` | the page, the chip, the scan driven from the GUI task |
| `src/tests/test_scanner_rx.c` | every path of scanner.c with tx_guard linked in: never a transmit request, every tune a receive mode, never cellular |
| `src/app/p25_trunk.c` | P25 Phase 1 trunk following: the TRUNK.CSV reader and the follower driver (over `sbx_p25t_*`); every tune through `radio_can_tune`, never cellular, nothing keyed |
| `src/tests/test_p25_trunk.c` | the TRUNK.CSV reader and the driver's tune gate (grant -> tune -> return, a refused frequency skipped and counted) with a scriptable follower stand-in |
| `crates/p25trunk` (shackbox-modes) | the follower itself: C4FM, NID, TSBK grants, IDEN_UP, follow and hunt; `tests/e2e.rs` drives it from a synthetic TSBK stream (grant -> voice -> control, encrypted skipped, control lost) |
