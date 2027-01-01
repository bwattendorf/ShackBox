# The hotspot, full function: plan and state (Bruce, 2026-12-21)

The built-in hotspot (MENU > DV > DV GW, docs/HOTSPOT.md) and Network Terminal
(TERM, docs/NET_TERMINAL.md) taken to full function: a handheld talks to
the IC-705 on one simplex frequency, the IC-705 talks to a network over
Wi-Fi, both ways, RF transmit included. This replaces the earlier "the RF
relay stays receive-only" (CLAUDE.md, Ideas list, 2026-12-21 entry).

NOT TRIED ON A RADIO. Everything here is tested on the PC only.

## What existed before this work (survey, branch hotspot-full at hs-base)

| Part | Where | State |
| --- | --- | --- |
| The hotspot task, LINK, the page, `/hotspot` | `app/hotspot.c`, `hotspot_ui.c`, `hotspot_json.c` | built; receive from the network only |
| D-STAR DExtra link and receive | `app/dextra.c`, `dvstream.c` | built, host-tested |
| DMR Homebrew, YSF, M17 links and receive | `app/hbp.c`, `ysfnet.c`, `m17net.c`, `hs_net.c` | built, host-tested |
| Each mode's network framing both ways | `app/hs_frame.c` | built (TX side used only by TERM) |
| Network Terminal (mic -> network, no RF) | `app/nt*.c` | built: DExtra, DMR, YSF, M17; P25/NXDN refused (no published network format) |
| The router: where a call may go, the floor, heard list | `app/hs_core.c` | built and tested; `hs_route_rf` / `hs_route_net` had NO caller |
| Settings bytes 464..615 | `rtos/settings.h`, `app/hs_set.c` | NET page built; six bytes had no key and nothing read them: `hsx_rf_modes` 465, `hsx_relay` 466, `hsx_rf_tx` 467, `hsx_tx_mode` 478, `hsx_tot_min` 479, `hsx_hang_s` 612 |
| The transmit source | `drivers/tx_guard.c` `TXG_SRC_HOTSPOT` | rule there (120 s a call, 10 tries, 60 an hour); nothing asked with it |
| The bench lock | `app/hotspot_tx.h` `GEN_TX_BENCH_HOTSPOT 0` | a constant; at this survey there was no console unlock. Now: `hotspot unlock` on the USB console opens it until the next start (never saved), `hotspot lock` shuts it (app/hotspot.c, app/ui_cmd.c; see "Bench lock" below) |
| The RF side | `modes/*.c` receivers and transmitters | receivers hand frames to the vocoder (`dv_voice`) and the call to `dv_call`; transmitters encode the microphone only |

## What is missing, and the plan (in this order, each step tested)

1. **Settings** (`hs_set.c`, the SETUP panel's second page "RF"): the six
   bytes get keys: one on/off per RF mode (D-STAR, DMR, YSF, P25, NXDN,
   M17: `hsx_rf_modes`), RELAY, RF TX, TX MODE, TOT (1 or 2 min), HANG
   (1..20 s). `hs_set_cfg()` turns the settings into `hs_core`'s
   `struct hs_cfg`; the hotspot task reads it, the hang time into
   `hs_floor`, the TOT into the transmit ask. FREQ (byte 468) is the
   simplex frequency: RF and TX alike (TX = RX; the hotspot is simplex and
   half duplex by Bruce's spec, so no separate TX frequency byte). Colour
   code, DMR ID (SET > My Station), ESSID, talk group, server, port,
   password (stars; `HOTSPOT.TXT` on the card like `WIFI.TXT`), options,
   module and position were already on the NET page.
2. **RF -> network** (`app/hs_relay.c` pure, `app/hs_rf.c` the tap): every
   RF call the radio's own receivers hear (the voc task: `dv_call`'s
   begin, IDs, text, end; `dv_voice`'s frames) is copied by a tap into a
   ring borrowed from the heap while the hotspot runs; the hotspot task
   reads it, asks `hs_route_rf` (hotspot on, that mode on, RELAY on, linked,
   same codec), takes the floor (`hs_floor`, RF side), and sends the call
   with Network Terminal's framer (`nt_tx.c`) with the handheld's IDs:
   - D-STAR -> DExtra: MY1/MY2 the handheld's, RPT1 our call + `B`, RPT2
     the reflector and module, UR CQCQCQ;
   - DMR -> DMR: the handheld's source ID and talk group (a private call:
     its destination ID); a call without IDs gets SET > My Station's DMR ID
     and SETUP's TG;
   - YSF -> YSF: the handheld's source call;
   - M17 -> M17: the handheld's source call, to ALL;
   - NXDN, YSF -> DMR, DMR/NXDN -> YSF (same codec, reframed): our DMR ID
     and SETUP's TG (DMR), our call (YSF), as BrandMeister asks of
     cross-mode traffic (docs/HOTSPOT.md);
   - P25 (IMBE), D-STAR to AMBE+2 nets, M17 to others: refused (`HSW_CODEC`).
   An encrypted DMR call goes to no network (`HSW_PRIV`); its frames do not
   leave the receiver (`modes/dmr.c`; docs/HOTSPOT.md "Encrypted DMR calls").
   An RF call is not a transmission on the air: no tx_guard here.
3. **Network -> RF** (`app/hs_air.c`): a network call put on the air to
   the handheld ONLY by `radio_tx_ask_at(s, TXG_SRC_HOTSPOT, hz, mode)`, so radio.c's
   tx_guard decides at key-up (Transmit ON, Max TX Power cap, band plan and
   the cellular block, region, SWR trip, watchdog, TOT) and every limit of
   the source holds (2 min a call, 60 an hour, 10 calls in a row with no
   RF call heard). Before asking, the hotspot itself refuses when: the
   lock is shut (open at power-on since 2026-12-25; `hotspot lock` on the
   console shuts it until the next start), RF TX off, Transmit OFF, the radio not in the TX MODE
   or not on FREQ, an RF call being received or the RF side's hang time
   (half duplex), Network Terminal talking. While keyed it lets go at the
   network call's end, when a DMR or P25 call turns out to be encrypted, at Transmit OFF (radio.c also cuts at once), at the
   lock shutting, and at its TOT. The voice: the mode's own transmitter
   (`modes/*.c`) takes the network's frames (`modes/dv_feed.h`) in place of
   its encoder's, only while tx_guard says the hotspot keyed; the
   microphone is never sent then. Headers: D-STAR MY the network caller,
   RPT1/RPT2 our call (`B` / `G`), UR CQCQCQ; DMR the network caller's
   source ID and talk group, SETUP's colour code; YSF the caller's call;
   M17 the caller's call to ALL.
   Unattended keying (Bruce, 2026-12-18): with the lock open and RF TX on,
   the hotspot's source is excepted from the operator-idle stop of the
   automatic-transmit watchdog (`tx_guard_hotspot_unattended`); every other
   limit stays.
4. **Cross-mode**: RF->network reframing for the AMBE+2 family comes with
   step 2 (Terminal's framer already reframes). Network->RF cross-mode
   (e.g. a DMR network call on the air in YSF) is the same frames in
   another mode's transmitter: allowed by `hs_route_net` for same-codec
   pairs. Transcoding: not done (docs/HOTSPOT.md says why).

## Per mode at the end of this work

| Mode | RF -> net | Net -> RF | Notes |
| --- | --- | --- | --- |
| D-STAR (DExtra) | built | built | DPlus / DCS: no published format |
| DMR (Homebrew) | built | built | one slot (simplex); no duplex |
| YSF | built | built | FCS: no published format |
| M17 | built | built | |
| NXDN | to DMR / YSF nets (reframed) | in NXDN from DMR / YSF nets | no NXDN network (no published voice payload) |
| P25 | to every net, transcoded (XCODE ON) | from every net, transcoded (XCODE ON, TX MODE P25) | no P25 network (TIA-102.BAHA not freely published); IMBE |

The final state of each row is in "Status" below, kept up to date by
the commits of this branch.

## Status

Built and host-tested on branch hotspot-full (2026-12-21); nothing of it
has been on the radio yet.

- Settings: SETUP's RF page (`hs_set.c`, `hotspot_ui.c`), read by the task
  at each configure (`hs_set_cfg`, the hang time into `hs_floor`, the TOT
  into the ask).
- RF -> network: the tap (`modes/dv_call.h` `dv_call_tap`: the modes'
  begin, IDs, text, end; `voc_cmd.c`'s voice frames; M17's own begin and
  end) into a ring, drained by the hotspot task into `hs_relay_event`
  (`hs_relay.c`) and Terminal's framer. D-STAR, DMR, YSF, M17 and NXDN
  (reframed to DMR / YSF) as in the table; P25 refused (codec). A call heard
  on RF is the hotspot's "reply" (`tx_guard_auto_reply(TXG_SRC_HOTSPOT)`).
- Network -> RF: `hs_air.c` (pure, `tests/test_hs_air.c`), the hooks from
  the DExtra stream and `hs_net.c`'s jitter buffer, `modes/dv_feed.h` read
  by D-STAR, DMR, YSF, NXDN and M17's transmitters
  (`tests/test_dv_feed_air.c`: each mode's air signal decoded by its own
  receiver gives back the network's frames, in order, and the caller's
  IDs; with no feed, the radio's own). While a call is on the air it is not
  played on the speaker as well.
- radio.c refuses `TXG_SRC_HOTSPOT` outside a DV mode (the hotspot never
  sends the microphone); `tx_guard_ask_max` gives it its 120 s (hs_air asks
  at most 115, or the TOT).
- Bench lock: `GEN_TX_BENCH_HOTSPOT 0`; the USB console's `hotspot unlock`
  opens it until restart (never saved), `hotspot lock` shuts it.
  `tools/test_tx_paths.py` and `tests/test_tx_guard.c`
  (`hotspot_unattended`) hold the rules above.
- Memory: the hotspot's RF side and the task's own state (the DExtra
  stream, its status, its packet and datagram buffers, the DMR / YSF / M17
  link state, the jitter buffer, the heard list) are lent from the heap the
  first time MENU > DV > DV GW opens; `hotspot.c`, `hs_net.c`, `dextra.c`,
  `dvstream.c` and `hs_frame.c` are now built -Os (network-paced, 50
  frames a second at most); the pages share one copy of the heard list.

- Transcoding (branch hs-transcode, 2026-12-22; host-tested only):
  SETUP > RF > XCODE (byte 870, ON only as 0x5A, OFF by default) turns the "no (codec)"
  pairs into transcoded calls, all 12 pairs of AMBE+2, D-STAR AMBE, IMBE
  and Codec 2, both directions, P25 included (`app/hs_xcode.c`,
  `tests/test_hs_xcode.c`; docs/HOTSPOT.md "Transcoding"). RF -> net in
  the voc task's tap, net -> RF in `hs_air_take`; P25's transmitter now
  reads `dv_feed`. Memory lent per call, a CPU guard per frame. Not on
  the radio: `voc xbench` (ARM time per pair; a `make XBENCH=1` build) is the first check.

Not done: a P25 network (no published network format); DMR duplex /
two slots; DPlus, DCS, FCS. Before the lock is set to 1: the bench check below.

### What the radio check needs

Receive first: Wi-Fi to Bruce's network, the hotspot linked (DExtra, then
DMR), a handheld on FREQ in the mode: its calls heard on the radio, then
RELAY ON and the calls seen on the network (BrandMeister's last-heard, the
reflector's dashboard). The console's `hotspot` shows "RF -> net" counts.

### Bench check before the first RF transmit (lock still 0, console unlock)

1. Dummy load on the antenna socket (the 50 dB / 50 W attenuator to the
   tinySA), SET > Max TX Power 1 %, Transmit ON.
2. A second radio (the handheld) on FREQ in the mode, decoding.
3. `hotspot unlock` on the USB console, SETUP RF: RF TX ON, TX MODE, TOT 1
   min. A network call: the console's `hotspot` shows "ON THE AIR", the
   handheld shows the caller (D-STAR MY, DMR ID and TG) and plays it.
4. Check each stop: Transmit OFF mid-call (unkeys at once), `hotspot lock`,
   the call's end (unkeys after the frames), a call longer than the TOT,
   the handheld keying first (the network call refused: half duplex).
5. Transmit OFF and `hotspot lock` after; note the results in this file.
   Only then may GEN_TX_BENCH_HOTSPOT be set to 1, by hand.
