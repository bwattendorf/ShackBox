# Release checklist

Before a public ShackBox release (publishing one needs Bruce's OK). The
user-facing guide is [INSTALL.md](INSTALL.md); its "Release blockers"
section lists the same items.

## Blockers (open; listed, not solved)

- [ ] **SHARC runtime files without a licence.** `DSPPROG.BIN` links
      `crt0_21478.s`, `start.c`, `exit.c` and `divsi3.c` from
      va3bpf/sharc-toolchain, which state no licence. Ask VA3BPF for one
      (MIT, like Open705) or replace them with our own
      (firmware/docs/LICENSES.md, "Open questions" 1).
- [ ] **VA3BPF's non-commercial clause** on 21 OpenDMR files in `APP.BIN`.
      A free hobby release is allowed; a written word from VA3BPF for
      ShackBox would remove any doubt (firmware/docs/LICENSES.md, "Open
      questions" 2).
- [ ] **Japanese radios untested.** `705J140.dat`: hook, FPGA, SHARC
      load, band limits, menus and stock fallback, confirmed by a Japanese
      beta tester with a backup (CLAUDE.md, "Release must-pass").
- [ ] **Version 1.41 untested.** `705E141.dat`: accepted only with
      `--untested` (checked on a computer). Install its `705SDB40.dat` on a
      radio, start ShackBox, check stock fallback; then move it to the
      tested list (shackbox_setup.py KNOWN_PACKAGES, site/install/js/ic705.js).
- [ ] **EEPROM backup must pass** on a real radio (tools/eeprom_backup,
      and the automatic backup at start once wired in).
- [ ] **Bench transmit tests:** dummy-load transmit, the SWR trip and the
      transmit watchdog checked on the bench.
- [ ] **FPGA.BIN is user-made.** Every user must make it from their own
      Icom package with `shackbox-setup` until our own FPGA design replaces
      it; it can never be shipped.
- [ ] **A card made by `shackbox-setup` tried on a real radio**: hook
      install, short press to ShackBox, hold POWER to stock, going back to
      stock with `705E140.dat`.

## Making the archive

1. `cd firmware && python3 build.py --test` (all host tests, card files).
2. `sh hook/build.sh` and `DIAG=1 sh hook/build.sh` (`hook.bin`,
   `hook_diag.bin`; needs the pinned arm-none-eabi-gcc on the PATH).
3. `python3 tools/make_release.py --version X.Y.Z` writes
   `dist/ShackBox-X.Y.Z.zip`. It refuses, and writes nothing, if any file
   is Icom's or one of a user's private card files.
4. Unzip it into an empty folder and run
   `python3 shackbox-setup.py --package 705E140.dat --card <folder> --any-folder --dry-run`
   from there.
5. Never put `dist/` in git; never attach FPGA.BIN, a `.dat`, or anything
   from a user's card to a release.
