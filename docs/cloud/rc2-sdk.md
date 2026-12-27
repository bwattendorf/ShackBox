# cloud/rc2-sdk: the first ShackBox SDK

Branch `cloud/rc2-sdk` (cloud session, 2026-12-27), from `cloud/b4-rc-next`
58972668. For v1.0.0-rc.2. Not merged.

**PC-tested, radio check pending.** Nothing here has run on a radio.

The plan: [SDK_PLAN.md](../SDK_PLAN.md). The guide:
[MAKE_AN_APP.md](../MAKE_AN_APP.md).

## What was built

- `tools/make_sdk.py` makes `dist/ShackBox-SDK-1.0.0-rc.2.zip` (about 2.3 MB).
- `sdk/sdk.py`, the SDK's one tool: `compiler`, `new`, `build`, `test`, `copy`.
- Three examples in `sdk/examples`: `counter`, `rtty_rx`, `notes`.
- In the kit: `kit_listen` (a decoder on a task of the kit's), `kit_file` (an
  app's own files), and a receive-only kit (`app_kit_sdk.c`). `tx_guard` is not
  changed.
- In the app's header: the SDK version and the maker (`lib/app_image.c`,
  `tools/mkboot.py --maker`). The APPS page shows "by NAME" and "Made by NAME.
  Not a ShackBox app."
- `sim/sdk_sim.c`: a small simulator for one app and a script.
- The guide is new and is for the SDK. The rules for apps inside our own tree
  moved, word for word, to [APP_SPEC.md](../APP_SPEC.md).
- Fixed on the way: the simulators of some card apps did not link on this branch.

## How to make the zip

```
cargo build --release -p shackbox-ffi
cargo build --release -p shackbox-ffi --target armv7a-none-eabihf
python3 tools/make_sdk.py
```

with `arm-none-eabi-gcc` 9.3.1 in the PATH, on x86-64 Linux.

## What was tested, and where

All on one x86-64 Linux PC (Ubuntu 24.04, in the cloud).

| Test | Result |
|---|---|
| `tools/test_sdk.py`: the zip alone in an empty folder outside the repo; template and three examples built and run | 196 checks, 0 failed |
| The same in a fresh clone, as the CI job does it, with the compiler `sdk.py` fetched | 196 checks, 0 failed |
| The zip made in two different checkouts | the same bytes |
| Firmware host tests, the C ones | all 426 programs: 26,139,749 checks, 0 failed |
| Firmware host tests, the Python and node ones | 98,310 checks, 0 failed |
| Simulator tests (`test_sim_*.py`, all 14) | 7,487 checks, 0 failed |
| Site tests | 0 failed |
| Rust: `cargo test --workspace --release` | 3,990 passed, 0 failed, 51 ignored (as marked in the code) |
| Our own radio code (`lib/app_image.c`, in the full simulator) reads the SDK's `.BIN` files and shows "by NAME" on the APPS page | yes |

The C tests ran in parts beside each other, not in one `make test`.

`cargo fmt --all --check` fails in `crates/js8` (`inbox.rs`). It did so before this
branch, which changes no Rust file; it is left alone here. CI will stop on it.

## Not tested

- A radio: nothing at all.
- Real Windows. Under Wine, `new`, `build` and `copy` worked, and the four `.BIN`
  files were the same, byte for byte, as on Linux. `compiler` was not tried there.
- macOS: nothing. The compiler's SHA-256 values for Windows, macOS and ARM Linux
  come from xPack's own files; the Linux and Windows ones were checked against a
  download.
- `test` in WSL.
- The CI job on GitHub (it runs on a pull request or on master).
- The compiler used here was xPack's build of GCC 9.3.1. Arm's own 9-2020-q2
  could not be downloaded here.

## To try on the radio

Transmit OFF, antenna on. Copy `TEMPLATE.BIN`, `COUNTER.BIN`, `RTTYRX.BIN` and
`NOTES.BIN` to `\IC-705\APPS` with `sdk.py copy`.

1. MENU > DIGITAL > APPS. The four apps say "by ..." in place of the size. Touch
   one: the top line says who made it and "Not a ShackBox app". Our own apps look
   as before.
2. Start one of our own apps (NAVTEX, PSK), then EXIT. They must work as before.
3. TEMPLATE: the frequency and S-meter are right, the audio bar moves, MAIN tunes.
   EXIT: ShackBox is back on the frequency tuned last.
4. COUNTER: -, +, RESET, MAIN, MULTI and its push.
5. RTTYRX: on an RTTY station in LSB (or a tone recording). NORMAL and REVERSE.
   Leave it on for 10 minutes; then `rttyrx` on the USB console: "0 samples lost".
6. NOTES: MARK three times, EXIT at once, start it again: three lines. UNDO.
   Take the card out and start again: it says "No card". Check on a PC that
   `\SHACKBOX\APPDATA\NOTES\NOTES.TXT` is right.
7. In TEMPLATE, with ShackBox's Transmit ON before the start and **a dummy load
   on**, Bruce at the radio: press PTT. Nothing may key. After EXIT, Transmit is
   as ShackBox had it.
8. Start each app ten times in a row.
