# CI: host tests on GitHub Actions

`.github/workflows/ci.yml` runs ShackBox's routine host tests on GitHub's
runners so they do not have to run on the laptop. It fires on every pull
request and every push to `master` or `rc3`.

It runs ONLY host tests. It does **not** build the ARM firmware
(`APP.BIN` / `BOOT.BIN` / `DSPPROG.BIN`; the SDK job compiles only the app
kit and small example apps), and it uses **no secrets**, so it
never signs a release, deploys the site or touches a radio. Those stay on
the laptop and the bench.

## What runs

These jobs run in parallel:

| Job | Command | What it checks |
| --- | --- | --- |
| `cargo fmt --check` | `cargo fmt --all --check` | Every crate is formatted to `rustfmt`'s rules. Nothing is compiled, so it is quick. |
| `cargo clippy -D warnings` | `cargo clippy --workspace --all-targets -- -D warnings` | Clippy over every crate and every target (code, tests, benches), with warnings treated as errors (the repo's no-`unwrap`/no-panic lints among them). |
| `cargo test (release)` | `cargo test --workspace --release`, `tools/test_ca_bundle.py` | The Rust crates' host tests in release mode, and the CA roots. |
| `C host tests (part N of 4)` | `make test C_ONLY=1 TESTS=...` in `firmware/src`; part 4 also the test scripts and `tools/test_lang.py` | Every fourth C host test each, so that a run ends well within the hour. |
| `SDK zip and its examples` | both builds of the modes library, `sdk/sdk.py compiler`, then `tools/test_sdk.py` | The SDK's zip is the same bytes twice, holds nothing of Icom's, no keys and no transmit, and its template and examples build and run from the unpacked zip alone. |

The toolchain is pinned by `rust-toolchain.toml` (currently 1.97.0 with
`rustfmt` and `clippy`); `rustup` installs it automatically on the runner.
`Swatinem/rust-cache` caches the cargo registry and the `target/` directory
per job, so repeat runs skip most of the compile.

### The C host test job

`make test` (in `firmware/src`) builds each `tests/test_*.c` with the host
`gcc` and runs it, then runs the Python test scripts in `firmware/tools`,
the browser pages' tests (`web/test/*.test.js`) and the site's
(`tools/site_test/`), with `node`. Not among them: `mapmake.test.js` (it
builds `mapbake` with cargo), `test_site_real.mjs` (it needs a release zip)
and the `web/test/*browser*.js` ones (they need Playwright): run those by
hand before a release.
Three things it needs on the runner, which the job sets up:

- **Pillow** (`python3-pil`): the font and picture scripts.
- **`dosfstools`** (`mkfs.vfat` / `fsck.vfat`). The FAT and SD-card tests
  build real FAT images with `mkfs.vfat`. Without the package every one of
  them fails with `mkfs.vfat made an image` — that message means the tool is
  missing, not that the code is wrong. The job installs `dosfstools`.
- **The host build of the Rust modes library.** Many C tests link against
  `libshackbox_modes.a`. The job builds it with
  `cargo build --release -p shackbox-ffi` (host target, so the file lands at
  `target/release/libshackbox_modes.a`) and sets `SBX_MODES_LIB` to that
  path. The `firmware/src/Makefile` reads `SBX_MODES_LIB` to find the
  library; `make test` never needs the ARM build, so pointing it at the host
  `.a` is enough. (If the library is missing, several tests fall back to
  stub builds and still report a failure, so building it is required for a
  true pass.)

`make test` sums every test's `N checks, M failed` line and exits non-zero
if any failed, so a red job always means a real failing check (once
`dosfstools` and the library are in place).

`tools/test_lang.py` is also run by `make test`; the workflow runs it again
as its own step so a language-table break is easy to spot. It prints
`test_lang.py: N checks, M failed` and exits non-zero on a failure.

## Reading a failure

- Open the failed run under the repo's **Actions** tab and the failed job.
- **fmt**: the log shows a diff per file. Fix locally with `cargo fmt --all`
  and push.
- **clippy**: each lint names the file, line and rule. Fix the code (the
  repo's rule is to fix the lint, not to silence it with `#[allow]`).
- **cargo test**: look for `test result: FAILED` and the `panicked at` /
  assertion lines just above it; the crate and test name are in the
  `Running ... (target/release/deps/<crate>-...)` line before it.
- **C host tests**: look for `test_<name>.c:<line>: failed:` lines and the
  `test_<name>: N checks, M failed` summary. `did not build` means the C
  test failed to compile. `mkfs.vfat made an image` means `dosfstools` is
  missing (a runner-setup problem, not a code bug).

## Running the same checks locally

```sh
cargo fmt --all --check
cargo clippy --workspace --all-targets -- -D warnings
cargo test --workspace --release

# C host tests (needs dosfstools for mkfs.vfat / fsck.vfat):
cargo build --release -p shackbox-ffi
make -C firmware/src test \
  SBX_MODES_LIB="$PWD/target/release/libshackbox_modes.a"
python3 firmware/tools/test_lang.py   # run from firmware/src as ../tools/test_lang.py
```

## Scope and notes

- No ARM build, no secrets, no deploy — by design. The GitHub Pages / web
  installer deploy is a separate workflow (`.github/workflows/pages.yml`).
- `cargo test --workspace --release` uses release mode as the laptop does.
  (Some tests that would trip debug-only integer-overflow checks are fine in
  release; running release keeps the gate consistent with the bench build.)
- `#[ignore]`d tests that need external recordings (for example the
  `real_audio` tests) do not run here; they stay a manual, local check.
- `make test` compiles its C tests one at a time, so it is the longest part
  of the run; the cargo cache keeps the rest short on repeat runs.

### Gate status when this workflow was added (2026-12-22)

Verified on `master` before pushing the workflow: `cargo clippy`,
`cargo test --workspace --release`, `make test` (with `dosfstools`) and
`tools/test_lang.py` all pass. **`cargo fmt --all --check` does not** — the
tree is not currently `rustfmt`-clean, so the `format` job starts red. It
goes green with one mechanical commit, `cargo fmt --all` (no behaviour
change). Until someone runs it, expect the `format` job to fail while the
other jobs pass; if the format gate is unwanted for now, drop the `format`
job from `ci.yml`.
