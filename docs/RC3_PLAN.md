# What goes in before v1.0.0-rc.3

Made 2026-12-28 from every list we keep: the open GitHub issues and
discussions, the known issues of rc.2, the README's roadmap, docs/IDEAS.md,
docs/cloud/rc2-sister-projects.md and Bruce's requests. "Bench" needs Bruce
and the radio. The order is a proposal; Bruce decides.

## Done on the rc3 branch, PC-tested, not yet on a radio

- MENU editor on the radio; up to 8 Wi-Fi networks; bolder keyboards
- MAIN knob tunes in the digital modes, pages open on the usual frequency
- 630 m transmit setting, OFF by default (needs its bench check)
- TUNER page: more antenna tuners (TUNE locked)
- FT8/FT4: a decode keeps to a time (#106), messages shown as found
- FT8 page: VIEW, sort and filters
- #133 scope 8 kHz off, #134 EEPROM.TXT, #136 pager address in the log,
  #137 AIS and VOICE MEM layouts
- AllStar: the connection library
- WEATHER outside the US (#148): the request was cut short, so no forecast
  came; fixed by datosg (#160) and seen working on datosg's radio
- #161: the firmware did not build on some computers (the stack check took two
  function addresses for text); fixed 2026-12-29, to be confirmed by datosg

## A. Bugs and faults still open

1. #135 Wi-Fi "module error 3", 1 of 24 starts, recovers by itself: a
   longer wait after a command is in; since 2026-12-28 also a line still high
   after a message no longer counts as another one (the likely cause; found
   by SQ6EMM's open705 on its radio, written here anew). Many starts on a radio
2. #8 transmit sideband, #9 MONITOR level, #12 card write errors: fixed in
   the code since beta.1; their issues can be closed
3. #102 region codes of EU and UK radios (needs owners' codes)
4. `log all` unanswered: fixed on 2026-12-17 (test_log_all); taken out of the
   known issues
5. FM S-meter high on an empty 2 m / 70 cm channel: the calculation was fixed
   on 2026-12-22 (about 15 dB); whether the rest is gone: bench, FM against CW
6. DONE 2026-12-23: POWER after USB was plugged into a switched-off radio
   (new hook, tried on the radio). An older hook keeps the fault until
   Firmware Update is run once
7. Start-up front end made surer (deaf receiver): bench
8. Digital voice microphone 12 dB too hot (Open705 #80): their fix taken
   2026-12-28 (MIT); bench
9. Bluetooth after an online update, GitHub CI (stn_card heap alignment and
   ambe_enc padding: fixed 2026-12-28)
10. BUILT 2026-12-28 for a cable in at the switch-off (the light, not the faster
   charge); first test with Bruce present. CHARGE light (a user, 2026-12-28): dark while the radio is off, though it
   charges, and then only slowly (64 or 192 mA; stock: up to 960). Wanted:
   charging while off as stock does, the light on. The battery's temperature
   must be watched, the time limited; bench with Bruce. To ask the user:
   radio on or off, USB or DC
11. Japanese package 705J141.dat: runs on a radio with VA3BPF's hook (his
   issue #82); our installer knows 705J140.dat only

## B. Asked for, still to build

1. BUILT 2026-12-28: AllStar, the radio as a node that calls out (no port to
   open; docs/ALLSTAR.md). Not switched on: the first real connection with
   Bruce present, then a radio check
2. BUILT 2026-12-28: waterfall closer to Icom's, with the Black Cat style
   settings (#128): SCOPE SET; a look on the radio
3. BUILT 2026-12-28: DV DASHBOARD (#144), who is talking in large letters and
   the last four heard; a look on the radio with real calls
4. BUILT 2026-12-28: receive filters (#145): stronger noise reduction, manual
   notch, CW peak, bass and treble, the FILTERS page, and NOTCH AUTO, which did
   nothing before (#159); to be listened to on a radio, `dsp load` looked at
5. Transmit audio page: bass and treble, bandwidth: bench
5b. BUILT 2026-12-28 (discussion 139, EA5SW): cross-band split 2 m / 70 cm,
   OFF by default, with TRACK. Before it is called supported: transmit bench
   with Bruce (both ways, low power, 50 dB attenuator, frequency, power,
   spurs, and the receiver back after each key-up)
   Transverters (#158): Jose EA5SW said yes on 2026-12-29 to our use of the
   QO-100 app's code, asked for under the MIT licence with credit. The app
   keeps to 10489.500-10490.000 MHz down and 2400.000-2400.500 MHz up; TRACK
   is wanted for DXpedition split too
5c. Ideas from BI1BIF's screens (no open licence: looks only, 2026-12-28).
   BUILT 2026-12-28, our own code and drawings: the APRS map over the whole
   screen, dragged by a finger, symbols and labels that do not cover one
   another, a station card with a small map, the list's order. To check on a
   radio: how smooth the drag is, how long a real map takes to draw.
   BUILT too: the FT8 list with country and flag (VIEW > FLAGS turns it off)
6. Duplex offset for hotspots (discussion 129): in the menu since rc.2,
   answer to be sent

7. BUILT 2026-12-28 (#147), radio check pending. Field operating (a Facebook request, 2026-12-28): the nearest park or summit
   from the GPS and a list on the card; more programs (WWFF first); a field
   screen with big buttons; POTA and SOTA spots marked on the DX CLUSTER page;
   SPOT ME over the DX cluster, off by default, shown and asked before sending
   Also BUILT 2026-12-28, radio checks pending: one-touch bug report (#84), the
   battery's pack and condition (#86), System Check (#87)
7b. BUILT 2026-12-28 (#89, from rc.4's list): EchoLink, the operator's own
   microphone and speaker, never linked to another network. The first
   connection is Bruce's, on the radio, with their own account
7c. BUILT 2026-12-28: the card app kit for outside builders (SDK) gives the raw
   FM discriminator too (`kit_listen` with `KIT_LISTEN_DISC`), with an example,
   FMDATA; a look on the radio
8. Winlink: the mail over Wi-Fi tried on a radio (Transmit OFF), after asking
   the Winlink team
9. POCSAG: an alert when a page comes for your own address (offered to the
   helper)

## C. Small, from the ideas lists, good for rc.3

1. BUILT 2026-12-28: VFO A and B, A/B and A=B (FUNCTION)
2. BUILT 2026-12-28: P.AMP on or off on VHF and UHF
3. Band scope direction on Icom's FPGA: one look at a strong station
4. DONE already: card folders made at every start
5. BUILT 2026-12-28: the web installer copies the old card to the computer first
6. BUILT 2026-12-28: memories over USB in the browser (site/tools/memories.html); the code plug still by card
7. BUILT 2026-12-28: meter peak hold, standby beep, beep level

8. BUILT 2026-12-28 (Bruce's idea): the radio's web page rebuilt as a full
   remote: spectrum, meter, every key, knob, mode and page
9. BUILT 2026-12-28 (Bruce's idea): a needle S / power meter on the main
   screen, on or off (SET > Display > NEEDLE, or a finger held on the meter)

To try on the radio: the needle meter, receiving and transmitting;
the new web page (each control, two browsers, a phone);
the memory editor over USB (read, change, send); P.AMP off on NOAA and on 70 cm (the S-meter falls and
comes back, the same after a transmission); the key beep in USB and in DMR;
the standby beep after a DMR over; Bluetooth after an online update.

D-PRS, APRS for D-STAR (Bruce 2026-12-29, #170): received positions already
reach CLOCK, HAMCLOCK and, since today, the APRS list, radar and map (radio
check pending); to build: sending our own, OFF by default, dummy load first.

## D. Bigger, proposed for rc.4 or later

DMR through a repeater; satellite transmit (#27); VDL2; MeshCore; MSK144;
HamClock web page (#25); where your signal went (#24); POTA/SOTA spots (waits
for their yes); ISB transmit; FST4 app (GPL-3 from
WSJT-X: a card app of its own in the normal card download, its source in its
own public repository, named in the open source statement; Bruce 2026-12-28); Japanese firmware 1.41; analog bridge; RS-BA1. (Doom: built 2026-12-30, its own GPL app.)

## E. Bench list for Bruce

Everything under "Done"; ATU-10 TUNE after its safety review; 630 m with a
low-pass filter; AF knob, Duplex Offset page, Station page, cold start on
2 m and 70 cm (from rc.2); uploads and look-ups at the real services.

## F. Before the release

Full test suite; manual, notes, site; online update number 5; close the old
"in progress" issues that already shipped.
