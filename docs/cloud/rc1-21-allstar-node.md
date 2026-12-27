# rc1-21-allstar-node — the AllStar node, the radio's side

Job 21 of `docs/cloud/RC1_JOBS.md`: the radio side of `crates/iax2`
(docs/ALLSTAR.md, docs/ALLSTAR_TERMS.md): a "network node" that would talk
to an AllStar node or hub over Wi-Fi with the radio's own microphone and
speaker, nothing on the air (like Network Terminal). Branch
`cloud/rc1-21-allstar-node` from `cloud/b4-rc-next`.

The hard rule this job sits under: **it never connects.** ShackBox has not
had AllStarLink's written answer about a third-party node registering with
their servers (docs/ALLSTAR_TERMS.md, docs/SERVICES.md row "AllStarLink").
So the piece that matters most here is the gate that keeps the node off and
refuses to connect at all, and that is fully built and host-tested. The
socket, the task and the microphone/speaker path are written up as the
merge's work, not wired, because wiring them would be a path that could
connect, and because the cloud cannot do the ARM build to prove them.

## What is built (host-tested in the cloud)

The radio side's **pure core**, `firmware/src/app/allstar.c` /
`allstar.h` — no screen, radio, socket, clock or card, like
`app/net_voice.c`:

- **Config file `\SHACKBOX\CONFIG\ALLSTAR.TXT`** (not a settings byte: it
  holds the node number, server, port and password — more than the four
  `pad_jNN` bytes, and a secret). `sd_paths.h` `ALLSTAR_FILE`,
  `SDF_ALLSTAR` (new in `\SHACKBOX\CONFIG`, not moved). `key=value` lines
  `ON`, `NODE`, `SERVER`, `PORT`, `PASSWORD`, parsed by `as_cfg_parse` and
  written by `as_cfg_write`. A blank or `#` line is a comment; a line with
  no `=`, an unknown key, or a value that does not fit or parse is skipped
  and counted in `c->bad`, never a crash. `as_cfg_write(..., mask_pw=1)`
  shows the password as stars for the screen and the log; `app/bug_report.c`
  already drops any `PASSWORD` line.
- **The gate** `as_gate` / `as_may_connect` / `as_block_text`: OFF by
  default (`ON=0`), and while the build flag `AS_TERMS_OK` is 0 it returns
  `AS_TERMS` and `as_may_connect` is **always 0**, whatever the card file
  says. The reasons guide setup, then reveal the terms block: off → no node
  → no server → no password → no Wi-Fi → terms.
- **The node state** `as_node_from(reg_state, call_state)` maps
  `crates/iax2`'s registrant and call state codes
  (`sbx_iax2_reg_state` / `sbx_iax2_call_state`) to one word for a page
  (`as_node_text`): offline, registering, registered, connecting, in a
  call, failed. A live call wins over the registration; a hung-up call
  falls back.
- **The media frame** constants: 20 ms of 8 kHz G.711 mu-law is 160 bytes
  (`AS_FRAME_BYTES`), what the glue would encode with
  `sbx_iax2_ulaw_encode` and play with `sbx_iax2_ulaw_decode`.

Nothing in `allstar.c` keys the radio, asks `tx_guard`, opens a socket or
reads the card. `drivers/tx_guard.*`, `drivers/radio.c` and the locks are
untouched; `tools/test_tx_paths.py`'s meaning is unchanged.

## Test results (counts)

- **`tests/test_allstar.c`: 103 checks, 0 failed** (built and run with the
  host gcc as `src/Makefile`'s `test` target does: config good / bad /
  trimmed / over-long / null; write round-trip and masking; every gate
  reason; the terms block even when all is set; the state mapping; the
  frame size). It fails before the change — the module and its symbols do
  not exist, so the test does not compile without `app/allstar.c`.
  Added to `TESTS`; `TEST_SRC_allstar := app/allstar.c`.
- **`tools/test_sd_paths.py`: 255 checks, 0 failed** after adding
  `ALLSTAR.TXT` / `SDF_ALLSTAR` (no source outside the path layer spells
  the name; it is valid 8.3).
- **`tools/test_manual_render.py`: 10 tests, OK** after re-rendering
  `build/site/manual/index.html` for the new MANUAL paragraph.
- **The wire side, for reference, unchanged by this branch —
  `cargo test -p iax2`: all pass, 0 failed** (tests/call 4, frames 11,
  g711 5, jitter 6, loopback 3, md5 5, reg 3, plus the crate's unit tests).

## What is NOT done (the merge's firmware work, laptop + radio)

None of this is wired, and the cloud cannot ARM-build it. The order and the
building blocks are in docs/ALLSTAR.md "What the radio side needs":

1. **The page** (step 1's remainder): the NET VOICE AllStar tile, or
   `SET > Network > AllStar`, showing `as_cfg_write(..., mask_pw=1)`, the
   gate's `as_block_text` and `as_node_text`, and letting the operator edit
   the file (`cfg_file.c`, `SDF_ALLSTAR`). Nothing on it may connect while
   `AS_TERMS_OK` is 0.
2. **The UDP socket** on port 4569 (step 2). `wifi/udp_peer.c` is close but
   drops datagrams from anyone but its one peer, and `UDP_PEER_MAX_IN` is
   200; an AllStar full frame with many IEs can be longer, so either a
   small listening socket that accepts any source (the call state machine
   already matches call numbers) or `udp_peer` taught to, with the size
   raised to `iax2::MAX_DATAGRAM`'s worst case.
3. **The FFI link** (step 3): `shackbox_iax2.h` is in
   `crates/shackbox-ffi/include` but is **not** synced into
   `firmware/src/include` and `sbx_iax2_*` is not yet linked into APP.BIN.
   The merge syncs the header and links the symbols (integer-only ABI,
   `abi_guard`). `allstar.c` deliberately does not depend on the FFI (it
   mirrors the state codes as `AS_ST_*`, like `net_voice.c`), so the gate
   builds on ARM today with no new include path.
4. **A 20 ms task + clock** (step 4): poll `sbx_iax2_reg_*` and
   `sbx_iax2_*` like the hotspot's poll in the remote task; measure the
   stack (`tools/stack_depth.py`) and keep `RAM_MARGIN`.
5. **Audio in / out** (steps 5, 6): the jitter buffer (`iax2::jitter`, not
   yet in the FFI — expose it or buffer on the C side) → speaker; the
   microphone through `nt_mic.c` → `sbx_iax2_ulaw_encode` →
   `sbx_iax2_send_voice`. Routed like Network Terminal
   (`drivers/ptt_route.h`, `radio_net_ptt`): **never** keys.

Also not built, by design: the RF link node and cross-mode (docs/ALLSTAR.md
step 7) — a transmit path, a separate safety review, Bruce's call.

## What must be seen on the radio

Only once AllStarLink's answer is recorded and `AS_TERMS_OK` is turned to 1
(by a human, in the same change that updates docs/SERVICES.md), with the
operator's **own** node number and portal password:

- The node registers with the operator's own server (REGREQ/REGAUTH/REGACK,
  the MD5 challenge), the page shows "registered", and a refresh keeps it.
- Audio both ways on a real call: the speaker plays the hub, the microphone
  reaches it, and the radio **never keys** (watch the TX LED / `tx_guard`).
- The password never appears on screen, in the log or in a bug report.
- Interop (codec, timestamps, the server's answers) can only be judged on
  the real internet.

## What the merge needs

- Rebase onto `cloud/b4-rc-next`; `app/allstar.c` is in `APP_SRC`, so the
  ARM build must compile it (it is plain C over `lib.h` only).
- Build the page, socket, task and audio above; keep the gate
  (`as_may_connect`) as the single check before anything connects.
- Leave `AS_TERMS_OK` at 0 until AllStarLink answers; flip it only with the
  services record updated.
- Run the full host tests and the screen self-test on the laptop; the radio
  steps above with Bruce.

## Provenance

`crates/iax2` and this core are written from RFC 5456, ITU-T G.711 and
AllStarLink's public documentation only (docs/cloud/allstar-iax2.md,
docs/PROVENANCE.md). Asterisk, `app_rpt`, `chan_iax2`, `libiax` and the ASL
software are GPL and were not read. No real node number, call sign or
password is in the code, the tests or the docs (the tests use made-up
`.test` hosts and small node numbers).
