# dv_lab: a private DV test network for the bench

`firmware/tools/dv_lab.py` is a small test network that stands in for the
reflectors and masters the ShackBox hotspot (MENU > DV > DV GW) and Network
Terminal link to. Run it on your own laptop, on the same Wi-Fi as the
radio, and you can watch the whole chain work — link, a call played to the
radio, a call relayed from the radio, cross-mode, Network Terminal — before
you point ShackBox at a real reflector.

It speaks D-STAR DExtra, DMR Homebrew, YSF, M17, P25 and NXDN, built from
the same published descriptions as the firmware (docs/HS_NETWORKS.md,
docs/PROVENANCE.md). **A lab built from the same documents proves the
chain against a correct peer; it does not prove that a real public
reflector accepts ShackBox.** That still needs a bench check on the radio
against a live server.

The lab contacts no other server (it binds 127.0.0.1 by default, or the
address you give), and it never prints a password. Python 3 only, no
packages to install.

## What it does

- **Link**: answers each network's login/poll so the radio shows "linked".
- **Relay**: passes a call between two linked clients, like a reflector.
- **Play**: sends a recorded or made-up call to the radio.
- **Parrot**: records a call the radio sends, then plays it back after it
  ends (talk, release, hear yourself).
- **Record**: writes what the radio sends to a capture file.
- **Impair**: drops, delays, duplicates and reorders the packets it sends,
  so you can see how ShackBox rides out a poor link.

## Safety: what puts RF on the air, and what does not

The lab never transmits RF — it is a network peer on Wi-Fi only. The
**radio** only keys when the hotspot's **RF TX** is on (a network call put
on the air to a handheld, `hs_air.c`), which is OFF until
you turn it on, needs Transmit ON, and goes through tx_guard (Transmit ON, Max TX
Power, SWR trip, the watchdog). Everything else here — linking, hearing a
call the lab plays, Network Terminal (network PTT, never RF), relaying a
handheld's call to the lab — does **not** key the radio.

> The only steps that put RF on the air are the ones that turn hotspot
> **RF TX ON**. Do those only with Bruce at the bench, a dummy load (or the
> 50 dB attenuator) on the antenna socket, and Max TX Power set as the
> bench run calls for. Every other step below is receive/network only.

## Run the lab

On the laptop, from the repository root:

```
python3 -I firmware/tools/dv_lab.py --addr 0.0.0.0
```

`--addr 0.0.0.0` lets the radio reach it over Wi-Fi; leave it off (binds
127.0.0.1) for an all-on-one-PC test. It prints a line per network as it
starts listening. Useful options:

- `--net dmr --net ysf` — run only these networks (default: all six).
- `--log dvlab.log` — also write the readable log to a file.
- `--dmr-pass-file FILE` — the DMR Homebrew password (first line of FILE;
  never printed). Default is a placeholder; set it to whatever you put in
  DV GW SETUP > PASSWORD so the challenge check passes.
- `--room "TEST ROOM"` — the YSF room name the poll answers.
- `--quiet` — no log to the screen.

Find the laptop's Wi-Fi address (e.g. `ip addr` on Linux, `ipconfig` on
Windows); call it `LAPTOP` below.

## The quickest check: hear yourself (no RF)

```
python -I firmware/tools/dv_lab.py --addr 0.0.0.0 --parrot --net dmr --port dmr=42062
```

- `--parrot` plays every call back after it ends; no control channel needed.
- `--port dmr=42062`: Windows keeps ranges of ports to itself, different
  after each start, and DMR's own 62031 is often in one. The lab says so
  when it happens. Type the same number as PORT in DV GW's SETUP.
- Windows asks once whether Python may use the network: allow it for
  **private** networks only, and stop the lab (Ctrl+C) when done.
- On the radio: DV GW > SETUP, NET DMR, SERVER the laptop's address, PORT
  42062, the password, TG 9990; LINK. Then TERM on, Transmit ON, PTT, say a
  few words, let go. The radio is not keyed; your words come back.

## Point the radio at the lab and link (no RF)

On the radio, MENU > DV > DV GW > SETUP. Set SET > My Station (and, for DMR,
your DMR ID) first.

| Network | SETUP | What to see |
| --- | --- | --- |
| D-STAR (DExtra) | NET DExtra, HOST `LAPTOP`, REFL any `XRFnnn`, MODULE `C` | "linked" within a few seconds; the log shows `DEXTRA: link request ... ACK` |
| DMR (Homebrew) | NET DMR, SERVER `LAPTOP`, PASSWORD (same as `--dmr-pass-file`), SLOT 2, a talk group in OPTIONS | "linked"; the log shows `RPTL ... challenge sent`, `auth OK`, `RPTC ... linked` |
| YSF | NET YSF, SERVER `LAPTOP`, PORT empty | "linked"; `YSFP poll ... linked (room ...)` |
| M17 | NET M17, SERVER `LAPTOP`, MODULE its module | "linked"; `CONN ... ACKN` then the reflector's `PING`s |
| P25 | NET P25, SERVER `LAPTOP` | "linked"; `poll ... accept` |
| NXDN | NET NXDN, SERVER `LAPTOP`, a talk group | "linked"; `poll ... tg N: accept` |

If the radio does not link, check the Wi-Fi, the address and port, and
(DMR) that the password matches. `--log` shows exactly what the lab saw.

## Hear a call the lab plays (no RF)

The lab can play a call to the linked radio so you can hear the receive
path. Drive the lab through its control channel (start it with
`--control 0`, which prints `control <port>`, then connect with `nc`/telnet
to that port on the laptop), or use the end-to-end test
(`firmware/tools/test_dv_lab_py.py` and the `test_dv_lab` host test) which
does this for you. A call plays as sound on D-STAR/DMR/YSF/M17 and P25; on
NXDN ShackBox shows who is talking but no sound (no published voice
layout). Nothing keys the radio.

P25: the lab has its own table of the 18 voice records and reads what it is
sent with it; `STAT p25` counts the voice frames, the records that do not
fit (`badrec`) and the gaps. `PLAY <net> <hex;hex;...> [gap_ms]` sends one
packet every `gap_ms` (P25: 20).

NXDN: `test_dv_lab` plays a voice hidden at a **made-up** place and gives
that place to ShackBox (`sbx_nxdn_set_layout`), to prove everything but the
place itself. No real reflector is known to use it.

To hear yourself, turn **PARROT** on for a network (`PARROT dmr on`), then
talk with Network Terminal (MENU > DV > DV GW > TERM, Transmit ON) — the lab records your over and plays it back. Network
Terminal is a network PTT; it does **not** key the radio.

## Test a poor link (no RF)

Tell the lab to drop, delay, duplicate or reorder what it sends:

```
IMPAIR dmr drop=0.2 reorder=0.2 dup=0.1 delay=40
```

Then play or parrot a call and watch ShackBox ride it out — the jitter
buffer fills the gaps, the audio breaks up but the link holds. `CLEARIMPAIR
dmr` turns it off.

## Relay a handheld's call to the network (no RF on the 705)

With a handheld on the hotspot's FREQ and **RELAY ON** (RF TX still OFF),
the radio hears the handheld and passes the call to the lab. The lab's log
shows `call started`, the frames, and `call ended`; `STAT <net>` shows the
frame count and the last source id/call. This does not key the 705 (it is
receiving the handheld).

## Put a network call on the air to a handheld (THIS KEYS THE RADIO)

Only at the bench, dummy load on, Transmit ON, SETUP RF: RF TX ON, TX MODE, TOT. Then a call the lab plays goes
out on the air in the chosen mode; a second radio on FREQ decodes it. Check
each stop: Transmit OFF mid-call, `hotspot lock`, the call's end, a call
longer than the TOT, the handheld keying first. See
firmware/docs/HOTSPOT_FULL.md for the full bench check.

## Cross-mode (transcoding)

With SETUP > RF > XCODE ON, a handheld in one mode reaches a network in
another, and a network call goes out in the mode you set. The 12 codec
pairs are measured for level, spectrum, pitch and delay in the host test
`firmware/src/tests/test_hs_xcode.c` (summarised in
firmware/docs/HOTSPOT.md); the end-to-end relay path is exercised by
`test_dv_lab`. Transcoded calls on the air key the radio: bench only.

## The control channel (for scripts and the tests)

Start the lab with `--control <port>` (0 picks a free one and prints
`control <port>`), then send one command a line to that TCP port on the
laptop. `HELP` lists them: `PLAY`, `PLAYFILE`, `RECORD`, `PARROT`,
`IMPAIR`, `CLEARIMPAIR`, `RELAY`, `STAT`, `LINKED`, `CLIENTS`, `RESET`,
`DMRPASS`, `ROOM`, `WAITLINK`, `QUIT`. This is how the automated tests
drive the lab.

## Checking the lab itself

- `python3 -I firmware/tools/test_dv_lab_py.py` — sends the exact bytes
  each firmware client sends and checks every handshake, the DMR challenge
  (and a wrong password), relay, parrot, play and the impairments.
- The `test_dv_lab` host test (part of `make test`) runs the firmware's own
  link/receive/relay/NET-VOICE code against the lab over a real socket.
- The `test_hs_e2e` host test runs the hotspot's whole task against it: RF
  MODE AUTO, two and three networks at once (two labs, so two DMR servers),
  conversion, a lost link and every way off
  (`firmware/docs/HOTSPOT_AUTO.md`).

Both prove the chain against a correct peer, not that a public reflector
accepts ShackBox.
