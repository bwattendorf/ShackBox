# cloud/bug-report: the one-file bug report builder and its PC renderer

Built by a cloud session on 2026-12-24 with no radio. PC-tested only; nothing
ran on a radio. Branched from `bench-1223`, not merged; Bruce's local session
reviews and merges. `firmware/`, `site/` and `CLAUDE.md` were not touched.

This is the **on-radio half** of the "one-click bug report button" idea —
the part the earlier `cloud/bug-bundle` work (the PC scrubber of a raw folder,
`docs/BUG_BUNDLE.md`) listed as "not built". Instead of gathering a raw folder
and cleaning it on a PC afterwards, this builds **one text file and redacts
every secret as it is written**, so the file on the SD card is already safe to
share. The two are complementary and share the same never-share list and grid
rule.

## What was built

- `crates/bugreport` (`no_std`, allocation-free, `#![forbid(unsafe_code)]`,
  no dependencies): assembles one bug-report file into a caller buffer and
  redacts it.
  - `Builder`: `new` (writes the `SHACKBOX-BUGREPORT 1` magic line),
    `section`, `line` (version/info), `setting` (`key: value`), `log_line`
    (free text), `screenshot`, `finish` (length or `None` on overflow).
  - `key_rule(key)`: `Keep` / `Drop` / `GridTo4`, the by-key net. The drop
    keys are `CLAUDE.md`'s private list, each chosen not to collide with a
    real setting (`passw` not `passband`, `mac addr` not `macro`, the Winlink
    key but not `winlink gateway`).
  - `Secrets { values, grid }` and the by-value net: every listed secret
    value becomes `***` wherever it appears (so a bare serial with no label
    goes too — the PC scrubber's noted blind spot), and the grid is cut to
    four characters wherever it appears.
  - `redact_line` and `append_section` / `append_info` / `append_setting` /
    `append_log` returning `Append::{Wrote,Dropped,NoRoom}`, the lifetime-free
    API the C interface wraps.
- `crates/shackbox-ffi/src/bugreport_if.rs` + `include/shackbox_bugreport.h`:
  `struct sbx_bug` / `struct sbx_bug_secrets` and `sbx_bug_begin/section/
  info/setting/log/finish`. Integers and pointers only (passes `abi_guard`).
  `c/test_bugreport.c` is a worked host call, wired into `c/Makefile`.
- `tools/bugreport_render.py` (standard library only, run isolated with
  `-I`): turns the file into a readable report and runs a light sanity check
  (a 6/8-char grid, IP, MAC/Bluetooth, USB id, a secret-looking key) that a
  current build would already have removed, naming categories, never values.
  Exit 0 clean, 1 tool/file error, 2 something looks private.
- `docs/BUG_REPORT.md`: the file format and the redaction contract both ends
  agree on.

## What was tested

- `cargo test -p bugreport` (16 tests): every by-key drop case and the
  look-alike keys that must be kept; by-value scrubbing (including a
  label-less serial and a secret in a free-text log line); the grid rule
  (key-trim and value-trim, 4-char prefix survives, callsign kept); the whole
  bundle holds no fake secret and keeps the useful lines; overflow reported
  not panicked; empty/junk/high-byte inputs never panic; the `append_*`
  offset-tracking and `NoRoom`/`Dropped` outcomes.
- `cargo clippy -p bugreport --all-targets -- -D warnings`: clean. No
  `unwrap`/`expect`/`panic`/indexing in the crate (tests aside).
- `cargo build -p bugreport --target armv7a-none-eabihf`: builds `no_std`.
- `cargo test -p shackbox-ffi --lib abi_guard`: passes with the new module.
- `make -C crates/shackbox-ffi/c test_bugreport` then `./test_bugreport`:
  the C interface builds the bundle, no fake secret survives, the useful
  lines and the public callsign and 4-char grid survive, overflow returns
  -1, and null pointers do not crash. (`ok (359 bytes)`.)
- `python3 tools/test_bugreport_render.py` (7 tests): a clean bundle renders
  in order and exits 0; a dirty bundle (as an old build might leave) is
  flagged (exit 2) without leaking any value; `--check` suppresses the
  report; the 4-char grid is clean and a 6-char grid is flagged; the callsign
  is not flagged; a missing magic line warns but still renders; a missing
  file, an empty file, 1 KB of junk bytes and a stray preamble line do not
  crash. `flake8 --max-line-length=100` clean on both Python files.

Fake data only in every test (a made-up Wi-Fi name `HOMENET`, made-up
passwords, a made-up serial `31002233`, a made-up EEPROM tag `A261217`, a
made-up grid `FN41bp`). `W1BAW` is Bruce's own public callsign.

## What was NOT done (for the laptop / firmware)

- **The on-radio button is not wired in.** The firmware still needs: a `BUGS`
  folder in `sd_paths`; a "send a bug report" action (a FUNCTION key or a
  per-page key) that fills `struct sbx_bug_secrets` from the radio's own
  settings and calls the `sbx_bug_*` functions, pre-filling the version/where
  lines, the settings and the log tail; the screenshot into `SCREEN.BMP`; and
  the choice to hand it over by `put`/`get` or the web page.
- **The firmware decides which secret values to list.** The by-value net is
  only as good as the list the firmware passes; the by-key net is the
  backstop. Document which settings bytes hold the console/Wi-Fi/DMR/Winlink
  secrets, the serial and the EEPROM tag when the button is built, and pass
  each one.
- **Not tested against a real file off a radio** (none exists yet): the
  section set and the `key: value` shapes are from this format doc and the
  console `info` format, not from a file a radio wrote.
- Position in a non-`key: value` free-text shape (degrees-minutes) is not
  caught by the by-key net; the grid trim and the by-value net cover the
  normal cases. Noted so the firmware writes positions in a shape the nets
  know, or lists them as secret values.

## cloud-rest (2026-12-24)

The on-radio side is built behind BUGRPT=1 (off by default: it costs about
5.5 KB of RAM): SET > SD Card > Bug report writes \SHACKBOX\BUGS\BUGRPT.TXT
(app/bug_report.c, app/bug_card.c; tests/test_bug_report.c, 62 checks).
The scrubber drops passwords, keys, tokens, WIFI.TXT, EEPROM names,
serials, BT and MAC addresses, IPs and grid squares / position. Not on a
radio.
