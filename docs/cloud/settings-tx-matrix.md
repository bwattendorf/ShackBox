# cloud/settings-tx-matrix

Branch from master b66cc97d, 2026-12-21. A cloud session with no radio.
It did not touch `firmware/`, `site/` or `CLAUDE.md`, and nothing keys.

## What was built

1. **docs/SETTINGS_TX_MATRIX.md**: every mode and transmitting page, from
   the code with `file:line`: its settings (menu, byte, default, saved,
   read, missing) and its transmit state (library modulator, firmware
   hook and `TXG_SRC_*`, carrier, lock flag, bench check), the
   receive-only rows with their reason, and where docs or comments
   disagree with the code.
2. **Library-only modulators** (commit d03b33cd), for the two rows that
   were "missing modulator" and could be built and tested on a PC:
   - `aprs::afsk_line::LineModulator` with `sbx_fx25_tx_*` and
     `sbx_il2p_tx_*`: FX.25 and IL2P packets on Bell 202 AFSK (the APRS
     modulator stuffs bits and adds an FCS, so it could not send them).
   - `g3ruh::tx::Modulator` with `sbx_g3ruh_tx_*`: 9600 baud direct FM.
   All give frequency samples, Q15 of 4000 Hz, the frequency path's
   format; no float crosses the C interface (the `abi_guard` test covers
   the new files and headers); memory is lent by the caller
   (`shackbox-ffi/src/lent.rs`; measured on x86-64: 1448 bytes for an
   FX.25/IL2P handle, 2488 for G3RUH; the init moves that much through
   the caller's stack once).

## Bugs found (by reading; none fixed here: they are in firmware/)

- Saved but never read: MULTI > MONITOR (byte 106), MULTI > TPF (108), and
  six hotspot bytes 465, 466, 467, 478, 479, 612 (not written by any page
  either). All eight were already Fix items in CLAUDE.md; the grep found
  no others among the 728 bytes.
- `TXG_SRC_DIGI` and `TXG_SRC_HOTSPOT` have rules and no caller.
- Stale comments: `drivers/tx_guard.h:231` (APRS beacon "not yet", but
  `app/aprs_tx.c:133` uses it), `rtos/settings.h:103-104` (Auto Reply and
  DTMF speed "nothing is sent", but both now send, bench-locked).
- `docs/TX_HOOKS.md` (2026-12-18) is behind the code: most of its "no
  firmware hook" rows now have gen_tx hooks; `BBS_TX_LOCKED` is gone; PTT
  Lock is OFF by default. A note at its top now points to the matrix.
- CLAUDE.md's FPGA item says the default is Stock; the code's default is
  Open705's FPGA (`rtos/settings.h:11`), as `docs/SETTINGS_MAP.md` says.
- No keying path outside `tx_guard` was found (and
  `firmware/tools/test_tx_paths.py` agrees).

## Checks that ran

- `cargo test --workspace --release`: 2028 passed, 0 failed, 31 ignored.
- `cargo clippy --workspace --all-targets -- -D warnings`: clean.
- ARM `cargo build --release -p shackbox-ffi --target armv7a-none-eabihf`:
  builds. Summed sections of `libshackbox_modes.a`, master → branch:
  .text 2198440 → 2204396 (+5956 B), .rodata +168 B, .data 255976 and
  .bss 1290673 unchanged (the new code has no statics).
- C tests: `make -C crates/shackbox-ffi/c test` (62 programs, with
  va3bpf/Open705 develop cloned beside the repo): all passed, including
  the new `test_mod_tx`.
- `firmware/tools/test_tx_paths.py` (33922 checks, 0 failed) and
  `firmware/tools/test_tx_fp.py` (144 checks, 0 failed): read-only
  firmware checks.
- New tests: `crates/aprs/src/afsk_line.rs` (4 unit), `crates/fx25/tests/line_tx.rs`
  (2), `crates/il2p/tests/line_tx.rs` (2), `crates/g3ruh/src/tx.rs`
  (3 unit), `crates/g3ruh/tests/tx.rs` (6), `c/test_mod_tx.c`.

Not run: the firmware build, the simulator, anything on a radio; no other
TNC or program has decoded the new modulators' output.

## What the laptop must do next

1. Review and merge (library only, no firmware change).
2. Firmware hooks, each on gen_tx's FREQ carrier behind a new bench switch
   at 0 and its `TXG_SRC_*`: FX.25/IL2P on the packet link (a setting:
   plain / FX.25 / IL2P), G3RUH 9600 only after the wide FM baseband
   question (DSP) is answered.
3. Bench (Bruce, dummy load, 1 %, SDR through the attenuator): FX.25 and
   IL2P read by a second TNC that speaks them; 9600 deviation and the
   7.2 kHz baseband edge, a 9600 TNC decoding. At 3000 Hz deviation the
   G3RUH overshoot comes within 1 % of full scale; 2500..2900 Hz leaves
   room.
4. The firmware items in the matrix's §6 (unread bytes, comments, hooks).

## Not done

- MSK144, Q65, JT4, PI4: whole modes (codes, sync, receivers), not a
  modulator each; not started.
- dPMR voice (needs an AMBE+2 encoder), FreeDV (research branch only).
- No hooks: JT9, MarsChat, APRS digipeater, fox beacon, emergency APRS,
  CTCSS for FM voice, satellite uplink (they need no new modulator; their
  hooks are firmware work).
- The matrix's settings side covers `struct settings` and the card files
  named in the code; per-page RAM-only choices are named where seen, not
  exhaustively.
