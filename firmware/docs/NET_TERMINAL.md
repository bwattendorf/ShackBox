# Network Terminal mode (MENU > DV GW > TERM)

Like stock Icom's D-STAR Terminal Mode, for every DV network ShackBox
can link to: the IC-705 joins a reflector or talk group over its own
Wi-Fi, the operator talks on the radio's own microphone with its PTT and
hears the network on its speaker. **Nothing is transmitted on the air:
the radio is never keyed in Terminal mode.**

NOT TRIED ON A RADIO. Everything here is tested on the PC: the encoders,
the framing and the protocols against fake servers on 127.0.0.1 written
for the tests (src/tests/test_nt_*.c). Nothing has been sent to a real
reflector or network from ShackBox.

## What it builds on (docs/HOTSPOT.md)

- The hotspot task (`app/hotspot.c`) and its networks: DExtra
  (`dextra.c`), DMR Homebrew (`hbp.c`), YSF (`ysfnet.c`), M17
  (`m17net.c`), run through `hs_net.c`. Linking, keep-alives and network
  RECEIVE (network -> jitter buffer -> the voc task's decoders -> the
  speaker, `call_rx_frame`) are already there and unchanged.
- The framing both ways (`hs_frame.c`): DMR bursts with their LC, YSF
  V/D mode 2 frames, M17 stream payloads, D-STAR slow data; and each
  protocol's voice packet builder (`hbp_dmrd`, `ysfn_data`, `m17n_stream`,
  `dsvt_header_packet` / `dsvt_voice_packet`). Built for the hotspot's
  RF->network relay; Terminal mode was their first user, the relay
  (app/hs_relay.c, docs/HOTSPOT_FULL.md) now the second.
- The radio's own voice encoders (`src/vocoder`, `src/modes/c2enc.c`):
  AMBE+2 (DMR, YSF, NXDN), D-STAR's AMBE, IMBE (P25), Codec 2 3200 (M17),
  in the voc task (the one with the VFP), with their state in `dv_area`
  (one mode at a time).
- The DSP's probe (`radio_src_stream`, the 7C word): the microphone at 48
  kHz to the ARM without keying anything, as voice memories record it
  (`app/vmem.c`).

## Frame flow

```
 PTT (mic or BT headset)
   drivers/radio.c tx_poll(): ptt_route() -- Terminal on --> radio_net_ptt (nt.c ptt_edge)
                               (never by_ptt, never want = 1, never tx_guard_may_key)
   app/nt.c (radio task): nt_core decides (switch, Transmit ON, link, IDs)
       press:   radio_src_stream(1)   the probe on: the microphone, 48 kHz
       release, talk time-out, Transmit OFF, link lost: probe off, the end

 microphone 48 kHz --(radio task: nt_mic_sample, FIR, / 6)--> 8 kHz ring (heap)
   --(voc task: nt_voc_run / nt_enc, 160 samples a frame)--> the network's encoder
   --> 9-byte frames (Codec 2: 8) --> frame ring (heap)
   --(hotspot task: nt_net_run / nt_tx framer)--> datagrams --> udp_peer_send

 network --> hs_net / dextra --> jitter buffer --> call_rx_frame --> voc
   decoders --> the DSP's play path --> speaker          (as before; muted
                                                          while we talk)
```

The voc task's DV link (`link_run`) is bypassed while Terminal talks: the
RF mode's demodulator does not run (the probe stops the discriminator
anyway), its encoder area (`dv_area`) is Terminal's, and when the talk
ends the mode's receiver is started again from nothing (`link_mode = 0`),
as after an RF transmission. Nothing in that path calls `tx_start`,
`play_tx_put` or sets `radio_tx_hold`.

## Each protocol: what Terminal sends

All from the same published descriptions the receive side uses
(docs/PROVENANCE.md); no GPL source read.

| Net | Codec | Start | Each 20 ms frame | End |
| --- | --- | --- | --- | --- |
| DExtra (D-STAR) | D-STAR AMBE | DSVT header (56): RPT2 reflector+module, RPT1 our call + `B`, UR `CQCQCQ`, MY our D-STAR call | DSVT voice (27): counter 0..20, AMBE 9, slow data 3 | last voice with 0x40 |
| DMR Homebrew | AMBE+2 | DMRD (55): voice LC header, data sync, type 1 | every 3 frames a voice burst A..F (A voice sync) | partial burst padded; DMRD terminator with LC (type 2) |
| YSF | AMBE+2 | YSFD (155): header frame (HC) | every 5 frames a V/D mode 2 frame | partial frame padded; terminator (TC) with the end bit |
| M17 | Codec 2 3200 | (the LICH in every packet: destination ALL, broadcast; bench check 8) | every 2 frames a 54-byte stream packet | last packet with 0x8000 |
| P25 | IMBE | not built: see below | | |
| NXDN | AMBE+2 | not built: see below | | |

IDs (SET > DV My Station, SET > My Station): DExtra and YSF and M17 the
call sign; DMR the call sign and the DMR ID (source), the talk group
(DV GW SETUP TG; none set: refused, there is no default talk group on a
network); one stream ID per PTT press (DMR, M17, D-STAR). DMR: the
repeater ID is the one the hotspot logs in with (DMR ID and ESSID, as
`hs_net.c`), slot and colour code from DV GW SETUP; one voice LC header
before the first burst (some networks want it repeated: bench check 3).

The page (MENU > DV GW): a TERM key bottom left, TERM ON / TERM OFF; a
status line under the link's (where a talk goes, TALKING m:ss to it,
locked, ready) and the last refusal or end ("time-out", "no link", ...).
On the USB console `netterm [on|off|unlock|lock]` turns it on and shows the
counters (talks, refused, time-outs, frames, packets, lost).

## The switch, the limits

- Terminal TX is behind its OWN switch, `netterm unlock` on the USB
  console (not Wi-Fi, not Bluetooth; `tx_guard_console_ok`), OFF at every
  start and never saved (as `dvtx unlock`, `gen_tx unlock`). With it shut a
  PTT in Terminal mode does nothing but say so: "Terminal TX locked".
- SET > Function > Transmit OFF also stops it: a PTT is refused, and a
  talk in progress ends when Transmit goes OFF. (Terminal never keys, so
  Max TX Power and the band plan have nothing to hold; Transmit OFF is the
  operator's master "nothing goes out" switch, and a network PTT goes out
  on real reflectors.)
- A talk ends after NT_TALK_MAX_MS (3 min), as a radio's time-out timer.
- Refused, with the reason on the page: no link; no call sign; DMR
  without a DMR ID or a talk group; Codec not built for the network.
- The PTT never reaches tx_guard as an RF key-up while Terminal is on
  (`ptt_route`, tests/test_nt_core.c; tools/test_tx_paths.py checks
  radio.c asks it before keying by PTT, and that the Terminal files name no
  transmit entry point).

## Secrets

The DMR network password: `\SHACKBOX\CONFIG\HOTSPOT.TXT`, a line
`DMR_PASSWORD=...`, read once from the card like WIFI.TXT (hs_card.c);
it takes the place of the one typed in DV GW SETUP when present.
`DMR_PASSWORD@host=...` is that server's alone (nt_core.h `nt_pass_for`): its
own line first; the one without a server, and SETUP's, belong to one server
(`app/hs_pass.c`, docs/HOTSPOT_AUTO.md) and go to no other; a line that
cannot be taken means no login there, never another server's password. Masked on
the screen (stars), registered with `log_secret(LOG_SECRET_HOTSPOT)`, never
logged, never on the console or the web page. The Homebrew protocol is UDP
with a SHA-256 challenge answer (the password itself is never sent); none
of these networks offers TLS, so none is used.

## RAM and CPU

- Static RAM: about 110 bytes in nt.c and 80 in hotspot.c. The working
  state (the 8 kHz ring 4 KB, the frame ring, the framers, a packet) is
  taken from the heap the first time TERM is turned on and kept (a
  pointer the other tasks read without a lock is never freed under them):
  about 5 KB, refused with a note without the room (`heap_room`).
- Code: Terminal's own about 7.5 KB, plus the hotspot's transmit framers
  and packet builders (hs_frame.c, hbp.c, ysfnet.c, m17net.c, dextra.c),
  written for the relay but linked only now that something calls them. The
  firmware's RAM margin: 48996 bytes free before Terminal, 36412 with it
  (at least 32768 needed); the drop is nearly all code.
- Stacks (tools/stack_depth.py): the encoders run in the voc task, at
  most 5712 of 32768 bytes (its deepest path is now Terminal's AMBE
  flush); the framing in the hotspot task, at most 2392 of 5120 (the
  framer's buffers are in the heap state, not on the stack).
- CPU: one encoder frame each 20 ms in the voc task, the same work as an
  RF DV transmission without its modulator (`voc bench` times the AMBE+2
  encoder on the radio).

## Not done, and why

- P25 and NXDN networks: the P25Reflector / NXDNReflector link packets
  are described publicly (Vexillum), but the voice payload inside them is
  not (docs/HOTSPOT.md "Not done"); the GPL sources that define it may
  not be read. Until a published description is found, Terminal refuses
  P25 and NXDN ("no published network format").
- DPlus (REF) and DCS reflectors: no published description found.
- The mic level: the probe gives the microphone before MIC GAIN; the
  level into the encoders is fixed (`NT_MIC_GAIN` in nt_mic.h; bench check
  4).
- The probe in a DV mode: voice memories refuse to record in DV modes; it
  is not known on the bench that the DSP's probe gives the microphone while
  the radio is receiving in DV (bench check 2: the counters' "frames" must
  move while talking). FM is the safe mode to be in.
- The probe shared: if a voice memory records while Terminal talks, the
  end of the talk turns the probe off under it.
- The hotspot's RF relay (an RF call sent on to the network,
  app/hs_relay.c) and Terminal share the network: whoever has the floor
  first (hs_floor), the other waits.

## Bench checks for Bruce (receive first; nothing here keys the radio)

Put on the card: `\SHACKBOX\CONFIG\HOTSPOT.TXT` with `DMR_PASSWORD=` your
BrandMeister hotspot password (only for DMR). Set SET > My Station MY CALL
and DMR ID, SET > DV My Station as usual. SET > Function > Transmit ON.

1. Radio in FM on a quiet frequency, squelch closed (the speaker plays the
   network over whatever the receiver gives). MENU > DV GW, link as
   before (docs/HOTSPOT.md checks 2-4): the network plays.
2. TERM on. PTT: "Terminal TX locked". On the USB console `netterm
   unlock`. PTT again: the page shows TX and the time; **the radio must
   not key** (no TX LED, no power out: check on the meter and the HackRF
   sniff, never cabled).
3. Talk 10 s, release. Listen on a second device (a phone app, a
   handheld through another hotspot, or the reflector's dashboard) that
   the call came through with your call / ID and readable audio.
4. Mic level: too quiet or clipped on the far side: say so (the gain into
   the encoder is a constant, NT_MIC_GAIN in nt_mic.h).
5. Hold PTT 3 min: it stops at 3:00 ("time-out").
6. Transmit OFF while talking: the talk stops at once.
7. `log` after a DMR link: no password (stars). `netterm` shows the state.
8. Each of DExtra, DMR, YSF, M17 in turn (M17: the reflector takes a
   stream to ALL; say if it does not).
