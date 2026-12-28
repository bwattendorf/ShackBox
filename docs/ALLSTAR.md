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

## Built on the radio side so far: the pure core (`app/allstar.c`)

`app/allstar.c`/`allstar.h` is the radio side's pure core, with no screen,
radio, socket, clock or card (like `app/net_voice.c`), host-tested in
`tests/test_allstar.c` (103 checks):

- **The config file** `\SHACKBOX\CONFIG\ALLSTAR.TXT` (`sd_paths.h`
  `ALLSTAR_FILE`, `SDF_ALLSTAR`): `key=value` lines `ON`, `NODE`, `SERVER`,
  `PORT`, `PASSWORD`, parsed and written by `as_cfg_parse` / `as_cfg_write`.
  A blank or `#` line is a comment; a line with no `=`, an unknown key, or a
  value that does not fit or parse is skipped and counted, never a crash.
  The password is masked by `as_cfg_write` for the screen and the log, and a
  bug report already drops any `PASSWORD` line (`app/bug_report.c`).
- **The gate** `as_gate` / `as_may_connect`: OFF by default, and while
  `AS_TERMS_OK` is 0 (AllStarLink's answer is not in yet) it returns
  `AS_TERMS` and **never** lets the node connect, whatever the card file
  says. The reasons (`as_block_text`) guide setup: off, no node, no server,
  no password, no Wi-Fi, then the terms block.
- **The node state** `as_node_from` maps `crates/iax2`'s registrant and
  call state codes (`sbx_iax2_reg_state` / `sbx_iax2_call_state`) to one
  word for the page (`as_node_text`): offline, registering, registered,
  connecting, in a call, failed.
- **The media frame** constants: 20 ms of 8 kHz mu-law is 160 bytes
  (`AS_FRAME_BYTES`), what the glue encodes with `sbx_iax2_ulaw_encode` and
  plays with `sbx_iax2_ulaw_decode`.

This core is the settings page's and the task's single source of truth for
whether the node may run and what state to show. The socket, the 20 ms task
and the microphone/speaker path (steps 2, 4, 5, 6, 8 below) are the merge's
remaining firmware work, built on the laptop and the radio; none of it
connects until AllStarLink answers.

## Registration, look-up and link messages (`app/as_link.c`)

Text and bytes only, no socket; `tests/test_as_link.c` (329 checks, with the
address and undefined-behaviour checkers). Nothing calls it yet, and
`AS_TERMS_OK` is still 0.

- **Registration** (`as_reg_build`, `as_reg_read`): AllStarLink's published
  service, `POST https://register.allstarlink.org/v1/register` with JSON
  (`port`, `data.nodes.N` with `node`, `passwd`, `remote`). The answer is
  always HTTP 200: its `data` line for our node says "successfully
  registered", "failed authentication" or "not allowed"; `refresh` (179 s)
  is when to send the next. An unclear answer is tried again after 30 s,
  doubling to 10 minutes; a refused password is not sent again until the
  operator changes something. This replaces IAX2's own registration
  (`crates/iax2/src/reg.rs`), which AllStarLink is retiring.
- **Another node's address** (`as_srv_query`, `as_srv_read`): the DNS SRV
  record `_iax._udp.N.nodes.allstarlink.org`, its port and name, and the
  name's address when it comes along.
- **The call**: login name `radio`, called number the other node, calling
  number our own.
- **Link messages** (`as_text_in`): the greeting answered (`!NEWKEY!`,
  `!NEWKEY1!`, `!IAXKEY!`), `!!DISCONNECT!!`, and L (linked nodes), K
  (keyed), T (telemetry), M (message) told apart. The greeting and the
  disconnect were seen from outside against an unchanged Asterisk; the
  answer to K? is not built.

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
`firmware/src`; step 1's config and gate are built (the pure core above),
the rest is not started.

1. **A settings page, OFF by default.** DONE as a card file and gate
   (`app/allstar.c`, above): node number, the registration server's host,
   the port, the node password (masked, never logged, dropped from a bug
   report) and ON / OFF in `\SHACKBOX\CONFIG\ALLSTAR.TXT`, not a settings
   byte (it is more than four bytes and holds a secret). `as_gate` keeps
   the node off while OFF and never connects while the terms are open. STILL
   TO DO on the radio: a page (NET VOICE's AllStar tile, or SET > Network >
   AllStar) that shows the config (`as_cfg_write` masked), the gate's reason
   (`as_block_text`) and the node state (`as_node_text`), and lets the
   operator edit the file; nothing on it may connect while `AS_TERMS_OK` is
   0.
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
