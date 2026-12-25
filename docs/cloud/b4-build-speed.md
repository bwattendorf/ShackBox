# Faster builds: per-app FFI libraries (cloud/b4-build-speed)

Make firmware builds faster **without changing any program's behaviour**, by
splitting the one `shackbox-ffi` static library so a card app links only the
modules it uses and a change to one mode crate no longer rebuilds the library
every app shares.

Cloud session, **no radio and no ARM C linker** here (only `rustc` with the
`armv7a-none-eabihf` target and the host `gcc`). Everything below was checked
on the host and with the ARM *library* build (`cargo`, which needs no C
linker); the final ARM *link* of an app `.BIN` and the radio were not run
here. See "NOT tested".

## The problem (measured)

`crates/shackbox-ffi` builds one `libshackbox_modes.a` that depends on ~100
mode crates. Every card app (and `APP.BIN`) links it. So:

| | measured here (2 cores, release profile: `opt-level="s"`, `lto=true`, `codegen-units=1`) |
|---|---|
| clean build of `libshackbox_modes.a`, ARM | **59 s** (host: 57 s) |
| `.a` size, ARM | **122 MB** |
| rebuild after **one** mode crate changes (e.g. `netfinder`, used by one app) | **17–18 s** (recompile + fat-LTO of the whole crate) |

After that 18 s rebuild, **every** app relinks against the new 122 MB
archive. A one-line change in a crate one card app uses costs a full library
rebuild and a relink of all ~25 apps.

But each card app references only a handful of the library's 108 FFI modules.
`firmware/tools/app_libs.py report` (included) prints the footprint:

```
app        syms  modules crates   (of 108 modules)
SAT        5     1        1
AIS        9     2        2
POCSAG     9     2        2
ACARS      11    3        3
NAVTEX     16    4        3
HAMCLOCK   9     3        2
JS8        18    4        3
CWSKIM     23    4        3
WEFAX      18    4        3
JT9        19    10       12
...
APPBIN     279   41       42
```

So ~67 of the 108 modules exist only for card apps and are dead weight in
`APP.BIN`'s library (the linker drops them, but they are compiled and LTO'd on
every build).

## The split (what this branch does)

For each receive-only card app, a tiny crate `crates/sbx-ffi-<app>` builds
`libshackbox_ffi_<app>.a` with `crate-type = ["staticlib", "rlib"]`. Its
`src/lib.rs` pulls in **the same source files** from `crates/shackbox-ffi/src`
with `#[path]`, so the exported C symbols and their behaviour are identical;
it just includes only the modules the app references and depends only on the
crates those modules use. It also includes `xara_heap` (the one
`#[global_allocator]`, which starts empty exactly as in the whole library) and
the radio's panic handler, as `shackbox-ffi/src/lib.rs` provides them.

Nothing existing is moved or edited: the monolith and `APP.BIN` are unchanged.

`firmware/tools/app_libs.py` is the generator. `gen APP...` writes the crate;
`report` prints the table above; `syms APP` lists the library symbols an app
references (used for the coverage check below). It skips an app whose modules
use a crate-root helper not yet in a shared crate (only `FOX`, via
`radar_if`'s `crate::st`).

Generated (14): NAVTEX, ACARS, SAT, MORSE, POCSAG, AIS, DPMR, WEATHER, WLGW,
HAMCLOCK, JS8, CWSKIM, WEFAX, JT9.

### Linking: opt-in, default byte-identical

`firmware/src/Makefile` gains `sbx_lib` and an `APP_LIBS` switch:

- `APP_LIBS` **empty (default): every app links `libshackbox_modes.a`,
  exactly as before** (verified: `$(call sbx_lib,HAMCLOCK)` expands to the
  monolith path; `test_relink` and `test_build_apps` pass).
- `APP_LIBS=1`: the five **standalone** apps (HAMCLOCK, JS8, CWSKIM, WEFAX,
  JT9) link their own `libshackbox_ffi_<app>.a`, built with
  `cargo build --release -p sbx-ffi-<app> --target armv7a-none-eabihf`.

Only the five standalone apps are wired, because the **page apps** link
`SBX_MODES_FDV` (a `tools/c_math.py --rename` copy of the library, so
codec2's C maths don't collide), not `SBX_MODES_LIB`. Wiring a page app needs
the same rename applied to its per-app `.a`; the recipe is in "Wiring the page
apps" below, left for a bench-verified change.

## The win (measured)

| after one crate change | monolith (before) | per-app lib (after) |
|---|---|---|
| the app's **own** crate changes (`ais`) | 18 s + relink all apps | **0.6 s**, relink that app only |
| an app's FFI module changes (`ais_if.rs`) | 18 s + relink all | **0.3 s** |
| an **unrelated** crate changes (`netfinder`) | 18 s + relink all | **0 s** — not rebuilt |
| rebuild all 14 per-app libs after a shared module changes | — | **~4 s** total |

Per-app `.a` sizes, ARM: 10.8–18.3 MB (mostly DWARF from `debug = true`; the
code linked into each `.BIN` is far smaller, and the final link reads ~10×
less archive than the 122 MB monolith).

Relink fan-out: of the 26 mode crates the split apps use, **23 feed exactly
one app**, so changing them relinks only that app's library (sub-second). Only
`cw` (all 14, the start-up sidetone greeting) and `audio` (4) are wide, and
even those are sub-second per library.

## Tested (host + ARM library build)

- `cargo build` of all 14 per-app crates: host and `--target
  armv7a-none-eabihf` — **build**.
- `cargo clippy --release -p sbx-ffi-* --all-targets -- -D warnings` —
  **0 warnings** (the `#![allow(dead_code)]` is because a per-app crate is a
  subset view of shared modules; items used only by other apps' modules are
  not dead in the whole library).
- `cargo fmt -p sbx-ffi-* -- --check` — **clean**.
- **Symbol coverage** (link-completeness): for every one of the 14 apps, `nm`
  of its `libshackbox_ffi_<app>.a` defines **every** library symbol the app's
  C sources reference (`app_libs.py syms <APP>` ∩ the library symbols). This
  is the host-side evidence the ARM link will resolve. All 14: OK.
- Behaviour-identity: the modules are the same source via `#[path]`, compiled
  under the same release profile and the same per-package `opt-level`
  overrides (by package name, so `ft8`=3, `audio`=3, `weather`="z" etc. apply
  wherever the crate is pulled in). LTO is semantics-preserving, so inlining
  may differ but behaviour does not.
- `cargo test --release -p shackbox-ffi` (incl. the `abi_guard` no-float
  check) and `-p ais -p navtex -p cw -p rtty -p pocsag -p acars -p sat -p
  lookups`: **all pass, 0 failed**.
- Makefile unchanged by default: `firmware/tools/test_relink.py`
  (23 checks, 0 failed) and `test_build_apps.py` (65, 0). `sbx_lib` selects
  the monolith with `APP_LIBS` empty and the per-app `.a` with `APP_LIBS=1`.
- No transmit path added and no safety change: `test_tx_paths.py`
  (52203 checks, 0 failed), `test_app_port.py` (48, 0), `test_stack_depth.py`
  (105, 0), `test_menu_tiles.py` (451, 0), `test_lang.py` (3402, 0). This
  branch does not touch `tx_guard`, the power cap, the SWR trip, PA
  protection, the band plan, the watchdog, `RAM_MARGIN` or a stack margin.

## NOT tested (needs the ARM toolchain / the radio)

- **The final ARM link** of any app `.BIN` against a per-app `.a`. There is no
  `arm-none-eabi-gcc` here. The symbol-coverage check proves the Rust-provided
  symbols are present, but ld's acceptance of the mixed-ABI archive
  (`-Wl,--no-warn-mismatch`), the `app_room.py` / `stage_mem.py` /
  `stack_depth.py` steps on the real ELF, and the resulting RAM use are **not**
  verified. Check with:
  `make -C firmware/src apps APP_LIBS=1` after building the five per-app libs.
- `make -C firmware/src test` (full C host tests) was **not** run to
  completion here; the per-app change is opt-in and off by default, and the
  Makefile-sensitive tests above pass. Run it in CI as usual.
- `cargo test --workspace --release` to completion: the release+LTO build of
  every crate did not finish in the time available. The subset above passed;
  no existing crate source was changed, and the 14 new crates have
  `test = false` (no tests of their own).
- The screen simulator all-pages test and `python3 firmware/build.py` (full
  ARM firmware): not run (no ARM C toolchain; build.py fetches it). No page or
  simulator source changed.
- On the radio: start each of the five apps built with `APP_LIBS=1`, confirm
  each works exactly as the monolith build and that `APP.BIN`, FREEDV and the
  page apps are unaffected.

## Wiring the page apps (not done; recipe for a bench-verified change)

Page apps link `SBX_MODES_FDV`. To put one on its own library, build a
renamed per-app copy and point the app at it:

```make
# in firmware/src/Makefile, with sbx_lib already defined
SBX_FDV_<app> := $(OUT)/apps/sbx_modes_ffi_<app>.a
$(SBX_FDV_<app>): $(wildcard $(call sbx_lib,<APP>)) ../tools/c_math.py
	@mkdir -p $(dir $@)
	python3 ../tools/c_math.py --rename $(NM) $(OBJCOPY) $(call sbx_lib,<APP>) $@
# then in page_app's LDLIBS, use $(SBX_FDV_<app>) for that app under APP_LIBS
```

Verify on the bench. The `page_app` define's `stack_depth` checks
(`--deep`, `--stop`, `--via` on library symbols) rely on the same symbols,
which the per-app `.a` has, but this must be confirmed with the real ARM ELF.

## Bigger win, deliberately NOT taken (would change behaviour / break tests)

Removing the ~67 card-app-only modules from `crates/shackbox-ffi` itself would
shrink `APP.BIN`'s library and stop a card-app crate change from rebuilding
the monolith at all. It is **not** done here because several C host tests link
the monolith for card-app symbols (e.g. `test_navtex_dec`, `test_acars_rx`,
`test_cwskim`, `test_weak_app`), so the modules must stay in the monolith, or
those tests be repointed at the per-app host libraries, in the same change.
That is the natural follow-up once the per-app link is bench-proven.

## Files

- `firmware/tools/app_libs.py` — report / generator / symbol lister.
- `crates/sbx-ffi-<app>/` (14) — generated per-app libraries; regenerate with
  `python3 firmware/tools/app_libs.py gen <APP>...`.
- `Cargo.toml` — the 14 crates added to `[workspace] members`.
- `firmware/src/Makefile` — `sbx_lib`, the `APP_LIBS` switch, the five
  standalone apps' link and relink rules (default unchanged).

No new settings bytes, kit calls, card files, icons or menu entries.
`docs/MANUAL.md` is not touched: this is a developer build change, not a
user-facing app.

## To test it on the radio

1. `cargo build --release -p sbx-ffi-{hamclock,js8,cwskim,wefax,jt9} --target armv7a-none-eabihf`
   (they land beside `libshackbox_modes.a`).
2. `make -C firmware/src apps APP_LIBS=1` and confirm the five `.BIN` link.
3. Build the full card as usual (`python3 firmware/build.py`), copy, and start
   HamClock, JS8, CW skimmer, WEFAX and JT9 on the radio; each must behave
   exactly as on the monolith build. `APP.BIN`, FreeDV and the page apps are
   built the same as before (default `APP_LIBS` empty).
