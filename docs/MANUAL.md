# ShackBox operator's manual

For owners of the Icom IC-705. This manual covers **ShackBox
v1.0.0-rc.3, the third release candidate** (December 2026). It describes
what that release does, in plain words, page by page. Where something is
not finished, or has only been tried on a computer, it says so. What is new
in this release is in [New in this release](#new-in-this-release), and what
does not work yet is in [Known issues](#known-issues). The release notes
are `docs/release/v1.0.0-rc.3.md` in the ShackBox repository.

Almost every page is a **card app** (a file
in `\IC-705\APPS`); see [Card apps](#card-apps-overview)
for the list and [The newest card apps](#the-newest-card-apps)
for the newest ones. **Every transmit feature is open in this release:** see [Turning transmit on](#turning-transmit-on-at-your-own-risk) before you use one. What is new in this release is marked with what was tried on a radio and what was only tested on a computer.

Examples use made-up call signs (N0CALL, K1ABC), made-up park and summit
references and made-up frequencies. Nothing in this manual is anyone's real
station, place or network.

## Contents

1. [About ShackBox](#1-about-shackbox)
   ([New in this release](#new-in-this-release))
2. [Safety first](#2-safety-first)
3. [Installing and updating](#3-installing-and-updating)
4. [The main screen and controls](#4-the-main-screen-and-controls)
5. [The menus, page by page](#5-the-menus-page-by-page)
6. [The SD card](#6-the-sd-card)
7. [Troubleshooting, bug reports and FAQ](#7-troubleshooting-bug-reports-and-faq)
   ([Known issues](#known-issues))
8. [Glossary](#8-glossary)

### What the status labels mean

Every page and feature in this manual carries one of these labels. They say
what has actually been done, not what is hoped.

| Label | Meaning |
|---|---|
| **Tested on the radio** | Seen working on a real IC-705. For a receive page this means the page opens and runs with real signals or data; where its decoder has not yet been proven on real off-air signals, the text says so. "(earlier build)" means it ran on a radio in an earlier test build of December 2026. |
| **Page checked on the radio** | The page opens on a real IC-705 and its keys answer, but the feature has not yet been used for real (a real import, a real contact, a real network). The text says what was checked. |
| **PC-tested, radio check pending** | In this release and checked on a computer (host tests and the screen simulator), but not yet checked on a radio. Treat it as coming, not working. |
| **Transmit: bench only** | Anything that can make the radio transmit. It is off until you turn transmit on, held to the Max TX Power ceiling (100 % on a new install; set 1 % for bench work), and must be checked into a dummy load on the bench before it goes near an antenna. No transmit feature is locked in this release, and most have never been measured on a radio: the text says so. |

What has run on a radio in December 2026: basic receive and the S-meter,
the SAT pass list, CLOCK, POTA, SCOUT (FT8 decodes on 80 m), FOX, ACARS,
the FPGA choice (receive on both FPGAs), the KEYER's SEND into a dummy
load, the transmit switch and the 1 % cap on the bench, joining Wi-Fi,
updating over USB, and the screen self-test, which opens every page from
the USB console (237 passed, 0 failed on the 2026-12-20 build; 257 passed,
0 failed, 1 skipped on a 2026-12-22 build). On 2026-12-22 the POTA
activator's new parts, the MEMORY > CHIRP panel and the hotspot's SETUP
pages were also checked on the radio, as far as each page's text says.

---

## 1. About ShackBox

ShackBox is free, hobby firmware for the IC-705 that adds digital modes,
logging and listening pages to the radio itself, so you need no laptop in
the field. It runs from the microSD card.

**Where it comes from.** ShackBox is a fork of **Open705** by **va3bpf**
(<https://github.com/va3bpf/Open705>), the open firmware for the IC-705.
Open705 wrote the radio program, the drivers, the main screen, the boot
hook and the digital voice modes. ShackBox adds its own pages and a library
of decoders on top. Both are under the MIT licence. Some vocoder files in
the program carry their own licence that forbids commercial use without
their author's permission, so ShackBox may not be sold or used
commercially. ShackBox is not made, supported or endorsed by Icom.

**This is an open beta.** It is free, for beta testers who accept that
things may not work, and who have made their backups first. Report what you find
(see [Reporting a bug](#reporting-a-bug)).

**Icom's firmware stays on the radio.** Installing ShackBox adds a small
boot hook to the radio. After that:

| At power-on | What starts |
|---|---|
| A short press of POWER, with a ShackBox card in the slot | ShackBox |
| POWER held down for about half a second (0.5 s) at switch-on | Icom's stock firmware (if USB or DC was in when you switched off: take the cable out first, wait 5 seconds) |
| No card, or a card without ShackBox | Icom's stock firmware |

ShackBox keeps its own settings on the card. It never writes the radio's
flash memory or its EEPROMs (the chips holding your radio's calibration),
except for the boot hook, which Icom's own updater installs once.

**Your radio model.** Export radios (`705E140.dat`, Icom firmware 1.40) are
the ones ShackBox has been installed on. Version 1.41 (`705E141.dat`) and
Japanese radios (`705J140.dat`) can be prepared by the setup tool only as
**untested**: they have never been installed on a radio with ShackBox.

### New in this release

v1.0.0-rc.3 is the third release candidate. This is what is new since
v1.0.0-rc.2; the release notes have the whole list. "PC-tested" means tested on
a computer only. Transmit is **OFF** until you turn it on once; then the radio
remembers it.

**From rc.2** you can update over Wi-Fi ([Online update](#online-update)). **From
rc.1 or older**, copy the whole card from a computer ([Updating](#updating)).

| What | State | In short |
|---|---|---|
| MENU as folders, SET > App Settings (online update 10) | Tested on the radio | One page of folders; nothing is in the menu twice |
| MULTI knob on the menu pages | Tested on the radio | Turn to pick, push to open, hold to go back |
| Transmit equalizer, wide SSB, CESSB | Tested on the bench | SET > Voice Modes > TX EQ. OFF at first |
| Transverters | Tested on the bench | From a list on the card; not yet with a real transverter |
| Hotspot with an FM handheld | FM OUT on the bench, FM IN PC-tested | A plain FM handheld on a digital network, both ways. OFF at first |
| Wi-Fi | Tested on the radio | Starts without the error of rc.2, and stays joined when an app opens |
| Data and digital voice while a page is drawn | Tested on the radio | Nothing lost and no holes |
| CW coach | PC-tested | Help with a CW contact while it happens |
| D-STAR pictures | PC-tested | Drawn while they come in; sending is locked |
| D-STAR auto reply and voice memory | PC-tested | They work now; in rc.1 and rc.2 both were locked by mistake |
| Filters, DV dashboard, needle meter, menu editor | PC-tested, pages seen on the radio | New pages for how the radio sounds and looks |
| EchoLink, MeshCore, HamClock web page, Heard Map | PC-tested | Over Wi-Fi, each OFF at first |
| FST4, MSK144, DOOM | PC-tested | Three apps of their own, under the GPL |
| BETA BUILDS | PC-tested | SET > Online Update: test builds between the releases. OFF at first |

**Not in this release:** AllStar (its page says so); DMR through a repeater; Club
Log uploads; talking on P25 reflectors.

### What rc.2 brought

v1.0.0-rc.2 was the second release candidate. This is what was new since
v1.0.0-rc.1. "PC-tested" means tested on a computer only. Transmit is **OFF**
until you turn it on once; then the radio remembers it.

| What | State | In short |
|---|---|---|
| USB stays connected | Tested on the radio | The computer keeps its USB connection when an app opens or closes. In rc.1 it dropped every time |
| Opening an app | Tested on the radio | If the Wi-Fi module was slow to stop, the radio could restart itself. Fixed |
| MULTI knob | PC-tested | One click is one step. In rc.1 a click of RF POWER moved several % ([Keys and knobs](#keys-and-knobs)) |
| Make your own app | Tested on the radio | The ShackBox SDK: a receive-only app from your PC to the APPS page ([Make your own app](#make-your-own-app)) |
| Duplex Offset presets | PC-tested | The band's repeater offset: usual ones to touch, CUSTOM to type one, saved or for one frequency only ([FM repeaters](#fm-repeaters-duplex-tones-split-and-busy-lockout)) |
| Setup wizard | Page checked on the radio | Pages for the digital voice IDs and the accounts ([Setup Wizard](#set--setup-wizard)) |
| Wi-Fi password | Tested on the radio | Typed as stars, with SHOW and HIDE ([WLAN Set](#set--wlan-set)) |
| Call lookup | PC-tested | QRZ and HamQTH, with your own login, OFF at first ([Who is this station?](#who-is-this-station)) |
| Log uploads | PC-tested | LOG SEND also to QRZ, eQSL, HamQTH and your own Wavelog, each OFF at first. Club Log has a page but cannot be reached yet ([Sending your log](#sending-to-qrz-eqsl-hamqth-and-wavelog)) |
| Heard Map | PC-tested | The stations that heard you, with their reports: on the CLOCK map, in the browser and in HAMCLOCK. OFF at first ([SET > Function](#set--function)) |
| TUNER | PC-tested | A test and setup page for the antenna and its tuner: SWR and power bars that are live whenever you transmit. Its own TUNE key is locked and sends nothing yet ([TUNER](#tuner)) |
| Online update | PC-tested | Can take a release of this size, from rc.2 on ([Online update](#online-update)) |
| Battery and memories | PC-tested | External DC charges with Icom's own limits; the battery percentage stays still while you transmit; memories from Open705 0.8.0 are read |

### What rc.1 brought

v1.0.0-rc.1 "First Contact" was the first release candidate. This is what was
new since v0.6.0-beta.3. "PC-tested" means tested on a computer only: it
has not been tried on a radio in this build. Transmit is **OFF** until you
turn it on once; then the radio remembers it.

| What | State | In short |
|---|---|---|
| Card apps | PC-tested | 42 apps in `\IC-705\APPS`, each with its own icon. Copy the **whole card**, not only `APP.BIN` ([Card apps](#card-apps-overview)) |
| One logbook, and LOG SEND | PC-tested | One log for every mode. LOG SEND signs it on the radio with your own certificate and sends it to LoTW, or writes the signed file to the card. Certificates sealed on the card, sending OFF until you switch it on ([Signing your log](#9-signing-your-log-for-the-arrl-logbook-works-with-lotw)) |
| Awards, contest and Field Day | PC-tested | DXCC, WAS, VUCC, POTA and SOTA progress from your own log, and a contest page |
| Hotspot, cross-mode and more networks | PC-tested | D-STAR (also XLX by address), DMR, YSF, M17, P25 and NXDN from the radio itself, one mode to another (XCODE), and scanning several modes. P25 reflectors: listen only. NXDN reflectors: who is talking, no sound ([DV GW](#dv-gw-hotspot)) |
| Call alert | PC-tested | A note and a beep on any page when a digital voice call is for you |
| Microphone equalizer | PC-tested | SET > Voice Modes > Mic EQ: Flat, Presence, Warm. Digital voice only; it only cuts, never boosts |
| Memory channels | PC-tested | Shift, tone and width in each channel; CHIRP import and export |
| Presets | PC-tested | Make, change and delete presets on the radio, and add the nearest repeaters ([PRESETS](#presets)) |
| Maps and weather | PC-tested | An offline street map, also under the full-screen APRS map; the forecast outside the US too ([WEATHER](#weather)) |
| JS8 inbox and relay | PC-tested | Messages kept for others; from the USB console only in that release (rc.3 has an INBOX page) |
| Emergency page | PC-tested | Forms, precedence and a position page; its keys send nothing in this release ([EMERGENCY](#emergency)) |
| Transmit protections | PC-tested | 5 W at most on the battery, less when hot, none when too hot or on a bad supply, and a time-out timer ([What else protects the transmitter](#what-else-protects-the-transmitter)) |
| Online update | PC-tested | Signed updates over Wi-Fi with a way back ([Online update](#online-update)) |

### What the first betas brought

From v0.5.0-beta.1 to v0.6.0-beta.0. "Works" means it ran on a radio;
"beta" means it ran on a radio but needs more testing; "page checked" means
the page opened and answered on a radio but the feature has not been used
for real; "coming" meant it was in that release but only tested on a PC.

| What | State | In short |
|---|---|---|
| Transmit switch and Max TX Power | Works (bench) | Checked into a dummy load: keying refused while OFF, OFF ends a transmission within a few milliseconds, the Max TX Power ceiling holds RF POWER ([Safety first](#2-safety-first)) |
| Full power (10 W) | Beta | Bruce's decision for this release (2026-12-24): the 10 % hold is gone and Max TX Power starts at 100 %. Full-power runs on the bench into a dummy load (2026-12-23) reached 4-11 W by band; known open points are listed in [Bench results](#bench-results-for-this-release) |
| Repeater duplex and Auto Repeater | Works (bench) | DUP-/DUP+ with the band's offset, set by itself from the US band plan; out-of-band inputs refused ([FM repeaters](#fm-repeaters-duplex-tones-split-and-busy-lockout)) |
| dTX (XIT) and SPLIT | Works (bench) | Transmit offset and split, checked on the tinySA; RIT moves only the receiver |
| DSB transmit | Works (bench) | Both sidebands equal, carrier 51 dB down, refused near a band edge ([DSB and ISB](#dsb-and-isb-receive)) |
| FM pre-emphasis and mic high-pass | Works (bench) | 750 us pre-emphasis; occupied width 16.5 kHz at full clip |
| CTCSS / DCS encode, tone squelch, 1750 Hz burst, tone scan | Beta | Built and host-tested; on 2026-12-31 a 2 m repeater that needs a CTCSS tone opened to it (update 9). DCS, tone squelch, the burst and tone scan are not checked on the air yet |
| Busy channel lockout, VOX, D-STAR TX message | Beta | Built and host-tested; bench check with a second radio and a microphone still to do |
| FPGA choice (SET > Function > FPGA) | Works (receive) | Stock's or ShackBox's own FPGA (shown as Open705) for the next start. Ours, `FPGATEST.BIN`, is built from VA3BPF's Open705 design with our fixes; it is the default when the file is on the card. VA3BPF's original is on the card as a spare, `FPGA\VA3BPF.BIN`, for comparison. The release's own file transmits without a question; any other `FPGATEST.BIN` is refused unless allowed |
| KEYER | Beta | SEND has keyed CW into a dummy load on the radio. SEND at 6 to 48 WPM and the refusal reason on the page: fixed, radio check pending ([KEYER](#keyer)) |
| PTT Lock | Beta | OFF at every start now. Transmit OFF still holds the microphone back |
| Start-up and page fixes | Works | The DSP and 2 m / 70 cm receive start after a full power-off; AIS and NAVTEX no longer restart the radio's software; APRS's return key goes back to its menu page; the AF knob works on the MENU and SET pages; big program files stream to the card over USB; a bare `tx` on the USB console no longer restarts the radio's software |
| USB console `fpga stock` | Works | Refused at once, with a pointer to SET > Function > FPGA and a restart (it used to freeze the receiver). Checked on the radio 2026-12-22 |
| POTA two-fers, P2P, park names | Tested on the radio | Two-fer, park names line, P2P, and LOG (counted, written, dupe marked) on the radio 2026-12-22. SPOT: not yet ([POTA](#pota)) |
| MEMORY > CHIRP import | Tested on the radio | A made-up 4-channel file imported and written on the radio 2026-12-22. A file from a real CHIRP: not yet ([MEMORY > CHIRP](#memory--chirp)) |
| Hotspot (MENU > DV > DV GW) | Page checked | SETUP's network and RF pages open, RF TX and RELAY off until you turn them on. No network linked from a radio yet ([DV GW](#dv-gw-hotspot)) |
| Scanner groups, codes, AUTO, cellular block | Coming | `SCANNER.CSV` groups and times, a CODE column, AUTO channels. Receive only ([SCAN > SCANNER](#scan--scanner)) |
| Morse trainer (CW > MORSE) | Coming | Generator, echo trainer, Koch lessons, a game and a BOOK view. Speaker only, never keys ([MORSE](#morse)) |
| PRESETS page | Simulator-tested | One touch sets frequency, mode and filter and opens that page; edit the list on the radio (NEW/EDIT/DELETE, nearest repeaters); it never touches transmit or power ([PRESETS](#presets)) |
| WEATHER | Coming | Fetches over Wi-Fi while it is open; not yet checked on a radio ([WEATHER](#weather)) |
| PSKReporter spotting | Coming | OFF by default. Reports what your decoders hear to the public PSKReporter map, over Wi-Fi ([PSKReporter](#pskreporter)) |
| Holiday Morse greeting | Coming | On 24 and 25 December (local date), "HAPPY HOLIDAYS DE" and your call in Morse at switch-on, through the speaker only. It never keys the radio |
| Transmit band plans by country | Coming | US, Japan, UK, EU and a narrowest plan, picked from the radio's own code ([Band and legal notes](#band-and-legal-notes)) |
| MULTI: MONITOR and TPF | Yes | A touch turns MONITOR (the transmit monitor, heard while transmitting) ON or OFF and MULTI sets its level; RTTY's TPF is the twin-peak filter. Both live (`dsp/mon.c`, `dsp/tpf.c`) |
| Web PTT | Coming | Not yet tried on a radio; leave it OFF ([Web PTT](#web-ptt)) |
| 4 m (70 MHz) | Coming | UK and European plans only, OFF by default, locked until bench-checked |
| Network Terminal mode (DV GW > TERM) | Coming | Talk to a linked D-STAR, DMR, YSF or M17 network on the radio's own microphone; the radio never keys on the air. TERM on, Transmit ON, a 3-minute talk limit ([Network Terminal mode](#network-terminal-mode)) |
| NET VOICE (MENU > DV > NET VOICE) | PC-tested | One place to pick a voice network and room, listen, and see who is talking; saved rooms on the card. A front door over DV GW and Network Terminal; no network of its own, no transmit key ([NET VOICE](#net-voice)) |
| Phone keyboard (`/kbd`) | Coming | Type into the field open on the radio from a phone or computer on the same Wi-Fi. Not yet tried from a phone ([Phone keyboard](#phone-keyboard)) |
| Bluetooth SEARCH and PAIR | Beta | Find and pair a new device from ShackBox. On a radio a keyboard was found and paired (the module cannot connect to it: use the phone keyboard); a new headset not yet tried ([SET > Bluetooth Set](#set--bluetooth-set)) |
| Wi-Fi console password | Coming | The web pages and the network console (port 7050) stay closed until `CONSOLE_PASSWORD` is set; `md` works over USB only ([Console password](#console-password)) |
| FreeDV | Beta, receive | Its own app, MENU > DV > FREEDV (`APPS\FREEDV.BIN`): 700D, 700E, 1600. On the radio it starts, runs and comes back; no signal decoded off the air yet. Transmit is open but not checked on a radio |

---

## 2. Safety first

> **Nothing transmits until you turn transmit on.** Transmit is
> **OFF** until you turn it on yourself, on the radio; then it stays as you
> left it. When you turn it on, the radio can send its full 10 W: check each new feature into a dummy
> load first.

### The transmit switch: SET > Function > Transmit

- **Transmit** is the master switch. It is **OFF** on a new
  install, after a settings reset, after an update from an older version,
  and when one of the two settings files on the card is damaged or missing,
  or there is no card. Only
  you can turn it ON, on the radio itself: MENU > SET > Function >
  Transmit, touch the row so it reads ON. From then on the radio remembers
  it, ON or OFF, over a power-off and a restart. Max TX Power is kept too.
  The setting is on the SD card: move the card to another IC-705 with
  ShackBox and it is ON there too. Turn Transmit OFF before you lend or swap a card.
- **Nothing starts to transmit by itself after a power-on**, whatever you
  left ON. Everything automatic or remote (FT8 and the other digital modes,
  beacons, the digipeater, the BBS, the hotspot, Web PTT, PC TX, VOX) is off
  and must be started again. **The exception is the console's `tx on`**: with
  Transmit left ON it works right after a start. Turn Transmit OFF when you
  leave the radio if you do not want that.
- **A PTT, a microphone key or a Morse key held while the radio starts**
  keys nothing: let go and press again.
- While it is OFF, nothing keys the radio: not the microphone's PTT, not a
  Bluetooth headset's PTT, not the web page, not FT8, CW, RTTY or any other
  feature. The screen says "transmit is off (SET > Function)" instead.
- Turning it OFF during a transmission ends the transmission.
- The switch is checked inside the transmit code itself, not only in the
  menu, so no page can get around it. Nothing you import or a PC sends
  (CHIRP files, CI-V, the web page) can turn it on.

### Max transmit power: SET > Function > Max TX Power (DC)

- A ceiling, in percent, that no feature and no knob can go above, RF
  POWER included; only the SWR sweep has its own (below).
- It starts at **100 %** (full power, the radio's 10 W) on a new install
  or after a settings reset (Bruce's decision, 2026-12-24). A value you set
  before is kept: if you had 1 % from an earlier beta, step it up yourself.
- Touch the row to step it: 1, 2, 5, 10, 25, 50, 100 % and round again.
  For a first test on the bench, set 1 %: just enough for an SDR to hear
  the signal and check it.
- Earlier betas held every transmission to 10 %; this release does not.
  Power by band is not yet exact (see
  [Bench results](#bench-results-for-this-release)): the radio's Po meter
  reads high at low power, 160 m gives a little over 10 W, 80 m and 12 m
  give less.
- **RF POWER** (MULTI) stays as you set it when you unplug the DC: while the
  radio sends less, the popup says so beside it ("50% max").
- **The SWR sweep** uses its own 5 %, whatever these two rows say, a lower
  1 % too. The heat, supply voltage and SWR protections below hold for it
  as for everything else.
- **Max TX Power (Batt)**, the row below, is the same for when the radio is
  not on external DC: 1, 2, 5, 10, 25, 50 %. 50 % is 5 W and the most there
  is on the battery. The lower of the two rows holds there. While something
  holds the power lower than a row says, the row shows it: `100% (50% max)`.
- Keep your bench SDR far enough away, or attenuated, that its front end is
  not overloaded.

### PTT Lock: SET > Function > PTT Lock

While PTT Lock is on, the microphone, Bluetooth PTT and the key jack
(BK-IN, the paddle) key nothing. It is
never saved: it is **OFF at every start**, and Transmit OFF and Max TX
Power still hold the microphone back. If it reads ON, turn it off at SET >
Function > PTT Lock when you mean to transmit with the microphone.

### VOX: the VOX key

**Status: built and tested on a computer (2026-12-23), in this release;
not yet tried with a microphone on the bench.** VOX keys the radio when you talk into the hand microphone,
and lets go when you stop. It needs ShackBox's own DSP program
(DSPPROG.BIN), which measures the microphone and the speaker for it.

- Press **VOX** to turn it on or off. It turns on only with Transmit ON,
  in LSB, USB, AM or FM, and not while a data page (FT8, RTTY, ...) is
  sending; otherwise the screen says why ("VOX: voice modes only").
- While it is on, **VOX** shows in amber on the status bar, after the
  battery and power icons.
- It is **OFF at every start** and never saved on. It also turns itself
  off, and the screen says why, when: Transmit is turned OFF; you change to
  a mode VOX may not key in; a transmission is refused; a transmission is
  cut (the time-out timer, the SWR trip, the PA protection and the rest);
  or the DSP stops sending its levels for a quarter of a second. Turn it
  on again when you mean to.
- The time-out timer (SET > Function > Time-Out Timer) ends a VOX
  transmission as it ends a held PTT. PTT Lock holds VOX back too. Max TX
  Power holds it to the same ceiling as everything else.
- **SET > Function > VOX Gain** (0..100 %, default 50): how quiet your
  voice may be and still key. Each press steps 10 %. At 50 % the microphone
  must reach about -30 dB of full scale.
- **SET > Function > Anti VOX** (0..100 %, default 50): keeps the
  speaker's sound from keying the radio. Your voice must be this much
  louder at the microphone than the speaker's sound; 0 % turns it off.
- **SET > Function > VOX Delay** (0.0..2.0 s, default 0.2): how long a
  pause may be before the transmission ends.

These levels have not been set against a real microphone yet: check on the
bench (dummy load, 1 %) that normal speech keys it, that the room's noise
and the speaker do not, and that it lets go after the delay.

### TX Delay, for an external amplifier: SET > Function > TX Delay

**Status: built and tested on a computer only. Do not connect an amplifier
yet:** we have not proven which of the radio's transmit lines the SEND socket
follows, so check it on an oscilloscope first (into a dummy load, without
the amplifier): the socket must switch before the RF starts, and the RF must
stop before it switches back.

An amplifier's relay needs time to switch over. If RF reaches it before,
its contacts burn. TX Delay makes the radio switch its transmit lines first
and wait 10, 15, 20, 25 or 30 ms before it sends anything. There is a row for
each of **HF, 50, 70, 144 and 430** MHz; the band you transmit on decides.
They are all **OFF** on a new install. Touch a row to step it.

- Everything starts later by that time. The CW keyer, the digital voice
  modes, FT8 and the others start after it, and nothing of theirs is cut
  off. In voice, begin to speak a moment after you press the PTT, as always.
- **With a straight key, or the dash side of a bug, the first dot or dash is
  cut short by the delay**, each time the radio goes to transmit: there your
  hand sets the length. Hold the first one longer, or set a longer BK-IN
  delay so that the radio stays in transmit between words.
- With BK-IN, each time the radio goes back to transmit there is a new
  delay before the first dot or dash.
- The delay counts as transmitting for the time-out timer: no transmission
  gets longer.
- Going back to beta.4 or before: put every TX Delay row to OFF first. With
  one on, the older version cannot read the settings and starts with its
  own defaults, Transmit OFF.

### What else protects the transmitter

These hold for every transmission, whatever page started it:

- **SWR trip.** Over 3:1 the drive folds back to minimum for the rest of
  the transmission; over 5:1 the transmitter is cut and stays off
  (latched) until you clear it at SET > Function > TX Protection.
- **Heat.** The final amplifier (PA) has a temperature sensor. Hot, the
  power goes to minimum. Too hot, or the sensor broken, or not read for 5
  seconds, transmit goes off: "PA temperature", "PA temperature sensor" or
  "PA temperature not read". It comes back by itself once the amplifier has
  cooled well down or is read again; TX Protection cannot clear it. MENU >
  METER shows the reading as TEMP. It is the sensor's own number, not
  degrees: about 90 when cool. The marks are at 531 (minimum power) and 598
  (off), and it must fall under 371 to be free again. A radio that is still
  warm (371 or more) when it starts, or when you open or leave a card app,
  sends at minimum power until it is under 371.
- **Battery or external DC.** 10 W only on external DC. On the battery, on
  USB power, or when the radio cannot tell, 5 W at most. Pull the DC plug
  while you transmit and the power drops at once; plug it in and the full
  power is back at your next transmission.
- **Low supply voltage.** As on the stock radio, the power goes down as the
  voltage under load falls: full power needs about 13 V, near 12 V you get
  about 8 W or less, and when it is too low the radio does not transmit ("supply
  voltage too low"). A battery so flat that it gives way three times in one
  transmission ends it. The exact voltages are set in each radio at the
  factory; the USB console's `tx st` shows yours.
- **High supply voltage.** From 15.9 V the radio does not transmit ("supply
  voltage too high"), and a transmission ends after about a third of a
  second. It comes back by itself under 15.5 V. This protects against a wrong
  or faulty supply only while the radio still works: never connect more than
  the 13.8 V DC (15.9 V at most) the radio is made for. Not yet checked
  against a voltmeter on the radio.
- **PA protection** (from Open705): too much reflected power or PA current
  folds the drive back, or ends the transmission.
- **Time-out timer.** 3 minutes by default (1 to 30 minutes at SET >
  Function > Time-Out Timer; it cannot be turned off). After it has ended a
  transmission, let go of the PTT for a second before you press it again. A
  PTT pressed again within a second of letting go goes on with the same
  time, also when VOX or the key sent in between; the pauses of CW and VOX
  do not add up.
- **Watchdogs.** If the radio's task stops while keyed, the transmitter is
  turned off within about 0.4 s. Automatic sources (FT8, the keyer, RTTY,
  the web page) have their own limits on key-down time and on how many
  times they may key without you touching the radio.
- **Band plan.** Transmit is refused unless the signal lies inside an
  amateur band the IC-705 can use (SET > Function > TX Band Plan). Between
  200 and 400 MHz the radio receives only. Which plan applies depends on
  the radio (see [Band and legal notes](#band-and-legal-notes)). With the
  US plan, voice, pictures and data are each also kept to their own parts
  of a band (the same notes).
- **Receive-only pages.** While pages such as POCSAG, AIS, dPMR or ISB
  receive are open, every keying is refused ("TX refused: a receive-only
  page is open", or "mode is receive only (ISB)"). DSB transmits DSB, voice
  only ("DSB/ISB: voice only (data in SSB)" for the data modes).
- **Another FPGA design than this release's.** Stock's FPGA and the
  release's own `FPGATEST.BIN` (known by its SHA-256) transmit. On any
  other `FPGATEST.BIN` the status bar says TEST FPGA and every keying is
  refused. (SET > Function > TX on Test FPGA can allow it until the next
  start, for a bench test into a dummy load only. Never on the air.)

### Bench first

Anything new goes on the air only after you have checked it on the bench:
low power (Max TX Power 1 %), a **dummy load**, and an SDR or analyser
watching the signal's deviation, bandwidth and spurs. If you do transmit,
you are the control operator and responsible for a clean, legal signal (in
the US, FCC Part 97).

### Bench results for this release

Measured on the developer's IC-705 with a 50 dB attenuator as the load and
a tinySA Ultra (December 23-24, 2026), on ShackBox's fixed2 FPGA unless
noted. "Pass" means it did what this manual says.

**Morning of December 24 (1 %, about 0.25 W):**

| Check | Result |
|---|---|
| Duplex, 146.940 FM with Auto Repeater | Pass: transmitted on 146.340 (DUP- 600 kHz), receiver back on 146.940 |
| Duplex out of band, 147.990 DUP+ | Pass: refused ("TX 148.590000 MHz outside the band plan"), no RF |
| 70 cm duplex, 444.100 | Pass: transmitted on 449.100 (DUP+ 5 MHz) |
| Synthesizer timing on duplex | Pass: no "LO not on in time" refusal |
| CTCSS 100.0 Hz encode | Tone present (the carrier spread as expected); the lines are too close for the tinySA to resolve. A repeater decoded our tone on the air on 2026-12-31 |
| DSB, 14.200, 1 kHz tone | Pass: both sidebands -41.5 dBm (equal), carrier 51.5 dB down; refused at 14.348 (the upper side would pass the band edge) |
| FM pre-emphasis, 146.520 | Pass: 2600 Hz full-scale clip 16.5 kHz wide at -26 dB (17.5 kHz before) |
| dTX +1.00 kHz, 14.200 USB | Pass: transmitted on 14.201 |
| SPLIT, dial 14.200, split 14.210 | Pass: transmitted on 14.210 |
| RIT +1.00 kHz alone | Pass: transmitted on 14.200 (RIT moves only the receiver) |
| D-STAR voice with a real AMBE chip (no RF) | Pass for receive: a real radio's D-STAR plays at the right level; ShackBox's D-STAR plays 3-4 dB loud on a real radio |

**Not yet checked on the bench:** DCS, tone squelch with a second radio,
the 1750 Hz burst, tone scan, busy lockout, VOX with a microphone, the
D-STAR TX message on a D-STAR receiver.

**Evening of December 23 (1 % on every band, then full power):** transmit
on every band from 160 m to 70 cm keyed and ended on time, SWR 1.0 into the
load, harmonics within limits at 1 %. Full power by band (the true output,
from the tinySA and the measured attenuator loss, on a 12 V supply):

| Band | Power at Max TX Power 100 % |
|---|---|
| 160 m | 11.1 W (a little over 10 W) |
| 80 m | 5.5 W |
| 40 m, 30 m | 7.6 W |
| 20 m, 17 m | 6.7 W |
| 15 m, 10 m | 7.5 W |
| 12 m | 4.2 W |
| 6 m | 7.4 W |
| 2 m | 6.4 W |

The radio is rated 10 W at 13.8 V, and the tinySA reads within about 2 dB
at these levels, so these are approximate. Open: the radio's Po meter reads
about twice the true power at low power; 160 m runs a little over 10 W;
80 m and 12 m run low; the 70 cm second harmonic (-52 dBc) is to be
measured again on a UHF-rated load. A calibration session follows.

### Turning transmit on (at your own risk)

> **Read this first.** ShackBox is beta test firmware. It is provided as
> is, with no warranty (MIT licence). **You transmit at your own risk.**
> You need an amateur licence, and you must keep to your country's bands
> and power limits. You are the control operator and responsible for your
> signal. This release allows full power (10 W). Power by band is not yet
> calibrated: see [Bench results](#bench-results-for-this-release).

**Before you go on the air**

- Transmit first into a **dummy load**, at the lowest power: set Max TX
  Power to 1 % (it starts at 100 % on a new install).
- Watch the signal with an SDR or a spectrum analyser: deviation,
  bandwidth and spurs. Keep it attenuated, or far enough away, that its
  front end is not overloaded.
- Never leave the radio transmitting unattended.

**How to turn it on**

1. MENU > SET > Function > **Transmit**: touch the row so it reads ON.
2. SET > Function > **PTT Lock** is OFF at every start. If it reads ON,
   touch it to OFF to use the microphone's or a Bluetooth headset's PTT.
3. SET > Function > **Max TX Power** starts at 100 % (full power) on a
   new install; a value you saved before is kept. It is a ceiling for
   every feature and for the RF POWER knob. Touch the row to step it: 1,
   2, 5, 10, 25, 50, 100 %, then round to 1 % again.
4. **The FPGA**: stock's and this release's Open705 design both transmit.
   Only with another `FPGATEST.BIN` (the status bar says TEST FPGA) is
   transmit refused. (SET > Function > **TX on Test FPGA** can allow it
   until the next start, with a confirm, for a dummy-load test only.)

Transmit stays ON, over a power-off too, until you turn it OFF. Turn it OFF
when you leave the radio to others, or when you are done. Max TX Power is
kept. (Turned ON from the USB console's `ui touch`, with no hand on the
radio, it is OFF again at the next start.)

> **All transmit features are open in this release.** Earlier betas kept
> many of them locked whatever the switch said: FT8 and the other digital
> modes' transmit, the BBS, the APRS beacon and digipeater, the SWR sweep,
> DTMF SEND, SSTV send, VOICE MEM's SEND, Web PTT, PC TX, FreeDV and the
> hotspot's RF transmit. Now **Transmit ON is enough** for them, up to Max
> TX Power, which starts at 100 %. **Most have never been measured on a
> radio.** Try each one first at 1 % into a dummy load, and watch it on an
> analyser. Features that send by themselves (beacons, digipeater, BBS,
> D-STAR auto reply, hotspot RF TX) stay off until you turn them on.

Still refused, always: outside the band plan, on 4 m (70 MHz), after an
SWR trip, and on another FPGA design than the release's unless you allow it. Sending a D-STAR
PICTURE is still shut (see PICTURE): it has not been checked on the bench.

To shut one again until the next start, use the USB console, for example
`gen_tx lock ft8`, `hotspot lock` or `netterm lock`.

What has been checked on the bench (into a dummy load, December 2026):
keying is refused while Transmit is OFF; turning it OFF during a
transmission ends it within a few milliseconds; the Max TX Power ceiling
holds RF POWER; transmissions end on time; the KEYER's SEND keyed CW; and
the signal itself on a tinySA (see
[Bench results](#bench-results-for-this-release)).

**What still protects you while it is ON**

- **Band plan:** keying is refused outside an amateur band the IC-705 can
  use (SET > Function > TX Band Plan). See
  [Band and legal notes](#band-and-legal-notes) for radios outside the US.
- **SWR trip:** over 3:1 the drive folds back to minimum for the rest of
  the transmission; over 5:1 the transmitter is cut and stays off until
  you let go of the PTT and clear it at SET > Function > TX Protection.
- **PA protection** (Open705's): reflected power over 1 W folds the drive
  back (over 2 W it is halved at once); PA current over 2.6 A folds it
  back, over 3.2 A ends the transmission.
- **Time-out timer:** 3 minutes by default (1 to 30 minutes at SET >
  Function > Time-Out Timer).
- **Heartbeat:** if the radio's task stops while keyed, the transmitter
  is off within about 0.4 s.
- **Automatic sources** (FT8, the CW keyer, RTTY, the web page's PTT)
  have their own limits on key-down time and key-ups an hour. No touch on
  the radio is needed to keep transmitting
  (`firmware/docs/TX_WATCHDOG.md`).
- When a keying is refused, the screen says why: for example "transmit is
  off (SET > Function)", "PTT Lock is on", "high SWR (latched)", "outside
  the amateur band" or "test FPGA, not allowed yet".

**Turning it off again**

SET > Function > Transmit: touch the row so it reads OFF. Turning it off
during a transmission ends the transmission. For bench work, step Max TX
Power round to 1 % again.

If anything looks wrong (the power, spurs, a refusal you did not expect,
a transmission that did not stop), turn Transmit OFF and report it with
the **Beta bug report** form:
<https://github.com/bwattendorf/ShackBox/issues/new?template=beta-bug.yml>.

### Band and legal notes

- **US License Class.** With the US plan, SET > Function > US License Class
  takes Technician, General, Advanced or Extra, by hand on the radio.
  Transmit then keeps to that class's segments ("not in your license
  class"). A Technician gets CW only on 80, 40 and 15 m, CW and data on
  28.0-28.3 MHz, SSB voice on 28.3-28.5 MHz, and everything from 6 m up.
  OFF, the default, checks no class. With a class set, voice, pictures
  and data must be inside that class's segments and inside the US plan's
  own parts for them (the next note): a General's voice on 20 m is
  14.225-14.350 MHz. It checks nothing with a transverter on. New,
  and not yet tried on a radio. It is a reading of 47 CFR 97.301 and
  97.307(f), not legal advice.
- **US plan: voice, pictures and data each in their own part of a band.**
  With the US plan, ShackBox looks at what is about to be sent, not only
  at the band. The sideband does not decide it: FT8 is sent in USB and is
  data; the microphone in USB is voice.

  | Band | RTTY and data (MHz) | Voice and pictures (MHz) |
  |---|---|---|
  | 160 m | 1.800-2.000 | 1.800-2.000 |
  | 80 m | 3.500-3.600 | 3.600-4.000 |
  | 40 m | 7.000-7.125 | 7.125-7.300 |
  | 30 m | 10.100-10.150 | none |
  | 20 m | 14.000-14.150 | 14.150-14.350 |
  | 17 m | 18.068-18.110 | 18.110-18.168 |
  | 15 m | 21.000-21.200 | 21.200-21.450 |
  | 12 m | 24.890-24.930 | 24.930-24.990 |
  | 10 m | 28.000-28.300 | 28.300-29.700 |
  | 6 m | 50.100-54.000 | 50.100-54.000 |
  | 2 m | 144.100-148.000 | 144.100-148.000 |
  | 70 cm | the whole band | the whole band |

  - **Voice** is the hand microphone, a Bluetooth headset, VOX, the web
    page's microphone, a voice memory, DTMF, and the digital voice modes
    (D-STAR, DMR, Fusion, P25, NXDN, M17, FreeDV, the hotspot). Outside the
    right-hand column it is refused: "voice is not allowed here: CW or data
    only".
  - **Pictures** (SSTV) go where voice goes: "pictures are not allowed
    here: CW or data only".
  - **Data** is FT8, FT4, JT65, WSPR, JS8, RTTY, PSK, Olivia, ARDOP, XARA,
    packet and APRS, the BBS, the digipeater and the beacons. Outside the
    middle column it is refused: "data is not allowed here: CW or voice
    only". So FT8 is refused at 14.200 MHz, and packet on 10 m above
    28.3 MHz.
  - **CW** may be sent anywhere in a band, as before. On 50.0-50.1 and
    144.0-144.1 MHz nothing else may key: "only CW is allowed here".
  - Hellschreiber (both kinds) is allowed in either column: the rules count
    a narrow facsimile signal as data and any facsimile as a picture. A
    D-STAR picture goes where D-STAR voice may: it counts as a picture
    with voice, not as data.
  - **The whole signal must fit.** On HF, SSB and the data modes sent in
    SSB must stay 3 kHz from the end of their part, whichever sideband,
    until the HF sideband has been checked on a radio: the lowest voice
    dial on 20 m is 14.153 MHz, and FT8's highest is 14.147 MHz. AM needs
    5 kHz, FM and the digital voice modes 8 kHz, the RTTY mode 1 kHz.
  - **40 m, 7.075-7.100 MHz:** the rules allow voice and pictures there
    only to stations west of 130 degrees West or south of 20 degrees North
    (Alaska, Hawaii, the Pacific and Caribbean islands; 97.307(f)(11)). The
    radio does not know where it is for this, so voice is refused there
    for everyone. A build switch (`TX_GUARD_40M_PHONE_7075`) opens it.
  - **What it cannot judge, and leaves to you.** When the sound comes from
    a PC, the radio cannot tell speech from a data program. So these are
    checked against the band and your class only, as before, and **you**
    keep them in the right part of the band: the PTT with SET > Function >
    MOD Input at USB (the microphone's PTT or the PC's, in SSB, AM and
    FM) and PACKET > PC TX. This is on purpose: refusing them would stop
    WSJT-X and the like on a PC. The USB console's `tx on` is not judged
    either: it is the bench's command and sends the microphone, so keep
    it where voice may go.
  - Nothing of this is checked with a transverter on, on 60 m and 630 m
    (as before), or with any other plan: Canada, Japan, the UK, the EU and
    Narrowest behave as they did.
  - Where the microphone's PTT would be refused this way, the TX mark at
    the top left of the screen is grey, as it is outside a band.

  Status: PC-tested, radio check pending. It is a programmer's reading of
  47 CFR 97.305(c), 97.301 and 97.307(f) as they stood on 2027-01-01 (last
  amended 2026-01-14), not legal advice.
- **Transmit band plans by country.** ShackBox has six transmit plans:
  **US**, **Canada**, **Japan**, **UK**, **EU (CEPT)** and **Narrowest** (only what
  the US, UK and EU plans and Icom's narrowest one all allow). At start it reads the radio's own
  destination code. A Japanese (J) radio gets Japan's plan, locked. An
  export (E) radio whose code is known gets that country's plan; so far
  one US code and one from Spain (EU plan) are known. **Any other radio starts on the Narrowest
  plan until you choose your country:** SET > Function > TX Band Plan, with
  Transmit OFF, by hand on the radio. Pick US, Canada, UK or EU and answer
  YES to "is this the country of your amateur licence?". A radio whose region cannot be read at all transmits nothing.
  On a radio whose code is known, the same row offers the plans within the
  radio's own (a US radio: US and Canada), so a narrower one can be taken
  back. Any plan can be chosen from the USB console too,
  with Transmit OFF (`tx region us`, `ca`, `uk`, `eu` or `jp`). Canada's
  plan has the US plan's band edges (RBR-4, July 2022) without its 630 m
  switch, and 60 m, which is still locked (below); no other plan has 60 m.
  Whatever the plan, **keep to your own licence**: apart from US License Class
  above, the plans do not know your licence class. The plan you choose is kept for the next start. Status:
  PC-tested, radio check pending.
  **Own a European, UK or other non-US IC-705?** Help it get its own plan:
  take a photo of SET > Others (the Region line has the code), or run
  `python ic705_update.py --cmd region` (firmware/tools) with the
  radio on USB (it only reads), and send the code
   with GitHub's "Region code" issue form. Do not send the "EEPROM
  tag" line or your serial number. Maintainers turn the two lines into a
  table entry with `tools/region_code_line.py`.
- **60 m (5.3 MHz), Canada's plan only.** **Locked** until it has been
  checked on the bench ("60 m: not bench-checked yet"): no radio transmits
  there yet. Receiving works. When it opens, it follows Canada's rule (RBR-4,
  Issue 3): 5351.5-5366.5 kHz, tuned freely, and four channels with their
  centre on 5332, 5348, 5373 and 5405 kHz; SSB voice, CW and data, at most
  2.8 kHz wide. The **whole signal** must be inside, not only the dial:

  | | In 5351.5-5366.5 kHz, dial | On the channels, dial |
  |---|---|---|
  | USB voice | 5351.5 to 5363.6 | 5330.5, 5346.5, 5371.5, 5403.5 |
  | LSB voice | 5354.4 to 5366.5 | 5333.5, 5349.5, 5374.5, 5406.5 |
  | FT8 and other data, USB | 5351.5 to 5363.7 (FT8: 5357) | 5330.6, 5346.6, 5371.6, 5403.6 |
  | WSPR | 5351.5 to 5364.8 (TUNE: 5364.7) | 5330.6 to 5331.7 and so on |
  | CW | 5352.5 to 5365.5 | 5332, 5348, 5373, 5405 |

  Refused there: AM, FM, digital voice, SSTV, Hell, RTTY, and SSB with TX
  Bandwidth at WIDE, 4 or 5 kHz. The limit is 100 W ERP, which this radio's
  10 W reaches only with an amplifier or a beam: that, your certificate (not
  Basic alone), and giving way to the band's other services are up to you.
- **4 m (70 MHz).** Not a US amateur band, so never on a radio with the US
  plan. With the UK or European plan there is **SET > Function > 4 m
  Transmit**, OFF by default, with a warning first: not every country allows
  4 m, many only part of it or less power, so keep to your own licence. It is
  still **locked** for everybody until it has been checked on the bench ("4 m:
  not bench-checked yet").
- **Online services send data about you.** PSKReporter spotting sends
  your call and a 4-character grid square to a public website, but only
  if you turn it ON (it starts OFF; see [PSKReporter](#pskreporter)). The
  WEATHER app, while it is open with Wi-Fi joined, sends your position to
  the US National Weather Service.
- **Automatic control (BBS, digipeater).** A packet mailbox that answers
  calls unattended runs under automatic control (FCC 97.221 in the US),
  which is allowed only on certain bands and sub-bands. ShackBox's BBS answers only after you turn it on and Transmit is ON, and it refuses any frequency outside its band list, which by default allows 6 m and up
  only. The ShackBox library's `docs/PART97.md` is a programmer's reading
  of the rule, not legal advice: read the rule yourself.
- **Scanner and airband listening.** Laws on listening differ by country
  and by US state. Some states restrict scanners in vehicles (often with an
  amateur licence exemption); some countries forbid listening to public
  safety radio, or passing on what you hear. **Listening to ACARS
  (aircraft data) is an offence in the UK and in Germany without
  authority**, and Japan forbids divulging or using what is heard. Paging
  (POCSAG) other than amateur paging is restricted in many countries. You
  are responsible for how you use these pages.
- **US cellular frequencies.** Any receive range that is ever opened beyond
  the radio's bands must block the US cellular segments (824-849 and
  869-894 MHz). This release receives about 30-200 MHz and 400-470 MHz above
  HF; it does not reach 700/800 MHz at all.
- **Encrypted traffic is never decrypted.** The scanner shows "ENCRYPTED:
  skipped" and moves on. A DMR call can be heard as noise until it has said
  that it is encrypted (see "DMR networks").
- **DTMF home control is not secure.** DTMF digits go over the air in the
  clear: never use the HOME page for locks, doors, alarms or anything that
  must stay safe.

---

## 3. Installing and updating

This chapter is a short version of the full guide, `docs/INSTALL.md` in the
ShackBox repository. Read that guide once before you start.

### What you need

- An IC-705 with a full battery or a steady DC supply.
- A **microSD card of 32 GB or less, formatted FAT32.** Cards over 32 GB
  usually come as exFAT, which the radio cannot boot from. The simplest way
  is to format the card in the radio under Icom's firmware: MENU > SET >
  SD Card > Format (this erases the card).
- A computer with **Python 3.8 or newer** from
  <https://www.python.org/downloads/> (for `shackbox-setup` and the update
  tool; on Windows tick "Add python.exe to PATH"), or Chrome or Edge for
  the web installer.
- **Icom's official firmware package** for your radio, downloaded from
  Icom: `705E140.dat` (1.40). Check your radio's version under Icom's
  firmware: MENU > SET > Others > Information > Version.
- The ShackBox card files: the v0.6.0-beta.0 release zip (or the web
  installer, below).

**Check what you downloaded.** The Downloads section of
<https://shackbox.app/#get> gives the SHA-256 of the zip and of each
Windows tool, and `SHA256SUMS.txt` in the zip lists every file. Compare:

- Windows, Command Prompt: `certutil -hashfile ShackBox-VERSION.zip SHA256`
- Windows, PowerShell: `Get-FileHash ShackBox-VERSION.zip -Algorithm SHA256`
- macOS: `shasum -a 256 ShackBox-VERSION.zip`; Linux: `sha256sum ShackBox-VERSION.zip`

If they differ, download it again.

### Back up first

Do this before anything else (`docs/BACKUP.md` has the details):

1. **Icom's settings:** under Icom's firmware, MENU > SET > SD Card > Save
   Setting. Copy the saved file to your computer.
2. **A full chip backup, if you can.** The ic705-backup-firmware tool
   (Curium-3391) reads every chip to the card and writes nothing, but at the
   time of writing it supports Japanese radios only.
3. **Your EEPROMs (calibration).** ShackBox copies both EEPROMs to the card
   by itself at its first start (`EEPR705.BIN`, `EEPR706.BIN`), and adds a
   dated copy when a chip changes (at most once a week). After the first
   start you can also read them over USB with `tools/eeprom_backup.py`
   (on Windows, `ShackBox-EEPROM-Backup.bat` in the release zip). Both
   were checked on a real radio (2026-12-16) and gave the same bytes. The
   backup is private to your radio: never share it.
4. **ShackBox's own files:** copy the card's `\IC-705` and `\SHACKBOX`
   folders to your computer before every update.

Keep backups off the card, in two places, and never post them anywhere:
they hold your radio's own calibration.

### Making the card

There are two ways. Both build the one file that comes from Icom's
package, the hook package `705SDB40.dat`, on your own computer, from your
own copy. ShackBox never ships an Icom file. `FPGA.BIN` is no longer made
or needed: the card carries ShackBox's own FPGA (`FPGATEST.BIN`, from VA3BPF's MIT
design), and stock's FPGA is loaded from the radio's own memory when you
choose it (see [Choosing the FPGA](#choosing-the-fpga)).

- **shackbox-setup** (in the release zip). On Windows, double-click
  `ShackBox-Setup.bat` (it finds Python, runs the tool and keeps the
  window open; no admin rights, nothing downloaded), or run
  `ShackBox-Setup.bat --package 705E140.dat --card E:\` or
  `py -3 shackbox-setup.py --package 705E140.dat --card E:\` (your card's
  drive). `README-WINDOWS.txt` in the zip explains the three launchers. On macOS or Linux, `python3 shackbox-setup.py --package
  705E140.dat --card /path/to/card`. `--gui` gives file pickers,
  `--dry-run` shows what it would do. It checks your package, makes the
  hook package, checks it again, checks the card (FAT32, size) and writes
  the card, asking before it replaces anything. It never touches your own
  files on the card (EEPROM backups, settings, `WIFI.TXT`, logs,
  recordings).
- **The web installer** (`https://shackbox.app/install/`). You pick your
  own `705E140.dat`; the page does everything inside your browser (nothing
  is uploaded) and gives you a zip, or writes the files straight to the card
  in Chrome or Edge. It lays out the same files as `shackbox-setup`.

`705SDB40.dat` contains Icom's code: it is for your radio only. Do not pass
it on. A `FPGA.BIN` you made with an older release can stay on the card
(it is used when you choose Stock); never pass it on either.

**The FPGA in this release.** `\IC-705\FPGATEST.BIN` is ShackBox's
**"fixed5"** build of VA3BPF's Open705 FPGA design (MIT), 334,962 bytes,
SHA-256 `30cca942ffe9130e79aa16b7bde6c0697637442d9c1a2e61fe381c67b72e20ec`.
Online update 8 brings it; update 7 had "fixed4" (334,140 bytes, SHA-256
`900e892532ba74b9a223672c534ee7c32782f4cba76d257f147eac1f37d26659`), and before that it was
"fixed2" (333,579 bytes, SHA-256
`32ef302512a9a48f152bff6956151a8b2de36223ab05cf54f911d240a879a13a`). The radio
still transmits on those two too. VA3BPF wrote the design.
ShackBox's changes: each transmit I sample is paired with the same frame's Q
(VA3BPF's original puts the opposite sideband only 14 to 34 dB down); since
fixed4 a disturbed frequency word no longer leaves the receiver deaf (#162),
and quiet sound on SSB goes out cleanly down to nothing, without a false
carrier (#218). fixed4 was measured at 1 % on eight bands and up to 100 % on
20 m and 2 m, into an attenuator. fixed5 changes only the receiver: no steady
tone at the CW pitch any more (#229). Its transmit had not been measured when update 8 came out: its transmit source is fixed4's, but it is a new build, so test into a dummy load first.
The source is on branch `fpga-fixed5` of the ShackBox
repository. With that file on the card it is the default, in receive and in
transmit; SET > Function > FPGA picks Stock or ShackBox for the next start,
and a saved Stock is kept.

The card also carries **VA3BPF's original** as a spare,
`\IC-705\FPGA\VA3BPF.BIN` (unchanged: the `FPGATEST.BIN` of Open705 v0.3.0,
the same in 0.4.0 to 0.6.0, 332,684 bytes, SHA-256
`64aeef0a5acb592c26932a5cd38c5859d08ac113ad4afdc9a50e7f5200005f65`). The
radio only ever loads `\IC-705\FPGATEST.BIN`. To compare, put the spare in
as `FPGATEST.BIN` and restart: over USB
`python3 tools/ic705_update.py IC-705/FPGA/VA3BPF.BIN=FPGATEST.BIN --restart`,
or copy it over `\IC-705\FPGATEST.BIN` with a card reader. To go back, do
the same with the release's `IC-705/FPGATEST.BIN` (fixed2).
Stock's `FPGA.BIN` is never shipped, and is not needed: stock's FPGA loads
from the radio's own memory.

### The hook (once)

1. A full battery or steady DC supply. Do not touch the radio, its power
   or the card while it updates.
2. Card in, start Icom's firmware normally.
3. MENU > SET > SD Card > Firmware Update, choose **`705SDB40.dat`** and
   confirm. The radio writes it and restarts into Icom's firmware, which
   looks just as before.
4. **Now power down fully** (below). The restart after the update does not
   start ShackBox: the hook starts the card only after a switch-on with
   POWER.

This is Open705's procedure, done on real radios with `705E140.dat`. A card
made by the web site's card maker started ShackBox on one IC-705 on
2026-12-27; one made by the `shackbox-setup` program has not been tried yet.

### Power down fully, then power up into ShackBox

Do this after installing the hook, after every update by card reader or
`shackbox-setup`, and whenever a tap of POWER starts Icom's firmware.

1. **Switch the radio off.**
2. **Unplug the USB cable and the DC supply.** Icom's firmware never fully
   switches off while either is plugged in, and then the next switch-on
   does not go through the hook.
3. **Tap POWER** (a short press; do not hold it). ShackBox starts: its
   start screen, then the ShackBox radio.
4. **If Icom's firmware starts instead, do a cold start:** switch off, take
   the battery off for about 30 seconds (USB and DC still unplugged), put
   it back, and tap POWER again.

**Holding POWER for about half a second at switch-on starts Icom's
firmware instead.** That is your way back; Icom's firmware is never
removed. The normal hook shows nothing on the POWER LED; the
[diagnostic hook](#the-diagnostic-hook-and-its-led-codes) blinks why it did
not start the card.

### First start

1. Power down fully and tap POWER, as above. ShackBox starts.
2. **Check your way back once:** switch off, then switch on holding POWER
   for about half a second: Icom's firmware starts. Then power down fully
   and tap POWER again to return to ShackBox.
3. **Transmit is OFF** (SET > Function > Transmit) and Max TX Power is
   1 %. Leave them so until you have read [Safety first](#2-safety-first).
4. **Copy your EEPROM backup off the card:** `\IC-705\EEPR705.BIN` and
   `EEPR706.BIN`, made at this first start.
5. Set the basics: SET > Time Set (your UTC offset, or Auto (GPS)), SET >
   My Station (your call sign and grid), SET > DV My Station (your digital
   voice call and IDs), and Wi-Fi (below).

### Wi-Fi

Set it on the radio at SET > WLAN Set (WLAN ON, SCAN, pick your network,
type its password), or write `\IC-705\WIFI.TXT` on a PC:

```
WLAN=ON
SSID=YourNetworkName
PASSWORD=your-wifi-password
NAME=IC705
CONSOLE_PASSWORD=pick-one
```

**`CONSOLE_PASSWORD` is required.** Without it the web page only says it
is closed, every request for its data is refused, and the network console
(port 7050) and the update tool over Wi-Fi turn you away. Why: anyone on
the same network (an RV park's or a hotel's Wi-Fi, say) could otherwise
see the radio's screen, hear its audio and drive it. Pick a password of
your own, not the Wi-Fi one. It is set in `WIFI.TXT` only: SET > WLAN
Set has no row for it.

The radio is then found as `ic705.local` (the `NAME` plus `.local`), and a
browser at `http://ic705.local/` asks for the console password, then shows
its web page. The passwords are stored in plain text on the card:
**never share `WIFI.TXT`**, and never paste it into a bug report. Joining
Wi-Fi is **Tested on the radio**.

### Console password

`CONSOLE_PASSWORD=` in `WIFI.TXT` protects the radio's network console
(TCP port 7050) and its web pages. **Set it before you use the radio over
Wi-Fi: without it the web pages are closed** (they say only "No console
password is set, so this page is closed"), every request for their data is
refused, and the network console and the update tool over Wi-Fi are turned
away. With it, the update tool over Wi-Fi needs `--password` (or the
`IC705_CONSOLE_PASSWORD` environment variable). Over the USB cable no
password is needed, and the console's `md` (memory read) works only there.

**Choose a strong console password.** It is the whole lock on the web
pages: anyone on the same network who has it can read the screen and the
received audio and drive the radio as if standing at it (keying still needs
Transmit ON at the radio and the other transmit guards). Pick a long,
unguessable password, not a word or a short number. After a wrong password
the radio makes the next guess wait, and the wait grows with each wrong
guess (1 second, then 2, 4, … up to a minute), so guessing is slow; but
that is a backstop, not a substitute for a good password. A browser that is
already logged in is never slowed or locked out by someone else's wrong
guesses. The password is stored in plain text in `WIFI.TXT`, never logged,
and `WIFI.TXT` itself is never sent off the radio by `get`.

### Updating

New ShackBox versions only change files on the card; the hook stays. A
release also brings `FPGATEST.BIN` (ShackBox's FPGA): copy it too.

Copy the card's `\IC-705` and `\SHACKBOX` folders to your computer first.

- **By card reader:** switch off, take the card out, copy `BOOT.BIN`,
  `APP.BIN` and `DSPPROG.BIN` (and `WORLD.MAP` from a release) to
  `\IC-705\`, or run the new release's `shackbox-setup` again with the
  same package and card. Put the card back, then
  [power down fully and tap POWER](#power-down-fully-then-power-up-into-shackbox).
- **Over USB, card in the radio**, with ShackBox running and the USB cable
  in (on Windows `ShackBox-Update.bat` takes the same options). It needs
  the Python package pyserial: if that is missing, the tool says so and
  shows the command that installs it.

  ```
  python3 tools/ic705_update.py IC-705/BOOT.BIN IC-705/APP.BIN IC-705/DSPPROG.BIN --restart
  ```

  The tool sends the files, then restarts ShackBox with them. (Or start
  the tool first with `--run` instead of `--restart`, then switch the radio
  on with the USB cable in.)

  The tool checks every file (name, header, checksum and size) before it
  sends any, so a refusal leaves the card as it was, and the radio writes a
  file only if its checksum is right. A `BOOT.BIN` or `APP.BIN` built
  before 2026-12-17 takes at most 1.5 MB of either, so the first update to
  a bigger build goes by card reader. Updating over USB is **Tested on the
  radio**.

  Street maps and the BBS's games go the same way, card in the radio (from
  rc.3 on; a big state's map takes some minutes):

  ```
  python3 tools/ic705_update.py RI.O7M=SHACKBOX/MAPS/RI.O7M ZORK1.Z3=SHACKBOX/BBS/ZORK1.Z3
  ```
- **Over Wi-Fi:** `python3 tools/ic705_update.py --host ic705.local
  IC-705/BOOT.BIN IC-705/APP.BIN IC-705/DSPPROG.BIN --restart` (add
  `--password` followed by your `CONSOLE_PASSWORD`).

After a USB or Wi-Fi update the radio restarts by itself. If it then shows
Icom's firmware, or nothing,
[power down fully and tap POWER](#power-down-fully-then-power-up-into-shackbox).

### Online update

Checked on an IC-705 with rc.2's test builds: CHECK, DOWNLOAD, INSTALL and
the first minute's trial. **v1.0.0-rc.1 cannot take rc.2 this way**: install
rc.2 from a computer.

SET > Online Update updates ShackBox over Wi-Fi from shackbox.app, only
when you touch it:

1. Join Wi-Fi (SET > WLAN Set) and turn Transmit OFF (SET > Function >
   Transmit): the page refuses to download, install or go back while
   Transmit is ON or the radio is keyed, or on a low battery, and says why.
2. **CHECK** shows what shackbox.app offers: its version, size, whether it
   is newer than yours, and a line of notes.
3. **DOWNLOAD** fetches the files to temporary names on the card, with
   progress; on a weak Wi-Fi signal it can take 15 minutes. You can leave
   the page and use the radio to listen meanwhile: a message says when the
   update is ready, or why it stopped. The radio does not transmit until
   the download is over, and apps do not start. If the connection is lost it tries again by itself and goes on from where it
   stopped. Files you already have are not fetched again. Every file is
   checked against the signed list before anything changes; one that does
   not match is removed and your version keeps running.
4. **INSTALL** swaps the files in and restarts. The version before is kept
   on the card, also at your first online update.
5. **GO BACK** puts the kept version back and restarts. If a kept file is
   missing or damaged it says so and changes nothing.

**Keep a card reader at hand**, in case a card fails during an update.

**"No manifest: this network does not reach shackbox.app".** The name was
found, but the address did not take the connection. CHECK tries the four
addresses of shackbox.app, one after the other, before it says so, which can
take a minute or so. The line ends with the Wi-Fi module's number (-111:
refused) and the last address tried.

- An address that starts with 185.199: something on the way blocks it (a
  filter in the router, or the Internet provider). Join a phone's hotspot and
  touch CHECK again. If that works, it is the first network.
- Any other address (192.168..., 10...): your network gives a wrong address
  for shackbox.app. Look for an ad blocker or a filter in the router, or for a
  sign-in page (hotels), which the radio cannot open.

**"No manifest: shackbox.app not found (DNS): try another network, or put its
newest files on the card".** Nobody gave the radio the address of shackbox.app.
It asks the name server of your network first, three times. If that one fails,
it asks a public one, 1.1.1.1 (Cloudflare), and then 8.8.8.8 (Google). This is
new in update 10: PC-tested, radio check pending.

- The public ones are asked only after you touch CHECK or DOWNLOAD, only when
  your network's own name server has failed, and only for the name
  shackbox.app. They see that name and your Internet address, nothing else. An
  address found this way is used for 10 minutes. A wrong answer cannot install
  anything: every update is signed.
- If you still see this message, the network lets no such question out, or has
  no way to the Internet. Join a phone's hotspot and touch CHECK again.
- Or update without Wi-Fi: the installer at shackbox.app puts the newest files
  on the card in a card reader.
- Older versions ask only your network's name server and say "shackbox.app not
  found (DNS)". The same two ways help there.

**BETA BUILDS** (OFF as delivered) is for people who like to test. Turned
ON, after a message you agree to, CHECK offers our beta builds: test
versions made between releases, more often and less tested, so something may
not work. They are signed, checked, installed and taken back like any
release, and nothing installs until you touch INSTALL. To leave, turn it
OFF. Then use GO BACK for the version you had before, or wait for the next
release, which is newer than any beta build before it. DOWNLOAD also takes
the last release over a newer beta build, if you ask for it. Please report
what you find, with the "Running" line. Status: **PC-tested, radio check
pending**.

**The first minute.** A new version is on trial until it has run for about
a minute with the screen and the radio working. You need do nothing.
Switching off with POWER, restarting or opening an app is fine, but not
while a file is being sent to or from the radio: that counts as a bad
start.

**If the new version crashes or hangs,** the radio waits with the reason on
its screen, or stands still. Hold POWER for 1 second to switch off, then
switch on again. After three bad starts in a row, the next start puts the
old version back by itself and restarts. Pulling the power in the first
minute also counts as a bad start.

**When you must help yourself:**

- The screen stays dark or frozen, but the radio switches off normally: the
  old version does not come back by itself. Use a card reader.
- The new version stops at once at every start, and four or five starts
  change nothing: use a card reader.
- It crashes later than the first minute: use GO BACK.

**With a card reader:** look in `\IC-705\`. Delete `APP.BIN` only if
`APP.PBI` is there, then rename `APP.PBI` to `APP.BIN`. If there is a
`DSPPROG.PBI`, do the same with `DSPPROG.BIN`. Apps and FPGATEST stay new
until you touch GO BACK. Or copy a full ShackBox release to the card.

If you copy your own `APP.BIN` or `DSPPROG.BIN` to the card, no start
replaces it. Only INSTALL and GO BACK do.

Only ShackBox's own files are changed (APP.BIN, DSPPROG.BIN, FPGATEST.BIN,
maps, languages, its apps). **BOOT.BIN is never updated over Wi-Fi**, only
by copying it to the card. An update made for another radio model is
refused. Never touched: the radio's flash or EEPROM, Icom's files, your
settings, backups, WIFI.TXT or logs. If the radio is switched off in the
middle, the next start mends the card and says so. If the page says a newer
app or map may be left, INSTALL again. If the card cannot be read, nothing
is changed and the next start tries again. Updates are signed by ShackBox's
release key; anything else is refused.

### Going back to stock

- **For one session:** switch on holding POWER, or take the card out.
- **For good:** under Icom's firmware, MENU > SET > SD Card > Firmware
  Update, and choose Icom's own `705E140.dat` (`shackbox-setup` put your
  copy in `\IC-705\`), or any newer official package. It writes
  the stock bootstrap back and the hook is gone. Your calibration and
  Icom's settings were never changed.

### If ShackBox will not start: the cold start

If a tap of POWER starts Icom's firmware though the ShackBox card is in, or
the radio seems stuck after a lockup:

1. Switch off if you can. Unplug the USB cable and the DC supply.
2. Take the battery off for **about 30 seconds**.
3. Put it back and give POWER a **short tap**.

If it still starts only Icom's firmware, check the card: `\IC-705\BOOT.BIN`
on a FAT32 card (run `shackbox-setup` again; it re-reads every file).

### The diagnostic hook and its LED codes

`shackbox-setup --diag` makes a diagnostic hook package, `705SDB4D.dat`,
which you install the same way instead of `705SDB40.dat` (the normal hook
shows nothing on the LED). At each switch-on it shows on the **POWER LED**
what it does:

- **A tap of POWER:** the LED stays on for about 3 s, then ShackBox starts.
  If it cannot start the card, it blinks a code instead (a group of flashes
  for each number, the code shown twice), then starts Icom's firmware.
- **Two short flashes:** a restart that was not a POWER switch-on (right
  after an update, say). Icom's firmware starts:
  [power down fully and tap POWER](#power-down-fully-then-power-up-into-shackbox).
- **POWER held for half a second:** Icom's firmware at once, no flashes.

Install `705SDB40.dat` again afterwards.

| Code | Meaning |
|---|---|
| 1, 1 | No card found |
| 2, s, e | The card would not start, at step s (1 card detect, 2 clock, 3 CMD0, 4 ACMD41, 5 CMD2, 6 CMD3, 7 CMD7, 8 CMD16, 9 transfer clock), error e (1 no card, 2 time-out, 3 card error, 4 busy, 5 unusable) |
| 3, e | No FAT16/FAT32 file system (6 none, 7 FAT12) |
| 4, 8 | No `\IC-705` folder |
| 5, 8 | No `BOOT.BIN` |
| 6, n | `BOOT.BIN` header: 1 size, 2 read, 3 magic or CRC, 4 load range |
| 7, n | Loading failed: 1 read, 2 image CRC |
| 8 | An exception |

### If the radio does not start at all

With or without the card, with or without POWER held: the bootstrap is
damaged (for example the power failed while the hook was written). Only a
flash programmer on the opened radio, with a full backup, can fix that
(Open705's `docs/install.md`, "If the radio does not start"). This has not
happened so far.

---
## 4. The main screen and controls

ShackBox's main screen keeps the stock IC-705's layout: the status bar at
the top, the frequency and the mode, the meter, the band scope, and the
soft keys along the side. The knobs and keys work as on the stock radio
where ShackBox has the feature; keys it does not have yet give a short
"not yet" note, never nothing.

### The status bar

Along the top: the clock (the GPS's UTC with your offset from SET > Time
Set), the radio's state, and ShackBox's own tags. Two tags matter for
safety:

- **TX** while the radio transmits.
- **TEST FPGA** (amber) while the radio runs on another FPGA design than
  stock's or this release's own (a different `FPGATEST.BIN` on the card).
  Transmit is refused there until you allow it.

![SET > Function, with the amber TEST FPGA tag in the status bar](../site/manual/img/function-test-fpga.png)

The right of the bar carries the small icons, as the stock screen does:
the GPS fix, the Wi-Fi signal, headphones, the battery with its charge (a
percentage or four bars, SET > Battery; a bolt while it charges; amber low,
a red cross with no battery) and, after it, the power source (DC or USB).
A **card app** that fills the screen (such as NAVTEX, WEATHER or any app
started from APPS) draws the same bar, so the battery and the Wi-Fi sign
are there too while the app runs. The Wi-Fi sign shows only in an app that
uses Wi-Fi (for example WEATHER). An app without a network, such as SAT, draws
none: Wi-Fi is not lost, and the sign is back when you leave the app.
An app is a program of its own, so the radio's web page and network console
are away while one runs. The radio itself stays on your Wi-Fi network: the
connection is handed to the app and back, as the USB connection is, so back
in ShackBox the page is there again without joining anew (checked on a radio
with SAT and WEATHER, 2026-12-31: joined within 2 seconds). If the network went away in the
meantime, or the Wi-Fi module does not answer, it is started afresh and joins
in some 5 to 10 seconds; if it does not start then, it is tried again after
30 seconds, and on, without a touch.

When the scanner runs with its page closed, a chip at the top says SCANNER
(or the channel's name on a signal); touch it, or press any key but the AF knob, to stop
the scanner.

![The SCANNER chip on the main screen while the scanner runs](../site/manual/img/scanner-chip.png)

### The frequency, mode and filter

- **Touch the MHz digits** of the frequency: the **BAND** popup (the band
  keys, in the stock order).
- **630 m (472 to 479 kHz)** has no key of its own: in the BAND popup touch
  F-INP and enter `0.475` MHz. The band then reads 630M. In DIGITAL > WSPR,
  **TUNE** then stays on 630 m (0.4742 MHz). Checked on a radio: it tunes. **Nobody has
  yet checked with an antenna how well it hears there.**
- **Transmit on 630 m is OFF** until you turn it on by hand with SET > Function
  > **630 m Transmit**, which shows a warning first. **You need your own
  low-pass filter between the radio and the antenna:** without one this radio
  also sends a strong signal on 950 kHz, in the AM broadcast band (measured).
  The setting needs the US band plan, and allows your own keying (CW, for
  example) and WSPR, at 1 % power at most. Every other digital mode is refused
  there: FT8, JS8 and JT9 too. In the US, notify the Utilities Technology
  Council and wait 30 days first. Transmit there has been measured at 0.3 W,
  but not tried with a filter or an antenna. All of it is in
  `firmware/docs/TX_630M.md` in the source.
- **60 m (5.25 to 5.45 MHz)** has no key of its own either: F-INP and `5.357`
  MHz. The band then reads 60M, in USB. Receive only, for now; to transmit
  there see [Band and legal notes](#band-and-legal-notes).
- **Touch the kHz digits:** the tuning step (TS) on or off. **Hold them:**
  the TS popup, to pick the step.
- **Touch the mode:** the **MODE** popup (with SHAPE, SOFT or SHARP, for
  the filter shape).
- **RTTY-R** (RTTY on the upper sideband, next to RTTY on the MODE popup's
  first page) is a receive mode for the stations that send mark-high: it
  hears the mark tone where RTTY would hear space. It never transmits (the
  screen says "no transmit in this mode"); send RTTY in LSB or USB as
  before. CW-R (CW's other sideband) is on the popup but still greyed out.
- **Touch the filter chip:** the **FILTER** popup.
- In LSB or USB the mode chip shows DSB, ISB, ISB-U or ISB-L when that
  receive choice is made on the QUICK MENU (see
  [DSB and ISB receive](#dsb-and-isb-receive)).

### Keys and knobs

| Control | What it does |
|---|---|
| MAIN dial | Tunes; on a list page, moves the selection or a value |
| MULTI dial | On the menu pages: turn to move from tile to tile or along a list; push to open; hold 1 s to go back. On the main screen hold 1 s for MENU (with RIT or dTX on: their offset to 0). Push: the MULTI popup (RF POWER, MIC GAIN, COMP, KEY SPEED, CW PITCH, BK-IN delay and the like, by mode); turn: the value picked, one step a click. **MONITOR** is the transmit monitor, heard while transmitting: touch it to turn it ON (its place says ON or OFF), touch it again to turn it OFF, and turn MULTI for its level. RTTY's **TPF** (the twin-peak filter) turns on and off the same way. With the scope's REF or grid picked, it sets them |
| AF knob | Volume, 1 % a click (4 % when spun fast). Push: RF GAIN / SQL (see [The squelch](#the-squelch)). It works on the menu pages too, and in every card app (new in update 10 for NWR SAME, WEFAX, ALE, CW SKIMMER, JS8, JT9 and XARA; radio check pending) |
| MENU | MENU: its folders, and SET (from any page; on MENU: closes it) |
| FUNCTION | The FUNCTION popup (or closes a popup) |
| M.SCOPE | The band scope on or off |
| QUICK | The QUICK MENU (again: closed) |
| EXIT | Closes a popup, otherwise hides the scope; on a page, goes back to the page it was opened from. While an instant replay plays, EXIT stops it first |
| SCAN, MPAD | Open the SCAN and MPAD pages |
| RIT | RIT on or off |
| MIC UP/DN | Tuning steps |
| SPEECH | Instant replay: press and let go to play the last seconds heard; hold 1 s to save them (see [Instant replay](#instant-replay)) |
| CALL | "not yet", unless SET > Function > Emergency Key is set (see [EMERGENCY](#emergency)) |
| MIC V/M | To a memory channel (the one recalled last, else the first stored) and back to the VFO, each with its repeater shift, tone and FM width |
| TWIN PBT push | The needle meter on or off. If you moved the passband with this dial, the first push puts it back to the centre |
| MIC 4th key | "not yet" |
| XFC | Held: listen on the transmit frequency; with SPLIT on, turn the dial to move it |
| VOX | VOX ON / OFF ([VOX](#vox-the-vox-key)) |
| AUTO TUNE | "not yet" |

Pressing EXIT again and again always ends on the main screen, in four
presses at most.

![The main screen, the band scope in its 3D view](../site/manual/img/main-3d-scope.png)

### The band scope

The scope shows the band around the frequency. Its header chip shows which
of four views is in use; **touch the chip** for the SCOPE VIEW popup, or
hold EXPD/SET to step to the next view:

- **SP+WF:** the spectrum with a waterfall under it.
- **SPEC:** the spectrum only.
- **WF:** the waterfall only.
- **3D:** the last sweeps drawn in perspective, newest at the front.
  Steady signals show as ridges, a quiet band as a dark floor. A peak trace
  runs along the front, and the receive passband is drawn as a lane with
  the tuning line.

The span key steps the scope's width; its popup (SPAN) sets the WIDTH with
MULTI, CENTER or FIX, and START, STOP or FULL for a fixed range. REF (the
reference level) and the grid's dB per division are set with MULTI.

**SCOPE SET** (the **SET** tile of the SCOPE VIEW popup) changes how the
scope looks while you watch it: **REF**; the waterfall's **COLOR GAIN**
(signals stand out more or less), **SPEED** (FAST, MID, SLOW) and **COLOR**
(THEME, BLUE, RAINBOW, AMBER, GREEN, GRAY); **SPECTRUM**, its share of the
height beside the waterfall; **AVERAGE**, which calms the noise; **TRACE**
(FILL+LINE, FILL, LINE); and **PEAK HOLD**, the orange line over the
spectrum. **FULL** gives the scope the soft
keys' rows too, **RESET** puts everything back. The settings are kept.

- **A darker screen:** touch **-** beside **REF**. A higher **COLOR GAIN**
  makes signals stand out more from it.
- **No white area:** set **TRACE** to LINE; the spectrum is then only a line.
  COLOR changes the waterfall, not the spectrum.
- **No orange line:** set **PEAK HOLD** to OFF here. SET > Display > Meter Peak
  Hold is a different setting: it is for the meters only.

In CENTER the waterfall moves along as you tune, so a signal stays on its own
trail. With SPLIT on, a red line marks the transmit frequency, or an arrow at
the edge when it is outside the window.

![The MULTI popup over the main screen](../site/manual/img/multi-popup.png)

The FT8 and FT4 decodes are written over their signals on the scope while
the radio sits on the FT8 page's dial frequency in USB (CQs green, calls to
you red, others cyan). With SET > Function > **Mode Labels on Scope** ON
(OFF by default) the mode detector writes its guess over each signal;
touching a label opens that mode's receive page tuned to it. It only
suggests: it never changes mode by itself, and never transmits.

Status: the scope, its four views and the 3D view are **Tested on the
radio** (earlier build). Mode labels on the scope: **PC-tested,
radio check pending**.

### Touch

Every page is worked by touch, like the stock radio: touch a row to pick
it, touch a key to press it. Lists scroll with the MAIN dial. Where a page
needs text (a call sign, a reference, a password), an on-screen keyboard
opens; ENT accepts, DEL deletes, and EXIT or the page's return key closes
it first.

### Themes

SET > Display > **Theme** changes every screen's colours at once, with no
restart. `<` and `>` step through the built-in themes, then the themes on
the card:

| Theme | For |
|---|---|
| Classic | ShackBox's usual look (the default) |
| Night | Dark-adapted eyes: dim reds and ambers on black; transmit stays bright red |
| High contrast | Sunlight: white, yellow and pure colours on black |
| Phosphor | Greens on black, like an old terminal |
| Card themes | Your own `NAME.THM` files in `\SHACKBOX\THEMES\` (up to 12 listed) |

**EDIT** on the Theme row opens a simple editor: MULTI picks the colour
role, touch R, G or B and MAIN changes it, SAVE writes it to the card (a
theme with too little contrast is not saved; the return key drops what was not
saved). See [Themes on the card](#themes-on-the-card)
for the file.

**Tiles** is a card theme: a clean, flat look with navy
screens, white text, rounded tiles and each list row its own tile. Copy
`TILES.THM` to `\SHACKBOX\THEMES\` and pick it with `>` past Phosphor.

![The main screen in the Tiles theme](../site/manual/img/tiles-main.png)

Status: the four built-in themes, the editor and the Tiles theme:
**PC-tested, radio check pending.**

### Fonts and icon packs

A **pack** is a folder on the card that carries something swappable, with a
small `PACK.TXT` beside it that says what it is (its name, version, author,
licence and kind). ShackBox reads `PACK.TXT` before it uses a folder; a
missing, damaged, oversize or wrong-kind `PACK.TXT` is simply ignored and the
built-in default stays, so a bad pack never stops the radio starting. What it
found (used, or why not) goes in the log.

- **A font pack** (`\SHACKBOX\FONTS\`): put a `PACK.TXT` with `KIND=fonts` and
  a `UI.FNT` font file (made by `tools/lang_font.py`) in the folder. Its faces
  are added to the built-in text fonts as extra coverage: the usual Latin
  letters look the same, and characters the built-in fonts lack come from the
  pack. A translation that brings its own font takes priority over a font pack.
  To ignore font packs and keep only the built-in fonts, set the UI-font byte
  (`SETTINGS.BIN` byte 1017) to 1.

- **Icon packs** (`\SHACKBOX\ICONS\<name>\`, one subfolder each with a
  `PACK.TXT`, `KIND=icons`): this version finds and lists the valid icon packs
  on the card and names them in the log, so you can see they are recognised.
  Drawing the icons from a pack comes next (the radio's icons are drawn in
  code today); until then the built-in icons are shown.

Status: the pack reader and the font pack: **PC-tested, radio check pending.**
Icon-pack drawing: **not built yet.**

### Who is this station?

Touch a callsign and its **station page** opens: name, place, grid, distance
and bearing, IDs, when it was heard, your past contacts, and any saved online
answer. Each line says where it came from and how old it is, or why there is
nothing. EXIT goes back to the page you were on.

- **Tap** a call in RX HISTORY's details, CW text, your POTA and CONTEST
  contacts, the hotspot's lists, or a station on the CLOCK map, the APRS radar
  or HAMCLOCK's map.
- **Hold** a row where a tap already does something: the caller on the call
  screen (a tap opens RX HISTORY), FT8 (a tap answers it), RX HISTORY, WSPR,
  APRS, SCOUT, and POTA and SOTA spots.
- In the card apps: a call in the text of RTTY, PSK, OLIVIA and JS8, a
  spot in CWSKIM; hold a message in JT9, a row in WINLINK and WL GATEWAYS.
- On the web pages `/hamclock` and `/hotspot`, touch a station or a call.

While you type a call in CONTEST, POTA or the EMERGENCY log, the name and state
are shown beside it. They are never typed in for you.

**SAVED** shows the saved online answers. **LOOK UP** asks QRZ, then HamQTH, for
this one call over Wi-Fi, with your own login, and saves the answer on the card.
It is OFF until you set it up:

1. SET > Function > **Lookup Logins**: touch a row and type your QRZ or HamQTH
   user name, then its password (stars, SHOW shows it). One service is enough.
   PC-tested. Or, on a PC, make the file `\SHACKBOX\CONFIG\LOOKUP.TXT` on the
   card:

   ```
   QRZ_USER=your user name
   QRZ_PASSWORD=your password
   HAMQTH_USER=your user name
   HAMQTH_PASSWORD=your password
   ```
2. Wi-Fi joined, and SET > WLAN Set > **Root certificates** left ON. Without it no
   server can be checked, and nothing is sent.
3. SET > Function > **Call Lookup** ON.

- Nothing is looked up by itself: only when you touch LOOK UP, one station at a
  time. An answer less than 30 days old is shown from the card and nothing is sent.
- The password is sent only over a secure link whose server was checked, and is
  never on the screen, in the log or in a bug report. Keep `LOOKUP.TXT` private,
  like `WIFI.TXT`: anyone with the card can read it.
- QRZ gives the full record (locator, position) only to its XML subscribers.
  HamQTH is free with a registration.
- If it can not look the call up, the page says why. A refused login is not sent
  again until you change `LOOKUP.TXT`.

Status of LOOK UP: **PC-tested against made-up servers, radio check pending**.

The station page never tunes and never transmits. While it is open the keys and
dials (but AF) do nothing to the page under it. It does not open while the radio
is sending or a transmission is armed, and closes when one starts, so STOP stays
in sight. Status: **PC-tested, radio check pending**.

### The radio's web page

With Wi-Fi joined, a browser at `http://ic705.local/` (your `NAME` from
`WIFI.TXT` plus `.local`) runs the whole radio from one page (new in rc.3:
PC-tested, radio check pending):

- **Frequency.** Turn the wheel over a digit, or click its top or bottom
  half. The arrow keys left and right turn the main dial.
- **Meter.** S units while receiving; watts and SWR while transmitting.
- **Spectrum and waterfall.** Click a signal to tune to it. SPAN, four
  colour sets, FLOOR and CONTRAST are below; the last three are this
  browser's own and change nothing on the radio.
- **Buttons.** Bands (each goes back to where this browser last left it),
  every mode, the filters, AGC, P.AMP / ATT, NB, NR, NOTCH, RIT and the
  radio's front keys. One the band or mode does not have is dimmed.
- **Knobs.** The main dial, AF, RF GAIN, SQUELCH, MULTI, TWIN PBT and RIT:
  drag round, or use the wheel; click MULTI or TWIN PBT to push it.
- **The radio's screen**, live: touch and drag with the mouse.
- **Settings and pages.** Type a name to find any page; a click opens it on
  the radio's screen, where you change it.
- **Sound** (AUDIO) and, folded at the bottom, the console.

While the radio transmits, only the AF volume can be changed. Two browsers
can show the spectrum at once.

 The BBS mail is shown read-only at `/bbs` and the hotspot's
dashboard at `/hotspot`; the top bar links them, and **Keyboard** opens
the [phone keyboard](#phone-keyboard) at `/kbd`. The page is plain HTTP on
your own network, so it needs `CONSOLE_PASSWORD` in `WIFI.TXT` (see
[Console password](#console-password)). Without one, every page (the front
panel, the keyboard `/kbd`, HamClock, the BBS and the hotspot) says only
"No console password is set, so this page is closed", and none of their
data is sent. It refuses requests made by other web sites (a page you
visit cannot drive the radio) and gives each open page its own random
token. A PTT key can be added (see [Web PTT](#web-ptt)).

#### HamClock in your browser

**HamClock** in the web page's top bar (`/hamclock`) is a full-screen map on
your phone, tablet or PC: day and night, the grey line, your place, and the
stations the radio decodes (FT8, FT4, WSPR, APRS, digital voice). The radio
only sends the data, so its own screen stays free. Beside the map:

- **Sun and geomagnetic**: SFI, Kp, A, sunspots, X-ray, and NOAA's radio
  blackout (R), radiation storm (S) and geomagnetic storm (G) scales.
- **Bands**: good, fair or poor by day and night. This is an estimate from
  those numbers, not a forecast; "Heard" means the radio decoded stations
  there in the last 30 minutes.
- **Who heard me**: the stations that reported your own signal in the last two
  hours, with a line to each. Needs [Heard Map](#set--function) ON.
- **Hotspot**: what it is linked to and who was heard on it.
- **Stations heard**: tap one, there or on the map, for its page.

The numbers come from the radio's WEATHER page once it has been opened on
Wi-Fi. Or press **NOAA from here**: your phone or PC gets NOAA's public files
itself, every 30 minutes while the page is open, and hands them to the radio.
It is OFF until you press it.

### The station page

`http://ic705.local/station`, or **Station** in the web page's top bar, shows
the whole station on one page, for a computer, a TV or a phone. It asks for
the [console password](#console-password) once.

- **The live spectrum and waterfall**, in 3D or flat, under a globe with the
  stations your radio heard. Click a signal or a station to tune there.
  Tuning is refused while transmitting.
- **Lists:** stations heard, decodes, digital voice calls, spots and your
  last contacts, with a mark on the ones you still need.
- **Voice** comes up by itself in the digital voice modes: who is talking,
  large. A call made to you is shown over the page.
- **Radio:** power out, SWR, PA current and temperature while transmitting;
  the power setting, supply voltage and battery otherwise.
- **Contest or Field Day:** while MENU > FIELD > CONTEST is open on the
  radio, contacts, score, rates, bands worked and the last contacts. Type the
  end time for a countdown.
- **Radio screen:** the radio's own screen, with touch.
- **TV view** is for a screen across the room (`/station?tv`). **Remote** is
  for a phone in the hand (`/station?remote`): tuning, modes, keys and
  volume, while the TV shows the rest.
- **Panels** chooses what is shown. Park spots from pota.app can be turned on
  there: your browser then asks that site once a minute. They are off at
  first.

At most two pages can be live at a time. **Nothing on this page makes the
radio transmit.** Status: **PC-tested; on the radio, only the page's loading and its
password are checked.**

---

## 5. The menus, page by page

Press **MENU**. MENU is one page of ten tiles: nine folders, and SET.

![MENU: the folders](../site/manual/img/menu-folders.png)

| Folder | What is in it |
|---|---|
| **RADIO** | the radio's own pages: SCOPE, AUDIO, VOICE MEM, METER, SWR, MEMORY, SCAN, MPAD, RECORD, PRESETS |
| **DV** | digital voice: CS, CD, DR, DV MEMORY, RPT DIR, DV GW, NET VOICE, DV A-RPLY, PICTURE, SETTINGS; on its second page CODE PLUG, FREEDV, dPMR, P25 TRUNK |
| **DIGITAL** | the keyboard and weak-signal modes: FT8, JS8, JT9, WSPR, RTTY, PSK, OLIVIA, HELL, SSTV, WEFAX |
| **CW** | DECODER, CW MEM, CW SKIM, MORSE, and KEY SET |
| **PACKET** | APRS, MONITOR, BBS, MESSAGES, MESHCORE, WINLINK, WL GW, ARDOP, XARA, PC TX |
| **LISTEN** | decoders that only receive: NAVTEX, ACARS, AIS, POCSAG, DSC, SELCAL, NWR SAME, ALE, WWV, CUBESAT |
| **FIELD** | POTA, CONTEST, FIELD DAY, EMERGENCY, FOX, SAT, NETS |
| **MAPS** | CLOCK, HAMCLOCK, MAP, ROUTE, GPS, WEATHER, PROP, DX CLUSTER, SCOUT, BEACONS |
| **TOOLS** | LOG, LOG SEND, AWARDS, APPS, DMM, HOME, TUNER, DTMF |
| **SET** | every settings page, a row each |

Touch a folder to open it: a page of tiles, laid out as MENU's. DV has two
pages: turn the MAIN dial, or touch a page number, for the other. Every
mode, app and tool has **one tile, in one folder**: nothing is in the menu
twice. Touch a tile to open its page; hold it to read what it is. A tile
that is a card app says **not installed** when its file is not in
`\IC-705\APPS` on the card; touch it and the page says which file to copy.

![MENU > DV, a folder of two pages](../site/manual/img/folder-dv.png)

**Going back.** Every page has a return key (usually bottom right or in
the right column); **EXIT** does the same. Both go back to **the page you
came from**, on the row or the tiles you left:

- a page opened from a folder goes back to that folder, and the folder to
  MENU;
- a settings page opened from SET goes back to SET, on its row; the same
  page opened from a folder's settings tile goes back to that folder's
  list;
- an app's settings opened from SET > App Settings go back to that list
  when you close them, with one press;
- a page opened by a key or a touch on the main screen (SCAN, MPAD) goes
  back to the main screen;
- CLOCK always goes straight back to the main screen.

Keep pressing EXIT and you always end on the main screen. The **MENU** key
opens MENU from any page; pressed on MENU, it closes it.

**Settings.** Every settings page is a row of [SET](#set-the-settings-groups),
and the settings that an app keeps behind its own SETUP key are rows of
[SET > App Settings](#set--app-settings). Two folders also have a tile for
their own: DV's **SETTINGS** lists SET's four digital voice pages (DV Set,
DV Modes, DV My Station, DV Repeater Monitor Set) and the setups of DV GW,
AllStar and EchoLink, and CW's **KEY SET** opens SET > Keyer Set.

**Your own menu.** The **EDIT** key at the top left of MENU and of every
folder moves tiles, also from one folder to another, renames them and
takes them off; SET and the folders themselves stay on MENU. It is kept
in `\SHACKBOX\CONFIG\MENU.TXT` (`firmware/docs/MENU_EDIT.md`). A menu file
made before the folders is not used: the radio shows the folders as they
come, and leaves the old file on the card.

The folders are new in online update 10: **tested on the radio** (1 January
2027). One part is PC-tested only: the "not installed" words on a tile whose
app file is missing from the card.
Paths below are written as you touch them, for example MENU > SET >
Function.

### SET: the settings groups

MENU > SET lists every settings page, in order: Tone Control/TBW,
Function, My Station, DV Set, DV Repeater Monitor Set, QSO/RX Log,
Connectors, Display, Time Set, Bluetooth Set, WLAN Set, SD Card, Others,
Battery, DV Modes, DV My Station, Voice Modes, Keyer Set, App Settings,
Setup Wizard, Online Update ([Online update](#online-update)), System Check
and Hotspot Passwords ([SET > Hotspot Passwords](#set--hotspot-passwords)).
Each, opened from here, goes back to SET on its own row.

![MENU > SET, the first of its groups](../site/manual/img/set-list.png)

ShackBox saves its settings to `\IC-705\SETTINGS.BIN` (and `SETTINGS.BAK`,
written in turn) about 5 s after your last change, and when it switches
off; a change of Transmit at once, to both files. Pulling the battery loses only a change
of the last few seconds.

#### SET > Function

The rows, top to bottom:

| Row | What it does | Status |
|---|---|---|
| REF Adjust | Opens REF ADJUST: trims the radio's frequency reference against the strongest station (START, STOP, SAVE) | Tested on the radio (earlier build) |
| MAIN Dial Auto TS | The dial's speed-up | Tested on the radio (earlier build) |
| Auto Power OFF | Switches off after a time with no use | Tested on the radio (earlier build) |
| Beep Level | A short beep at each key and touch: OFF (the default), 20, 40, 60, 80, 100 %, at the AF volume. Outside the digital voice modes it takes the place of the received sound for that moment. Never transmitted | Tested on a computer only |
| Screen Capture | A touch saves the screen as `\SHACKBOX\PICTURE\SCRNnnnn.BMP` | Tested on a computer only |
| **Transmit** | The master transmit switch, OFF until you turn it on, then kept as you left it ([Safety first](#2-safety-first)) | Transmit: bench only |
| **Max TX Power (DC)** | The power ceiling: 100 % on a new install (a saved value is kept); steps 1, 2, 5, 10, 25, 50, 100 % | Transmit: bench only |
| **Max TX Power (Batt)** | The ceiling without external DC: 50 % (5 W) at most and by default; steps 1, 2, 5, 10, 25, 50 % | Tested on a computer only |
| PTT Lock | While ON, the mic, Bluetooth PTT and the key jack key nothing. OFF at every start | Tested on the radio (earlier build) |
| Busy Lockout | FM and DV: the PTT refused while the channel is busy, OFF by default ([FM repeaters](#fm-repeaters-duplex-tones-split-and-busy-lockout)) | Transmit: bench only |
| Time-Out Timer | 3 minutes by default, 1 to 30 | Tested on the radio (earlier build) |
| TX Delay HF, 50, 70, 144, 430 | A wait of 10 to 30 ms before the RF, for an external amplifier; OFF by default ([TX Delay](#tx-delay-for-an-external-amplifier-set--function--tx-delay)). No amplifier before the scope check | Tested on a computer only |
| VOX Gain, Anti VOX, VOX Delay | VOX's settings ([VOX](#vox-the-vox-key)); VOX itself is the VOX key | Transmit: bench only |
| TX Protection | Shows a latched SWR trip or fault, and clears it (let go of the PTT first). After an SWR trip a box says so on every page, with RESET | Transmit: bench only |
| TX Band Plan | The transmit band plan in force: US, Canada, Japan, UK, EU (CEPT) or Narrowest, from the radio's own code at start ([Band and legal notes](#band-and-legal-notes)). A second touch by hand, with Transmit OFF, lets you pick the country of your licence: US, Canada, UK or EU. A radio whose code is known offers only plans within its own (a US radio: US, and Canada). From the USB console, with Transmit OFF: `tx region us`, `ca`, `uk`, `eu`, `jp`. On a Japanese radio: "Japan (locked)" | Transmit: bench only |
| RDS | WFM broadcast station names (needs Open705's FPGA) | Tested on the radio (earlier build) |
| FT8 in Background | Keeps the FT8 receiver running with its page closed | PC-tested, radio check pending |
| Log FT8 without asking | OFF by default: a finished FT8/FT4 contact (73) pops up the log entry card for one touch. ON: it is logged at once with no card | Simulator-tested, radio check pending |
| Mode Labels on Scope | The mode detector's labels on the scope, OFF by default | PC-tested, radio check pending |
| SSB Filter Shape, CW Filter Shape | SOFT or SHARP | Tested on the radio (earlier build) |
| **Instant Replay** | OFF, 10 s, 20 s, 30 s, 60 s ([Instant replay](#instant-replay)) | PC-tested, radio check pending |
| **CI-V USB** | A CI-V serial port for PC programs, OFF by default ([CI-V over USB](#ci-v-over-usb)) | PC-tested, radio check pending |
| **CI-V Address** | A4h (the IC-705's, the default), or 94h, A2h, 98h, 88h, 70h | PC-tested, radio check pending |
| **USB Audio** | The receive audio to the PC, OFF by default ([USB audio](#usb-audio)) | PC-tested, radio check pending |
| **MOD Input** | Whose sound the radio's PTT sends in SSB, AM and FM: MIC, or USB, the PC's ([A microphone on the PC](#a-microphone-on-the-pc)) | PC-tested, radio check pending (beta) |
| **Web PTT** | A PTT key on the web page, OFF by default and at every start; leave it OFF ([Web PTT](#web-ptt)) | Transmit: bench only |
| **PSKReporter** | Reports the stations your decoders hear to the PSKReporter map over Wi-Fi, OFF by default ([PSKReporter](#pskreporter)) | PC-tested, radio check pending |
| **Transverter** | Picks a transverter from your list on the card (`\SHACKBOX\CONFIG\XVERT.CSV`, at most 8). The radio tunes to its receive frequency, and the line above the large digits shows the frequency on the air. Transmitting stays inside the file's limits and its power cap; a restart holds it until you touch ACCEPT again. OFF puts Split and DUP back: **disconnect the transverter first**, for the radio has its full power again. The file's format: [TRANSVERTERS.md](../firmware/docs/TRANSVERTERS.md). The idea is Jose EA5SW's | PC-tested, radio check pending |
| **Heard Map** | Draws on the CLOCK map the stations that reported your call to wspr.live and PSKReporter in the last 2 hours, OFF by default. Needs Wi-Fi, your call and locator, the time, and SET > WLAN Set > Root certificates ON. Each site is asked every 5 minutes at most, less often after a failure; only your call is sent. **HEARD** on the CLOCK page lists them: call, grid, band, signal, distance and how long ago; touch one for its page. The lines are also on [HamClock in your browser](#hamclock-in-your-browser), and HAMCLOCK draws the last ones kept on the card | PC-tested, radio check pending |
| **Call Lookup** | LOOK UP on a station's page asks QRZ, then HamQTH, with your own login, OFF by default ([The station page](#who-is-this-station)) | PC-tested, radio check pending |
| **Lookup Logins** | Your QRZ and HamQTH user names and passwords for Call Lookup, typed on the radio and kept in `LOOKUP.TXT` on the card; the page says only whether each is saved | PC-tested, radio check pending |
| **FPGA** | Stock or ShackBox ("ShackBox (test)" when the card's `FPGATEST.BIN` is not this release's), used at the next start; it offers a restart. ShackBox's is the default when `FPGATEST.BIN` is on the card (a saved Stock stays Stock). Transmit works on Stock and on this release's ShackBox design. The USB console's `fpga stock` does not switch a running radio: it answers with a pointer to this row and a restart | Tested on the radio (receive, December 2026 builds) |
| **FPGA Running** | Which FPGA runs now; a touch offers the restart | Tested on the radio (December 2026 builds) |
| **TX on Test FPGA** | Greyed ("-") on Stock and on this release's ShackBox design, which need no question. On any other `FPGATEST.BIN`: allows transmit until the next start (asks you to confirm), for a dummy-load test only, never on the air | Transmit: bench only |
| **Emergency Key** | OFF (the default), CALL x5, CALL x4 ([EMERGENCY](#emergency)) | PC-tested, radio check pending |
| **GPS Logger** | The GPS track log, OFF by default ([GPS logger](#gps-logger)) | PC-tested, radio check pending |
| **GPS Log Interval** | Auto (the default), 1, 5, 10, 30, 60 s | PC-tested, radio check pending |
| **GPS Log Format** | GPX (the default) or CSV | PC-tested, radio check pending |
| **Auto Repeater** | FM on 2 m and 70 cm: DUP- or DUP+ set by itself from the US band plan, ON by default ([FM repeaters](#fm-repeaters-duplex-tones-split-and-busy-lockout)) | Works (bench) |
| **Duplex Offset** | The tuned band's repeater offset. A touch shows the usual ones (70 cm: 5000, 1600, 7600 and 9400 kHz; the first is the default): touch one and it is saved. **CUSTOM** opens a keypad in kHz (1 kHz up to 10 MHz on 70 cm): **SAVE** keeps it for the band, **ONCE HERE** uses it on this frequency only, until the radio restarts or an app is started. The USB console's `dup offset` saves one too | Offset works (bench); presets, CUSTOM and ONCE HERE PC-tested |
| **Sleep** | OFF (the default), 1, 2, 5, 10, 30 min: the backlight off after that long with no input ([Power save](#power-save-sleep-dim-modules-off)) | PC-tested, radio check pending |
| **Backlight Dim** | OFF (the default), 15, 30, 60 s: the backlight at its darkest after that long | PC-tested, radio check pending |
| **Wi-Fi / BT / GPS Off Asleep (Batt)** | Each OFF (the default) or ON: that module off while the radio sleeps on its battery and nothing uses it | PC-tested, radio check pending |
| **Call Alert** | A digital voice call addressed to your own call sign or ID: ON (note, beep, list), NO BEEP or OFF. ON by default ([Calls to you](#calls-to-you-call-alert)). It never transmits | PC-tested, radio check pending |
| **Picture Alert** | A D-STAR picture coming in: ON (small on the main screen, PIC on the status bar, a beep), NO BEEP or OFF. ON by default ([PICTURE](#picture)). It never transmits | PC-tested, radio check pending |

All of these are saved in `SETTINGS.BIN` except PTT Lock and VOX (OFF at every
start), Web PTT's ON (OFF at every start until you turn it on again) and TX
on Test FPGA (asked again at every start).

##### Power save: sleep, dim, modules off

The last five rows of SET > Function make the battery last (issue #127).
Each is OFF until you pick it, so nothing changes until you do; each is
saved at once (bytes 934..938 of the settings). A touch on a row steps to
its next value.

- **Sleep**: OFF, 1, 2, 5, 10 or 30 minutes with no touch, key or dial,
  then the backlight goes off. Receive and the audio carry on. The LCD
  panel itself stays on: switching it off would restart the sub-CPU, so
  only the backlight is used.
- **Backlight Dim**: OFF, 15, 30 or 60 seconds, then the backlight drops
  to its darkest until the next input. A dimmed screen can still be read,
  so the touch that brightens it also acts. If the dim time is not shorter
  than the sleep time, it goes straight to sleep.
- **Wi-Fi Off Asleep (Batt)**, **BT Off Asleep (Batt)**, **GPS Off Asleep
  (Batt)**: while the radio sleeps on its battery (not on USB or DC
  power), the modules set ON are switched off, unless something is using
  them, and come back on as it wakes or as external power comes. In use
  means: Wi-Fi, a browser on the radio's web page, a network console or
  TCI client, the hotspot's or Field Day's link, or a Winlink /
  gateway-list connection; Bluetooth, a headset connected or a search or
  pairing under way; GPS, the GPS logger or the APRS beacon timer running,
  or the hotspot linked. Your own switches (SET > WLAN Set, Bluetooth Set,
  GPS) and `WIFI.TXT` are never changed, and a module you switched off
  stays off. Wi-Fi joins its network again after waking, which takes a few
  seconds.

It wakes on any touch, key or dial, on PTT or any other key-up, and when
the receiver hears something: the squelch opening, or a DV call coming
in (a squelch left open does not keep it awake). The first touch, key or
dial step only wakes the screen; it does not press anything on the page.
It never dims or sleeps while transmitting. Power save never keys, never
changes Transmit, Max TX Power or RF POWER, and does not touch the
receiver. SET > Display's Screen Saver (15, 30, 60 min) still works as
before; whichever comes first turns the backlight off.

Not done yet: a receiver power saver like stock's (its SET > Function >
Power Saver) is not in ShackBox; the DSP words stock uses for it are only
partly known (docs/ic705/DSP.md, "The power saver cycle"). The current
drawn and the time to wake are not measured yet.

#### SET > Tone Control/TBW

SSB RX HPF and LPF (the receive passband's edges in SSB, with "Passband now"
shown) and TX Bandwidth. AM/FM HPF/LPF says "not yet". Status: **Tested on
the radio** (earlier build).

**TX Bass/Treble > TX EQ**: a ten-band equaliser for the microphone in SSB.
Touch a bar, then set its gain (-18 to +18 dB), its frequency (40 Hz to 6 kHz)
and its Q (how narrow it is). **N6MUD** is the profile of Craig N6MUD, whose
705-ESSB-DSP project (MIT) this follows, with thanks; changing it makes your
own copy in **USER**. **FLAT** sets USER's gains to 0. The TX bandwidth still
decides what goes out: below 100 Hz nothing does. With it come the
4 and 5 kHz TX bandwidths (SET > Voice Modes): use them only where there is
room. All OFF at first. Status: **bench checked** (2026-12-30: the signal's width
and the processor's load; the equaliser's curve on a computer).

**CESSB** (on the TX EQ page): controlled-envelope SSB, about 1 to 1.5 dB more
average power from speech at the same peak power. OFF at first.
With loud sound it distorted up to v1.0.0-rc.3.1: leave it OFF there. The fix
after that was measured on a radio: about 10 dB less distortion.
Status: **bench checked** (2026-12-30: same peak, no wider).

#### SET > My Station

Your call sign (My Call: 3 to 11 of A-Z, 0-9 and /) and your grid locator
(4 or 6 characters), with EDIT; **Use GPS grid** copies the GPS's square.
FT8, APRS, the BBS, CLOCK, CONTEST, KEYER, POTA and the repeater pages use
them. Status: **Tested on the radio** (earlier build).

#### SET > DV My Station

Your digital voice identity: My Call Sign, My Call Note (D-STAR), DMR ID,
NXDN ID, P25 Unit ID. A DV mode refuses to transmit without the one it
needs ("No DMR ID: SET > DV My Station"). From Open705.

#### SET > DV Set and SET > DV Repeater Monitor Set

DV Set: **Standby Beep** (OFF by default: one short beep when the other
station's over has ended, tested on a computer only), Digital SQL (OFF, CSQL, CODE), the RX History choice and what was
last received; several stock rows say "not yet". Sending needs SET > Function > Transmit ON. DV Repeater Monitor Set listens on
a repeater's input (Input shift, LISTEN INPUT, BACK TO OUTPUT). Status:
**PC-tested, radio check pending**.

#### SET > QSO/RX Log

The RX History Log (every digital voice call heard): its entries, the file
(`\SHACKBOX\CONFIG\CALLLOG.BIN`), VIEW, and CLEAR LOG (touch SURE? to
confirm). There is no log of your own contacts here (see CONTEST and POTA).
Status: **Tested on the radio** (earlier build).

#### SET > Connectors

What the USB port carries: the serial console, CI-V (OFF, or "USB, address
A4h"), USB Audio (OFF, or "receive audio to the PC, 16 kHz"), the USB
status and traffic, and where the audio goes (chosen at SET > Bluetooth
Set). Status: **Tested on the radio** (earlier build); the CI-V and
USB Audio lines: PC-tested, radio check pending.

#### SET > Display

LCD Backlight (a level, or AUTO from the light sensor), Screen Saver (OFF,
15, 30, 60 min), **Start screen** (shows `SPLASH.BMP` for 2 s
at start; OFF leaves it out), **Meter Peak Hold** (ON by default: the
highest reading of the last second stays marked on the meter), **NEEDLE** (OFF by default: a needle meter at the
left of the main screen, S over the arc and Po, SWR or another scale inside it,
with the frequency in smaller digits beside it; a finger held on the meter
switches it too, and a touch picks the inside scale), **Theme** with EDIT (see
[Themes](#themes)), **Start-up Morse**, and **Language** (English, or the
card's `LANG.TXT`: see [Japanese language pack](#japanese-language-pack)).
Status: **Tested on the radio** (earlier build); themes and Language:
PC-tested, radio check pending.

**Start-up Morse** (ON by default): from 24 December to 1 January (the
radio's local date, from the GPS), a greeting in Morse at switch-on,
through the **speaker only**, at 20 WPM. The default text is
`HAPPY HOLIDAYS DE {MYCALL}` (your call from SET > My Station; with no
call set, just "HAPPY HOLIDAYS"); the text key changes it. Any key, dial
(but AF, the volume), touch or PTT stops it. It never keys the radio. Status: **Tested on
the radio** (heard after a power-on, December 2026).

![SET > Display](../site/manual/img/set-display.png)

#### SET > Time Set

- **UTC Offset Mode:** Manual, or **Auto (GPS)**: the time zone and
  daylight saving are worked out from the GPS position (coarse near
  borders: switch to Manual if it is wrong).
- **UTC Offset:** set with the MAIN dial in quarter hours (Manual only).
- Time Zone, Local Time, Date (UTC), Time (UTC), GPS Time Sync: read only.
  GPS Time Sync says where the time shown comes from: *from the GPS*, *runs
  on, GPS lost 60 s* (up to 12 hours), *Network time, 12 min old* (NTP
  Function, below), or *PC time, 12 min old* (a time a PC gave, below; up to
  12 hours).
  After switch-on the time comes *from the clock chip* until the GPS has it.
  The very first time, ShackBox shows *clock chip, zone unknown* and no time:
  let the GPS get a fix once, and it knows from then on. If you change the
  clock in the stock firmware, let the GPS get a fix again.
- **NTP Function:** the time from a server on the Internet, over Wi-Fi.
  **OFF** until you turn it on (below).

**The time from the network (NTP Function).** Touch the row twice. Choose a server
with its key, or type a name with **Type a name**, then touch **NTP Function:
OFF** to turn it ON. No server is chosen for you, and nothing is asked while
it is OFF or while no server is chosen.

| Server | Run by | What its operator asks |
|---|---|---|
| time.nist.gov | NIST, USA | never more than one question in 4 seconds |
| time.cloudflare.com | Cloudflare | a free public service, no limit stated |
| ntp.se | Netnod, Sweden | open to anyone, no limit stated |
| ntp.nict.jp | NICT, Japan | 20 questions an hour at most, on average |

- The radio asks once when Wi-Fi has joined, then **once an hour**. Without an
  answer it asks again after 30 seconds, and waits twice as long each time, up
  to an hour. It never asks twice within 16 seconds, nor over 12 times in an
  hour. A server that says "less often" is asked less often; one that refuses
  is not asked again until the radio restarts.
- The page shows how old the time is, or why there is none: *Wi-Fi is not
  connected*, *Server name not found*, *No answer from the server*, *Server
  refuses: take another*, *Unusable answer*.
- **The order is GPS, then the network, then a PC's time** (below).
- FT8, FT4, JT65, WSPR, JS8, JT9, the satellite passes and POTA's log run on
  the network's time for **2 hours** after an answer, if it was right to 0.2 s.
  The radio works that out from how long the answer took. On a slow network the
  page says *For clock and log, not for FT8*: then those pages take the PC's
  time if there is a good one, and otherwise wait as without a time. A page
  that runs on the network's time says so: *NET 12 min*.
- The clock uses it for up to 12 hours. A contact is logged with it, as network
  time, for 6 hours; such a contact is not marked "check time".
- If the network's time and a PC's time are further apart than both can be
  wrong, the page says by how much. One of the two is wrong; the network's goes
  first.
- **NTP is not protected.** Somebody who controls the network you are on can
  give the radio a wrong time. Then FT8 or WSPR would send at the wrong moment
  and the log would have wrong times. It cannot make the radio send anything
  the transmit guard refuses. Online Update, Field Day, the PSKReporter reports
  and the macros' time use the GPS's time only. Turn NTP OFF on a network you
  do not trust.
- The radio's web page shows the same screen, so somebody logged in there can
  press these keys; a server's name can be typed on the radio only.
- The time goes along into a card app and back with its age. A card app does
  not ask a server itself: after 2 hours in JS8 or SAT, go back to ShackBox for
  a new answer.


**The time from a PC, where the GPS has no fix (indoors).** FT8, WSPR,
Scout, JS8, the satellite passes and POTA's log need the time to well under
a second. They take it from the GPS. Where the GPS has no fix, a PC can
give it over the USB cable:

```
python3 tools/ic705_update.py --time
```

The tool sends the PC's clock as UTC and measures how long the radio took
to answer. The radio allows for that, and refuses a time it could not have
right to 0.2 s (the tool tries 5 times). The PC's own clock is believed as
it is: let the PC set it from the Internet first. `--time-check` shows
what the radio runs on beside the PC's clock and changes nothing; so does
`time` on the console.

- With NTP Function ON and a good answer, the network's time goes before the
  PC's.
- The pages run on the PC's time for **2 hours**, as the radio's own clock
  drifts. Then they say *PC time too old: send it again*, and nothing is
  sent on time until you do. (FT8, once it is receiving, goes on decoding
  by counting its own samples, as it does when the GPS's time is lost.)
- A page that runs on the PC's time says so, with its age: *PC 12 min* in
  FT8's slot bar (where it says *GPS*), on WSPR's and Scout's line and on
  POTA's clock; *PC time, 12 min old* in JS8, in SAT and here.
- The GPS's time is used as soon as there is one.
- It goes along into a card app (JS8 and SAT are card apps) and back, with
  its age: the 2 hours count from when the PC gave it. It is lost when the
  radio is switched off or restarted. Kept over card apps: **PC-tested,
  radio check pending**. An app file from an older release does not take it:
  copy the apps of the same release.
- Over the USB cable only: the PC's time is not taken over Wi-Fi, nor from the
  network console.
- The clock and the logbook use it for up to 12 hours; a contact logged on
  it is marked "check time". Local Time shows `--` while UTC Offset Mode
  is Auto (GPS) and the GPS has not found the zone yet: indoors, set the
  offset by hand (Manual).
- A PC's clock that is wrong makes FT8 and WSPR send at the wrong moment.
  It cannot make the radio send anything the transmit guard refuses.

Status: Time Set **Tested on the radio** (earlier build); Auto (GPS):
PC-tested, radio check pending. The time from a PC: PC-tested (the
screen simulator), radio check pending. NTP Function: **PC-tested, radio check
pending** (with a made-up server; it has not asked a real one from a radio yet).

#### SET > Bluetooth Set

Bluetooth ON/OFF, its status, AF Output (AUTO, SPK, HEADSET, BOTH), and the
paired devices (touch a headset to use it; the MAIN dial scrolls the list).
Status: **Tested on the radio** (earlier build).

**SEARCH and PAIR** (new in this release) find and pair a new device from
ShackBox itself, with the frames the stock firmware uses: SEARCH lists what
it hears (FOUND), PAIR pairs the one you pick, and YES / NO answer the
module when it asks to confirm a PIN or passkey; PAIRED shows the list.
The console's `bt scan`, `bt found` and `bt pair` do the same. On a radio
a search found a Bluetooth keyboard and paired it, but this module will
not connect to a keyboard (it has no keyboard profile): use the
[phone keyboard](#phone-keyboard) instead. Pairing a new headset this way
has not been tried yet: if it fails, pair it in Icom's firmware as
before. Status: search and pairing **Tested on the radio** with a
keyboard; pairing a new headset not yet tried.

#### SET > WLAN Set

WLAN ON/OFF, Status, SSID (SCAN lists the networks heard; touch one),
Password (EDIT; 8 to 63 characters, empty for an open network), IP Address,
MAC Address and the Console's port. A change is written back to
`WIFI.TXT`. Status: **Tested on the radio** (Wi-Fi joined, December 2026).

**The Wi-Fi password** (EDIT) is typed as stars; the SHOW key
beside it shows it until HIDE, and it starts with stars each time. Status:
**Tested on the radio** (December 2026).

**Root certificates** (ON unless you turn it OFF): touch
**CHANGE** to read what it does and to switch it. ON writes six public root
certificates (6 kB) to the Wi-Fi chip's own storage, once, so that the chip can
check that a server is the real one. They are used for LOG SEND and for the
Winlink gateway list, and turn no check off. The row then says how many are in
the chip, or the number of the chip's error if it did not take them. If the
chip does not keep them, the radio stops writing after three tries; touch OFF
and then ON, or switch the radio off and on, to let it try again. OFF: none
is used; those already written stay in the chip. Status: **Not tested on the
radio yet.**

This page shows your network's name, your radio's address and its MAC
address: leave them out of screenshots you share.

#### SET > SD Card

The card's size, volume, free space and cluster size (Refresh), and:

- **Save copy:** writes the settings now to `\IC-705\SETBAK.BIN`.
- **Load copy:** makes `SETBAK.BIN` the settings ("Sure? Load"); switch off
  and on to use it.
- **Speed test:** writes and reads a test file, checks the data and leaves
  no file.

Keys are greyed while the card is busy or missing. Status: **Tested on the
radio** (earlier build).

#### SET > Others

The version lines: ShackBox's update number (or "test build"), the radio's
firmware, region, DSP, FPGA, GPS, SD card, uptime and free memory. **Quote
these in a bug report.** **Clone** copies this radio's settings to the card,
to load on another radio with SET > SD Card > Load copy. **Reset** puts every
setting back to its default after a second touch; Transmit stays OFF, and
memories and logs are kept. Touch Cal. says "not yet". Status: the lines
**tested on the radio** (earlier build); Clone and Reset **PC-tested, radio
check pending**.

#### SET > Battery

What the charger reports: its state, the battery, charge and discharge
current, the source and its kind (USB port, 1 A, 1.5 A or 2 A charger, 2.8 A
source), and charging while the radio is on.

**Charging with the radio off.** Switched off with USB or DC in, the radio
stays dark but keeps charging, and the CHARGE light is on until the battery is
full. Take the cable out and it switches off fully after about 3 seconds. A tap
of POWER starts ShackBox as always, when you let the key go. To start Icom's
firmware by holding POWER, take the cable out first and wait 5 seconds. A cable
put in after you switched off charges too, but the light stays dark. It charges
more slowly than Icom's firmware does while off. Status: **PC-tested only, radio
check pending**.

**The percentage is a guide.** It is worked out from the battery's voltage, not
counted, and moves in steps of about 3 to 7 points. Receiving takes some
current, which the scale allows for; while a battery charges it reads high. The
scale follows the battery picture of Icom's firmware, as read in an emulator,
still to be checked on a radio (issue #273). It is the BP-272's: with the
BP-307 Icom's firmware shows more at the same voltage. It stays still while you
transmit.

**Low battery.** At 6.9 V a warning shows, and at 6.6 V the radio saves its
settings and switches itself off, in ShackBox and in every card app. Neither
counts while you transmit, and each needs the low voltage for ten seconds of
receiving. In card apps this is **PC-tested only, radio check pending**.

**Time left (issue #86).** While the radio runs on its battery, the **Power
Source** row shows about how much run time is left on the pack, after the
word **Battery**, for example "Battery  ~2 h 10 m". It is an estimate from
the charger's own readings (the pack voltage and the current the radio
draws), smoothed so a transmit does not throw it off, and marked with a "~"
because it is approximate; a trailing "?" means the reading is a rough one
(the flat middle of the battery's curve, or too little data yet). The radio
waits until it has enough steady readings before it shows any figure
("measuring..." until then), and it shows no figure at all while charging or
on external power (DC jack or USB), where there is no pack run time to give.
The radio cannot tell which battery is fitted: choose **BP-272** or **BP-307**
beside Battery Display (BP-272 to start with). The BP-307's 3050 mAh is from
dealers' data. Nothing here keys the radio. Status of the
time-left line: **PC-tested only, radio check pending** (the rest of the
page: tested on the radio, an earlier build).

**The battery's condition.** After some transmitting on the battery, the
**Battery** row also shows its inner resistance, for example `~180 mOhm`,
worked out from how far the voltage falls under load. A worn battery has more
than a new one. ShackBox gives no limit for good or bad: compare it with your
own earlier readings. **PC-tested only, radio check pending**.

#### SET > Hotspot Passwords

The DMR networks' passwords in one place (new in update 10; tested on the
computer, radio check pending). There is a line each for BrandMeister, TGIF,
FreeDMR, DMR+ and one other DMR server, with four keys:

- **SERVER**: the network's server, picked from a list: the DMR servers in
  the card's `DVDIR.BIN` (the same file as [SETUP > LIST](#dv-gw-hotspot)) with this
  network in their name, or all of them if none has. **TYPE** lets you type
  it instead. BrandMeister starts at the United States' server; FreeDMR and
  DMR+ start empty.
- **PASSWORD**: the network's *hotspot* password (at BrandMeister the one
  under Hotspot Security in SelfCare), not your login's. It is shown as
  stars; SHOW lets you see what you type. 4 to 23 characters.
- **TEST**: one login to that server with its password, then out again. The
  line below says "password accepted", or why not: the DMR ID or the password
  refused, no answer, the name not found, no Wi-Fi. Nothing is linked and no
  voice is sent. It needs your call and DMR ID (SET > My Station), and DV
  GW's LINK must be off, so the server does not see your ID twice. TEST runs
  only when you touch it.
- **USE**: sets MENU > DV GW to DMR and this server. With LINK off nothing is linked until
  you touch LINK there.

Each password is kept for its own server in `\SHACKBOX\CONFIG\HOTSPOT.TXT` on
the SD card, as plain text, and is never sent to another server. The file's
other lines stay as they are. EchoLink and AllStar keep theirs in NET VOICE:
the key at the bottom opens it.

#### SET > System Check

A line for each part of the radio, with a coloured mark: green, it answers;
amber, look at it, but it may be normal (no card, no battery, no satellites
indoors); red, it did not answer or gave a wrong answer; grey, not known yet.

| Line | What it says |
|---|---|
| SD card | the card's kind, or that the start-up check found it fake or failing |
| Memory chip, FPGA, DSP | how each started, and from the card or the radio's own memory |
| Audio chips | whether the two audio chips answered |
| Receiver | whether data is arriving from it |
| Battery | charge, voltage, and inner resistance once measured |
| GPS | whether it answers and has a position |

If a part is red 20 seconds after the start, the main screen says so once. The
page only looks: it sends and changes nothing.

**Bug report** writes `\SHACKBOX\BUGS\BUGRPT.TXT`: the version, the last page
you had open, these lines, the frequency and mode, and the end of the log.
Passwords, addresses, serial numbers and your grid are left out, but read it
before you post it: call signs may be in it. For a picture of the screen, use
SET > Function > Screen Capture first; the report names the last one. The same
key is on SET > SD Card. Status: **PC-tested only, radio check pending**.

#### SET > DV Modes

The digital voice modes' receive settings, a page each: DMR (Colour Code,
Time Slot, Talk Group), YSF (DG-ID), P25 (NAC), NXDN (RAN), M17 (CAN), each
with ANY (or BOTH, ALL), - and +, and **USE HEARD** (take the value from the
last call heard). The transmit settings are below; a PTT sends them once Transmit is ON ("open"). The last row opens [dPMR](#set--dv-modes--dpmr). Status: **PC-tested,
radio check pending**.

The DMR page also says whether a **repeater** is on the air where you listen:
its colour code, whether that is the one you have set, and whether slot 1 and
slot 2 are free or in use. This is from listening only. It does not say that
the repeater hears you, and a repeater nobody is using is often silent
("asleep") until a radio wakes it. The DMR page has no private call filter,
data or SMS yet. **PC-tested, radio check pending**.

#### FILTERS

**FUNCTION > FILTERS** (in FM: **SET > Tone Control/TBW > FILTERS**) puts
everything that shapes the sound you hear on one page:

- **NR**: noise reduction, ON or OFF, and its level, 0 to 15. Higher takes away
  more noise. Turn it OFF for FT8 and other data modes.
- **AUTO NOTCH**: finds a steady whistle and takes it out. SSB, AM and FM.
- **NOTCH**: takes out one pitch that you set with **-** and **+** (hold to keep
  going), 100 to 3500 Hz, wide, middle or narrow. SSB, CW and AM.
- **CW PEAK**: lets the pitch you listen to through and turns the rest down,
  320, 160 or 80 Hz wide. It follows CW PITCH. CW only.
- **BASS** and **TREBLE**: -5 to +5, in every mode. **FLAT** sets both to 0.

A row that does not work in the mode you are in is dim, and what you set there
is kept. The notches, CW PEAK, BASS and TREBLE change only the speaker, the
headphones and the Bluetooth headset: FT8 and the other decoders, the web page
and USB audio keep the plain sound. These need this release's own
`DSPPROG.BIN` on the card. Nothing here transmits. Status: **PC-tested only,
radio check pending**.

#### SET > Voice Modes

ShackBox's own group: the AGC and the filter kept for each of LSB, USB, AM
and FM, WFM stereo or mono, and the SSB transmit bandwidth. MONITOR (the
transmit monitor level) is live. The repeater tones, the offset and VOX are
not on this page; its grey line "Tones, offset, VOX" says where they are:
**FUNCTION > TONE** and **FUNCTION > DUP**
([FM repeaters](#fm-repeaters-duplex-tones-split-and-busy-lockout)) and
[the VOX key](#vox-the-vox-key). The tone itself is in MULTI; the offset's
size and VOX's levels are in SET > Function. (rc.3 said "not yet" there, issue
#202.)

**Mic EQ** shapes the transmit microphone with a tone curve: **Flat** (off,
no change), **Presence** (cuts the lows, lifts the 1.5-3 kHz presence) or
**Warm** (fuller lows). The key cycles the three. Flat is the default and
is kept over a power-off. A curve only ever cuts: no frequency comes out
louder than it went in, so it cannot overdrive the transmitter or widen
the signal. It shapes digital-voice transmit (D-STAR, DMR, YSF and the
rest); SSB/FM voice shaping is still to come. It keys nothing by itself.
Status: **PC-tested, radio check pending**.

#### SET > Keyer Set

The CW keyer's settings (MENU > CW > **KEY SET** opens the same page): Key
Type (ELEC-KEY, BUG-KEY or STRAIGHT), Paddle Polarity (Normal or Reverse),
Keyer Type (Iambic A or Iambic B), Dot/Dash Ratio (1:1:2.8 to 1:1:4.5),
Rise Time (2, 4, 6 or 8 ms) and Side Tone Level (0 to 100 %). Touch a row,
turn the MAIN dial to change it, and touch it again (or press EXIT) to
stop; a change is saved at once. KEY SPEED and CW PITCH are on the MULTI
popup, BK-IN on the FUNCTION popup.

#### SET > App Settings

Some pages and apps have settings of their own behind a **SETUP** key on
their page. They are all listed here too, a row each, so that you do not
have to remember which page a setting lives on. Touch a row twice (or
turn the MAIN dial to it and press MULTI): the page opens straight on its
settings.

| Row | Its settings | The same view on the page |
|---|---|---|
| DV GW | the hotspot's network, server, password, RF and links | MENU > DV > DV GW > SETUP |
| AllStar | your node number, its password, ON / OFF | MENU > DV > NET VOICE > AllStar > SETUP |
| EchoLink | call sign, name, place, password, ON / OFF | MENU > DV > NET VOICE > EchoLink > SETUP |
| MORSE | the trainer's keyer, speed, pitch and lessons | MENU > CW > MORSE > SET |
| BBS | the BBS' and the packet link's limits | MENU > PACKET > BBS > VIEW, to AUTO LIMITS |
| MESHCORE | your board's address, connect at open | MENU > PACKET > MESHCORE > SETUP |
| WL GW | your Winlink API key, the automatic refresh | MENU > PACKET > WL GW > SETUP |
| DX CLUSTER | the server, NEED, SPOT ME | MENU > MAPS > DX CLUSTER > SETUP |

![SET > App Settings](../site/manual/img/app-settings.png)

When you close the settings (EXIT, the return key, or DONE) you are back
in this list, on the same row. A row of a card app that is not on the card
is grey and says **not installed**. MENU > DV > SETTINGS has the first
three rows too, next to SET's digital voice pages.

Nothing moved: each page still has its SETUP key, and a change made either
way is the same setting. APRS is not in the list because its TX+ box keeps
nothing: what it switches on ends when you leave the APRS page.

PC-tested, radio check pending.

#### SET > Setup Wizard

A few screens that get a new radio going. It opens by itself once, at the
first start with a settings file that has not seen it (a fresh card, and
once after updating from a build without it), when the radio is up; SET >
Setup Wizard runs it again. What the radio already holds is filled in and
only what is missing gets a screen:

- **Welcome**: what it is for. SKIP leaves it.
- **Language** (only when a translation is on the card, `\IC-705\LANG.TXT`):
  **English** or that file's language, the same choice as SET > Display >
  Language. It takes effect at the next start. No password or any other
  text is typed here. An English-only radio skips this screen.
- **Your station** (only if the call sign or grid is missing): the saved
  call and grid and the GPS's locator. **Use GPS grid** saves the GPS's
  square; **Use** *call* takes DV My Station's MY CALL; **EDIT** opens SET >
  My Station and comes back here.
- **Clock** (only while the UTC offset is still Manual): the GPS's UTC and
  your local time, and the offset in force. **Auto (GPS)** sets your time
  zone from the GPS position in one touch; **TIME SET** opens SET > Time
  Set for a manual offset and comes back here. The clock is always the
  GPS's time; there is no separate clock to set.
- **Transmit band plan** (always): the radio's region, the band plan
  transmit keeps to, and why (the radio's destination code, your choice,
  or "code not known yet: the narrowest"). **NARROWER** picks a smaller
  plan, as SET > Function > TX Band Plan does. A wider plan is never offered
  here: choose your country at SET > Function > TX Band Plan, or from the USB
  console (`tx region us|ca|uk|eu|jp`), with Transmit OFF.
- **Wi-Fi** (only if no network is chosen): **WLAN SET** opens SET > WLAN
  Set, where you pick the network and type its password, then comes back
  here; or edit `WIFI.TXT` in `\IC-705` on the card from a PC.
- **Digital voice IDs** (shown while a DMR, NXDN or P25 ID is not set): what is
  saved; EDIT opens SET > DV My Station to type them, then comes back.
- **Accounts** (shown while Call Lookup is OFF): which logins there are and
  where each goes ([Call lookup](#who-is-this-station), [log uploads](#sending-to-qrz-eqsl-hamqth-and-wavelog)). No password is asked for or shown there.
- **SD card** (always): that the card is in and that ShackBox reads and
  writes its settings, with the card's size. If there is no card, or the
  settings could not be saved, it says so and suggests another card (a
  fake or failing card loses logs). It only reads this; it makes nothing,
  formats nothing and never scans the whole card.
- **All set**: a summary. **FINISH** closes it.

The wizard never turns Transmit on, never changes Max TX Power or RF
POWER, and never widens the band plan: it leaves Transmit as it is
(OFF until you turn it on in SET > Function > Transmit). FINISH, SKIP or EXIT mark it seen (byte
939 of the settings). Status: **Page checked on the radio** (December 2026).

### RADIO

MENU > RADIO: the radio's own pages. SCOPE, AUDIO, VOICE MEM, METER, SWR /
MEMORY, SCAN, MPAD, RECORD, PRESETS.

#### MEMORY

MENU > RADIO > MEMORY. The memory channels: touch one to tune to it; **WRITE**
stores the frequency and mode now (its name stays), with its repeater
shift (DUP-/DUP+ and the offset), its CTCSS or DCS tone and squelch and
its FM-N width on FM and the digital voice modes; **CLEAR** empties a
channel (SURE? to confirm). Tuning to a channel sets all of these on the
radio, the way you would by hand -- it never keys up by itself (the
transmit check still decides when PTT is pressed). The list shows a short
tag for each channel's shift and tone (`-`, `+`, `T`, `TSQL`, `DCS`, `N`),
`SPL` for split and `RPT` for a D-STAR repeater.

**From the main screen:** touch **VFO A** (or VFO B) to go to a memory channel,
the one used last or else the first stored; the label then says **M-CH** and its
number. Touch it again to go back to the VFO. The microphone's V/M key does the
same. Checked on a radio (2026-12-31).

**Split and D-STAR in a memory.** WRITE with SPLIT on keeps the transmit
frequency with the channel, if the radio could use it from there. Tuning to
the channel turns SPLIT on with that frequency; a channel without split turns
SPLIT off, so an old transmit frequency is never left behind. WRITE in DV
keeps MENU > DV > CS's UR, R1 and R2; tuning to the channel sets them again. A DV
memory made before this has none and leaves yours alone. V/M back to the VFO
brings back your own SPLIT and call signs. The transmit checks are the same
as when you set these by hand: a D-STAR repeater with an offset is still
refused at PTT, and split to another band needs SET > Function > Cross-band
Split. PC-tested, radio check pending.

The frequency, mode and name are kept in `\SHACKBOX\CONFIG\MEMORY.CSV`;
the shift, tone and width beside them in `\SHACKBOX\CONFIG\MEMEXT.CSV`,
the same file the CHIRP import writes. Status: **Not yet tested on the
radio** (the extras are new in this build; earlier builds held frequency,
mode and name only).

**Coming from Open705.** Open705 0.8.0 keeps its memories in a `MEMORY.CSV`
too, with groups and up to 1,000 channels. ShackBox reads it: the first 100
channels become CH 1 to 100, in the file's order. At the first change to a
memory, Open705's file is kept as `MEMORY.705` in the same folder, with all
its channels. Group names are not used. PC-tested, radio check pending.

#### MEMORY > SAVE TO REPEATERS

After **WRITE** in FM or a digital voice mode, a **SAVE TO REPEATERS** key
stands over the list for 10 seconds. It puts the repeater you are on into
your own list, `REPEATER.CSV` (see [REPEATER.CSV](#repeatercsv)), which
[RPT DIR](#rpt-dir) and ROUTE read:

1. The radio reads the list. If a repeater is there on this frequency, it
   shows it: **REPLACE** changes that line, **CANCEL** leaves all as it was.
   When its shift, tone or mode is another one, it may be another repeater
   on the same channel, so **ADD** is offered too.
2. Type a name (24 characters). Left empty, a line replaced keeps its own.
3. With a GPS fix it asks whether to save **where the radio is now** as the
   repeater's place. **NO** leaves the place out (a line replaced keeps
   its own); without a fix it is left out unasked. Say YES only near the
   repeater: RPT DIR works out the distance from it.

Saved: the output frequency, the shift, the tone or DCS code, the mode (FM,
NFM, DSTAR, DMR, YSF, P25, NXDN, M17) and the name. Not saved: that the
squelch is TSQL (it comes back as TONE), a DCS code's reversed polarity, and
D-STAR call signs. The list before the change is kept as `REPEATER.OLD`, and
your other columns, comments and lines stay as they are. If your list has no
column for the shift or the tone, the radio names the column and writes
nothing. Nothing here transmits. Status: **PC-tested, radio check pending**.

#### MEMORY > CHIRP

The **CHIRP** key on MEMORY opens a panel that brings channel lists in from
and out to CHIRP's generic CSV file, `\SHACKBOX\CONFIG\CHIRP.CSV`. (On a
card from an older build, `\IC-705\CHIRP.CSV` is moved there once at
start; the old copy is kept as `CHIRP.OLD`.)

- **IMPORT** reads the file and changes nothing yet. It says how many rows
  there were, which channels would be written (`1-12, 100`) and how many of
  them hold a channel now (they are replaced), the rows refused with their
  line and the reason (`line 15: mode`), the channels marked
  **receive-only** (Duplex off, or the receive or transmit frequency outside
  the amateur bands of the plan in force), and what was not kept (Power is
  never imported; a D-STAR route is kept on a DV channel if the radio
  would take it, else said).
- **IMPORT again** writes them. First it copies `MEMORY.CSV` to
  `MEMORY.OLD` and `MEMEXT.CSV` to `MEMEXT.OLD`. If a copy cannot be made,
  nothing is changed and the panel says so. Then the channels go in. Only
  the channels the file names are written; the others stay.
- **CANCEL** changes nothing.
- **EXPORT** writes every channel to `CHIRP.CSV` with its shift or split,
  tone, narrow FM and D-STAR calls (REPLACE or CANCEL if the file is there).
- **BACK** (or EXIT) closes the panel.

What the file had is kept beside the channel in
`\SHACKBOX\CONFIG\MEMEXT.CSV`. The radio now uses the repeater shift
(duplex and offset), the CTCSS/DCS tone and squelch and the FM-N width
when a channel is recalled; the skip, the receive-only mark and the
comment are kept in the file but the radio does not act on them. The
receive-only mark is a note, not a lock; the transmit check decides when
PTT is pressed, as for any frequency. When you re-store a channel with
WRITE, its line is written fresh from the radio (any comment the import
had on it is dropped); channels you do not re-store keep their line as it
was.

An import never touches the transmit switch, the power cap or the band
limits, and never tunes the radio. CHIRP itself does not support the
IC-705, so this uses CHIRP's generic CSV (File > Export to CSV in CHIRP).
See [CHIRP.CSV](#chirpcsv) for the columns. Status: **Tested on the
radio** (2026-12-22): a made-up 4-channel file, sent over USB with
`ic705_update.py CHIRP.CSV` (it lands in `\IC-705`; the next start moves
it to `\SHACKBOX\CONFIG`), was imported: the preview named channels
97-100, none in use, and one receive-only; IMPORT again kept `MEMORY.OLD`
and wrote them. Not yet tried with a file from a real CHIRP.

![MEMORY > CHIRP: what IMPORT would do, before anything is written](../site/manual/img/chirp-import.png)

#### Browser tools on the site

A few jobs are easier on a big screen with a keyboard. ShackBox puts four
browser tools on its website at `https://shackbox.app/tools/`, the same
tools the radio serves from its own Wi-Fi page, so you can use them with no
radio. Each runs entirely in your browser: your files are read with a file
picker and leave as downloads; nothing is uploaded and nothing is fetched.

- **Memory editor** (new in rc.3: PC-tested, radio check pending). The
  radio's 100 memory channels in a table on your computer. In Chrome or Edge,
  connect the USB cable and press **Read from the radio**, edit, then
  **Send to the radio**: the radio checks every line, keeps its old list if
  one is wrong, and uses the new list at once. If a memory was changed on
  the radio meanwhile, nothing is sent. Any browser can edit the card's
  `MEMORY.CSV` and `MEMEXT.CSV` instead. It also opens an Icom memory file
  (saved by the IC-705's own firmware to the card's `Csv` folder, or by
  Icom's programming software CS-705: choose **Memory CH** there before you
  export as CSV). Any other file, a call sign or repeater list or CS-705's own
  `.icf`, is named and nothing is changed; `.icf` files cannot be read yet.
  The Icom file's channels become 1 to 100 in the file's
  order, with shift, split, tone, narrow FM, skip and a D-STAR channel's
  UR, RPT1 and RPT2. Channels past 100 are left out, and data mode comes in
  as voice; the page says so.
- **Code plug builder.** One code plug for every mode (FM, D-STAR, DMR,
  YSF, P25, NXDN, M17). Drop in your AnyTone, OpenGD77, Baofeng
  DM-32UV, Icom or CHIRP exports, or the files
  [Codeplugger](https://github.com/jimdawdy-hub/codeplugger) by KQ9I makes,
  and it merges them into the card files. It also reads a **repeater
  directory** you have: a club's list in PDF or text, or Google Earth files
  (KML, KMZ, or a ZIP of them by state). Choose states, or a grid square and
  a distance. Analog FM repeaters go in, with a zone for each state. Where a
  list has no input frequency, the band's usual offset is used and the
  channel's comment says "usual offset assumed": check it before you
  transmit. A scanned PDF or one with a password cannot be read. In Chrome or Edge,
  **Send by USB** puts the finished code plug on the radio's card over the
  cable (v1.0.0-rc.3 or later); the one the radio has goes to your downloads
  first. It also exports back to
  CHIRP, AnyTone, OpenGD77, an Icom D-STAR repeater list, an **Icom memory
  CSV** (CS-705 / the IC-705's `Csv\MemoryCh`) and a **Yaesu FTM-6000 ADMS
  CSV** (analog FM/AM), plus a plain report of what each radio's file cannot
  hold. The two Yaesu/Icom-memory exports are written from the published
  file descriptions; they have not been checked against a real CS-705, IC-705
  or ADMS, so load the result into the radio's own software and look before
  you rely on it.
- **Map maker.** Turns an OpenStreetMap `.osm.pbf` extract into a ShackBox
  offline map file for the MAP app.
- **Presets editor.** Edits your `PRESETS.TXT` one-tap presets.
- **Theme editor.** Designs a theme file for a card pack, previewed at the
  radio's real screen size.

The card files these make go in `\SHACKBOX\CONFIG` (or `\SHACKBOX\MAPS` for
a map). Nothing a code plug or preset holds lets the radio transmit where it
may not: the transmit guard checks every channel again at key-up.

#### The squelch

SQL is 0 to 100 %. In FM (FM and FM-N), with ShackBox's own SHARC program
(DSPPROG.BIN), it is a noise squelch, as stock's: the SHARC measures the
noise above the voice band (the hiss of an empty channel) and the squelch
opens when a signal quiets it.

- 0 %: always open.
- 1 to 49 %: the noise squelch alone. Low settings open on weak, noisy
  signals; at 49 % it wants a fairly clean signal (about 20 dB SINAD). It
  opens about 30 ms after a signal comes and closes about 150 ms after
  it goes (up to about half a second in the narrowest filter), with 3 dB
  between the opening and closing points (less under 12 %) so a weak signal
  does not chatter. A strong station's speech never closes it.
- 50 % and up: the noise squelch at its tightest and the S-meter squelch
  too: 50 % any S-meter reading, about 75 % S9, 100 % about S9+60 dB.

The audio fades out over 5 ms when it closes, with no click.

In AM it works the same way: the SHARC program looks for a carrier, and SQL
says how far over the noise it must be. 20 to 30 % is the usual setting: an
empty channel is silent, and a carrier opens it from about 4 dB over the
noise, before speech on it is easy to read. Turn SQL to 0 to hear everything,
for a weak short-wave station too. Two stations of the same strength at once,
about 400 Hz apart, can close it. A strong signal without a steady carrier
(FM, SSB or digital heard in AM) now stays silent, also at 50 % and up, where
the S-meter alone opened it before: SQL 0 lets it through. Tested on the
computer with made-up signals; not yet checked on a radio.

In WFM, SSB and CW, SQL is the S-meter squelch only (open below 50 %). With
stock's SHARC program, or a DSPPROG.BIN from before this, FM or AM is the
same (no such reading). FM's noise squelch is built and tested on the PC on
synthetic FM.

Packet, the digipeater and the APRS timed beacon wait for a clear channel
before they send. APRS's **BEACON** key does not wait: you press it, it goes, so
listen first. They send in FM only, never in AM, whatever SQL is.

#### SCAN

MENU > RADIO > SCAN, or the SCAN key: PROGRAM SCAN and MEMORY SCAN, with HOLD, SCAN
and RESUME; a scan runs on the main screen and any key stops it, but not the
AF knob: push it to set SQL while the scan runs. Turn SQL up
until the noise is quiet first (about 25 % in FM and AM): with the squelch
open on everything (SQL 0) the scan stays on the first channel, and the page
says "SQL open: push the AF knob, turn SQL up". In the digital voice modes
(DV, DMR, P25, NXDN, YSF, M17) SQL does not matter: the scan stops where the
mode's decoder finds a signal, and takes just under a second for an empty
channel. Status: **Tested on the radio** (earlier build); digital channels:
**PC-tested, radio check pending**.

#### SCAN > SCANNER

A scanner for public safety, weather and other channels, receive only.
SCAN's **SCANNER** key opens it and starts scanning.

- **SOURCE** (top right; its second line says what is scanned now) opens
  the choice, kept for the next time. Each of your lists and each built-in
  set is a key: touch it to turn it ON (blue) or OFF. All that is ON is
  scanned together as one pass, and the panel says how many channels that is
  and about how long a pass takes. **SETS** and **LISTS** change between the
  two halves of the panel. The radio never starts a scan by itself.
  - **Your lists**: **SCANNER** is the first,
    `\SHACKBOX\CONFIG\SCANNER.CSV`; up to 8 more are files in
    `\SHACKBOX\CONFIG\SCAN\`, one each, in the same format (see
    [SCANNER.CSV](#scannercsv)). Each has up to 200 channels in up to 8
    groups, and keeps its own groups, lockouts and times; lists that are on
    together may have 600 channels. A channel in two lists is scanned once.
    There is one priority channel for all: the first. With SCANNER alone on
    and no such file, the memories are scanned.
  - **+ NEW** makes an empty list: type its name, up to 8 of A-Z, 0-9 and -.
    **EDIT** and a list: **RENAME** it, or **DELETE** it (touch twice). A
    deleted list stays on the card as `NAME.OLD`; name it `NAME.CSV` again on
    a PC to have it back. SCANNER itself cannot be renamed or deleted here.
  - **MEMORY** (scanned alone; touch it again and your lists are as they
    were): the memory channels in FM, AM or a digital mode, in groups by
    band: HF, LOW VHF, AIR, 2 M, WX (the weather channels), VHF, 70 CM, UHF.
    Turn off the groups you do not want.
  - **BAND** (scanned alone too): every channel between two frequencies. Type it in MHz, with a
    step in kHz after a slash: `144-146/12.5`. With no step: 25 kHz in the
    airband, 5 kHz on short wave and on 144-148 MHz, else 12.5 kHz.
    `118-137/8.33` is exact. It scans in AM in the airband, else in the mode
    the radio was in (FM if the scanner does not take that one). Both ends
    must be in 0.03-200 MHz or both in 400-470 MHz; at most 2400 channels. The
    scanner leaves an empty channel as soon as the receiver says nothing is
    there (6 to 7 channels a second, measured on the 2 m FM set; 3 before),
    so a short band is still heard better than a long one. While it goes
    from channel to channel the scope is drawn about twice a second only; on
    a signal it follows at once.
  - **Built-in sets**, from published band plans, those of your radio's
    region: **2 m FM** and **70 cm FM** (repeater outputs and simplex),
    **MARINE** (ships and coast stations), **AIRBAND** (118-137 MHz, AM), and
    in the US and Canada **NOAA WX** and **FRS GMRS** (MURS too), in Europe
    **PMR446**. They are lists of channels, not of stations: no repeater or
    agency is in them, and where your area uses other steps, use BAND.
  - **ADD** puts one channel in a list, under a name you type (with more than
    one list on, it asks which): the
    channel being received or held, or, when that is from the list already or
    there is none, the one the radio was on before the scan. The key says
    which. A frequency in the list already is not added again. The list
    before it is kept as `SCANNER.OLD` (`NAME.OLD`).
- The top line says SCANNING, RECEIVING, PRIORITY, HOLD, ENCRYPTED: skipped,
  or ALL GROUPS OFF; under it the channel's name, frequency, mode and
  group, and for a DMR, NXDN or P25 call the IDs ("TG 100 from 1234567").
  On a digital channel it also shows the code heard (`NAC 293`, `CC 1 TS 2`,
  `RAN 5`) and what the signal is: VOICE, DATA, or NO SYNC (a carrier
  without the mode's frames).
- A digital channel (P25, DMR, NXDN, DV, YSF) is stopped on when its decoder
  finds the mode's signal there, whatever SQL is. An empty one takes just
  under a second, so a list of digital channels goes much slower than one of
  FM channels; FM and AM channels in the same list are as fast as ever. If
  the priority channel is digital, every look at it takes that long too, and
  interrupts the call you hear: use a longer `PRIORITY_S`, or none.
- With more than one list or set on, the line under the name says which one
  the channel is in, before its group: `FIRE: COUNTY`.
- One key per group: touch it to turn the group off (amber, struck through)
  or on. With more than one list on, the key at the right has the name of the
  list whose groups are shown; touch it for the next one's. While any is off, a key under SOURCE says how many; touch it to
  turn them all on.
- **Only weather?** A weather transmitter never stops, and the scanner stays
  60 s on a carrier that does not stop. With two weather channels in reach,
  nearly all the time goes to them. Turn the weather group off, or use
  LOCKOUT on them; weather alone is the NOAA WX set.
- **STOP / START**, **HOLD** (stay here), **SKIP** (leave it for a minute),
  **LOCKOUT** (never stop here again), **UNLOCK n** (clear every lockout).
- The priority channel is looked at every 2 s. A carrier open for 60 s is
  skipped for 60 s. After a signal ends, scanning resumes in 2 s. These
  times, and the time each channel is listened to, can be changed with
  `SET` lines in the file.
- A channel with a **CODE** stops only for calls with that code; a call
  with another code is passed by (OTHER CODE: skipped, not logged).
- A channel whose mode is **AUTO** is looked at in FM, so its squelch must be
  set as for an FM channel (not SQL 0, no tone squelch). It tries the radio's decoders in turn (P25,
  DMR, NXDN, NXDN-N, YSF, D-STAR) when its squelch opens, and keeps the
  first one that hears the mode's frames. The page shows, for example,
  `AUTO DMR`. If none is found in about 4 s, it plays the signal as FM
  and shows NO SYNC. The mode found is tried first next time.
- 824-849 and 869-894 MHz (US cellular) are never scanned: such a line in
  the file is skipped, and memory channels there are left out.
- Encrypted P25 calls are never decoded. DMR's are muted as soon as the
  call's own mark is received; a few radios may not set it (see "DMR
  networks").
- Leaving the page leaves the scanner running (a chip at the top of the
  main screen); touch the chip or press any key to stop it
  (the AF knob does not: push it to set SQL).
- What was heard is logged to `\SHACKBOX\LOGS\SCANLOG.CSV`.
- Groups turned off and lockouts are kept while that list (or the memories)
  stays the same. The radio keeps them, and which lists are on, in its own
  file `\SHACKBOX\CONFIG\SCAN\STATE.TXT`, never in your lists. In a BAND or a built-in set they last until the
  scanner stops.

No agency's frequencies ship with ShackBox: you write your own list. A trunked
system (one control channel moving its calls around a pool of frequencies)
is followed by a separate trunk-following mode, not by this plain scan: P25
Phase 1 and Phase 2, DMR Tier III and NXDN Type-C. That following is built
and tested on the PC (receive only, clear calls only) but not yet wired into
a page on the radio; see [SCANNER.md](SCANNER.md). Check the law where you
are (see
[Band and legal notes](#band-and-legal-notes)). Status: **PC-tested,
radio check pending**: several lists, SOURCE and ADD, the groups, the CODE column, the SET lines, AUTO,
digital channels judged by their decoder
and the cellular block have not yet been checked on a radio. Receive only.

![SCAN > SCANNER receiving a made-up channel](../site/manual/img/scanner-receiving.png)

#### MPAD

MENU > RADIO > MPAD, or the MPAD key: a memo pad of frequencies; **WRITE** adds the
current one, **CLEAR** removes one (SURE?). Kept in
`\SHACKBOX\CONFIG\MPAD.CSV`. Status: **Tested on the radio** (earlier build).

#### METER

MENU > RADIO > METER: the meters. Po, SWR, ALC and ID read while transmitting; the
page marks which work now (RX only, TX only). TEMP is the final amplifier's
sensor, in its own numbers, with marks where the power goes down and where
transmit stops ([What else protects the
transmitter](#what-else-protects-the-transmitter)). Status: **Tested on the
radio** (earlier build); TEMP on a computer only.

#### SWR

MENU > RADIO > SWR: the SWR and output power of the last transmission ("No
transmission since power-on" until then). **START** sweeps the band and draws the SWR; **STOP** ends it. **The sweep transmits**, at its own 5 % of full power whatever the Max TX Power rows say, and needs Transmit ON. STEP and BAR say "not yet". Status: the page **Tested on the
radio** (earlier build); the sweep: **Transmit: bench only**.

#### AUDIO

MENU > RADIO > AUDIO: an audio scope of the receive audio, with SPAN, REF, TIME and
NOTCH, and PEAK and RMS in dBFS ("squelch closed" when the squelch is
shut). Status: **Tested on the radio** (earlier build).

#### RECORD

MENU > RADIO > RECORD: records the receive audio as 16 kHz mono WAV files,
`RECnnnnn.WAV` in `\SHACKBOX\RECORD\`. **REC** starts, **STOP** stops,
**DELETE** (press again to confirm) deletes. Free space is shown. Playback
on the radio: "not yet" (copy the files to a PC). Instant replay's saves go
here too. Status: **Tested on the radio** (earlier build).

#### SCOPE

MENU > RADIO > SCOPE closes the menu and shows the band scope.

#### VOICE MEM

RADIO > VOICE MEM: eight short clips of what you hear (up to 20 s each),
kept on the card and played through the speaker.

- Touch a row (or MULTI) to pick a memory. **REC** records the receive
  audio into it, **STOP** ends; **PLAY** plays it; **DELETE** (twice within
  3 s) removes it.
- **SEND** puts the clip on the air once Transmit is ON (**Transmit: bench only**, not yet checked on a radio). There is no microphone recording.
- Files: `VMEM1.SBV` to `VMEM8.SBV` in `\SHACKBOX\RECORD\`.

Status: **PC-tested, radio check pending**.

#### PRESETS

RADIO > PRESETS: one-tap presets such as "FT8 40m" or "2m APRS". A touch
on a row checks the preset against the receiver's range, tunes the
frequency, mode and filter, and opens that mode's page. What else a preset
carries (FT8 offset, keyer speed and pitch, APRS path, repeater shift,
CTCSS tone, DCS) is shown, not set, when you tune it. **A preset never
turns transmit on, never keys and never changes the power.** Your list is
`\SHACKBOX\CONFIG\PRESETS.TXT`; with no file, 5 shipped presets are shown.
Refused lines are shown with their line number.

Edit the list on the radio. Turn the MULTI dial to pick a preset (the row
highlights) without tuning it, then:

- **NEW** makes a preset; **EDIT** opens the picked one. The editor shows
  Name, Frequency, Mode, Filter and the page it opens, and the mode
  settings that bear on it: FT8 offset on an FT8 preset; keyer WPM and
  pitch on CW or the KEYER page; APRS path on an APRS preset; repeater
  shift, CTCSS tone and DCS on FM. Touch Name or a number to type it;
  touch Mode, Filter, the page, the shift, the tone or the path to step
  it (the MULTI dial steps the last one you touched, both ways).
- **SAVE** keeps the preset (a bad name, frequency or setting is refused
  and said) and writes the whole file; **CANCEL** or the return key goes
  back to the list without saving.
- **DELETE** drops the picked preset and writes the file.
- **+ RPT** adds the nearest repeaters as presets, named like
  `N0CALL 146.940` with the output, shift and tone, from your last search
  on the **RPT DIR** page (open it first so it has a search to use).

Status: **simulator-tested, radio check pending** (the list, the editor,
SAVE, DELETE and + RPT run in the screen simulator; not yet on a radio).

### DV

MENU > DV: digital voice, on two pages of tiles. CS, CD, DR, DV MEMORY, RPT
DIR / DV GW, NET VOICE, DV A-RPLY, PICTURE, SETTINGS; and CODE PLUG, FREEDV,
dPMR, P25 TRUNK. **SETTINGS** lists SET's four digital voice pages ([DV
Set and DV Repeater Monitor Set](#set--dv-set-and-set--dv-repeater-monitor-set),
[DV Modes](#set--dv-modes), [DV My Station](#set--dv-my-station)); each
goes back to that list, and the list to the folder. NET VOICE has its own
section, [NET VOICE](#net-voice), and so have dPMR ([SET > DV Modes >
dPMR](#set--dv-modes--dpmr)) and the modes themselves ([Digital voice
modes](#digital-voice-modes)).

#### DV MEMORY

MENU > DV > DV MEMORY: your D-STAR repeater list, `\SHACKBOX\CONFIG\RPT.CSV`
(you write it; none ships). **USE** sets R1 and R2 (and UR CQCQCQ) and
tunes the receiver; **GROUP** filters by group; **NEAR** sorts by distance
(a GPS fix and LAT/LON in the file needed). Nothing transmits from this
page. See [RPT.CSV](#rptcsv). Status: **PC-tested, radio check pending**.

#### CS

MENU > DV > CS: the D-STAR call sign settings UR, R1, R2, MY and Note, with EDIT,
CQ, RX>CS (the last caller heard) and DIRECT (simplex). Status: **PC-tested, radio check pending**.

#### DV DASHBOARD

QUICK > DV DASHBOARD in the digital voice modes, or **DASHBOARD** at the top
left of the RX HISTORY: who is talking, to be read across the shack. The call
sign (or the ID) is as large as fits, with the mode, the time slot, colour code
or NAC, the country's flag from the call sign, the name and place when they are
known, a D-STAR message in amber, the talk group, the signal and how long the
call has lasted. **ON AIR** is a call your receiver hears, **NETWORK** one that
comes over the hotspot. Between calls the last one stays, dim. Under it are the
last four heard; a touch on any of them opens its station page. The MAIN dial
goes on tuning the radio. **HISTORY** opens the whole list, EXIT closes the page.
It never transmits. Status: PC-tested, radio check pending.

#### CD (RX HISTORY)

MENU > DV > CD, or QUICK > RX History: the last 100 digital voice calls (mode,
caller, name or message, to whom, how long, how long ago). Touch one for
DETAIL, hold one (or **STATION**) for [its station page](#who-is-this-station); CLEAR empties the list. Kept in `\SHACKBOX\CONFIG\CALLLOG.BIN`.
Status: **Tested on the radio** (earlier build).

#### Calls to you (call alert)

When somebody calls **your** call sign or ID in a digital voice mode, a note
comes up over whatever page is open ("Q0ABC is calling you", the mode and the
time), with a short beep, and **CALL** stays on the status bar until you have
looked. Touch the note for the caller's [station page](#who-is-this-station);
touch CALL, or QUICK > Calls to You, for the last 6 callers. Calls off the air
and over the hotspot count alike. SET > Function > Call Alert: ON (by
default), NO BEEP or OFF. **It never transmits and never answers.**

| Mode | You are told of |
|---|---|
| D-STAR | a call with your call sign in UR |
| DMR | a private call to your DMR ID. Not the "Call Alert" button of a handheld: each maker sends its own and it is not in the published standard |
| P25 | a unit-to-unit call to your ID. Not P25's own call alert message (not decoded) |
| NXDN | an individual call to your ID |
| M17 | a call to your call sign, off the air |
| YSF | a call to your call sign, off the air; most Fusion radios send ALL, so seldom |
| dPMR, FreeDV | nothing: no address of yours to compare |

Set your call sign and IDs first (SET > My Station, SET > DV My Station).
Talk group calls are not calls to you. A caller who keys again and again
beeps once; there are at most 5 beeps in 10 minutes. An encrypted call shows
only that it came. While a card app runs there is no alert. More:
[docs/CALL_ALERT.md](CALL_ALERT.md). Status: **PC-tested, radio check
pending**.

#### DV A-RPLY

MENU > DV > DV A-RPLY: D-STAR auto reply (OFF, ON, VOICE, POSITION) and the
calls to you in the RX HISTORY. With Transmit ON it answers a call to you by itself, so turn it on only while you are at the radio.
It waits for a clear frequency (also for stations that are not D-STAR), and after
10 seconds without one it does not answer (new in update 10). Status: **PC-tested, radio check pending**; sending: **Transmit: bench only**.

#### DV GW (HOTSPOT)

MENU > DV > DV GW: the built-in hotspot. A handheld talks to the IC-705 on one
simplex frequency, and the IC-705 talks to a network over Wi-Fi. Half
duplex: one call at a time.

The page shows its state in colour (new in update 10; tested on the computer,
radio check pending). Each mode has a box: grey not used, green linked, amber
trying, red refused or failed. The box beside them has the network, a bar in
the same colours with the state in words, and the server or the reason of a
failure. Below are who is talking and the last stations heard.

A refused DMR login says which step was refused: the DMR ID, the password or
the setup (colour code, frequency, options). The server gives no reason of its
own, so check what the line names. "No answer" means nothing came back: a
wrong SERVER, no Internet, or a network that blocks it.

**SAVED** (touch the network's box) keeps up to 12 hotspot setups by name, for
your favourite talk groups, rooms and reflectors: SAVE keeps the one of now,
USE takes the chosen one, DELETE asks for a second touch. The one in use is
green. Each keeps the network, server, port, talk group, module, slot, colour
code, ESSID and options. Passwords are not in it (each stays with its server),
nor are the frequency and the RF settings, so USE never turns a transmitter on.
With LINK on, USE moves the link to the new network. The list is
`\SHACKBOX\CONFIG\HOTSETS.TXT` on the SD card.

**LIVE** (the key beside TERM) is one page to watch the hotspot and to choose
what the radio is. **PC-tested, radio check pending.**

- The map shows day and night, your own place (the cross) and the last
  callers: green with a line to you while one talks, red after that. A hollow
  dot is placed by its call sign's country or district only, so it is not
  where the station is. Right of it are UTC, your local time, a line for each
  network's link, and the last calls; touch a call, or its dot, to see it on
  the map and below. Without `WORLD.MAP` on the card the land is missing.
- The large line is who talks now, or talked last: name and place (from the
  call signs by DMR ID, below), mode, time slot or reflector, talk group and
  time. **gaps 2%** means that 2 of 100 voice frames did not come in time. The
  networks do not say a bit error rate. Touch the call for its station page.
- The top row has your first five **SAVED** setups, one touch to go there; the
  key at its right opens the whole list. A setup never changes a switch.
- The mode key is lit for what the radio is now:
  - **RADIO**: an ordinary radio. The link, TERM, RELAY and RF TX are off, and
    you get back the frequency, mode, shift and tone from before HOTSPOT
    (unless you have tuned elsewhere, or came from a code plug channel). A
    shift, tone or call sign you changed meanwhile stays as you set it.
  - **TERMINAL**: the radio itself is the handheld. Your microphone and PTT go
    to the network over Wi-Fi. RELAY and RF TX are off: nothing goes on the
    air.
  - **HOTSPOT**: it relays for your handheld. **This transmits.** It first
    shows the network and talk group, the frequency, TX MODE, TX POWER and
    time limit, and what is still missing, such as Transmit OFF, no FREQ, a
    FREQ outside the band or your licence class, or no DMR ID. **START** then
    tunes the radio to FREQ in TX MODE, simplex, and turns LINK, RELAY and RF TX
    on. If a value shown was changed meanwhile, START shows the question again
    instead. The handheld must be in the same mode, and every call still goes
    through the whole transmit check.

  None of the three is lit when you set the switches another way, for example
  LINK alone to listen. The link stays when you change between TERMINAL and
  HOTSPOT. After a power-on it is always RADIO. What START turned on is not
  saved: it ends with LINK off, RADIO, TERMINAL or the power switch, and a later
  LINK ON only listens. Until then a room touched in [NET VOICE](#net-voice)
  goes on the air too, without a question. SETUP shows RELAY and RF TX ON
  meanwhile; a touch on one of them turns that one off. RELAY and RF TX that you turned on in SETUP yourself are
  saved, and LINK ON uses them again; RADIO and TERMINAL turn those off too.
- **RPT DIR** opens the [repeater list](#rpt-dir): touch one to go to its
  frequency, shift and tone.

- **LINK** links to the network chosen in SETUP; HEARD and RECENT show who
  was heard; network calls play through the radio's own receive path. A
  dashboard is at `/hotspot` on the web page (it needs `CONSOLE_PASSWORD`,
  see [Wi-Fi](#wi-fi)). The hotspot needs Wi-Fi and SET > My
  Station's call (and DMR ID for DMR). LINK is refused while SCOUT runs
  (one receiver).
- **SETUP**, network page: NET (DExtra for D-STAR, DMR, YSF, M17, P25 or
  NXDN), SERVER, PORT, PASSWORD (shown as stars, never logged; the DMR
  password can also come from `\SHACKBOX\CONFIG\HOTSPOT.TXT`), OPTIONS (DMR
  talk groups as the network takes them), SLOT, CC, ESSID, FREQ (the
  hotspot frequency), MODULE (M17), POSITION (NONE by default, or the GPS
  position sent to the DMR network) and TG (the DMR talk group, and the
  NXDN reflector's talk group).
- **The three keys under LINK** belong to the network you chose. They only
  open or set what that network keeps; none of them links, unlinks or turns
  RF TX on, and EXIT leaves everything as it was.

  | NET | second key | MOD | HOST |
  | --- | --- | --- | --- |
  | DExtra (D-STAR) | the reflector, typed: `XRF012` or `XLX307` | the next module | its host, typed |
  | YSF, P25 | REFL: the list of rooms or reflectors | none: it says so | SERVER, typed |
  | M17 | REFL: the list | the next module | SERVER, typed |
  | NXDN | REFL: the list; its number becomes the TG | none | SERVER, typed |
  | DMR | TG: DMR has no reflector, so you type the talk group | none | SERVER (the master), typed |

  The list is `DVDIR.BIN` on the card (as SETUP > LIST); without that file
  the page says so. In HOST you can also type a name from your own
  `REFLECT.CSV`.
- **D-STAR reflectors.** With NET = DExtra, REFLECTOR takes an **XRF** name
  (XRF + three digits, such as `XRF012`) or an **XLX** name (XLX + three
  characters, such as `XLX307`), and MODULE the module letter. XLX
  reflectors run the DExtra protocol, so the radio links them the same way;
  an XLX reflector has no `xreflector.net` name, so give its HOST (typed, or
  in `\SHACKBOX\CONFIG\REFLECT.CSV`). In DV GW SETUP's **LIST** (the DV
  network directory), XRF and XLX reflectors are pickable; **REF** and
  **DCS** are shown greyed. ShackBox does not link **REF** (DPlus): a DPlus
  reflector links only a call sign registered in the D-STAR "US Trust"
  gateway system, which the radio cannot arrange on its own ("REF: needs
  D-STAR registration"). It does not link native **DCS** either: no openly
  published description of the DCS link exists to build it from ("DCS: no
  open link protocol"). An XLX reflector's **DMR** or **Fusion (YSF)** side
  can still be reached by setting NET to DMR or YSF and pointing it at the
  XLX reflector's DMR / YSF address and module.
- **P25 and NXDN** reflectors use no password: LINK joins the reflector
  over Wi-Fi (type its SERVER and PORT, and for NXDN a TG; no server list
  is shipped) and HEARD/RECENT show who is talking.
  - **P25 has sound**, from the reflector to the speaker, and to a P25
    handheld when RF TX is on. A call is heard only once it has said that
    it is not encrypted; encrypted calls are shown but never played.
    A handheld's call is **not sent to a P25 reflector** yet: some bytes
    of those packets are not explained anywhere, so it says "not proven on
    this network yet". The sound is checked on the computer, not yet with
    a live reflector.
  - **NXDN shows who is talking and the talk group, with no sound**: no
    published source says where the voice is in the packet. It is never
    relayed to RF. A recording of a real reflector can settle it
    (`tools/dv_capture.py`, docs/HS_NETWORKS.md).
- **SETUP**, RF page (the key left of return): each DV mode on or off,
  RELAY, RF TX, TX MODE, TOT (1 or 2 min) and HANG (1 to 20 s).
- **RELAY ON** sends the calls the radio hears on FREQ to the network (on
  another frequency, such as a repeater's, they stay there; with no FREQ set, on any):
  D-STAR to DExtra, DMR to DMR, YSF to YSF, M17 to M17, and NXDN reframed
  to DMR or YSF. This is not a transmission on the air. Anything else needs XCODE.
- **XCODE ON** converts the voice between modes, so a DMR handheld can talk
  on a D-STAR, YSF or M17 network and hear it back. All of D-STAR, DMR,
  YSF, NXDN, P25 and M17 handhelds are built. It is OFF by default, and
  whether the radio is fast enough is **not yet checked on a radio**.
- **RF TX** puts network calls on the air to the handheld. It is **OFF until you turn it on** in SETUP > RF, and not yet checked on a radio: first a dummy load, 1 % and a second radio decoding. DV GW shows "RF TX ON" while it may send. It
  goes through the transmit check like everything else: Transmit ON, Max TX Power, band plan, 2 minutes a call, 60 an
  hour, and Transmit OFF stops it at once.
  New in update 10: it does not send over somebody on the channel, FM or a mode
  it cannot decode included. It waits 2 seconds at most for a clear channel (the
  first words of the call are then not sent), else the call stays off the air
  and the page says "the channel is not clear". PC-tested, radio check pending.
- **SETUP > LINKS** (the third SETUP page), all OFF until you choose them
  and tested on the PC only:
  - **RF MODE AUTO**: with LINK ON the radio goes to FREQ and steps through
    the RF page's modes until it hears your handheld, then holds that mode
    for the call and the hang time. Turn on only the modes you use: each
    extra one can cost about half a second of a first call. LINK OFF gives
    you back your own frequency and mode. Turning the dial takes the radio
    back at once. FIXED: you set the mode, as before.
  - **NETWORKS 2 or 3**: more networks at the same time, from `NET2=` and
    `NET3=` lines in `\SHACKBOX\CONFIG\HOTSPOT.TXT`, for example
    `NET2=DMR,tgif.example.net,TG=31075,PREFIX=310`. Your talk group, then
    your mode, chooses the network. One call at a time; a call from one
    network never goes to another.
  - **FM IN**: a **plain FM handheld** can talk to the network. The radio
    turns its voice into a digital call with **your own call or DMR ID**.
    Set the radio to FM on SETUP's FREQ, simplex, with the tone squelch on
    TSQL or DTCS, and the same tone in the handheld; turn RELAY and XCODE
    ON. The page says what is still missing. A talk is 3 minutes at most.
    You are responsible for what goes to the network under your call, so use
    a tone and a frequency nobody else uses. OFF by
    default. **PC-tested, radio check pending.**
  - To hear the network **on the FM handheld**: SETUP's TX MODE **FM** (it is
    offered while XCODE is ON) and RF TX ON. **This transmits.** The radio sends
    your call sign in Morse after the first call, then every five minutes or so. Simplex
    only, RF MODE FIXED, and never with AllStarLink or EchoLink on.
    **Bench checked (2026-12-30)**; not yet heard on a handheld.
- **SETUP > LINKS > IDs**: the **call signs by DMR ID**, so that calls show a
  call sign, first name and place, not only a number. The page says how many
  are stored and the list's date. To get them, or newer ones:
  1. On a PC or phone, download **user.csv** yourself from
     `https://radioid.net/database/dumps` (about 17 MB). The radio does not
     fetch it: RadioID asks programs to register first, and ShackBox has not
     yet.
  2. Copy it, as it is, to `\SHACKBOX\CONFIG\USER.CSV` on the card (with about
     10 MB free beside it; 50 MB if the list is not in the order of its IDs).
  3. Touch **MAKE**. It may take a few minutes (not yet timed on a radio),
     with a bar and **CANCEL**; you may leave the page and use the radio. The list you had is used until the
     new one is whole and checked, also if the power goes. No restart needed.

  Then `USER.CSV` may be deleted. The last names in it are not kept. The list
  is for your own use: do not pass it on. On a PC the same is
  `python3 firmware/tools/ids_make.py user.csv IDS.BIN`; copy IDS.BIN to
  `\SHACKBOX\CONFIG`. A code plug with people in it is asked first.
  Receive only. **PC-tested, radio check pending.**
- **TERM** (Network Terminal) talks to the linked network on the radio's
  own microphone, never on the air.

Settings from an older build load with NET DExtra, RELAY off and RF TX
off, one network and RF MODE FIXED. Status: **Page checked on the radio** (2026-12-22: SETUP's network
and RF pages open, RF TX and RELAY off). Linking and relaying:
**PC-tested, radio check pending**; no network has been linked from a
radio yet. RF transmit: **Transmit: bench only**. Details:
`firmware/docs/HOTSPOT.md`, `firmware/docs/HOTSPOT_AUTO.md`.

##### Using the hotspot, step by step

1. Set your call and DMR ID in SET > My Station, and join Wi-Fi in SET >
   WLAN Set.
2. DV GW > SETUP: choose NET, type SERVER (and PORT if it is not the
   network's usual one). For DMR also the PASSWORD and TG.
3. Touch **LINK**. When it says linked, network calls play on the speaker.
4. To use a handheld: set FREQ (and CC for DMR) as the handheld's simplex
   channel, tune the radio there in the handheld's mode, and turn **RELAY**
   ON. Your calls now go to the network. Nothing is transmitted yet.
5. To hear the network on the handheld, turn **RF TX** ON and choose TX
   MODE. **This transmits**, at SETUP > LINKS > **TX POWER**: 1 % (about 0.1 W)
   until you change it, never above Max TX Power. Transmit ON, dummy load first, handheld on low
   power a few feet away. Never connect the handheld to the radio with a
   cable.
6. For a handheld in one mode and a network in another, turn **XCODE** ON.
7. For a plain FM handheld: SETUP > LINKS > **FM IN** (above).

##### DMR networks

BrandMeister, TGIF, FreeDMR and DMR+ hotspots use the same kind of login,
and SETUP has every field it needs. **None has been linked from a radio
yet.** One DMR network at a time, or up to three with NETWORKS.

- Use the **hotspot password** or security key from your account on that
  network, not the password you log in to its web site with.
- Several networks: give each server its own `DMR_PASSWORD@server=` line
  (see [Network Terminal mode](#network-terminal-mode)).
- Follow each network's own rules for hotspots.

- **Encrypted DMR calls are blocked**, from the network and from your
  handheld: not sent on the air, not sent to the network. The
  call shows **ENC**, and for a handheld's call the page says "not sent:
  encrypted".
  - ShackBox can only see it if the call says so (its privacy bit, or a
    privacy header). **Some radios' simple "basic privacy" may not say it.**
    Such a call looks like any other: it is passed on, and sounds like
    noise.
  - Do not use encryption on a handheld that talks to the hotspot: amateur
    rules in most countries forbid it.
  - A normal call is not delayed. If the hotspot comes in after a call has
    started, it passes nothing on for up to half a second, until the call
    has said that it is not encrypted. A very weak handheld can take longer,
    or not be passed on at all: go closer.
  - When you just listen to DMR, the speaker plays every call, a weak one
    too, until ShackBox knows that it is encrypted. Then it goes quiet to
    the end of the call. If you come in late you can hear a moment of noise
    first; on a weak signal it can last longer.
  - Tested on a computer only, not yet with a real encrypted radio.
- A network's call is ended after 4 minutes, so that one that never stops
  does not hold the channel.

##### Parrot: hear yourself first

A parrot records your call and plays it back, so nobody else has to
listen. On BrandMeister it is usually number 9990 as a private call: type
`9990P` in TG for Network Terminal, or call 9990 as a private call from the
handheld. Some networks want a talk group call instead: `9990`. Talk for a
few seconds, let go, and wait.

#### PICTURE

MENU > DV > PICTURE: D-STAR pictures received, kept in `\SHACKBOX\PICTURE\`. A
picture sent by an Icom radio, with voice or with TX ALL, is drawn part by
part as it comes in, with who sent it to whom, its size, its quality and how
much of it is here; it is kept as `DVPnnnnn.JPG` when the call ends, the parts
not heard grey. Heard again within 5 minutes, the rest of it or the whole picture sent
once more, the same file is completed. CAPTURE says which calls are also kept
raw, for tests: FAST those with fast data (TX ALL), ANY those with slow data
too; OFF keeps nothing, the pictures neither.

HISTORY shows the pictures kept, six at a time, the newest first, each with
its sender, the time and how much of it was heard (▲, ▼ or the dial pick
one; a touch on the one picked, or VIEW, opens it). In the viewer ZOOM goes
from the whole picture (FIT) to 1x, 2x and 4x; a zoomed picture is moved with a
finger, and the small frame in the corner shows which part is seen. ▲ and ▼
go to the next file, the return key goes back. There MULTI turned goes to the next file,
pushed it zooms, held 1 s it goes back.

DELETE (HISTORY and VIEW) asks first: the file picked (a raw one with its
text), or every raw file at once. What is deleted is gone from the card.

**Sending one**: SEND (beside the picture coming in, or in the viewer) makes
the picture ready to go out and shows it as it will be received, with the time
it takes. Size (160, 320 or 640 wide) and Quality (25, 50 or 75 %) make it
quicker or finer: 320 at 25 % takes about 40 seconds. ▲, ▼, the dial or MULTI
pick another picture; any baseline JPEG in `\SHACKBOX\PICTURE\` will do. The
SEND key there puts it on the air at once, to CQCQCQ with your DV callsign,
with fast data and no voice (as TX ALL does); it is STOP while it goes out.
It goes on when you leave the page (METER, the main screen): a strip on every
page says how much has gone, with its own STOP; a touch on it comes back here.
Tuning, another mode and Transmit OFF end it.

**Talking with it**: hold the PTT while the picture goes out and your voice goes
with it, as on Icom's radios; the picture goes on beside it, about four times
slower, and is fast again when you let go. If it is over first, the
transmission goes on until you let go. The page and the strip then say **MIC**
and the seconds left. PTT Lock keeps the microphone out.

- The radio must be in DV, with SET > Function > Transmit ON. Nothing but a
  touch on SEND sends: MULTI's push does not.
- One transmission is 2 minutes at most, 3 while you hold the PTT (or the
  Time-Out Timer, if that is shorter); it ends by itself just before. A longer picture ("126 s, 2x") goes in
  two: when the first ends, REST sends what is left. After STOP, REST does too.
- One after the other, a touch each; 60 an hour at most. If one does not go
  out, or is cut, the reason stays on the page until the next try.
- Try it first at the lowest power into a dummy load, with a second radio
  receiving.
- **Shut in this version**, until it has been checked on the bench: SEND says so. For a test,
  `dvtx unlock pic` on the USB console opens it until the next start.

**A picture coming in while another page is open** (Picture Alert): on the
main screen it is drawn small at the right, with its sender and how much is
here; a touch opens PICTURE, x closes it, and it goes 8 seconds after the end.
**PIC** stays on the status bar, on every page, until you open PICTURE (a
touch on it does). One short note says that a picture begins, two rising ones
that it is whole, a low one that parts are missing. SET > Function > Picture
Alert: ON (by default), NO BEEP or OFF. With CAPTURE OFF there is no alert.

Status: receiving and keeping **Tested on the radio**; the live
picture, HISTORY and ZOOM too. Picture Alert: PC-tested, radio check pending.
Sending: **Tested on the radio** (an ID-52 received them); talking with it: PC-tested only.

#### DR

DV > DR: D-STAR DR (repeater) routing, as far as this radio can.

- **FROM:** DIRECT (simplex), or a DV repeater from
  `\SHACKBOX\CONFIG\RPT.CSV` (nearest first with a GPS fix). A touch or
  MULTI picks; **USE** takes it: R1 and R2 are set, UR goes to CQCQCQ and
  the receiver tunes to the repeater's output in DV.
- **TO:** CQ, GW CQ, CALL (call sign routing), LINK (a reflector such as
  `REF001C`), UNLINK, ECHO, INFO. The route is kept as MENU > DV > CS's UR, R1
  and R2.
- **RX:** the last D-STAR call heard and its repeater.

The page keys nothing; the microphone PTT keys D-STAR as before, through
the same transmit guard. **USE** also sets DUP- or DUP+ and the offset
RPT.CSV gives the repeater, for that frequency only, and the transmit
frequency is shown in red. The PTT is refused unless it would transmit
exactly on the repeater's input. **A repeater with an input offset is still
locked** until its bench check; a simplex hotspot works as before.
Status: **PC-tested, radio check pending**; transmit: **Transmit:
bench only**.

#### RPT DIR

DV > RPT DIR: the repeaters nearest you from **your own list**,
`\SHACKBOX\CONFIG\REPEATER.CSV` (none ships; see
[REPEATER.CSV](#repeatercsv)). Nothing on the page transmits.

- From the GPS's position (or SET > My Station's grid): up to 16
  repeaters, nearest first: output, shift, tone, mode, distance and
  bearing, call and name.
- **RANGE** (25, 50, 100, 250 km, Any), **BAND** (All, 2 m, 70 cm, 6 m,
  10 m), **AHEAD** (only those ahead of you while moving), **RELOAD**.
- A repeater without a place in the list comes last, with no distance,
  whatever the RANGE; AHEAD leaves it out.
- Touch a row to tune to the repeater's **output** in its mode, with its
  shift and, in FM, its tone or DCS code set, as a memory channel sets them.
  A later PTT would then go to the repeater's input, if the transmit check
  allows it. A tone the radio does not have is left out, and the note shows
  `-`. While the radio transmits, a touch is refused.
- **SAVE** puts the picked repeater, with its shift and tone, in the first
  empty memory channel. To put one in the list from the radio: MEMORY >
  [SAVE TO REPEATERS](#memory--save-to-repeaters).

Status: **PC-tested, radio check pending**. Seen in the simulator:
a made-up list showed no repeaters there; to be checked on the radio.

#### P25 TRUNK (card app, receive only)
A receive-only follower for a **P25 Phase 1** trunked system, started from
MENU > DV's **P25 TRUNK** tile, on its second page (a card app, `\IC-705\APPS\P25TRUNK.BIN`; copy
it from the release's `IC-705\APPS` if your card does not have it). It parks
on a control channel, reads its trunking messages, and when a call is
granted on a talk group you chose it tunes the receiver to the voice channel
for the call and comes back to the control channel when the call ends.
**EXIT** returns to the DV folder and puts the radio back where it was.
- **Receive only.** While the page is open every keying is refused; nothing
  here keys or transmits. Encrypted calls are shown and **skipped, never
  decoded**. The US cellular bands (824–849 and 869–894 MHz) and any
  frequency the receiver cannot reach are refused and counted.
- You write the system into `\SHACKBOX\CONFIG\TRUNK.CSV` (see
  [TRUNK.CSV](#trunkcsv)): control-channel frequencies, the talk groups to
  follow (with names, priorities and lockouts), an optional NAC and timers.
  **No frequencies, talk groups or names ship with ShackBox.**
- The page shows the state (IDLE, HUNTING, CONTROL, CALL, HANG), the control
  channel and NAC, the site (WACN, system ID, RFSS, site), the counters
  (TSBK good/bad, calls, encrypted skipped, grants refused), the active call
  (talk group and its name, voice frequency, source unit), and a list of
  recent events (grants, calls, encrypted, control found/lost, site, and
  TSBKs it does not decode).
- Keys: **HOLD** follows only the active call's talk group (touch again to
  release); **LOCK** locks out the active talk group so it is never followed
  (kept in memory, not written to the file); **CLEAR** drops the run-time
  holds and lockouts and the event list; **RELOAD** reads `TRUNK.CSV` again.
- One receiver, so while a call is followed no other grants are seen.
  **Phase 2 (TDMA)** grants are shown but not followed, and hearing the
  decoded P25 **voice** of a followed call is a bench step in this build:
  the follower tracks the system and shows who is talking.
- Console: `p25t` (the state, the configured system and the counters).
The IC-705 receives 30–200 and 400–470 MHz, so it cannot reach the 700/800
MHz P25 systems most agencies use; a VHF/UHF P25 trunked system in range is
needed. Check the law where you are (see
[Band and legal notes](#band-and-legal-notes)). Status: **PC-tested, radio
check pending** — not yet tried on a radio or against a real system.

### DIGITAL

MENU > DIGITAL: the keyboard and weak-signal modes. FT8, JS8, JT9, WSPR, RTTY
/ PSK, OLIVIA, HELL, SSTV, WEFAX. JT9 and WEFAX are card apps: see [CWSKIM,
WEFAX and JT9](#cwskim-wefax-and-jt9-card-apps-receive-only).

Most of these pages, and those in CW, PACKET and LISTEN, decode the
receive audio as the speaker gets it, before the volume knob: **the squelch
must be open** (SQL to 0 for SSB work). Many need the UTC time (FT8,
WSPR, the logs): the GPS's, or indoors a PC's ([SET > Time Set](#set--time-set)). Pages that tune the radio for themselves put it back where
it was when you leave, where the text says so.

OLIVIA, JS8, ARDOP, WINLINK, WL GW, PC TX and FIELD DAY open on a radio, but
have not been used there for real: treat them as coming (see their sections below). Anything on
them that could transmit goes through the same transmit guard (Transmit OFF until you turn it on, and the Max TX Power ceiling: 100 % on a new install; set it to 1 % for the bench). All are open in this release, and most have never been measured on a radio: dummy load first.

#### FT8 (and FT4)

DIGITAL > FT8. Receives FT8, or FT4 (7.5 s cycles). **TUNE**
goes to the band's FT8 (or FT4) dial frequency in USB (FT8 on 60 m, with
Canada's transmit plan: 5.357 MHz). Decodes are listed,
with a waterfall; the GPS's time sets the slots, or a PC's where the GPS
has no fix ([SET > Time Set](#set--time-set)); with neither: "No UTC time: the GPS on". **CQ**, **REPLY** and **STOP** are the transmit keys: they send once Transmit is ON. CQ, or your call to a station, goes on every other slot until it is answered or you touch **STOP**: the radio does not stop it for you, so stay with it. A finished contact ends by itself. SET > Function > FT8 in Background keeps decoding with the page closed.
Status: receive **Tested on the radio** (earlier build); transmit: **Transmit: bench only**.

**PWR**, at the top right, shows RF POWER as it is now. Touch it and RF
POWER and MONITOR open over the page: turn MULTI for the power, touch
MONITOR to hear your own signal while it goes out. The return key, or a push
of MULTI, closes it and MULTI picks decodes again. The power never goes over
Max TX Power (SET > Function) or 5 W on the battery.

**VIEW**, on the title's line, chooses what the list shows. *Sort by* newest,
strongest, farthest, tone or call; *messages* all, CQs, or CQs and 73s;
*where* anywhere, other countries or other continents; *worked here* shown or
hidden (this band, from the log); the least signal; the least distance; only
the stations your awards need. *Filters* pauses them all with one touch. VIEW
turns cyan with a count while something is hidden, and a station calling you
is always shown. **MULTI** scrolls the list. The first messages of a slot
show as soon as they are found. (PC-tested, radio check pending.)

Each row shows who sent the message, with the **flag and country** of the
call. The message after it leaves that call out: "K1ABC -09" is a report to
K1ABC, "CQ" a call to all. The locator goes too where the row is short and
the distance is shown. The country comes from the call's prefix, so it is
where the call is from, not always where the station is; a "?" marks one the
prefix does not settle (a KH6 call may live on the mainland). **FLAGS** on the
VIEW page turns both off, and the messages show whole again. (New in rc.3,
PC-tested, radio check pending.)

#### WSPR

DIGITAL > WSPR: WSPR receive in 2-minute slots. **TUNE** goes to the band's
WSPR frequency in USB (0.4742 MHz when you are on 630 m, 5.3647 MHz on 60 m
with Canada's transmit plan); decodes show the
call, grid, power, SNR and drift.
**MARS** shows MarsChat text carried in WSPR frames. FT8 and WSPR share the
receiver's memory: close one to use the other. Status: **Tested on the
radio** (the page; earlier build); the decoder read real stations from
a band recording.

**TX** sends one WSPR transmission at the next even minute, then stops; press
it again for another. Two starts are at least about 4 minutes apart, and
there are at most 6 an hour. TX while it waits or sends stops it. A repeat
every 10, 20 or 30 minutes is written and stays locked until it has been
checked into a dummy load (#234).

**HOP** listens on several bands in turn, two minutes each. Touch the bands
to tick them (the ten HF bands at first; your choice is kept), then
**START**. The band changes only after a slot's signals have ended. With the
ten HF bands, 160 m is always minutes 00, 20 and 40, 80 m two minutes later,
and so on. Each band's key shows how many spots it gave and the farthest;
touch **HOP** again for the list, where the third column is then the band.
**STOP**, or leaving the page, puts the radio back where it was. Turning the
dial stops hopping and leaves the radio where you put it. Receive only: it
waits while you transmit. Your antenna should suit the bands you tick.
Status: **PC-tested, radio check pending**.

#### RTTY

DIGITAL > RTTY: an RTTY decoder (the radio in RTTY, USB or LSB). **SHIFT**,
**BAUD** (45.45, 50, 75, 100), **REV** (reverse), **UOS** (unshift on
space), **CLEAR**. **TX** opens a line to send (A-Z, 0-9 and a few signs,
63 at most; OK sends it): HF only, USB or LSB, with the page's mark, shift,
baud and REV. A card app (`RTTY.BIN`), from `\IC-705\APPS`. Status: receive **Tested on the radio** (the page; earlier
build). Sending: measured into a dummy load at 1 % (30 December 2026), not
yet checked on the air; 240 lines an hour at most. On a busy band narrow the
receive filter to the station you want.

#### PSK

DIGITAL > PSK: PSK31 and PSK63 receive (the radio in USB or LSB). **MODE**
(PSK31 or PSK63), **AFC**, **SQL**, **CLEAR**; IMD and quality shown.
A card app (`PSK.BIN`), from `\IC-705\APPS`. Status: **PC-tested, radio check pending**.

#### OLIVIA

DIGITAL > OLIVIA: an Olivia receiver. Put the radio in USB; the decoded
text runs in the box, newest at the bottom. The top line shows the mode,
the audio band, and whether the receiver is locked or searching. A card
app (`OLIVIA.BIN`), from `\IC-705\APPS`: FT8 does not decode while it is open.

- **MODE** steps 8/250, 8/500, 16/500, 32/1000, 4/250 and 16/1000 (tones
  and bandwidth in Hz).
- **CENTRE** puts the centre back at 1500 Hz; MULTI moves it 10 Hz a step
  (300 to 2700 Hz). MODE and CENTRE are kept for next time.
- **CLEAR** empties the text.
- **TX** opens a keyboard for one line (up to 48 characters), sent in the
  page's mode, USB and HF only. **STOP** ends a line being sent; closing
  the page does too.

TX needs Transmit ON. Our transmitter sends its own constant-envelope waveform, and
receiver and transmitter have been tested only against each other, not
against other Olivia programs. Status: **PC-tested, radio check
pending**; TX: **Transmit: bench only**.

#### HELL

DIGITAL > HELL: Feld Hell and FM Hell (FSK) receive, printed as a strip.
**MODE** (FELD, FSK, FSK-R), **AUTO**, **SLIP**, **CONTRAST**, **CLEAR**.
The radio in USB or LSB. Status: **Tested on the radio** (the page; earlier
build). **TX** sends a typed line once Transmit is ON (**Transmit: bench only**). A card app (`HELL.BIN`), from `\IC-705\APPS`.

#### SSTV

DIGITAL > SSTV: SSTV picture receive in Martin, Scottie, Robot 36/72 and PD.
**SAVE**, **AUTO SAVE**, **CLEAR**, **VIEW** (the saved pictures, in
`\SHACKBOX\SSTV\`). The radio in USB, LSB or FM. **SEND** sends the picture shown: USB only, with Transmit ON (**Transmit: bench only**). Status: Martin: **Tested on the radio** (the page;
earlier build); the other modes: **PC-tested, radio check pending**. On the air so far: part of one Robot 36 picture from the ISS; the other modes not yet.
A card app (`SSTV.BIN`): save a picture you want before EXIT.

**Fades** (an ISS pass, for example). When the signal goes, the picture goes
on: the page says NO SIGNAL, and the lost lines show the noise that was heard.
When the signal comes back, its lines are in their right place. The picture
ends at its normal length. It is called lost only when the signal never came
back. AUTO SAVE makes one file of it, at its end. A new picture that starts in
the fade ends the old one. If nothing but the start of a picture was heard,
the page gives it up after a few lines and listens again.

**Joined late.** When you missed the start, the page finds the mode from the
sync pulses, in one to five seconds with a good signal. The picture
then starts at the top of the page with the line that comes next, and the page
says "Joined late". The seconds left are the most it can take:
after the real end of the picture, noise fills the rest. Martin M3 and
M4 and Scottie S3 and S4 are not received. **CLEAR** in the middle of a picture
does the same: the rest comes as a picture joined late. PC-tested with made-up
signals, not yet on a radio.

#### JS8

DIGITAL > JS8: JS8 keyboard chat. JS8 runs as a card
app, `\IC-705\APPS\JS8.BIN`, because its receiver needs 0.2 to 1.6 MB
of memory, more than ShackBox has free. The tile hands
the radio over to JS8.BIN (checked whole first, as APPS does), and
**EXIT** in JS8.BIN brings ShackBox back on the DIGITAL folder, on the same band and mode.
JS8.BIN is built with the firmware (`build/apps/JS8.BIN`); copy it to
`\IC-705\APPS` on the card.

In JS8.BIN: put the radio in USB. Slots follow the GPS's UTC time, or a
PC's ([SET > Time Set](#set--time-set)); none
without one. Each slot's frames are listed, newest at the bottom: the
time, SNR, audio Hz and the text; a message's last frame shows the whole
message. The top line shows the speed, the band searched and the TX
offset.

- **SPEED** steps Normal (15 s slots), Fast (10 s), Turbo (6 s) and Slow
  (30 s).
- **OFFSET** puts the TX offset back at 1500 Hz; MULTI moves it 10 Hz a
  step (300 to 2650 Hz).
- **CLEAR** empties the list.
- **TX** opens a keyboard for one message (up to 40 characters), sent a
  frame a slot, USB and HF only. **STOP** ends it; EXIT does too.

**Inbox and relay (store-and-forward).** JS8 can carry a short note to a
station that is not on the air now. When another station sends you
`YOURCALL MSG some note`, or leaves one for a third station with
`YOURCALL MSG TO:THIRDCALL some note`, the note is kept on the card
(`\SHACKBOX\CONFIG\JS8INBOX.BIN`). When a station sends `YOURCALL QUERY MSGS?`, the
notes you hold for it are offered, ready for you to send. Relaying (a
`A>B text` message asking you to pass it on one hop) is **off until you
turn it on, and off again at every start**; even on, it never keys on its
own — it queues the text for you to send. Nothing here transmits by
itself: a delivery or a relay goes out only when you send it, through the
usual transmit path (Transmit ON).

**INBOX** at the top of the JS8 page shows the notes, the newest first, and
above them the text a station has just asked for. UP, DOWN or a touch picks
one. **SEND** puts it in the TX line, where your own OK sends it; once all of
it has gone out it is marked "(sent)". A line holds 40 letters: a longer note
is cut there, says so, and is not marked. **DELETE** asks "SURE?" first.
**RELAY** turns relaying on or off. The page does not open while a message is
being sent, so STOP is always in reach. (USB console: `inbox`, `inbox relay
on|off`, `inbox clear`.)

Heartbeats, CQs, directed commands, compound calls and plain text are
read. JSC-compressed text needs JS8's dictionary, the file
`\IC-705\JS8JSC.BIN` (3.7 MB, in the release's zip when it carries it;
the web installer and the online update do not). The app loads it at its
start, and the line under the messages says how far it is, or why there
is none. With it, compressed text is read and every speed can send plain
text. Without it JS8 works all the same: such frames show as "[JSC text:
dictionary not loaded]", and only Normal can send plain text. To be
without it, delete the file.

The dictionary is JS8Core's, MIT by JS8Core's own statement. JS8Core asks
for a review of third-party rights in it; we asked the JS8Call team on
2026-12-24 and have no answer yet, so we take it out if they object.

Our own JS8, ported from JS8Core (MIT): it decodes our frames and
JS8Core's on a PC (about 1.5 to 2 dB less sensitive than JS8Core's
decoder); Turbo follows JS8Core's test tool only. Not tried on the air or
against other JS8 programs yet. TX needs Transmit ON. Status: **PC-tested, radio check
pending**; TX: **Transmit: bench only**.

### CW

MENU > CW: DECODER (the CW page), CW MEM (the KEYER page), CW SKIM, MORSE,
and **KEY SET**, the keyer's settings ([SET > Keyer Set](#set--keyer-set)).
CW SKIM is a card app: see [CWSKIM, WEFAX and JT9](#cwskim-wefax-and-jt9-card-apps-receive-only).

#### CW

CW > DECODER: a CW decoder with a waterfall (the radio in CW or SSB).
**PITCH** sets the tone, **AUTO** follows the strongest tone (200-1400 Hz),
**LOCK** keeps the pitch (touch a signal on the waterfall, or MULTI),
**CLEAR** clears the text. Status: **Tested on the radio** (the page;
earlier build); the decoder was checked on recordings, not yet on the
air.

**COACH** opens a helper for a contact under the text. It shows who is
sending, the report they gave you, their name and town; it says in plain
words what is going on ("They are still sending: wait for K, BK or KN") and
it writes the next message for you. The key to touch next is lit. The line at
the bottom explains the newest abbreviation or Q code (KN, UR, QTH, 73 and
some 45 more).

| Key | What it does |
|---|---|
| **ANSWER** / **CQ** | You answer somebody's CQ, or you call CQ yourself. Starts afresh |
| **CALL** | Takes the call just heard as the station you work; touch it again to type one. A call heard is never used before you touch it |
| **599** | The report you give. Chosen from their signal; touch to change it |
| **AGN?** | Asks them to send it again |
| **QRS** | Asks them to send slower |
| **BACK** | The message before, to send it again |
| **NEXT** | On to the next message without sending: for when you sent it with your own key. After the third it is **LOG**: the log card, filled in |
| **SEND** | Sends the message shown, once, at KEY SPEED |

The coach copes with an uneven fist. It compares words by their dots and
dashes, so a gap in the wrong place still gives DE, 5NN or your call; a call
sent several times is taken from the readings that agree best, with a **?**
behind it when no two of them agree. Another station's call is never read as
yours. It tells you what comes next from them (your call and a report, or
thanks and 73), says so when they stopped without sending K, and lights
**NEXT** when they are a step ahead because you sent by hand.

Nothing goes out by itself: one touch sends one message. SEND, AGN? and QRS
need the radio in CW and Transmit ON (SET > Function); with Transmit OFF you
can still use the coach and send by hand. The speed turns amber when theirs is
more than 4 WPM away from yours. It reads what the decoder reads, so with a
weak signal or an uneven fist, trust your ear. Status: **PC-tested, radio
check pending**; its sending **Transmit: bench only**.

#### KEYER

CW > CW MEM: eight CW messages, M1 to M8, for a contest or Field Day
run, with fields filled in from the contact.

- Each row shows the memory as it would be sent now (or why it cannot be).
  A touch or MULTI picks one.
- **CALL** (their call) and **NR** (the serial number) are typed; **RST**
  steps 599, 579, 559, 339; **CUT** steps off, `0=T 9=N`, all.
- **SEND** sends the picked memory as CW at KEY SPEED, in CW or CW-R
  only. KEY SPEED (MULTI knob) goes from 6 to 48 WPM, and SEND works at
  all of them. The line under the keys says what came of the last SEND:
  "sending at N WPM", or why it was refused (Transmit OFF first, then the
  transmit guard's own reason). Earlier builds refused SEND above 40 WPM
  and could show the wrong reason: fixed, radio check pending. The log
  (`LOG.TXT`) also has the reason. SEND goes through the transmit guard: Transmit OFF
  refuses first, and the power cap, band plan, SWR trip, time-out timer
  and watchdogs all apply.
- **LOAD** reads `\SHACKBOX\CONFIG\KEYER.TXT` again; **SAVE** writes all
  eight out. Edit the memories in that file on a PC (see
  [KEYER.TXT](#keyertxt)).

Status: SEND has **keyed CW on the radio** into a dummy load at 1 %
(December 2026); **Transmit: bench only**. Seen in the
simulator: the key row runs off the right edge of the screen.

#### MORSE

CW > MORSE: a Morse trainer and game. It plays a
side tone through the speaker only and **never keys the radio**. A card app
(`MORSE.BIN`).

- **GEN:** practice text: random groups, the Koch lesson's characters,
  made-up call signs, common words, abbreviations and Q-codes, or your own
  file (**FILE**). Each item is shown once it has played.
- **ECHO:** it sends an item; you key it back. Right answers raise the
  speed; a wrong one is sent again, then the answer is shown.
- **KOCH:** the lesson, its new character and the level reached; LESSON
  + and - (or MULTI); START plays the lesson.
- **GAME:** falling letters. Key each one before it reaches the red line;
  they fall faster as you score.
- **BOOK:** a plain-text book played in Morse, sentence by sentence, with
  PLAY / PAUSE and BACK. Where you stopped is kept. Turn a PDF or EPUB
  into text on a PC first.
- **SET:** keyer type, speed, Farnsworth, weight, pitch, tone volume, Koch
  lesson, group length, characters, and the echo trainer's choices.

Key with DIT and DAH on the screen, or with a paddle or straight key on
the KEY jack while the page is open. Files: `\SHACKBOX\MORSE\` (your
`.TXT` training files and books, up to 16 listed; the settings in
`TRAINER.SET`, progress in `PROGRESS.BIN` and `SCORES.TXT`). Copy them
with a card reader. Status: **PC-tested, radio check pending** (simulator
only so far).

### PACKET

MENU > PACKET: packet, APRS and mail. APRS, MONITOR (the PACKET page), BBS,
MESSAGES, MESHCORE / WINLINK, WL GW, ARDOP, XARA, PC TX. XARA is described
under [APPS](#apps).

#### APRS

PACKET > APRS: APRS receive on 144.390 MHz FM (**TUNE** goes there).
**LIST** is the stations heard, and the key under **RADAR** sets its order:
**NEW** (heard last first), **A-Z** (by call) or **NEAR** (nearest first).
**RADAR** puts them around your GPS position; **IN** and **OUT** set its range.

**MAP** (from the list) is the whole screen: every station heard in the last two
hours that sent its place, by its symbol (car, house, weather, digipeater ...),
with its call where there is room, and you as a white dot in a ring.

- Drag the map with a finger to look elsewhere. **+** and **-**, or the MULTI
  dial, zoom. The locate key goes back to your own place and stays on it (it is
  blue while it does); dragging lets go.
- **D-STAR callers** that send their position (D-PRS or GPS data) are there
  too, with "D-STAR" as their path: the last 16 heard, also from before the
  page was opened. A station heard on both shows once, by its newest report.
  Receive only: sending your position with a D-STAR call is not built yet.
  (New in rc.3: PC-tested, radio check pending.)
- Touch a station (on the map, the radar or in the list) for its **card**: a
  small map around it, distance and bearing, its position and locator, height,
  speed and course if it sent them, its comment and its path. **STATION** opens
  the station page; a touch on the small map opens the big one there. The
  return key or EXIT goes back one step.
- Streets and towns come from an OpenStreetMap map for your area in
  `\SHACKBOX\MAPS` (make it on the website's map maker, the same files the MAP
  app uses). Without one the stations are shown on a plain background. The map
  shows "(c) OpenStreetMap contributors", as its licence asks.
- With no GPS fix the map uses your grid from SET > My Station, else the
  station heard last.
- Leave the APRS page while the map is up and it opens on the map next time
  (USB console: `aprs map on|off`). The map only shows: it never keys the radio.

**BEACON** (one position beacon) and **TIMER**
(a beacon every 5 to 60 minutes) send your position on the air once Transmit is ON.
**TX+** opens a small transmit panel with two more:

- **Smart beacon** (on/off): instead of a fixed timer, it sends your
  position when you are moving and holds back when you are parked, with an
  extra beacon on a sharp turn (the usual SmartBeaconing rule). It uses the
  GPS speed and heading, your call and beacon text from SET, and the same
  guarded transmit path as the beacon.
- **Digipeater** (Off / Fill-in / Wide): repeats the frames it hears by the
  new-N rule (Fill-in handles `WIDE1-1`; Wide handles `WIDEn-N` up to 2). It
  only keys in band (6 m and up) and in FM, only when the channel is free
  and the frame is new, and it answers to your call (SET > My Station). It
  is a station under automatic control: it goes on, at most 30 frames an
  hour, until you turn it or Transmit OFF, so follow your country's rules
  for a station left alone.

One automatic transmit runs at a time: starting a beacon stops the
digipeater, and the other way round. Both are **OFF at every power-on**; you turn them on, with Transmit ON. The page closing stops them. The page
also points out:

- **A frequency heard** in a beacon or a "QSY" message: a note, and for 2
  minutes the TUNE key reads **QSY** (amber); touch it to listen there (the
  shift and tone are shown, not set).
- **A message to your call** (SET > My Station's): shown. No
  acknowledgement or answer is sent.
- **A station nearby** (within 5 km; a GPS fix needed): said once.

The same notice is not repeated within 30 minutes. Status: the page
**Tested on the radio** (earlier build); the notices and QSY: **PC-tested,
radio check pending**; BEACON, TIMER, **Smart beacon** and the
**Digipeater**: **Transmit: bench only**, not yet tried on a radio.

#### PACKET

PACKET > MONITOR: a packet monitor, receive only (every keying refused while
it is open). It listens on the flat FM discriminator where the radio is
tuned (2 m APRS, 144.390 MHz, is a good place) and shows every frame it
hears. A card app (`PACKET.BIN`), from `\IC-705\APPS`.

- At 1200 baud it reads plain **AX.25**, **FX.25** (AX.25 with error
  correction, shown `FX`, with the bytes it repaired) and **IL2P** (shown
  `IL`). At 9600 baud it reads **G3RUH** FSK.
- **MON**: the frames, newest first, as `SRC>DST,path:text`, with a tag for
  the connected-mode type (`[SABM]`, `[UA]`, `[I]`, `[RR]`, `[DISC]` ...);
  FX.25 and IL2P frames are green.
- **LINKS**: the connected-mode links it has seen on the air, each as
  `A <-> B  state  frames` (linking / up / closing / down). This watches
  other stations' links; it does not make your own.
- **BAUD** (1200 / 9600), **FLT** (type a call to show only frames that
  name it), **CLR**. MULTI scrolls the list.

**1200 works on the 12.5 kHz discriminator; 9600 does not yet:** G3RUH needs
a wider discriminator (about ±7 kHz) than ShackBox's FM path gives, so 9600
decodes nothing until that DSP work is done. The frames are kept in RAM and
are gone when you EXIT. It needs `DSPPROG.BIN`.

This release monitors only; it does not transmit. An operator's own
transmitting terminal over several links is a later step (it needs a
half-duplex transmit path on the app kit). Status: **PC-tested, radio check pending**.

#### BBS

PACKET > BBS: your personal packet mailbox. **VIEW** steps through HEARD
(frames heard), CONNECTS (connect requests to your call), MAIL (messages
kept on the card in `\SHACKBOX\BBS\`: READ, BACK, DEL), TERM and AUTO
LIMITS. MON ON/OFF; SSID.

**Try it on the radio, nothing sent:** VIEW to TERM, then **LOCAL**. SEND
types a line, the MAIN dial scrolls back, BYE ends it. Type `G` for the
games: **Zork I, II and III**, and four short ones. A game you leave with
`/Q` goes on where you left it. While LOCAL is on, the BBS answers nobody.

What a caller (or you, in LOCAL) can type:

| Type | For |
|---|---|
| `L`, `R 3`, `RM` | list the mail, read message 3, read your next new one |
| `S W1AW`, `SR 3`, `SB SALE` | write to a station, reply to 3, post a bulletin; `/EX` alone on a line ends the text |
| `K 3`, `KM` | delete message 3, delete all you have read |
| `G`, `G 1` | the games; play the first |
| `W`, `D 1` | your text files for callers; read the first |
| `J`, `U`, `I` | stations heard, last callers, about this station |
| `T` | talk to the operator; `/Q` ends it |
| `H`, `HELP`, `B` | help, more help, goodbye |

Put `.TXT` files for your callers in `\SHACKBOX\BBS\`; `INFO.TXT` there is
what `I` shows.

Answering calls (**AUTO**) is OFF at every start until you turn it on, needs
Transmit ON, refuses frequencies outside its band list and sends its station
ID. It answers by itself: read [Band and legal notes](#band-and-legal-notes)
first. While it answers, the BBS may key the radio 120 times an hour, and for 60
seconds in all: for longer games raise the seconds (`keyed`, up to 300) on the
page's AUTO LIMITS view. Status: the page **Tested on the radio**
(earlier build); mail commands, games and LOCAL: **PC-tested, radio check
pending**; answering: **Transmit: bench only**.

#### MESSAGES (radiogram and ICS-213)

MENU > PACKET > MESSAGES writes two kinds of message form and keeps them
on the card, so you can prepare traffic at the bench and read it on the air,
or hand it to Winlink or packet. It never sends anything itself: you read
the finished form over your own microphone or key.

- **New radiogram** starts an ARRL (NTS) radiogram: the preamble (number,
  precedence, handling, station of origin, check, place, time, date), the
  address and telephone, the text (in groups) and the signature.
- **New ICS-213** starts a FEMA ICS-213 General Message: who it is to and
  from, the subject, the date and time, the message, and the reply block.

Tap a field to type its value on the on-screen keyboard; the MULTI dial
scrolls the field list. The keys at the bottom:

- **CHECK** says whether the form is complete, and for a radiogram the
  number of groups in the text and the check you have set (the group count
  should match the check). It names the first field that is missing or not
  valid.
- **SET CK** (radiogram) sets the check from the text's group count.
- **VIEW** shows the form wrapped for reading on the air (the plain layout
  a receiving station would copy down).
- **SAVE** writes the form to the card as plain text, `MSGnnnnn.TXT` in
  `\SHACKBOX\MESSAGES`. That file is the "export": copy it off with a card
  reader, over USB (`msg` is receive-only), or feed it to a Winlink message
  or a BBS. SAVE needs a complete form; CHECK first if it refuses.

The list shows the saved messages and any **drafts**. While you edit, the
form is kept as a draft on the card (`RGDRAFT.TXT` or `ICSDRAFT.TXT`), so a
power cut does not lose it; tap the draft to pick the form up again. Tap a
saved message to read it; there **DELETE** (a second touch confirms) removes
it and **EDIT** opens it in the form. A missing or damaged file gives a
plain message, never a crash.

No card means no saving: the editor still works, but SAVE says so.

The forms are the ARRL radiogram (NTS) and the ICS-213 General Message, both
public standards; ShackBox builds and checks them in its own code
(`docs/cloud/ics-radiogram.md`). Status: **PC-tested (host and simulator),
radio check pending**. On the radio, with Transmit OFF: start it, type a few
fields, CHECK, VIEW, SAVE, reopen from the list, EDIT and DELETE, and check a
draft survives a power-off. Japanese and English screens are both included.

#### MESHCORE

PACKET > MESHCORE: messages on a MeshCore mesh, through **a
LoRa board of your own** (a Heltec V3, say) on your Wi-Fi network. The board
does all the radio work in its own band; the IC-705 never sends LoRa. A card
app (`MESHCORE.BIN`).

It starts **off**: press **SETUP**, then **ADDRESS**, and type the board's
address on your network. Then **CONNECT**. **TO** picks a channel or a person,
**WRITE** sends one message, and a touch on a message answers it. A message is
sent once, when you send it, and never repeated by itself.

- The link has no password: use it on your own network only.
- The board serves one program at a time. Connecting here disconnects a phone
  app on Wi-Fi, and a message read here leaves the board.
- The last 50 messages are kept on the card.

Status: **PC-tested, radio check pending**; no real board has been tried.
More: [MESHCORE.md](MESHCORE.md).

#### WINLINK

PACKET > WINLINK: Winlink mail, kept on the card in `\SHACKBOX\WINLINK`
(one file a message; the folder is private: it is your mail). An app of its
own (`WINLINK.BIN`, from `\IC-705\APPS`); it joins your Wi-Fi itself.

- **INBOX**, **OUTBOX**, **SENT**: the box listed, newest first. A touch
  on a row opens the message: **DELETE** removes it; on a reply to a
  gateway list request, **LIST** reads its gateways into WL GW.
- **NEW** writes a message: **TO** (up to 4 calls or addresses, `;`
  between), **SUBJ**, **TEXT**, then **SEND** puts it in the outbox (it
  needs the GPS time). **REQ** puts a gateway list request in the outbox
  instead.
- **ROUTE**: the Winlink server (CMS) over Wi-Fi, or an RMS gateway over
  ARDOP (its call typed). The bandwidth is the one that you set on the ARDOP
  page; the line shows it.
- **PASS** types your Winlink password. It is kept in memory only: never
  on the card, never in the log, gone at EXIT. An empty one forgets
  it.
- **CONNECT** starts the session (**STOP** while it runs): the outbox
  goes and new mail comes in. Messages over 64 KB are left at the server.
  The top line shows the step, and over ARDOP the speed in bit/s. When the
  link ends early, it says why: no answer, the gateway is busy, it refused the
  bandwidth, or nothing heard for 2 minutes.

Over ARDOP it listens before it calls, as the ARDOP page does, and the PASS key
reads **ANYWAY** while it waits for a clear frequency.

Over Wi-Fi nothing is keyed: it is a network connection. Over ARDOP the
CONNECT is ARDOP's own and transmits (see
[ARDOP](#ardop)). Keep mail over ARDOP small: the limit of 240 frames an hour
is about 11 to 16 minutes of a busy link, some 4 to 60 KB. Before your first
gateway, do the steps in
[ARDOP_FIRST_CONTACT.md](../firmware/docs/ARDOP_FIRST_CONTACT.md). Status: **PC-tested, radio check pending** (host tests
and the simulator; never connected to Winlink from a radio); ARDOP route: **Transmit: bench only**.

#### WL GW

PACKET > WL GW (WL GATEWAYS): Winlink gateways, nearest first (from the
GPS, else your grid), with distance, bearing, mode and the list's age. An app
of its own (`WLGW.BIN`, from `\IC-705\APPS`).

- A touch on a row **tunes** the receiver to that gateway (USB data, or
  FM). It never keys, and ShackBox stays there after EXIT.
- **BAND** and **MODE** filter the list. MODE steps through ARDOP, PACTOR,
  VARA and PACKET, then through the other modems that your list names
  (MERCURY, DATA2G and the like). Such a name is not remembered after EXIT.
  ShackBox itself can only connect to ARDOP gateways.
- **REFRESH** fetches the list over Wi-Fi with your own Winlink API key
  (HTTPS; refused before the key is sent if the server cannot be
  checked). Not yet tried from a radio.
- **IMPORT** reads `\SHACKBOX\CONFIG\WLGW.JSN`, the same list saved on a
  PC.
- A list from before online update 10 still works, but it knows no other modem
  by name: REFRESH or IMPORT once more.
- **SETUP**: **KEY** types your API key (masked, saved in
  `\SHACKBOX\CONFIG\WINLINK.TXT`, never shown again; **FORGET** removes
  it), **AUTO** ON or OFF (OFF by default), and how often AUTO refreshes
  the list while the page is open: 12, 24 (the default), 48, 72, 168 or
  720 hours.

ShackBox ships no API key: ask Winlink for your own. Receive and Wi-Fi
only. Status: **PC-tested, radio check pending**.

#### ARDOP

PACKET > ARDOP: one ARDOP ARQ session (a link to one other station), an app
of its own (`ARDOP.BIN`, from `\IC-705\APPS`).
Opening it starts the receiver; EXIT ends a session in order (its DISC and CW
ID first, up to 20 seconds), then ShackBox comes back.
It never answers calls by itself.

- **CALL** types the station to call (`CALL` or `CALL-SSID`).
- The second key steps the bandwidth asked: 200, 500, 1000 or 2000 Hz.
- **CONNECT** calls that station; while a session runs it reads **DISC**
  and ends it (DISC, then a CW station ID).
- **It listens first** (new in update 10). It calls once the frequency has been
  clear for 2.5 seconds, and looks again for a second before each repeat. The
  page says "listening before the call" or "frequency in use, waiting". After 30
  seconds of waiting it gives up: "Not called: the frequency is in use". STOP and
  DISC work while it waits.
- **ANYWAY**, on the bandwidth key while it waits, calls at once, clear or not:
  for an emergency, or a noise that never stops. It holds for this CONNECT only.
- **The radio cannot hear everybody.** It can miss a station too weak for
  you, one that hears only the other side, or a wide data signal that was already
  there without a pause. Listen yourself before CONNECT. Once the other station
  has answered, nothing waits. The listening is PC-tested, radio check pending.
- **STOP** ends everything at once, without the ID: identify by hand.

The page shows the state (idle, calling, connected, ending), who
answered, the bandwidth, the frames heard and sent, the last frame's
quality and S/N, and why the last session ended or was refused. It calls 10
times at most. Near the limit of 240 frames an hour it ends the session in
order, with the ID. It needs your own call (SET > My
Station); without one it only receives.

**CONNECT transmits**, and needs Transmit ON. Every frame goes through the transmit guard, up to 240 frames an hour while your session runs. Our
ARDOP has been tested on a PC against ardopcf, never against a station on
the air. The bench with two stations, and the first gateway, step by step:
[ARDOP_FIRST_CONTACT.md](../firmware/docs/ARDOP_FIRST_CONTACT.md). Status: **PC-tested, radio check pending**; transmit: **Transmit: bench only**.

#### PC TX

PACKET > PC TX: sends what a PC program (VARA, WSJT-X and the like)
plays into the radio's USB sound card, in USB or LSB.

- **TX**: one touch, one transmission, 30 s at most. Start the PC's sound
  first. It ends when the PC goes quiet, when its sound sits at full
  scale (turn the PC's level down), when the level cannot be watched, on
  **STOP** (the same key), or when the page closes.
- **CAT ON / CAT OFF**: with CAT ON, the PC's PTT over the USB CI-V port
  keys PC TX (each key-up 30 s at most); PTT off, the PC going quiet or the
  USB link going ends it at once. No other CI-V command keys.

The page shows on the air or not and the PC's level. **A program on the PC can now key the radio** while Transmit is ON and PC TX is on. Every key-up goes through the transmit guard (Transmit ON, the
power cap, the band plan, the SWR trip). Status: **PC-tested, radio check
pending**; **Transmit: bench only**.

### LISTEN

MENU > LISTEN: decoders that only receive. NAVTEX, ACARS, AIS, POCSAG, DSC /
SELCAL, NWR SAME, ALE, WWV, CUBESAT. None of them can key the radio.

#### NAVTEX

LISTEN > NAVTEX: NAVTEX marine safety messages on 518, 490 or 4209.5 kHz,
receive only. **TUNE**, the **MSGS**, **KINDS** and **STATIONS** views,
**FILTER**, **AUTO SAVE** (to `\SHACKBOX\NAVTEX\`), **CLEAR**. A card app
(`NAVTEX.BIN`): the list is empty when you open it again, the files stay.
**TUNE** steps 518, 490, 4209.5 and **SCAN**: 15 s on each in turn, staying
where a message is coming in and for 20 s after it. A station sends only in
its own ten minutes, every four hours, so give it time. Which of the three
**SCAN** takes: **FILTER**, its bottom row; a grey one is left out, and one
at least stays. Leaving NAVTEX puts the radio back where it was.
Status: **PC-tested, radio check pending**.

#### ACARS

LISTEN > ACARS: aircraft text messages on the VHF airband (AM), receive
only. Opening it tunes the last ACARS channel (131.550 MHz at first) in AM;
leaving puts the radio back. A card app (`ACARS.BIN`): the list is empty when
you open it again.

- The list, newest first: UTC, registration, flight, label, text. Amber
  "BCS!" marks a message that failed its check; cyan, one with a position.
- Touch a row (or MULTI and READ) for the whole message; LIST or BACK
  returns.
- **CHAN:** 131.550, 131.725, 130.025, 129.125, 130.450, 131.125 MHz.
- **SCAN:** the six channels in turn, 8 s on each, staying 12 s after a
  message. Touch it again, or CHAN, to stop.
- **SAVE** (on at start): each message to `\SHACKBOX\ACARS\ACARS.TXT`.
- Set SQL to 0 here: closed, the squelch takes the start of each message
  (the page says when it is closed).
- Positions are shown as text, marked UNCONFIRMED, not drawn on a map.

**Check the law where you are**: listening to ACARS is an offence in the UK
and Germany. Airband transmit is impossible: the band plan refuses it.
Status: **Tested on the radio** (the page opens and runs).

#### AIS

LISTEN > AIS: ships' AIS messages on 161.975 MHz (channel A) or 162.025 MHz
(B), as a list and a radar, receive only. **Not for navigation.** A card app
(`AIS.BIN`), from `\IC-705\APPS`.

- The list: MMSI, NAME, POSITION, COG SOG, AGE (grey: not heard for 10
  minutes). Touch a row for the ship's details.
- **CHAN** (A or B), **RADAR / LIST**, **IN** and **OUT** (the radar's
  scale), **SAVE** (NMEA sentences to `\SHACKBOX\AIS\AIS.TXT`).

The channel is 20 kHz wide since online update 10 (it was 12.5); that needs
the `DSPPROG.BIN` of the same update. Ships reach about 20 to 40 km, so you
need to be near the water with a 2 m antenna. The bottom line says how many
bursts came, and **max S9..dB**, the strongest signal since the channel was
tuned: if it never moves, no ship reaches the antenna. Status: **PC-tested, radio check pending**; it
has not heard a real ship.

#### POCSAG

LISTEN > POCSAG: pager messages on an FM channel, receive only (every
keying refused while it is open). If the radio was in FM the page stays on
that frequency; otherwise it tunes DAPNET's amateur paging channel,
439.9875 MHz. A card app
(`POCSAG.BIN`), from `\IC-705\APPS`.

- The list: UTC, RIC (the pager's address), F (function), BAUD, the text;
  amber ERR! where codewords could not be put right; TONE for a tone-only
  page. Touch a row (or MULTI and READ) for the whole page.
- **CHAN** (the frequency found, or DAPNET's), **BAUD** (ALL, 512, 1200,
  2400), **RIC** (type an address to keep only its pages), **SAVE** (to
  `\SHACKBOX\POCSAG\POCSAG.TXT`), **READ / LIST**.

It needs ShackBox's `DSPPROG.BIN` on the card. Pager messages can be
personal: the file is private, and listening to non-amateur paging is
forbidden in many countries. Status: **PC-tested, radio check pending**.

#### DSC

LISTEN > DSC: marine Digital Selective Calling (ITU-R M.493), the short
digital bursts ships and coast stations send to start a distress, urgency,
safety or routine call. Receive only: nothing is transmitted. Opening it
tunes a DSC frequency (2187.5 kHz, USB, at first) and starts the decoder;
leaving puts the radio back. A card app (`DSC.BIN`): the list is empty when
you open it again.

- The list, newest first: UTC, the call's format (DIST, ALL, GRP, AREA,
  INDV), the sender's MMSI, and the nature of a distress (or the category).
  A distress call is drawn in amber.
- Touch a row (or MULTI and READ) for the whole call; LIST or BACK returns.
  The reader shows the format and category, who it is from and to, the
  nature of distress, the position and time, the telecommands, the raw
  frequency/channel digits and the end-of-sequence.
- **CHAN:** the DSC calling/distress frequencies — 2187.5 (MF), 4207.5,
  6312, 8414.5, 12577, 16804.5 kHz (HF, USB with the carrier 1.7 kHz below
  the assigned frequency so the tones land in the audio) and VHF channel 70
  (156.525 MHz, FM). MF/HF use the 100-baud 170 Hz-shift mode, VHF the
  1200-baud channel-70 mode.
- **SAVE** (on at start): each call to `\SHACKBOX\DSC\DSC.TXT`.
- The status line shows hunting / in step, the AFC's correction, the number
  of calls decoded and the decoder's CPU use.

Positions and MMSIs are shown as the call sent them. DSC on MF/HF is best
received in a quiet SSB passband; on VHF the squelch must be open. Status:
**PC-tested and shown in the simulator; not yet tried on a radio or on real
DSC audio.**

#### SELCAL

LISTEN > SELCAL: an aircraft **SELCAL** (selective-calling) alert, receive
only. SELCAL lets a ground station call one aircraft's crew without their
listening all the time: it sends a short burst of two tone pulses, two tones
each, that spell the aircraft's four-character code (for example `AB-CD`).
SELCAL works on the aeronautical HF and VHF channels, which use SSB or AM. A
card app (`SELCAL.BIN`): the list is empty when you open it again.

- The page keeps the radio where ShackBox left it. **Tune the aeronautical
  channel yourself** with the MAIN dial, in AM or USB; the top line shows the
  frequency, mode and S-meter.
- **Heard:** the four-character codes decoded, newest first. A code that
  matches your alert code is marked with `!` and in amber, and a note flashes
  up ("SELCAL for `ABCD`").
- **Alert code and tone set** come from `\SHACKBOX\CONFIG\SELCAL.TXT`, a plain
  text file you make: a line `target=ABCD` (your aircraft's code) and a line
  `tones=16` or `tones=32`. Without the file the page still lists every code
  it hears, with no alert. Two tone sets are supported: the original 16 tones
  (SELCAL-16, A–S) and the 32-tone expansion (SELCAL-32, adding T–Z and 1–9).
- **TONES:** switch SELCAL-16 / SELCAL-32 on the radio (this clears the list).
  **CLEAR:** forget the list. **EXIT:** back to LISTEN, radio unchanged.
- On the USB console: `selcal` shows the state and the codes heard, `selcal
  clear` empties the list, and `selcal watch` reads `SELCAL.TXT` again.

**Check the law where you are**: airband listening is allowed in the US; in
the UK (Wireless Telegraphy Act 2006 s.48) and Germany it is an offence, and
Japan forbids divulging or using what is heard. Airband transmit is
impossible: the band plan refuses it, and nothing on this page can transmit.
Status: **Not tried on a radio** (built and checked in the screen simulator
and against synthetic signals only). The decode thresholds want checking
against a real off-air SELCAL recording.

#### NWR SAME (card app, receive only)

**NWR SAME** (`\IC-705\APPS\NWRSAME.BIN`, MENU > LISTEN or
TOOLS > APPS) decodes the **SAME** (Specific Area Message Encoding)
header that **NOAA Weather Radio** and the **Emergency Alert System**
send before a warning (47 CFR 11.31): who sent it, what it is, which
counties it covers and when it was issued and expires. It is receive
only — it has no transmit path at all — and it reads the FM receive
audio, so **the squelch must be open**.

- **Tune a weather channel.** **TUNE** steps through the seven NOAA
  Weather Radio channels (162.400 to 162.550 MHz, FM); leave the radio
  on the strongest one for your area. The app also decodes SAME on an
  EAS broadcast (FM or AM) you are tuned to.
- **The list** shows each warning newest first: a `!` if it covers your
  area, the event (`TOR (Tornado Warning)`; a code the app does not name
  is shown with its category — Warning, Watch, Emergency, Statement,
  Test — from its last letter), the originator, how many counties it
  covers, and the expiry time (UTC day and HH:MM). The top line counts
  the alerts, End-Of-Messages, bad (un-voted) and filtered headers, the
  county filter size and seconds of audio; **ALERT TONE** shows while the
  1050 Hz attention tone is present.
- **Your counties.** Put your FIPS county codes (`PSSCCC`, six digits, or
  `SSCCC` for a whole county) in `\SHACKBOX\CONFIG\COUNTIES.TXT`, one or
  more a line, `#` starts a comment; **COUNTY** reads the file again. A
  warning that covers one of them is flagged `!` and amber. With no file
  every warning is shown but none is flagged.
- **CLEAR** forgets the decoded warnings and counts. Console: `same`
  (`same tune`, `same county`, `same clear`).

The expiry time is worked out from the header's issue time plus its valid
period, assuming a 365-day year (a one-day slip only across a leap-year
New Year; expiry is shown for information). Status: **PC-tested, not
tried on a radio.** The whole chain is unverified on real off-air SAME
audio.

#### ALE (card app, receive only)

**ALE** (`\IC-705\APPS\ALE.BIN`), started from its tile in LISTEN or from
TOOLS > APPS, listens for **2G ALE** (Automatic Link Establishment,
MIL-STD-188-141 Appendix A / FED-STD-1045A): the 8-tone FSK calling and
sounding signals used on HF to set up a link. It is **receive only**: it
has no transmit path at all, and never keys the radio. It opens on **14.109 MHz
USB**; **CHAN** steps through eight amateur calling channels (3.596, 7.102,
10.1455, 14.109, 18.106, 21.096, 24.926 and 28.146 MHz, from the HFLINK
network's list) and **SCAN** goes round them, staying where a station is
heard. **SKIP** leaves the channel you are on out of the scan, until you
touch it again there (now **SKIPPED**) or leave the app. The list says which channel each was heard on. Or tune **USB** on any
ALE calling channel; the receive audio is the speaker's, before the
volume knob, so **the squelch must be open**.

The screen lists the stations heard, freshest first: the call, the word
type that carried it (**TO**, **TIS** = this-is, **TWAS** = this-was,
**FROM**, and the rest), a copy-quality figure **Q** (0..31, higher is a
cleaner copy), how many times it was heard, and how long ago. A station
that identified with no call to anyone (a **sounding**) is marked "snd"
and shown in cyan. The line above the list counts the words decoded,
soundings, call groups and seconds of audio. **CLEAR** forgets the list;
**EXIT** comes back. Console: `ale` (`ale clear` to clear).

Status: **PC-tested, radio check pending** — decoded only on synthetic
audio built from the standard's own worked examples, never a real ALE
station. Before online update 10 it could not have read one (issue #260). AL-0 only: no link
protection (encryption), no 3G/4G ALE, no message (AMD/DTM) parsing.

#### WWV (time signals, card app, receive only)

A card app (`\IC-705\APPS\WWV.BIN`) that reads the UTC time off the air
from the time stations **WWV** (Fort Collins, Colorado) and **WWVH**
(Kauai, Hawaii), so you can check or set the radio's clock with no GPS and
no Wi-Fi. It is a tile in **LISTEN** (and in TOOLS > APPS); a
missing `WWV.BIN` shows the tile as not installed, never a dead key.
Receive only: it has no transmit path, and **it never changes the clock by
itself** — it shows you the time so you can set it in **SET > Time**.

Both stations send the same NIST 100 Hz time code (one bit a second, a
full minute a frame) on AM, on **2.5, 5, 10, 15, 20 and 25 MHz**. On start
the app tunes **10 MHz AM**; **MULTI** steps through the six frequencies
(pick whichever is loudest for your location and the time of day), and
**MAIN** fine-tunes in 100 Hz steps.

- A frame takes one minute to arrive and the app has to find the top of a
  minute first, so the first reading comes after about **two minutes** of a
  clean signal. The status line shows *Searching*, *Signal*, *Locked* then
  *Synced* with the decode confidence.
- Once two frames in a row agree, the big line is a **live UTC clock**
  (run on from the last frame by the radio's own timing); until then it
  shows the last decoded minute, or *Waiting...*. Below it: the date and
  day of the year, the daylight-saving and leap-second flags, the UT1 − UTC
  correction, and how many frames have been read and how long ago.
- Set SQL to 0 here: closed, the squelch silences a weak station, and the app
  hears nothing either.
- The S-meter and the frequency are at the top as on any page. **EXIT**
  goes back to where the app was opened and leaves the radio on the
  frequency ShackBox had before you started it.

Console: `wwv`. Status: **PC-tested on synthetic audio; radio check
pending**: not yet tried on a real WWV/WWVH signal. The receiver was
rewritten for online update 10 (issue #257); on made-up signals with fading,
speech and noise it gave no wrong time.


#### CUBESAT (card app, receive only)

A card app, started from its tile in LISTEN (or from TOOLS > APPS):
**CUBESAT** (`\IC-705\APPS\CUBESAT.BIN`),
1200 bit/s BPSK satellite telemetry. The usual amateur cubesat downlink
is phase-shift keying at 1200 bit/s carrying AX.25 frames (NRZI, and on
most satellites G3RUH-scrambled). It cannot transmit: it has no transmit
path at all. The audio is the SSB receiver's, before the volume knob, so
**the squelch must be open**. Status: **PC-tested, radio check pending**
(never run on a radio or against a real satellite).

Tune the radio to the satellite in **USB** so the telemetry carrier sits
near the audio centre (1500 Hz by default; the page searches it out up to
600 Hz away and then follows the Doppler). The top line shows **LOCK**
(green) with the carrier's offset, or **hunting**; the next line the audio
centre, G3RUH or NRZI, and the loop bandwidth; then the counts (frames,
dropped, locks, and the decode time per second of audio). Frames come in
newest first as TNC2 text (`SRC>DST,PATH:info`).

- **SATS** opens a list read from `\IC-705\SAT\SATS.TXT` (the same file
  the SAT page uses: `NORAD  downlink-MHz  mode  name`, one a line). Turn
  **MAIN** to a satellite and press **TUNE** (or push **MULTI**) to tune
  the dial in USB so its downlink is at the audio centre. If there is no
  `SATS.TXT` the view says so.
- **MULTI** moves the audio centre 10 Hz a step; pushing **MULTI** cycles
  the carrier loop bandwidth (20 / 40 / 80 Hz: wider follows faster
  Doppler, narrower copes with more noise). **MAIN** scrolls the frames.
- **G3RUH** switches the descrambler on (most satellites) or off (plain
  NRZI). **SAVE** keeps each frame to `\SHACKBOX\LOGS\CUBESAT.TXT`
  (rotated to `CUBESAT.OLD` past 256 KB); with no card it says so.
  **CLEAR** forgets the frames on screen. The settings are kept in
  `\SHACKBOX\CONFIG\CUBESAT.TXT`. Console: `cubesat`.

The IC-705's SSB passband (about 300–2700 Hz) leaves little room for the
2.4 kHz main lobe of 1200 bit/s BPSK, so keep the carrier near 1500 Hz
and use a wide filter. Only the NRZI (and optional G3RUH) AX.25 framing is
decoded, not the other cubesat framings (FUNcube, Reed–Solomon, CCSDS).
Receive only; for full Doppler tuning through a pass use the SAT page.

### FIELD

MENU > FIELD: operating away from home. POTA, CONTEST, FIELD DAY, EMERGENCY,
FOX / SAT, NETS.

#### POTA

FIELD > POTA: Parks on the Air, Summits on the Air and World Wide Flora &
Fauna (WWFF), receive and logging only.

- **POTA / SOTA / WWFF** picks the program; **ACTIVATE / HUNTER** picks your
  side. WWFF has the activator's side only: its spots are marked on the
  [DX CLUSTER](#dx-cluster) page.
- **Activator:** touch MY PARK (or MY SUMMIT) and type your reference (POTA
  like `US-1234`, SOTA like `W1/AM-001`; only the form is checked). **LOG**
  asks for their call and logs the contact with the radio's frequency and
  mode and the UTC time: the GPS's, or a PC's ([SET > Time Set](#set--time-set)). With neither: not logged, the page says so.
  The count shows today's (UTC) contacts out of **10** (POTA) or **4**
  (SOTA); a dupe is logged but does not count. Your own call is refused.
  **SPOT** writes a self-spot line to a queue file, which nothing sends. To
  send a spot now, use **SPOT ME** on the DX CLUSTER page.
- **WWFF:** references are like `KFF-1234` or `ONFF-0010`, one at a time. The
  count is out of **44**; WWFF lets contacts from several days add up, and
  the page counts today's only. Logs carry `MY_WWFF_REF`.
- **NEAREST:** the eight nearest places to the GPS's position, with distance
  and direction; touch yours to make it your reference. It reads your own
  list from `\SHACKBOX\LOGS\POTA\`: `PARKS.CSV` (POTA), `SUMMITS.CSV` (SOTA)
  or `WWFF.CSV`. None ships with ShackBox. The list needs a heading line that
  names the columns, in any order: `reference` (or `ref`, `SummitCode`),
  `latitude`, `longitude`, and if there `name` and `active` or `status`
  (closed places are left out). The distance is to the one point in the list,
  not to the park's edge: check that you are inside.
- **BIG:** a field view with the reference, the count, the frequency, the
  time and the battery time left in large letters, and six large keys. The
  arrow goes back.
- **Two-fer** (POTA): type two parks in MY PARK joined by `/`
  (`US-1234/US-1235`; the keyboard has no comma; 16 characters at most).
  Each contact counts for both parks and goes in both parks' files. The big
  count is the park with fewer; the line under the contacts shows each
  park's count.
- **P2P** (POTA, the activator's fifth key): their park, or two joined by
  `/`, for the next contact only. It is logged as park to park, and the
  recent line shows `P2P US-0005`. An empty entry clears it.
- **Park names:** if `\SHACKBOX\LOGS\POTA\PARKS.CSV` is there (your own list,
  sorted by reference; none ships with ShackBox), the line under the
  contacts shows each park's name and location, "(not in PARKS.CSV)", or
  why the file could not be read. Format:
  `reference,name,location,grid,latitude,longitude`, one park a line.
- **Hunter:** the spot list from the card (`POTASPOT.JSN`, `SOTASPOT.JSN`,
  copied there by hand for now), newest first; **MORE** pages, **READ**
  reads the file again. **Touch a spot to tune to it**; LOG logs their call
  with their reference.
- Logs go to `\SHACKBOX\LOGS\POTA\` as ADIF, ready to upload, one file per
  park per UTC day: `A<yymmdd><k>.ADI` for an activation (`k` is A for the
  day's first park, B the second ...), `H<yymmdd>.ADI` for the day's
  hunted contacts. Each contact is written as it is logged.

This page has no network code: spots over Wi-Fi are a later phase (POTA's
permission first; nothing connects to SOTA until the SOTA team approves).
WWFF, NEAREST and BIG: **PC-tested, radio check pending**. Status: **Tested on the radio** (the page opens with
sensible data, earlier build). The two-fer, P2P and park names: **Page
checked on the radio** (2026-12-22: a two-fer taken, the park names line
shown, P2P set and cleared). LOG: **Tested on the radio**
(2026-12-22: a made-up contact counted 1/10 and written to the park's ADIF
file; the same call again marked a dupe and not counted). SPOT:
**PC-tested, radio check pending**.

![POTA, activator side, before a park is typed](../site/manual/img/pota-activator.png)

#### CONTEST

FIELD > CONTEST: a contest log on the radio, logging only (it never tunes
or keys; the CW keyer's memories are on the KEYER page).

- **The contest** (top left; touch to step; only while the log is empty):
  FIELD DAY, RST + SERIAL, RST + STATE, RST + ZONE, GRID SQUARE.
- **MY:** your exchange (Field Day: your class and section, for example
  `1B CT`); locked while the log has contacts.
- **Power** (Field Day): 5W batt x5, 5W mains x2, 100W x2, over 100W x1.
- **LOG:** type their call and exchange on one line (`K1ABC 3A CT`); the
  keyboard's title shows DUPE (red), EXCH? (amber), NEW or NEW MULT
  (green); ENT logs it with the radio's frequency and mode and the GPS's
  time.
- **MODE:** logs FT8, FT4, RTTY or PSK31 by hand, for data sent on SSB.
- **BONUS** (Field Day only): your Field Day bonus points. It opens the
  keyboard with the current claims as short codes (`EMERG 4 MEDIA
  YOUTH 3 ...`); the score and the Cabrillo claimed score follow. The codes
  are in [CONTEST](../firmware/docs/CONTEST.md).
- **DEL** (twice within 4 s) removes the last contact. **NEW** (twice)
  keeps this log and starts another. **EXPORT** writes Cabrillo 3.0 and
  ADIF.
- The score (Field Day: points x power + bonus), QSO count and rate (the
  last 10 and 60 minutes) are shown.

The log is `\SHACKBOX\LOGS\CONTEST.TXT`, appended a line at a time and read
back when the page opens; 500 contacts a log. Status: **PC-tested, radio
check pending**. (The [FIELD DAY](#field-day) page is separate.)

![CONTEST with three made-up Field Day contacts](../site/manual/img/contest-logged.png)

#### FIELD DAY

FIELD > FIELD DAY: one Field Day log shared over Wi-Fi by every
ShackBox radio on the same network. A contact logged on one shows on the
others within a few seconds.

- **NODE**: this radio's number, 1 to 255, a different one on each radio.
  Set it first. Setting it again starts this radio's log over (the others
  send it back).
- **CHECK**: type a call; it says if it is a dupe on this band and mode.
- **LOG**: type a call, then the class and section (`2A CT`). It is
  logged with the radio's frequency and mode and the GPS time.
- **STRIKE**: strikes out this radio's newest contact.

The top lines show the node, frequency and mode, the network state, and
the totals (contacts by CW, phone and digital, dupes, struck, points).
The log is in memory only: a radio that restarts gets it back from the
others, but if every radio is off, it is gone. Keep a paper log too. The
page only reads the frequency and mode: it never tunes or keys the radio.
Status: **PC-tested, radio check pending** (never tried on two radios).

#### EMERGENCY

FIELD > EMERGENCY: the 705 as an ARES or emergency go-kit receiver. It
never transmits and never turns transmit on.

- **Starting it:** from its tile in FIELD, or with the **Emergency Key**
  (SET > Function > Emergency Key set to CALL x5 or CALL x4): press CALL
  quickly that many times (each press under 0.4 s, all within 3 s) from any
  page.
- **The confirm screen** ("EMERGENCY MODE?") comes first. Nothing changes
  until you touch **CONFIRM**; CANCEL, EXIT or 10 s with no answer close
  it. A CONFIRM in the first second is ignored, so presses in a pocket are
  harmless.
- **What CONFIRM does:** dims the backlight to 15 % and turns the screen
  saver on at 15 minutes (not saved: yours come back when you leave);
  loads your nets from `\IC-705\EMNETS.CSV` (MULTI picks one; a touch, TUNE
  or a MULTI push tunes the receiver to it); shows the battery's voltage
  and current and, with your own `\IC-705\EMBATT.CSV` table, the time left;
  starts the net log.
- **The net log:** **LOG** asks for the station's call, then a note (up to
  16 characters); **KIND** picks CHECK-IN, CHECK-OUT, ROUTINE, WELFARE,
  PRIORITY, EMERGENCY or NOTE. Entries go to `\IC-705\EMLOG.TXT` and
  `EMLOG.ADI` at once, with the GPS's UTC time ("No time yet" without it).
- **Leaving** (EXIT or the return key) ends emergency mode and puts the
  backlight, screen saver, frequency and mode back.

No nets ship: you write your own list (see [EMNETS.CSV](#emnetscsv)). A
repeater's shift and tone are shown, not set. Status: **PC-tested, radio
check pending**.

Sending from this page — an **APRS emergency beacon** (your position with a
precedence word and a short message) and **ICS-213 / radiogram forms over
packet** — is built but **closed** for now: the EMERGENCY page waits for a
safety review before it may key. For now, write and read forms in
[MESSAGES](#messages-radiogram-and-ics-213), and send APRS and packet from
their own pages.

#### FOX

FIELD > FOX: fox hunting, the hound's side, receive only. A card app
(`FOX.BIN`).

- **RUN / PAUSE:** a reading a second: the S-meter, the scope's level at the
  tuned frequency, the GPS position and time, ATT and the RF gain.
- **The map:** you in the middle (the green cross), north up, the readings
  as dots from blue (weak) to red (strong); the 8 strongest ringed.
  **MULTI** changes the range.
- **The best guess** (the violet cross): the strength-weighted centre of
  the 8 strongest readings. It only ever lands among the places you have
  been: walk round the transmitter, not past it.
- **Bearings:** the MAIN dial sets a bearing, **MARK** drops it from where
  you are (a GPS fix needed); where two or more cross, a red square.
- **ATT** (HF only so far) and **RF** (100, 50, 25, 13, 6 %), for close in.
- **CLEAR** (twice within 3 s) starts over, with a new file.
- Tracks go to `\SHACKBOX\LOGS\FOX\FOXnnnn.CSV`. Leaving the page ends the
  run.

Status: **Tested on the radio** (the page opens and runs; not yet used on a
real hunt). The fox (transmitter) side is not built.

#### SAT

FIELD > SAT: satellite passes. A card app (`SAT.BIN`).

- **Passes** (right): up to 8, soonest first: UP for a pass on now, then
  AOS (UTC), the highest elevation and the time to AOS. Grey names:
  elements over 30 days old. Touch a row to pick it.
- **Sky plot** (left): north up; the horizon, 30 and 60 degrees; the pass
  from AOS (green) to LOS (red); the satellite now in amber.
- **Now:** azimuth, elevation, range and range rate; RX (the downlink as
  heard here), the nominal downlink and the Doppler shift.
- **TRACK:** keeps the receiver on the downlink plus Doppler during the pass
  (from 10 minutes before AOS). Turn the main dial to tune, across
  a linear satellite's passband too; turned faster it goes in longer steps.
  **MULTI** moves 1 kHz a step, and pushing it goes back to the center. The
  page shows how far off you are, and Doppler is still corrected. Without
  TRACK the dial does nothing here, and the page then says to press TRACK. Picking another satellite or leaving the page turns TRACK off.
- **UPLINK:** your PTT sends on the satellite's uplink, corrected for
  Doppler, with its tone (FM) or the other sideband (an inverting
  transponder). The tone key changes to the tone that switches the
  satellite on (SO-50: about 2 seconds of 74.4 Hz) and back. **-** and **+**
  move a transponder's uplink 50 Hz. **Locked until its bench check: the
  page shows the uplink, and nothing is sent.**

While this page is open the PTT is refused unless UPLINK is on, so you
cannot transmit on a satellite's downlink by mistake.

It needs `\IC-705\SAT\TLE.TXT` (element sets from AMSAT or CelesTrak,
refreshed weekly) and, optionally, `SATS.TXT` (which satellites, and
their downlinks); see [The SAT files](#the-sat-files). It uses the GPS's
time (or a PC's: [SET > Time Set](#set--time-set))
and position (or SET > My Station's grid); the position is never
logged. UPLINK status: **PC-tested, locked**. The rest: **Tested on the radio**
(the pass list and Doppler from real elements; no real pass heard yet,
TRACK during a pass not yet checked).

![SAT: the passes and the sky plot](../site/manual/img/sat-passes.png)

#### NETS

FIELD > NETS: a net finder and calendar. It reads your list of nets from
`\SHACKBOX\CONFIG\NETS.CSV` (the columns are in docs/NETS.md: name,
frequency, mode, offset/tone, the days and start time, a time zone, net
control and notes). A net's days are counted in its own time zone, so
"Monday 20:00 America/New_York" shows at the right local and UTC time
wherever you are.

The list shows what is **On now** and then the **Next** meetings, each with
its start in your local time and in UTC (a `+1d`/`-1d` note when the UTC
day differs), the frequency and the mode. Turn the **MULTI** dial to
scroll. The top line shows the clock; with no GPS time yet it says
**Waiting for the time (GPS)** and lists every net with its schedule
instead.

**FILTER** opens a day and band filter: touch **Day** to step through All,
Today and each weekday, and **Band** to step through All and each band;
the list shows only the nets that match.

Touch a net to open its details: the frequency and band, the schedule, the
next start (local and UTC), the time zone, net control, notes and whether
you follow it. **TUNE** tunes the main receiver to the net's frequency and
mode. **Joining a net only tunes: NETS never keys the radio and never
transmits** (checking in is your own PTT, through the transmit guard as
always). With no list on the card the page says so; a damaged or empty
file gives a plain message, never a blank page. Status: **PC-tested, radio
check pending** (simulator only so far).

### MAPS

MENU > MAPS: maps, weather and propagation. CLOCK, HAMCLOCK, MAP, ROUTE, GPS
/ WEATHER, PROP, DX CLUSTER, SCOUT, BEACONS. HAMCLOCK is a card app, a
full-screen clock and map ([HamClock in your browser](#hamclock-in-your-browser)
shows the same on a bigger screen).

#### CLOCK

MAPS > CLOCK: a world map with the grey line (day and night), the time,
and the stations heard, placed by their locator: FT8, FT4, WSPR, APRS and
digital voice calls (D-STAR callers by prefix), and the hotspot's state.
After a SCOUT scan, its squares are drawn by band. The map is `WORLD.MAP`
(Natural Earth, public domain). There is no solar or propagation data. Its
return key goes straight back to the main screen. Status: **Tested on the
radio**.

#### MAP

MAPS > MAP: an offline street map from the SD card, your own place and
the stations you know, receive and display only (it never tunes or keys
the radio). A card app (`MAP.BIN`).

- The map is a baked street map in `\SHACKBOX\MAPS\*.O7M`, made on a PC
  from OpenStreetMap data with `tools/mapbake` (roads in three widths,
  water and coastline). The app opens every map file on the card and draws
  the one that covers the centre. Put a map on the card with a card reader,
  or over the USB cable ([Updating](#updating)). The **(c) OpenStreetMap contributors**
  credit (ODbL) is always on the map.
- Your own place is a white cross, from the GPS fix, or from the SET > My
  Station grid's middle when there is no fix.
- The stations are dots, coloured by where they were heard (FT8, FT4,
  WSPR, APRS, digital voice), read from `\SHACKBOX\CONFIG\STATIONS.CSV`
  (the same list the HamClock app uses: `CALL,GRID` or `CALL,LAT,LON`).
- **MAIN** zooms in and out; a **drag** pans; **MULTI** steps the station
  in focus (a ring), and the panel then shows its call, the distance and
  the bearing from your place; **CENTRE** returns to your place. The panel
  shows the map file in use (or **No map on the card** / **No map for this
  place** / **map damaged**), the scale (metres per pixel) and a scale bar.
- A missing, empty or damaged map file is a plain message, never a crash
  or a blank page; a damaged tile shows what was drawn and says **map
  damaged**.

Status: **PC-tested (the drawing and the geometry); not yet run on a
radio.**

#### ROUTE

MAPS > ROUTE (card app, `\IC-705\APPS\ROUTE.BIN`): the repeaters along
a **route you load**, in travel order, from the same list RPT DIR uses
(`\SHACKBOX\CONFIG\REPEATER.CSV`; none ships). Good for a drive: the
repeaters you will pass, in the order you will pass them. Receive only;
nothing here keys or transmits.

- Put a **route** on the card in `\SHACKBOX\CONFIG`: either a GPX track
  `ROUTE.GPX` (a track, route or waypoint file from a map or sat-nav
  program) or a plain `ROUTE.TXT` with one `lat,lon` a line (decimal
  degrees, north and east positive). ROUTE.GPX is used if it is there,
  otherwise ROUTE.TXT. See
  [ROUTE.GPX and ROUTE.TXT](#routegpx-and-routetxt).
- The list shows, for each repeater near the route: output, shift, mode,
  tone, how far it is **from the route**, and how far **along the route**
  its nearest point is (km). They are sorted by that along-route position,
  so the top of the list is where you are starting and the bottom is the
  far end.
- The top lines give the repeater count, the route's points and length,
  and (second line) how many passed the range and how many list lines were
  skipped.
- **RANGE** (5, 10, 25, 50 km, any) is how far from the route a repeater
  may be and still be kept; **RELOAD** reads the files again (for when you
  swap the card's route). The list scrolls.
- Touch a row to **tune** to that repeater's output in its mode — the same
  tuning as RPT DIR, but the shift and tone are only shown. It never keys.

Limits: a route file of at most 256 KB and 2000 points (a longer track is
refused or cut; decimate it first). The distance from the route is the
distance to the nearest point of your route.

Status: **PC-tested, radio check pending**. Seen in the simulator: a
made-up track and list showed the repeaters along it in travel order, and
a row tuned the receiver.

#### GPS

MENU > MAPS > GPS: the fix (NO FIX, 2D FIX, 3D FIX), position and altitude, HOT and
COLD start, the raw NMEA, and the **Track** row (the GPS logger on or off,
its file and point count). This page shows your position: leave it out of
screenshots you share. Status: **Tested on the radio** (earlier build); the Track row: PC-tested, radio check pending.

#### WEATHER

MAPS > WEATHER (or the **WX** tile on the FUNCTION popup): the forecast,
alerts (the worst first, in red or
amber), the conditions now and space weather (solar flux, K index). In the
US the forecast comes from the National Weather Service; **outside the US**
it comes from Open-Meteo, giving the conditions now, the next few hours and
a daily outlook (the page then credits "Weather data by Open-Meteo.com").
Space weather (NOAA SWPC) is shown everywhere. A card app
(`WEATHER.BIN`), from `\IC-705\APPS`. While it is open, with Wi-Fi set up and
the GPS's time known, it fetches the data; **this sends your position to the
weather service** (4 decimals) and nothing that names you. It keeps the last
answer in `\SHACKBOX\CONFIG\WEATHER.BIN` and says why when there is no fresh
data. Status: the US forecast, conditions and space weather **checked on a
radio** (2026-12-30); the Open-Meteo answer (outside the US) and the
FUNCTION tile not yet.

**RADAR** (a key on the page) shows the National Weather Service's radar
picture round your position, with the state and country borders: blue and
green are light, yellow moderate, orange and red heavy. **US only** (the
mainland, Alaska, Hawaii, Puerto Rico and Guam). The cross is you, and the
two rings are the distance shown at the bottom apart (miles or km, as DIST
is set). **NEARER** and **WIDER** change the view and **US** shows the whole
mainland; a new picture comes every 5 minutes while the view is open. The
line at the top is the time it was fetched; the radar itself is a few
minutes older. It needs Wi-Fi joined and the GPS's time. The request names
the middle of the picture to a tenth of a degree (about 7 miles, 11 km) and
nothing that names you; your own place is marked on the radio. **Not for
decisions about your safety:** use the official warnings. The Wi-Fi module
can not check this server's certificate, so the page says "server not
verified", as for the forecast. Status:
**checked on a radio** (2026-12-30: the picture in under 2 seconds).

#### PROP

MAPS > PROP: an HF propagation **estimate**, a
band-by-hour chart of where the bands are likely open from your grid to a
place, receive and display only. A card app (`PROP.BIN`). It never tunes or
keys; it only draws.

The chart is ten rows (160 m at the bottom up to 10 m at the top) by
twenty-four UTC hours. A cell is green (**open**), amber (**absorbed**: the
daytime D layer soaks up the low bands) or grey (**closed**: above the
highest usable frequency). A cyan frame marks the current hour.

- **FROM**: your grid square. It starts from SET > My Station's grid, or
  from the GPS fix when none is set; touch it to type another.
- **TO**: the destination. Touch it, or turn **MAIN**, to step through the
  regions (NE US, Europe, Japan, Australia and so on); the last choice,
  Custom, lets you type any grid.
- **SFI** and **Kp**: the 10.7 cm solar flux and the K index. You type these
  in (there is no internet fetch here); the line under the chart shows them
  with how long ago they were entered, or "default values" until you set
  them. **MULTI** turns the solar flux.
- **PATH**: short or long path round the great circle.

The line under the chart also gives the maximum and lowest usable
frequencies for the hour now, and day or night at the path's mid-point.

It is an **estimate** from textbook/ITU relations (the secant law, a Chapman
layer, Covington's flux-to-sunspot number, D-region absorption), with
ShackBox's own round-number coefficients, not measured data: use it as a
hint and check it against what SCOUT actually decodes. It needs the clock
(the GPS, or ShackBox's time) to place the hours and mark "now".

Status: **not tried on a radio.**

#### DX CLUSTER

MAPS > DX CLUSTER: DX spots from a telnet cluster over Wi-Fi, the
newest first, with the band, mode and continent of each and the solar
indices (SFI, A, K). A card app (`DXC.BIN`), from `\IC-705\APPS`. A spot is
information, not a contact; a touch on a row TUNEs the receiver to it (and
ShackBox comes back there), and nothing here ever keys the radio.

It starts **off**: nothing connects until you set a server. Press **SETUP**,
then **SERVER**, and type a DX cluster's host (or `host:port`; the usual
telnet port, 7300, is assumed). ShackBox tells you plainly that **your call
sign (SET > My Station) is sent as the login**. Nothing else is written to
the server unless you use SPOT ME. Press **DONE**, then **CONNECT**. Wi-Fi must be set
up in ShackBox and joined.

**Parks and summits:** a spot whose comment holds a POTA, SOTA or WWFF
reference is shown in light blue with the program and the reference. **MODE**
has a **PARK** step that shows only those.

**SPOT ME** sends one spot of yourself to the cluster. It is **OFF by
default**: turn it on in SETUP (**SPOT OFF / SPOT ON**). When connected, touch
**SPOT ME**: the page shows the exact line, for example
`DX 14062.0 N0CALL CW POTA US-1234`, and sends it only when you touch
**SEND**. It uses the radio's frequency and mode, your call, and your
reference on the POTA page (a two-fer: the first park). It goes to everybody
who uses the cluster network. One spot in 2 minutes at most; some clusters
refuse a spot of your own call.

The list filters by **BAND**, **MODE** and **CONTINENT** (each key cycles).
With a worked list loaded, spots you still need are shown in green with a
`*`; **NEED** (in SETUP) then shows only those. The server and filters are
kept in `\SHACKBOX\CONFIG\DXC.TXT`. The console `dxc feed <line>` puts a
line straight into the parser (for a quick try with no server), and
`dxc worked <dxcc>` marks an entity worked — both receive only.

Status: **PC-tested, radio check pending** (simulator only so far; the
telnet link and Wi-Fi have not run on a radio). The worked list for the
needed marks is set by hand for now (the console, or a future link to the
QSO log).

#### SCOUT

MAPS > SCOUT: which bands are open, and to where, receive only. The
radio hops FT8's dial frequencies band by band (160 m to 2 m), listens a
few 15-second slots on each, decodes what it hears and puts the stations on
the CLOCK map in each band's colour.

- A row a band: DEC (decodes), FAR km and CALL (the farthest station), SL
  (slots listened to), LAST (UTC). Touch a row to tick or untick the band.
- **START / STOP**, **SLOTS** (1, 2, 3 or 4 a band), **MAP** (the CLOCK
  page).
- Scout keeps running with the page closed. At STOP the frequency and mode
  from before START come back. Opening FT8 or WSPR, or tuning the radio
  yourself, stops it. It cannot start while the hotspot is linked.

It needs the GPS's time. Status: **Tested on the radio** (decoded FT8
stations on 80 m and gave the frequency back).

![SCOUT after a scan (made-up stations)](../site/manual/img/scout-scanned.png)

#### BEACONS (card app, receive only)

**BEACONS** (`\IC-705\APPS\BEACONS.BIN`), in MENU > MAPS and in TOOLS >
APPS, is a monitor for the
**NCDXF/IARU International Beacon Project**. Eighteen beacons share five HF
bands (20, 17, 15, 12 and 10 m); every ten seconds one beacon is on each
band, and the set steps round a 180-second cycle aligned to the top of the
UTC hour. The schedule and the beacons' positions are the published
NCDXF/IARU timetable (ncdxf.org/beacon), not taken from any program.

The page shows, for each band, the beacon transmitting on it **now**
(callsign and location), and the great-circle **distance** and **bearing**
to it from your place — your GPS fix, or SET > My Station's grid when there
is no fix (the line below the list says which). A line gives the selected
band's beacon frequency, the UTC time, and the slot in the cycle. Without
a UTC time from the GPS the schedule cannot be known, and the page says so.

- A touch on a band row, or **MULTI**, chooses a band; **TUNE** sets the
  **receive** frequency to that band's beacon (14.100, 18.110, 21.150,
  24.930 or 28.200 MHz) in CW. It never transmits — there is no transmit
  path here at all. Console: `beacons`.

Status: **PC-tested, radio check pending** (not tried on a radio).

### TOOLS

MENU > TOOLS: the logbook and the bench. LOG, LOG SEND, AWARDS, APPS, DMM /
HOME, TUNER, DTMF. The logbook is described in [The one logbook on the
card](#the-one-logbook-on-the-card-now-written-its-own-pages-come-in-a-later-release),
LOG SEND in [Signing your log for the ARRL logbook](#9-signing-your-log-for-the-arrl-logbook-works-with-lotw).

#### AWARDS

TOOLS > AWARDS (the operator's tools) is a card app
(`\IC-705\APPS\AWARDS.BIN`) that reads the radio's own ADIF logs off the
card and shows how far you have got toward the main awards, and writes an
ADIF file of your newest contacts for you to upload from a PC. It only
**reads** the log; it never changes it, and nothing here tunes, keys or
transmits.

When it opens it reads `\SHACKBOX\LOGS\APPLOG.ADI` (the contacts the card
apps log), the POTA/SOTA logs in `\SHACKBOX\LOGS\POTA`, and the emergency
net log, and counts them. The page then shows, for the slot you pick:

- **DXCC entities** worked and confirmed (current entities toward 100;
  deleted entities are shown apart in the detail view), **WAS** states
  (toward 50), **VUCC** grids (6 m and up, and satellite), **POTA** parks
  hunted and valid activations, and **SOTA** summits chased and valid
  activations.
- **W/C** switches between *worked* and *confirmed* (a contact counts as
  confirmed when the log marks it QSL'd by a card or by LoTW).
- **SLOT** (or **MULTI**) steps the mode slot: Mixed, CW, Phone, Data,
  which changes the DXCC and WAS counts.
- **MAIN** picks an award; **DETAIL** opens it to show the count by mode
  slot and, for DXCC and WAS, a *still needed* list (turn **MAIN** to page
  through it). **BACK** returns to the summary.

If you copy an [AD1C Country Files](https://www.country-files.com)
`cty.csv` to `\SHACKBOX\CONFIG\CTY.CSV`, the app uses it to name the DXCC
entities still needed and to place calls that carry no DXCC field;
without it, DXCC is counted from each contact's own `DXCC` field and the
built-in entity list (no names in the needed list). The Country Files are
MIT-licensed; the file is not shipped, you supply your own.

**EXPORT for upload (SYNC).** The **SYNC** key opens a page that shows the
last contact number already exported and how many are new. **EXPORT**
writes those new contacts to `\SHACKBOX\LOGS\EXPORT.ADI` (replacing the
last one) and records the new marker in `\SHACKBOX\LOGS\AWARDS.CFG`, so the
next export holds only what is newer. The file is written whole and then
named (a power cut leaves the old file in place; at worst the same
contacts export again), and only contacts the card apps numbered are
exported. Copy `EXPORT.ADI` to a PC and upload it to LoTW, Club Log, QRZ
or eQSL yourself; this app sends nothing and signs nothing (LOG SEND does).

**What counts, and the LoTW file.** The AWARDS app and the main program
count by one set of award rules, so a contact is credited the same way
everywhere. In short: a contact made through a repeater, the internet,
EchoLink or IRLP counts for nothing; the District of Columbia counts for
WAS as Maryland; a satellite contact counts only toward the satellite
award (not toward Mixed or the mode awards); 60 m is in no ARRL award (but
it counts for POTA and SOTA); SSTV, FAX and ATV are image modes, not Data;
and a ship (/MM) or aircraft (/AM) station counts for nothing except that
/MM counts for VUCC. The LoTW file written for ARRL's TQSL leaves out the
relayed contacts above, and carries a propagation mode only when it is one
ARRL's Logbook of the World knows (so LOS and GWAVE, which it does not
take, are left off the contact rather than making TQSL reject the file).

Status: **PC-tested, radio check pending** (built and tested on a PC; not
yet run on a radio).

#### APPS

TOOLS > APPS: programs that run in ShackBox's place, from
`\IC-705\APPS` on the card. Each row shows an app's name, version and
size, or why it is refused (each file is checked whole before it is
listed). Touch one, then **START**: ShackBox saves its settings and hands
the radio to the app. **EXIT** in the app brings ShackBox back on the
same frequency, mode and page. **RELOAD** reads the folder again. More apps
than fit: turn **MULTI**. Nothing is written to the radio's flash: an app is
loaded into memory each time.

**Pages that are apps.** NAVTEX, ACARS, FOX and SAT are now files of
their own in `\IC-705\APPS`. Their tiles are where they were: touch one and
the page opens after a few seconds, while the radio loads it; EXIT comes back
to the tile. Every other app in the release has its tile too, in the folder
it belongs to: XARA in PACKET, HAMCLOCK in MAPS, JS8, JT9 and WEFAX in
DIGITAL, CW SKIM in CW, NWR SAME and ALE in LISTEN, FREEDV in DV.
Keep the files on the card, from the
same release as APP.BIN. While such a page is open, the rest of ShackBox stops
(FT8 decoding, the web page, the hotspot, APRS beacons), and none of what
keys by itself runs when you come back: start it again by hand. Transmit is
as you left it. A USB cable stays connected through the change. Status:
**Tested on the radio** with Transmit OFF: all 42 apps opened and closed twice
(December 2026). What each app does is not proven by that: see its own section.

The first app is **XARA.BIN**, the XARA ARQ modem (it needs more memory
than ShackBox can spare beside its other pages). An app marked "may
transmit" can key only through the transmit guard, with Transmit ON. XARA's transmit is open but has never been tried on a radio. Status:
**PC-tested, radio check pending**.
XARA listens before it calls, as [ARDOP](#ardop) does (new in update 10): it
waits up to 30 seconds for a clear frequency, and CONNECT reads ANYWAY meanwhile.

##### Make your own app

The **ShackBox SDK** (`ShackBox-SDK-1.0.0-rc.3.zip`, with the release) lets you
write a program for the radio on your own computer. You need Python and one
free compiler. The guide, for beginners, is [MAKE_AN_APP.md](MAKE_AN_APP.md):
make a new app, try it on the PC, build it, copy its `.BIN` file to
`\IC-705\APPS` and open it from TOOLS > APPS.

- Apps made with the SDK are **receive only**.
- **Only run apps from people you trust.** "Receive only" is a rule of the SDK,
  not a lock: an app has full control of the radio's hardware.
- The APPS page shows who made an app, and that it is not a ShackBox app.

Status: **Tested on the radio** (one example app, built on Windows 11, opened,
tuned and closed, December 2026).

#### CWSKIM, WEFAX and JT9 (card apps, receive only)

Three more card apps, started from TOOLS > APPS as above: **CWSKIM**
(`\IC-705\APPS\CWSKIM.BIN`, the CW skimmer), **WEFAX** (`WEFAX.BIN`,
weather fax) and **JT9** (`JT9.BIN`, JT9 receive). They
are in the release's `IC-705\APPS` folder; copy them to the card if your
card does not have them. **EXIT** in the app comes back to APPS. None of them can transmit: CWSKIM
and WEFAX have no transmit path at all, and JT9's is locked. The receive audio is the speaker's, before the
volume knob: **the squelch must be open**. Status of all three:
**PC-tested, radio check pending**.

- **CWSKIM**: the CW signals in the passband (up to 16 at once) with
  their offset, speed and text; the calls heard calling, newest first,
  with the RF frequency the dial and mode give. Calls you want are
  alerts (in amber): put them in `\SHACKBOX\CONFIG\SKIMCALL.TXT`, one
  or more a line, `#` starts a comment, then **WATCH** reads the file
  again. **NEXT** shows the next best signal not looked at yet (it does
  not tune), **CLEAR** forgets what was heard (the watch list stays),
  **PAUSE**. New-country alerts are not there yet. Console: `skim`.
- **WEFAX**: HF weather fax charts. **STATION** lists 16 stations (NOAA's
  Boston, New Orleans, Point Reyes, Kodiak and Honolulu, and others around
  the world) with their frequencies; touch one and the radio tunes it, USB,
  already 1.9 kHz below the published frequency. By hand, tune USB **1.9 kHz
  below** it. Each station sends charts at the times of its schedule. Set
  **LPM** to the schedule's line rate (120 at start; 120, 90, 60, 240).
  The chart is drawn as it comes, kept shaped as sent (up to about 4800
  lines); **LATEST/TOP** shows its newest rows or its top; **NEW CHART**
  drops the one coming in; **SLANT AUTO/OFF**. The line above the chart
  says the state, IOC, LPM, line, how far off tune you are and the slant.
  Charts are shown, not saved to the card yet. Console: `wefax`.
- **JT9**: JT9 receive in 60 s slots, in USB, the sync tone searched from
  1000 to 2757 Hz audio. **BAND** steps through the usual JT9 dials: 0.4742
  (630 m), 1.839, 3.572, 7.078, 10.14, 14.078, 18.104, 21.078, 24.919, 28.078
  and 50.312 MHz; you can tune by hand too. The slots need UTC: the GPS's, or
  a PC's, set with [SET > Time Set](#set--time-set) in ShackBox before you
  start the app; until then it runs on ShackBox's clock (the top line says
  which). The minute you start in is not decoded; each whole one after it is,
  from its second 53. Decodes are listed newest first (UTC, dB, DT, Hz,
  message). **Tap** one to take its station for the TX line, **hold** it for
  the station's page. **LOG** saves that station as a contact, **CLEAR** clears
  the list. FST4 and MSK144 are apps of their own (below). Console: `weak`.

  **JT9 transmit is built but locked**, until it has passed a check into a
  dummy load: TX says so and nothing is sent. You can see how it will work.
  The TX line shows the next message: CQ, your answer to the station you
  tapped, a report (-01 to -30), R and the report, RRR, 73. **MSG** steps
  through them, **TEXT** takes 13 characters of your own, MULTI moves the
  signal (1000 to 2680 Hz). One press of **TX** is one transmission of 49 s,
  from second 1 of a minute in which the other station listens, in USB only.
  **STOP**, the microphone's PTT or EXIT ends it. Calls with a `/` do not fit
  in JT9's messages. JT9 does not transmit on 630 m.

#### FST4 and MSK144 (card apps under the GPL, receive only)

Two programs of their own, made from WSJT-X and licensed under the GPL-3, not
parts of ShackBox: `GPL-APPS.txt` in the download says where their source is.
Status: **PC-tested**, on WSJT-X's sample recordings of real stations too;
**radio check pending**. Both need USB and the GPS's time.

- **FST4**: FST4-60 in one-minute slots, for weak signals on the low bands.
  A station is listed after its whole minute. FST4W and the other lengths are
  not read. Console: `fst4`.
- **MSK144**: meteor scatter. Keys for 50.260 and 144.150 MHz (North America),
  50.280 and 144.360 MHz (Europe). Pings are a tenth of a second long and
  minutes apart: leave it listening. `x` is how often a message came in one
  train of pings. The short messages in `<...>` are not read. Console: `msk`.
- In both, MAIN tunes, MULTI goes back through the last 50 messages and
  **CLEAR** empties the list.

#### DOOM (card app under the GPL, a game)

The 1993 game, a program of its own like the two above and under the GPL-2.
It never keys the radio, has no sound, and stops the radio's receive page
while it runs. Status: **PC-tested**; **radio check pending**.

It needs the game's data, a WAD file, which is not in the download. Put it on
the card in `\SHACKBOX\APPDATA\DOOM\` as `DOOM.WAD`, `DOOM2.WAD` or `DOOM1.WAD`
(your own copy or the shareware), or the free
[Freedoom](https://freedoom.github.io) renamed to `FREEDM1.WAD` or
`FREEDM2.WAD`. It takes some seconds to load.

- MAIN turns, MULTI changes the weapon, its push opens doors.
- **RUN** walks on until you touch it again. **BACK**, **< STEP**, **STEP >**,
  **FIRE**, **OPEN** and **WEAPON** do what they say.
- **MENU**: new game, save, load, quit. A saved game is named by its map.
- Console: `doom`.

#### Card apps (overview)

Almost every page is a **card app**: a file `APPS\NAME.BIN` in
`\IC-705\APPS`, loaded into memory when you open it, with its own icon and
its tile in the folder it belongs to. A missing card file shows the
tile dimmed ("not installed"), never a dead key; EXIT comes back to the
folder you opened it from. Nothing is written to the radio's flash. While a
card app is open, the rest of ShackBox stops (FT8 decoding, the web page,
the hotspot, APRS beacons), and none of what keys by itself runs when you
come back: start it again by hand. Transmit is as you left it.

**From a distance:** every card app ends the remote control (the web page, the
network console, TCI) until it is left **at the radio**, also an app that uses
Wi-Fi itself. While somebody is connected that way the radio does not open one
at once: it says so, and **START** again within 30 seconds opens it.

**Wi-Fi:** WEATHER, DX CLUSTER, WINLINK, WL GW, MESHCORE and LOG SEND join your
network themselves. No other card app uses it: SAT reads its orbit data from
the card (`\IC-705\SAT\TLE.TXT`; it does not download it), and PROP
calculates on the radio. POTA, HOTSPOT and Online Update are ShackBox's own
pages, not card apps.

Each app below has its own section earlier in this chapter, where its
controls and its receive history are described. The table is only a
reminder of what each one is and whether it can key the radio. As **card
apps** they all open and close on a radio (December 2026, Transmit OFF); what
they decode or send is **radio check pending** unless their own section says
otherwise. **Every transmit feature is open once Transmit is ON, and has not been tried on the air:** dummy load first.

| Card app (`APPS\…`) | What it is | Transmit |
|---|---|---|
| NAVTEX | NAVTEX (SITOR-B) maritime safety messages | **Receive only** |
| ACARS | aircraft text messages on the VHF airband (AM) | **Receive only** |
| AIS | ship AIS position reports | **Receive only** |
| POCSAG | POCSAG pager messages | **Receive only** |
| CWSKIM | CW skimmer: signals in the passband, calls heard | **Receive only** |
| WEFAX | HF weather-fax charts | **Receive only** |
| JT9 | JT9 weak-signal receive; transmit built, locked | **Receive only** |
| FST4 | FST4-60 weak-signal receive (GPL) | **Receive only** |
| MSK144 | MSK144 meteor-scatter receive (GPL) | **Receive only** |
| PSK | PSK31 / PSK63 receive | **Receive only** |
| DOOM | the game (GPL); needs your own WAD file | Never keys the radio |
| DPMR | dPMR calls heard | **Receive only** |
| SAT | satellite passes: list, sky plot, Doppler-tuned downlink | **Receive only** in this release |
| FOX | fox hunting, the hound's side (signal-strength trail) | **Receive only** |
| HAMCLOCK | full-screen clock and map of heard stations | Receive / display only |
| WEATHER | forecast, alerts and space weather over Wi-Fi | Receive / Wi-Fi only |
| WL GW | Winlink gateway list, nearest first | Receive / Wi-Fi only |
| MORSE | Morse trainer and games (speaker sidetone) | Never keys the radio |
| RTTY | RTTY decoder, with a send line | Receive; sending measured into a dummy load only |
| HELL | Feld Hell and FM Hell receive | Receive; **transmit bench only** |
| SSTV | SSTV picture receive (Martin, Scottie, Robot, PD) | Receive; **transmit bench only** |
| OLIVIA | Olivia keyboard-mode receive | Receive; **transmit bench only** |
| JS8 | JS8 keyboard chat on FT8's modulation | Receive; **transmit bench only** |
| ARDOP | one ARDOP ARQ session | Receive; **transmit bench only** |
| WINLINK | Winlink mail (telnet now, ARDOP/packet later) | Receive; **transmit bench only** |
| FREEDV | FreeDV HF digital voice (codec2) | Receive; **transmit bench only** |
| XARA | XARA ARQ modem (VARA-compatible, free speeds) | Receive; **transmit bench only** |

#### The newest card apps

These apps are new in this release. Each is a **card
app** — it has its own tile and icon in the
folder it belongs to and is in the firmware build's app list — but
each has been **tested on a computer only** (host tests and the screen
simulator), and **none of them has been tried on a radio**. Treat
everything here as in the release but not yet proven on a radio, not as
working. They all read their data from files on the card or from Wi-Fi;
**none of them keys or transmits**, and the ones that tune only move the
receiver. A tile whose `APPS\NAME.BIN` file is missing shows as "not
installed", never a dead key.

- **NETS** (branch `cloud/b4-nets`). A net finder. It reads your own net
  list (`\SHACKBOX\CONFIG\NETS.CSV`) and shows which nets are **on now** and
  **next**, each in your local time and in UTC, with the frequency and mode;
  filter by day and band, or open a net for its details. **TUNE** moves the
  receiver to a net. **Receive only** — tuning never keys. Needs the GPS
  time; with none it lists every net's schedule instead. *PC-tested only;
  not on a radio.*
- **AWARDS** (branch `cloud/b4-awards`). Award progress from the radio's
  **own** log on the card — DXCC, WAS, VUCC, POTA and SOTA, worked and
  confirmed, by band and mode, with "still needed" lists. It can write an
  ADIF **export** of new contacts to the card for you to upload from a PC.
  **Read-only on the log; nothing transmits and nothing connects to any
  service.** *PC-tested only; not on a radio.*
- **PROP** (branch `cloud/b4-prop`). An HF **propagation estimate**: a chart
  of the bands by UTC hour showing where each is likely open from your grid
  to a region or a grid you type, from solar numbers (SFI, Kp) you enter by
  hand. It is an **estimate**, receive and display only, with no internet in
  this app (nothing is fetched). **Nothing tunes or keys.** *PC-tested only;
  not on a radio.*
- **MESSAGES** (branch `cloud/b4-messages`). Compose and save **ARRL
  radiogram (NTS)** and **FEMA ICS-213** forms as plain text on the card; a
  CHECK of the group count, a read-aloud view, and drafts that survive a
  power cut. **Compose and save only; it never transmits** (the saved text
  is handed to another mode). *PC-tested only; not on a radio.*
- **MAP** (branch `cloud/b4-map`). An **offline street map** drawn from an
  OpenStreetMap file on the card (`\SHACKBOX\MAPS\*.O7M`, made on a PC), with
  your own position, the stations from `STATIONS.CSV`, a scale bar, and the
  distance and bearing to a station. **Receive and display only; it fetches
  nothing and never keys.** *PC-tested only; its on-screen graphics could
  not even be built in the cloud session, so it is not on a radio.*
- **ROUTE** (branch `cloud/b4-route`). The repeaters **along a route** you
  load (a GPX track or a `lat,lon` list) from your own `REPEATER.CSV`, in
  travel order, each with its distance from the route. A row **tunes** the
  receiver. **Receive only — tuning never keys.** *PC-tested only; not on a
  radio.*
- **CUBESAT** (branch `cloud/b4-cubesat`). **1200 bit/s BPSK** cubesat
  telemetry (AX.25 frames, usually G3RUH-scrambled) decoded from the SSB
  audio; it can tune a satellite from `SATS.TXT`. **Receive only — the app
  has no transmit code at all.** *PC-tested only; not on a radio or against
  a real satellite.*
- **DX CLUSTER** (branch `cloud/b4-dxc`). DX spots from a telnet cluster
  over Wi-Fi. **Off by default**: nothing connects until you type a server,
  and your call sign (from SET > My Station) is sent as the login. SPOT ME
  (rc.3, OFF by default) can send one line after you confirm it. A spot row
  **tunes** the receiver. **Nothing keys.** *PC-tested only; not on a radio.*
- **P25 TRUNK** (branch `cloud/b4-p25trunk`). Follows a **P25 Phase 1**
  trunked system from your own `TRUNK.CSV`: it parks on the control channel
  and tunes to the voice channel for the talk groups you chose. **Encrypted
  calls are skipped, never decoded**, and the cellular bands are refused.
  **Receive only; nothing keys.** Hearing the decoded voice of a followed
  call, and Phase 2 (TDMA), are later/bench steps. *PC-tested only; not on a
  radio or a real system.*
- **PACKET** (branch `cloud/b4-packet`). A **packet monitor**: 1200-baud
  AX.25, FX.25 and IL2P frames at once, and a view of the connected-mode
  links it hears on the channel. A 9600-baud (G3RUH) path is wired but
  **decodes nothing yet** — it needs a wider discriminator than the radio's
  FM path gives. **Receive and monitor only; the transmitting terminal is
  not built.** *PC-tested only; not on a radio.*

Three more new items are not card apps but belong with this work:

- **Battery time left** (branch `cloud/b4-battery`). On **SET > Battery**,
  about how long the pack will last ("~2 h 10 m"), worked out from the
  charger chip's voltage and current; shown only while on the battery, and
  nothing is shown on USB or DC. Choose BP-272 or BP-307 on the page.
  **Measure and display only; nothing
  transmits.** *PC-tested only; not on a radio.*
- **Setup wizard, extended** (branch `cloud/b4-wizard`). The first-run
  wizard (SET > Setup Wizard) now also covers **language**, the **clock**
  (one key for Auto/GPS) and an **SD-card check**, on top of the call sign,
  grid, region and Wi-Fi it already asked. It still **never turns Transmit
  on, never changes the power, and only narrows the band plan**. *PC-tested
  only; the added screens are not on a radio.*
- **Web microphone** (branch `cloud/b4-webmic`). Talking through the radio
  using the microphone of the phone or computer that has the radio's web
  page open, riding the existing Web PTT (same Transmit switch and password). The firmware now **accepts** the audio, but **no browser
  audio is transmitted yet**: nothing routes it to the transmitter, and
  browsers hand a page the microphone only on a secure (https) page, which
  this release does not serve. *PC-tested only; not on a radio.*

#### DMM

TOOLS > DMM: a Bluetooth multimeter's reading through a small Wi-Fi
bridge (an ESP32-C3 that talks to the meter; the radio's own Bluetooth
cannot). **HOLD**, **RESET** (MIN, MAX, AVG), **LOG** (to
`\SHACKBOX\LOGS\DMM\`), **ALARM** with **HI** and **LO** limits, and a
2-minute trend. The bridge's address can be set in
`\SHACKBOX\CONFIG\DMM.TXT` (`HOST=` and `PORT=`). Status: **PC-tested,
radio check pending**.

#### HOME

TOOLS > HOME: DTMF home automation. You key `*`, a PIN, a code and `#` on
your handheld; the radio decodes it and tells your home system over Wi-Fi
(an HTTP request or an MQTT message), as set in
`\SHACKBOX\CONFIG\HOME.CSV`. **ON** listens (not kept over a restart),
**TEST** sends the picked code's action, **RELOAD** reads the file again.
Wrong PINs lock it for a while. Receive only. **DTMF is not secure**:
anyone listening can copy and replay it, so never use it for locks, doors
or alarms. Status: **Tested on the radio** (the page; earlier build).

#### TUNER

*PC-tested, radio check pending. TUNE is locked in this version: the page
itself sends nothing.*

TOOLS > TUNER is the test and setup page for the antenna and its tuner. It
is for tuners that tune on a steady carrier, without a control cable (the
ATU-10, the Elecraft T1, the LDG Z-100Plus and others like them), and for a
tuner whose knobs you turn yourself.

**TEST**, the upper part, is live whenever the radio transmits, whoever
keyed it: your own PTT or key, or the page's TUNE once that is unlocked. The
page reads the meters and keys nothing. While you receive, the bars are dark
and the page says "Key the radio: the SWR and the power show here."

- **SWR**: a wide bar with the marks 1, 1.5, 2, 3, 5 and 10, and the figure
  large beside it. Green up to 1.5, amber up to 3, red above; 10 and more
  reads ">9.9". A mark on the bar is the best SWR of this transmission.
- **Po**: the power going out, 0 to 10 W, and the watts beside it.
- **BEFORE**, **AFTER** and **BEST**: the SWR when the transmission began,
  where it was left, and the lowest it reached. They stay until the next
  transmission begins.
- **TIME LEFT** counts down while TUNE's carrier runs.

So the page is of use now, with your own carrier: open it, transmit a steady
carrier at low power (in FM, for example), read the SWR, and turn a tuner's
knobs for the lowest. As with any transmission: a clear frequency, short, and
your call sign; do not touch the antenna while you transmit. The readings are
the same ones the main screen's meter and METER show. With very little power
there is no SWR reading. The radio's protections hold as always: over 3:1
the power folds back, over 5:1 the transmitter is cut ([What else protects
the transmitter](#what-else-protects-the-transmitter)).

**SETUP**, the lower part, says in a line how the chosen tuner is started,
and has the two settings.

- **TUNER** chooses the tuner: OFF (the default), ATU-10, T1, Z-100+, OTHER
  (another automatic tuner that starts by its button or by itself) or BY HAND
  (knobs). What each one needs: [TUNERS.md](TUNERS.md).
- **POWER** is the tune power, for TUNE's carrier only: 1, 2 (the default)
  or 3 W. RF POWER, Max TX Power and the battery's limit still hold when
  they are lower.
- **TUNE** is grey and marked "TX LOCKED"; a press says "TX locked: bench
  check first. Nothing was sent." Once it is unlocked it sends a carrier of
  the tune power while the tuner works, 19 seconds at most, and the key
  reads STOP. Any key, touch or the PTT ends it; the tuner may then be left
  on a poor setting, so tune again.
- Switch the tuner on first: it does not wake up from the radio's signal. An
  ATU-10 starts by itself only when the SWR is bad and has changed; otherwise
  hold its button for a moment while the carrier is on.

**Tuners on the [TUNER] jack do not work yet** (Icom's AH-705, mAT-705 and
others that the radio starts over a cable): ShackBox does not drive that jack.
Tune such a tuner with its own button, if it has one, or leave it out of the
line. Leave the jack empty: which cable would fit is not known.
Details: [TUNERS.md](TUNERS.md), [TUNER_ATU10.md](TUNER_ATU10.md).

#### DTMF

MENU > TOOLS > DTMF: DTMF memory channels (EDIT, DEL, CLEAR, OK, CANCEL; SPEED),
kept in `\SHACKBOX\CONFIG\DTMF.CSV`. **SEND** sends the chosen memory: FM only, with Transmit ON. This page has no DTMF decoder (HOME has one).
Status: **PC-tested, radio check pending**; SEND: **Transmit: bench only**.

### SET > DV Modes > dPMR

The last row of SET > DV Modes: dPMR calls heard, receive only (every
keying refused while it is open). It stays on the frequency if the radio
was in FM or a DV mode, otherwise it tunes dPMR446 channel 1 (446.103125
MHz). A card
app (`DPMR.BIN`), from `\IC-705\APPS`; MENU > DV has its tile too, on its
second page.

- The call now (calling ID > called ID, voice or data, frames, EMERGENCY),
  the last 8 calls, and the channel code heard.
- **CH** (the frequency found, or dPMR446 channels 1 to 16), **VOICE**
  (voice to the decoder; ON by default), **POL** (NORM or INV), **CLEAR**.

**Voice is untested:** if a real call gives noise, turn VOICE off; the IDs
do not depend on it. It needs `DSPPROG.BIN`. Status: **PC-tested, radio
check pending**.

### Digital voice modes

D-STAR, DMR, YSF (C4FM), P25, NXDN and M17 come from Open705: choose them on
the MODE popup. (DMR is the open digital-voice standard used by MOTOTRBO
and other DMR radios and repeaters; ShackBox speaks DMR, and is not a
Motorola product.) They receive, show the caller (DMR and P25 callers by name
from `IDS.BIN`, the DMR ID database, if you made one: SETUP > LINKS > **IDs**
on the hotspot page)
and keep the RX HISTORY. Their receive settings are at SET > DV Modes, your
IDs at SET > DV My Station. Open705 reports their low-power transmit
working into a dummy load; on ShackBox builds it has not been re-tested.
**DMR works radio to radio only, not through a repeater yet.** On a repeater a
radio must send in its own time slot alone, or it covers the other slot's call.
That is built and computer-tested, but locked until it is measured on the
bench. So with DUP- or DUP+, SPLIT to another frequency, or a
repeater channel, a DMR key-up is refused: "DMR: not through a repeater yet".
v1.0.0-rc.2 and older do **not** refuse it: please do not use them to transmit
DMR on a repeater. Do not tune to a repeater's input by hand and transmit DMR
there either: the radio cannot tell that it is one.
Status: receive: from Open705, **PC-tested, radio check pending**
on ShackBox; transmit: **Transmit: bench only**.

**YSF** receives Yaesu's V/D modes (the usual "DN") and Voice FR ("VW", the
wide one), and sends V/D mode 2. Voice FR was made from Yaesu's published
document and is **PC-tested, radio check pending**: it has not been heard from
a Yaesu radio yet. The hotspot relays the V/D modes only. YSF needs no ID
number, only your call sign.

The hotspot (MENU > DV > DV GW) links D-STAR, DMR, YSF and M17 networks; its
RF transmit to a handheld is off until you turn it on (see [DV GW](#dv-gw-hotspot)). P25
reflectors have sound but take no call from here yet; NXDN reflectors show
who is talking only, with no sound and no relay to RF. The 705 as an
MMDVM modem is not built. FreeDV is
its own app, MENU > DV > FREEDV (`APPS\FREEDV.BIN`); its transmit is open, not yet checked on a radio.

### Instant replay

Keeps the last seconds of receive audio, for the call sign you just missed.

- **Turn it on:** SET > Function > Instant Replay: OFF (the default), 10 s,
  20 s, 30 s, 60 s. It takes memory only while on (30 s: about 122 KB); if
  there is not the room, the row says "30 s: no room".
- **Play:** press and let go **SPEECH** on the main screen. **Stop:**
  SPEECH again, or EXIT.
- **Save:** hold **SPEECH** for 1 s: a WAV file in `\SHACKBOX\RECORD\`
  (8 kHz), listed in MENU > RADIO > RECORD.
- Refused while transmitting, in the digital voice modes, and before
  anything has been heard. It never transmits.

Status: **PC-tested, radio check pending** (how it sounds on the
radio is not yet checked).

![SET > Function > Instant Replay set to 30 s](../site/manual/img/replay-row.png)

### GPS logger

Keeps the radio's GPS track on the card, like stock's GPS Logger.

- SET > Function > **GPS Logger** ON (or the Track row on MENU > MAPS > GPS).
- **GPS Log Interval:** Auto (a point after 25 m or a turn, a heartbeat
  every 5 minutes when parked), or 1, 5, 10, 30, 60 s.
- **GPS Log Format:** GPX (most map programs read it) or CSV.
- Files: `\SHACKBOX\LOGS\TRACK\TRK0001.GPX` and on: a new file at each
  start, at each change of interval or format, and past 1 MB. Written
  about once a minute; a battery pull loses at most the last minute.

Your track says where you have been: keep it private. Status: **PC-tested, radio check pending**.

### Web PTT

A PTT key on the radio's web page. It keys only when **all** of these are
true: SET > Function > **Transmit** is ON, SET > Function > **Web PTT** has been
turned ON on the radio since it started (it is OFF at every start), `CONSOLE_PASSWORD` is set in `WIFI.TXT`, and the page
has logged in (every command is signed, so it cannot be replayed).

- Held down, it asks to transmit; let go, it stops. It also stops when the
  page's keep-alives stop for 1.5 s (the page closed, the network lost),
  after 30 s, or when Web PTT, the password or Wi-Fi changes.
- **The audio is the radio's own microphone.** Nothing is sent from the
  browser.
- The page is plain HTTP: anyone on your Wi-Fi who sees the password can
  log in. Web PTT is treated as an automatic source: 60 key-ups
  an hour at most.
- **Open in this release, not checked on a radio.** It works once Web PTT and Transmit are both ON and a console password is set. `gen_tx lock webptt` on the USB console shuts it until the next start.

Status: **Transmit: bench only** (not yet tried on a radio). **Leave Web
PTT OFF** in this release (see [Known issues](#known-issues)).

### Web microphone

The idea: talk with the microphone of the phone or computer that has the
radio's web page open, instead of the radio's own microphone, so you can
sit away from the radio and still speak into it (voice or a digital-voice
mode). It rides on the Web PTT above: the same **Transmit** and **Web
PTT** switches, the same console password and login.
It never keys on its own; the radio still decides every time.

- **It works only on a secure (https) page.** Browsers give a page the
  microphone only over https or on `localhost`. The radio's page is plain
  http, so on it the TALK button stays greyed out with the reason shown.
  Using it needs the radio's own https page (not in this release) or a
  small relay on a computer; see `docs/WEB_MIC_DV.md`.
- **One talker.** The audio packets are signed with your logged-in Web PTT
  session, so nobody else on the Wi-Fi can talk through the radio, and a
  copied or forged packet is thrown away.
- **It drops the moment the sound stops.** If the audio stops, the page
  closes or the link stalls, the over ends at once (and Web PTT itself
  drops the key shortly after, as it does for the radio microphone).
- **Not yet routed to the transmitter.** In this release the radio
  *receives* the browser's audio into a buffer, but nothing sends it on
  the air yet: wiring it into the transmit audio path is a bench step with
  Bruce, like every other new transmit feature. So turning this on sends
  no browser audio anywhere yet.

Status: **Transport only, PC-tested, not on a radio.** Keep **Web PTT
OFF** in this release. The browser-audio-to-transmitter path and the
radio's https page are still to come.

### PSKReporter

SET > Function > **PSKReporter** reports the stations ShackBox's own
decoders hear (FT8, FT4, JT65 and WSPR) to the public PSKReporter map,
over Wi-Fi, as a receiving station. Nothing goes on the air.

- **What is sent:** your call (SET > My Station), your grid **cut to 4
  characters** (never 6, never your exact position), "ShackBox" and its
  version, and for each station heard: its call, its 4-character grid if
  it sent one, the frequency, the mode and the time.
- **When:** only while the row reads ON, your call and grid are set, the
  GPS has the time and Wi-Fi is joined. At most one report every 5
  minutes.
- **OFF by default**, also after a settings reset and on a card from an
  older build. Nothing is sent until you set the row to ON.
- The USB console's `pskrep` shows its state.
- **Modes:** FT8, FT4, JT65 and WSPR are reported today. RC1 added the
  glue to report JT9 and the free-text modes (PSK, RTTY, Olivia, CW) too,
  taking a station's call only where the text makes it certain (after a
  "DE", or a "CQ <call>" opening); those are not wired into the reporter
  yet (JT9 is a card app, and the free-text pages feed a screen), so they
  start reporting once the laptop connects them.

Status: **PC-tested, radio check pending**: nothing has been sent to
PSKReporter from a radio yet.

### Network Terminal mode

Like Icom's D-STAR Terminal Mode, for every network ShackBox links to:
the IC-705 joins a reflector or talk group over its own Wi-Fi, you talk
on the radio's own microphone with its PTT, and you hear the network on
its speaker. **Nothing is transmitted on the air: the radio is never keyed
in Terminal mode.** But what you say does go out on a real network, so it
has its own locks:

- MENU > DV > DV GW, link as usual, then **TERM** on.
- `netterm` on the USB console shows the state and the counters; `netterm lock` stops all talk until the next start.
- SET > Function > **Transmit** must be ON: Transmit OFF refuses the PTT
  and ends a talk in progress (it is your "nothing goes out" switch).
- A talk ends after **3 minutes**, like a time-out timer.
- Refused, with the reason on the page: no link, no call sign, DMR
  without a DMR ID or a talk group.
- Your call and IDs come from SET > My Station and SET > DV My Station;
  the DMR talk group from DV GW's SETUP.
- **The DMR network password** (BrandMeister's hotspot password) goes in
  `\SHACKBOX\CONFIG\HOTSPOT.TXT` as a line `DMR_PASSWORD=...`, or in DV
  GW's SETUP. It is shown as stars, never logged and never sent in the
  clear (the network asks for a SHA-256 answer). Keep `HOTSPOT.TXT`
  private, like `WIFI.TXT`.
- **More than one DMR network:** give each server its own line,
  `DMR_PASSWORD@master.example.net=...`, with the server's name exactly as
  in SETUP. A line without a server, and the password typed in SETUP, are
  sent only to the first server (name and port) they were sent to. Make sure
  SERVER is right before you turn LINK on. Change SERVER and the
  page says "no password for this server": type PASSWORD again, or add that
  server's line. Nothing changes for one server. A password has 4 to 23
  characters.
- **Private calls and parrots:** in SETUP's TG, or a saved NET VOICE room,
  add a P to the number for a private call: `9990P`. Some networks' parrot
  (it plays your call back) wants a private call, some a talk group call
  (`9990`).
- **M17 parrot:** on an M17 link, TG `9990` calls the reflector's own
  parrot (up to 10 seconds), if that reflector has one. Clear TG again
  to talk to everyone.

Codecs: D-STAR AMBE for DExtra, AMBE+2 for DMR and YSF, Codec 2 3200 for
M17. **P25 and NXDN cannot be used with Terminal mode**: no public source
describes their reflector frame body, so a PTT on a P25 or NXDN link is
refused ("no published network format"). Status: **PC-tested, radio check
pending**: tested on a computer against made-up servers only; nothing has
yet been sent to a real reflector or network.

### NET VOICE

**MENU > DV > NET VOICE** is one easy place to pick a voice network
and a room, listen, and see who is talking. It is a friendly front door
over the DV GW (hotspot) and Network Terminal above: it adds no network of
its own and has no transmit key.

- **The network tiles** show D-STAR, DMR, YSF, M17, P25, NXDN, AllStar and
  EchoLink. A tile that is ready is bright; one that needs something shows
  it (Wi-Fi, your callsign, or a DMR ID); one that is not built yet is
  dimmed, and a touch on it says so. **NXDN shows who is talking but has
  no sound yet** ("IDs only"): the voice inside its network packets has no
  published description.
  **EchoLink (over Wi-Fi).** The EchoLink tile opens its own page: the radio's
  microphone and speaker talk to one EchoLink station or conference.
  **Nothing goes on the air**, and EchoLink is never linked to another voice
  network: its rules forbid that, so the radio refuses to start it while
  DV GW, Network Terminal or AllStar is linked, and the other way round.
  - **You need** a call sign that is validated at echolink.org, and its
    password. In SETUP enter your call sign (or leave it: My Station's is
    used), name, place and password, and touch ON: it is OFF as delivered.
    The password is typed on the radio, shown as stars and never logged.
    EchoLink itself sends it as plain text, so use it nowhere else.
  - **FIND** looks for a call sign, a place or a node number in EchoLink's
    list; MORE shows the next ones. Touch a station to call it. Start with
    `*ECHOTEST*`: it plays your own voice back.
  - **From the touch until END the PTT talks to EchoLink and not to the
    transmitter**, also after you leave the page or the contact is lost.
    Transmit must be ON to talk. Only one side talks at a time.
  - **In contact but no voice?** On your router, pass UDP ports 5198 and 5199
    to the radio. Use EchoLink in one place at a time: another program signed
    in with your call sign gets in the way.
  - **Not in it:** calls that come in, the EchoLink proxy, and stations that
    use the Speex codec (the page says so).
  - The settings are in `\SHACKBOX\CONFIG\ECHOLINK.TXT`.

  EchoLink is a trademark of Synergenics, LLC. ShackBox is not affiliated with
  or endorsed by it. Status: **PC-tested, radio check pending** (never
  connected to EchoLink yet).

  **AllStar (over Wi-Fi).** The AllStar tile opens its own page: the radio is
  an AllStar node that calls another node or a hub, with its own microphone
  and speaker. **Nothing goes on the air**, and **no port has to be opened on
  your router**, because the radio calls out. In SETUP enter your node number
  and its password (from allstarlink.org; the password is typed on the radio,
  shown as stars and never logged) and touch ON: it is OFF as delivered. Then
  CALL A NODE, or touch one you called before. **From the call until you touch
  END the PTT talks to AllStar and not to the transmitter**, also after you
  leave the page; Transmit must be ON to talk. The settings are in
  `\SHACKBOX\CONFIG\ALLSTAR.TXT`; a line `FAV=2000 My hub` there gives a node
  a name. **This version does not connect to AllStarLink yet:** it says so
  when you call. AllStarLink and AllStar are trademarks of AllStarLink, Inc.
  ShackBox is not affiliated with or endorsed by it.
- **Your saved rooms** (FAVORITES) are kept in
  `\SHACKBOX\CONFIG\NETVOICE.TXT`, one line per room:
  `NET;LABEL;HOST;ROOM`. HOST is the server, with `:port` only when it
  is not the network's own. ROOM: D-STAR the reflector and module
  (HOST may be empty), DMR and NXDN the talk group, M17 the module;
  YSF and P25 need none. Examples: `D-STAR;RefA;;XRF012 A`,
  `DMR;Local;master.example.net;31665`, `M17;Mine;m17.example.net;C`.
  A blank line or one starting with `#` is a
  comment; a bad line is skipped, never a crash. **RECENT** shows the last
  rooms you linked. Touch a room to listen.
- **LISTEN / STOP** starts and stops the link, exactly as DV GW's LINK
  does; it plays the network on the speaker. By itself it only listens.
  **While HOTSPOT runs (DV GW > LIVE), or with RF TX ON in DV GW's SETUP, the
  calls of a room you touch here go on the air as well, and no question is
  asked.** The page then says "RF TX ON: network calls go on the air". To only
  listen, touch RADIO in LIVE first.
  **Save room** adds the linked room to your favorites.
- **The status line** shows *Not linked*, *linked*, *Listening* or
  *Talking*, with the room. The **last call heard** is shown; touch it to
  open that station's info page.
- **TALK** says how to talk: DV GW, TERM on, Transmit ON, then the
  radio's own PTT. A talk goes to the network, never on the air.
- **First time:** set your callsign in SET > My Station and turn Wi-Fi on
  in SET > WLAN Set; DMR also needs your DMR ID.

To change the underlying network's server, module or DMR talk group in
detail, use **DV GW > SETUP**; NET VOICE links to what SETUP and your saved
rooms describe. Status: **PC-tested, radio check pending** (built and shown
in the screen simulator; not yet linked from a radio).

### Phone keyboard

The IC-705's Bluetooth module cannot connect to a keyboard. Instead, type
from a phone, tablet or computer on the same Wi-Fi (with its own keyboard,
or a Bluetooth keyboard paired to it):

1. Open a text field on the radio first (an on-screen keyboard, a call
   sign or a number popup).
2. On the phone, open `http://<radio>/kbd` (for example
   `http://ic705.local/kbd`, or the address shown on SET > WLAN Set), or
   **Keyboard** in the radio's web page's top bar. It asks for the
   [console password](#console-password); with none set in `WIFI.TXT`
   the page is closed.
3. Type. Letters, digits, punctuation, Backspace, Delete, the arrow keys,
   Home, End and Esc work; "A line at a time" sends a whole line on
   Enter, for a slow link. The radio shows **WEB KBD** while a page is
   connected and a text field is open.

- **Enter** is the field's OK only where OK sends nothing on the air (a
  setting, a call sign, a log entry, a password). Where OK would transmit
  (PSK, RTTY, Olivia and Hell lines, the BBS's send, the APRS beacon),
  the text is typed but Enter is held back: press OK on the radio.
- A password field's text shows as stars on the page; nothing typed is
  logged. Keys typed while no field is open are dropped.

Status: **PC-tested, radio check pending** (not yet tried from a
phone).

### Choosing the FPGA

The FPGA is the chip that turns the radio's signals into numbers and back.
Two designs can run it:

- **ShackBox's** (`\IC-705\FPGATEST.BIN`, built from VA3BPF's Open705 design,
  MIT licence, with our fixes; it comes with the release): the default whenever the file is on the card. With it:
  the wide band scope (0 to 32 MHz) and WFM RDS. The status bar
  says "TEST FPGA" only for another design than this release's.
- **Stock** (Icom's): loaded from the radio's own memory, so it needs no
  file. It runs when you choose it, and by itself when `FPGATEST.BIN` is
  missing or does not start (the screen says so).

Choose at SET > Function > **FPGA**; it takes effect at the next start (the
row offers a restart). **FPGA Running** shows which one runs now. If you
chose Stock in an earlier build, that choice is kept.

**Transmit on this release's ShackBox design works as on stock's**, with no
question: ShackBox takes the SHA-256 of the design it loads and knows the
release's. On **any other** `FPGATEST.BIN` transmit is refused until you
allow it at SET > Function > TX on Test FPGA, again at every start. If the
file can not be read for the check, it counts as another. VA3BPF's original has a
known fault: each transmit I sample is paired with the previous Q sample,
so on SSB and the data modes the opposite sideband is only 14 to 34 dB
down (FM and digital voice carry a mirror about 13 dB down). The card's
default is ShackBox's fixed build ("fixed2"). It pairs each I with the
same frame's Q, and was measured on the bench in December 2026. The original stays on the card as `\IC-705\FPGA\VA3BPF.BIN` for
comparison ("The FPGA in this release" in
[Installing and updating](#3-installing-and-updating) says how to switch). Receive was checked on the radio on Stock and on VA3BPF's original
(2026-12-19) and on fixed2 (2026-12-20 and 12-22: the UI self-test, FT8
on 40 m).

### Wi-Fi on the radio

See [Wi-Fi](#wi-fi) in chapter 3, and [SET > WLAN Set](#set--wlan-set).
Wi-Fi carries the web page, the console and updates over the network, the
hotspot (DV GW), HOME and DMM. The web page and the console over the
network need `CONSOLE_PASSWORD` in `WIFI.TXT`: without it they are
closed. **Never share `WIFI.TXT`**: it holds your network's password and
the console password in plain text.

### A microphone on the PC

SET > Function > **MOD Input** at **USB**: the radio's PTT sends what the PC
plays into the radio, not the radio's own microphone. It is Icom's MOD Input >
DATA OFF MOD = USB. MIC is the default.

1. Connect the radio to the PC with the USB cable. Windows shows a playback
   device named "USB Audio CODEC".
2. Send your microphone to it. With audio software (a mixer, a DAW): choose
   "USB Audio CODEC" as its output. With Windows alone: Sound settings > More
   sound settings > Recording > your microphone > Properties > **Listen** >
   tick **Listen to this device**, and choose "USB Audio CODEC" under
   "Playback through this device".
3. Do not make "USB Audio CODEC" the PC's default output: Windows' own sounds
   would go on the air.
4. On the radio: SET > Function > **MOD Input** to USB, and choose USB, LSB, AM
   or FM.
5. Set the level into a dummy load, at low power: MULTI > MIC GAIN on the radio
   and the device's volume on the PC. The ALC should only just move on peaks.
6. Hold the PTT and talk. It sends for as long as you hold it; a pause does not
   end it.
7. **To key from the PC as well** (the PTT works either way): turn SET >
   Function > **CI-V USB** ON. In the PC program choose the radio "Icom IC-705",
   the radio's CI-V COM port, address A4h, and **PTT by CAT** (CI-V). DTR and RTS
   key nothing.

- Transmit, Max TX Power, the band plan, the SWR trip and the Time-Out Timer
  hold, as with the radio's microphone. MIC GAIN, TX EQ and COMP work on the
  PC's sound too.
- **While MOD Input is USB, a program on the PC can key the radio** whenever
  Transmit is ON. If the program closes its port or the USB cable comes out,
  it ends at once; a program that never raises DTR is ended by the Time-Out
  Timer.
- A Bluetooth headset's PTT still sends the headset. VOX and the digital voice
  modes still use the radio's microphone.
- Set it back to MIC when you unplug the PC, or the PTT sends silence.
- Inside a card app the PTT always sends the radio's own microphone,
  whatever MOD Input says.
- **Inside a card app the PTT sends the microphone**, also at USB. An app
  started with MOD Input at USB says so for a few seconds.
- PACKET > PC TX is something else: it is for data programs, and ends after a
  short quiet.

Status: **PC-tested, radio check pending**: a beta test. First into a dummy load,
at low power.

### USB audio

SET > Function > **USB Audio** ON makes the radio a USB sound card input on
the same cable: the receive audio to the PC (WSJT-X, fldigi, a recorder),
16 kHz mono. The cable is detached and attached again when you change it.

- On Windows it shows as a microphone named "ShackBox RX audio"; no driver
  is needed. Pick it as the input in WSJT-X or fldigi.
- The level is the audio before the AF knob: set it with the PC's input
  volume. It is squelched like the speaker.
- **Receive only:** there is no way for the PC to send audio to the radio.
- It is separate from the IC-705's own USB sound chip, which the PC also
  sees whenever the cable is in.

Status: **PC-tested, radio check pending**.

### CI-V over USB

SET > Function > **CI-V USB** ON adds a second serial port on the USB cable
that speaks Icom's CI-V, for wfview, hamlib (WSJT-X and fldigi as "Icom
IC-705") and logging programs. **CI-V Address** is A4h by default.

- The PC can read the frequency, mode, filter and S-meter, and set the
  frequency, mode and filter.
- It can also read and set the **AF gain, RF gain and squelch** (CI-V 14 01,
  14 02, 14 03). This is the same as turning the AF/RF-SQL knob: the level is
  saved, and the knob goes on from there.
- **Receive only:** PTT and every transmit command are answered NG; the PC
  can never key the radio or change the transmit switch, the power cap or
  the band limits.
- The console stays on its own port; `ic705_update.py` finds the console,
  not the CI-V port.

Status: **PC-tested, radio check pending**.

### FM repeaters: duplex, tones, split and busy lockout

New in this release (Bruce asked for them 2026-12-23). They work like a
stock IC-705's.

**Duplex and Auto Repeater**

- **FUNCTION > DUP** steps SIMPLEX, DUP-, DUP+. **FUNCTION > REV** tunes
  to the repeater's input with the direction swapped (to listen there);
  touch it again to go back. Not saved.
- **SET > Function > Auto Repeater** (ON by default): on 2 m and 70 cm the
  shift is picked from the US band plan by frequency (for example 146.940
  gives DUP- 600 kHz, 444.100 gives DUP+ 5 MHz). The tag DUP- or DUP+
  shows on the screen.
- **While you transmit** the frequency on the main screen is the one you are
  sending on, **in red**: 146.940 with DUP- shows 146.340. It goes back to
  the receive frequency, in white, when you let go. The same with SPLIT and
  dTX. (New in update 10; PC-tested, radio check pending.)
- **SET > Function > Duplex Offset**: the band's offset (10 m 100 kHz, 6 m 1 MHz,
  2 m 600 kHz, 70 cm 5 MHz by default). Touch it to type another in kHz, for
  example 9400 for a hotspot that listens 9.4 MHz lower.
- Duplex applies to FM and DV voice (the microphone, Bluetooth, the web
  PTT, voice memories, DTMF). Data and CW stay simplex.
- A repeater input outside the band plan is refused: for example 147.990
  DUP+ would transmit on 148.590, so the screen says "TX 148.590000 MHz
  outside the band plan".
- Checked on the bench 2026-12-24 (146.940, 147.990, 444.100).

**Tones (CTCSS and DCS)**

- **FUNCTION > TONE** steps OFF, TONE (sends the tone), TSQL (sends it and
  opens the squelch only on it), DTCS (DCS code).
- In FM, **MULTI > TONE** sets the CTCSS frequency (88.5 Hz by default);
  in DTCS the same row steps the DCS codes, N (normal) then R (reversed).
- The tag on the screen shows the tone in use (for example "T 100.0").
- **Which tone does this repeater use?** Listen to it in FM, then **MENU >
  SCAN > TONE SCAN**. When its CTCSS tone is found the key shows it, for
  example "100.0 Hz: touch to use it"; that touch saves it as your tone, and
  FUNCTION > TONE turns it on. It works only if the repeater sends its tone
  out as well (some do not), it does not find DCS codes, and it never
  transmits.
- **1750 Hz**, the tone that opens some European repeaters: hold the PTT in
  FM, press FUNCTION, and touch **1750 Hz** (it stands where TONE is while you
  transmit). It sends the tone for one second on the transmission already
  going; it never starts one.
- The USB console has the same: `tone off|tone|tsql|dtcs`,
  `tone ctcss 100.0`, `tone dcs 023 [inv]`, `tone burst [ms]` (the 1750 Hz
  burst some European repeaters need) and `tone scan` (finds the tone of a
  signal you hear).
- Status: built and host-tested; the 100 Hz tone was seen on the bench
  2026-12-24, and a 2 m repeater that needs a tone opened to ours on
  2026-12-31. DCS, tone squelch, the burst and tone scan are still to be
  checked.

**VFO A and VFO B**

- The radio is on one VFO; the other keeps its own frequency and mode, also
  over a power-off. The top right of the main screen says which one is on
  and, under the tuning step, where the other one is.
- **FUNCTION > A/B** changes over. **FUNCTION > A=B** copies the one in use
  into the other.
- With SPLIT on, A/B exchanges the receive and the transmit frequency.
- From a memory channel, A/B first goes back to the VFO. It does nothing
  while transmitting.
- Status: tested on a computer only.

**Preamplifier on VHF and UHF**

- **FUNCTION > P.AMP** turns the preamplifier on (the default) or off on
  VHF and UHF, for receive only, until the radio is switched off. On HF it
  steps through P.AMP1, P.AMP2, OFF and ATT as before.
- Status: tested on a computer only.

**dTX (XIT) and SPLIT**

- **Hold RIT/⊿TX for 1 second** to turn dTX on or off; a short press turns
  RIT on or off. While either is on, the **MULTI** knob moves the offset,
  10 Hz a click (up to ±9.99 kHz), and holding MULTI 1 second clears it.
  The tag shows "RIT", "dTX" or "R+dTX" and the offset.
- **FUNCTION > SPLIT**: transmit on the other frequency. Turning it on
  keeps the frequency shown as the transmit frequency; tune away to listen.
  Hold **XFC** to listen on the transmit frequency (the MAIN dial then
  moves it).
- **SET > Function > Cross-band Split** (OFF by default): lets SPLIT receive on
  2 m and transmit on 70 cm, or the other way round, for satellites and
  transverters. Set VFO A to the receive and VFO B to the transmit frequency,
  go back to VFO A and turn SPLIT on. **TRACK** also moves the transmit
  frequency with the dial, by as much (QO-100 and other satellites that do not
  invert). HF and 6 m are left out, both sides use the same mode, and the radio
  can not listen while it transmits. **Not yet checked on a radio: first into a
  dummy load, at low power, on both bands.**
- dTX goes on top of the frequency; SPLIT replaces it; RIT never moves the
  transmitter.
- Checked on the bench 2026-12-24: dTX +1 kHz transmitted 1 kHz up, SPLIT
  transmitted on its frequency, RIT alone left the transmitter where it
  was.

**Busy Lockout**

- **SET > Function > Busy Lockout** (OFF by default): the PTT is refused
  while the squelch is open on a signal, and works again when it closes.
  In FM a station with another tone than your TSQL or DTCS counts too, though
  you do not hear it; in digital voice a call from the network does not (both
  new in update 10).
  With the squelch fully open it refuses every time (by design).
- Status: built and host-tested; bench check with a second radio to do.

**D-STAR TX message**

- **DV My Station > TX Message (D-STAR)**: up to 20 characters sent in D-STAR's
  slow data with each transmission, as a stock radio shows them.
- Status: built and host-tested; bench check on a D-STAR receiver to do.

**D-STAR position (D-PRS)**

- **SET > DV My Station > Send Position (D-PRS)** (OFF by default): when ON,
  each D-STAR transmission carries your GPS position in its slow data, first
  after about one second, then every ten. Gateways that pass D-PRS on put
  you on the public APRS map, so anyone can see where you are.
- It needs a good GPS fix: 3D, from five satellites or more (with fewer the
  place can be many kilometres off). The last good one is used for up to 30
  seconds. Without one nothing is added and the row says "ON: no good GPS
  fix". The APRS beacon needs a good fix too. The symbol and comment
  are those of the APRS beacon. The radio never transmits by itself for this,
  and never adds your position to a hotspot caller's transmission.
- Hold the PTT for about two seconds or more: a shorter over ends before
  the position is complete.
- Status: **locked, it stays OFF** until it has been checked into a dummy
  load with a second D-STAR receiver. Receiving other stations' positions
  works without it (the APRS page).

### DSB and ISB receive

Two more kinds of suppressed-carrier AM, chosen inside SSB on the **QUICK
MENU** (press QUICK) in LSB or USB:

| Row | Values (a touch steps them) |
|---|---|
| SSB RX | SSB (as normal), DSB, ISB |
| ISB Listen | Both, USB, LSB: what ISB plays |
| ISB Other Side | Off, PC: what ISB sends beside your voice (locked, see below) |

- **DSB:** both sides of a suppressed carrier, demodulated together. Tune
  to the carrier, as for AM.
- **ISB:** two different programmes in the upper and lower sidebands,
  separated. ISB plays in mono for now (stereo to the headphone jack is not
  built).
- The passbands are fixed (DSB 3 kHz each side, ISB 300-3000 Hz each side);
  FILTER and PBT do nothing there. Not saved: every start is SSB.
- **Transmit:** DSB sends DSB (both sides, suppressed carrier, SSB's TX
  bandwidth on each side, SSB's peak power), voice only; refused within
  3 kHz of a band edge. Checked on the bench 2026-12-24: both sidebands
  equal, carrier 51 dB down, refused near the band edge.
- **ISB transmit is built but locked until its check into a dummy load:**
  every keying is refused while ISB is chosen ("mode is receive only
  (ISB)"). Once unlocked it puts your voice on the mode's own sideband and
  the computer's USB sound, or nothing, on the other, at SSB's peak power.
- It needs ShackBox's `DSPPROG.BIN`; otherwise the rows are greyed.

Status: **PC-tested, radio check pending**.

### Japanese language pack

ShackBox's screens can be shown in Japanese. Every screen string comes from
one table, and a translation file on the card replaces it.

- Copy the language file to `\IC-705\LANG.TXT` and its font to
  `\IC-705\LANG.FNT`, pick it in **SET > Display > Language** (the
  key reads `LANG.TXT`, or "no LANG.TXT" and stays English when the file
  is missing), then switch off and on. **English** there goes back to
  English at the next start. One language at a time.
- English is the default, also after updating from an earlier beta: if
  you used Japanese before, pick it once in SET > Display > Language.
- The Japanese text (`src/ui/lang/ja.txt` in the firmware source) is
  **machine-drafted** and needs a native speaker's review. Mode names and
  ham terms (FT8, SWR, CW, SSB, CI-V) stay in English letters.
- The font is made on a PC from Noto Sans JP with `tools/lang_font.py`
  (about 138 KB). The firmware's `docs/LANGUAGES.md` says how to make and
  check a translation (`tools/lang.py`).
- **One file covers the apps too.** The card apps (NAVTEX, WEATHER, the
  rest) draw their words from the same `LANG.TXT`, so a single translation
  file on the card is shown on every screen, ShackBox's and the apps'.
  The radio keeps in memory only the words the program running can show, so
  the main program's memory stays modest although the one file holds every
  app's words; each app, when you open it, reads the file for its own.

Status: **PC-tested, radio check pending** (seen in the
simulator). Japanese radios themselves are untested.

---
## 6. The SD card

ShackBox uses two folders at the top of the card. Names are 8.3 only (up to
8 characters, a dot and 3), in capitals. The folders in `\SHACKBOX` are
made at the first start.

### The folders

```text
\IC-705\                 the programs, the settings, what the tools put there
    BOOT.BIN  APP.BIN  DSPPROG.BIN     ShackBox itself
    FPGA.BIN  FPGATEST.BIN             the FPGA designs (stock's, made from your Icom package; Open705's)
    705SDB40.dat  705E140.dat          the boot hook and your package, for stock's Firmware Update
                                       (it lists only the .dat files right here, not in a folder)
    SETTINGS.BIN  SETTINGS.BAK         your settings, written in turn
    SETBAK.BIN                         SET > SD Card > Save copy
    EEPR705.BIN  EEPR706.BIN           the radio's EEPROM backup   (private)
    A<yymmdd>.BIN  B<yymmdd>.BIN       its dated copies             (private)
    EEPROM.TXT  EECHECK.TXT            its notes
    WIFI.TXT                           Wi-Fi network and passwords  (private)
    LOG.TXT  LOG1.TXT .. LOG3.TXT      the radio's log               (private)
    IDS.BIN                            the DMR ID database, from an older card (optional; a newer one is in
                                       \SHACKBOX\CONFIG and is used first)
    LANG.TXT  LANG.FNT                 a language pack (optional)
    SAT\TLE.TXT  SAT\SATS.TXT          the SAT page's files
    EMNETS.CSV  EMBATT.CSV             EMERGENCY's nets and battery table
    EMLOG.TXT  EMLOG.ADI               EMERGENCY's net log           (private)

\SHACKBOX\
    MAPS\WORLD.MAP                     the CLOCK page's map
    SPLASH\SPLASH.BMP                  the start screen
    SSTV\  RECORD\  PICTURE\           pictures, recordings, D-STAR pictures
    NAVTEX\  BBS\  ACARS\  POCSAG\  AIS\   what those pages keep
    CONFIG\                            the files you edit on a PC (below)
    LOGS\                              SCANLOG.CSV, CONTEST.TXT, CONTnnnn.TXT
        DMM\  POTA\  FOX\  TRACK\      the meter's, POTA/SOTA's, fox hunts', GPS tracks
    THEMES\NAME.THM                    colour themes
    MORSE\                             the Morse trainer's files and books
    MESSAGES\                          radiogram and ICS-213 forms (MESSAGES app)
```

On a card used with an older build, the files now in `CONFIG` are copied
there once at the first start and the old ones renamed `*.OLD`, so there is
one copy to edit. A folder's files are also found in their old place in
`\IC-705` if they are still there.

### If the card has a problem

ShackBox expects the card to come and go. If the card is missing, pulled out
while you are using it, full, write-protected, or a file on it is empty or
damaged, the radio and its apps say what is wrong in a plain line and keep
running: nothing freezes, and nothing that was already saved is lost. A page
that cannot read a file shows its own note — for example the SAT page says a
satellite file is too big or missing — instead of going blank, and a page
that cannot save (a full or write-protected card) says so and stays on
screen. Put a good card back in, or fix the file on a PC, then open the page
again.

### Files you can edit

Write them on a PC as plain text (UTF-8 or ASCII), with the card out of the
radio, or send them with `tools/ic705_update.py`. Lines starting with `#`
are comments. A bad line is skipped (and said in the log) unless the file
says otherwise.

| File | What for | Format |
|---|---|---|
| `\SHACKBOX\CONFIG\MEMORY.CSV` | MENU > RADIO > MEMORY's 100 channels | `CH,FREQUENCY,MODE,NAME` (MHz; the mode as the radio shows it; name up to 16, no commas) |
| `\SHACKBOX\CONFIG\MPAD.CSV` | MENU > RADIO > MPAD | `FREQUENCY,MODE`, newest first |
| `\SHACKBOX\CONFIG\DTMF.CSV` | MENU > TOOLS > DTMF | `CH,CODE` (0-9, A-D, `*`, `#`) |
| `\SHACKBOX\CONFIG\CHIRP.CSV` | MEMORY > CHIRP | see [CHIRP.CSV](#chirpcsv) |
| `\SHACKBOX\CONFIG\SCANNER.CSV` | SCAN > SCANNER | see [SCANNER.CSV](#scannercsv) |
| `\SHACKBOX\CONFIG\SCAN\*.CSV` | SCAN > SCANNER's other lists | as [SCANNER.CSV](#scannercsv); the file's name, up to 8 letters, is the list's |
| `\SHACKBOX\CONFIG\RPT.CSV` | DV MEMORY and DR | see [RPT.CSV](#rptcsv) |
| `\SHACKBOX\CONFIG\REPEATER.CSV` | RPT DIR, ROUTE | see [REPEATER.CSV](#repeatercsv) |
| `\SHACKBOX\CONFIG\ROUTE.GPX` or `ROUTE.TXT` | ROUTE | see [ROUTE.GPX and ROUTE.TXT](#routegpx-and-routetxt) |
| `\SHACKBOX\CONFIG\KEYER.TXT` | KEYER | see [KEYER.TXT](#keyertxt) |
| `\SHACKBOX\CONFIG\USER.CSV` | the hotspot's SETUP > LINKS > IDs | RadioID.net's `user.csv`, downloaded by you; MAKE turns it into `IDS.BIN` beside it |
| `\SHACKBOX\CONFIG\HOME.CSV` | HOME | `#pin,` line (required), optional `#lockout,`, `#freq,`, `#mqtt,`, `#client,` lines, then `code,name,type,target,payload` (type GET, POST or MQTT; plain `http://` only). See the firmware's `docs/HOME_AUTOMATION.md` |
| `\SHACKBOX\CONFIG\DMM.TXT` | DMM | `HOST=` and `PORT=` of the Wi-Fi bridge |
| `\SHACKBOX\CONFIG\PRESETS.TXT` | PRESETS | one preset a line; the format is in the ShackBox repository's `docs/PRESETS.md` |
| `\SHACKBOX\CONFIG\AWARDS.TXT` | which awards to track | see [AWARDS.TXT](#awardstxt) |
| `\SHACKBOX\LOGS\POTA\PARKS.CSV` | POTA's park names | `reference,name,location,grid,latitude,longitude`, sorted by reference |
| `\SHACKBOX\LOGS\POTA\SUMMITS.CSV`, `WWFF.CSV` | NEAREST on the POTA page (as `PARKS.CSV`, which then needs its heading line) | a heading line naming the columns: `reference`, `name`, `latitude`, `longitude`, any order |
| `\SHACKBOX\MORSE\NAME.TXT` | MORSE's FILE and BOOK | plain text; a training file one item a line, at most 32 KB and 1024 lines |
| `\SHACKBOX\CONFIG\LAYOUT.JSN` | the main screen's layout, in place of the built-in one | for developers (`src/ui/layout/README.md`) |
| `\SHACKBOX\THEMES\NAME.THM` | a colour theme | see [Themes on the card](#themes-on-the-card) |
| `\IC-705\EMNETS.CSV` | EMERGENCY's nets | see [EMNETS.CSV](#emnetscsv) |
| `\IC-705\EMBATT.CSV` | EMERGENCY's time left | `mv,percent` header, then 2 to 16 lines of millivolts and percent, rising; measured on **your** battery |
| `\IC-705\SAT\TLE.TXT`, `SATS.TXT` | SAT | see [The SAT files](#the-sat-files) |
| `\IC-705\WIFI.TXT` | Wi-Fi | see [Wi-Fi](#wi-fi) |
| `\SHACKBOX\SPLASH\SPLASH.BMP` | the start screen | 480 x 272, 16- or 24-bit uncompressed BMP (`tools/png2bmp.py` makes one) |

#### SCANNER.CSV

```text
FREQUENCY,MODE,NAME,GROUP,PRIORITY,LOCKOUT,CODE
162.550,FM,NOAA WX,WEATHER,,
155.475,FM,Example Fire,FIRE,Y,
460.500,P25,Example North,POLICE,,,293
460.600,DMR,Example Tac,POLICE,,,1/2
460.700,AUTO,Example Mixed,POLICE
SET,RESUME_S,4
```

(The frequencies are made up. The other lists, in `\SHACKBOX\CONFIG\SCAN\`, are
written the same way.)

- FREQUENCY: MHz (`155.475`) or Hz without a point.
- MODE: `FM` (or `NFM`), `AM`, `P25`, `DMR`, `NXDN`, `NXDN-N`, `DV`, `YSF`,
  or `AUTO` (also `DIGITAL`): the digital mode found on the air.
- NAME: up to 16 characters (in double quotes if it has a comma).
- GROUP: up to 10 characters; empty is OTHER; at most 8 groups.
- PRIORITY, LOCKOUT: `Y`, `YES` or `1`; empty for no. May be left off.
- CODE (digital channels of one mode, not AUTO; empty for any): P25 the
  NAC in hex (`293`), DMR the colour code and a slot after a slash (`1/2`),
  NXDN the RAN (`1` to `63`).
- `SET,NAME,number` lines change the times: `DWELL_MS` (150; 50 to 5000; over 150
  each channel is listened to that long, empty or not),
  `RESUME_S` (2; 0 to 60), `PRIORITY_S` (2; 1 to 60), `BUSY_S` (60; 0 or
  10 to 3600), `SKIP_S` (60; 5 to 3600).
- SCAN > SCANNER > SOURCE > ADD writes a line at the end of this file; the
  rest of it stays as you wrote it, and the file before is `SCANNER.OLD`.
- At most 200 channels and 64 KB. The header line is optional. A bad line
  (or one in 824-849 or 869-894 MHz) is skipped and counted on the page.

#### TRUNK.CSV

For [P25 TRUNK](#p25-trunk-card-app-receive-only). One keyword a line; `#`
starts a comment. The frequencies, NAC and talk groups below are made up.

```text
NAC,293
CC,453.012500
CC,453.062500
TG,1001,5
NAME,1001,Fire Dispatch
TG,1002
NAME,1002,Fire Tac 2
TG,1003,DENY
NAME,1003,Ops (encrypted)
UNLISTED,OFF
SET,HANG_MS,2000
```

- `CC,<freq>`: a control channel to try, in MHz (a point) or Hz (no point);
  up to 8. A control channel in a cellular band or outside the receiver's
  range is refused and counted.
- `TG,<tg>[,<priority>][,DENY]`: a talk group to follow (priority 0–255,
  higher wins when two are granted at once; `DENY`, `LOCKOUT` or `NO` never
  follows it); up to 64.
- `NAME,<tg>,<text>`: the name P25 TRUNK shows beside a talk group.
- `NAC,<nac>`: follow only this NAC (hex `000`–`FFF`); `0` or absent means
  any.
- `UNLISTED,ON`/`OFF`: follow talk groups not in the list as well (denied
  ones are still skipped). Off by default.
- `SET,<name>,<ms>`: timers — `HANG_MS` (stay after a call ends),
  `VOICE_MS` (leave when no voice is heard), `CC_LOST_MS` (control counts
  as lost), `DWELL_MS` (time on each control channel while hunting), each
  within a range.
- A bad line is skipped and counted. Read only; nothing is written back.

#### EMNETS.CSV

```text
# County nets (made up)
name,freq_hz,mode,tone,offset_hz,schedule
ARES VHF,146940000,FM,100.0,-600000,Sun 2000 local
HF STATE,3940000,LSB,,,Daily 1800 local
```

Checked strictly: the header exactly as above; exactly six fields; no
quotes; frequency in **whole hertz**; mode FM, NFM, AM, USB, LSB, CW, RTTY,
DV, DMR, YSF, P25, NXDN, M17 or PKT; name 1 to 16 characters, each once;
at most 32 nets and 8 KB. The first problem is shown with its line and
field, and then no net is loaded.

#### RPT.CSV

One D-STAR repeater a line, up to 100 and 16 KB:

```text
NAME,CALL,GATEWAY,FREQUENCY,DUPLEX,OFFSET,MODE,GROUP,LAT,LON
Example,N0CALL B,N0CALL G,145.500000,-,0.600000,DV,Club,45.0,-75.0
```

CALL is R1 with its module letter; GATEWAY is R2 (empty: CALL's call with
G); FREQUENCY the output in MHz; DUPLEX `-`, `+` or empty; OFFSET in MHz;
MODE `DV` or `FM`; GROUP up to 12 characters; LAT and LON in decimal
degrees (both or neither, for NEAR). No quotes, no commas inside a field.

#### REPEATER.CSV

For RPT DIR. The first line that is not a comment names the columns, in
any order (other columns are ignored, so a spreadsheet's extras can stay):
`Frequency` (or `Output`), `Offset` (or `Input`), `Tone`, `DCS`, `Mode`,
`Call`, `Name`, `Lat`, `Lon`. The columns Frequency, Lat and Lon are needed;
a repeater whose Lat and Lon are both empty is listed after the others, and
ROUTE leaves it out. MEMORY > SAVE TO REPEATERS writes this file too, and
keeps the one before it as `REPEATER.OLD`.

```text
Frequency,Offset,Tone,Mode,Call,Name,Lat,Lon
146.940,-0.600,100.0,FM,N0CALL,Hilltop,42.36,-71.06
```

#### ROUTE.GPX and ROUTE.TXT

For ROUTE. The route you plan to travel, so ROUTE lists the repeaters
along it (from REPEATER.CSV). Put one of these in `\SHACKBOX\CONFIG`:

- `ROUTE.GPX`: a GPX file — a track, route or waypoint file as a map or
  sat-nav program saves it. ShackBox reads the latitude and longitude of
  every `<trkpt>`, `<rtept>` and `<wpt>`, in file order; everything else
  (elevation, time, names) is ignored.
- `ROUTE.TXT`: a plain list, one `lat,lon` a line in decimal degrees
  (north and east positive). Blank lines and lines starting with `#` are
  skipped.

```text
41.5500,-72.6100
41.7000,-72.7400
41.9000,-72.8000
```

ROUTE.GPX is used if present, otherwise ROUTE.TXT. At most 256 KB and 2000
points (a longer track should be decimated first). Nothing is written back.

#### CHIRP.CSV

CHIRP's generic CSV:

```text
Location,Name,Frequency,Duplex,Offset,Tone,rToneFreq,cToneFreq,DtcsCode,DtcsPolarity,RxDtcsCode,CrossMode,Mode,TStep,Skip,Power,Comment,URCALL,RPT1CALL,RPT2CALL,DVCODE
```

Location must be the first column (the channel, 1 to 100); the others are
found by name, in any order, and unknown columns are ignored. ShackBox
keeps the frequency, mode and name in `MEMORY.CSV`, and duplex, offset,
tones, DCS, skip and the comment in `MEMEXT.CSV` (not used on the air
yet). Power is never imported; IMPORT says so. D-STAR calls are kept.
Up to 256 KB.

#### KEYER.TXT

```text
1=CQ TEST {MYCALL} TEST
2={CALL} {RST} {NR}
3=TU {MYCALL}
```

`N=text` for memories 1 to 8. Fields: `{MYCALL}` `{CALL}` `{RST}` `{NR}`
`{EXCH}` `{NAME}` `{CLASS}` `{SECT}` `{GRID}`.

#### The SAT files

- `\IC-705\SAT\TLE.TXT`: element sets (three lines a satellite), up to
  48 KB. Refresh it weekly. AMSAT's daily file is the easy one: open
  `https://www.amsat.org/tle/dailytle.txt` in a browser and save it as
  `TLE.TXT`. CelesTrak's amateur group works too.
- `\IC-705\SAT\SATS.TXT` (optional): which satellites, in order, and their
  downlinks: `NORAD  MHz  MODE  [name]` a line, MODE FM, USB, LSB, CW or AM.
  The uplink goes after the name: `up=145.850 tone=67.0 arm=74.4` (FM), or
  `up=145.965 inv pass=60` (a transponder: the middle of its passband, `inv`
  if it inverts, its width in kHz).

Both can be sent over USB: `python3 tools/ic705_update.py amateur.txt=SAT/TLE.TXT`.

#### Themes on the card

`\SHACKBOX\THEMES\NAME.THM`, one `role=#RRGGBB` a line; roles left out keep
Classic's colours:

```text
# ShackBox theme: Sunset
background=#120A1C
text=#FFE8D0
tx=#FF3040
waterfall=amber
```

- Roles include `background`, `panel`, `key`, `edge`, `text`, `text_dim`,
  `accent`, `adjust`, `good`, `tx`, `data`, `select`, `popup`, `meter` and
  the scope's `scope_*`; the firmware's `docs/THEMES.md` lists them all.
- `waterfall=` takes `blue`, `amber`, `green` or `grey`.
- `tile_radius=` 0 to 16, `tile_shape=` `raised` or `flat`, `list_style=`
  `lines` or `tiles`.
- Text and the transmit colour must stand out (a contrast check). A card
  theme that fails is mended with Classic's colours and the screen says
  "Low contrast"; the editor will not save such a theme.

### Private files: never share these

Some files on the card hold things about you, your radio or your home.
Never post them, attach them to a bug report or put them on a shared card:

| File | Why |
|---|---|
| `\IC-705\WIFI.TXT` | Your Wi-Fi network's name and **password**, and the console password, in plain text |
| `EEPR705.BIN`, `EEPR706.BIN`, `A*.BIN`, `B*.BIN`, `EEPROM.TXT`, `EECHECK.TXT` | Your radio's own calibration and settings. Keep a copy off the card, privately |
| `SETTINGS.BIN`, `SETTINGS.BAK`, `SETBAK.BIN` | Your settings, including your call and grid |
| `LOG.TXT` .. `LOG3.TXT` | The radio's log: may show positions, networks and calls heard |
| `\SHACKBOX\LOGS\TRACK\`, `FOX\`, `POTA\`, `CONTEST.TXT`, `SCANLOG.CSV`, `EMLOG.*` | Where you have been, who you worked, what you listened to |
| `HOME.CSV` | Your home system's addresses, tokens and PIN |
| `*.P12`, `\SHACKBOX\CONFIG\TQ8\` | Your LoTW certificate and its key, sealed (chapter 9) |
| `\SHACKBOX\LOGS\TQ8\`, `LOCS.TXT` | Your signed contacts, and where you were |
| `ACARS\`, `POCSAG\`, `AIS\` | Messages heard; pager messages can be personal |

The ShackBox tools never pack or overwrite these files.

### The one logbook on the card (now written; its own pages come in a later release)

ShackBox keeps a single logbook that every mode writes to, in
`\SHACKBOX\LOGS\BOOK`. The radio now writes it: when you log a contest
contact (CONTEST), a park or summit contact (POTA), or a contact from one of
the card apps (JT9 and the rest), ShackBox adds it to this one logbook as
well as to that mode's own file, so your whole log is in one place. CONTEST,
POTA and the other modes keep their own files and rules exactly as before.
The entry card you fill in by hand is built (see "The log entry card"
below); the LOG page that browses, searches, edits, imports, exports and
tidies the logbook comes in a later release. In `\SHACKBOX\LOGS\BOOK` you
will find:

- `LOG.ADI` — every contact, standard ADIF 3.1.8, one record a line ended
  `<EOR>`. **Any logging program reads it as it is**, so it doubles as your
  backup: copy it off the card and you have your whole log. ShackBox only
  ever adds lines to it, so a pulled card or a flat battery loses at most the
  one contact being written. Each record carries three extra fields of
  ShackBox's own (`APP_SHACKBOX_ID`, `APP_SHACKBOX_REV`, a time-source letter
  in `APP_SHACKBOX_TSRC`) and a checksum (`APP_SHACKBOX_CK`); other programs
  ignore them. To edit or delete a contact, ShackBox writes the record again
  with a higher revision (a delete is a record marked `APP_SHACKBOX_DEL`), so
  nothing is ever rewritten in place; a "tidy" on the LOG page rewrites the
  file with just the current version of each contact.
- `LOG.STA` — a short line per upload or confirmation, so the log file does
  not grow every time a contact's status to LoTW, QRZ, Club Log, eQSL,
  HamQTH or Wavelog changes.
- `LOG.IDX`, `CALLS.IDX` — caches the radio rebuilds from `LOG.ADI` when they
  are missing or out of date; they let it find a contact, or answer
  "worked this call before?", without reading the whole log. You never need
  to keep or edit them.

The time written with each contact is marked with where it came from: GPS,
network time, the radio's own clock since power-on (held for up to 12 hours
after the last good time), or typed by you. A contact is never refused for
want of a clock, and never saved with a made-up time; a held or typed time
is flagged "check time" and is not uploaded on its own until you confirm it.
(Network time is off until you turn on [SET > Time Set > NTP
Function](#set--time-set) and choose a server there; the radio never asks a
time server you did not choose.)

#### The log entry card

The entry card is one pop-up, the same from everywhere, that saves a
contact to the one logbook with a single touch. It is filled in for you
from the radio: your band, frequency, mode and the exact UTC time with
where it came from (GPS, network, held or typed). You add the other
station's **CALL** and, if you want, their **GRID**, the reports, and (on
**MORE**) their name, state, county, IOTA, SOTA, SIG, park reference and a
comment. The reports start at the usual value for the mode (59 for voice,
599 for CW and data). **SAVE** writes the contact; it never keys or tunes
the radio.

**PATH** records how the contact was carried — **Direct**, **Via
repeater**, **Internet** (a hotspot, reflector, room or Network Terminal)
or **Satellite** (then its name) — and is preset from what the radio is
doing (a repeater offset gives Repeater, Network Terminal gives Internet).
It is saved as the ADIF `PROP_MODE`, so your logging program and the awards
pages know a repeater or internet contact does not count the same as a
direct one.

If the same callsign is already in the log on this band, mode class and UTC
day, the card shows **DUPE** — and still saves it, because it happened. If
the radio has no time yet, the time field asks you to type the UTC time (it
is marked so you can confirm it before it is uploaded). When the radio has
Wi-Fi, you can type into the card's fields from the web keyboard page as
well as on the screen.

On the FT8 page, a callsign you have worked before (on that band and mode)
is drawn dimmed, so you can see at a glance who is new.

**Where the LOG key is.** You reach the card from wherever you make a
contact:

- **The main screen (SSB, AM, FM, CW and the digital voice modes):** press
  **FUNCTION**, then the **LOG** tile. On a digital voice mode the card is
  pre-filled with the last callsign you received.
- **RX HISTORY** (the list of calls you have heard): select a call and press
  **LOG** to log it, with the band and mode it was heard on and, for a
  digital voice call, the mode as the submode.
- **FT8 / FT4:** when a contact finishes (73), the card pops up filled in —
  the call, their grid, both reports and the slot's frequency — ready for
  one touch on SAVE. If you would rather not be asked, turn on
  **SET > Function > "Log FT8 without asking"** (off by default) and finished
  contacts are logged straight away.
- **The CW skimmer** (CWSKIM card app): press **LOG** to log the station
  shown by NEXT as a CW contact.

The card is also reachable from the USB console (`qso offer`) for testing.
Logging never keys or tunes the radio.

**The time a contact is logged** is the time you pressed LOG, not the time
you left the app. A card app (the CW skimmer and the other card modes) has
no clock of its own that the logbook trusts, so it records how long ago each
contact was made and ShackBox stamps it from the radio's own UTC when it
saves. If the radio has no time (no GPS fix and no network time), the
contact is logged without a date and the logbook marks it "check time" for
you to confirm later; it is never given a made-up time.

Importing another log: drop an ADIF file (your own logger's export, or a
LoTW report) in `\SHACKBOX\LOGS\IMPORT` and the LOG page's import reads it
(the LOG page comes in a later release). A contact that matches one already
logged (same call, band, kind of mode, within 30 minutes) only adds its
confirmations; nothing is duplicated. A LoTW confirmation is trusted only
from a real LoTW report (one whose header says it came from LoTW), so a
hand-made file cannot mark a contact confirmed by LoTW.

Exporting for an upload: when the LOG page lands it will write your log out
in the form each service wants, from the one logbook on the card, counting
only the current version of each contact (an edited contact at its latest,
a deleted one not at all):

- a plain ADIF 3.1.8 file by date range, for any logger;
- **for POTA** — one file per park and UTC day, with the station call, the
  call worked, the date and time, band, mode and your park reference; the
  export is refused with a plain message naming the field if a contact is
  missing one it needs, rather than sending a bad file;
- **for WWFF** — a file named `<call>@<reference><yyyymmdd>.adi` (the card's
  short file names cannot hold that, so the radio writes a short name and
  shows you the full name to rename the file to on your computer);
- **for SOTA** — ADIF carrying your summit and the summit worked;
- **for the ARRL's Logbook of the World** (TQSL) — only the contacts and
  fields LoTW accepts: a contact through a repeater, the internet, EchoLink
  or IRLP is left out, a propagation note LoTW does not know is dropped, and
  a satellite contact is kept only with its satellite named.

The logbook writing described above is in this release; the entry card, the
LOG page and the awards and upload tools are not yet, and none of this has
been tried on a radio. The export logic listed just above is built and
tested on a PC (`crates/logbook`, `export`); its on-radio LOG page is not
built.

---

#### AWARDS.TXT

The awards you track, one line per award: a family keyword, then `ON` or
`OFF`, then the variants (`ON` with no variants means the whole family).
`#` and blank lines are comments. Unknown words and damaged lines are
skipped, so a bad file never stops the rest.

```text
# the awards I chase
DXCC ON MIXED CW PHONE DIGITAL
WAS  ON
VUCC ON
FFMA OFF
WAC  ON PHONE CW DIGITAL
POTA ON HUNTER
SOTA ON CHASER
```

Families and their variants: `DXCC` (MIXED, CW, PHONE, DIGITAL, SAT,
CHALLENGE, 5BAND), `WAS` (MIXED, CW, PHONE, DIGITAL, RTTY, SAT, TRIPLEPLAY,
AMERICA250, 5BAND), `VUCC`, `FFMA`, `WAC` (PHONE, CW, DIGITAL, IMAGE, SAT),
`WAZ`, `WPX`, `IOTA`, `USACA`, `POTA` (HUNTER, ACTIVATOR), `SOTA` (CHASER,
ACTIVATOR), `WWFF`.

What ShackBox does with it: as it reads your log it works out, for each award
you turned on, which states, entities, zones, grids, parks and so on you have
worked and which you have confirmed, and by the published rules for each
award (for example a contact through a repeater, a hotspot or the internet
counts for none of them; digital voice counts as Phone, not Digital; 60 m
counts for no ARRL award; a satellite contact counts only for the Satellite
award). When a station is decoded it can then tell you whether it is one you
still need, and why a contact would or would not count, with the reason in
English or Japanese. WAZ, WPX, IOTA and USA-CA use strict, not-yet-verified
defaults. Receive only: nothing here transmits.

Status: **the rules engine is built and tested on a PC, not yet on a radio**;
the AWARDS app shows it, the LOG app keeps the logbook and LOG SEND signs it for LoTW.

#### Needed flags

Turn **SET > Function > Needed Marks** on and ShackBox puts a letter before
the call of every station in the FT8/FT4 list, the POTA and SOTA spot lists
and the digital voice RX HISTORY: one you still need, one you have worked,
or one that counts for nothing, for the awards you turned on in **SET >
Function > Awards to Flag** (kept in `BOOK\AWARDS.TXT`). The entry card says
it in words when you log a contact. It is **off by default**; while on it
takes about 38 kB of memory (nothing when off). It never transmits.

| Letter | Meaning |
|---|---|
| `E` | a new DXCC entity |
| `Z` | a new zone or continent (WAZ, WAC) |
| `S` | a new US state (WAS) |
| `G` | a new grid (VUCC, FFMA) |
| `I` | a new island (IOTA) |
| `X` | a new prefix (WPX) |
| `P` / `T` | a new park (POTA) or summit (SOTA) |
| `E?` | maybe a new entity or zone (the call does not tell it surely) |
| `Eb` `Em` `Sb` `Sm` | worked already, but new on this **b**and or **m**ode |
| `S?` | maybe a new state (the state is a guess) |
| `?` | worked before, not yet confirmed |
| `-` | counts for nothing here: through a repeater, a hotspot or the internet, or on 60 m |
| (blank) | worked and confirmed, or not known, or the log is not read yet |

**Where the entity comes from:** the call's prefix, by a table in the radio;
your log's contacts without a `DXCC` field are looked up the same way. Where
the prefix does not tell surely you get `E?` or no mark. `KH6`, `KL7`, `KP4`
and the like are also held by people on the US mainland, so they are sure
only with a grid square that lies there (FT8) or signed as `W1ABC/KH6`. A few
stations live elsewhere than their call says (a `W` call kept in Alaska, an
English one in Wales): the radio believes the call. `/MM` and `/AM` have no
entity. The zone is left out where a call area lies in several (all of the
USA, Quebec, China, Asiatic Russia).

**Where the state comes from:** for a POTA spot, the park's own state. For
other stations, your saved online look-up of that call (a station page you
opened with QRZ or HamQTH set up), if it is not signing portable and its grid
is not another one than the record's. The grid alone never gives a state.
Without either there is no `S`. A state that comes a moment after the decode
is marked, but does not sound.

**Confirmed:** `?` goes away when the contact is confirmed by LoTW or eQSL in
`LOG.ADI` (`LOTW_QSL_RCVD`, `EQSL_QSL_RCVD`) or in `BOOK\LOG.STA`, the
radio's own list of uploads and confirmations. A confirmation by QRZ or Club
Log counts for none of these awards. Nothing in the radio fetches
confirmations yet.

The marks come from `BOOK\LOG.ADI`, read by the radio itself. A contact you
log counts at once. After an edit, a deletion or a new confirmation the whole
log is read again once you have logged nothing for 30 seconds. While a log is read for the
first time, or if the card cannot be read, there are no marks (the reason is
in the radio's log; it tries again by itself).

**Needed Sound** (off by default) plays a short *di-dah* on the FT8/FT4 page
for a brand new one and a single *dit* for one new on the band or mode, in
place of the receive audio for that moment. It never sounds while you are
transmitting, never twice for the same call within ten minutes, and never
for a guess.

Status: **tested on a PC and in the simulator, not yet on a radio.**

## 7. Troubleshooting, bug reports and FAQ

### Troubleshooting

| What you see | What to try |
|---|---|
| The radio starts stock, not ShackBox | The card is not in, or `\IC-705\BOOT.BIN` and `APP.BIN` are missing, or POWER was held for 0.5 s (that starts stock on purpose). Check the card on a PC |
| A blank screen, or no start at all | The [cold start](#if-shackbox-will-not-start-the-cold-start) in chapter 3. Then the [diagnostic hook](#the-diagnostic-hook-and-its-led-codes) and its LED codes |
| A frozen screen, a crash, or no start after a hang | [Recovering from a crash or hang](#recovering-from-a-crash-or-hang), below |
| A digital page decodes nothing | Open the squelch (SQL to 0); check the mode (USB for FT8, WSPR, PSK; FM for APRS, POCSAG); for FT8 and WSPR, the radio must have the time ("No UTC time", below) |
| "No receive audio" over the waterfall (CW DECODER, RTTY, PSK, NAVTEX) | No new sound is reaching the page, so the waterfall waits instead of drawing its last row again. The usual reason is the squelch, closed: SQL to 0 (the page's bottom line says so then). If it stays with the squelch open while the speaker plays, tell us what the bottom line says (issue #254). PC-tested, radio check pending |
| "No UTC time" | The GPS has no fix. Go outside, wait a few minutes, or use MENU > MAPS > GPS > COLD. Indoors, give the radio a PC's time over the USB cable: `python3 tools/ic705_update.py --time` ([SET > Time Set](#set--time-set)); it serves for 2 hours. Or turn on NTP Function there, if the radio is on Wi-Fi |
| "PC time too old: send it again" | The time a PC gave is over 2 hours old, and the GPS has none. Run `python3 tools/ic705_update.py --time` again, or let the GPS get a fix |
| Pressing PTT does nothing | Transmit is OFF until you turn it on at SET > Function > Transmit; check also that PTT Lock is OFF and that the status bar does not say TEST FPGA. Held while the radio started, the PTT needs a fresh press. See [Safety first](#2-safety-first) |
| A tap of POWER starts stock, though the card is in | The USB cable was plugged in while the radio was off, or stock ran last with USB or DC in. Switch off, unplug USB and DC, tap POWER. Plug USB in after ShackBox is running ([Known issues](#known-issues)) |
| Transmit refused with TEST FPGA in the status bar | The card's `FPGATEST.BIN` is not this release's. Put the release's file back, or set SET > Function > FPGA to Stock, and restart |
| The USB console's `fpga stock` says "no \"fpga try\" trial to end" | On purpose: switching a running radio's FPGA froze the receiver. Use SET > Function > FPGA, then restart |
| MONITOR not heard | Its place in the MULTI popup must say ON (touch it). It is heard only while transmitting, and with the microphone only in headphones: from the speaker it would howl. FT8 and the other sounds the radio makes itself play in the speaker too. CW has its side tone instead |
| An SWR trip that will not clear | Fix the antenna, let go of PTT, then SET > Function > TX Protection |
| A page's file is not read | 8.3 name, right folder (`\SHACKBOX\CONFIG` for most), plain text. The log (`LOG.TXT`) says which line was skipped and why |
| Settings lost | They are written at switch-off: switch off with POWER, do not pull the battery. SET > SD Card > Save copy keeps a spare |
| Wi-Fi does not join | Check `WIFI.TXT` (SSID and PASSWORD), the radio's distance to the router; `POWER_SAVE=OFF`; SET > WLAN Set > Status |
| `ic705.local` is not found | Use the address from SET > WLAN Set; check `POWER_SAVE=OFF` |
| A key says "not yet" | That feature is not built yet. It is not a fault |

### Known issues

The release notes have the full list.

- **Plug the USB cable in after switching on.** If USB is plugged into a
  radio ShackBox has switched off, the next tap of POWER can start Icom's
  stock firmware. If it does: switch off, unplug USB and DC, and tap
  POWER again.
- **With a cable in, holding POWER does not start Icom's firmware** (our
  bug, #271). Switched off by ShackBox with USB or DC plugged in, the
  radio stays awake to charge, and holding POWER then starts ShackBox
  again. Take the cable out, wait 5 seconds, then hold POWER. The fix
  needs a new hook, so it comes with a later release.
- **Transmit band plans:** a radio gets the US plan only when ShackBox
  knows its destination code (the EU plan: Spain's code). Every
  other export radio, in the US too, gets the **Narrowest** plan: only
  what every plan allows (for example 80 m is 3.500-3.540
  MHz and 2 m is 144-146 MHz). A Japanese radio keeps Japan's plan. Choose
  your country at SET > Function > TX Band Plan, by hand on the radio, with
  Transmit OFF: US, Canada, UK or EU. The USB console does it too
  (`tx region us`, `ca`, `uk`, `eu` or `jp`). The choice is kept for the next start.
  Not yet checked on a radio. Whatever the plan, keep to your own licence
  (see [Band and legal notes](#band-and-legal-notes)).
- **FPGA:** transmit works on the release's own `FPGATEST.BIN` and on Stock.
  On any other `FPGATEST.BIN` (Open705's original leaves a weak copy on the
  other sideband) it is refused until you allow it at SET > Function > TX on
  Test FPGA, at every start.
- **Much of this release was tested on a computer only.** What the card apps
  decode, LOG SEND, call lookup, the hotspot's networks and the online update
  have not been proven on our radio. Keep a card reader at hand.
- **FT8, WSPR, JS8, the satellites and POTA take the time from the GPS, or
  from a PC over the USB cable** ([SET > Time Set](#set--time-set)); the
  online update from the GPS only. Indoors a fix can take minutes. The clock and the log use the
  radio's clock chip until then; a contact logged on it is marked "check
  time".
- **REV:** switch it off before you switch off the radio or open an app.
- **Transmit protections (heat, battery, supply voltage, time-out)** are
  tested on a computer. Keep key-ups short and do not leave the radio
  transmitting unattended.
- **External amplifier:** do not connect one until the TX Delay check in
  this manual is done.
- **Web PTT:** leave it OFF.
- **S-meter in FM on 2 m and 70 cm** can read S9 or more on an empty
  channel. The calculation is corrected; until it is checked on a radio, use
  it to compare, not as a signal level.
- **S-meter in AM:** it read about S9 on an empty channel. It now shows the
  noise as FM's meter does, and a station as before. Tested on the computer;
  not yet checked on a radio.
- **MULTI menu:** a touch turns MONITOR (the transmit monitor, heard only
  while transmitting) and RTTY's TPF (the twin-peak filter) ON or OFF.
- **Start screen:** the main screen can show briefly before and after the
  start picture.
- **Two call fields:** SET > My Station's call (FT8, APRS, KEYER,
  PSKReporter and others) and SET > DV My Station's call are kept apart:
  set both.
- **FreeDV** is its own app, MENU > DV > FREEDV (`APPS\FREEDV.BIN`).
  No signal decoded off the air yet; its transmit is not checked on a radio.

### Recovering from a crash or hang

**What you may see**

- The screen is frozen, and the keys and POWER do nothing.
- ShackBox's boot screen with the reason it stopped. After most crashes
  ShackBox goes back to its boot stage (`BOOT.BIN`) by itself and shows
  why. Take a photo of that screen.
- Icom's own screen appears by itself. A restart of the chip (for
  example the hardware watchdog, which is off unless you turned it on)
  starts Icom's firmware, because the hook starts ShackBox only after a
  switch-on with POWER.
- ShackBox will not start again after a hang: a tap of POWER starts
  Icom's firmware, or nothing.
- With the diagnostic hook installed: an LED code
  ([the codes](#the-diagnostic-hook-and-its-led-codes)).

**What to do**

1. **Remove all power.** Unplug the USB cable and the DC supply, take the
   battery off, and wait about 30 seconds. (Only this clears a part that
   stays powered while the radio is "off".)
2. **Save the evidence before anything else.** Take the card out and copy
   `\IC-705\LOG.TXT` (and `LOG1.TXT` to `LOG3.TXT`, the older ones) to your
   computer. ShackBox writes its log to the card as it runs, and after a
   crash its boot stage saves what was still in memory first, so the log
   keeps what led up to it. A battery pull loses only the last few
   seconds.
3. **Put the card and the battery back, and tap POWER.** ShackBox starts.
4. **If ShackBox still will not start:**
   - Hold POWER for about half a second at switch-on: Icom's firmware
     starts. Check that the radio itself works.
   - Power down fully again, then take the card out and push it back in
     firmly.
   - Check `BOOT.BIN`, `APP.BIN` and `DSPPROG.BIN` in `\IC-705\` against
     the release (`SHA256SUMS.txt`, or run `shackbox-setup` again, which
     re-reads every file), or copy them again from the release.
   - Install the diagnostic hook and read its LED code
     ([the codes](#the-diagnostic-hook-and-its-led-codes)).

**If the settings look reset or wrong**

ShackBox keeps two copies of its settings on the card, `SETTINGS.BIN` and
`SETTINGS.BAK`, written in turn. At start it reads both and uses the
newer good one; if neither is good, it starts with the defaults
(Transmit OFF, Max TX Power 100 %: set it lower before any bench test). It saves a change about 5 s after the last one, and
SET > Function > Transmit at once, so a crash or a battery pull loses only
the last seconds' changes, not the file. **Transmit starts ON only if both
files are there, good, and say ON**; turned OFF, it is written to both. To
restore:

- **SET > SD Card > Load copy**, if you made one with **Save copy**
  (`\IC-705\SETBAK.BIN`). Then switch off and on.
- Or, with the radio off, copy `SETTINGS.BIN` and `SETTINGS.BAK` back to
  `\IC-705\` from your own copy of the card.
  The two from another radio, or an old copy of both, bring their own
  Transmit with them: look at SET > Function > Transmit after the first
  start. (One of the two alone starts OFF; sent with the console's `put`
  instead of a card reader, a file always arrives OFF.)

**Report it**

Use the **Beta bug report** form:
<https://github.com/bwattendorf/ShackBox/issues/new?template=beta-bug.yml>.
Say which version, what you were doing and what you saw, and add the photo.
The easiest file to attach is the one **SET > System Check > Bug report**
writes (`\SHACKBOX\BUGS\BUGRPT.TXT`).
**Read the log before you attach it, and remove anything private:** the
log can hold your Wi-Fi network name and IP addresses, and may hold call
signs, grid squares or places you would rather not publish. Remove serial
numbers too. **Never attach `WIFI.TXT`, the EEPROM files (`EEPR705.BIN`,
`EEPR706.BIN` and their dated copies) or a settings backup.**

**Last resort: back to stock for good**

Under Icom's firmware: MENU > SET > SD Card > Firmware Update, and choose
your own Icom package (`705E140.dat` or `705E141.dat`; `shackbox-setup` put
a copy in `\IC-705\`) or a newer official one. It writes the stock
bootstrap back and the hook is gone. ShackBox never changed your
calibration or Icom's settings. Keep the EEPROM backups made at the first
start (`EEPR705.BIN`, `EEPR706.BIN` and the dated copies) safe and
private: they are your radio's own calibration.

### Reporting a bug

Use the beta bug form on GitHub:
<https://github.com/bwattendorf/ShackBox/issues/new?template=beta-bug.yml>

Include:

- The **version** (as v1.0.0-rc.3) and the lines from **SET > Others** (ShackBox
  build, radio firmware, region).
- Your radio: IC-705 E or J model, and Icom's firmware version.
- The mode, band and frequency.
- The steps to make it happen, what you expected, and what happened.
- If you can: whether stock firmware does the same, a photo of the screen,
  and the lines from `LOG.TXT` around the time (read them first).

**Privacy:** leave out grid squares and positions, Bluetooth addresses,
serial numbers, your Wi-Fi network's name, IP and MAC addresses, and the
EEPROM files. **Never paste `WIFI.TXT` or a password.** Crop screenshots
of SET > WLAN Set, MENU > MAPS > GPS and SET > My Station.

### FAQ

**Will ShackBox change my radio?**
No. It runs from the SD card. Icom's firmware stays in the radio; take the
card out, or hold POWER 0.5 s, and the radio is stock.

**Can I lose my calibration?**
ShackBox only reads the EEPROMs, and keeps a backup on the card the first
time. Copy those files somewhere safe and private.

**Why will it not transmit?**
Transmit is OFF until you turn it on in SET > Function > Transmit, PTT Lock
(OFF at every start) must be OFF, an `FPGATEST.BIN` that is not this
release's refuses transmit (the status bar says TEST FPGA), whatever keys by
itself waits for a touch after each start, the band plan may refuse the frequency, and the power is held to
SET > Function > Max TX Power (100 % on a new install, a value you set
is kept). Transmit features are for
a bench with a dummy load until they are checked.

**Does FT8 transmit?**
Yes, in this release, once Transmit is ON. It has not been checked on the air yet: try it into a dummy load at low power first.

**Can I use WSJT-X or fldigi?**
For receive: USB Audio sends the receive audio to the PC, and CI-V USB lets
the program read and set the frequency and mode. To let the program transmit, see
[PC TX](#pc-tx) for data and [A microphone on the PC](#a-microphone-on-the-pc)
for voice.

**Can I talk through a microphone on my PC?**
Yes: SET > Function > MOD Input at USB ([A microphone on the PC](#a-microphone-on-the-pc)).

**Does it work with CHIRP?**
CHIRP does not support the IC-705, but MEMORY > CHIRP reads and writes
CHIRP's generic CSV file.

**Where do my frequencies come from?**
You write them. ShackBox ships no scanner, repeater or net lists.

**Is FreeDV in it?**
Yes, as its own app: MENU > DV > FREEDV (`APPS\FREEDV.BIN`).
Receive works on a computer but has not decoded a signal off the air yet; transmit is open and not checked on a radio.

**Is there a Japanese screen?**
Yes, as a test: a machine-drafted language pack for the card.

**How do I get updates?**
See [Updating](#updating) in chapter 3: copy the new files to the card, or
send them over USB or Wi-Fi.

**Why does the WEATHER page say the server was "not checked"?**
When the radio fetches weather or other data over Wi-Fi, it uses a secure
(HTTPS) link, but today the Wi-Fi module cannot yet confirm the server's
identity, because it does not hold the public "root certificates" the check
needs. So the WEATHER page keeps the link and labels it "not checked", and
ShackBox never sends anything secret (a Winlink key, a lookup password) over a
link it could not check. SET > WLAN Set > Root certificates can put them in the
module, but the WEATHER page does not use them yet, and says "not checked" with
it ON too. Nothing you do is wrong, and no setting of
yours is the cause.

---

## 8. Glossary

| Term | Meaning |
|---|---|
| ADIF | A log file format (`.ADI`) that logging programs and award sites read |
| AOS, LOS | A satellite pass's start (acquisition of signal) and end (loss of signal) |
| APRS | Automatic Packet Reporting System: position and short messages on 144.390 MHz (in the US) |
| Bench only | A transmit feature that may only be tried into a dummy load until it is checked on a radio |
| Cabrillo | The contest log format contest sponsors ask for |
| CI-V | Icom's control protocol, used by PC programs to read and set the radio |
| Cold start | Every power source off and the battery out for 30 s, so the radio starts from nothing |
| CTCSS | A sub-audible tone that opens a repeater; ShackBox sends it with FUNCTION > TONE |
| DAPNET | The amateur radio paging network |
| Doppler | The shift in a satellite's frequency as it moves toward or away from you |
| DSB, ISB | Double sideband, independent sideband: suppressed-carrier AM kinds |
| DSP, DSPPROG.BIN | The radio's signal processor and ShackBox's program for it |
| Dummy load | A resistor that takes the transmitter's power without radiating it |
| D-STAR, DMR, YSF, P25, NXDN, M17, dPMR | Digital voice modes |
| EEPROM | The radio's memory chips holding its calibration |
| FPGA | The radio's programmable logic chip; "stock" is Icom's design, "Open705" is VA3BPF's open design (`FPGATEST.BIN`), "(test)" when the file is not this release's |
| Grid square | A Maidenhead locator such as FN42: it says where you are |
| Hook | The small file (`705SDB40.dat`) installed through the stock updater that makes the radio start ShackBox from the card |
| Instant replay | Playing back the last seconds heard |
| MMSI | A ship's identity number in AIS |
| NORAD number | A satellite's catalogue number |
| Part 97 | The US amateur radio rules (FCC) |
| PTT | Push to talk: the transmit key |
| RIC | A pager's address in POCSAG |
| SWR | Standing wave ratio: how well the antenna takes the power; high SWR can damage the radio |
| TLE | Two-line element set: a satellite's orbit |
| TOT | Time-out timer: ends a transmission that runs too long |
| Watchdog | A check that stops transmit if the software stops answering, or if nobody has touched the radio for a while on an automatic source |

## 9. Signing your log for the ARRL logbook (works with LoTW)

*LOG SEND is a card app (MENU > TOOLS > LOG SEND). It never transmits. It
is new: it has been tested on a computer with made-up certificates, and no
log has been sent to the ARRL with it yet. Sending is OFF until you turn it
on. Nothing here uses the ARRL's marks; "works with LoTW" is only a
description.*

You already use TQSL on a computer to sign your contacts for the ARRL's
logbook. The radio can sign and send them itself, with no laptop. It never
makes or changes your certificate; you still get that from the ARRL through
TQSL on a computer, once.

**Your key stays on the radio.** The private key is the whole value of your
logbook record: if it is lost, the ARRL can remove every contact signed
with it. So ShackBox keeps it on the SD card **sealed** under a passphrase
you type on the radio, never in the clear, never on the network, and never
in a bug report or a screen picture. If you lose the card, treat the
certificate as lost: write to `LoTW-help@arrl.org` and make a new one in
TQSL.

### Loading your certificate

You need the computer where TQSL holds your certificate, once.

1. **In TQSL** open *Callsign Certificates*, click your call, and choose
   *Save Callsign Certificate to File…*. TQSL asks for a password: type one
   and do not leave it blank. You get a file that ends in `.p12`.
2. **Copy the `.p12` to the SD card's top folder** and put the card back in
   the radio. Then: MENU > TOOLS > LOG SEND, **LOAD NEW**, **ON THE CARD**,
   and touch the file. (**FROM THE WEB PAGE**, sending it over Wi-Fi, is not
   in this version; the key is grey.)
3. **Type the file's password on the radio** (the one from step 1). The keys
   have small letters, capitals (**ABC**), digits and signs (**!#$**). Stars
   are shown; hold **SHOW** to see what you typed. Type it nowhere but in
   TQSL and on the radio.
4. **Is this yours?** The radio shows the call, the entity and the dates.
   Touch YES.
5. **Where are you transmitting from?** Check the grid, the state, the county
   and the zones. They are signed with every contact, as TQSL's station
   location is.
6. **Protect it.** Choose a passphrase, twice: several words are best. The
   radio asks for it each time you sign. A PIN of digits is offered too; it
   is easier to guess if the card is lost. The radio takes a few seconds, and
   starts its Wi-Fi module for a moment if it was off, because it gets good
   random numbers from there.
7. **DONE.** Touch **DELETE** to take the `.p12` off the card. TQSL on your
   computer still has your certificate.

Up to eight certificates fit (a club's, an old call). Touch one for its dates
and for REMOVE. "Damaged" is one whose record on the card can not be read, or
says something else than the certificate itself (its call, its entity or who
issued it): nothing is signed with it. REMOVE it, and load the certificate
again. If you leave in the middle, pull the card, press PTT, or
touch nothing for five minutes, the radio forgets all of it and you start
again.

**A test certificate.** One whose issuer does not name the ARRL is shown as a
TEST certificate. You can try LOG SEND with it: SIGN TO CARD makes a file whose
name begins with X. It is never sent, and its contacts still wait for your
real certificate. The radio looks into each file before it sends it: one that
was signed with a TEST certificate stays on the card, and the page says so.

### Sending your log

1. Touch **SEND** on the certificates' page. The first time it tells you what
   is sent and to whom: the ARRL, and nobody else.
2. Switch **Sending** and **LoTW** ON. Both stay as you set them; a settings
   reset turns them OFF.
3. Touch **SEND** and type the certificate's passphrase. The radio signs what
   is waiting, forgets the key and the passphrase, and only then connects.
   **STOP** ends it at any time.
4. The page says what LoTW answered. "Taken" means that LoTW has the file; it
   checks the contacts later, and your matches are on its web site as always.

**When the radio can not check the server.** The radio sends only to a server
that it could check is LoTW's. Today the Wi-Fi module may not be able to.
Then nothing is sent, and the page names the signed file on the card: it is in
`\SHACKBOX\LOGS\TQ8`, for example `T261226A.TQ8`. Upload that file on the LoTW
web site from a PC (Upload File), then touch **FILES** and **MARK AS SENT**.
Or leave it: **SEND** tries the same file again later, with no passphrase.

The page also says why, with the Wi-Fi module's error number. If the module had
no root certificate to check the server by, and
[Root certificates](#set--wlan-set) is OFF, there is a key **WLAN SET**: it
leaves LOG SEND and opens that page. Switch it ON, then come back and try
again.

**CHECK LINK** tries only this: it connects to `lotw.arrl.org`, checks the
server, closes, and says YES or why not. No log, no certificate and no request
is sent, and no switch has to be ON. Use it before your first SEND.

**SIGN TO CARD** only signs, and needs no Wi-Fi and no switch. Its files wait
in the same place.

**FILES** lists the signed files that wait. **TRY AGAIN** sends the same file.
**MARK AS SENT** asks first; from then on the radio counts those contacts as
sent by you, and does not send or sign them again. **SIGN ANEW** is there when
a file is not on the card any more; use it only if you did not upload it. If
a file on the card is not the one that the radio signed (a worn card, an older
copy), it is not sent, and the page names it: delete it, then **SIGN ANEW**.

**In doubt** means that a file was sent and no answer came. Its contacts are
not signed again; the same file goes once more after an hour, at your next
SEND. LoTW ignores a contact it has already.

**HELD** lists what is not sent, and why: contacts through a repeater, the
internet, EchoLink or IRLP; a time that you typed or that the radio had only
held (confirm it in the LOG app); no certificate for that call and date; no
place known; a mode LoTW does not have. **TRY AGAIN** there puts refused and
doubtful contacts back.

### Sending to QRZ, eQSL, HamQTH and Wavelog

On SEND's page, touch the row **QRZ, eQSL, Club Log, HamQTH, Wavelog**. Each
of the five is OFF until you switch it ON, and each needs your own login
there. **Sending** on the page before must be ON too.

**Not yet tried at a real service.** The pages were tried on a computer only.
The radio sends a login only to a server it could check, so SET > WLAN Set >
**Root certificates** must be ON, with Wi-Fi joined. This release carries the
certificates for QRZ, eQSL and HamQTH. A Wavelog server is your own: the radio
can check it if its certificate comes from Let's Encrypt, as most do. With
another certificate SEND says that it could not check the server, and nothing
is sent.

1. Touch the service, then **LOGIN**, and type what it asks for:

   | Service | What you type |
   |---|---|
   | QRZ | The API key of your QRZ logbook (its settings on qrz.com). QRZ asks for a paid subscription. |
   | eQSL | Your eQSL user name and password |
   | HamQTH | An API key that you make in your HamQTH account; it begins with `hqk_`. Not your password. |
   | Wavelog | Your server's address (it must have https), an API key with write access, and your station location's number |

2. Touch **SAVE** and choose a passphrase of 12 characters or more, twice. One
   passphrase protects all these logins. It is kept nowhere: if you forget it,
   use **FORGET ALL** and type the logins again.
3. Switch **Send my contacts there** ON. Only contacts from that day on are
   sent. For QRZ, eQSL and Wavelog, **Older contacts too** sends the whole log,
   100 contacts at each SEND.
4. Touch **SEND** and type the passphrase. **STOP** ends it.

**What goes there:** your call, and of each contact the call, date, time, band,
frequency, mode, reports, grids, and the park or summit. Never the name and
never your notes.

**A contact goes to each service once.** If the line breaks before an answer
came, the contact is **in doubt**: it may be there. The radio does not send it
again by itself. Look at the service's web site, and touch **TRY AGAIN** if it
is not there. A contact that you edit after the service took it is not sent
again either; change it on the service's site.

**HELD** lists what is not sent, and why. A contact through a repeater, the
internet, EchoLink or IRLP stays on the radio; for QRZ and Wavelog the switch
**Repeater, internet too** sends those as well. A contact made under another
call than your login's is held.

If a service says no to your login, the radio stops at once and sends nothing
more there until you save the login again or touch **TRY AGAIN**.

**Your logins** are on the SD card, sealed. They are never shown again, never
in the log or a bug report, and never leave the radio over USB or Wi-Fi. A
login belongs to the call that was in SET > My Station when you saved it.

**Club Log** gives each program a key of its own, and ShackBox does not have
one yet. Its page says so, and there is nothing to set.

**The PC helper (available now).** On a computer you can also use the
`shackbox-tq8` tool:

- `shackbox-tq8 inspect yourcall.p12` — shows your call, entity, the dates
  and the serial (it asks the file's passphrase, which is not shown).
- `shackbox-tq8 sign --p12 yourcall.p12 --adif yourlog.adi --out log.tq8` —
  signs every contact and writes the upload file. A contact the service
  would refuse (a bad call, a date outside your certificate's range, a mode
  it does not know) is skipped and listed.
- `shackbox-tq8 unpack log.tq8` and `shackbox-tq8 compare a.tq8 b.tq8` —
  look inside a file, or compare two.

The tool never asks for a password on the command line and never uploads
anything; you upload `log.tq8` yourself.
