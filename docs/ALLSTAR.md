# AllStar: the radio as a node that calls out

MENU > DIGITAL > NET VOICE > AllStar. The radio is an AllStar node of its
own over Wi-Fi: its microphone and speaker talk to another node or a hub.
**Nothing is transmitted on the air**, and **no port has to be opened on the
router**: the radio only calls out. (Other nodes cannot call it; friends meet
on a hub, or call each other from the side that can.)

**This build does not connect to AllStarLink yet.** `AS_TERMS_OK`
(`app/allstar.h`) is 0 until Bruce's word: the first connection to a real
AllStarLink server is made with Bruce present (`docs/ALLSTAR_TERMS.md`).
AllStarLink answered on 2026-12-27 that software which keeps to their terms
may connect.

AllStarLink and AllStar are trademarks of AllStarLink, Inc. ShackBox is not
affiliated with or endorsed by it.

## For the operator

1. Get a node number and its password at allstarlink.org.
2. NET VOICE > AllStar > SETUP: the number, the password (typed on the radio;
   shown as stars), ON. It is OFF as delivered.
3. CALL A NODE, or touch one called before. END ends it.
4. From the call until END the PTT talks to AllStar and never to the
   transmitter, also if the link breaks in between. Transmit must be ON
   (SET > Function) to talk, as in Network Terminal, which cannot be on at
   the same time.
5. One side talks at a time: while the PTT is pressed nothing is played. A
   talk ends by itself after 3 minutes.

`\SHACKBOX\CONFIG\ALLSTAR.TXT` keeps it: `ON=`, `NODE=`, `SERVER=` (empty:
AllStarLink's), `PORT=` (4569), `PASSWORD=`, and up to 6 lines
`FAV=2000 a name`; a name is given by editing the file. The password is
never logged, never in a bug report, and while its keys are open the web page
and the screen capture give no picture of the screen.

## How it is built

| File | What |
|---|---|
| `crates/iax2` | the wire: IAX2 (RFC 5456), G.711 mu-law, MD5 |
| `app/allstar.c` | ALLSTAR.TXT, the gate (`as_gate`) that keeps it off |
| `app/as_link.c` | the registration's request and answer, the DNS look-up, the link messages |
| `app/as_node.c` | the node: register, look up, call, talk, end; no radio, socket or clock |
| `app/as_run.c` | its task (10 ms), socket (`wifi/udp_peer.h`, the fourth), HTTPS request, microphone and speaker; console `allstar` |
| `app/as_ui.c` | the page |

- **Registration**: `POST https://register.allstarlink.org/v1/register`, over
  a link whose certificate the Wi-Fi module checked, or not at all. Sent
  again every 179 s while linked. No clear answer: again after 30 s, doubling
  to 10 minutes. A refused password is not sent again until it is changed.
- **Another node's address**: the DNS SRV record
  `_iax._udp.N.nodes.allstarlink.org`.
- **The call**: login name `radio`, our number as the caller's; mu-law,
  20 ms frames. The link messages are answered or shown; the answer to K? is
  not built.
- **Heard**: 100 ms are gathered before the speaker starts, for the
  network's unevenness; dropped while the radio transmits.
- **Microphone**: Network Terminal's way (the DSP's 48 kHz probe to 8 kHz).

## Tried against Asterisk

`AS_PEER=ip:port build_me/test/test_as_node` runs the call against a real
Asterisk (2026-12-28, an unchanged one on this PC, an extension that echoes):
linked, 99 voice frames sent and 99 back, ended cleanly. Asterisk's and
app_rpt's source is GPL and was not read.

Tests: `test_as_node` (a far node written from the RFC's frames),
`test_as_run` (the task, the PTT, the sound's order), `test_as_link`,
`test_allstar`, `cargo test -p iax2`; simulator `sim/scripts/allstar.txt`.

**Not tried yet:** on a radio, over real Wi-Fi, against AllStarLink's
servers or app_rpt.

## Not built

- Incoming calls (they would need a port opened).
- An RF link node: the network's audio put on the air would be a transmit
  path, with its own review, lock and station ID. Only if Bruce decides.
- More than one link at a time; DTMF commands to a hub.
