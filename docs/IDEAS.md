# ShackBox ideas: the details

The long text of every idea, radio test result and finished item from the
Ideas list in [CLAUDE.md](../CLAUDE.md), moved here word for word on
2026-12-20 so that list stays short enough to use. CLAUDE.md keeps one line
per idea with a link to its section here, every open "Fix:" item in full,
and every standing rule and decision in full: where an idea below carries a
rule (licences, GPL bans, RF safety, privacy, "never ...", Bruce's
decisions), the same words are quoted under its line in CLAUDE.md. If the
two ever differ, CLAUDE.md wins and this file is corrected. Where two old
entries covered the same idea, both texts are kept under one heading.

Adding or changing an idea: put its one line (status, name, link) in
CLAUDE.md's Ideas list under its area, and its details here under the same
area with a `###` heading whose GitHub anchor matches the link
(tools/site_test/test_ideas.mjs checks every link). Rules and decisions go
in CLAUDE.md as well, word for word.

## Contents

- [Safety & fixes](#safety--fixes)
- [Radio basics](#radio-basics)
- [Digital modes](#digital-modes)
- [Digital voice & networks](#digital-voice--networks)
- [Receive-only decoders](#receive-only-decoders)
- [Operating (POTA/SOTA, contest, Field Day, fox, emergency)](#operating-potasota-contest-field-day-fox-emergency)
- [Maps, weather and APRS](#maps-weather-and-aprs)
- [Apps & UI](#apps--ui)
- [Network, Wi-Fi and update](#network-wi-fi-and-update)
- [PC tools & site](#pc-tools--site)
- [Hardware add-ons and other radios](#hardware-add-ons-and-other-radios)
- [Radio and bench test log](#radio-and-bench-test-log)
- [Done](#done)

## Safety & fixes





### Stock's transmit protections, all of them (release blocker)

Bruce, 2026-12-26: "verify the transmit safeties that are in stock firmware
are in here like transmit total time and temp shutoff. Also transmit power
on battery vs external power". Status: Fixing (branch b4-txsafe). To be
right, tested and seen on the radio BEFORE the release. What stock does and
where it was read: docs/TX_SAFETY.md part 1.

"Built" below: on b4-txsafe, tested on a computer only (2026-12-26); each is
to be seen on the radio, docs/BETA4_RADIO_TESTS.md, "Stock's transmit
protections".

| Stock's protection | ShackBox on 2026-12-26 |
|---|---|
| Time-out timer | There: 1 to 30 min, 3 by default; not offered OFF. Tested for every source; a flapping PTT no longer starts it again. To be seen on the radio |
| PA temperature: power down at 531, no transmit at 598, back under 371 | Built: fed at every poll, in receive too; no transmit either when the reading stops coming. The reading is THML, bytes 2B/2C of the sub-CPU's block (docs/ic705/SUBCPU.md 4.2, 8); Bruce's radio reads 91 to 96 cool |
| Temperature sensor open or shorted: no transmit | Built, the same |
| 5 W at most on the battery, 10 W on 13.8 V | Built: 5 W unless external DC is certain (USB and "not known" count as the battery); DC pulled lowers a transmission at once |
| Less power as the supply sags, none when it is too low | Built: stock's curve, from the radio's own thresholds; besides no transmit at 2 % battery and under |
| Max TX Power for the battery and for DC, one each | Built: Max TX Power (DC) and (Batt), SET > Function |
| Supply too high (over 15.9 V) | Built, ours (not known what stock does): minimum drive at the first reading from 15.9 V, no transmit at the third, back under 15.5 V. Radio check pending (the voltage scale against a voltmeter) |
| High SWR | There, more than stock: folded back, off over 5:1 |
| PTT Lock, transmit only in the bands | There |
| TX Delay for an amplifier | Built: SET > Function > TX Delay, OFF or 10 to 30 ms for HF, 50, 70, 144 and 430 MHz. **Which line the SEND socket follows is not proven: do not connect an amplifier before the scope check** (docs/BETA4_RADIO_TESTS.md section 6 G) |

### Fix: start picture missing from site cards

Found by Bruce on his radio, 2026-12-23 (issue #110): no start picture at
power-on. The int16.3 site card (1e71f061, 2026-12-19) dropped
site/card/IC-705/SPLASH.BMP, and tools/site_card.py took a splash only from
the release zip (make_release --splash), so no card from the SD maker has
had one since; the firmware skips a missing picture silently. Fixed on
bench-1223 (94f31e0e): the zip's splash, else card/extras/SPLASH.BMP (the
Christmas picture), --no-splash for none; test_site_card. Still to do: the
release zip with --splash, and a radio retest with a site card after the
merge.

### Root certificates on the Wi-Fi chip

Bruce, 2026-12-23: for now the WEATHER page accepts a TLS link the Wi-Fi
module made without checking the server (no root certificate given;
17521d905), and says so on the page. Very soon (issue #108): ship the
public roots (ISRG Root X1 for api.weather.gov, Amazon Root CA 1 /
Starfield G2 for services.swpc.noaa.gov) in APP.BIN with an override in
\SHACKBOX\CONFIG, write each to the module's own file system once if
missing or different (Bruce's OK for that write when built), name the
root per connection, and turn the check back on. Check on the radio that
the module's trusted catalog takes those roots.
### Fix: code review findings

Two read-only reviews of the firmware changes since v0.6.0-beta.0, on
2026-12-23 (issue #107, with the full checklist). No path keys the
transmitter or gets around tx_guard, and no crash in the card-file
readers. Fixed the same day: DVDIR.BIN and STATIONS.CSV put over USB or
Wi-Fi now reach CONFIG (999abc72b), and the REFLECT.CSV line is no longer
cut (d2b6ad1f5). Left, each with a failing-first test: web PTT with a
cookie login (a second tab), FreeDV in the replay and voice memory
refusals, codec2's heap floor, the FreeDV call text copy, the hotspot
reflector name without a NUL, the weather redirect socket, the LIST
reopen race, the 800 MHz settle race, the transcoder memory hand-over,
the hotspot reopen, the LIST search cut by bytes, a too-big REFLECT.CSV
message, and the Wi-Fi task stack.
### FT8 decode pacing limit

Seen on the radio 2026-12-23 (noon build, 40 m, receive only; issue #106).
#100's fix chooses one round when the expected all-rounds time is over two
thirds of the slot (10 s). A first all-rounds decode of 10.6 s kept every
later slot at one round (~1.9 s), as the estimate stays ~10.6 s on a steady
band; 30 m took 10.5-11.1 s on 12-19. One round decodes ~69 % against ~85 %
for all rounds on the reference recordings. A decode only has to end
before the next slot's audio runs out (~16 s). Options: a 4/5 limit, or an
occasional all-rounds retry. Bruce decides (test_ft8_slot pins 2/3).
### Fix: hotspot REFL key on YSF

Status: PC-tested, radio check pending (2026-12-26, issue #105). Found on the
radio 2026-12-23: with NET on YSF the main page's second key opened the DExtra
editor, and MOD and HOST were DExtra's too. Now each network has its own
(`app/hs_set.c` hs_key_does): YSF, M17, P25 and NXDN open their list
(DVDIR.BIN; P25 and NXDN had D-STAR's there), DMR its talk group, HOST the
SERVER; MOD steps M17's own module, and says so where there is none.
REFLECT.CSV takes P25 and NXDN as a network. P25, NXDN and D-STAR calls in
HEARD are no longer named M17. `tests/test_hs_set.c`, `test_dvdir_pick.c`,
`tools/test_sim_hotspot_keys.py`.

### ATU-10 antenna tuner

Status: planned for v1.0.0-rc.2 (Bruce, 2026-12-26; Bruce has one, so it can
be tested on the bench). Start a tune from the radio, a steady low-power
carrier for as long as the tuner needs it, and the result on the screen. To
find out first, from published documents and by measuring: how the ATU-10 is
wired to the radio's tuner jack and what it expects there, how much power and
for how long, and how it says that it is done. A tune transmits: only by the
operator's own key press, Transmit ON, every protection as it is, a time
limit, and a safety review before the first try. Goes together with the
AH-705's start line.

### Fix: FT8 went quiet after about 13 CQs

Status: PC-tested, radio check pending (2026-12-27). Found on the radio with
the 5-call stop taken out: each CQ started 0.1 to 0.2 s later than the last
(0.49 s into the slot, then 1.97 s at the 13th), and past 2 s every slot was
skipped. The slots were counted in receive samples, and some receive audio is
lost around each transmission. Now our own slot ends by the clock
(`app/ft8_slot.c` ft8_slot_over); FT4 and JT65 share it. JS8's receiver had
the same drift (`app/js8_rx.c`). `tests/test_ft8_slot.c`, `test_js8_dict.c`.

### Online update takes a whole release

Status: planned for rc.2 (Bruce, 2026-12-27). The radio takes at most 32
files and a 4,096-byte manifest; v1.0.0-rc.1 has 46 files and needs about
4,900 bytes, so it is installed from a computer, and so is rc.2. The change
to 64 files and 8 KB is on the branch `b4-upd64`: run all its tests, check
the stacks, then a real update on the radio before anything is announced.

### USB stays connected when an app starts

Status: planned for rc.2 (Bruce, 2026-12-27: the drop is annoying). Every
app is a whole program in place of ShackBox, and each change stops the USB
and starts it again (`usb_stop` in `app/main.c` and `boot/main.c`). Measured
on the radio: gone for about 4 s when an app starts, about 10 s when it goes
back. To do, in this order:

1. Find where the seconds go, and shorten the gap in both directions.
2. Our PC tools wait for the radio and connect again by themselves, with the
   same port, and say so in one line.
3. Study whether the connection can stay up through the change (the boot
   stage keeps the USB alive while it loads). A large change to the start:
   only with a way back, and not if it can hold up a start or a stop.

Transmit still ends before the change, and a new program still needs a
finger on the panel before it transmits.

Then on the bench: part H of `docs/BETA4_RADIO_TESTS.md` again, the PTT held
through each change, with Transmit turned ON by a finger (ON over USB ends at
the next change). On 2026-12-27 one round passed (nothing sent in the dark,
1 W); the rest of H waits for this (Bruce).

### ShackBox SDK: build your own app

Status: planned for v1.0.0-rc.2 (Bruce, 2026-12-27). A package with which
anyone can write a ShackBox card app without our source tree. Much of it is
there: the app kit (`firmware/src/apps/kit`), the app to copy
(`apps/template`), the file format and its checks (firmware/docs/APPS.md,
APP_PLATFORM.md) and the simulator. To do:

- One download: the kit's headers and code, the linker script, the shackbox-modes
  library built for the radio with its headers, the template, the tool that
  makes a checked NAME.BIN, and the licences of all of it.
- One command each to build an app, to run it in the simulator on a PC and to
  copy it to the card; Windows, macOS and Linux.
- A numbered interface: which calls an app may use and which stay the same
  from release to release; an app says which it was built for, and the APPS
  page says so when the radio's is too old.
- A guide with three worked examples: a page with keys, a receiver that
  decodes, one that reads and writes the card. An app of no more than the
  guide's steps built from the package alone, on a clean PC, is the test.
- Transmit: receive only first. An app has the whole radio while it runs, so
  the header's transmit mark is a label, not a lock: how the band plan, the
  power limit, SWR, heat and the key-down time hold for an app that we did
  not write needs a design and a safety review before the SDK offers it.
- Apps from others: the APPS page says who made an app and that we have not
  checked it.
- Laid out so that another radio (the IC-7300 study, cloud/ic7300) can have
  its own drivers under the same interface where that is possible.

### Fix: "NXDN heard" with nobody there

Status: PC-tested, radio check pending (2026-12-26). The NXDN receiver began a
call on one frame whose SACCH checksum held, 6 bits: 1 in 64 by chance, after
a 10-symbol sync that noise gives all the time. Every user of a call had it:
the hotspot's page and RF MODE AUTO, SET > DV Modes' "Heard", the speaker.
Now one frame begins a call only when nearly all its bits are as sent; else a
second frame has to follow in time with the same RAN and the superframe's next
part, or a whole VCALL message (CRC 12) has to be there. The held frame's voice
is played once it is confirmed. In a call, a RAN from a doubtful frame is
ignored.

Measured on the PC (`tests/test_dv_heard.c`, all signals from our own encoders),
false calls of the two NXDN receivers together:

| Input | before | now |
| --- | --- | --- |
| empty channel, 25 min each | 287 | 0 |
| FM voice at 25, 10, 5 dB, 5 min each | 97 | 0 |
| P25, DMR, YSF, D-STAR, M17 and the other NXDN, the same | 738 | 1 |

A real call from its start (200 tries each; heard in the first second, mean
time to "heard"):

| Signal | NXDN96 before | now | NXDN48 before | now |
| --- | --- | --- | --- | --- |
| 7 dB and up | all, 83 ms | all, 83 ms | all, 157 ms | all, 159 ms |
| 5 dB | all, 95 ms | all, 98 ms | 199, 227 ms | 197, 278 ms |
| 4 dB | all, 119 ms | all, 133 ms | 177, 423 ms | 158, 517 ms |
| 3 dB | all, 212 ms | 198, 293 ms | 82, 527 ms | 38, 678 ms |

So nothing changes down to 7 dB. Weaker than that it is up to some 50 ms
slower at 5 dB, and NXDN48 at 4 dB and below (half its voice frames or more
are lost there) is caught less often in its first second. The P25, DMR, YSF, D-STAR and M17
receivers gave no false call in the same runs and are unchanged.

### Fix: WEATHER page fetches nothing

Status: Fixing (issue #103). Found on the radio 2026-12-23 (beta.1, Wi-Fi
joined, GPS time known): MENU > DIGITAL > WEATHER only said what it "would
fetch" and never fetched anything, so no forecast ever showed. Fixed on
master 9afc50b1d: app/wx_fetch.c drives the weather library's fetch over
the Wi-Fi module's TLS connection, only while the page is open, Wi-Fi is
joined and the GPS time is known. Sources: the NWS (US only) and NOAA
SWPC, User-Agent "ShackBox" only (tests/test_wx_fetch.c). Radio retest on
the 12:00 build: the first time the module's TLS is used on a radio.
Outside the US there is no forecast source yet (see the weather item).

### Fix: FT8 on a busy band

Status: Fixing (issue #100). Found on the radio 2026-12-23 (beta.1, 20 m,
the soak): an all-rounds decode took ~21.5 s (more than the 16 s of audio
kept), so the next slot was lost and the one after started late; the
choice flipped every slot, two of four decoded. Fixed on master cb307bf3f
(ft8_pace in ft8_slot.c; test_ft8_slot pace).

### Fix: hotspot network change

Status: Fixing (issue #99). Found on the radio 2026-12-23 (beta.1, receive
only), in the log: at a SETUP NET change while linked the socket closed
before the old network's unlink went out ("a packet not queued"), so the old
reflector kept the link until its own time-out. Fixed on master 9c2260a7d
(hs_net_switch, leave_net; test_nt_net switching). Extended in eef91cb1b:
a new HOST, port or reflector on the same network unlinks the old one too.

### Fix: hotspot keep-alive count

Status: Fixing (issue #97). Found on the radio 2026-12-23 (beta.1, receive
only): after moving the link from XRF757 to M17-M17 the status kept
"keep-alives sent 58" while UDP sent climbed: it was always DExtra's count.
Fixed on master 9aee6dc1d (hs_net_polls; test_nt_net).

### Fix: hotspot YSF room name

Status: Fixing (issue #98). Found on the radio 2026-12-23 (beta.1, receive
only): linked to ysf.openquad.net the page showed "REFLEC". The status kept
7 bytes; a YSF room names itself in up to 10. Fixed on master bce1defea
(test_hotspot_json room_name). Also 6adfe39ee: the old room's name
no longer stays after the host changes or the link drops (test_ysfnet).

### Fix: start log after a restart

Status: Fixing (issue #94). Found on the radio 2026-12-23 (beta.1): after a
USB restart the start log said "switched on with POWER" (DSFR keeps the
power-on's wake until the next switch-off). Fixed on master b49084e5f; the
line now says the rails were already on. Radio retest on the 12:00 build.

### Fix: BBS web page name

Status: Fixing (issue #95). Found in the network test 2026-12-23 (beta.1):
/bbs said "Open705 BBS". Fixed on master ad050008c (test_web_names).
Also c24696340: its "not started" page in web.c.

### Fix: hotspot reflector not found

Status: Fixing (issue #96). Found on the radio 2026-12-23 (beta.1): an
empty HOST tries XRFnnn.xreflector.net, which no longer resolves; the page
said only "reflector name not found". Fixed (words) on master d7ce799e1:
"not found: type its host (HOST)". The host list is #93.

### Fix: the DSP sometimes does not start (FPGA from flash)

Status: Fixing.

- Found on the radio 2026-12-23 (card int16.3 from the site's SD maker,
  no FPGA.BIN, SET > Function > FPGA: Stock; seen twice in 7 starts):
  "FPGA RSPI transfer timed out, flash, 68468 bytes" (and 57861 bytes),
  then "the DSP did not start" and the debugging screen. Each time the
  sub-CPU's start (lcd_on, its reset) came about 430 ms into loading
  stock's FPGA from the radio's flash, and the load stopped 12-25 ms
  later. The good starts had the same overlap and finished (about 900
  ms), so it is a race, not a bad flash. Not the hook: it had already
  handed over to BOOT.BIN. Next: check whether master/beta.1 still
  overlaps the FPGA load with the sub-CPU start; keep them apart (or
  retry the load) with a test that fails with them together; then a
  run of cold starts on the radio.

### Finish the transmit hooks

Status: Planned.

- Finish the transmit hooks (added 2026-12-18, Bruce's request): every
  mode or page that is receive-only today only because its transmit hook
  is missing gets one, so ShackBox can send in everything it can hear
  (where the law and the mode allow it). First a list in docs/TX_HOOKS.md:
  each mode or page, does it transmit today, what is missing (crate
  modulator, firmware hook, SSB audio out, HF power control, PTT), and
  which bench check it needs. Likely items: WSPR (2 m then HF), FT8/FT4
  sending from the FT8 page, CW keyer on the KEY line, RTTY and PSK
  (modulators exist), SSTV and Hell (need SSB audio out), APRS beacon,
  digipeater and BBS on air, ARDOP and Winlink (and the Winlink login and
  mail exchange over ARDOP/packet; VARA transmit is a separate research item below),
  antenna sweep, the fox beacon, hotspot/reflector transmit, emergency
  beacons, satellite uplinks, web PTT. Never: airband (ACARS), scanner,
  NAVTEX, AIS, POCSAG receive, 800 MHz, encrypted anything. Every hook goes
  through the one transmit check (Transmit switch OFF by default, Max power
  cap 1%, SWR trip, watchdog) with a test that it is blocked while OFF and
  clamped by the cap. Build and test them on the PC; each one is keyed for
  the first time only with Bruce at the bench, dummy load, SDR watching.

### Start-up front end made surer

Status: In progress (2026-12-29: built on branch startrelay, on trial on the radio; six bands right, the cold starts are left). Found 2026-12-27 in F4JGF's fork of Open705; the comparison and the exact
steps are in [cloud/rc2-sister-projects.md](cloud/rc2-sister-projects.md), section 1.

All relay coils fire at once as the last step of our start. If the supply
dips then, the front end's converters may stay off, and the receiver is
deaf until the next start. Wanted: the coils in three groups, the
converters set up once more after them and after a band change, and one
log line when the S-meter stays at its lowest after a start. Not seen on
Bruce's radio since the fix of 2026-12-25; the cause is F4JGF's
explanation, not measured. It changes the start-up order, so nothing is
built before a test on the radio (ten cold starts, ten warm ones, a weak
pack; steps in the report).

## Radio basics

### Missing transmit features (Bruce, 2026-12-23)

Bruce, 2026-12-23: "add to the fixes list ... all the transmitting
features we are missing like repeater offset CTSS, tone squelch dual
sideband and any others you find and can think of". Prompted by 2 m FM
working poorly in general (receive and transmit). A survey of the
firmware (bench-1223, c8ca4d76) against a stock IC-705's transmit
features. Bruce wants the first six for the release: being built for
v0.6.0 (Bruce, 2026-12-23) on branches duplex (offset/duplex, auto
repeater) and ctcss (CTCSS/DCS encode, tone squelch, 1750 Hz burst);
DSB-SC transmit and the FM noise squelch after the FM fixes land. The
rest are Planned.

Safety, for every row: each one goes through tx_guard like every
transmission (Transmit ON, the Max TX Power cap, the SWR trip, the
watchdog, the time-out timer); a bench check at 1 % into the dummy load
comes before any use on the air. Duplex and split retune at PTT, so
tx_guard checks the TRANSMIT frequency (the repeater's input) against the
band plan and the region's plan, not the receive one; a repeater offset
that would land outside the band is refused, never clamped. Receive-only
rows (tone squelch, noise squelch, tone scan) never key.

New items (site status, issue):

| Feature | Stock IC-705 | ShackBox today | Notes | Status, issue |
|---|---|---|---|---|
| Repeater offset and duplex (DUP-/DUP+, 600 kHz on 2 m, 5 MHz on 70 cm, auto repeater by band plan, reverse) | yes | memory channels now keep and use the shift, CTCSS/DCS tone and FM-N (firmware/src/app/memory.h, MEMEXT.CSV), applied on recall and captured on WRITE (RC1 job 01, cloud/rc1-01-memory-ch; not yet on the radio); still missing: DR refuses a repeater with an input offset (firmware/src/app/dr.h:57); crates/repeaters reads the offset | the repeater directory should keep and use offset and tone too | memory part built (RC1 job 01); duplex itself #111 |
| CTCSS and DCS encode | yes | missing for voice: only DTMF adds its own CTCSS (firmware/src/app/dtmf_tx.h:52); FM modulator has no tone path (firmware/src/dsp/tx.c:349); library encoders in crates/tonesq/src/encode.rs, no caller | tone deviation about 500-700 Hz, checked on the bench; tone after the pre-emphasis | being built for v0.6.0, In progress, #112 |
| Tone squelch (CTCSS/DCS decode, TSQL/DTCS) | yes | missing in the firmware; decoders in crates/tonesq (ctcss.rs, dcs.rs); squelch is S-meter only (firmware/src/drivers/radio.c:1597) | receive only | being built for v0.6.0, In progress, #113 |
| 1750 Hz tone burst | yes (EU) | missing (DTMF only, firmware/src/app/dtmf_tx.c) | about 0.5 s at the start of an over | being built for v0.6.0, In progress, #114 |
| DSB-SC transmit | no (stock has none) | built, host-tested (2026-12-23, branch dsbsq): QUICK MENU SSB RX DSB also transmits DSB (dsp/tx.c RX_DSB, USB's real part; tx_guard +-3 kHz at band edges, voice only, TXG_DSB_DATA); ISB still receive only (TXG_RX_ONLY) | twice SSB's bandwidth; carrier suppression checked on the tinySA (firmware/docs/DSB_ISB.md, "Transmit"); see [DSB and ISB](#dsb-and-isb) (#65); ISB transmit researched RC1 job 20 (docs/ISB_TX_RESEARCH.md): feasible but needs two audio sources, a laptop + Bruce TX path, not rc.1 | bench check pending, In progress, #115 |
| FM noise squelch | yes | built, host-tested (2026-12-23, branch dsbsq): nfm.c's quieting reading above 6 kHz in the S-meter's word (dsp/armlink.h), drivers/fm_sql.c (SQL 1..49 % noise thresholds 2..10 dB, 3 dB hysteresis, 150 ms hang; from 50 % noise and S-meter), the mute faded over 5 ms (dsp/sqramp.h); TSQL hook in radio.c squelch() | receive only; docs/MANUAL.md "The squelch" | bench check pending, In progress, #116 |
| FM pre-emphasis (750 us) and TX deviation setting | fixed / no | pre-emphasis built, host-tested (2026-12-23, branch dsbsq): the 750 us curve within 0.7 dB from 300 to 3000 Hz, a 260 Hz 2nd-order high-pass (100 Hz 29.5 dB under 1 kHz), 1 kHz at full scale 3 kHz deviation (FM-N 1.5), peaks still held to 5 / 2.5 kHz (firmware/src/dsp/tx.c fm_pre, tests/test_fm_pre.c); deviation setting not built (fixed 5 kHz, FM-N 2.5 kHz) | measure deviation on the tinySA/SDR (bench check pending) | In progress, #117 |
| VOX (gain, anti-VOX, delay) | yes | built, host-tested (2026-12-23, branch voxbk): the SHARC's mic and speaker levels (dsp/voxlvl.c, 5B word, 2A answer), the decision in drivers/vox.c (threshold, anti-VOX, delay, hysteresis, 250 ms staleness), keyed only through tx_poll as TXG_SRC_VOX (PTT Lock, TOT, voice modes only, TXG_VOX_MODE), VOX OFF at every start and after any cut or refusal, VOX key, status bar tag, SET > Function VOX Gain / Anti VOX / VOX Delay (settings 896..898; 874..876 on the branch) | levels uncalibrated: bench check with a real mic, dummy load, 1 % (docs/MANUAL.md "VOX") | bench check pending, In progress, #118 |
| Split, XFC and XIT (delta TX) | yes | built on branch xitbcl, host-tested only, not on a radio: dTX (RIT/dTX held 1 s, shared +-9.99 kHz offset), SPLIT (FUNCTION tile, TX on the other VFO in the same band), XFC (held: listen on the TX frequency); one function, radio_tx_freq, gives the TX frequency and tx_guard checks it (band edges with the mode's width); RIT no longer moves the transmitter | satellite split is #27 | In progress, #119 |
| Tone scan | yes | built, host-tested (2026-12-24, integ, on the ctcss decoder): console `tone scan` turns the SHARC's CTCSS decoder on (any mode but DTCS, what is sent unchanged), reports the tone once the same one is read 300 ms, `tone scan set` makes it the TONE/TSQL tone (saved, mode kept); CTCSS only (no DCS scan), not on FUNCTION (FM's popup is full, 8 tiles) | receive only, never keys; needs our DSP program | bench check pending, In progress, #120 |
| Busy channel lockout | not sure (not checked in the manual) | built on branch xitbcl, host-tested only: SET > Function > Busy Lockout (OFF default, saved), FM squelch open / DV call coming in refuses the key-up, "busy channel" | stricter only: refuses, never keys | In progress, #121 |
| CW full break-in (QSK) | yes | partly: semi break-in and delay exist (firmware/src/rtos/settings.h:326). Not offered (2026-12-23): the HF T/R path is latching relays pulsed through 74HC4094 on the PA unit (VA3BPF's docs/ic705/DSP.md; stock's key-up takes about 35 ms plus a ~10 ms set-coil pulse, key-down an 11 ms reset pulse, docs/TX_SAFETY.md 1.9); nothing in the docs shows solid-state T/R switching, so switching per element would wear the relays and clip the first element (firmware/docs/HF_TX.md) | needs the relays' speed and life measured, or a solid-state path found, before any QSK | Not offered (semi break-in only), #122 |
| D-STAR TX message and GPS position (D-PRS) | yes | message built on branch xitbcl, host-tested only (round trip through our own receiver): SET > DV My Station > TX Message, 20 characters, saved; D-PRS position NOT sent (waits for Bruce's privacy default), decoded only (firmware/src/modes/dprs.h) | position OFF by default; never a stored position in the repo | In progress (message), #123 |
| D-PRS (APRS for D-STAR; Bruce 2026-12-29) | yes | receive built: a caller's position is read from the slow data, its CRC checked, shown on CLOCK and HAMCLOCK (firmware/src/modes/dprs.c, app/world_feed.c). The APRS station list, radar and map: built 2026-12-29, PC-tested, radio check pending (app/aprs_rx.c aprs_rx_dstar). Sending our own position: built 2026-12-29, PC-tested, OFF by default and locked (firmware/src/app/dprs_tx.c) | sending OFF by default, never a stored position in the repo, dummy load check to do | In progress, #170 |
| AH-705 tuner start (TUNE) | yes | missing. Research 2026-12-23 (no code): the IC-705's AUTO TUNE key is CW's zero-beat (VA3BPF's DSP.md, type 7 word), not the tuner; stock starts the AH-705 from the FUNCTION screen's [TUNER] (held 1 s: a manual tune) or by PTT Start on a new frequency (0.5 % below 14 MHz, 1 % above; SET > Function > Tuner, Icom's IC-705 v1.20 additions); it transmits while the tuner tunes, 2-3 s, up to 15 s; the AH-705 needs 5 or 10 W to tune (its 10 W maximum) and is updated over the same control cable (so the [TUNER] jack is a data link, not plain start/key lines). Neither VA3BPF's IO_MAP/BOARD nor our TX_SAFETY.md 1.10 has traced that link | not tonight: the link is untraced, and 5 W is 50 times the beta's 1 % cap (an exception Bruce must decide); trace stock's [TUNER] jack on the bench first; fuller write-up RC1 job 20, docs/TUNER_AH705_RESEARCH.md | Planned, research done, #124 |
| ATU-10 antenna tuner (TUNE without a cable) | no (stock's is the AH-705) | receive-safe part built 2026-12-27, branch cloud/rc2-atu10 for v1.0.0-rc.2, PC-tested, radio check pending: MENU > DIGITAL > TUNER (page 4, Tools) with the tune's sequence (app/tuner.c, host-tested), SWR before and after, power, time left, the result in words, and two settings (tuner type, OFF by default; tune power 1, 2 or 3 W, 2 W by default; bytes 930 and 931). TUNE is LOCKED (TUNER_BENCH_OPEN 0) and nothing connects it to the transmitter | the SWR trip stops a tune in 10 to 20 ms today: the change to tx_guard is written down for the safety review in docs/TUNER_ATU10.md section 6, not made. Then the bench steps there, section 8 (dummy load, known mismatches, power meter). Never by itself on a frequency change, never from USB, Wi-Fi or Bluetooth. No control cable: the IC-705's [TUNER] jack is untraced | In progress: safety review, then bench check, #131 |

Already on the list (not added again): TX EQ, bass/treble (Mic EQ
presets, #78; crates/eq, no hook); speech compressor (#67, built:
firmware/src/drivers/radio.c:1954); RF power control and ALC (#69);
transmit monitor (#9, MONITOR level saved, used only while
transmitting); voice memory TX, the voice keyer (#61, built and
bench-locked: firmware/src/app/vmem_send.h:11); CW keyer memories (#32);
HF CW keying (#66); satellite split uplink (#27); web PTT (#72); every
mode's transmit hook (#41). There already: SSB TX bandwidth (TBW,
firmware/src/drivers/radio.c:980), mic gain (:1953), RF POWER, time-out
timer (firmware/src/drivers/tx_guard.h:612, SET > Function), PTT Lock
(tx_guard.h:38), DV automatic reply (built, bench-locked,
firmware/src/app/dv_send.h), DTMF send (firmware/src/app/dtmf_tx.c).

### Battery pack told apart by itself (Bruce, 2027-01-01)

Status: Planned. Issue #274.

"Also can we auto id the battery": the radio should know by itself whether
the BP-272 (1880 mAh) or the bigger BP-307 is fitted. Today the operator
says which on the BATTERY page, because the radio cannot read it: no ID
line from the pack is known on the board.

- How: count the charge. The charger chip measures the current into the
  pack (steps of 64 mA); summed over one charging between two known
  voltages it gives the pack's size, and the two packs differ by about 1.7
  times. ShackBox is awake while it charges, switched off too.
- The time left and the percentage then use the right size without a
  setting. The choice by hand stays and wins; until the radio has seen one
  whole charging it only says what it found ("looks like a BP-307").
- To find out first: whether the pack's third contact reaches a pin the
  radio can read (that would tell at once), and how far the count is off
  with a worn pack (a worn BP-307 must not read as a BP-272: say "worn"
  rather than guess).
- Receive and measure only. Goes with the battery time left (#86) and the
  percentage (#273).

### Transmit audio EQ presets (K9EID)

Status: In progress.

Status (2026-12-26, branch cloud/rc1-13-mic-eq, RC1 job 13, PC-tested,
NOT on a radio): the transmit microphone EQ is built as a SET > Voice
Modes row with NEUTRAL names (no product name, that permission is still
asked): Flat / Presence / Warm (and Custom from a card). Flat is the
default (byte 1020, mic_eq) and an identity. "Level never above what
goes in": a new library entry sbx_eq_design_mic (crates/eq, shackbox_eq.h)
caps the whole curve so no frequency is above 0 dB, so a preset only cuts,
never boosts, and cannot overdrive the modulator or widen the signal. The
EQ runs on the DV transmit microphone (voc_cmd.c, 24 kHz, app/mic_eq.c);
the float design runs only on the voc task (FP context). CPU: 8 biquad
sections worst case, ~32 ns/sample host gcc -O2. SSB/FM voice RF audio is
on the SHARC and is the laptop's DSP EQ work (not this job). Heil Sound's
courtesy note and the "K9EID"/"In memory of Bob Heil" naming are still
Bruce's step; until then the page shows only the neutral names.

- Transmit audio EQ presets, with a tribute to Bob Heil, K9EID (added
  2026-12-18, Bruce's request): SSB/AM/FM mic EQ presets (e.g. "DX punch":
  cut below ~300 Hz, lift the 1.5-3 kHz presence range; "Ragchew": fuller
  lows), plus a user preset, in the TX EQ settings. Bruce (2026-12-18): the
  punchy preset is named "K9EID" after Bob Heil's call sign (not "Heil",
  the company trademark). Bob Heil became a Silent Key on 2024-02-28,
  so it is a memorial: the site and docs say "In memory of Bob Heil,
  K9EID", and the button stays "K9EID" (not his full name, which is also
  the company's name). Before release Bruce sends a courtesy note to Heil
  Sound; if they object, rename it "Presence". Tune the presets to sit with VA3BPF's new
  filter work (Open705 #33 eSSB, #39 width/PBT/shape, #47 ALC/COMP); a short credit to
  Bob Heil's work in the docs is fine. Curves are our own, not copied from
  any product. Transmit audio only takes effect inside the existing transmit
  path (switch, 1% cap, SWR trip, watchdog); check on the bench with the SDR
  that the EQ does not widen the signal or splatter. Matching receive EQ
  presets too.
  Status (2026-12-20, branch cloud/presets, NOT merged, PC-tested only):
  library done in crates/eq + shackbox_eq.h (sbx_eq_*): Flat, K9EID (300 Hz
  cut, +6 dB at 2 kHz), Ragchew, User (5 bands, -12..+12 dB, refused
  outside), Q2.28 biquads at 8/12/24/48 kHz, never above 0 dB from 3 kHz up
  (1 Hz grid test). See docs/cloud/presets.md. Still to do: (1) merge
  cloud/presets; (2) decide where the EQ runs: ARM (sbx_eq_run on the mic
  samples before the modulator / USB audio) or the SHARC (send the Q2.28
  coefficients; check what may change in DSPPROG first); (3) TX EQ and RX EQ
  settings (preset + 5 user gains; bytes renumbered at the int16 merge) and
  their SET page; (4) headroom: K9EID lifts 6 dB and User up to 12 dB, so
  lower the mic gain or add a fixed -6 dB ahead, and check against the
  compressor/ALC (VA3BPF #47); (5) measure the design time and CPU load on
  the Cortex-A9; (6) bench check with Bruce (dummy load, 1 %, SDR through
  the attenuator): each preset with voice and a 2-tone, no widening or
  splatter; (7) "In memory of Bob Heil, K9EID" on the site/README once it
  runs on a radio; (8) Bruce's courtesy note to Heil Sound before release.

### DSB and ISB

Status: In progress.

- DSB and ISB (added 2026-12-15, Bruce's request): double sideband with
  suppressed carrier (AM without the carrier), and independent sideband with
  different audio on upper and lower. Receive ISB into the stereo headphone
  jack, upper in one ear and lower in the other. Software only, but transmit
  takes twice the bandwidth of SSB, so mind busy bands. Only after SSB
  transmit, power control and the SWR cutoff are bench-tested.
  2026-12-30: ISB transmit built and tested on the PC (voice on one
  sideband, the computer's sound on the other), locked until the dummy load.

### Automatic UTC offset

Status: In progress.

- Automatic UTC offset (added 2026-12-16, later): pick the time zone from
  the GPS position and apply daylight saving by the date, so local time
  follows the RV across zones and the DST changes. Today it is a manual
  SET > Time Set offset (set to UTC-05:00 on 2026-12-16; change to -04:00
  on 2027-03-08 until this is built). Status (2026-12-17): built in the
  firmware (tz.c, SET > Time Set Auto (GPS); merged in beta2-next) and a
  library branch cloud/tz; NOT on a radio. Needs a small zone-boundary table
  (public domain or MIT data, listed in docs/PROVENANCE.md).

### Stock parity and older items

Status: In progress.

- Greyed keys wired (rc1-03 of RC1_JOBS.md, 2026-12-26, branch
  cloud/rc1-03-greyed-keys): SET > Function > Screen Capture (the screen
  to \SHACKBOX\PICTURE\SCRNnnnn.BMP), SET > Others > Clone (settings to the
  card) and Reset (back to the fresh-install defaults, asked twice, never
  turns Transmit on), and the microphone's V/M key (toggle the VFO and a
  memory channel). Host-tested on the PC (test_capture, test_vm,
  test_settings' test_reset) and the simulator builds; the card writes,
  the beep sound and the on-radio feel are radio checks. Still greyed and
  deferred for the radio/laptop: the CALL key (needs a per-band call
  channel stored on the card and a write gesture) and SET > Function >
  Beep Level (needs a key beep through the receive-audio DSP line and the
  input hooks, neither verifiable in the cloud).

- Stock parity and older items (moved here 2026-12-16 from "Added late in
  the chat", Bruce's request): restore what stock has and ShackBox drops
  (D-STAR DR and Terminal/AP, CI-V, USB audio, RTTY decoder screen, voice
  memories, GPS track logger, BT data device, RS-BA1/wfview remote); APRS
  alerts and QSY from beacons; audio peak filter and audio scope; the
  repeater directory by GPS; memory auto grouping; firmware and repeater
  list updates over Wi-Fi. Check each against the README first: some may
  be partly done.

### Instant replay

Status: In progress.

- Instant replay (added 2026-12-16, Bruce's request): always keep the last
  ~30 s of receive audio in a fixed ring buffer (small, fixed size, counted
  in the memory checks); one key plays it back, or saves it to the card's
  recordings folder. For the missed callsign.
  Status (2026-12-17): built on firmware branch replay (151910 checks, 0
  failed; NOT on a radio). 8 kHz IMA ADPCM (4000 B/s) ring in the heap only
  while SET > Function > Instant Replay is on (OFF default; 10/20/30/60 s;
  settings byte 350, older files read OFF); 30 s = 128 KB heap. SPEECH
  plays/stops, held 1 s saves a WAV to REC; EXIT stops. Playback via a new
  SHARC word (0x6F, DSPPROG.BIN changed): refused and ended on transmit
  and in DV modes. Code cost 7.9 KB RAM. To check on the radio: sound,
  clicks, the DSP change, heap with big pages open.

### FPGA choice in the menu

Status: In progress.

- FPGA choice in the menu (added 2026-12-16, Bruce's request; Open705's
  FPGA support is already merged into ShackBox): a setting such as
  SET > Function > FPGA: Stock / Open705 (test). Today Open705's
  src/app/main.c starts FPGATEST.BIN whenever the file is on the card;
  change it so the file is used only when the setting says Open705 (the
  settings are already read before the FPGA starts there), and fall back to
  stock's as now if it fails or is missing. Takes effect at the next start
  (say so on screen, offer a restart). Default: Stock. Show which FPGA is
  running (status bar or SET page, from `radio_fpga_ours`). While running
  on the Open705 FPGA, keep transmit off unless the operator confirms,
  until VA3BPF's harmonics and spurs checks are done; the transmit switch
  and power cap still apply. A missing FPGATEST.BIN with the setting on
  Open705: say so, run stock's.
  Status (2026-12-16 night): built on firmware branch fpga-choice (7
  commits, 114815 checks, 0 failed; screenshots in the simulator): byte 348
  fpga_choice (only 1 = Open705; older files Stock); FPGATEST.BIN used only
  when chosen; a decision table for setting x file x start result, each
  with its message; restart offered from the screen; amber "TEST FPGA" tag
  in the status bar; tx_guard refuses with "test FPGA, not allowed yet"
  until SET > Function > TX on Test FPGA is confirmed on the radio, reset
  at every start. Being merged into beta2. NOT radio-tested.

### VFO A and B

Status: Built 2026-12-28 for rc.3 (app/vfo_ab.h), radio check pending. Found 2026-12-27 in Open705 (its #76); the comparison and the exact
steps are in [cloud/rc2-sister-projects.md](cloud/rc2-sister-projects.md).

ShackBox keeps a second frequency for SPLIT only. Wanted: VFO B with its
own mode, A/B and A=B keys, kept over a power-off. SPLIT stays as ours
is, its limits checked on the transmit frequency.

### P.AMP on or off on VHF and UHF

Status: Built 2026-12-28 for rc.3 (drivers/radio.c vuhf_f24), radio check pending. Found 2026-12-27 in F4JGF's fork of Open705 (`fabb0fd`); the comparison and the exact
steps are in [cloud/rc2-sister-projects.md](cloud/rc2-sister-projects.md).

Above HF our preamplifier is always on. F4JGF names the bits (byte 0 of
the 24-bit front-end word: bit 4 on VHF, bit 3 on UHF) and where stock
1.40 sets them. Check on the radio, receive only, that the S-meter falls
on a NOAA and a 70 cm signal and comes back; the same bytes are used
while transmitting, where nothing may change. On stays the default.

### Band scope direction on Icom's FPGA

Status: Planned. Found 2026-12-27 in F4JGF's fork of Open705 (`683f8c5`); the comparison and the exact
steps are in [cloud/rc2-sister-projects.md](cloud/rc2-sister-projects.md), section 8.

F4JGF turns the scope round on Icom's FPGA. Ours is as Open705's. A strong
FM station 5 kHz above the dial must show right of the middle; if not, it
is one line in `firmware/src/dsp/scope.c`.

### Download a repeater list, with favourites (Bruce, 2027-01-01)

- Issue #292. Planned, nothing built.
- GET REPEATERS on RPT DIR: pressed by the user, over Wi-Fi, with progress and
  CANCEL; an unfinished download never harms the list on the card. Each source's
  name and the list's date are shown with it. The user's own entries and the
  favourites are kept apart and never overwritten; favourites come first.
- Sources as read on 2027-01-01: HearHam says free to use in applications, with a
  JSON API; Open Repeater takes each user's own free key; RepeaterBook's API needs
  approval and a paid subscription, its export is for a registered user's
  personal use; RFinder is a paid subscription.
- First: ask HearHam and Open Repeater whether a radio's firmware may fetch their
  data, and how often. ShackBox never ships or mirrors a list.

## Digital modes

### Decode on the main screen (Bruce, 2027-01-01)

Status: In progress. Built and PC-tested on the local branch mdec; not on a
radio yet. Issue #275.

"Adding more modes on the main receiver screen like dv and digital and then
when cw, or digital modes are selected decode and show the call sign or the
data. And also have a way to click on the data and then go to that modes
screen like ft8 or cw." The same day: "when in vhf and uhf Do not try and
decode the hf digital and the same for all of the modes on the other side";
"On dv we should show the call sign if it is decoded"; "We should be able to
turn the decode on and off in the function menu".

- In CW, in RTTY and on the FT8 and FT4 frequencies what is heard is decoded
  on the radio's own screen, with no page opened: a strip at the foot of the
  band scope with what is decoded (CW and its speed, RTTY, FT8, FT4), the
  call sign the text names and the newest text. Our own call in it: amber.
- A touch on the strip opens that mode's page; EXIT comes back. With nothing
  decoded for a while the strip shrinks to a small key with the mode's name.
- In a digital voice mode the caller's call sign shows under the frequency as
  soon as it is decoded, with CALL OFF too.
- The MODE popup's third page, DATA: FT8, FT4, WSPR, JS8, PSK, OLIVIA, SSTV
  and MORE below 100 MHz; APRS, PACKET and MORE from 2 m up. FT8 and FT4 tune
  to the band's frequency in USB and stay on the radio's screen.
- RTTY, FT8 and FT4 below 100 MHz only; CW and the callers anywhere.
- SET > Function > Decode on Main Screen, ON at first; the FUNCTION popup's
  DECODE tile is the same switch (settings byte 1002).
- Receive only: nothing in it keys, tunes or changes the mode.
- Limits for now: CW at the radio's CW pitch only (no AUTO as on the CW
  page); FT8 and FT4 need the GPS's time.
- Left: the radio check (CW, RTTY, FT8, a digital voice caller, the DATA page
  on both sides, the DECODE tile, the touch and EXIT back, memory while a
  card app opens from a DATA tile).

### Winlink in the firmware

Status: In progress.

- Winlink in the firmware (Bruce, 2026-12-18): after the library merge
  (crates/winlink from cloud/winlink), an inbox/outbox on the card and a
  compose/read page; first over telnet to the CMS via Wi-Fi, then ARDOP and
  packet as their transmit lands; VARA/XARA waits for the research report.
  The Winlink password is entered on the radio, never on the card or in the
  log. Gateway list: GET it and STORE it on the card (Bruce): through
  Winlink's documented routes only (its API within its published terms,
  or the catalog request message over the air), cached in \SHACKBOX\CONFIG
  for offline use with its age shown; a page nearest-first by GPS with
  band/mode filters, distance/bearing and TUNE (as the repeater directory).

### Sleep and battery saving

Bruce, 2026-12-24: "we also need sleep to conserve battery". Issue #127.
In progress.

Built (branch sleep, 2026-12-24; PC-tested, radio check pending): the
last five rows of SET > Function (app/sleep.c, sleep_run.c; settings
bytes 934..938, all OFF by default; rows, not a page of their own, as
APP.BIN had only 2 KB over its 32 KB RAM margin): Sleep after 1/2/5/10/30
min (the backlight off; the panel stays on, as lcd_on() would restart the
sub-CPU), Backlight Dim after 15/30/60 s (DISPLAY_PWM_MIN); woken by a
touch, key, dial, a key-up or the receiver hearing something (the squelch
opening, a DV call), the first input only waking it; never while
transmitting. On the battery, Wi-Fi (wifi_nap: the switch and WIFI.TXT
kept), Bluetooth and GPS each switched off while asleep when nothing uses
them, and back on at waking or external power. The ARM idles with WFI in
the FreeRTOS idle hook (it used to spin). tests/test_sleep.c,
test_settings test_sleep_bytes. Not done: receiver power save (stock's
DSP words are only partly known, docs/ic705/DSP.md "The power saver
cycle"; none is in the code, so none is sent; researched RC1 job 20,
docs/RX_POWER_SAVE_RESEARCH.md: the blocker is a bench current
measurement, keep it out of rc.1), a SLEEP key, the
SHARC/FPGA kept from busy work. Still on the radio: the current drawn
before and after each step (receive only, battery), the time to wake,
that the dial and keys wake it while the backlight is off, and Wi-Fi
rejoining after a nap.

There today: SET > Display's backlight (a level or AUTO) and Screen Saver,
SET > Function's Auto Power OFF. Wanted:
- Sleep: screen off, audio and receive kept (or power-saved), woken by a
  touch, key, dial, PTT or the squelch opening; a SLEEP key and a timer.
- Receiver power save like stock's: the receiver duty-cycled while the
  channel stays quiet (off, 1:1, 1:4, 1:8), never during scan, FT8 or a
  decoder that needs every sample, off while transmitting.
- (Taken out again on 2026-12-24, before beta.3: WFI stops the CPU cycle
  counter that ticks() keeps time with, so the transmit time-out and the log
  ran at about a quarter speed. It comes back in beta.4 with a clock that
  runs through the wait.)
- The ARM idling between ticks (FreeRTOS idle, WFI), and the SHARC and
  FPGA kept from busy work while asleep, where that is known to be safe.
- Wi-Fi, Bluetooth and GPS off on battery when nothing uses them (each a
  setting), and a backlight dim after N seconds without a touch.
- The radio's current draw measured before and after each step (bench,
  receive only). Never wakes the transmitter; Transmit OFF at every start
  and tx_guard unchanged.

### Call lookup everywhere

Bruce, 2026-12-24: "can you also add qrz look up for a call sign if we have
web access and also make sure the codeplug and callsign database [works]
accross all of the system including the world map and such". Issue #130.
Built, not checked on a radio
([how it works](../firmware/docs/LOOKUPS.md)). Part 3, QRZ and HamQTH over
Wi-Fi, is built since rc1-04 (OFF by default, only over a checked link;
[report](cloud/rc1-04-call-lookup.md)) but for the automatic lookup of heard
stations. Before it can answer on a radio, the root certificates of QRZ and
HamQTH have to be found and added. The code plug's people answer once the code plug's
transmit branch is merged.

Before it (read in the code): `crates/lookups` builds and reads QRZ's requests
(PC tests with canned answers); the FT8 page's LOOKUP popup shows
`\SHACKBOX\CONFIG\LOOKUP.BIN`, but nothing fetches or writes it. The code
plug's people (`cp_call_get`) answer only the call screen (`call_ui.c`);
the hotspot page and the world map ask `IDS.BIN` and place a station by its
call's prefix.

To build:

1. **One lookup**, by callsign or by mode and ID, that says where each part
   of its answer came from. Order for the name: the code plug's own
   contacts, its people, `IDS.BIN`, the saved online answer, the call's
   prefix (country only). Order for the place: what the station sent (grid,
   GPS), `STATIONS.CSV`, the saved online answer, the prefix centroid,
   marked approximate. Never on the audio path; the remote task owns the
   card. It finds a call in 100,000 people with a few block reads.
2. **Every page asks it**: call screen, RX history and logs, the world map
   and `/hamclock`, HAMCLOCK.BIN, hotspot, FT8 and the other decoders,
   APRS, contest and POTA (name and state offered, never written over what
   the operator typed). The app kit passes it to card apps.
3. **QRZ over Wi-Fi**: a LOOK UP key, for a heard station or a typed call,
   plus an automatic lookup of heard stations as its own switch. OFF until
   the user turns it on and enters their own QRZ login (masked, never
   logged). Only over a TLS link whose certificate was checked, so it needs
   the root certificates (#108). QRZ gives the full record (grid, position)
   only to its XML subscribers; the page says so. Daily limit, one request
   at a time, answers saved on the card with their age. HamQTH, with the
   user's own login, is the free second choice.
4. **Never a bare "not found"**: say why (Wi-Fi off, no login, no
   subscription, daily limit, not in QRZ).
5. **One station page, opened from any callsign** (Bruce, the same night:
   "can we make it so we can click on a call sign and open the info page
   for them any where in the system"): name, place, grid, distance and
   bearing, IDs, when and where heard, past contacts in the log, each with
   its source and age; a LOOK UP key; EXIT returns to the page it came
   from. A tap on a callsign opens it. Where a tap already does something
   (on FT8 it picks the station to answer), hold the row instead, as the
   LOOKUP popup does now. Opening it never tunes and never keys. One shared
   touch helper, so every list and map marker behaves alike, and card apps
   get it through the app kit. The web pages' callsigns open the same facts.

Tests first: the order of sources, a call in two sources, portable calls
(`W1ABC/P`), a missing or damaged file, a full 100,000-person file, every
"why not" answer, and that no password reaches a log. Then radio steps in
docs/BETA4_RADIO_TESTS.md. Receive and Wi-Fi only; nothing transmits.

### DV code plugs

Bruce, 2026-12-24: "do we have any manual and software on building code
plugs for all of the dv modes we need this as well". Issue #126. In progress.

Today MENU > MEMORY keeps frequency, mode and name per channel
(`MEMORY.CSV`); the DV settings are one set per mode (SET > DV Modes);
CHIRP import drops D-STAR calls; `IDS.BIN` gives DMR names.

Wanted:
- A code plug on the card: channels with each DV mode's own fields (DMR
  colour code, time slot, talk group or private contact, RX group list;
  D-STAR UR/RPT1/RPT2 and DR repeater list; YSF DG-ID; P25 NAC and talk
  group; NXDN RAN; M17 CAN and destination), contact and talk-group lists
  with names, RX group lists, zones. Selecting a channel sets the mode's
  settings; transmit stays behind tx_guard and the band plan (a channel
  outside it is receive-only).
- Import from common programming-software exports (AnyTone, GD-77/OpenGD77
  CSV, Icom's D-STAR repeater list CSV) and from CHIRP, with every refused
  row reported by line. Formats from published documentation and sample
  files only; no GPL CPS source (qdmr, OpenGD77 CPS and the like) read.
- A code plug builder page on shackbox.app that runs in the browser
  (nothing uploaded), writing the card file; a manual chapter.
- Library first (crates/codeplug, PC tests), then the builder, then the
  radio's pages.

RC1 (job 10, cloud/rc1-10-site-tools): the browser code plug builder now
also exports to an **Icom memory CSV** (CS-705 / `Csv\MemoryCh`;
round-trips through our own importer) and a **Yaesu FTM-6000 ADMS CSV**
(analog FM/AM only, the one cleanly published Yaesu layout; golden-tested,
no importer to round-trip, not checked against ADMS or a radio). A Yaesu
ADMS *import* is still deferred (no single ADMS format). The builder and
the other browser tools (map maker, presets editor, theme editor) are
published as pages of the site under `site/tools/`, byte-identical to the
`web/` tools; everything in the browser, nothing uploaded
(docs/cloud/rc1-10-site-tools.md). The code plug's own card format and the
radio's pages are still the remaining work.

### JS8Call (JS8)

Status: In progress (issue #125). Inbox and relay built 2026-12-26 (RC1
job 17, branch cloud/rc1-17-js8-inbox): `crates/js8` `inbox` (MSG, MSG TO:,
QUERY MSGS and the `>` one-hop relay, with the card file JS8INBOX.BIN),
the `sbx_js8_inbox_*` C interface, and the JS8.BIN glue (app/js8_inbox.c:
relay off by default, nothing keys by itself, a console `inbox` command).
PC- and host-tested (cargo 19, C interface 40, app glue 41 checks, 0
failed); the on-screen view and the radio test are the merge step. See
docs/cloud/rc1-17-js8-inbox.md and docs/JS8.md.

(What was built uses JS8Core, which is MIT, so JS8.BIN is MIT and lives here:
docs/PROVENANCE.md. The plan of 2026-12-24 below was not needed.)

Research 2026-12-24: no clean published description covers JS8's
LDPC(174,87) matrix, its message packing or its text tables (varicode and
the JSC dictionary): they are only in JS8Call's GPL-3.0 source (the IETF
draft draft-pesce-ndas-js8 points to that source for them). So Bruce made
an exception (CLAUDE.md, Rules): JS8 is a separate GPL-3.0 card app,
APPS\JS8.BIN, in its own repo (ShackBox-JS8), which may use JS8Call's
source; nothing of it enters ShackBox's MIT code. Receive first (Normal,
Fast, Slow; decoded text, heartbeats, directed messages), then transmit
through tx_guard with a bench check. Estimate: receive 2-3 weeks,
transmit 1-2 more, inbox and relay after.

- JS8Call (Bruce, 2026-12-24: "I need to add js8call to the list"):
  keyboard chat and store-and-forward messaging (heartbeats, relays,
  directed messages, @groups, inbox) on FT8's 8-FSK modulation in timed
  slots (Slow 30 s, Normal 15 s, Fast 10 s, Turbo 6 s), HF and 6 m in SSB
  data. RESEARCH FIRST, no code until Bruce decides: JS8Call is GPL-3.0,
  so its source is never read or copied; look for a published description
  of the frame format, compression, per-speed Costas arrays and directed
  commands that is not the GPL program. Our own crates/ft8 (MIT) is the
  likely base for the physical layer. Then receive first (library and PC
  tests, then the page), transmit later through tx_guard, bench-locked
  until a 1 % dummy-load check; relays and heartbeats are automatic
  transmit (Auto TX watchdog and unattended limits).

### More modes, in the roadmap order

Status: In progress.

- More modes, in the README roadmap's ranked order (added to this list
  2026-12-16, Bruce's request; all PLANNED, MIT-compatible specifications
  only): (1) more SSTV modes: PD120/PD90/PD180 (ISS events), Scottie
  S1/S2/DX, Robot 36/72 (only Martin is built); (2) PSK31/63/125 decoder
  and keyer (the detector already names PSK31); (3) NAVTEX (SITOR-B),
  reusing the RTTY demodulator; (4) POCSAG paging (for example DAPNET,
  439.9875 MHz); (5) IL2P and FX.25 on the packet and APRS stack; (6) a CW
  skimmer; (7) Olivia; (8) WEFAX; (9) MSK144 and JT65/JT9; (10) 9600 baud
  packet (then AIS and 9600 satellite telemetry), after DSP work.
  9600 packet research (RC1 job 20, 2026-12-26, no code,
  docs/PACKET_9600_RESEARCH.md): the flat 24 kHz digital discriminator feed
  is right for direct-FSK 9600 at the symbol rate; the 12.5 kHz channel is
  marginal (same limit as AIS), robust copy needs a wider channel (SHARC
  work or the FPGA wide stream); a receive decoder is SHARC/ARM only, no
  FPGA work. Transmit is a new TX path for the laptop + Bruce.

## Digital voice & networks

### Built-in hotspot (MMDVM replacement) with cross-mode

Status: In progress.

- Built-in hotspot, an MMDVM replacement with cross-mode (Bruce,
  2026-12-18: ShackBox is a one-stop radio replacing many devices, less
  space in the RV): a simplex hotspot inside ShackBox (not a separate app):
  handheld <-> 705 on RF, 705 <-> network over Wi-Fi; DMR (Homebrew
  protocol), YSF, P25, NXDN, M17, D-STAR; cross-mode by reframing for
  same-codec pairs first. Branch hotspot on ram-boot-heap. Protocols from
  published documents only (MMDVMHost/DMRGateway/YSFGateway/DMR2YSF/
  Pi-Star/WPSD are GPL: never read). RF transmit to the handheld via
  tx_guard (TXG_SRC_HOTSPOT), bench-locked; the unattended-hotspot
  automatic-control question is Bruce's to decide. Half duplex: no duplex
  (two-slot DMR) hotspot and no simultaneous cross-band repeat.
  Hotspot answers (Bruce, 2026-12-18 late): the DMR network password is
  stored on the card like WIFI.TXT (masked on screen, never logged); the
  DMR network gets the radio's GPS position (Bruce's own choice at run
  time: the setting defaults to none for every other user, and no repo
  file holds his real position or grid); after the bench check the
  hotspot may key UNATTENDED with limits (2 min a call, 60 an hour,
  Transmit OFF stops it, tx_guard as always). Branch hotspot (13 commits,
  689575 checks, 0 failed) receives DMR/YSF/M17/DExtra; not yet: RF->net
  relay, P25/NXDN/DPlus/DCS/FCS, transcoding, TLS lookups (at int16 with
  the winlink branch's TLS).

- MMDVM and the hotspot: check, verify, finish (added 2026-12-16, Bruce's
  request; he thought it was already worked on). Today (README): MENU > DV
  GW is a receive-only D-STAR DExtra link to a reflector over Wi-Fi,
  PC-tested in the firmware, not tried on a radio; transmit to the
  reflector is TX LOCKED. Not built: the 705 as an MMDVM modem for
  Pi-Star/WPSD, the other modes (DMR, YSF, P25, NXDN, M17) on the hotspot,
  D-STAR Terminal/AP mode. First verify what exists on the radio and report
  what works; then fill the gaps (protocols from published docs only, no
  GPL code), transmit behind the switch, cap and watchdog.

### Hotspot on HamClock, HamClock as an app, online lookups

Status: Planned.

- Hotspot on HamClock and HamClock as an app (Bruce, 2026-12-18): who is
  live on the hotspot is plotted on the HamClock map (on-radio CLOCK page
  and /hamclock web page), positions from what the station sends (YSF GPS,
  D-STAR DPRS, DMR GPS/talker alias, M17), then the user's own card files,
  then the prefix centroid marked approximate; no account-based online
  lookups without Bruce. HamClock also as its own standalone app
  (HAMCLOCK.BIN via the app loader, after XARA.BIN): full-screen map, grey
  line, propagation, live decoded and hotspot stations, with the hotspot
  running inside it, for an always-on display in the RV.
  Online lookups (Bruce, 2026-12-18: "good for qrz and also other options
  along with WiFi and stored data"): QRZ XML with the user's own login,
  HamQTH, RadioID.net, aprs.fi (own key), each within its terms, OFF until
  credentials are entered (masked, never logged, HTTPS only for secrets),
  only for stations heard, results cached on the card for offline use.

### Network Terminal mode for every DV mode

Status: In progress (2026-12-20): built for D-STAR (DExtra), DMR (Homebrew/
BrandMeister), YSF and M17 and on master (1782270a7, firmware
overnight-merge): TERM key on DV GW, HOTSPOT.TXT, a 3-minute talk limit,
console `netterm`; PTT goes to the network over Wi-Fi, never on the air.
The console command answers on the radio; not yet tried against a real
network. P25 and NXDN not built.

- Network Terminal mode for every DV mode (Bruce, 2026-12-19): like
  stock's D-STAR Terminal/AP mode, but for D-STAR, DMR, YSF, P25, NXDN
  and M17. The 705 joins the network over Wi-Fi; you talk on the 705's own
  mic (PTT) and hear the reflector or talk group on its speaker, with NO RF
  transmitted. Mic -> our own encoders (AMBE+2-style for DMR/YSF/P25/NXDN,
  D-STAR's AMBE, Codec 2 3200 for M17) -> the network protocol; network ->
  our decoders -> the speaker. Builds on the hotspot branch's network
  receive (DMR Homebrew, YSF, M17, DExtra) and needs its network transmit.
  Protocols from published documents only (no MMDVM/DMRGateway/YSFGateway/
  ircDDBGateway/Pi-Star code). A network PTT is not RF, but it still goes
  out on real reflectors and talk groups: behind its own switch, the
  operator's call/IDs from DV My Station, the DMR network password on the
  card (masked, never logged), a talk timeout. First: DMR (BrandMeister)
  and D-STAR (restoring stock's Terminal mode), then YSF, M17, P25, NXDN.

### More digital voice modes

Status: Planned.

- More digital voice modes (added 2026-12-17, Bruce's request). Today
  beta.2 has Open705's D-STAR, DMR, YSF, P25, NXDN and M17 (receive and
  low-power transmit, not yet re-tested on a ShackBox build). Add:
  (1) FreeDV, HF digital voice (Codec2 over an OFDM modem; 700D/700E/1600
  first). Licence check first: the codec2/FreeDV library is LGPL, so it
  cannot be read or copied; build from published specifications only
  (the Codec2 and FreeDV mode documents, if their licence allows reading)
  and check where Open705's c2enc.c came from before reusing it
  (answered 2026-12-20, Bruce: the M17 code and c2enc.c are ShackBox's
  own, cleared for use). Needs the
  SSB audio paths (receive exists; transmit needs SSB audio out).
  (2) dPMR (ETSI TS 102 658; 4FSK 2400 symbols/s, AMBE+2 like DMR, so the
  ARM vocoder and 4FSK demodulator may be shared). Receive first.
  (3) TETRA DMO, receive only, as a listening mode (ETSI EN 300 392 /
  EN 300 396; pi/4-DQPSK, ACELP voice per EN 300 395, whose ETSI reference
  code has its own licence: check before use). Unencrypted traffic only;
  never attempt to decode encrypted calls. Research first: how much amateur
  TETRA activity exists, and whether the FPGA/DSP give a wide enough IQ
  path (25 kHz channel).
  (4) Hotspot digital voice for DMR, YSF, P25, NXDN and M17, and hotspot
  transmit: already part of "MMDVM and the hotspot" above.
  (5) Cross-mode (added 2026-12-17, Bruce): the radio on one mode talking
  to a network or reflector on another (e.g. DMR on the radio to a YSF
  room, D-STAR to DMR). Easy pairs share a voice codec and need only
  reframing: DMR, YSF DN, NXDN and dPMR all use AMBE+2; YSF VW and P25
  share IMBE. Pairs with different codecs (D-STAR's AMBE, M17's Codec2,
  P25/IMBE against AMBE+2) need a full decode and re-encode on the ARM:
  measure CPU time and the delay, and expect some audio loss. Also needed:
  mapping calls and IDs (DMR ID <-> callsign, from IDS.BIN), talk group
  or room choice, and each network's cross-mode rules (some forbid or
  restrict it). The MMDVM cross-mode tools (DMR2YSF and the like) are GPL:
  ideas and protocol documents only, never their code. Transmit to the
  network side is behind the same switch, cap and watchdog.
  Everything that keys goes through the transmit switch, power cap and
  watchdog. Add each to shackbox.app once tested on the radio.

### Talk DV from the web page's microphone

Status: In progress. The blocker (a browser gives the mic only to an
https page) is researched in RC1 job 20, docs/WEB_HTTPS_RESEARCH.md: what
a server-side TLS socket on the Wi-Fi module needs, and that the first
step is proving the NWP's TLS server socket on the radio.

- Web mic for DV (Bruce, 2026-12-20; cloud/web-mic-dv, docs/WEB_MIC_DV.md
  and docs/cloud/web-mic-dv.md on that branch): talk digital voice with the
  microphone of the phone or computer that has the radio's web page open,
  (A) on RF like the hand mic, (B) straight to a network over Wi-Fi (no
  RF). Built and PC-tested on the branch (NOT on a radio): crates/webmic
  (8 kHz packets signed with the web PTT session; the over ends on PTT
  drop, 300 ms gap, bad signature or 2 min), sbx_webmic_* (bound to the
  webptt gate), webptt Gate::session, web/webmic.js + webmic.html. M17 is
  cleared (Bruce, 2026-12-20: the M17 code and firmware c2enc.c are
  ShackBox's own; the LGPL codec2 library stays unread). Still to do:
  (1) merge cloud/web-mic-dv (1598 tests, 0 failed; clippy, ARM, C, node
  tests pass); (2) firmware: POST /mic in wifi/web.c calling
  sbx_webmic_push in the Wi-Fi task, and serve the page piece or fold the
  TALK key into web_page.html (measure 10 requests/s with Connection:
  close); (3) firmware: sbx_webmic_pull into an SPSC ring for the voc task
  (silence while filling, stop when ended); (4) path A: the DV mode's
  tx_sample gets the web sample instead of the SHARC mic while a web over
  runs, keyed only by radio_tx_ask(TXG_SRC_WEB) through tx_guard, radio
  mic muted; (5) path B: fill Network Terminal's 8 kHz ring from the web
  ring (netterm unlock, Transmit ON, call/IDs as now); (6) the secure
  page: browsers give the mic only to https or localhost. Bench/beta:
  Chrome's insecure-origin-as-secure setting or a localhost relay on a
  laptop; release: HTTPS from the NWP's TLS server socket with a
  per-radio cert made by shackbox-setup, installed once on the phone
  (prove the NWP's TLS server on the radio first); try iOS Safari and
  Android Chrome; (7) RAM: 6.5 KB static (.data); lend it from the heap
  if short; (8) bench (Bruce, dummy load, 1 %, SDR not cabled): web over
  on FM/D-STAR/DMR decoded by a second radio, page closed or Wi-Fi lost
  mid-over stops within 300 ms, Transmit OFF mid-over, far-end level and
  delay; path B on DExtra, DMR, YSF, M17 with the radio never keying.

### Call alert: somebody is calling you, in every digital voice mode

Status: Built (v1.0.0-rc.1, tested on a computer, radio check pending):
docs/CALL_ALERT.md says what alerts in each mode and what can not be known.
Not built, still ideas: a list of friends to alert for when the call is not to
you, an ON/OFF for each mode, the call back set up at one touch (today: the
caller's station page), a DMR maker's own "call alert" page, P25's call alert
message, dPMR (needs an own-ID setting), a beep level (the radio has none yet),
the alert in the Network Terminal checked on a real network.
Asked by Bruce, 2026-12-26:
"the alert feature which I do know is in dstar where it will notify if
somebody is looking for you, we should see if that can be in other dv
modes". Receive only: it never answers by itself.

Wanted: a call addressed to your own call or ID, on RF, on the hotspot or in
the Network Terminal, gives a beep (its level, or silent), a box on any page
with who, mode, channel or room and time, and a mark on the top bar until it
is seen; a list of missed calls; one touch opens the caller's station page
or sets the call back up (keying stays with the PTT). Each mode ON or OFF, a
list of calls to alert for even when the call is not to you (friends), a
quiet time, and one alert per caller in some minutes.

There today: D-STAR knows a call to you (app/dv_set.c, dv_to_me) and uses it
for the call sign squelch and the auto reply; no alert, no missed list.

What tells that the call is for you (each to be checked in the published
specification or on the air before it is built):

| Mode | The sign | Expected |
|---|---|---|
| D-STAR | UR is your call | Sure: decoded today |
| M17 | the destination is your call | Sure: it is in every call's header |
| DMR | a private call to your DMR ID | Sure. The "call alert" page some makers send is their own: research |
| NXDN | an individual call to your ID | Likely |
| P25 | a unit to unit call to your ID | Likely; its call alert message: research |
| dPMR | the called ID is yours | Likely |
| YSF | the destination call; most radios send ALL | Seldom useful; DG-ID and the caller's name instead |

### AllStar Link node

Status: In progress. The wire side (crates/iax2) and the radio side's pure
core are built and host-tested (app/allstar.c, the ALLSTAR.TXT config and
the gate that keeps the node off; cloud/rc1-21-allstar-node, docs/ALLSTAR.md);
the socket, task, microphone/speaker path and the page are the merge's
remaining work, and nothing connects until AllStarLink answers (OFF by
default; docs/ALLSTAR_TERMS.md, docs/SERVICES.md).

ShackBox as an AllStar node over Wi-Fi. AllStar is analog FM on RF; nodes
are linked over the internet with IAX2 (IETF RFC 5456) carrying G.711
mu-law audio at 8 kHz over UDP (about 64 kbit/s). First as a network node
(the 705's own microphone and speaker, nothing keyed, like Network
Terminal), later as a link node for a handheld on FM simplex (RF transmit
through tx_guard, bench-locked, the hotspot's unattended limits). Written
from RFC 5456, ITU G.711 and AllStarLink's published documents only (the
usual AllStar software is GPL and is not read). Needs the user's own node
number and password from AllStarLink, entered on the radio, masked and never
logged; AllStarLink's terms for third-party node software are checked
before anything connects. Library first (IAX2 frames and call states,
mu-law, jitter buffer), then the radio. The rules are in CLAUDE.md.

Cross-mode (Bruce, 2026-12-23): AllStar becomes one more endpoint of the
hotspot's transcoding (XCODE, docs/HOTSPOT.md), so a DMR, YSF, NXDN, D-STAR
or P25 handheld can talk on AllStar through the 705: each voice frame is
decoded to 8 kHz audio and sent as mu-law, and back. One call at a time.
M17 only if the codec2 exception covers it. Network-to-network bridges
(a talk group or EchoLink tied to an AllStar hub) wait until each
network's rules on bridges are checked and Bruce decides.

### EchoLink

Status: Built for rc.3 (2026-12-28, issue #89), PC-tested, OFF by default;
the first contact is Bruce's, on the radio.

NET VOICE > EchoLink: the operator's microphone and speaker talk to one
EchoLink station or conference over Wi-Fi, with their own validated call sign
and password (masked, never logged). Nothing goes on the air. **No cross-mode
and no bridge to any other network** (access policy item 4; Bruce, 2026-12-28:
"do not link it like they say not to"), so the cross-mode idea of 2026-12-23
is dropped for EchoLink. How it was built and where the byte layouts come
from: `docs/ECHOLINK_RESEARCH.md`.

Not built: calls that come in, the proxy, stations that use the Speex codec.

### Region codes of EU and UK radios

Status: Planned (2026-12-23, issue #102; follow-up of #7, closed). The
per-region transmit plans are built and retested on the US radio, but only
the development radio's region code is known. Codes of real European and UK
IC-705s, from their owners' `region` output, let those radios use their own
plan instead of the narrowest. Data from owners only; no Icom files.

### HamClock app land outline

Status: In progress (noticed by Bruce 2026-12-23 on beta.1; issue #101).
Built on master 2026-12-23 (ffeac6a8b..3436e5445): app/world_card.c reads
WORLD.MAP into the app's own buffers with the CLOCK page's checks, and the
app draws the land as the CLOCK page does; a missing or bad map shows a
short note (test_world_card 56, test_hc_app 49, test_sim_hamclock 27, all
0 failed; HAMCLOCK.BIN +1,736 bytes). Also fixed on the way: a STATIONS.CSV
of 7,681..8,191 bytes was dropped without a word. Radio test pending.

HAMCLOCK.BIN's map shows the grid, the day/night line, sun, moon and
markers but no land; ShackBox's own CLOCK page draws WORLD.MAP's land on the
same card. A known follow-up (docs/cloud/hamclock-app.md): the app has no
heap and world_file.c allocates, so it needs a static-buffer loader for the
5,620-byte WORLD.MAP. Not built today (bug fixes only).

### Reflector host list

Status: In progress (found 2026-12-23 testing the hotspot on the radio;
issue #93). Built on master 2026-12-23 (abe42c60f..3e6dc3344):
\SHACKBOX\CONFIG\REFLECT.CSV (NAME,HOST[,PORT][,NETWORK]; 8.3 name), read
when the hotspot starts; an empty HOST (DExtra) or a SERVER without a dot
(DMR/YSF/M17) is looked up there, and (2026-12-24, cloud-rest) so is a bare
name typed in DExtra's HOST ("XRF757"); a typed host with a dot always wins
(firmware/docs/HOTSPOT.md; test_refl_list 111 checks). Not yet: the radio
test, updating the list over Wi-Fi, the host's source on the screen.

The hotspot turns XRFnnn into xrfnnn.xreflector.net, but those names no
longer resolve, and no single domain covers the XRF reflectors now (757 under
openquad.net, 310 under xrefl.net). Today the user types each host under
HOST, and the page says so (d7ce799e1). Wanted: a host list on the card,
reflector name to host and port for DExtra and the other networks, picked by
name, updated over Wi-Fi from a public list whose terms allow it or edited
by hand; a typed HOST still wins. Host lists from GPL projects are not copied
without checking their licence. Not built today (bug fixes only).

### DV network directory

Status: In progress (Bruce, 2026-12-23; issue #104). Use DVRef's published
lists (YSF, and the other DV networks it offers: DMR masters, XLX, M17,
P25, NXDN, D-STAR reflectors), credited (CC BY 4.0), within its fetch limit
(about once per list every 6 hours), cached on the card as DVDIR.BIN
(crates/dvdir). On the radio: a LIST key in DV GW SETUP for the current
NET, with search; a pick fills SERVER/PORT (or REFL/HOST for DExtra), never
a password. First the PC tool (tools/dvdir_fetch.py) builds the file; the
radio's own Wi-Fi refresh comes once its TLS is proven on the radio.

On-radio refresh planner (RC1, rc1-05-pskrep-lists, cloud): the picking
and the one-per-six-hours limit are built in crates/dvdir (refresh.rs, 7
host tests) -- which of the five DVRef lists (YSF/DMR/M17/P25/NXDN) is due,
a failed try waiting its six hours too. OFF by default in a job-05
settings byte (app/dvref_cfg.h, byte 988; byte 989 the enabled lists). The
Wi-Fi HTTPS fetch, the rebuild of DVDIR.BIN and the SET row that drives
the planner are the laptop/radio step (docs/cloud/rc1-05-pskrep-lists.md).

Room picker on every network (2026-12-24, cloud-rest; not on a radio): the
one LIST page, a table row a kind (app/dvdir_pick.c). DMR: masters (SERVER,
PORT) and talk groups (the TG on the master SETUP has; the slot as set:
the directory gives none); M17: SERVER, PORT and the module; YSF: rooms,
FCS greyed; D-STAR: XRF and XLX (REFL, HOST) pickable, REF and DCS greyed.
P25 and NXDN are in the file but no NET links them (no link code of ours),
so no LIST shows them yet. Nothing new transmits.

XLX linked via DExtra (RC1 job 14, 2026-12-26; not on a radio): an XLX
reflector runs the DExtra protocol, so the hotspot reaches it with the
DExtra link it already has — `dextra_dstar_ref` accepts `XLX`+3 characters,
`configure_link` links an XLX name by host (no xreflector.net DNS), and the
LIST makes XLX pickable under D-STAR. DCS and native FCS stay greyed: no
citable non-GPL byte-level link handshake exists (only GPL gateway source).
REF (DPlus) stays greyed too and is greyed as "REF: needs D-STAR
registration": a DPlus reflector links only a callsign registered in the
US-Trust gateway system, which ShackBox cannot grant. XLX's DMR and Fusion
sides are reachable through the existing DMR / YSF networks pointed at the
XLX module (configuration, no new protocol). See docs/HS_NETWORKS.md.
Encrypted calls stay blocked as on the other networks. No settings byte.

### WIRES-X rooms and nodes

Status: In progress (Bruce, 2026-12-23; issue #92). YSF/FCS room picker
built, not on a radio (2026-12-24, cloud-rest).

C4FM (YSF) already receives and transmits on RF (Open705's work), the DG-ID
is a setting, and the hotspot links to YSF reflectors over Wi-Fi (receive).
ysf_core.c can make the WIRES-X DTMF room-change frames a YSF gateway reads.
Missing: WIRES-X itself, Yaesu's network of rooms and nodes, with a room list
and connect/disconnect from the radio's screen as on a Yaesu radio.

WIRES-X is closed: a node is Yaesu's HRI-200 or a PDN with a node ID Yaesu
registers. Before any code: is any of it published, and what do Yaesu's terms
say? The open path is YSF reflectors (and FCS), already started in the
hotspot: a room picker and connect/disconnect on the radio for those. GPL
gateways (YSFGateway, MMDVMHost, Pi-Star, WPSD) are never read. No Yaesu
names, artwork or icons in the UI. Not built today (bug fixes only).

Research (2026-12-23, public pages only, no code read; details on #92):
Yaesu publishes no WIRES-X network protocol; the HRI-200 manual gives only
its ports, an end-user licence for the purchaser, and a node registered by
the HRI-200's serial (a portable node by the radio's ID); the over-the-air
commands Yaesu documents are analog DTMF only (#nnnnn connect, #99999 or *
disconnect, #66666 status). So: no WIRES-X node or client, and no copy of
the undocumented in-frame commands. Open path: a YSF room picker on the
radio fed by DVRef's list (it took over the YSF registry in 2025; its data
is said to be CC BY 4.0 with a fetch limit in its AUP: Bruce reads
dvref.com/aup/ before any code fetches it), cached on the card, credited.
FCS rooms: the list is public, but no protocol document outside GPL
programs was found, so FCS linking waits. Later maybe: accept the analog
"#nnnnn" form as a shortcut to pick a YSF room.

Built (2026-12-24, cloud-rest; not on a radio): DV GW SETUP > LIST on the
YSF NET lists the YSF rooms in DVDIR.BIN with its search; a pick fills
SERVER and PORT as typing them does, LINK ON / OFF is on the LIST page
too (the existing YSF link), and the title shows the room linked. FCS
rooms are listed greyed, "FCS link not built yet". Five digits typed in
SEARCH pick that YSF room when exactly one has that number. The radio
says "YSF rooms", never WIRES-X; no Yaesu names or artwork; nothing new
transmits (app/dvdir_pick.c, app/hotspot_ui.c, tests/test_dvdir_pick.c).
The same LIST now serves every DV network (see DV network directory, #104).

### DMR through a repeater

Status: PC-tested, radio check pending (2026-12-29, [DMR_REPEATER.md](../firmware/docs/DMR_REPEATER.md)); transmit is locked until its bench check. Found 2026-12-27 in F4JGF's fork of Open705; the comparison and the exact
steps are in [cloud/rc2-sister-projects.md](cloud/rc2-sister-projects.md), section 2.

ShackBox hears both slots of a repeater but transmits direct mode only.
Wanted: a wake-up burst (at most three tries), the slot clock from the
repeater's CACH, then 30 ms on and 30 ms off with a soft ramp. Written
from ETSI TS 102 361-1 and 361-2, with the slot clock and burst builder
tested on a PC first.

### Digital voice microphone level

Status: Built 2026-12-28 for rc.3 (12 dB lower, `firmware/src/dsp/armlink.c`), radio check pending. Found 2026-12-27 in Open705 (its #80); the comparison and the exact
steps are in [cloud/rc2-sister-projects.md](cloud/rc2-sister-projects.md), section 4.

Open705's users reported DMR, YSF, P25 and NXDN as much too sensitive;
VA3BPF measured it against FM and lowered it by 12 dB. We have the same
line as before his fix. The exact change is in the report. Network
Terminal and the voice memories take the microphone elsewhere: check
them at the same time.

### Hotspot: one live page, and one key for RADIO, TERMINAL, HOTSPOT (Bruce, 2027-01-01)

- Issue #289. In progress: the live page (who is heard, on a map, as it happens)
  is being built on its own branch. Not on a radio yet.
- One key with three positions: RADIO, the ordinary radio; TERMINAL, the radio's
  own microphone and speaker to the network, never on the air; HOTSPOT, a
  handheld talks through the radio. The page always shows which one it is.
- HOTSPOT shows the frequency, mode and power before it can transmit, and needs
  one confirming touch. The transmit check, its limits and the start by hand
  after each power-on stay as they are. What is missing is said on the page,
  with the place to set it.
- Repeaters and talk groups come first: the favourites at the top, then the
  repeater list; a small FREQ key for simplex. Leaving gives back the frequency
  and mode from before.

### The hotspot's call sign list, downloaded and kept on the card (Bruce, 2027-01-01)

- Issue #291. In progress. Built: DV GW > SETUP > LINKS > IDs makes the radio's
  own list (call sign, name and place by DMR ID) from the `user.csv` that the
  operator downloads from RadioID.net, and shows its size and date;
  `tools/ids_make.py` does the same on a PC. Tested on a PC with made-up people;
  on the radio the page opens and says when the file is missing.
- Left: the real list on the radio, with its time; and the download by the radio
  itself, which waits for RadioID's registration: only when the key is pressed,
  with progress and CANCEL, and a broken download never harms the list there.
- RadioID.net's list may not be passed on: ShackBox never ships it, each user
  gets a copy from the source.

## Receive-only decoders

### Scanner mode for public safety listening

Status: In progress.

- Scanner mode for public safety listening (added 2026-12-17, Bruce's
  request): receive only. The 705 receives 30-200 MHz and 400-470 MHz, so
  VHF high (150-174) and UHF (450-470) systems are in reach; 700/800 MHz
  systems are not. Build on the existing SCAN page and memories:
  (1) conventional scanning by groups (police, fire, EMS, weather) with
  priority channels, hold, lockout, skip of busy carriers, and a log of
  what was heard (time, frequency, talkgroup/ID when digital);
  (2) mixed analog FM and digital channels in one scan list: the radio
  already decodes P25 Phase 1, DMR and NXDN, so each channel picks its
  mode, and the call shows its unit/talkgroup IDs;
  (3) trunk tracking later: follow a P25 Phase 1 control channel (and DMR
  Tier III, NXDN Type-C/D) and jump to the voice channel for chosen
  talkgroups; P25 Phase 2 (TDMA) needs a new decoder. One receiver, so one
  call at a time.
  Encrypted traffic is never decoded: show "encrypted" and move on.
  Status (2026-12-17): phase 1 built on firmware branch scanner (SCAN >
  SCANNER; 207597 checks, 0 failed; NOT on a radio): \IC-705\SCANNER.CSV
  (FREQUENCY,MODE,NAME,GROUP,PRIORITY,LOCKOUT; docs/SCANNER.md) or the
  memory channels; up to 8 groups, priority every 2 s, hold/skip/lockout,
  60 s busy-carrier skip, 2 s resume; P25 unit/talkgroup IDs; P25
  encrypted calls skipped (other modes don't flag encryption);
  SCANLOG.CSV heard log (rotates at 64 KB). 7.3 KB heap only while
  scanning. Trunking: phase 2.
  Trunk following (2026-12-26, RC1 job 19, shackbox-modes, host-tested, NOT
  on a radio): P25 Phase 1 (crates/p25trunk) and now DMR Tier III
  (crates/dmrtrunk) and NXDN Type-C (crates/nxdntrunk) over a shared
  receive-only follower (crates/trunkfollow), with the C interface
  (sbx_p25t_* / sbx_dmrt_* / sbx_nxdnt_*). Receive only, clear calls only;
  band plan from the operator's file for DMR/NXDN. P25 Phase 2 (TDMA) voice
  framing is built (crates/p25p2, sbx_p25p2_*). Left for the laptop: the
  firmware TRUNK.CSV readers and page wiring, and the radio checks (the DMR
  CSBK CRC mask, the NXDN CRC convention, the grant field positions). See
  firmware/docs/SCANNER.md and docs/cloud/rc1-19-trunking.md.
  Channel lists: the user's own file on the card (a simple CSV, documented),
  plus an import of CHIRP-style CSV; no frequency database is shipped
  (RadioReference's data may not be redistributed: check its terms before
  any import tool). Laws: listening is legal in most of the US, but some
  states restrict scanners in vehicles (often with an amateur licence
  exemption) and some countries forbid it: the docs must say so plainly.
  The trunking and decoder projects (OP25, DSD, SDRTrunk, trunk-recorder)
  are GPL: ideas and the published TIA-102 descriptions only, never code.
  Add it to shackbox.app once tested on the radio.

### 800 MHz receive test build and P25 trunk tracking

Status: Planned.

- 800 MHz receive test build and P25 trunk tracking (added 2026-12-17,
  Bruce's request; goal: listen to an 800 MHz P25 Phase 1 statewide trunked
  system, receive only, clear talkgroups only, on the radio with no SDR or
  laptop). Idea from the chat (unproven): from 25 MHz up the LMX2571 local
  oscillator sits 39.35 MHz above the signal (Open705 docs/ic705/SUBCPU.md
  section 5); set it to (f + 39.35 MHz) / 2, about 445-454 MHz for 851-869 MHz
  (Icom's own row 9, divide 10, VCO 4.45-4.54 GHz, so no new PLL table),
  and its SECOND harmonic mixes the tower side down to the IF. Unknowns: how much the 70 cm input
  filter and preamp cut at 860 MHz, and the harmonic mixing loss (guess 10-20
  dB more). Also possible later: a new LMX2571 row dividing by 5 (VCO 4.3-5.4
  GHz -> 860-1075 MHz fundamental; check the datasheet's allowed dividers).
  Note: Icom's table row 8 (LO 215.35-439.35 MHz, total divide 20) would need
  a VCO near 8.8 GHz at its top: fix that row before using LOs in that range.
  Build it as a SEPARATE receive-only test build (its own branch and card,
  never in a release build until proven): transmit hard-disabled in that
  build whatever the setting says, and every change to the PLL table checks
  the lock flag. Steps: (1) the bench sweep: the HackRF on receive only as
  the sweep source into the 705 through an attenuator (HackRF transmit only
  into the cable, low level, never an antenna), from 450 to 900 MHz, logging
  the 705's level at each step, for both the harmonic setting and a direct
  one; report the curve; (2) if a strong local tower is heard, the control
  channel decode (P25 Phase 1 TSBK, from the published TIA-102 description,
  never OP25/SDRTrunk/DSD code); (3) trunk tracking as in the scanner's
  phase 3: follow the control channel, hop to the voice grant for chosen
  talkgroups, play it, hop back; encrypted calls show "encrypted" and are
  skipped. Laws: say plainly in the docs that listening rules (mobile scanner
  laws) vary by state. Add to shackbox.app as Planned now; Added only after it
  hears a real tower on the radio.

### ACARS receive

Status: In progress.

- ACARS receive (added 2026-12-17, Bruce's request): aircraft text
  messages on VHF airband (131.550, 131.725, 130.025, 129.125 MHz and
  others by region), 2400 bit/s MSK on AM, so it decodes from the AM audio
  the ARM already gets. Receive only, never transmits (airband transmit is
  not allowed for amateurs). Show messages on a page (flight, registration,
  label, text), with positions on the map/radar when a message carries
  one, and save to the card. The decoders acarsdec and similar are GPL:
  never read their code; build from public descriptions of the format
  (ARINC 618 itself is paywalled), cite sources in docs/PROVENANCE.md, and
  find a real recording to test against. Note for users: in some countries
  listening to or keeping airband data is restricted; say so in the docs.
  Later, maybe: VDL Mode 2 (D8PSK, 25 kHz wide) needs a wider IQ path than
  the audio, so it waits for DSP work.
  Status (2026-12-17): library merged to master (crates/acars; decodes the
  public-domain sample). Firmware page built on branch acars-page (MENU >
  DIGITAL > ACARS; 207389 checks, 0 failed; NOT on a radio): six channels
  in AM, message list and full text, BCS failures marked, positions as
  text marked unconfirmed (not mapped), \SHACKBOX\ACARS\ACARS.TXT (two
  256 KB files). 18.6 KB heap + 8 KB stack only while open. Airband
  transmit refusal now tested for all six channels.
  Research (2026-12-17, scratchpad report, not in the repo): 2400 bit/s
  MSK, 1200/2400 Hz tones, NRZI, 7-bit ASCII + odd parity LSB first;
  check value believed CRC-16/KERMIT (0x8408 reflected, start 0): to be
  confirmed on a recording. Test file: Wikimedia Commons Acars_sample.ogg
  (public domain; decodes to a known registration/flight/label). Position
  text in labels H1/20 (e.g. POS N43312W123174), units unconfirmed.
  Listening: allowed in the US; an offence in the UK (WTA s.48) and
  Germany; Japan forbids divulging or using it. Docs must say so.

### VDL2 receive

Status: Planned. Found 2026-12-27 in F4JGF's fork of Open705; the comparison and the exact
steps are in [cloud/rc2-sister-projects.md](cloud/rc2-sister-projects.md), section 5.

31.5 kbit/s D8PSK in a 25 kHz channel: wider than our audio path, so the
DSP must hand over a wider signal first. The same path would serve 9600
baud packet and AIS.

### Several scan lists, on and off, scanned together (Bruce, 2027-01-01)

- Issue #293. In progress: built for online update 10, tested on a PC and in the
  simulator, not on a radio yet.
- Built: each list is a file in `\SHACKBOX\CONFIG\SCAN`, SCANNER.CSV stays the
  first; SOURCE turns lists and built-in sets ON or OFF, and all that are ON are
  one pass; NEW, RENAME and DELETE on the radio; ADD asks which list; the page
  says how many channels are on and how long a pass takes.
- Left: a key for the next list, lists edited on the web page, and read from a
  CHIRP or RepeaterBook export. Receive only.

## Operating (POTA/SOTA, contest, Field Day, fox, emergency)

### One-tap activity presets

Status: In progress.

- One-tap activity presets (added 2026-12-18, Bruce's request): a preset
  such as "POTA 20 m CW", "FT8 40 m", "Winlink", "2 m APRS" or "local
  repeater" sets the frequency, mode, filter and that mode's settings at
  once and opens that mode's own screen, so it is ready to use. Presets are
  a file on the card (\SHACKBOX\CONFIG), editable on the radio and the web
  page; a few defaults ship. With GPS, offer the nearest repeaters from the
  repeater directory as presets. A preset only tunes and opens a page: it
  never turns transmit on and never keys up.
  Status (2026-12-20, branch cloud/presets, NOT merged, PC-tested only):
  library done in crates/presets + shackbox_presets.h (sbx_preset_*): file
  format in docs/PRESETS.md (name;freq;mode;filter;page;key=value...), bad
  lines skipped and reported by line number, 5 shipped defaults, band-limit
  check (refused, never clamped), nearest repeaters as presets; no transmit,
  PTT or power field exists. See docs/cloud/presets.md. Still to do: (1)
  merge cloud/presets; (2) the preset page on the radio (a MENU tile or
  FUNCTION key: buttons, refused lines shown with their numbers); (3) the
  on-radio editor saving \SHACKBOX\CONFIG\PRESETS.TXT (add it to sd_paths;
  write the defaults on first start); (4) applying a preset in the firmware:
  sbx_preset_check with the region's band table, then mode, frequency,
  filter, FT8 offset, keyer speed/pitch, APRS path, duplex, tone, DCS, then
  open the page, with a firmware test that Transmit, Max TX Power, PTT and
  RF POWER never change; (5) a "nearest repeaters as presets" key on the
  repeater directory page (sbx_preset_add_nearest); (6) the web page editor
  for the same file; (7) check the default frequencies against a band plan
  and per region (APRS 144.800 EU, 145.175 AU; the Winlink 145.010 default
  is only a placeholder); (8) the nightly UI test walking the preset page;
  (9) workbench entry on the site moves to Added only after it runs on a
  radio.
  Status (2026-12-26, cloud/rc1-09-presets, job 09): the firmware page and
  editor are built and simulator-tested. app/preset.c + app/preset_ui.c:
  the list, tune and open-page (1-3 above), the on-radio editor writing
  \SHACKBOX\CONFIG\PRESETS.TXT with NEW/EDIT/DELETE and SAVE (the editor
  edits name/frequency/mode/filter/page and the mode settings that bear on
  the preset: FT8 offset, keyer WPM/pitch, APRS path, repeater shift,
  CTCSS tone, DCS), and an ADD RPT key that adds the nearest repeaters from
  the last RPT DIR search (5 above). test_preset.c covers the editor logic
  against the real library (441 checks) and the fake (438); tools/
  test_tx_paths.py (81,025 checks) proves the page and editor never tune a
  transmit frequency, key, or touch Transmit, the power cap, the PTT or RF
  POWER. The web page editor (6) exists at web/presets.html; applying a
  preset's mode settings when you tune it (4) stays out on purpose, since
  tone and duplex are transmit-side and the preset page is kept clear of
  settings writes; the preset only carries them, shown not set. Not done:
  a radio test (8, 9), the default-frequency region review (7).

### POTA/SOTA mode

Status: In progress.

- POTA/SOTA mode (added 2026-12-16, Bruce's request): one screen with a
  POTA/SOTA switch, for both sides of the contact.
  Activator: log contacts on the radio (the logbook crate already counts
  POTA activations), show progress toward the 10 contacts a valid
  activation needs, and save the ADIF log to the card's logs folder for
  upload. Self-spot (park or summit, frequency, mode) to the POTA or SOTA
  spot list over Wi-Fi; most users will have Wi-Fi only through a phone
  hotspot, so make that the main way, and with no connection queue the
  spot and send it when Wi-Fi comes back. To check: whether an APRS
  spotting gateway exists for POTA/SOTA (spotting over the air; that
  transmits, so it goes through the transmit switch, power cap and
  watchdog), and whether log upload has an open API or stays a manual
  ADIF upload.
  Hunter: pull the live POTA or SOTA spot list over Wi-Fi, pick an
  activator, and the radio tunes to that frequency and mode; log the
  contact with the park or summit reference for the hunter's own awards.
  Check each site's terms for automated spot reads and posts first.
  Website: once this is built, running on the radio and tested, add it to
  the feature list on shackbox.app (and the README), with its real status.
  Status (2026-12-17): phase 1 built on firmware branch pota (MENU >
  DIGITAL > POTA; 141063 checks, 0 failed; being trimmed for RAM). Activator
  (reference check, 10/4 count by POTA's own dupe rule, ADIF with MY_SIG /
  MY_POTA_REF / MY_SOTA_REF to \IC-705\POTA, self-spot queue file only),
  hunter (spot list from a card file, a touch tunes, receive only). No
  network code. Research (firmware docs/POTA_SOTA.md): POTA's spot API
  has no published terms or docs: ask POTA before phase 2. SOTA's API terms
  require joining its API-consumers group, give new apps read-only access,
  and say AI-generated software may not connect without prior approval:
  no SOTA network code until the SOTA team approves (Bruce to ask).
  NOT on a radio.

### Scout mode

Status: In progress.

- Scout mode (added 2026-12-16, Bruce's request; name not final): a
  receive-only band watch for picking a band. The radio hops the FT8
  frequencies band by band (one receiver, so one band at a time, a couple
  of 15-second slots each), decodes what it hears and plots the stations
  by grid on the map (the HamClock-style screen), giving a rough picture
  of which bands are open and to where, offline, like PSK Reporter on the
  radio. Never transmits. It can't run at the same time as the MMDVM
  hotspot (same receiver), so these are two modes the operator flips
  between: hotspot mode shows who is talking, scout mode shows band
  openings. The map keeps the last scan with its time on it after
  switching. Add it to shackbox.app once built and tested on the radio.
  Status (2026-12-17): built on firmware branch scout (MENU > DIGITAL >
  SCOUT; 120939 checks, 0 failed; NOT on a radio): hops the FT8 dial table
  160 m-2 m, 1-4 slots a band, per-band summary, CLOCK map squares by band,
  refuses the hotspot, pauses FT8 in Background, restores on STOP.

### Satellite mode

Status: In progress.

- Satellite mode (added 2026-12-16, Bruce's request; already in the README
  roadmap as PLANNED, nothing built). In this order:
  (1) receive only: orbit prediction (SGP4, our own code from the published
  model, MIT-compatible; elements from a file on the SD card), GPS time and
  position, a pass list and sky plot, and the downlink kept tuned for
  Doppler through a pass (FM birds such as SO-50 first, then SSB);
  (2) satellite digital receive: APRS via the ISS, SSTV for ISS events,
  1200 BPSK telemetry, 9600 later once the DSP gives a wide discriminator;
  (3) transmit only after the bench check: FM uplinks with split, tone and
  Doppler, then linear transponders, all behind the transmit switch, power
  cap and watchdog. The 705 is half duplex: no full-duplex monitoring of
  your own downlink. Add it to shackbox.app once tested on the radio.
  Built 2026-12-30 (#27): UPLINK on the SAT page, FM with tones and linear
  transponders (inverting too), computer-tested, locked until its bench
  check (firmware/docs/SAT_UPLINK.md).

### CESSB (controlled-envelope SSB)

Status: In progress.

- More average power from speech at the same peak. Built 2026-12-30: a key on
  the TX EQ page, computer-tested (1.1 to 1.6 dB with a made-up voice),
  locked until its bench check (firmware/src/dsp/TX_AUDIO.md).

### CW coach

Status: In progress.

- Help with a CW contact while it happens (Bruce, 2026-12-30). Built the same
  day: DIGITAL > CW > COACH (app/cw_coach.c the reading and the advice,
  app/cw_coach_ui.c the panel, crates/cwassist the messages). It shows their
  call, report, name and town, says what is going on and what comes next,
  explains abbreviations and Q codes, and has the next message ready: one touch
  sends one message through the KEYER's way out (kmem_send, tx_guard), or send
  it by hand and touch NEXT. Computer-tested, radio check pending. A practice
  contact with a simple bot stays with the Morse trainer.

### Analog bridge (FM handheld to a digital network)

Status: In progress.

- A plain FM handheld talks to the 705, and the 705 passes the voice to a
  digital network and back (Nick's idea). Handheld to network, receive only,
  built 2026-12-30: DV GW > SETUP > LINKS > FM IN, needs a tone squelch, under
  the operator's own call, never to or from AllStarLink or EchoLink; OFF by
  default, computer-tested, radio check pending (firmware/docs/HOTSPOT.md
  "FM IN"). Network to handheld transmits FM: locked until its bench check.

### Awards and log sync

Status: In progress. LOG SEND's direct uploads to QRZ, eQSL, Club Log, HamQTH
and Wavelog are built and PC-tested (2026-12-26, branch cloud/rc1-15-log-uploads,
[what is built and what is open](cloud/rc1-15-log-uploads.md)): each OFF, not on
a radio, not tried at a real service. Open: the root certificates of their
servers, Club Log's key for the program, Wavelog servers' roots.

- Awards and log sync: DXCC, WAS, WAZ, VUCC, IOTA, POTA, SOTA and the
  rest (added 2026-12-18, Bruce's request; "the true ShackBox"). From the
  logbook crate's contacts, track progress for each award: worked and
  confirmed counts by band and mode, what is still needed, and a "new one"
  flag on decodes, spots and the scanner (a new DXCC entity, state, grid,
  park or summit). Pages: one HamClock-style map page per award (DXCC
  entities and CQ/ITU zones shaded worked/confirmed, US states for WAS,
  grids for VUCC, parks and summits for POTA/SOTA), plus an operator-type
  view (DXer, contester, POTA/SOTA activator or hunter, VHF/grid chaser)
  that picks which counts and pages show first.
  Log sync over Wi-Fi (phone hotspot first; queue uploads when offline):
  ARRL Logbook of the World (upload is a TQSL-signed file made with the
  operator's own LoTW certificate; first check whether signing can be done
  on the radio or the page hands a file to TQSL on the PC), Club Log, QRZ
  Logbook, eQSL, HRDLog/HamQTH, POTA and SOTA (POTA has no published API
  terms; SOTA requires prior approval for AI-written software, see the
  POTA/SOTA item). Download confirmations back (LoTW QSL report, Club Log
  matches) to mark contacts confirmed. Each service's terms checked before
  any automated access; publish only what the operator chose.
  Secrets: API keys, passwords and the LoTW certificate/key live only on the
  operator's card or radio settings, never in the repo, logs or tests,
  masked like the Wi-Fi password; uploads never run unattended without the
  operator turning sync on. Data: DXCC entity and prefix tables need a source
  whose licence allows shipping (check cty.dat and ARRL's list; otherwise a
  user-supplied file); list it in docs/PROVENANCE.md. Library parts (award
  rules, prefix lookup, ADIF fields, upload file formats) are PC-testable
  and can go to a cloud session; pages and network code go to the firmware.
  Add to shackbox.app as Planned now; Added only after it runs on a radio.
  PC companion (Bruce, 2026-12-18): a small ShackBox program on the shack
  PC (Windows first, then Mac/Linux) that the radio finds on the home Wi-Fi.
  When the radio comes back in range after operating out, it syncs on its
  own: new contacts since the last sync go to the PC (ADIF, each contact
  once, resumable if the link drops), and the PC does the uploads (LoTW
  signing through the operator's own TQSL, so the certificate never leaves
  the PC; Club Log, QRZ, eQSL and the rest), then sends confirmations and
  award counts back to the radio. The radio only offers its log to a PC it
  has been paired with (a one-time code shown on the radio), never to any
  machine on the network; sync on/off is a radio setting, OFF by default.
  Direct uploads from the radio stay as the fallback when there is no PC.

### Emergency mode

Status: In progress.

- Emergency mode (added 2026-12-16, Bruce's request): one button turns
  the 705 into an ARES/emergency go-kit radio. Bruce: start it by pressing
  a key quickly 4 or 5 times (the count a setting), like a phone's
  emergency SOS, the POWER key if possible. Check first whether POWER
  presses reach ShackBox while it runs (the sub-CPU handles keys and
  power) and that it can't clash with power-off or hold-POWER-for-stock;
  if not, use another key. Show a short "Emergency mode" screen with a
  cancel before anything changes, so a pocket press is harmless. Loads the operator's net
  frequencies (a list on the card the operator writes, nothing preset),
  dims the screen and trims power use, shows estimated battery hours
  left, and logs check-ins and messages with GPS time (logbook/ADIF).
  APRS position beaconing and, later, ICS-213 forms over packet (AX.25/BBS
  stack) with no laptop. Anything that keys up still goes through the
  transmit switch, power cap and watchdog; the mode never turns transmit
  on by itself. Add it to shackbox.app once tested on the radio.
- Sending, built closed (RC1 job 08, 2026-12-26): the APRS emergency
  beacon and ICS-213 / radiogram forms over packet are the page's own
  transmit moves, which wait for Bruce's yes and a safety review. Their
  logic is built and host-tested in `firmware/src/app/emg_send.c`
  (beacon comment, form-to-packet line split, peer-call check) but kept
  closed: `EMG_SEND_ENABLED` is 0, the file is not in APP.BIN, and the
  EMERGENCY page still never transmits (`tools/test_tx_paths.py`). What
  opening it needs is in docs/EMERGENCY.md "Sending (built closed)".

### Fox hunting and direction finding

Status: In progress.

- Fox hunting / direction finding (added 2026-12-16, Bruce's request):
  receive only. Walk or drive around; the radio logs signal strength
  (S-meter, and the band scope's level for the tuned signal) against the
  GPS position every second or so, and plots it on the map as coloured
  dots (APRS map/radar code), with the strongest readings and a rough
  best-guess location. Optional: the operator marks bearings by hand when
  using a directional antenna, and the map draws the lines and their
  crossing. An attenuator setting (and RF gain) so strength still changes
  close to the transmitter. Saves the track to the card. The hound side
  never transmits. With one antenna the strength map and the body-fade
  turn are the method; instant bearings (needs several antennas) are out.
  The fox side (Bruce agreed): the 705 as the hidden transmitter, a timed
  beacon with the call in CW, behind the transmit switch, power cap and
  watchdog. Add it to shackbox.app once tested on the radio.
  Status (2026-12-17): hound side built on firmware branch fox (MENU >
  DIGITAL > FOX; 122039 checks, 0 failed; NOT on a radio). ~1 reading/s
  (S-meter dB, scope level, GPS, ATT, RF) as coloured dots around you;
  best guess = strength-weighted centroid of the 8 strongest (can only land
  where you went: within 60 m in tests); hand bearings with crossings;
  ATT (HF only so far), RF gain steps; track to \IC-705\FOX\FOXnnnn.CSV;
  28 KB only while the page is open. Fox (transmit) side not built.

### Contest mode

Status: In progress.

- Contest mode (added 2026-12-16, Bruce's request; best on the bigger rigs
  after the port to the IC-7100/7110, but the logic is radio-independent):
  logging on the radio with a live dupe check (logbook crate), exchange
  entry, CW and voice keyer memories, a rate meter, Cabrillo export. On
  rigs with two receivers, watch a second band for multipliers while
  running. Any keying goes through the transmit switch, cap and watchdog.
  - RC1 job 07 (2026-12-26, `cloud/rc1-07-contest`): Field Day **bonus
    points** are entered on the page now (a BONUS key, kept as journal
    lines, in the score and the Cabrillo claimed score); host-tested, the
    screen not yet seen on a radio. The **CW keyer** from the contest page
    is not wired (sending keys the radio, which the transmit-path audit
    lets the KEYER page alone do), but its plumbing is in and tested
    (`contest_keyctx` fills the keyer's macros from the log); the SEND key
    is a bench-reviewed laptop change.

### Field Day

Status: In progress.

- Field Day (added 2026-12-16, Bruce's request): the contest engine with
  the Field Day rules, plus networked logging over Wi-Fi so every station
  in the tent shares one log and one dupe list, and a running points and
  bonus-points tally everyone can see (also on the web page).
  - RC1 job 07 (2026-12-26): the web page (`web/fieldday.*`) and its
    feed/log JSON (crates/fdnet) are built and node-tested; the firmware
    now has the feed API (header synced) and a tested accessor
    (`fd_net_feed_json`/`fd_net_log_json`). The web.c route, the page's
    gzip embedding, and where the networked station's class/section/power
    come from are the laptop's integration (docs/FIELDDAY_ENDPOINTS.md).

## Maps, weather and APRS

### Full-screen APRS map, weather and propagation pages

Status: Planned.

- Full-screen APRS map, weather and propagation pages (added 2026-12-18,
  Bruce's request; prompted by BI1BIF's IC-705 firmware patch 1.10.0 adding
  a weather forecast, shortwave propagation and a better APRS full-screen
  map). BI1BIF's firmware has no open licence: feature ideas from its public
  announcements only, never its code, files or screenshots copied.
  (1) APRS map on the radio: the LVGL screen for the radar and baked street
  map (crates/aprs radar.rs, crates/mapfile and tools/mapbake are done and
  PC-tested; the firmware drawing, symbols, pan/zoom by touch and dial,
  station tap for details, track trails, and the map files on the card in
  \SHACKBOX\MAPS are not). (2) Weather forecast page: over Wi-Fi from a
  public source whose terms allow it (e.g. the US National Weather Service
  API for the GPS position; check terms and rate limits; outside the US,
  another open source or none), cached on the card with its age shown;
  offline, NOAA weather radio on 162.4-162.55 MHz is one key away. (3) HF
  propagation page: solar flux, K/A index, band conditions by day/night,
  from a public feed whose terms allow it (e.g. NOAA SWPC), cached, shown on
  the CLOCK/HamClock page too; plus ShackBox's own Scout results as
  real on-air evidence. Receive and Wi-Fi only; nothing transmits.
  Weather display, more (Bruce, 2026-12-20, "check BI1BIF's weather
  display"; from BI1BIF's public README and issues only, nothing of theirs
  read or copied): theirs is a FUNCTION page 2 key with weather and HF
  propagation over Wi-Fi. Lessons from their public issues: #80 the
  weather map does not show while propagation does, #72 "No data. Tap
  refresh." with Wi-Fi on and no reason given, #75 users ask for °F/°C
  (and miles/km on APRS maps). So ours: (a) a WEATHER tile on MENU, plus
  the FUNCTION screen key; (b) current conditions, today and a 3-day
  forecast for the GPS position (or the grid's centre if no fix), with
  alerts (NWS alerts in the US) shown first in red; (c) units chosen in
  SET (°F/°C, mph/kmh, inHg/hPa, miles/km, kept per radio; US default
  °F/mph); (d) never a bare "no data": say why (Wi-Fi off, not joined, no
  internet, source refused, no position) and show the last good forecast
  with its age; (e) a small radar/precip map only if an open source's terms
  allow it, else none; (f) it fetches only when the page is open or once an
  hour in the background (set OFF by default), with the source's rate
  limits and a User-Agent of ShackBox only (no call sign or e-mail sent);
  (g) RV use: the forecast follows the GPS as the RV moves. Tests: parser
  host tests on saved sample answers, every "why no data" case, unit
  conversions.
  Status (2026-12-20, branch cloud/weather, not merged yet; PC-tested
  only, never against a live NWS/SWPC answer or on a radio):
  crates/weather + sbx_wx_* (include/shackbox_weather.h) give the NWS and
  SWPC readers (incl. NOAA R/S/G scales), alerts sorted with red flags,
  the units byte, a 3164-byte cache record, the why-no-data reasons and
  the fetch planner (background OFF by default, User-Agent "ShackBox");
  details in docs/cloud/weather.md. STILL TO DO: (1) merge cloud/weather;
  (2) firmware HTTPS fetch (Wi-Fi TLS, shared with Winlink/POTA) calling
  sbx_wx_next/sbx_wx_done, sbx_wx_set_net from the Wi-Fi state and
  sbx_wx_set_position from GPS + My Station grid; (3) MENU WEATHER tile
  and FUNCTION key; (4) the WEATHER page: alerts first in red, current
  conditions, today + 3 days, place name, reason line + data age, "from
  grid" note, credit "Weather: NWS. Space weather: NOAA SWPC."; (5) SET:
  units byte and Background fetch switch (OFF), bytes renumbered at the
  int16 merge; (6) cache file \SHACKBOX\CONFIG\WEATHER.BIN (sd_paths
  entry), load at start, save after each good answer; (7) CLOCK page
  solar panel from sbx_wx_space (flux, Kp, A, R/S/G); (8) first live check
  of every NWS/SWPC answer on the radio (alerts?point= never tried live);
  (9) measure ARM RAM, stack and code size; (10) nightly UI test and the
  site workbench (In progress). Outside the US no source is chosen yet
  (the page says "US only"); the radar/precip map is not built (needs a
  source whose terms allow it).
  RC1 update (job 06, branch cloud/rc1-06-weather; PC/host-tested, not on a
  radio): the outside-US source is now wired. Open-Meteo is fetched when
  /points says the place is outside NWS coverage (planner fallback), giving
  current + daily + an hour-by-hour forecast; the WEATHER page shows the
  next hours then the daily outlook, with the "Weather data by
  Open-Meteo.com" credit (CC BY 4.0). A WX tile on the FUNCTION popup opens
  the page. Radar picture: a free global source (RainViewer) allows personal
  use with attribution but is PNG map tiles the radio cannot render, so it
  is not built; terms and the recommendation are in
  docs/cloud/rc1-06-weather.md. Still to do: the radio checks, persisting
  the world forecast in the cache, a place name outside the US, and the
  no-US-source gap is now closed.

### HamClock web page

Status: Built (rc.4, 2026-12-29), PC-tested; the solar, band and hotspot
panels wait for a check on a radio (firmware/docs/HAMCLOCK_WEB.md).

- HamClock web page (Bruce, 2026-12-18): a full-size HamClock page on the
  radio's Wi-Fi web server, drawn in the browser from the radio's live
  data (decoded stations from FT8/FT4/WSPR/APRS/DV with grids, grey line,
  own position, band/time), like the APRS web map design (web/aprsmap.html):
  a small JSON feed from the radio, the drawing in the browser, so the
  radio's own screen stays free. Also: solar and propagation data for the
  CLOCK page and the web page; first check whether the radio's Wi-Fi can
  fetch the public HTTPS feeds (e.g. NOAA SWPC) and their terms; if not,
  the optional ESP32 companion fetches them. The live screen mirror on the
  web page already gives screenshots. ESP32 companion (later, optional):
  the Bluetooth keyboard bridge and a big-screen HamClock.

### APRS offline street map

Status: In progress.

- Idea (Bruce, 2026-12-19): APRS offline street map behind the radar.
  Roads, towns, coastline from OpenStreetMap (ODbL: credit "(c) OpenStreetMap
  contributors" on the map); pan by touch, zoom by MAIN dial, follow/recentre
  on the radio, stations drawn on it. Our own compact vector tile format and
  drawer (no GPL code; BI1BIF's compared only from public pages and a
  review: they do offline vector maps from OSM PBF, v1.10.0). Map file made
  on shackbox.app in the browser (pick an area) like the SD card maker, put
  on the card or sent with `put` over USB/Wi-Fi; heap only while APRS is
  open; checks: RAM floor 32768, stack_depth.py, sim screenshots.
  Getting maps (Bruce, 2026-12-19: "how to download the maps", like
  BI1BIF's converter page): a step-by-step page on shackbox.app: 1) pick
  your state/region and download its OpenStreetMap extract (.osm.pbf, e.g.
  from Geofabrik: link only, the user downloads it); 2) drop it on the
  page, which converts it in the browser (nothing uploaded) to our map
  file, showing size and the area covered; 3) save it to the card (the SD
  maker) or send it with ic705_update.py over USB. Several regions merge
  into one file. Maybe later: ready-made maps per US state on the site
  (ODbL: credit and offer of the data). Docs: docs/MAPS.md + site guide.
  Status (2026-12-20, branch cloud/map-pbf, NOT merged, NOT on a radio):
  the "Getting maps" page is built in web/ (mapmake.html, mapmake.js,
  osmpbf.js): .osm.pbf read in the browser, nothing uploaded, several
  extracts merged, optional "(c) OpenStreetMap contributors" label. Its
  output is byte-identical to tools/mapbake (fixture and random extracts,
  5 encodings); 12 node tests, 1117 cargo tests 0 failed, clippy clean; a
  4.6 MB made-up extract took 1.3 s, 30 MB JS heap in headless Chromium.
  See docs/cloud/map-pbf.md. Still to do, in order:
  (1) review and merge cloud/map-pbf; (2) try a real extract (a small
  state, e.g. Rhode Island, from Geofabrik) on the page, in Chrome,
  Firefox and Safari, and measure time and memory (a whole state is only
  estimated at 250-500 MB; the page refuses over 20 million road nodes);
  (3) move the page into site/ (e.g. site/maps/) and link it from the home
  page; (4) ic705_update.py: accept SHACKBOX/MAPS/NAME.O7M (built
  2026-12-29 for rc.3, radio and tool; the BBS's stories too); (5) the radio's map screen: LVGL
  drawing of crates/mapfile behind the APRS radar, pan by touch, zoom by
  MAIN dial, recentre, the credit in a corner, files from \SHACKBOX\MAPS,
  heap only while APRS is open (the big part; nothing built); (6) Bruce
  decides: a separate attribution label kind (proposal in
  docs/MAP_FORMAT.md; until then the credit is a kind 0 place label at the
  area's south-west corner); (7) later: relations (big lakes; mapbake
  lacks them too), ready-made maps per state on the site, docs/MAPS.md.
  Status (2026-12-26, RC1 job 11, branch cloud/rc1-11-street-map; step (5)
  above, the radar side): the street map is drawn behind the APRS radar's
  dots, not a whole MAP app. app/aprs_map.c (pure, host-tested) draws the
  map for the radar's own view (our place centred, the same metres a pixel
  as the dots) into an RGB565 buffer, reusing the MAP app's reader
  (sbx_mapfile_*), the APRS geometry (sbx_map_*) and map_draw's rasteriser;
  test_aprs_map runs it over the ocean-tiles fixture (27 checks, 0 failed).
  app/aprs_map_card.c (remote task) scans \SHACKBOX\MAPS, lends the buffer
  from the heap only while the overlay is on (page_mem; refused gracefully),
  and renders; aprs_ui.c puts the canvas behind the dots and shows the ODbL
  credit. Off by default (settings 1012); console `aprs map on|off`.
  Receive only, tx_guard untouched. NOT on a radio, NOT ARM-built (the
  cloud cannot): the LVGL wiring, the heap headroom for the ~166 KB block
  and that it does not slow the radar are the laptop's and the bench's.
  Pan/zoom-by-touch of the map itself and the attribution-label kind are
  still the full MAP-app item, not this overlay. See
  docs/cloud/rc1-11-street-map.md.

## Apps & UI

### MENU as folders, and App Settings

(Bruce, 2027-01-01; branch cloud/menu-folders, merged into update10 the same
day; issue #272.) "Clean up the menus so everything is not duplicated but is more folder
like ... all setting pages for any app is also a field in the settings page
... less but more organized menus that are easy to navigate and understand."
**Done: on the radio on 2027-01-01, in the test build of online update 10.**

- MENU is one page of ten tiles: the folders RADIO, DV, DIGITAL, CW, PACKET,
  LISTEN, FIELD, MAPS and TOOLS, and SET. Every mode, app and tool has one
  tile in one folder; nothing is in the menu twice. DV has two pages of tiles.
- EXIT and every return key go back to the page this one was opened from, on
  the row or the page of tiles it was left on.
- SET > App Settings lists the pages and apps that keep their settings in a
  view of their own (DV GW, AllStar, EchoLink, MORSE, BBS, MESHCORE, WL GW,
  DX CLUSTER) and opens each on them. MENU > DV > SETTINGS lists digital
  voice's settings pages.
- The operator's own menu (EDIT) is a new file format, `SHACKBOX-MENU 2`. A
  menu made before the folders is not used and not deleted.
- What was built, what was changed on purpose, the radio checklist and the
  self-test's changes: [cloud/menu-folders.md](cloud/menu-folders.md). The
  pages and their ways back: [MENUS.md](../firmware/docs/MENUS.md).
- On the radio (2027-01-01): the checklist's items 1 to 6 and 8 to 10, and
  the nightly self-test (430 passed; 3 failures of the test itself, older
  than the folders, pass once corrected; 2 skipped as before).
- Missing: checklist item 7 on a radio (a tile whose app file is missing
  says "not installed": PC-tested only), and Bruce's yes to the "Changed on
  purpose" list.

### ShackBox SDK

(Bruce, 2026-12-27, for v1.0.0-rc.2; branch cloud/rc2-sdk.) One zip with which
anyone can write a ShackBox card app without our source tree.
**In progress. PC-tested, radio check pending.**

- `tools/make_sdk.py` makes `ShackBox-SDK-1.0.0-rc.2.zip`: the public headers,
  the app kit and the receivers compiled for the radio, a simulator for a Linux
  PC, the template, three examples, the guide and every licence. `sdk.py` has
  five commands: compiler, new, build, test, copy.
- Receive only. The headers have no transmit, and the build refuses the transmit
  mark. That is not a lock: an app has full control of the hardware.
- An app says which SDK version it was built for and who made it. The radio
  refuses one that is too old or too new, and the APPS page shows "by NAME" and
  "Not a ShackBox app".
- Plan, with what is stable and how transmit could come later:
  [SDK_PLAN.md](SDK_PLAN.md). Guide: [MAKE_AN_APP.md](MAKE_AN_APP.md). Tests and
  radio steps: [cloud/rc2-sdk.md](cloud/rc2-sdk.md).
- Missing: a radio run, real Windows and macOS, the PC test on macOS, Wi-Fi, GPS
  and the station's own call for SDK apps, signed apps.

### Settings pass for every mode

Status: Planned.

- Settings pass for every mode (added 2026-12-18, Bruce's request, before
  the beta): check that every digital mode and page has its settings on the
  radio, saved in the settings file and read by the code (a setting nothing
  reads counts as a bug): e.g. baud/shift/polarity (RTTY), pitch/WPM/keyer
  (CW), speed/AFC/squelch (PSK, Hell, Olivia), callsign/SSID/path/beacon
  rate/symbol (APRS, packet, BBS, digipeater), my call/grid, slot and offset
  (FT8/FT4/WSPR), colour code/talkgroup/room (DMR, YSF, P25, NXDN, M17,
  dPMR, D-STAR), groups (scanner), channels (ACARS, POCSAG, AIS), Winlink
  call/grid/gateway (password masked, never logged), the Start-up Morse
  OFF/ON and text, the transmit switch and power cap. Voice modes too
  (Bruce, 2026-12-18: "voice and digital"): SSB/AM/FM/WFM and the digital
  voice modes: filter widths, AGC, NB/NR, notch, mic gain, compressor,
  ALC, VOX, monitor, CTCSS/DCS tones, repeater offset/duplex, squelch,
  RX/TX EQ, DV call routing and the vocoder options. DMR on the radio itself
  (Bruce, 2026-12-18; probably missing today): my DMR ID, talkgroup,
  time slot, colour code, contact list (from IDS.BIN), RX group list,
  and the same for YSF/P25/NXDN/M17/dPMR IDs and rooms. First a table in
  docs/SETTINGS.md: mode, each setting, where it is in the menu, its
  default, whether it is saved and read, what is missing; then build the
  missing ones in one consistent layout (each mode's page has a SET key),
  with host tests that each setting is saved, reloaded and used, and the
  nightly UI test walking every settings page. Old settings files must
  still load (new bytes default safely; transmit stays OFF). Add it to the
  site's workbench as In progress.

Status (2026-12-20): the settings pass ran again on cloud/settings-digital2
and cloud/settings-voice2 (not merged). Their notes, as they came in (the
Fix items among them are also in CLAUDE.md's Fix items):

- From the settings pass (cloud/settings-digital2, 2026-12-20; details in
  that branch's firmware/docs/SETTINGS_DIGITAL.md "Remaining for the
  laptop"). Found by reading the code, not on a radio:
- Fix (hotspot): six hotspot settings are saved but have no menu and
  nothing reads them: hsx_rf_modes (byte 465, per-DV-mode on/off),
  hsx_relay (466), hsx_rf_tx (467), hsx_tx_mode (478), hsx_tot_min (479),
  hsx_hang_s (612). hs_core's hs_route_rf/hs_route_net have no caller in
  the firmware, so the hotspot's RF side is not wired. RF transmit work:
  bench-locked, through tx_guard; RF relay stays receive-only.
- Fix (decision for Bruce): two "my call" fields that nothing keeps in
  step: ft8_call (SET > My Station) is used by FT8, WSPR, APRS, BBS,
  ARDOP, Winlink, XARA, contest, hotspot, sweep ID and KEYER; my_call /
  dv_my (DV My Station, MENU > CS) by DV. One call for everything, or a
  copy-across prompt.
- Merge cloud/settings-digital2 (20 commits, 2,725,637 host checks, 0
  failed; simulator checked; NOT built for ARM, NOT on a radio): bytes
  800..883 (app/dig_cfg2) keep FT8 TX offset and mode, Olivia mode and
  centre, ARDOP bandwidth and target, Winlink route and gateway (never
  the password), APRS TIMER minutes, KEYER NR, NAVTEX centre, WL
  GATEWAYS filters; console `aprs set ssid|path|symbol|comment` (USB
  only, fixed lists). Bytes 728..799 left for cloud/settings-voice2:
  renumber both at the int16 merge. Then run the ARM build (RAM margin,
  stack depth) and check each page after a warm and a cold restart.
- Not built in the firmware yet (library only): the APRS digipeater (on/
  off, alias, WIDEn-N limit, dedupe), the WEFAX page, Start-up Morse
  (SET > Display > Start-up Morse OFF/ON + text; cloud/xmas-morse has
  the sidetone).
- Missing settings, most-used first: APRS beacon words on the radio (a
  SET key or SET > APRS; console only today), a fixed APRS position when
  there is no GPS fix, SmartBeaconing; FT8 manual even/odd slot and retry
  count; WSPR TX offset and interval; hotspot TX frequency/offset (TX =
  RX now), P25/NXDN networks, YSF room/DG-ID, static TG list, manual
  location, Wi-Fi network choice; Wi-Fi on-radio editor (console
  password, name, power save, TCI) and more than one network; POCSAG
  typed frequency; ACARS user channels; ARDOP FEC/leader/CW ID; XARA
  on-radio target; packet TXDELAY/persistence/slot/T3 (bench first);
  scanner resume/priority/busy-skip times; SAT minimum elevation and
  Doppler trim; voice memory names and repeat; KEYER text editing on the
  radio; sweep range and steps; D-STAR DR duplex/offset; Cabrillo header
  fields; DMM alarm limits; log level; CI-V transceive; USB audio level.
  Also from the audit: RTTY TX macros and a CQ text; PSK125 (only
  PSK31/63 on the page) and PSK TX macros; Hell FSK shift (fixed 245 Hz)
  and Slow Hell; Olivia squelch / sync threshold; SSTV RX mode lock,
  slant/clock trim, a call-sign overlay on TX pictures; BBS welcome text,
  mailbox size, forwarding, a BBS call apart from the FT8 call; Winlink
  CMS host choice and a separate Winlink call/SSID; Morse trainer KIND
  and FILE pick saved (not confirmed either way); CLOCK station age
  (fixed 1 h) and which sources show; SCOUT FT4/WSPR and dwell; FOX
  reading period (fixed 1 s); AUDIO page span/ref/time/notch kept (RAM);
  SET > Display's Meter Peak Hold and Opening Message (shown "not yet");
  Network Terminal talk timeout (fixed 3 min); Field Day UDP port (fixed
  52705); Emergency mode's dim level and screen saver (fixed); the DTMF
  home page (HOME.CSV: PIN, lockout, frequency, MQTT host/user/password)
  has no on-radio settings at all.

- From the settings pass, voice side (cloud/settings-voice2, 2026-12-20;
  details in that branch's firmware/docs/SETTINGS_VOICE.md "What
  remains"). Found by reading the code, not on a radio:
- Fix: MULTI > MONITOR (`monitor`) is saved but nothing reads it (no
  monitor audio path in our SHARC program). Build the path, or take the
  item out of MULTI.
- Fix: MULTI > TPF (`tpf`, RTTY) is saved but nothing reads it.
- Merge cloud/settings-voice2 (5 commits, 2,436,418 host checks, 0 failed;
  simulator checked; NOT built for ARM, NOT on a radio): SET > Voice
  Modes keeps WFM STEREO/MONO (byte 728) and SSB TX bandwidth WIDE/MID/
  NAR (729, default MID as always sent; TX audio passband only); SET > DV
  Modes > DMR's RX GRP key keeps an RX group list of 3 more talk groups
  (732..743, idle while Talk Group is ANY). It took 728..743 (fits the
  728..799 left for it); renumber at the int16 merge with
  cloud/settings-digital2's 800..883. Then the ARM build (RAM, stack).
- On the radio after that merge: WFM MONO with the phones in; TBW's 22
  word low byte 13/19/1C for WIDE/MID/NAR in USB (console words); RX GRP
  on a real DMR repeater (listed TGs play, others held back). Bench
  (Bruce, dummy load, 1 %, SDR): no splatter at TBW WIDE. Add the new
  keys to the nightly UI test.
- Missing voice settings that need SHARC work first: NB level/depth/
  width and NR level (stock's 24 and 46 words are known, docs/ic705/
  DSP.md, but our DSP program ignores them), manual notch, WFM
  de-emphasis 75/50 us.
- Missing voice settings, receive side: P25 RX talk-group filter and NXDN
  RX group filter (receivers already report the destination); D-STAR
  DSQL with a code (only CSQL today); picking a DMR TX contact or RX talk
  group from IDS.BIN on the page; tone squelch (CTCSS/DCS decode; the
  decoder could be a PC-testable crate first).
- Missing voice settings, transmit side (bench, tx_guard, never in a
  cloud pass): VOX (on, gain, anti-VOX, delay), CTCSS/DCS encode,
  repeater offset and duplex for FM, TX EQ hook (cloud/presets has the
  K9EID/Ragchew/Flat/user biquads), RX EQ (needs a DSP EQ).

### Morse trainer and games

Status: Planned.

- Morse trainer and games (added 2026-12-18, Bruce's request; after the
  release): the 705 as a full Morse trainer, close to everything the
  Morserino-32 does, so it can stay home. Build from its PUBLIC user manual
  and feature list only: never read or copy its firmware source (treat it as
  GPL whatever its licence says), never use its name, logo or wording in
  the UI, site or posts, never call ours a clone. Features: keyer (iambic
  A/B, ultimatic, straight key; speed, weight, Farnsworth, pitch); CW
  generator (random letters/numbers/signs, abbreviations, common words,
  callsigns, mixed, and text files from the card); Koch lessons; echo
  trainer (it sends, you key it back, speeds up as you get it right); head
  copy; the CW decoder on received audio (crates/cw); QSO practice against a
  simple bot; a falling-letters game (key each letter before it lands, it
  speeds up as you improve); scores and progress saved to the card.
  A Morse SETTINGS page (Bruce): keyer type, speed, weight, Farnsworth,
  pitch, tone volume, Koch lesson, word/group length, character set,
  echo-trainer repeats and speed-up, game speed; saved in the settings file
  and read by the code (part of the settings pass). Training files (Bruce):
  the user's own text files (words, callsigns, QSO texts, lesson lists) in
  \SHACKBOX\MORSE on the card, uploaded over USB `put` or the Wi-Fi page
  as well as by card reader, picked from a list on the radio; bad or huge
  files are refused with a message, never a crash.
  Morse audiobook (Bruce): play a whole book in Morse, chapter by
  chapter, resuming where you stopped, with pause, skip back and the
  trainer's speed settings. The radio plays plain text (.TXT); a PDF or
  EPUB is turned into text on the PC side (the Wi-Fi page in the browser,
  or a small tool), not parsed on the radio. Users bring their own books;
  ship only public-domain samples (e.g. Project Gutenberg texts with its
  notice removed as its licence allows), never copyrighted books.
  Practising with another ShackBox over Wi-Fi is a later maybe. Sound is
  speaker sidetone only (crates/cw sidetone); practice NEVER keys the radio
  (test that tx_guard sees no request). Paddle or straight key on the KEY
  jack once that driver exists, touchscreen keys until then.

### Setup wizard

Status: In progress (issue #85; branch `setup-wizard`, 2026-12-24;
host-tested and built, not yet run on a radio).

- Bruce (2026-12-21, by voice): on a fresh install, a short wizard that
  gets a new user going on day one: callsign, grid (from GPS), their
  country's band plan, Wi-Fi. It pre-fills from what the radio already
  holds and asks only for what is missing. Transmit still starts OFF; the
  wizard never turns it on.
- Built (app/setup_wiz.c the rules, app/setup_ui.c the page, SET > Setup
  Wizard): opens once at the first power-up with a settings file that has
  not seen it (settings byte 939, `setup_done`; every older file shows it
  once), after the radio is up and its region is decided. Screens:
  WELCOME; STATION (only if the call or grid is missing: "Use GPS grid"
  from a fix, "Use <call>" from DV My Station's MY CALL, EDIT hands over to
  SET > My Station and comes back); PLAN (always: the radio's region, the
  plan in force and why, NARROWER only); WIFI (only with no network chosen:
  WLAN SET hands over to SET > WLAN Set, where the password is typed
  masked, or WIFI.TXT on the card); DONE (a summary; Transmit is OFF).
  FINISH, SKIP or EXIT mark it seen; SET > Setup Wizard runs it again.
- Safety: the wizard never keys, never turns Transmit on, never changes
  Max TX Power or RF POWER, and never widens the band plan. NARROWER is SET >
  Function > TX Band Plan's own step (menu_nav_region,
  `tx_guard_set_region(r, 0)`); a wider plan stays the USB console's
  (`tx region`, Transmit OFF). tools/test_tx_paths.py checks the files.
- Pre-fill today: what ShackBox already reads (My Station's call and grid,
  DV My Station's MY CALL, the GPS, the region and destination code, the
  Wi-Fi module's state). Not yet: the stock radio's own MY CALL from its
  EEPROM (where stock keeps it is not documented in this repo).
- Beta.4 (branch cloud/b4-wizard, 2026-12-25; PC-tested, not on a radio):
  three more screens so the wizard covers Bruce's whole list (language,
  callsign, grid/GPS, clock, region, Wi-Fi, card check). LANG (only when a
  card translation is there to choose: English or `\IC-705\LANG.TXT`, the
  SET > Display > Language byte, used from the next start); CLOCK (only
  while the UTC offset is Manual: the GPS's time and the offset, Auto (GPS)
  in one key, or TIME SET hands over to SET > Time Set); CARD (always: the
  SD card is in and settings save, with its size; read-only, nothing made
  or scanned). No new settings bytes; no transmit. docs/cloud/b4-wizard.md.
- To do: Bruce's radio check (fresh card, then an older SETTINGS.BIN;
  each screen; the hand-overs; that the band plan only narrows).

### Christmas start-up

Status: In progress.

- Christmas start-up (Bruce, 2026-12-18, wanted now, not only on the 25th):
  (1) DONE in the repo: a Christmas SPLASH.BMP (snow, lights, tree, "Merry
  Christmas and 73 from ShackBox"; 480x272 16-bit made with png2bmp.py) is
  now site/card/IC-705/SPLASH.BMP; the standard picture moved to
  site/card/extras/SPLASH_STANDARD.BMP. Copy it to Bruce's card
  (\SHACKBOX\SPLASH\SPLASH.BMP) at the next card load. Put the standard
  one back after the holidays (or later: a date-based seasonal splash).
  (2) TO BUILD: at power-up, play "MERRY CHRISTMAS 73" in Morse as a
  sidetone through the speaker only (the cw crate's keyer timing, ~20 WPM,
  the CW pitch, the AF level). Receive-side audio only: it must never key
  the radio or go near the transmit path (test that tx_guard sees no
  request). A setting SET > Display > Start-up Morse: OFF/ON plus the text
  (default the greeting), skipped if the speaker is muted. Host test of the
  timing; check on the radio that it does not delay start-up.

### Card folders made at every start

Status: Done (fs/sd_paths.c sdp_start, since beta.2).

- Idea (Bruce, 2026-12-19): at every start, make every folder ShackBox
  uses on the card if it is missing (\IC-705\APPS, \IC-705\SAT,
  \SHACKBOX and all its subfolders: MORSE, LOGS, POTA, maps, ...), so an
  install is just copying files and the user never makes folders by hand.
  One table of folders (sd_paths) used by the start code, the SD maker,
  shackbox-setup and ic705_update --card; never touches or renames
  existing files; a card that is full, missing or write-protected is
  logged, not fatal; enough directory entries per folder (fat_mkdir_n).
  Test: start on an empty card image makes them all; a second start
  changes nothing.

### Modular SD card layout

Status: In progress.

- Modular SD card layout (added 2026-12-16, Bruce's request, wanted before
  the public release): everything a user can see, swap or keep lives in one
  organised folder tree on the card, so packs are just dropped in. Proposed:
  `\ShackBox\config\` (settings), `lang\` (one text file per language:
  en, ja, fr...; all UI strings come from it, none hard-coded), `fonts\`
  (fonts load from the card, not flash; Japanese needs a large CJK font),
  `icons\<pack>\` (default pack plus user packs, picked in a setting; a
  Wires-X-like look is fine but draw our own icons, never Yaesu's or
  Icom's), `splash\`, `logs\` (all ADIF logs in one place), `maps\`
  (world map and baked street maps), `bbs\`, `sstv\`, `recordings\`.
  Each pack folder carries a small manifest (name, version, author,
  licence); a bad or missing pack falls back to the built-in default
  without crashing. The Wi-Fi page lets the user browse, download, edit
  and upload these files (logs especially) without pulling the card.
  Status (2026-12-17): phase 1 built on firmware branch sd-layout (14
  commits, 143883 checks, 0 failed; RAM 1312 B more used). \SHACKBOX\ with
  MAPS, SPLASH, SSTV, RECORD, PICTURE, NAVTEX, BBS made at start (8.3 names:
  the FAT code has no long names); reads new folder first then \IC-705,
  new files to the new folder; nothing on the card moved. Stayed in
  \IC-705: boot files, settings, EEPROM backups, WIFI.TXT, LOG.TXT (BOOT.BIN
  writes it too), the CSVs and CALLLOG.BIN (rewritten in place: phase 2
  moves them to CONFIG with a migration), DMM logs. PACK.TXT manifest
  parser only (fuzzed). One path module, src/fs/sd_paths.c, with a test
  that no other code spells a card path. docs/SD_LAYOUT.md. NOT on a radio.
  Status (2026-12-26, cloud/rc1-12-themes-packs, RC1 job 12; PC-tested,
  NOT on a radio): the pack parser is now wired through one gate,
  fs/pack_card.c (a missing, bad, oversize or wrong-kind PACK.TXT, no heap
  and a card error all keep the built-in default: a damaged pack never
  stops the start). \SHACKBOX\FONTS and \SHACKBOX\ICONS are made at start.
  app/card_packs.c loads a UI font pack (FONTS\PACK.TXT KIND=fonts +
  UI.FNT, made the built-in fonts' fallback through lfont; off with
  pad_j12[1] or behind a translation's own font) and finds+lists the valid
  icon packs under ICONS (logged; pad_j12[0] and the actual icon drawing
  are the renderer's next step). Tests: test_pack_card (50), test_card_packs
  (39, with the real lfont machinery). The browser pack tools on the site
  are job 10's.

### Japanese menus

Status: In progress.

- Japanese menus (added 2026-12-16): Japan is likely a big share of users;
  plan the language file and card fonts above early. Check how Open705
  handles US/EU/Japanese band limits: if they come from the radio's own
  region settings, one build serves all; otherwise document per-region
  builds.

### Themes: Wires-X-style look and theme editor

Status: In progress.

- Wires-X-style look as a selectable theme (added 2026-12-16, Bruce's
  request): an optional UI theme with the clean Wires-X feel (layout,
  colours, tile style) for the digital/room screens, chosen in settings
  alongside the default look, and built as an icon/theme pack under the
  modular SD layout. Our own drawings only: no Yaesu artwork, icons,
  names or logos.

- UI/theme editor (added 2026-12-16, Bruce's request): a PC or browser
  tool, built on the 705 screen simulator, where users edit the main UI
  and other screens without coding: move and resize widgets, pick colours,
  fonts and icon packs, set which panels show, preview live at the real
  screen size, then save a theme file (with the pack manifest) to
  `\ShackBox\themes\` on the card or upload it over the Wi-Fi page. The
  firmware validates a theme on load (sizes on screen, required controls
  present, such as a way back to the main screen) and falls back to the
  default if it is bad. Ship the default and Wires-X-style looks as themes
  made with the same tool.

## Network, Wi-Fi and update

### Web page audio and PTT

Status: In progress.

- Web page audio and PTT (added 2026-12-16): the remote receive audio
  already exists; a transmit/PTT button on the page later must sit behind
  a password, drop transmit when the connection or heartbeat is lost, and
  go through the same SWR trip and transmit watchdog as everything else.

### Online update over Wi-Fi

Status: Done. Released with v1.0.0-rc.1.

- Online update over Wi-Fi (Bruce, 2026-12-19): when the radio is on
  Wi-Fi it checks shackbox.app for a newer release (the site's card/VERSION
  and a file list with sizes and SHA-256), shows what is new, and on the
  operator's touch downloads the card files itself (APP.BIN, BOOT.BIN,
  DSPPROG.BIN, WORLD.MAP, IC-705/APPS, FPGATEST.BIN when shipped) through
  the existing streamed, checked card write; then restarts. Never Icom's
  files, never the radio's flash/EEPROM. Must have: HTTPS (the Wi-Fi
  chip's TLS or our own client, as Winlink/POTA/HamClock also need), a
  signed manifest (release key offline, public key in the firmware) so a
  fake server or DNS cannot push code, every file checked before it
  replaces the old one, the previous version kept on the card to go back
  to, (Bruce, 2026-12-19) every update package carries a SHA-256 checksum
  for each file in its signed manifest; each download goes to a temporary
  file and is checked against it, and a file that fails (bad checksum,
  wrong size, cut off) is DELETED at once and nothing is installed (the
  old version keeps running; offer a retry), refused on low battery or while transmitting, and a check only when
  asked or once a day (no background traffic otherwise; SET switch).
  Beta channel vs release channel later.

### PSKReporter spotting

Status: In progress. FT8/FT4/JT65/WSPR are wired and PC-tested; RC1
(rc1-05-pskrep-lists) added item (6)'s glue for JT9 and the free-text
modes (PSK/RTTY/Olivia/CW): pskrep_jt9() (a WSJT-X message, its grid) and
pskrep_text() (a certain call only -- after "DE", or a "CQ <call>"
opening; no grid from free text), host-tested in test_pskrep (504 checks
with the library). Not wired into pskrep_run.c yet: JT9 is a card app and
the free-text pages feed a screen, so connecting them is the app-kit /
laptop step (docs/cloud/rc1-05-pskrep-lists.md).

- PSKReporter spotting (Bruce, 2026-12-20; cloud/pskreporter,
  docs/cloud/pskreporter.md on that branch): report what ShackBox's own
  decoders hear to PSKReporter, as a receiving station, over Wi-Fi. Built
  and PC-tested on the branch (NOT on a radio, nothing ever sent to the
  server): crates/pskreport (IPFIX datagrams byte for byte as
  pskreporter.info/pskdev.html shows; OFF by default; own call, typed 4/6
  grid, antenna text, "ShackBox <version>" only; at most one datagram
  every 5 min, random delays, never on the clock; a call once per 5 min,
  same band once an hour; 128-spot queue; nothing while the time is
  unknown), sbx_psk_rep_* (shackbox_pskreport.h), 10.9 KB .bss. Still to
  do: (1) Bruce decides whether to send at all (the page asks for no
  registration and has no sender terms); first try the test listener
  pskreporter.info:14739 with the test flag and read its packet analysis
  page; (2) SNR: the page's standard formats carry SNR only with IMD,
  which we don't measure; it asks developers to contact its author for
  other formats. Bruce asks Philip Gladstone before snr_template is
  turned on (OFF by default; no made-up IMD); (3) merge cloud/pskreporter
  (1610 tests, 0 failed; clippy, ARM, C tests pass); (4) firmware: one
  UDP socket on the Wi-Fi chip kept for the session (same source port),
  DNS for report.pskreporter.info, send each non-zero sbx_psk_rep_poll
  as one datagram, poll about once a second only while Wi-Fi is joined,
  sbx_psk_rep_force_templates after a new socket or network, unix time
  from GPS/RTC (0 when unknown); (5) SET page (settings pass): OFF/ON
  (OFF after a reset), call (default My Station), locator typed 4/6 or
  "from GPS" (sbx_psk_rep_grid_from_e6, only if picked), antenna text,
  test mode, a status line (counters, next report in N s); (6) hooks:
  each decoder's results into sbx_psk_rep_add with dial + audio offset
  and the SLOT START time: FT8/FT4, WSPR, JT65/JT9, PSK, CW skimmer,
  Olivia, RTTY, Scout (FT8 on every band it hops); never from instant
  replay, voice memories or other recorded audio, not while
  transmitting; (7) on the radio: a real FT8 session reported to the test
  port, then (with Bruce's OK) the real server; check the station shows
  on the map with the right grid, mode and band.

## PC tools & site

### Beta release posts

Status: Planned.

- Beta release posts (added 2026-12-18, Bruce's request): draft the open
  beta announcement for X/Twitter, Facebook and LinkedIn (one version each,
  sized for each site), saved in docs/launch/ for Bruce to post himself.
  Taglines Bruce liked: "Take the training wheels off your 705" and "Built
  for the end of the world, tested on a back road in Rhode Island." Say
  plainly: free open beta, based on VA3BPF's Open705 (credit him), transmit
  starts OFF with a 1% power cap, back up first (EEPROM guide), hold POWER
  for stock, link shackbox.app and the beta bug report form. Only features
  that ran on a radio are named as working; the rest as "coming". Check
  every link loads before marking the drafts ready. Never post: Bruce posts.
  Also say the story (Bruce): built and tested with Claude, with the goal
  of transmit working and in a release by Christmas, as a Christmas present
  to 705 owners. Only claim transmit is in the release if the bench tests
  (dummy load, 1%) passed and Bruce says so; otherwise "transmit coming".
  Two pictures with each post (Bruce): the 3D scope main screen
  (docs/images/main-screen-3d-scope.png; a fresh photo or screenshot from
  the radio is better if one is taken) and the ShackBox Christmas splash
  (site/card/extras/SPLASH_CHRISTMAS.png). Put copies sized for each site
  in docs/launch/ with the drafts.

### Screen simulator on the PC

Status: In progress.

- Screen simulator on the PC (480x272, same pixels) for quick UI work with
  screenshots; WaveX-style tiles as a reference look.

### README

Status: Planned.

- README (added 2026-12-16, Bruce): a very good, detailed README page with
  every feature, its real status and screenshots, for the ShackBox repo.

### Release prep

Status: Planned.

- Release prep (added 2026-12-16): a backup-and-restore guide and a bug
  report template ready on day one; one ready-made card image (no Icom code,
  stock firmware stays on the radio).

### Programming software: CHIRP, RT Systems, CS-705

Status: In progress.

- Programming software: CHIRP, RT Systems, CS-705 (added 2026-12-17,
  Bruce's request). Let users program ShackBox's memories and scan lists
  from the usual PC tools. Two ways, card first:
  (1) Card files: import and export CHIRP's CSV and stock's memory CSV
  (the format CS-705 and the stock radio write to the SD card) on the
  MEMORY page, so a list made in CHIRP or CS-705 is just copied to the
  card; also the scanner's channel lists. Formats from their public
  descriptions and from files the user makes, never from GPL code (CHIRP
  is GPL: never read its source; its CSV columns are documented and
  visible in any exported file).
  (2) Live over USB, later: a CI-V serial port next to the console
  (Icom's published CI-V command reference: protocol facts only), with
  memory read/write, frequency and mode, so CHIRP's IC-705 driver, RT
  Systems, and also wfview, logging programs and WSJT-X rig control can
  talk to the radio. Part of the stock parity item (CI-V); needs the USB
  port to show a second serial port, so check how the console and a
  CI-V port share the USB link. Test against CHIRP and wfview as programs
  (black box), never their code.
  Writes from the PC never change the transmit switch, power cap or band
  limits.
  Status (2026-12-17): card phase built on firmware branch chirp-csv
  (MEMORY > CHIRP: IMPORT with a confirm listing replaced channels and
  skipped rows, EXPORT with replace confirm; \IC-705\CHIRP.CSV). A memory
  channel holds only frequency, mode and name, so offsets, tones and D-STAR
  calls are dropped and reported. NOT tried with a real CHIRP file or on a
  radio; the stock IC-705 memory CSV still needs a file from the radio.
  Research (2026-12-17): CHIRP does NOT support the IC-705 (its request
  #8431 for a CI-V driver is blocked; a duplicate was rejected 2025-11),
  so this fills a real gap. CHIRP CSV header: Location,Name,Frequency,
  Duplex,Offset,Tone,rToneFreq,cToneFreq,DtcsCode,DtcsPolarity,RxDtcsCode,
  CrossMode,Mode,TStep,Skip,Power,Comment,URCALL,RPT1CALL,RPT2CALL,DVCODE
  (Location first, others by name). The IC-705's own memory CSV columns
  are not published: export one from the bench radio as the fixture.

### Web installer on GitHub Pages

Status: In progress.

- Web installer on GitHub Pages (added 2026-12-16, Bruce): a page in the
  ShackBox repo where a user picks their own 705E140.dat and the page,
  running entirely in their browser (nothing uploaded, no server), makes
  FPGA.BIN and 705SDB40.dat, checks them like shackbox-setup, and saves the
  card files (zip, or straight to the SD card in Chrome/Edge). Must give
  byte-identical output to shackbox-setup. No Icom file is ever hosted or
  sent anywhere. Switching Pages on is a public step: Bruce's OK first.
  Built (branch web-installer, not pushed): site/ (index.html, js/); tests
  in tools/site_test/ (made-up packages: 151 checks; local, real
  705E140.dat: every file of \IC-705\ byte-identical to shackbox_setup.py's,
  and in headless Chromium: offline after load, the zip, the folder writer).
  tools/site_card.py fills site/card/ from a release zip (no binaries
  committed yet). .github/workflows/pages.yml publishes site/ through
  Actions once Pages' source is "GitHub Actions" and the repository variable
  SHACKBOX_PAGES is on. Not tried: a card made by it on a radio, or a real
  SD card (tested on the browser's private file system). 705J140.dat
  (branch j-hook, 2026-12-16): J has no aux part, so make_dat.py's re-check
  read "omitted_zero_placeholder" and refused it. Now make_dat.py,
  shackbox_setup.py and site/install/js/ic705.js accept that value, for the aux
  check only, only for 705J140.dat 1.40 by SHA-256 (AUX_OMITTED_PACKAGES;
  stock bootstrap still required; E and unknown packages must read True
  everywhere). J now builds: setup --japanese-untested and the page (tick
  box) make byte-identical cards from it (test_site_real.mjs), J
  705SDB40.dat sha256 f8a32baf...9720, differs from 705J140.dat only at the
  hook's places; E output unchanged (f656f60a...fe16). J still untested on
  a radio. make_dat.py also removes its output when the re-check refuses.

### Memory editor over USB in the browser

Status: Built for rc.3: the memories (radio check pending) and, 2026-12-30, the code plug (`web/memories.html`, `web/codeplug.html`). Found 2026-12-27 in F4JGF's fork of Open705; the comparison and the exact
steps are in [cloud/rc2-sister-projects.md](cloud/rc2-sister-projects.md), section 6.

Our page makes files that the user carries to the card. With Chrome's Web
Serial the same page can fetch `MEMORY.CSV` and the code plug with `get`
and send them back with `put`, both already on the console.

### Web installer saves the old card first

Status: Built for rc.3 (`backupCard` in `site/install/js/card.js`): the page offers to copy the whole card first, in the browser. Found 2026-12-27 in F4JGF's fork of Open705; the comparison and the exact
steps are in [cloud/rc2-sister-projects.md](cloud/rc2-sister-projects.md), section 6.

Our guide asks for a backup; the page does not make one. Wanted: offer
it before the first write, in the browser, nothing uploaded.

### Japanese firmware 1.41

Status: Planned. Found 2026-12-27 in Open705 (its #82 and #83); the comparison and the exact
steps are in [cloud/rc2-sister-projects.md](cloud/rc2-sister-projects.md), section 4.

J 1.40 and E 1.41 are accepted; J 1.41 is not in our list of known files.
A user in Open705's #82 reports that it works. Someone with their own
copy has to read its size and SHA-256.

## Hardware add-ons and other radios

### Bluetooth keyboard

Status: In progress (2026-12-20): delivered as the phone/web keyboard,
on master (1782270a7): pair the keyboard to a phone or laptop, open
http://<radio>/kbd, and typing goes to the radio's open field (Enter only
into fields that do not transmit; passwords shown as stars; nothing
logged). Bruce chose this as the supported way: the radio's module (IC1131,
Hosiden HRM1016, CSR8670) has no keyboard profile, so a Bluetooth
keyboard cannot connect to it directly; an ESP32 bridge is an optional
later idea. Not yet tried from a phone.

- Bluetooth keyboard (added 2026-12-18, Bruce's request): type on the radio
  from a Bluetooth keyboard (FT8/PSK/RTTY/CW text, BBS and packet terminal,
  logging, the on-screen keyboard's fields). The Bluetooth module (Hosiden
  HRM1016) runs its own firmware and ShackBox only speaks Icom's frame
  protocol to it (no raw HCI), so first find out whether the module can be
  a HID host at all: what stock's pairing search shows for a keyboard, what
  frames it sends (bt log on), any profile list in its frames. Fallbacks if
  it cannot: the Wi-Fi web page as the keyboard (already planned), or a
  phone as a keyboard over the module's data-device serial link. Receive
  side only; typing never keys the radio by itself (sending still goes
  through the transmit switch, cap and watchdog). Bruce has a keyboard to
  test with.
  Result 2026-12-19 (Bruce, keyboard in pairing mode next to the radio):
  ShackBox's BT page has no search ("pair them in stock firmware"); stock
  1.40's Bluetooth search did NOT list the keyboard (twice), only a headset
  (likely remembered, not on). Stock seems to list headset/data-device kinds
  only. Module-level HID host: unknown, no documented frame. Next: the
  Wi-Fi web keyboard (works with any phone/laptop), then a phone over the
  data-device link. A ShackBox BT search (log the module's frames) would
  show whether the module hears the keyboard at all.
  Result 2026-12-19 late (bt-scan branch, local, 8 commits on e0d7b88: SET >
  Bluetooth Set SEARCH/PAIR, console bt scan/found/pair/accept, addresses
  masked in the log; on the radio over USB): the module FOUND the keyboard
  in the data-device search (02 01): "BT3.0 KB", class 00 25 40 (keyboard),
  Bluetooth Classic. `bt pair 1` paired it with no passkey (05 0); it is the
  4th entry of the module's paired list and, after bt off/on, the module's
  data-device partner (0E 01 answers its address). No connection and no
  frame came while typing (connected 0): the module only connects the
  headset itself and waits for a data device to connect to it; a keyboard
  waits for the host's HID connection. Next: `bt connect N` (stock's 07 p
  addr) for one try; then the Wi-Fi web keyboard. Small bugs seen: `bt
  found` prints the name as "1"; the module retries an absent headset's
  link every 6 s (07 00 .. / 07 01 20).
  `bt connect` try (2026-12-20, bt-scan 271c9ac, keyboard on and typed on
  throughout): 07 P addr A to the keyboard with P/A = 1/1, 2/1, 0/1, 1/3,
  2/3 all answered f1 07 01 20 (not connected, the same as an absent
  headset); P 4 answered f1 07 01 01 at once. No 82 data frame and no frame
  new to us. Verdict: this module will not connect to a Bluetooth keyboard
  (no HID host). Keyboard input goes the Wi-Fi web keyboard way (branch
  web-kbd); the scanner/pairing stays useful for headsets and data devices.

### Bluetooth multimeter

Status: In progress.

- Bluetooth multimeter (e.g. OWON): to research; the radio's Bluetooth
  module has its own firmware and no raw HCI, so BLE may not be reachable.

### Portability to other radios

Status: Planned.

- Portability to other radios (added 2026-12-16, Bruce's request): Bruce,
  Nick and John want ShackBox on mobile rigs next: the IC-7100 (which they
  own; two processors, with an STM32 in the control head and a Windows EXE
  updater) and later its successor, the IC-7110 (announced; HF to 430 MHz,
  4.3-inch touchscreen; no release date yet). Keep the radio-independent
  parts (mode crates, decoders, logbook, maps, menus, themes, language
  packs, the SD card layout, the web page, the transmit switch, power cap,
  SWR trip and watchdog logic) apart from a thin per-radio layer (drivers,
  screen size, keys and dials, audio and transmit paths, band tables,
  boot/update method). New code should go through that layer rather than
  call Open705 or IC-705 specifics directly, so a new radio needs new
  drivers and a screen layout, not a rewrite. Themes must allow other
  screen sizes. Document the per-radio interface in docs/PORTING.md when it
  takes shape.
  Also asked for (Bruce and Nick, 2026-12-26): the IC-7300MK2 (HF, 50 and,
  in some versions, 70 MHz). Nick says it is close to the IC-705; not
  checked: which processor, DSP and FPGA it has, and its update file's
  format, come first. After the release, behind the IC-9700 and the IC-7110.

### MeshCore messages through a Heltec board

Status: PC-tested, radio check pending (2026-12-29, the MESHCORE page, [MESHCORE.md](MESHCORE.md)). Found 2026-12-27 in F4JGF's fork of Open705; the comparison and the exact
steps are in [cloud/rc2-sister-projects.md](cloud/rc2-sister-projects.md), section 5.

A Heltec V3 board runs MeshCore's own companion firmware with Wi-Fi, and
the radio shows messages, channels and nearby nodes over TCP. The IC-705
itself never sends LoRa. Wanted: a small library for the published
companion protocol, then a card app.

## Radio and bench test log

Results from the radio and the bench, as recorded at the time.

### int16.2 full UI test on the radio (2026-12-19)

- int16.2 on the radio (2026-12-19 ~13:00, APP eac4e0cd, loaded over USB
  incl. APPS\XARA.BIN): full UI test 214 passed, 0 failed, 1 skipped (FT8
  quiet band), no crashes. NAVTEX, AIS, POCSAG open and close; APRS return
  works. Those three Fix items and APRS return: retested on the radio, Added
  once int16.2 is pushed to master.

### FT8 30 m, stock and VA3BPF FPGA (2026-12-19)

- FT8 30 m, int16.3, antenna, 5 min each (2026-12-19 ~22:10-22:25 UTC):
  stock FPGA 20/20 slots, 83 decodes, none lost (one round 1.8 s, all rounds
  ~10.5 s); VA3BPF FPGATEST.BIN (put over USB, 6.3 s) 16 slots decoded, 60
  decodes, 1 slot lost (7 decodes took 20.3 s), times ~7 % longer (1.9 /
  11.1 s), one SNR shown as -56 (level scaling?), main S-meter reads 0 with
  his FPGA (antenna on; same as the bench yesterday). Receive works on both.

### NOAA 162.550 FM audio, both FPGAs (2026-12-19)

- NOAA 162.550 FM, int16.3, antenna, 30 s of USB audio each (2026-12-19):
  stock FPGA voice-to-hiss 72.5 dB, VA3BPF FPGA 70.4 dB (Bruce: stock
  sounds better); audio shape and cut-off (~3.5 kHz) the same on both.

### DV transmit on the air at 1 % (2026-12-19)

- DV transmit on the air (Bruce's choice and risk, 2026-12-19, int16.3,
  1 %, 145.650 FM simplex, real antenna, SWR fine): MY CALL W1BAW and his
  DMR ID set in DV My Station (radio only). Each mode refused at first with
  "no MY CALL / DMR ID / P25 ID / NXDN ID" (correct). Then 3 s each:
  stock FPGA D-STAR, YSF, M17, DMR FORL 34-37, REFL 1-2; VA3BPF FPGA (TX on
  Test FPGA allowed until restart) first FM carrier ever FORL 28-31, then
  D-STAR/YSF/M17 FORL 28-36, DMR 27-33 REFL 4. The 1 % cap holds on both.
  P25/NXDN not keyed (no IDs). Decoding and spurs NOT checked: the HackRF
  (60 ft away on its own antenna, USB cable near the 705) stops streaming
  the instant the 705 keys, at any gain, until a usbipd detach/attach; the
  one capture it got (D-STAR, high gain) was overloaded (+70 dB, a 153.04
  MHz product not judged). Host decoder /root/dvdec (our own receivers)
  decodes all four modes on synthetic signals; not yet on a recording.

### S-meter readings, both FPGAs (2026-12-19)

- S-meter readings, both FPGAs (2026-12-19 ~02:00 local, antenna, int16.3 +
  meter diag e713e8d, `smeter 10` averages of the 0..0x3FF field):
  point        VA3BPF   stock
  10.136 USB   000      000     (both 0: quiet band at night; the earlier
  7.074 USB    012      021      "0 only on his FPGA" is NOT reproduced)
  14.074 USB   079      074
  10.000 AM    04e      039     (WWV)
  144.39 CW    074      072
  144.39 USB   090      092
  144.39 FM    0f7 S9+8 0e8 S9+5  (empty channel)
  162.55 FM    0dc S9+3 0d7 S9+2  (NOAA, a strong station)
  The two FPGAs read alike (his a little higher). FM is far off on both:
  the empty channel reads ~50 dB above CW at the same spot (15 kHz vs 500
  Hz explains ~15 dB) and HIGHER than NOAA's strong carrier: the FM meter
  behaves like a noise/quieting meter (more noise with no signal), not a
  carrier-power meter. Look at where nfm.c takes the meter's power
  (after the discriminator?) before any offset fix.

### VA3BPF FPGA transmit, bench test 1 (2026-12-20)

- VA3BPF FPGA transmit, bench test 1 (2026-12-20 ~03:00 local, dummy load,
  1 %, int16.3 + bt-scan APP, 2 s carrier, 3 key-ups a band, FM except 30 m
  CW key up): first both refusals hold (Transmit OFF; Transmit ON with TX on
  Test FPGA refused). Then FORL his / stock: 160 m 62-66 / 66-69, 80 m 62-65
  / 66-69, 40 m 60-63 / 64-67, 30 m CW 3-6 / 3-6, 20 m 58-61 / 63-66, 17 m
  56-59 / 62-65, 15 m 53-56 / 60-63, 12 m 46-50 / 55-58, 10 m (29.6) 59-62 /
  64-67, 6 m (52.525) 55-58 / 59-63, 2 m 29-31 / 33-36, 70 cm (441) 49-52 /
  56-59; REFL alike (1-2, 70 cm 6-8). All 72 key-ups steady, 2.0 s, inside
  the cap; his a few units lower on every band, never higher. 10 m and 6 m
  work on his FPGA here (his PLAN.md lists them as weak). PASS. Still to do
  for "allowed by default": test 2 (3 cold starts + 20 key-ups, no RF
  unkeyed, TOT), frequency, spectrum (HackRF without its USB drop-out),
  modulation/deviation and DV decoding.

### UI self-test 2026-12-20

- UI self-test 2026-12-20 (int16.3 + bt-scan APP, VA3BPF FPGA): 213 passed,
  1 failed, 1 skipped; 102 new checks since 12-18 (MEMORY, BT ...).

### FPGA review 2026-12-20: FORL and the FM S-meter

- FPGA review 2026-12-20: FORL reads a few units lower on Open705's FPGA
  because the real drive is 2.6 dB lower (TX IF scaled to 0.742 of the DAC),
  not the meter; the FM S-meter's noise reading is ahead of the SHARC
  (nfm.c measures before the discriminator), not the FPGA.

### HackRF APRS cross-check (2026-12-19)

- HackRF APRS cross-check 2026-12-19 (own antenna, receive only, amp off,
  our aprs crate as decoder, scratch tool): 144.390 0 bursts / 0 frames in
  5 min and at the noise floor (-14.8 dB vs empty 163.10 -15.3 dB, NOAA
  162.55 -6.6 dB): the channel was quiet, not the radio.

### APRS listen (2026-12-19)

- APRS listen 2026-12-19 16:27-16:47 (int16.3, antenna, 144.390 FM, TUNE
  from the APRS page): 0 stations, 0 frames, Bruce heard no packets either
  (quiet spot or decoder?). Not yet proven either way: a beacon from another
  radio or a recorded packet fed in would settle it.

### Fresh SD card test (2026-12-19)

- Fresh SD card test PASSED 2026-12-19 ~16:20 (int16.3): card formatted
  FAT32, made by the SD maker page (local copy of site/ serving int16.3 on
  127.0.0.1, not published), zip from the page checked (8 files) and written
  to the card, read back OK. COLD start (battery off 10 s) on it: rails off
  -> switched on by main, flash ID 9d 60 15 at the first read, FPGA ok
  1869 ms, SHARC running; the sub-CPU reset DID land after the V/UHF LO init
  (LO init 8847 ms, sub-CPU start 9220 ms) and the re-init fired. Bands
  (antenna): 14.074 field 0x95-0x9d, NOAA 162.55 0xe7-0xe9 (S9+5), 146.52
  0xde-0xe0, 446 0x6e-0x71. EEPR705/706 saved on first start. So both
  cold-start Fix items (DSP and V/UHF) are retested once on the radio;
  mark Added when int16.3 is on master.

### int16.3 on the radio (2026-12-19)

- int16.3 on the radio 2026-12-19 15:58 (USB, APP 213acc53, BOOT 9d6e3efe;
  cold-dsp e0d7b88 = int162 + rails-first start, flash_wait_id, V/UHF LO
  re-init after a sub-CPU reset, `coldstart`, + keyer-wpm): KEYER M1 SEND
  KEYED on 28.050 CW, dummy load, 1 %: TX 13427 ms, FORL max 82, REFL max 1.
  Keyer speed fix confirmed on the radio. Cold start + V/UHF not yet retested.

### 800 MHz result (2026-12-19)

- 800 MHz result (2026-12-19, antenna, receive only, V/UHF working after the
  warm restart): lock line confirmed (146/446 LOCK, 300 UNLOCK); 860 MHz by
  HARMONIC locks (sub-CPU 410.65 MHz); DIRECT cannot lock (as expected). A
  harmonic sweep 851-869 MHz at 25 kHz (360 points tuned, 360 in gaps)
  heard nothing (field 0, one point 1). Not conclusive: no known local tower
  and no attenuator for a HackRF test yet.

### Build history: beta.2 int6 to int14 (2026-12-17 and 18)

Next beta.2 (2026-12-17, firmware branch beta2-next in WSL
/root/open705-int6, 64540f4): fat-wb, sd-layout, lang-table, pota, scout,
log-all, replay, fox and chirp-csv merged, plus a POTA crash fix (an empty
spot list passed a number to a %s; tools/test_tr_choice.py now checks every
choice of two table strings used as one format). 206594 checks, 0 failed;
RAM 174488 B free. Card: C:\open705\card-beta2-int6 (APP d22bb209). Pushed to
master under firmware/ (d0af811). Not loaded yet (Bruce away from the
radio 2026-12-17 midday). Then scanner, acars-page and fat-fix2 merged
(2fd50bc; 208651 checks, 0 failed; RAM 124136 B free; master 998864d):
card C:\open705\card-beta2-int7 (APP 988e7773, BOOT bb18bd63). Then
fat-fix3 (four more FAT fixes, ACARS paging blank line) and scanner-save
(groups and lockouts in settings bytes 352..381) merged (530a530; 209349
checks, 0 failed; RAM 122280 B free): card C:\open705\card-beta2-int8
(APP 97a4e136, BOOT 7046aacd). Then fat-fix4 and e141 (Icom 705E141.dat
1.41 accepted as untested, --untested / the installer's tick box) merged
(3e64fca; 209581 checks, 0 failed): card C:\open705\card-beta2-int10
(APP d509d4c1, BOOT ed17de80). 1.41 never installed on a radio yet.
Then sat-page merged (f2d5653; 209805 checks, 0 failed; RAM 121864 B free):

- **int14 (2026-12-18), card-beta2-int14, NOT ON A RADIO YET (load this one
  next)**: int13 + RAM plan (WSPR reads FT8's ring, 256 KB; library built at
  opt-level "s" with ft8/audio/wspr/detect/aprs at 3, about 40 KB) +
  Emergency + POCSAG (DIGITAL row 20), AIS (21), dPMR (SET > DV MODES),
  GPS logger (settings 396..398), repeater directory (22), voice memories
  (23), APRS QSY/notices, D-STAR DR (24), keyer memories (25; SEND keys CW
  through cw_key_send), web PTT (settings byte 399, OFF), HF CW element
  keying (SHARC 0x71), SSB compressor (0x6A; ALC loop compiled out), RTTY
  transmit (TXG_SRC_RTTY, HF only), Tiles theme. 690022 checks, 0 failed;
  131612 B RAM free. Library d73ade47 (AIS bit-order fix; Field Day lent
  memory came after, in cbb3378d). APP.BIN 81300371, BOOT.BIN ec9e1bf4,
  DSPPROG 3fd2c78a. Field Day page left out (waits to use the lent-memory
  API). Seen only in the simulator: KEYER's key row runs off the right
  edge; RPT DIR lists no repeaters from a made-up REPEATER.CSV; ui/meter.c
  reads one byte past the "S" tag (older than int14). Everything that keys
  is for the bench with Bruce only (dummy load, 1%); see HF_TX*.md.

- **int13 (2026-12-17 ~22:45 ET), card-beta2-int13s, ON BRUCE'S RADIO**: int12 +
  USB audio (OFF default), fpga_link (every ARM FPGA word in one module),
  DSB/ISB receive inside SSB (QUICK menu; DSPPROG.BIN changed) with Open705
  PR #33's eSSB 5.0k/4.0k filters, themes + theme editor (settings byte
  387..395), contest page (DIGITAL row 18, logs in \SHACKBOX\LOGS), SSTV
  receiver in lent heap, and `put` into \IC-705\SAT (TLE.TXT, SATS.TXT:
  `ic705_update.py amateur.txt=SAT\TLE.TXT`, weekly). 569081 checks, 0
  failed, 36344 B RAM free. Library 09c4476c (/root/sbx-lib14). APP.BIN
  4be12cde, BOOT.BIN 32ec342b, DSPPROG 715e28f5. Loaded over USB 22:45 ET.
  Emergency mode does NOT fit (needs ~40 KB, 37 KB free): branch int13-emg,
  waits for a RAM plan (largest .bss: the library's rxmode_if::AREA 889 KB).
  Radio results 2026-12-17 evening (int12, then int13): old SD card failing
  (read errors; replaced, settings from the 05:00 backup); screen self-test
  123 passed, 0 failed, 1 skipped (quiet band); S-meter follows real
  signals on WFM/NOAA/airband/2 m/20 m; SCOUT decoded 7 FT8 stations on 80 m
  in 6 min and restored the frequency; CLOCK, POTA, FOX, ACARS (CPU 14%)
  open with sensible data; SAT lists passes from CelesTrak elements (94
  sets, 0 refused) with Doppler. RDS gets no samples on the stock FPGA
  (expected: needs the Open705 FPGA's wide stream). Not yet on the radio:
  lockup test (needs Bruce), CI-V two ports, Wi-Fi (Bruce sets it in the
  morning; WIFI.TXT was on the failed card), a real SO-50/ISS pass.

- **int12 (2026-12-17 ~17:05 ET), card-beta2-int12**: int11 +
  Japanese screens (ja-lang), CI-V over USB (civ-usb, OFF by default) and SD
  layout phase 2 (sd-layout2: the CSV files, CALLLOG.BIN and LAYOUT.JSN move
  ONCE at start to \SHACKBOX\CONFIG, old copies renamed *.OLD; back up the
  card first). 215439 checks, 0 failed, 109360 B free. APP.BIN md5
  73fbcae99b8f6743642130be8fbe86a2, BOOT.BIN dd5c4951f37ffaa74fc9996eb1dc796a.
  Japanese is optional: copy C:\open705\lang-ja-int12\IC-705\LANG.TXT and
  LANG.FNT to the card's \IC-705 (remove them for English).
  Waiting for int13: emergency-page and contest-page need the newer library,
  whose static RAM (sstv_if +21.7 KB, contest log 63.9 KB, emergency log)
  does not fit; branch lib-ram-diet is moving those to caller-lent memory.
card C:\open705\card-beta2-int11 (APP 30dd3808, BOOT ed17de80) is the
base for tonight. Bruce (2026-12-17 ~17:00 ET): no freeze after all:
keep building through the WHOLE list until it is all done; int12 (int11 +
ja-lang, emergency-page, civ-usb, contest-page and whatever else passes)
is the build he hopes to test tonight. Merge each branch into beta2-next
as it passes the full tests; then int13, ... as more finish.
FREEZE (Bruce, 2026-12-17 ~15:00 ET): not tonight as planned; keep merging,
then freeze after int10 and the firmware satellite page (branch sat-page).
Build beta2-next only against the pinned library /root/sbx-pin (0d47b04):
/root/sbx-sync's ARM .a was rebuilt from newer master (PSK/SAT/SSTV
crates, about 26 KB more RAM).
Cloud branches merged to master 2026-12-17: cloud/psk, cloud/sat,
cloud/sstv-modes (573 tests, 0 failed; clippy, ARM, C tests clean).
Then (14:xx ET): cloud/contest, emergency, il2p, olivia, skimmer, wefax
(760 tests, 0 failed, 21 ignored; clippy, ARM build, C tests clean).
cloud/jt65 merged (local fix: made-up K1ABC FN20 in tests, real calls
removed from docs/cloud/jt65.md; 816 tests, 0 failed). To do: the skimmer's speed fix (3cfdd7db) has no test
that fails without it.
shackbox.app: certificate approved 10:12, HTTPS enforced.

## Done

### Fixed: Firmware Update shows no file

- Found on the radio 2026-12-23 (a beta tester's report, then Bruce's
  card made by shackbox.app's SD maker, retested once): stock's MENU >
  SET > SD Card > Firmware Update lists no file. The SD maker, the
  setup tool, build.py and the guides put `705SDB40.dat` and
  `705E140.dat` in `\IC-705\Firmware\`, but stock lists only the `.dat`
  files right in `\IC-705\` (Icom's manual: copy the file into the
  "IC-705" folder). Copying both up into `\IC-705\` made them appear.
  Fix: every tool and guide puts them in `\IC-705\`; tests
  (test_shackbox_setup, test_site) fail with the old place; the guides
  say to format the card in the radio first. Fixed on master 064d17600; retested on the radio 2026-12-23: a card
  made by the fixed SD maker (local copy, card formatted in the radio
  first) shows 705SDB40.dat and 705E140.dat in Firmware Update. Added.

Finished items (on master, retested on the radio where stated), with
their dates and commits as recorded.

### Fixed: console commands past the 24th answered unknown command

- Fix: console commands past the 24th answered "unknown command" on the
  radio (dvtx, replay, hotspot, voc in int16.3; netterm later): the remote
  task's table (MAX_COMMANDS 24) silently dropped them; the simulator has no
  limit. Found on the radio 2026-12-20. Branch reg-fix-cmd-limit 268765b8
  (64, drops logged, tools/test_cmd_table.py: 4 of 24 fail before).
  Fixed 2026-12-20, on master in 1782270a7 (firmware overnight-merge);
  retested on the radio (APP baf96cc9): hotspot, replay, dvtx, voc and
  netterm answer; UI self-test 215 passed, 0 failed, 1 skipped.

### Fixed: a console answer of 64, 128, 192 bytes hung

- Fix: a console answer of exactly 64, 128, 192 ... bytes hung until the
  next line (bare `netterm`, 192 bytes): drivers/usb.c sent no zero-length
  packet after a full one (upstream's code too). Found on the radio
  2026-12-20. Branch reg-fix-usb-zlp 982e40df (drivers/usb_pkt.h,
  tests/test_usb_pkt.c: 12 checks fail before).
  Fixed 2026-12-20, on master in 1782270a7; retested on the radio (APP
  baf96cc9): bare `netterm` answers at once.

### Fixed: NAVTEX crashes the radio

- Fixed: NAVTEX crashes the radio (2026-12-19, int16.1 + menu-tiles, APP
  4b54bae4, found by the UI test, retested 3 times incl. right after start):
  opening NAVTEX ("ui open NAVTEX" or its tile) -> "APP.BIN stopped: stack
  overflow in task dig", back to BOOT.BIN. Fixing in int16.2.
  Fixed in int16.2 (dig task stack from the heap; tools/stack_depth.py); UI
  test on the radio 214/0; on master in int16.3 (a9b11087).

### Fixed: AIS crashes the radio

- Fixed: AIS crashes the radio (UI test 2026-12-19 12:29, int16.1 + tiles):
  opening AIS -> "APP.BIN stopped: stack overflow in task ais". Same class
  as NAVTEX (dig task: library receiver built on the stack, ~21 kB deep in
  a 12 kB stack; int16.2 747bf53 gives dig 24 kB from the heap while open
  and tools/stack_depth.py fails the build if a task cannot fit). Fixing in
  int16.2 by checking every task.
  Fixed in int16.2 (every task's stack checked); UI test on the radio
  214/0; on master in int16.3 (a9b11087).

### Fixed: APRS page return goes back to DIGITAL

- Fixed: APRS page: return does not go back to DIGITAL (UI test 2026-12-19,
  int16.1). Fixing in int16.2.
  Fixed in int16.2; UI test on the radio 214/0; on master in int16.3
  (a9b11087).

### Fixed: KEYER SEND refused on int16.2 (KEY SPEED value)

- Cause found 2026-12-19: kmem_ui.c:183 passed s.key_wpm (0 when KEY SPEED
  was never turned); fixed on keyer-wpm 962d3f8 (kmem_wpm() = radio_key.wpm),
  test_kmem test_send_speed fails first. Radio retest pending (int16.3).

- Fixed: KEYER SEND still refused on int16.2 (2026-12-19 15:22, dummy load,
  1 %, 28.050 CW, Transmit ON, first SEND after start): "TX refused: a
  message still going out, or KEY SPEED outside 5..40 WPM"; console keyer
  says 20 WPM. Likely: kmem_ui.c:183 passes the settings field s.key_wpm,
  but main.c:661 uses 20 when no keyer settings were saved (multi_saved 0),
  so s.key_wpm is not a valid speed. Being fixed on branch keyer-wpm. (The
  0189426 fix below is a different bug.)
  Fixed in int16.3 (kmem_wpm(), test_kmem fails without it): KEYER M1
  SEND keyed 13.4 s into the dummy load on the radio; on master (a9b11087).

### Fixed: KEYER memories SEND never keys and then blocks

- Fixed: KEYER memories SEND never keys and then blocks (found 2026-12-19 on
  the radio, int16 APP e3fd6718, stock FPGA, 28.050 CW, Transmit ON, 1 %,
  dummy load; seen twice). The first SEND is accepted (cw_key_send loads
  the keyer, sets ready, radio_tx_ask(TXG_SRC_CW)) but the radio neither
  keys nor refuses: nothing in the log. ready stays set, so every later SEND
  shows "TX refused: a message still going out, or KEY SPEED outside
  5..40 WPM" until a restart (KEY SPEED is 20). Suspect the int16 merge of
  VA3BPF #49 (his keyer, TXG_SRC_KEY) in radio.c. Fixing in int16.1 with
  failing-first tests. Also seen: the KEYER memories use the FT8 call
  (`ft8 call`) or SET > My Station for {MYCALL}.
  Fixed in int16.1/int16.3: SEND keys on the radio (int16.3, dummy load);
  on master (a9b11087).

### Fixed: every key-up cut after 0 ms by the time-out timer

- Fix: every key-up cut after 0 ms by the 3-minute time-out timer (found
  2026-12-19 on the radio, int15 APP 982f6e99, dummy load, 1 %, console
  `tx on 2` at 446.000 FM; retested once: same). Log: "TX cut: time-out
  timer, 3 min" then "TX off after 0 ms", FORL 1. Cause (read): radio.c's
  poll takes `now = ticks()` first, then on key-up sets `tot_at = ticks()`
  later; the TOT block in the same call computes now - tot_at (underflow).
  Hits every source, mic PTT included. Fixing on branch tot-fix (from int15)
  with a failing-first test, and in int16. Bruce's automated bench tests
  (2026-12-19, Bruce present, dummy load, 1 %): the laptop may drive the
  radio's own screen to set the mode and turn Transmit ON for the test,
  key with console `tx on S`, and must turn Transmit OFF at the end.
  FIXED in int16 46b43d0 (tot_at = now; test_tx_paths check fails without
  it) and RETESTED ON THE RADIO 2026-12-19 (int16 stock card, APP e3fd6718,
  446.000 FM, 1 %, dummy load): 2 s key-up held 2006 ms, 10 s held 10004 ms,
  FORL 56 / REFL 7-8; Transmit OFF while keyed cut it 7 ms after the switch
  ("TX cut: transmit is off"); refused while OFF. Heap after BOOT.BIN seen
  on the radio: 1048576 total, 720896 in the BOOT gap.
  More bench key-ups the same morning (int16, 1 %, dummy load, console
  `tx on 3`, Bruce present): 146.520 FM 3003/3010 ms, FORL 32 REFL 1-2;
  after `tx power 50` the drive stayed 21 and FORL 32 (the 1 % cap holds);
  29.600 FM 3009 ms, FORL 66 REFL 1. Transmit OFF after each set. Noted:
  injected `ui touch` does not count as an operator touch for the automatic
  TX watchdog (good). Not done: spectrum/deviation (no attenuator), HF
  below 25 MHz, SSB/CW/digital modes with audio (B0-B11).
  Suite run 2026-12-19 ~09:20 (int16, stock FPGA, 1 %, dummy load, Bruce
  present, Transmit ON for the run and OFF at the end): refused outside the
  amateur bands: 27.185 and 162.550 ("outside the amateur band"). Keyed and
  ended on time: 14.074 USB 2000 ms (FORL 1-4: no audio, so little RF;
  so 20 m keys in int16, the tx-all HF path), 52.525 FM 3002 ms FORL 62,
  29.000 AM 3008 ms FORL 27, 28.400 USB 3004 ms FORL 4, 28.050 CW 3008 ms
  FORL 3-6 (no key down), 446.000 FM 30 s held 30007 ms FORL 57-60 REFL 7.
  `tx on 31` was clamped to 30 s (30001 ms) but the console answered
  "transmitting, 31 s" (cosmetic: should say 30). Earlier the test FPGA
  refused transmit ("TX on Test FPGA") as designed. HackRF tools installed
  in WSL (apt hackrf 2026.01.3) for an off-air sniff test (HackRF on its own
  antenna about 1 m away, NEVER cabled until the 50 dB attenuator exists).

### Fixed: the DSP never starts after a cold start

- Fixed: the DSP never starts after a COLD start on int16.2 (2026-12-19,
  APP eac4e0cd, stock FPGA, seen on BOTH cold starts this afternoon: battery
  off 10 s, short press): "Flash ID 00 00 00", "FPGA nSTATUS never high",
  "the DSP did not start" 120 ms after app start; debugging screen, no
  S-meter. A warm `restart` reads the flash (9d 60 15) and starts the DSP;
  HF then fine but V/UHF still dead (NOAA 162.55 static, field 0x1a), i.e.
  worse than the morning (int14 cold start: DSP fine). Being fixed on
  branch cold-dsp (from int162).
  Fixed in int16.3 (rails on in main, dsp_start waits for them,
  flash_wait_id): fresh-card cold start on the radio, flash ID at the
  first read, FPGA ok; on master (a9b11087).

### Fixed: V/UHF receive dead after a cold start

- Fixed: V/UHF receive dead after a COLD start, back after a warm `restart`
  (2026-12-19 on the radio, card-rx800: int14 APP/BOOT with int13's good
  DSPPROG 715e28f5). After battery-off + short press: HF fine (14.074 S-meter
  field 163) but 146/446/162.40/162.55 read field 0 and the scope is empty
  although the LMX2571 reports LOCK; after console `restart` NOAA 162.55
  reads 153-237. Seen once each way (cold dead, warm fine) this morning; this
  also changes the earlier "int14 DSPPROG kills V/UHF" reading (that test may
  have been a cold start too). Suspect start-up order (sub-CPU reset/radio
  init vs FPGA/SHARC), branch vhf-order. Retest: cold start, `rx800 tune
  162.55`, then `restart`, again.
  Fixed in int16.3 (a192584: the LO init again after a later sub-CPU
  reset): after a cold start NOAA 162.55 heard, 146.52 ~S9, 446 heard;
  on master (a9b11087).

### Fixed: V/UHF receive dead with int14 DSP program

- Fixed: V/UHF receive dead with int14's DSP program (found 2026-12-18 on
  the radio, same antenna, on DC; retested by swapping): int14 reads
  nothing on WFM 102.1, FM 162.55/146.52, AM 131.55 (field 000, -54 dB);
  HF USB 14.074 normal. int13 (DSPPROG 715e28f5) on the same antenna: WFM
  +17, FM 162.55 +14, AM +6, 146.52 -8. int14 APP + int13 DSPPROG: V/UHF
  back. So the fault is in int14's DSPPROG.BIN (3fd2c78a, 58704 B vs
  56704): suspects cw-key (0x71) and ssb-tx-audio (0x6A) in dsp/tx.c, or
  the program's growth. Branch vhf-fix (agent bisecting). The radio runs
  int14 APP/BOOT with int13 DSPPROG until fixed (CW keying and COMP
  inactive; transmit OFF anyway).
  Resolved by the int16.3 cold-start fix (the earlier reading was a cold
  start): V/UHF receives on int16.3's DSP program; on master (a9b11087).

### Fixed: the site deploy fails

- Fix: the site deploy fails (found 2026-12-17 from the chat): the
  "Site and web installer (GitHub Pages)" workflow worked at 12:21 UTC,
  then failed at 14:53 and on three later runs (15:09, its re-run, 15:2x):
  every step passes until actions/deploy-pages@v4, which says "Fetching
  artifact metadata failed" / "No artifacts named github-pages were found",
  although upload-pages-artifact@v3 reports the 1.2 MB artifact uploaded.
  pages.yml has not changed since 12-16. The live site is still this
  morning's copy. GitHub status showed no incident. Try: upgrade to
  actions/upload-pages-artifact@v4 (and current configure/deploy-pages),
  check whether the job needs `actions: read`, re-run. The HTTPS
  certificate for shackbox.app is issued (2026-12-17 ~15:15 UTC) and
  Enforce HTTPS is on.
  FIXED 2026-12-17 ~15:30 UTC (f293c30): deploy-pages v4 -> v5 and
  upload-pages-artifact v3 -> v4 (plus actions: read); the next deploy
  succeeded. Cause not proven (v4 had run fine at 12:21).

### Fixed: the AF knob on MENU, SET and QUICK pages

- Fixed: the AF knob does nothing on MENU / SET / QUICK pages (found by Bruce
  on the radio, 2026-12-16, beta.1): no volume change and no AF GAIN bar;
  RF GAIN / SQL opened on a push but could not be turned. Cause:
  menu_ui_input() swallowed every dial it did not use. Fixed on branch
  af-knob (4426d81, test_menu_nav routing check that fails without it,
  simulator before/after shots); merging into beta2. Loaded on Bruce's
  radio over USB 2026-12-16 21:0x (card-afknob, APP 19a70e0d). FIXED:
  Bruce retested on the radio 2026-12-16 evening, works. Ships in beta.2.

### HamClock-style home screen (CLOCK page)

- HamClock-style home screen: built as MENU > DIGITAL > CLOCK (world map
  from Natural Earth on the card, gray line, stations from FT8/FT4/WSPR/
  APRS/DV, hotspot panel). Runs on the radio. No solar data (no source).
  DV callers placed by prefix until D-STAR DPRS is decoded.

- HamClock-style home screen (added 2026-12-16, Bruce's request): a world
  map with the grey line, stations plotted from their grid squares as FT8
  (and other modes) decode, GridTracker-like, plus digital voice activity
  (DMR and the rest, MMDVM hotspot status) and propagation/status panels.
  One button goes back to the normal HF radio screen. Keep it light: the map
  is a single low-resolution picture on the SD card with the grey line
  drawn on top. Uses the grid-to-position logic the map and radar already
  need. Draw or source the base map under an MIT-compatible or public-domain
  licence and list it in docs/PROVENANCE.md.

### Splash screen

- Splash screen: built, \IC-705\SPLASH.BMP, SET > Display > Start screen.

### Remote front panel for another Icom (IU2FRL, 2026-12-27)

- IU2FRL's app turns an IC-705 into the front panel of another Icom over the
  network (RS-BA1): tuning, mode and filter, scope and waterfall, receive
  audio, PTT. Their article tells of tests with an IC-7300MK2 and an IC-9700:
  <https://www.iu2frl.it/client-remoto-rs-ba1-su-ic-705/>,
  <https://github.com/iu2frl/ic705-remote-client-applet>.
- It runs on Icom's firmware with SQ6EMM's patch, not on ShackBox. Only the
  finished `.app` files are published, without source, and the MIT licence
  covers the patcher, "not automatically" the apps: idea only, nothing copied.
- For ShackBox: a card app of our own over Wi-Fi, receive first. It also fits
  the radios whose firmware is signed (IC-7300MK2, IC-7110): nothing in them
  changes. Transmit later and only with a time-out on the far radio too: its
  author warns that a lost network can leave the far radio transmitting.

### Doom (2026-12-27)

- Asked for by Bruce: Doom as a card app, started from MENU > DIGITAL > APPS.
  Receive only, like every SDK app.
- (2026-12-28, Bruce for FST4: a GPL program may come in the normal card
  download as a card app of its own, named in the open source statement, with
  the licence text and its full source in its own public repository. Doom and
  MSK144 would go the same way; Bruce is asked for each.)
- Doom's source is GPL-2 and ShackBox is MIT, so it is a project and a
  download of its own, built with the ShackBox SDK. No Doom code comes into this
  repository or its release zip.
- The game file (WAD) goes on the card by hand: the owner's own, or Freedoom,
  whose licence is free. None is shipped here.
- What there is to work with: 480 pixels of screen width, close to 7 MB of RAM
  for an app in one piece, the card for the WAD. To measure first: how many
  frames a second the screen takes, then sound.
- Controls to try: the main dial turns, touch zones walk and fire. PTT stays
  PTT: it is never a fire key.
- Looked at 2026-12-27 (doomgeneric's source, the 1.0.0-rc.2 SDK; nothing built
  yet). An SDK app has about 4.8 MB free. What the SDK lacks for it:
  - (done 2026-12-28: `kit_file_read_at` reads a part of a big file;
    `kit_file_read` reads whole files of 64 KB at most, a WAD is megabytes);
  - a task of the app's own with a stack of its own: Doom's code calls itself,
    and `sdk.py build` refuses that, rightly, for the page's task;
  - sound out, for later.

- **Built 2026-12-30** as DOOM.BIN, from its own public repository
  ([ShackBox-DOOM](https://github.com/bwattendorf/ShackBox-DOOM), GPL-2), in the
  card download with the licence and the source's address (Bruce's yes,
  2026-12-30). PC-tested with Freedoom phase 1: new game, walking, save, load,
  quit. No sound. On a radio still to see: its speed and how long a WAD loads.

### Repeater offset presets (Bruce, 2026-12-27, agreed for rc.3)

- SET > Function > Duplex Offset opens with the band's usual offsets as keys
  (10 m 100 kHz; 6 m 500 kHz, 1 MHz, 1.7 MHz; 2 m 600 kHz; 70 cm 5 MHz,
  7.6 MHz, 9.4 MHz, 1.6 MHz), and CUSTOM for the keypad.
- CUSTOM is kept as the band's own preset, or used ONE TIME: until another
  frequency or band is tuned or the radio goes off, and marked on the main
  screen while it is on. tx_guard's limits as they are.

### Remote station screen, RS-BA1 style (Bruce, 2026-12-27, for rc.3)

- Bruce: the RS-BA1 idea, "but also have more on the screen to show", with data
  from the web where the radio is not needed, "like propagation data and such",
  "very dynamic and informative".
- Control and receive first: frequency, mode, filter, meters, spectrum and
  waterfall, receive audio. Around it, live panels to pick and arrange:
  propagation and solar data, the grey line and a map, DX spots and who hears
  me, weather and alerts, satellite passes, the log.
- The screen's own device fetches the web data, not the radio, so the radio's
  small Wi-Fi link stays free for audio and the waterfall. Each panel says where
  its data is from and how old it is, and a panel that fails leaves the others
  running. Each service's terms are read first (docs/SERVICES.md).
- Decided (Bruce, 2026-12-27): the page is hosted on the radio's own web server
  (`http://ic705.local/`), behind the console password like its other pages.
  The IC-705 as another Icom's panel stays an idea of its own.
- Bruce, 2026-12-27: "I just want a full page": one page that fills the whole
  browser window, radio and live data together, no menus to dig through.
- The browser gets the page from the radio and the web data from its sources.
  Looked at 2026-12-27 (one request each, only whether a page from another
  address may read the answer): NOAA SWPC, the US weather service, wspr.live,
  CelesTrak and POTA allow it; PSKReporter answered 403. What does not allow it
  comes through the radio, seldom, or is left out.
- To measure first: the page's size and load time over the radio's Wi-Fi, and
  audio and waterfall together while the page is open.
- RS-BA1's protocol is not published by Icom. Open programs that speak it are
  read for their licence first: GPL code is never copied into ShackBox.
- Transmit last, after a safety review: a lost link must end a transmission at
  the radio itself, and tx_guard's rules stay as they are. No open port to the
  internet by default.

### MARS frequencies and more transmit plans (Bruce, 2026-12-31)

- MARS: never "open everything". The member types the assigned frequencies into
  `MARS.TXT` on the card, and only those open. OFF by default, turned on by
  hand on the radio, after asking whether the operator is an authorised
  member.
- Locked until each one's harmonics are measured: the radio's transmit filters
  are made for the amateur bands.
- To do first: ask a MARS member what the programme requires of a radio. We
  found no published rule for its equipment.
- Not CAP: it takes only radios from its approved list. Not GMRS, FRS, CB or
  marine either: those services need type-approved radios.
- More country plans: Australia, New Zealand, single European countries.
- 60 m by country: Canada's plan has it, locked until the bench check (#299,
  firmware/docs/TX_60M.md). Refused in every other plan; each country has its
  own channels, power and width.
