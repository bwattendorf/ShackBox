# cloud/b4-mmdvm-modem: the 705 as a Pi hotspot modem

Branch `cloud/b4-mmdvm-modem`, from `cloud/b4-rc-next` (2026-12-25). Goal:
the radio, on its USB cable, acting as the **modem** of a Raspberry Pi
hotspot host (Pi-Star, WPSD). A no-radio cloud session: PC-testable library
and tooling only, nothing keyed, no firmware transmit code touched.

## STEP 1 — research outcome (the gate for STEP 2)

**A usable description exists, for part of the protocol.** Full detail and
every source with its licence is in
[docs/MMDVM_MODEM_RESEARCH.md](../MMDVM_MODEM_RESEARCH.md). In short:

- **The MMDVM Specification (20150922)** — a published specification
  document (no author or licence notice stated in it) — covers the 0xE0
  framing and the frames for Get Version, Get Status, Set Config, Set Mode,
  ACK, NAK, **D-STAR, DMR and System Fusion (YSF)**, plus calibration. This
  is a usable description of the framing, version, status, configuration,
  mode and voice frames, so STEP 2 proceeded, scoped to it.
- It does **not** cover **P25, NXDN, M17**, nor the modern protocol
  revisions (long frames over 255 bytes, newer opcodes) the current hosts
  use. Those live only in GPL source (MMDVM, MMDVMHost, MMDVM_HS, Pi-Star,
  WPSD and forks), which was **not** read.
- **pyMMDVM** has no licence → not usable; not read. **dmrgo** is MIT → a
  permissive option noted for later, but not read (the spec covered the
  scope).

## What is built

| Piece | Path | What it does |
|---|---|---|
| Library crate | `crates/mmdvmmodem` | `no_std`, `forbid(unsafe_code)`, allocation-free. A streaming `Framer` (resyncs on garbage, reassembles split frames, bounded buffers, no panics); typed `HostCmd` (host→modem) and `ModemMsg` (modem→host) with parse/encode; a `Modem` receive-first state machine. |
| Modem-side test tool | `tools/mmdvm-modem-sim` | A `std` binary that is the modem on stdin/stdout, built on the crate. Never in the firmware. |
| Pi-host stand-in | `firmware/tools/mmdvm_pi_stub.py` | The host half of the link in our own Python, from the same spec. |
| Whole-chain host test | `firmware/tools/test_mmdvm_modem.py` | Drives the sim with the stand-in: handshake, receive path, transmit lock, garbage, split frame, cable pulled. Wired into `firmware/src/Makefile`'s `test` target. |
| Crate tests | `crates/mmdvmmodem/tests/modem.rs` | Framing, round-trips, and the state machine. |
| Fuzz test | `crates/fuzzkit/tests/mmdvm.rs` | Random bytes into the framer and both parsers, driving the modem; asserts no panic and that transmit never leaks past the disabled enable. |
| Provenance | `docs/PROVENANCE.md` | Rows for the crate, tool, stand-in and the published-spec source. |

### Receive first

The headline is receive: calls the radio hears go to the host. The crate's
`Modem::rx_dstar_header`/`rx_dstar_data`/`rx_dstar_lost`/`rx_dstar_eot`,
`rx_dmr`/`rx_dmr_lost`, `rx_ysf`/`rx_ysf_lost` turn a decoded frame from the
radio's own receivers into the message to push over USB, gated by the mode
being enabled. The chain test injects pretend-received frames and reads them
back out through the sim. **D-STAR, DMR (simplex), YSF only**, as far as the
specification covers; P25/NXDN/M17 are not built (no usable non-GPL
description).

### Transmit stays locked and goes through the existing guard

The crate never keys. A host transmit frame becomes only a `TxEvent` that
*classifies* the intent (start / frame / stop / calibrate). On top of that:

- the `Modem` has its own enable, **off at construction** (a fresh start),
  set only by `set_tx_enabled(true)`; while off, every keying frame returns
  `TxEvent::Refused` and the modem never reports transmitting;
- a quiet watchdog (`Modem::tick`) drops out of transmit if the host stops
  talking, so a stalled USB link cannot leave the radio keyed (the firmware
  also has its own `tx_guard` time limit, which is the real ceiling).

`tx_guard.*` and its limits were **not** changed. **No firmware transmit
hook was added.** When this is wired on a radio it needs a new guard source,
`TXG_SRC_MMDVM`, which is **described below, not added** (as the task asks).

## What was run, exact results

All on the PC in this session (Rust 1.97.0):

```
cargo test -p mmdvmmodem                 → 21 passed; 0 failed
cargo test -p fuzzkit --release --test mmdvm
                                          → 1 passed (300,000 cases, no panic)
cargo clippy -p mmdvmmodem -p mmdvm-modem-sim -p fuzzkit --all-targets -- -D warnings
                                          → clean (no warnings)
cargo fmt -p mmdvmmodem -p mmdvm-modem-sim -p fuzzkit --check
                                          → clean
python3 firmware/tools/test_mmdvm_modem.py (from repo root and from firmware/src)
                                          → test_mmdvm_modem: 28 checks, 0 failed
python3 firmware/tools/test_tx_paths.py   → test_tx_paths: 66311 checks, 0 failed
```

The chain test's 28 checks cover: the version/status/config/mode handshake;
received DMR/YSF/D-STAR frames forwarded with their bytes preserved; a
received frame in a disabled mode **not** forwarded; a transmit start
refused while the enable is off (and status still not transmitting), then
accepted once enabled, then ended by EOT; a transmit frame in a disabled
mode NAKed Wrong Mode; garbage resync; a frame split one byte at a time; and
the modem exiting cleanly when the cable is pulled mid-frame.

## What is NOT proven

- **Interoperation with a real Pi-Star / WPSD host is not proven.** The
  library matches the **2015** specification; current hosts use a later
  protocol (long frames, P25/NXDN/M17, newer opcodes) defined only in GPL
  source. The chain test is self-consistent (our modem against our host
  stand-in), not validated against a real host.
- **P25, NXDN, M17 are not built** — no usable non-GPL description.
- **Nothing ran on a radio or in the firmware SDL simulator.** No firmware C
  was changed, so neither the ARM build nor the SDL sim is affected by this
  branch; neither was built here.
- The DV GW SETUP row and its English/Japanese strings are **described
  below, not wired** (see rationale).

## Firmware integration (described, not wired)

Wiring the firmware page, the FFI and a transmit path means C code in
`firmware/src` that can only be verified by the ARM/SDL build and, for
transmit, a bench session — neither available to a no-radio cloud session.
Pushing unverified firmware (and above all any new keying path) would be
worse than describing it, so the firmware side is left for a radio-capable
session with Bruce. What it needs:

1. **FFI.** A `crates/shackbox-ffi/src/mmdvm_if.rs` exposing the crate to C
   (`sbx_mmdvm_*`): make a modem, feed USB bytes (`push_byte`/`feed`), read
   back frames to send, push decoded receive frames, and tick the watchdog.
   No float by value (the `abi_guard` rule). The per-app FFI crate is then
   generated by `firmware/tools/app_libs.py` as for the other modes.
2. **Receive routing.** In the hotspot/DV path, when the radio's D-STAR /
   DMR / YSF receivers hand up a decoded frame, call the matching `rx_*`,
   and write the resulting frame to the USB serial the host reads.
3. **The DV GW SETUP row.** A new row, receive-only to start:
   "MMDVM modem: OFF/ON". ON routes received frames to the host over USB;
   it does **not** enable transmit. A missing/again-OFF state shows the row,
   never a dead key. EXIT returns to the section it was opened from.
   English/Japanese strings, ready to paste (keys parallel in
   `ui/lang/en.txt` and `ui/lang/ja.txt`, matching `test_lang.py`):

   | Key | English (`en.txt`) | Japanese (`ja.txt`) |
   |---|---|---|
   | `STR_MMDVM_MODEM` | `MMDVM modem` | `MMDVMモデム` |
   | `STR_MMDVM_MODEM_ON` | `MMDVM modem: ON (receive to USB host)` | `MMDVMモデム: ON（受信をUSBホストへ）` |
   | `STR_MMDVM_MODEM_OFF` | `MMDVM modem: OFF` | `MMDVMモデム: OFF` |
   | `STR_MMDVM_MODEM_TX_LOCKED` | `Modem transmit is bench-locked` | `モデム送信はベンチ確認までロック` |
   | `STR_MMDVM_MODEM_D_D_Y` | `Modes: D-STAR, DMR, YSF (receive)` | `モード: D-STAR, DMR, YSF（受信）` |

   (The Japanese is a plain, literal rendering for a Japanese reviewer to
   confirm before it ships; it is not confirmed by a native speaker here.)
4. **Transmit (later, bench-locked).** A new guard source `TXG_SRC_MMDVM`
   in `tx_guard.h`/`tx_guard_rules[]`: Transmit ON required, its own switch
   OFF at every power-on, the Max TX Power cap, the SWR trip and the
   watchdog, plus an unattended limit like the hotspot's (describe only;
   **do not** change `tx_guard.*`). The modem's `TxEvent::Start/Frame/Stop`
   would ask through `radio_tx_ask(…, TXG_SRC_MMDVM)`; the `Modem`'s own
   enable and quiet watchdog are a second lock, never the only one. This
   stays off until Bruce's bench check (dummy load, a second radio
   decoding), exactly as the hotspot RF path does.

## Note (not fixed here)

`crates/shackbox-ffi/src/logj_if.rs` has a pre-existing `rustfmt` violation
on the base branch (`cargo fmt --all --check` flags it; it is untouched by
this branch). Left alone — one concern per change, and it is unrelated to
this work. Flagging it so a later change can pick it up.
