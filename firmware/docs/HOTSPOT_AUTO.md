# Automatic RF mode, several networks (SETUP > LINKS)

Built into the hotspot and tested on the PC only; nothing here has run on a
radio.

The built-in hotspot (docs/HOTSPOT.md) talks to a handheld on one simplex
frequency. Until now the operator had to set the radio's digital-voice mode
by hand (D-STAR, DMR, YSF, P25, NXDN or M17) to match the handheld: **FIXED**
mode. **AUTO** mode lets the hotspot find the handheld's mode by itself, the
way an MMDVM hotspot does, so a handheld in any enabled mode is heard without
the operator changing a setting.

## Why it cannot be instant: one receiver

The IC-705 has a single receiver, so the hotspot can listen for only one
digital-voice mode at a time. In AUTO, between calls, it steps that one
receiver through the modes the operator enabled in SETUP > RF, parking in
each for a short window; the radio's own per-mode receiver reports when it
hears a call, and that mode is then held for the whole call and the hang
time. This is the same idea as the SCANNER page's AUTO channel
(`app/scanner.c scanner_detect`), not a second detector.

## How much of a call's start is lost

Because the receiver is parked in one mode when a handheld keys up, part of
the call's start can be missed while the finder lands back on the right
mode. The finder's timing (`app/hs_auto.c`, `HS_AUTO_DWELL_MS` 400 ms per
mode, `HS_AUTO_SETTLE_MS` 80 ms retune settle) gives, for the set of modes
the operator enabled (checked in `tests/test_hs_auto.c`,
`hs_auto_worst_lost_ms` / `hs_auto_typical_lost_ms`):

| Enabled modes | Worst-case start lost | Typical start lost |
| --- | --- | --- |
| 1 | 0 | 0 |
| 2 | 480 ms | 0 |
| 3 | 960 ms | 0 |
| 6 (all) | 2400 ms | 0 |

- **Worst case** is a call that begins the instant the finder leaves its
  mode: it waits a full cycle of the other modes (each `DWELL + SETTLE`)
  before it is parked in the right one again.
- **Typical** is 0 extra: the finder tries the **last-heard mode first**, so
  a QSO that stays in one mode (the normal case) is caught at once, and so
  is a reply in the same mode (held through the hang time). The only loss
  then is the receiver's own frame-sync time, which is **not measured here**
  (it needs a real handheld on the bench).

To keep it short, enable only the modes you actually use: two or three modes
lose at most about half a second to a second of the first transmission, and
nothing on a reply.

Re-decoding buffered audio to recover the lost start was considered and is
**not done**: the detector consumes the live 16 kHz feed, and holding raw
discriminator samples across a full mode cycle would cost far more heap than
the hotspot task can lend. If a radio check shows the lost start matters, the
cheaper fix is a shorter dwell, traded against fewer false "nothing heard"
steps; that is a tuning decision for the bench, not new memory.

## What never changes the mode

The finder (`hs_auto_poll`) leaves the mode exactly where it is when the
caller reports it **busy** — a call on either side, the floor's hang time,
the radio transmitting, or the operator working the radio — and when the
hotspot is off or in FIXED mode. When the hotspot is switched off, the task
restores the operator's own frequency and mode (below).

FIXED is the default and the behaviour of every older settings file
(`hsx_rf_auto` byte 614 is `HSX_RF_AUTO` = 0x5A only for AUTO; 0 or anything
else is FIXED), so nothing changes for anyone who does not turn AUTO on.

## How it is wired in

- **SETUP > LINKS** (the third SETUP page: NET, RF, LINKS) has the keys
  **RF MODE** (FIXED / AUTO) and **NETWORKS** (1 / 2 / 3), and below them
  what AUTO is doing and a line for each network.
- `app/hs_tune.c` is AUTO's hand on the receiver, between the finder and
  the radio (`tests/test_hs_tune.c`):
  - With LINK ON it keeps the operator's frequency and mode, goes to
    SETUP's FREQ (none set: it stays on the frequency the radio is on) and
    steps through SETUP > RF's enabled modes.
  - It gives the operator's frequency and mode back when LINK is turned
    off, FIXED is chosen, the radio takes none of the modes, or the radio is
    switched off, restarted or leaves for an app. While AUTO has the radio
    its frequency and modes are never saved as the operator's
    (`hotspot_tuned()` in main.c), so they also come back after a power cut.
  - A mode the radio refuses is left out of the turn.
  - Tune the radio by hand and it is yours at once. AUTO goes on when the
    radio is back on the hotspot's frequency in a digital voice mode and has
    been left alone for 10 s. LINK off while you are elsewhere changes
    nothing. A code plug channel is left alone.
  - Nothing is asked while the radio transmits, is about to, or the PTT is
    held. The check and the request are one step (`tune_ask()`).
- The mode is held through a call either way, the hang time, Network
  Terminal's talk, and while the mode's decoder hears a sync.
- **Network to handheld**: the call goes out in the mode the handheld was
  last heard in, else TX MODE. The receiver is brought to that mode first
  (at most 0.7 s; the first frames wait or are lost), and only then
  `hs_air_begin()` asks as before: same route, same lock, same Transmit ON,
  same tx_guard.

The operator's own PTT while AUTO runs transmits in the mode the finder is
in at that moment: the screen shows it.

## Several networks at once

Network 1 is SETUP's NET, as before. The second and third are lines in
`\SHACKBOX\CONFIG\HOTSPOT.TXT`, used when NETWORKS is 2 or 3:

    NET2=DMR,tgif.example.net,62031,TG=31075,PREFIX=310
    NET3=YSF,ysf.example.net,42000
    NET1=PREFIX=91,DEFAULT
    DMR_PASSWORD@tgif.example.net=yourpassword

`NETn=NETWORK,SERVER[,PORT][,WORD...]`. NETWORK: DMR, YSF, M17, D-STAR
(DEXTRA), P25 or NXDN. SERVER: a host, an address, or a name in REFLECT.CSV
(D-STAR: the reflector, `XRF012`). The words:

| Word | For | What |
| --- | --- | --- |
| `TG=31075` | DMR, NXDN | that network's talk group; `9990P` a private call |
| `PREFIX=310` | DMR | a handheld's talk groups that begin so go to this network |
| `DEFAULT` | any | calls no rule places go here (else network 1) |
| `MOD=C` | M17, D-STAR | the module |
| `SLOT=1` | DMR | the network's slot (else 2) |
| `HOST=` | D-STAR | the reflector's address |
| `OPTIONS=` | DMR | the network's options, to the line's end, so the last word |

`NET1=` takes only PREFIX and DEFAULT. A password is never in a NET line:
use `DMR_PASSWORD@server=`, with the server's name exactly as in SERVER or
the NET line. NET2 and NET3 take only their own such line; without one they
do not log in ("no password for this network").
Files without a NET line work exactly as before. The file is read once, when
DV GW is first opened after a start. A line that does not read is not used;
the page, the log and the console's `hotspot` say why.

### Which server a password goes to

A DMR login sends a salted hash of the password, which its receiver could
try passwords against. So each goes only to its own server, the host and
the port both
(`app/hs_pass.c`, `tests/test_hs_pass.c`):

- `DMR_PASSWORD@server=` is that server's, on any network.
- `DMR_PASSWORD=` without a server, and the PASSWORD typed in SETUP, are
  for network 1, and for one server: the one it was typed for, or (the
  line) the **first DMR server it is sent to**. It is that server's before
  the packet leaves, whether the server then takes it or not: so with a
  wrong SERVER at first, use a `DMR_PASSWORD@server=` line, or type
  PASSWORD, once SERVER is right. The console's log says "login not sent"
  if it could not be kept for one server.
- A password has 4 to 23 characters. A shorter one is not used ("password
  under 4 characters"): the log could not hide it.
- **An old settings file or HOTSPOT.TXT works as it is**: they belong to
  the server that file already has.
- **SERVER changed** (SETUP, LIST or a NET VOICE room): neither goes to the
  new one; it says "no password for this server". Type PASSWORD again for
  it, or give it a `DMR_PASSWORD@server=` line. Go back to the old server
  and the old password is good again.
- An old file that is on a YSF, M17, P25 or NXDN reflector with a DMR
  password typed earlier: that one must be typed again, as nobody knows
  which server it was for.

**Where the handheld's call goes**, among the networks linked:

1. DMR with a talk group: the DMR network whose TG it is, else the one whose
   PREFIX it begins with. A private call: only a network whose TG is that ID.
   A talk group or prefix of a network that is **not linked** goes nowhere:
   the page says "NET2 has this TG, not linked". It is not sent to network 1
   as a talk group there. A private call to an ID that is nobody's TG goes on
   to the next rules.
2. The first network of the handheld's own mode.
3. The DEFAULT network, converted if XCODE is on and the codecs differ.

**One call at a time.** Whoever is first has the channel for the call and
the hang time. Every other call, from the handheld or another network, is
turned away to its end: never kept for later, never begun in its middle.
Nothing goes from one network to another. A network's call has the channel
for 4 minutes at most, with one network too: then it is ended and the rest
of it ignored until it stops, so a stream that never ends shuts nobody out.

**P25 and NXDN reflectors among them.** A P25 reflector's call is a call as
any other, but it is heard, sent on RF or converted only once it has said
that it is **clear**: its algorithm record, one frame in 18 (0.36 s), says
0x80. The service options alone are not enough. From its start nothing is
lost: the frames before are kept and played then. One that has not said it
by its end, or not yet, is only shown, and holds up nobody; so a call under
0.3 s is not heard. One that says it is encrypted is shown so and never
played. One that says so only later stops there: what is still in the
buffers, also on its way to RF, is thrown away. An encrypted DMR call, from
a network or the handheld, is treated the same way (docs/HOTSPOT.md
"Encrypted DMR calls"): shown, never passed on, and a network's never takes
the channel from another call. NXDN's is shown without sound and
holds up nobody. Sending to a P25 reflector is off until it is proven
(docs/HOTSPOT.md), and there is nothing to send to an NXDN one with: until
then a P25 or NXDN handheld's call goes on as if that network were not
there, to the DEFAULT one, converted if XCODE is on. A P25 or NXDN link as
the DEFAULT takes no calls, and the page says why.

**What cannot be together** (refused, with the reason): two D-STAR links
(DExtra answers go to one port), two P25 or two NXDN links (the library has
one session of each), two DEFAULTs, the same TG twice, the same server and
port twice (no port is the network's usual one). Network Terminal talks to network 1 only.

**Sockets.** The Wi-Fi chip has 16 sockets in all (`SL_MAX_SOCKETS`). A
network takes one. The rest can use 18 at the very worst (web server 1 + 8,
network console 2, TCI 2, HOME 1, Winlink 1, Field Day 1, PSK Reporter 1,
and the first network 1), so the worst case was already past 16 before; with
three networks it is 20. In normal use (a browser or two) three networks
fit. When the chip gives none, that network shows "the Wi-Fi chip has no
socket free" and tries again, and the others go on.

Memory: the second and third networks' packet buffers (about 2.6 KB each)
come from the heap when first used; without room the page says so.

## What is shown

- DV GW: "2 of 3 networks linked" and each one's state; the handheld's last
  call as "YSF heard > M17 reflector, converted", or "not sent" with the
  reason; what RF MODE AUTO is doing. With one network the link lines are as
  before.
- The console's `hotspot`: a line for each network (never a password), how
  many calls were turned away, RF MODE and the mode it is in or holds, the
  last RF call's way.

## What was tested, and what was not

On the PC: `test_hs_auto`, `test_hs_tune`, `test_hs_multi`, `test_hs_nets`,
`test_hs_set`, and `test_hs_e2e`, which runs the real task (`app/hotspot.c`)
against `tools/dv_lab.py` over UDP: FIXED with one network, AUTO finding all
six modes (0.5 to 3.1 s after the pretend handheld keyed, all six enabled),
two and three networks, two DMR servers with different passwords, a second
call turned away both ways, YSF to M17 converted, P25 beside DMR and
NXDN (heard, turned away, encrypted and never played or sent on), the Wi-Fi lost and a
server gone in a call, encrypted DMR calls both ways, no socket free, every way off, and network to RF in
the handheld's mode.

**Not tested: anything on a radio.** The receiver, the handheld and the
transmitter are pretended there. How long the real receiver needs to change
mode and to sync, whether 400 ms a mode is enough for each mode, the CPU load
with three networks, and real servers are for the bench.

## On the bench, with one DMR handheld

Receive only first. Set > Function > Transmit stays **OFF** and RF TX
**OFF** until step 8.

1. DV GW > SETUP: NET DMR, your server, password, TG; FREQ your simplex
   frequency. RF page: DMR ON, the other five OFF; RELAY ON; RF TX OFF.
   Handheld: that frequency, simplex, the same colour code, lowest power, a
   few metres away.
2. Note the radio's frequency and mode (say 145.500 FM). LINKS page: RF MODE
   AUTO. LINK ON. The radio goes to FREQ in DMR; DV GW says "RF MODE AUTO:
   listens in DMR".
3. Key the handheld to the network's parrot (docs/DV_LAB.md first, then your
   own network's). DV GW: "DMR heard > DMR network".
4. RF page: YSF ON too. The mode changes about twice a second. Key the
   handheld ten times with pauses: note how often the first words are
   missing. Then with all six ON.
5. LINK OFF: 145.500 FM is back. Again with: LINK OFF while the handheld
   talks; RF MODE FIXED while linked; the radio switched off and on while
   AUTO runs; the dial turned while AUTO runs, then LINK OFF (your new
   frequency stays).
6. LINKS page: NETWORKS 2 with `NET2=` in HOTSPOT.TXT (the PC's dv_lab with
   another port will do). Key TG after TG: each to its network. Start a call
   from one network while the other plays: it must not be heard.
7. XCODE ON, a YSF or M17 network as the only one: the DMR call arrives
   converted.
8. **This keys the radio.** Dummy load on the 705, 1 % power, the handheld on
   its own antenna. Transmit ON, RF TX ON. A parrot call must come back in
   DMR. While it is on the air the mode must not change. Then the same with
   YSF and DMR ON, the handheld heard last in DMR.
9. Transmit OFF, RF TX OFF.
