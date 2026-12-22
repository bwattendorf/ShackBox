# The built-in hotspot (MENU > DV GW)

A simplex digital voice hotspot inside ShackBox, in place of a Raspberry Pi
and an MMDVM board: a handheld (an AnyTone, a GD-77, a Yaesu, an M17 radio)
talks to the IC-705 on one simplex frequency, and the IC-705 talks to the
network over Wi-Fi. It is part of ShackBox, not a separate app.

NOT TRIED ON A RADIO. Everything here is tested on the PC against packets
built from the published documents (docs/PROVENANCE.md) and against
simulated servers; nothing has linked to a real network from ShackBox.

## What was there before (survey, 2026-12-18, branch ram-boot-heap 9e8cee8)

- `app/hotspot.c` (MENU > DV GW, the console's `hotspot`): one task,
  started the first time the page opens, that links to one D-STAR DExtra
  reflector module over Wi-Fi (`app/dextra.c`: link, unlink, keep-alive;
  `wifi/udp_peer.c`: the socket) and plays what the reflector sends
  through the radio's own D-STAR receive path (`app/dvstream.c` puts the
  DSVT frames back in order at 20 ms; `call_rx_frame(2, ...)` to the
  AMBE vocoder; `call_rx_post` for the call display and RX HISTORY).
- Receive only: it never sent a voice header or a voice frame; the
  transmitter was never keyed. No other network, no RF side at all (a
  handheld's call was only heard on the radio's speaker, never passed on).
- `app/hotspot_ui.c`: LINK, the reflector (XRF and three digits), its
  module, an optional host; the call now and the last three.
  `app/hotspot_json.c` and `wifi/hotspot_page.html`: the same on the web
  page `/hotspot` (behind the console password; with no `CONSOLE_PASSWORD`
  the page is closed and `/hotspot.json` is `403`). The CLOCK page's panel
  shows the link and the last call.
- Settings: `hs_ref`, `hs_mod`, `hs_host` (bytes 220..267); the call sign
  is SET > My Station's.
- One receiver: LINK is refused while Scout runs, and Scout does not start
  while LINK is on.

## The general hotspot (this branch)

Three parts:

1. **The RF side**: the radio's own mode receivers and transmitters
   (`src/modes`). Every mode already hands each received voice frame to
   the vocoder (`modes.h dv_voice`) and its call to the call display
   (`drivers/call_rx.h`); the hotspot takes the same frames. The AMBE+2
   modes (DMR, YSF V/D, NXDN) all give their frames in DMR's 72-bit form
   (codec 1), so a frame heard in one is a frame for any other.
2. **The network side**: one protocol at a time (`hs_core.h` HSN_*):
   DMR Homebrew (`app/hbp.c`), YSF reflector (`app/ysfnet.c`), M17
   reflector (`app/m17net.c`), D-STAR DExtra (`app/dextra.c`).
3. **The router** (`app/hs_core.c`, pure, host-tested): where a call goes
   (`hs_route_rf`, `hs_route_net`), who has the one channel
   (`hs_floor`: half duplex, one call at a time, a hang time for the side
   that last spoke), and the calls heard (`hs_heard`).

What is allowed, in order:

| Direction | Needs |
| --- | --- |
| network -> speaker and screen | the hotspot on and linked |
| RF (handheld) -> network | the hotspot on, that RF mode on, RELAY on, the same codec as the network |
| network -> RF (to the handheld) | all of the above, RF TX on, the bench lock open (`GEN_TX_BENCH_HOTSPOT`), and tx_guard at key-up (Transmit ON, power cap, band plan, time-out, SWR trip) |

Sending a handheld's call to the network is not a transmission on the air
(nothing keys), so it is not behind the transmit switch; it needs the
operator to have turned the hotspot and RELAY on.

## Cross-mode

| RF mode | DMR net | YSF net | M17 net | DExtra net |
| --- | --- | --- | --- | --- |
| DMR | same | reframed | no (codec) | no (codec) |
| YSF (V/D) | reframed | same | no | no |
| NXDN | reframed | reframed | no | no |
| D-STAR | no | no | no | same |
| M17 | no | no | same | no |
| P25 | no | no | no | no (no P25 network) |

"Reframed": the AMBE+2 voice frames go across untouched; the framing
around them (DMR bursts with their LC, YSF V/D mode 2 frames with their
FICH and callsigns, NXDN frames with their SACCH) is built new.

"No (codec)": D-STAR's AMBE, M17's Codec 2 and P25's IMBE are other voice
codecs. Crossing to AMBE+2 would need each 20 ms frame decoded to audio
and encoded again on the ARM. Not done: see "Transcoding" below.

## Not done, and why

- P25 and NXDN networks: no published description of the frames inside
  the reflectors' packets was found (Vexillum's references give the link
  packets and say the voice payload is opaque; TIA-102.BAHA, P25's DFSI,
  is not freely published). The GPL sources that define them may not be
  read. NXDN and P25 handhelds still work on the RF side; NXDN reaches DMR
  and YSF networks by reframing.
- D-STAR DPlus (REF) and DCS: no published description found; DExtra
  stays the D-STAR network.
- YSF's FCS rooms: no published description found.
- Transcoding (D-STAR <-> AMBE+2, M17 <-> anything, P25 <-> anything): see
  below.

## Transcoding (not done)

What the ARM has (src/vocoder): an AMBE+2 encoder and decoder, a D-STAR
AMBE decoder (no encoder), an IMBE encoder and decoder, a Codec 2
decoder (no encoder). So, in principle, one way only for some pairs:

| From | To | Possible with what is there | Missing |
| --- | --- | --- | --- |
| D-STAR AMBE | AMBE+2 (DMR, YSF, NXDN) | decode, then encode AMBE+2 | the other way: a D-STAR AMBE encoder |
| M17 Codec 2 | AMBE+2 | decode, then encode AMBE+2 | the other way: a Codec 2 encoder |
| P25 IMBE | AMBE+2 | both ways (IMBE and AMBE+2 each have both) | a P25 network (none published) |

Not built: the CPU and the delay were not measured on the radio (this
work never touches it), and a one-way bridge is a poor hotspot. To
measure: the console's `voc bench` times the AMBE+2 encoder and decoder
per 20 ms frame on the radio; a transcode is about one decode plus one
encode a frame, with 20 ms of delay added at least. The router says why
it refuses such a call: `HSW_CODEC` (hs_core.h).

## Settings (MENU > DV GW > SETUP; settings bytes 464..615, 412..563 on branch hotspot; docs/SETTINGS_MAP.md)

NET (DExtra, DMR, YSF, M17), SERVER, PORT, PASSWORD (stars; never shown,
never logged: log.h's LOG_SECRET_HOTSPOT), OPTIONS (DMR talk groups as
the network takes them, e.g. BrandMeister's `TS2=91;`), SLOT, CC, ESSID,
FREQ (told to the DMR network), MODULE (M17), POSITION (NONE, the
default, or GPS: the radio's GPS position, when it has a fix, in the DMR
login's RPTC at 0.0001 degree; never logged; byte 613, hsx_pos, on only
when exactly 1). My Call and the DMR ID are
SET > My Station's. A settings file from before these bytes loads with
them all 0: NET DExtra (DV GW as it was), RELAY off, RF transmit off.
SETUP's second page (RF, the key left of return) has the RF modes,
RELAY, RF TX, TX MODE, TOT and HANG. RELAY ON sends the calls the radio
hears on FREQ to the network (`app/hs_relay.c`); RF TX ON puts network
calls on the air (`app/hs_air.c`, TXG_SRC_HOTSPOT through tx_guard), but
only with the bench lock open (below; `hotspot unlock` on the USB console
until restart). docs/HOTSPOT_FULL.md has the whole of it and the bench
check still to do.

Byte clash to settle at merge: branch tx-dv uses 412..451, the cloud
settings-voice pass 450..599, settings-digital 600 on.

## Network Terminal (TERM)

MENU > DV GW > TERM: talk to the linked network on the radio's own
microphone, never on the air (stock Icom's D-STAR Terminal Mode, for
DExtra, DMR, YSF and M17): docs/NET_TERMINAL.md. Its talk group is SETUP's
TG (byte 472, hsx_tg); the DMR password can come from the card's
`\SHACKBOX\CONFIG\HOTSPOT.TXT` (`DMR_PASSWORD=`) in place of SETUP's.

## TRANSMIT LOCKED

`src/app/hotspot_tx.h`: `GEN_TX_BENCH_HOTSPOT 0`. A network call is never
put on the air (hs_route_net gives HSW_TX_LOCKED; test_hs_core checks the
constant) unless the USB console's `hotspot unlock` opened it (until
restart, never saved; `hotspot lock` shuts it, and a call on the air
ends). Unlocked, app/hs_air.c asks `radio_tx_ask(s, TXG_SRC_HOTSPOT)`
and tx_guard decides at key-up: automatic, 2 min a call, 10 calls in a
row with nobody heard on RF, 60 an hour (docs/TX_WATCHDOG.md). Bruce
(2026-12-18): after the bench check it may key unattended with those
limits; with the lock open and RF TX on, tx_guard's operator-idle stop
does not hold the hotspot's source (`tx_guard_hotspot_unattended`).

## The map (CLOCK page) and where stations are

Each station the hotspot hears from the DMR, YSF or M17 network is put
on the CLOCK page's map (world_feed.c hs_poll, hs_pos.h), with its talk
group or room and RF or NET (world_st's note), fading with age as every
dot does. Its place, best first: what the station sent (DMR's GPS Info
LC, ETSI TS 102 361-2 7.2.16: decoder built and tested, not yet fed from
the network stream; D-STAR D-PRS as before), then the operator's own
`\SHACKBOX\CONFIG\STATIONS.CSV` (`CALL,GRID` or `CALL,LAT,LON`), then
`LOOKUP.CSV` (the online cache), then the call's prefix (approximate,
drawn so). The CLOCK page's hotspot panel shows who is on now.

Online lookups (hs_lookup.h: QRZ, HamQTH, RadioID.net, aprs.fi): requests
and answers built and tested against canned replies only. Every one
carries a password, session key or API key, so each needs HTTPS, and
this radio has no TLS: all are refused (`HSLG_NO_TLS`) and UNTESTED
against the real services. No credentials setting was added for them
(nothing could use it). Terms noted: aprs.fi (own key, HTTPS, a
User-Agent, on demand only, cache encouraged, credit aprs.fi); HamQTH
(own login, session an hour, HTTPS recommended); QRZ (own login, XML
subscription for lat/lon; its spec page refused automated reading);
RadioID.net (its API page refused automated reading: the request is as
widely used, to check).

## Each network's cross-mode rules (from their published pages, to check)

- BrandMeister: Homebrew and MMDVM connections are for repeaters and
  hotspots with an RF module of their own (its wiki, quoted by search
  results; the wiki itself refuses automated reading). The IC-705 is one.
  Cross-mode traffic must carry a registered DMR ID as its source: the
  hotspot sends the operator's own DMR ID (SET > My Station) for every RF
  call it passes on, whatever mode the handheld used.
- TGIF, FreeDMR: the same Homebrew login; their rules were not read
  (questions for Bruce).
- YSF reflectors and M17 reflectors: no authentication; each reflector's
  owner sets its rules.

## Bench checks Bruce must do (receive first)

Receive only; nothing here keys the radio.

1. Old settings: boot with the card's SETTINGS.BIN from before. MENU >
   DV GW: LINK off; SETUP shows NET DExtra, PASSWORD (none). DExtra
   linking to an XRF reflector works as before.
2. YSF: SETUP NET YSF, SERVER a YSF reflector's host, PORT empty (42000).
   LINK: "linked" within a few seconds; a call on the room plays from the
   speaker; HEARD shows the call and room, NET. (The YSFD layout past
   its tag is our reading: if no voice comes, say so.)
3. M17: NET M17, SERVER an M17 reflector, MODULE its module. LINK; a call
   plays (Codec 2); HEARD shows it.
4. DMR (BrandMeister or another Homebrew master): your DMR ID in SET > My
   Station; NET DMR, SERVER the master, PASSWORD your hotspot password,
   OPTIONS e.g. `TS2=91;` (BrandMeister's static talk group syntax: check
   it live), SLOT 2. LINK: "linked"; a call on the talk group plays; HEARD
   shows the ID's call from IDS.BIN and "TG 91 NET".
5. `log` on the console after a DMR login: the password must not appear
   (stars). `hotspot` shows the link.
6. CLOCK page: the hotspot panel shows who is talking; the station's dot
   appears on the map (approximate, by prefix, unless STATIONS.CSV has
   it). Put a made-up line in STATIONS.CSV for a call you hear and see
   the dot move there after a restart.
7. RF transmit stays off: no key-up at any time.
