# What's new in ShackBox v1.0.0-rc.1 "First Contact" (for the operator)

Plain words for a ham, most useful first. This is the v1.0.0-rc.1 **release
candidate**: a lot is new, but almost none of it has been tried on a radio
yet, so treat it as "try it and tell us", not "it works". Back up first
(see [docs/BACKUP.md](BACKUP.md)); hold POWER at switch-on to go back to
stock.

Full detail: the release notes, [docs/release/v1.0.0-rc.1.md](release/v1.0.0-rc.1.md),
and the manual, [docs/MANUAL.md](MANUAL.md).

## The big change: pages are now "card apps"

Most pages have moved out of the one program and into their own files in
`\IC-705\APPS` on the card. ShackBox starts one at a touch, and EXIT comes
back to where you were. What this means for you:

- **Copy the whole card, not just `APP.BIN`.** The app files must come from
  the same build as `APP.BIN` and `BOOT.BIN`.
- A tile whose app file is missing shows as **"not installed"**, never a
  dead key. Copy that `.BIN` to `\IC-705\APPS` and it comes back.
- Each app has its own icon and sits in the DIGITAL (or DV, or Tools) menu
  section it belongs to, not only on the APPS page.

## New pages and apps since beta.3

Beta.3 already had XARA, HAMCLOCK, FREEDV, JS8, WEFAX, JT9 and the CW
skimmer as card apps. This release adds many more. Receive-only unless noted:

- **Decoders:** NAVTEX, ACARS (airband), AIS (ships), POCSAG (pagers),
  DSC (marine calls), SELCAL (airband), NWR SAME (NOAA Weather Radio
  alerts), ALE (2G ALE), CUBESAT (1200 bps BPSK telemetry), PACKET
  (AX.25 / FX.25 / IL2P monitor), WWV (time code).
- **Field and planning:** SAT (passes, Doppler), FOX (fox-hunt strength
  trail), WEATHER (forecast and alerts over Wi-Fi), MAP (offline street
  map), ROUTE (repeaters along a track), PROP (HF propagation estimate),
  NETS (what's on now and next, a touch tunes), AWARDS (progress from your
  own log), MESSAGES (radiogram and ICS-213 forms), DX CLUSTER (spots over
  Wi-Fi, off by default), BEACONS (NCDXF/IARU schedule).
- **Keyboard and voice modes** that also have a **transmit** side, which is
  **open once Transmit is ON, but not checked on a radio**: RTTY, PSK, OLIVIA, HELL, SSTV,
  WINLINK, ARDOP, XARA, FREEDV. "Built" means the code is there and goes
  through the same transmit guard; it is **not** a claim that it works.
- **P25 TRUNK:** follow a P25 Phase 1 trunked system (receive only; never
  decrypts; cellular bands refused).

## Digital voice networks

The hotspot (MENU 2 > DV GW) links **D-STAR, DMR, YSF and M17** networks
over Wi-Fi. **P25 reflectors have sound too** (new; checked against published examples and on the computer, not yet on a live reflector). You can not talk to a P25 reflector yet. NXDN reflectors still only show who is talking, because no published source says where the voice is in their packets.
DMR is the open digital-voice standard used by MOTOTRBO and other DMR
radios; ShackBox speaks DMR and is not a Motorola product. **Cross-mode** (XCODE) converts the voice, so a DMR handheld can use a D-STAR, YSF or M17 network. **NET VOICE** is one page to pick a network and room. **Network Terminal** lets you talk to a network on the radio's own microphone, never on the air. RF transmit to a handheld is off until you turn it on, and has its own power setting (SETUP > LINKS > TX POWER), 1 % until you change it. **Encrypted DMR calls are blocked** by the hotspot both ways: shown as ENC and never sent on. On the radio's own speaker such a call goes quiet as soon as it is known. A radio whose "basic privacy" does not mark its calls can not be recognised. All of this is tested on a computer only.

**The hotspot's REFL, MOD and HOST keys** now belong to the network you chose:
the YSF, M17, P25 and NXDN lists, the DMR talk group, or the D-STAR reflector.
Before, they always opened the D-STAR editor.

**"NXDN heard" with nobody there** is fixed. On an empty channel the receiver
took noise for an NXDN call about once every 10 seconds; it now asks for more
than one short checksum before it says a call is there.

**Call alert:** when somebody calls your own call sign or ID, the radio tells
you on any page: a note with who, mode and time, a short beep, CALL on the
status bar until you have looked, and a list of who called. D-STAR (UR is your
call), DMR private calls, P25 unit-to-unit, NXDN individual, M17, and YSF when
the caller's radio really sends your call sign. The "Call Alert" button of a
DMR handheld is each maker's own signal and is not shown. SET > Function >
Call Alert: ON, NO BEEP, OFF. It never transmits. Tested on a computer only;
see [docs/CALL_ALERT.md](CALL_ALERT.md).

## Also new

- **Contest and Field Day** page, and an **EMERGENCY** page (forms and your
  position; its keys send nothing in this release).
- **Presets** made and changed on the radio, with the nearest repeaters.
- **Memory channels** keep shift, tone and width; CHIRP import and export.
- **A street map behind the APRS radar:** the view key goes LIST, RADAR, MAP.
- **Weather outside the US** (Open-Meteo), by the hour and the day, and a WX
  key on the FUNC screen. Your position is sent to about 1 km.
- **Microphone equalizer** for digital voice: Flat, Presence, Warm.
- **JS8 inbox and one-hop relay** (USB console only), and font packs.

## Other changes

- Battery time-left estimate on SET > Battery (on battery only).
- The first-run setup wizard now also covers language, the clock and an
  SD-card check. It never turns Transmit on and only narrows the band plan.
- Web microphone: the firmware now accepts audio from the web page's
  microphone, but nothing is put on the air yet.
- Layout and HAMCLOCK fixes from the beta.3 known-issues list.
- **Online update** (SET > Online Update): a new version is on trial for its
  first minute. After three bad starts in a row, the next start puts the old
  version back by itself. Tested on a computer only, so keep a card reader
  at hand; the manual says what to do if the old version does not come back.
- This release is meant to be the first *signed* online update (a maintainer
  step, not something you do).

- **More of the stock radio's transmit protections** (tested on a computer
  only): 5 W at most on the battery, and on USB power; less power when the
  supply sags; minimum power when the final amplifier is hot, and no
  transmit when it is too hot, until it has cooled; and, not one of
  stock's, no transmit from a supply of 15.9 V. SET > Function has a
  second ceiling, Max TX Power (Batt), and MENU > METER shows the final
  amplifier's temperature reading, with marks at the two levels.
  New too: SET > Function > TX Delay, for an external amplifier. Do not
  connect one before the scope check in the manual.
  **You need about 13 V at the DC jack for the full 10 W.** At 12 V the
  radio gives less, as it does with the stock firmware.
- **The time-out timer** no longer starts again when a PTT bounces: let go
  for a second.

## Known limits (please read)

- **Almost nothing here has run on a radio in this build.** The whole app
  platform and every new receive app were checked on a computer only.
  Reports are very welcome.
- **The receive apps have not decoded a real signal yet.**
- **Transmit stays as you left it.** It is OFF until you turn it on once at
  SET > Function > Transmit (also after this update). From then on the radio
  remembers it, ON or OFF. After each power-on, whatever keys by itself or
  from away (beacons, the digipeater, the hotspot, the digital modes, Web
  PTT, PC TX, VOX) waits for a touch on the radio and must be started again
  by hand. A PTT or key held while the radio starts keys nothing.
- **The Transmit setting is on the SD card.** Move the card to another
  IC-705 with ShackBox and Transmit is ON there too, if it was ON here.
  That radio still keys nothing by itself until somebody touches it or uses
  its own PTT or key. Turn Transmit OFF before you lend or swap a card.
- **No "TX on Test FPGA" question for this release's FPGA design.** Only
  the file that comes with the release, known by its SHA-256, is allowed to
  transmit without asking. Any other `FPGATEST.BIN` keeps the "TEST FPGA"
  tag and the question at every start.
- **Web PTT is OFF at every start** until you turn it on at SET > Function >
  Web PTT.
- Every transmit feature — including
  the APRS beacon and digipeater, the keyboard modes and the hotspot — is **open once Transmit is ON, and most have never been measured on a radio**. Try each first with Transmit ON only
  at SET > Function > Transmit, into a dummy load, at low power.
- **Logbook and LoTW are new.** The LOG app keeps one logbook for every
  mode. LOG SEND signs it on the radio with your own LoTW certificate and
  sends it to LoTW over Wi-Fi once you switch sending on, or writes the
  signed file to the card for you to upload from a PC. Tested on a computer
  only; try it first with a few contacts. QRZ, eQSL, Club Log, HamQTH and
  Wavelog can not be sent to in this release.
- **Max TX Power starts at 100 % (about 10 W)** on a new install; set it low
  for any first test. Power is not yet calibrated.
- **Most radios start on the Narrowest transmit band plan.** Widen it from
  the USB console with Transmit OFF (`tx region us`, `uk`, `eu` or `jp`);
  keep to your own licence.
- JS8's word list (`\IC-705\JS8JSC.BIN`) is in the release's zip, not in
  the web installer or the online update. Without the file, JS8 text that
  uses it shows as not readable. Tested on a computer only.

## Credit: JS8 and its word list

JS8's word list comes from **JS8Core**, which states that it is relicensed
under MIT. It is a separate file on the card (`JS8JSC.BIN`), and JS8 still
works without it. JS8Core asks that third-party rights in it be reviewed
before release. We have asked the JS8Call team and will remove it if they
object.

JS8Core: (c) 2025 js8core contributors, (c) 2018 Jordan Sherer, (c) 2026
JS8Call (Official); its NOTICE also names Kelly-Shane Fuller. ShackBox is a
separate project and is not endorsed by any of them.

## Report a bug

The Contact form at <https://shackbox.app/contact/>, or the Beta bug report
form. Never send `WIFI.TXT`, passwords, your grid, serial numbers,
Bluetooth addresses or EEPROM files.

73, Bruce W1BAW
