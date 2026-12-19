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
  page `/hotspot`. The CLOCK page's panel shows the link and the last call.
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

See the report in the branch's last commit and docs/HOTSPOT_BENCH.md once
the firmware glue lands.
