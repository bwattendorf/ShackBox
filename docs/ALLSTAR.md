# AllStar node: what is built and what the radio side needs

ShackBox has the wire side of an AllStar Link node in `crates/iax2` (MIT,
written from RFC 5456 and the G.711 standard; provenance in
`docs/cloud/allstar-iax2.md`). It turns IAX2 datagrams into fields and
back, runs the call and registration state machines with the MD5
challenge, carries 8 kHz G.711 mu-law audio and buffers incoming media. It
has no socket and no clock: the firmware would own both.

**Nothing connects to AllStarLink.** No ShackBox build talks to an
AllStarLink registration server or a real node. Before one does, Bruce
reads AllStarLink's current terms (`docs/ALLSTAR_TERMS.md`) and decides;
only the operator's own node number and password would ever be used.

## Tested on the PC

All in memory, between two of our own endpoints (`cargo test -p iax2`):

- `tests/call.rs`: NEW / ACCEPT / ANSWER, voice, PING / PONG, LAGRQ /
  LAGRP and HANGUP over a link that drops about 30% of datagrams, with ACK
  and retransmission recovering every drop; the MD5 call authentication
  (right and wrong password); a reject.
- `tests/loopback.rs`: a call set up, then a 1 kHz tone one way and a
  400 Hz tone the other, 20 ms frames, through the whole audio path the
  radio would use (16-bit PCM, mu-law encode, voice frame, datagram, the
  other endpoint, mu-law decode). Every sample arrives, and what is played
  matches what was sent to better than 30 dB (mu-law's own error); silence
  stays near zero and full scale stays full scale. A decoder with its
  complement left out fails it.
- `tests/reg.rs`, `tests/frames.rs`, `tests/g711.rs`, `tests/jitter.rs`,
  `tests/md5.rs`: registration, the frame and IE codecs, mu-law reference
  points, the jitter buffer and MD5 against RFC 1321's vectors.

Not tested: any real Asterisk / app_rpt node or capture (none was
available; those projects' source is GPL and is not read), Wi-Fi, the
radio.

## What the radio side needs

In the order they would be built. Each is firmware work in
`firmware/src`, none of it started.

1. **A settings page, OFF by default.** SET > Network > AllStar: node
   number, the registration server's host, the node password (masked on
   screen, never logged, never in a bug report: `app/bug_report.c` drops
   any line with a password), and ON / OFF. A settings byte from
   `firmware/docs/SETTINGS_MAP.md`; nothing registers while it is OFF.
2. **The UDP socket.** `wifi/udp_peer.c` already gives the hotspot one
   socket to one peer, from the Wi-Fi task. AllStar needs the same with
   two differences: calls come *in* from nodes other than the registration
   server (udp_peer drops datagrams from anyone but its peer), and IAX2
   uses port 4569. A small second socket, or udp_peer taught to accept
   any source for a listening call, then the source checked by the call
   state machine (`Call::recv` matches call numbers already).
   `UDP_PEER_MAX_IN` (200) is enough for a 160-byte voice mini frame plus
   its 4-byte header; a full frame with many IEs can be longer, so it
   would need checking against the longest frame `crates/iax2` builds.
3. **The FFI.** `crates/shackbox-ffi` already carries `iax2_if.rs` and
   `include/shackbox_iax2.h`; the calls the firmware needs (new call,
   recv, drain, send voice, register) must stay integer-only across the C
   ABI (`abi_guard`), and the state lives in a caller-owned struct (no
   heap, as the other crates do).
4. **A clock and a task.** The call and registration machines want a
   millisecond clock and a poll every 20 ms or so (retransmissions, the
   jitter buffer's play-out). The hotspot's poll in the remote task is the
   model; the stack must be measured (`firmware/tools/stack_depth.py`) and the RAM
   gate kept (`RAM_MARGIN`, 32 KiB free below the MMU table).
5. **Audio in: the network to the speaker.** Received mu-law is decoded
   to 8 kHz PCM and played as the hotspot already plays a network's audio
   (the 8 kHz path the DV vocoders feed). The jitter buffer
   (`iax2::jitter`) sits between the socket and the player.
6. **Audio out, the "network node" way first: the radio's microphone to
   the network, nothing on the air.** Network Terminal mode
   (`app/nt.c`, `app/nt_mic.c`, `docs/NET_TERMINAL.md`) already takes the
   microphone down to 8 kHz and routes the PTT to the network and never to
   the transmitter (`radio_net_ptt`, `drivers/ptt_route.h`). An AllStar
   node built that way keys nothing.
7. **Only later, and only after Bruce decides: an RF link node.** Audio
   from the network put on the air through the radio (a simplex node)
   would be a transmit path. It would go through `drivers/tx_guard.c`
   like every other transmit, be bench-locked first, carry the station
   ID, and need its own review (agent effort high, as every transmit
   change). Not designed here.
8. **On-radio wording and help.** Strings in `ui/lang/en.txt` and
   `ja.txt`; the node page says "AllStar" for the network and credits
   nothing it did not use.

## What needs the radio or a network

- Every step above runs only on the radio; none is built.
- Interop with a real AllStar node (codec negotiation, timestamps, the
  registration server's answers) can only be checked on the air of the
  internet, with the operator's own node number, after the terms are read.
