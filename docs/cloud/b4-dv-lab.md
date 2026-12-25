# cloud/b4-dv-lab: prove the hotspot / DV GW chain end to end before a radio

Branch `cloud/b4-dv-lab`, from `cloud/b4-rc-next`. Goal: prove, end to end,
that the hotspot (DV GW), its cross-mode transcoding and Network Terminal
work against a correct peer, over a real socket, before a radio is used.
Each piece already had its own host test; nothing ran the whole chain over
a socket against a separate process.

## What was built

1. **`firmware/tools/dv_lab.py`** — a private test network (Python 3
   standard library only) that answers as the server for each network the
   firmware links: D-STAR DExtra (UDP 30001), DMR Homebrew (62031), YSF
   (42000), M17 (17000), P25 (41000), NXDN (41400). It binds 127.0.0.1
   unless given an address, contacts no other server, and never prints a
   password. It accepts a link, relays a call between linked clients,
   records to a capture, plays a recorded call, parrots a call back after
   it ends, and drops/delays/duplicates/reorders the packets it sends. A
   line-based TCP control channel drives it; it writes a readable log.
   Built from the published formats (docs/HS_NETWORKS.md,
   docs/PROVENANCE.md) and the firmware's own MIT wire code; no GPL
   reflector/gateway source was read.

2. **`firmware/src/tests/test_dv_lab.c`** — a host test that builds the
   firmware's real `hs_net.c`, `dextra.c`, `dvstream.c`, `hs_core.c`,
   `hs_frame.c`, `hs_set.c`, `hbp.c`, `ysfnet.c`, `m17net.c`, `p25net.c`,
   `nxdnnet.c`, `nt_core.c`/`nt_tx.c`/`nt_mic.c`/`nt_enc.c`, `hs_relay.c`
   and `net_voice.c`, and runs them against `dv_lab.py` (a separate
   process) over a **real UDP socket** behind `udp_peer.h`
   (`tests/host/udp_peer_host.c`, POSIX sockets). Only the hardware is
   faked. `tests/host/queue.h` is a host FreeRTOS queue for a task that
   waits on a queue.

3. **`firmware/tools/test_dv_lab_py.py`** — a self-test for the lab: it
   sends the exact bytes each firmware client sends and checks the lab's
   answers, so the lab is proven independently of the firmware.

## What was run, and the results

All on 127.0.0.1; `cargo build --release -p shackbox-ffi` built the host
library first (P25/NXDN link through it).

- **`test_dv_lab_py` — 46 checks, 0 failed.** Every network's handshake
  (incl. the DMR SHA-256 challenge and a MSTNAK on a wrong password), the
  per-network source id, relay between two clients, parrot, play, and the
  four impairments (drop=1.0 → nothing arrives; dup=1.0 → every frame
  twice; reorder=1.0 → order changes; delay=300 ms → ~0.3 s late). The
  password never reached the log.

- **`test_dv_lab` — 78 checks, 0 failed.** For every network: the firmware
  and the lab both report linked; a call the lab plays is decoded
  (DExtra 19, DMR 21, YSF 20, M17 20 frames) or its caller id is shown
  (P25 id 1234568, 24-bit; NXDN id 54920 = the low 16 bits, as NXDN ids
  are 16-bit on the wire); with 20% loss + 20% reorder + 10% dup + 10 ms
  delay the link stays up and frames still decode (19/24/15/16); an RF
  call relayed to the lab (DExtra 12, DMR 6 with last_src 1234567 our DMR
  id per the BrandMeister cross-mode rule, YSF 5, M17 6 frames); unlink
  drops the lab's link; and a NET VOICE saved FAVORITES room routes to the
  right net and host for all six.

- **`test_nt_net` — 737 checks, 0 failed** (after the fix below).
- **`test_task_fp` — 34 checks, 0 failed** (after the fix below).
- **`test_tx_paths` — 66311 checks, 0 failed.**
- **`test_stack_depth` — 151 checks, 0 failed.**
- **`test_hotspot_open` 26/0, `test_hotspot_text` 5/0.**
- **The simulator builds** (`make sim`), with the hotspot.c change.

`make test TESTS="... dv_lab"` runs `test_dv_lab` and the python self-test
through the Makefile the same way; both pass.

## Bugs found and fixed (each with the test that failed first)

1. **`test_nt_net` did not build.** `hs_net.c` calls `p25net_*` /
   `nxdnnet_*` (which call `sbx_p25_*` / `sbx_nxdn_*` in the Rust library),
   but `TEST_SRC_nt_net` did not list `app/p25net.c app/nxdnnet.c` or the
   library, so the link failed with undefined `sbx_p25_*`. Added them and
   `$(SBX_MODES_HOST_LIB)`; `test_nt_net` builds and passes (737/0).

2. **`hotspot_task` reached the hard-float library without an FPU context.**
   Once the P25 and NXDN reflector links were wired into `hs_net.c`, the
   hotspot task calls `sbx_p25_*` / `sbx_nxdn_*` (the library is built
   hard-float) through `configure()` and `rf_side()`, without
   `portTASK_USES_FLOATING_POINT()` — the same class of bug as the Wi-Fi
   task's web-PTT float call, risking FPU-register corruption of other
   tasks. `test_task_fp` reported it. Added
   `portTASK_USES_FLOATING_POINT()` to `hotspot_task`, as every other task
   that calls the library does; `test_task_fp` 34/0, `test_stack_depth`
   151/0. **Needs a radio check** (a task's FP context changed): start-up,
   DV GW link and a P25/NXDN link, and the UI self-test, as usual.

Both were pre-existing on `cloud/b4-rc-next` (they fail there with this
branch's additions stashed); the chain work surfaced them.

Nothing in `tx_guard.*`, `crates/awards` or `crates/dxcluster` was touched.

## What this proves, and what it does not

- It proves ShackBox's link, framing, receive, jitter buffer, relay and NET
  VOICE routing code work against a correct peer built from the same public
  documents, over a real UDP socket, for every network, including under
  packet loss/dup/reorder/delay. A lab built from the same documents proves
  the **chain**, not that a public reflector/master accepts ShackBox.

- Not proven here (needs a radio or a live server):
  - that a real BrandMeister/XLX/YSF/M17/P25/NXDN reflector accepts
    ShackBox's login and relays its audio (a bench check against a live
    server; the P25/NXDN framing follows Vexillum's *simplified* protocol,
    not the mainstream reflector protocol — docs/HS_NETWORKS.md flags this);
  - the `hotspot_task` FP-context fix on the radio (above);
  - RF transmit (net → RF to a handheld): open since the release candidate, OFF until turned on; checked only with Bruce at the bench
    (firmware/docs/HOTSPOT_FULL.md);
  - the cross-mode transcoder's audio quality and ARM CPU time per pair:
    measured on synthetic voice in `tests/test_hs_xcode.c` and listed in
    firmware/docs/HOTSPOT.md, not listened to and not yet run on the ARM
    (`voc xbench`). `test_dv_lab` exercises the same-codec relay to the lab;
    the transcoded path is covered by `test_hs_xcode`.
  - P25/NXDN audio: receive-only (no published voice payload), so only the
    caller id is shown, never decoded.

## How to run it

See docs/DV_LAB.md for the hands-on bench guide (radio + laptop on one
Wi-Fi). For the PC checks:

```
cargo build --release -p shackbox-ffi      # the host library (P25/NXDN)
python3 -I firmware/tools/test_dv_lab_py.py
cd firmware/src && make test TESTS=dv_lab \
    SBX_MODES_HOST_LIB=/path/to/target/release/libshackbox_modes.a
```
