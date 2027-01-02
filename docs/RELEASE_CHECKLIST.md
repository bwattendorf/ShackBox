# Release checklist

Before a public ShackBox release (publishing one needs Bruce's OK). The
user-facing guide is [INSTALL.md](INSTALL.md); its "Release blockers"
section lists the same items.

## Blockers (open; listed, not solved)

- [x] **SHARC runtime files without a licence: resolved.** `DSPPROG.BIN`
      ships ShackBox's own clean-room MIT runtime (`src/dsp/rt`), not the
      va3bpf/sharc-toolchain files (done 2026-12-16). VA3BPF also rewrote
      and relicensed those upstream files MIT (sharc-toolchain `0ceb97b` /
      va3bpf/sharc-toolchain#1, Open705 #78; by email/issue #75,
      2026-12-25), so the A/B `--runtime toolchain` build is MIT too once
      DSPPROG is rebuilt against `0ceb97b`. `malloc`, the string functions,
      `putchar`, the `long long` helpers and the C++ runtime stay upstream
      and unlicensed, but our DSP program links none of them; confirm with
      `coff21k.py syms` before shipping a toolchain-built DSPPROG
      (firmware/docs/LICENSES.md, "Open questions" 1).
- [x] **VA3BPF's non-commercial clause on 21 OpenDMR files: permission
      granted.** Junqiang Shi (VA3BPF), the OpenDMR copyright holder,
      permits ShackBox to distribute the OpenDMR-derived binaries in
      `APP.BIN` (by email/issue #75, 2026-12-25), provided the release is
      free (not sold), their notices are kept, and ShackBox's notices state
      those parts are under the OpenDMR licence (incl. clause 4), not MIT.
      ShackBox-only and non-transferable (firmware/docs/LICENSES.md, "Open
      questions" 2; NOTICE/THIRD_PARTY_NOTICES must carry the clause-4
      statement).
- [ ] **Japanese radios untested.** `705J140.dat`: hook, FPGA, SHARC
      load, band limits, menus and stock fallback, confirmed by a Japanese
      beta tester with a backup (CLAUDE.md, "Release must-pass").
- [ ] **Version 1.41 untested.** `705E141.dat`: accepted only with
      `--untested` (checked on a computer). Install its `705SDB40.dat` on a
      radio, start ShackBox, check stock fallback; then move it to the
      tested list (shackbox_setup.py KNOWN_PACKAGES, site/install/js/ic705.js).
- [ ] **Bench transmit tests:** dummy-load transmit, the SWR trip and the
      transmit watchdog checked on the bench.
- [ ] **Open705's FPGA transmit fault.** `FPGATEST.BIN` (the default
      FPGA) pairs each transmit I sample with the previous Q: on SSB and
      data the opposite sideband is only 14-34 dB down. Transmit on
      any `FPGATEST.BIN` but the pinned one stays refused (TX on Test
      FPGA). Bruce, 2026-12-26: the fixed build (now fixed5, 30cca942...) is pinned in
      its place, in the release tool and in `drivers/tx_guard.h`
      (`firmware/tools/test_fpga_pin.py` holds the two equal), and
      transmits without the question. A new pin needs a new measurement.
- [ ] **FPGATEST.BIN redistribution.** A Quartus-made bitstream of an MIT
      design (only the `altpll` primitive from the vendor): generally
      distributable for Intel/Altera parts; Bruce confirms before the
      release (docs/PROVENANCE.md).
- [ ] **A card made by `shackbox-setup` tried on a real radio**: hook
      install, short press to ShackBox, hold POWER to stock, going back to
      stock with `705E140.dat`.

- [ ] **The SDK's zip** (from v1.0.0-rc.2): `tools/test_sdk.py` passes, the
      radio steps of [cloud/rc2-sdk.md](cloud/rc2-sdk.md) are done, and
      `tools/make_sdk.py`'s zip goes with the release. Its version is `VERSION`
      in that file. Until the radio steps are done its guide says "PC-tested,
      radio check pending".

Settled: the EEPROM backup passed on a real radio (2026-12-16);
`FPGA.BIN` no longer has to be made by the user (Open705's FPGA ships as
`FPGATEST.BIN`, stock's loads from the radio's own flash).

## Version

Pick the version before making anything: the release's tag is
`v<version>` (for example `v0.5.0-beta.2`, the next pre-release after
`v0.5.0-beta.1`), the zip is `ShackBox-<version>.zip`, and the site shows
`<version>` (`site/card/VERSION.txt` and `RELEASE.json`, both written by
`tools/site_card.py`).

## Making the archive

1. `cd firmware && python3 build.py --test` (all host tests, card files).
2. `sh hook/build.sh` and `DIAG=1 sh hook/build.sh` (`hook.bin`,
   `hook_diag.bin`; needs the pinned arm-none-eabi-gcc on the PATH).
3. `python3 tools/make_release.py --version X.Y.Z` with **`--app FILE` for
   every `src/build/apps/*.BIN`** (without them the zip has no apps, and
   nothing refuses it: count them) and `--js8-dict`, `--fpgatest`,
   `--va3bpf` (`site/card/IC-705` has both FPGAs), and **`--splash
   ../site/card/extras/SPLASH.BMP`** (the start picture: rc.2's zip had none,
   issue #110) writes
   `dist/ShackBox-X.Y.Z.zip`: the card files, `IC-705/FPGATEST.BIN`
   (ShackBox's fixed5 FPGA, from `card/`, or `--fpgatest FILE`; refused
   unless it has the pinned SHA-256 `30cca942...20ec`, `release.FPGATEST_SHA256`,
   equal to the firmware's `TXG_RELEASE_FPGA_SHA256`; VA3BPF's original
   `64aeef0a...5f65` ships only as the spare `IC-705/FPGA/VA3BPF.BIN`),
   `shackbox-setup.py`, the tools, the
   Windows launchers (`ShackBox-Setup.bat`, `ShackBox-Update.bat`,
   `ShackBox-EEPROM-Backup.bat`, CRLF) and `README-WINDOWS.txt` (version
   filled in), the guide, the notices and `SHA256SUMS.txt`. It refuses,
   and writes nothing, if any file is Icom's or one of a user's private
   card files, or if FPGATEST.BIN or a Windows file is missing.
4. Unzip it into an empty folder and run
   `python3 shackbox-setup.py --package 705E140.dat --card <folder> --any-folder --dry-run`
   from there. On Windows, also double-click `ShackBox-Setup.bat` once
   (with `--dry-run` from a command prompt).
5. Never put `dist/` in git; never attach a `FPGA.BIN`, a `.dat`, or
   anything from a user's card to a release.

## Publishing (with Bruce's OK), site and release together

1. Upload the zip to a new GitHub release (pre-release) with the tag
   `vX.Y.Z...`, under its own name `ShackBox-X.Y.Z.zip`. The release notes
   say: Transmit starts OFF until the operator turns it on once (then
   remembered over a power-off, Bruce 2026-12-26), Max TX Power 100 %
   default (Bruce 2026-12-24; the user may lower it), the bench rule (Bruce
   at the radio, dummy load or the 50 dB attenuator), the pinned fixed5
   `FPGATEST.BIN` transmits without the TEST FPGA question (any other
   FPGATEST.BIN still refuses transmit), the console password for Wi-Fi
   updates, credit to Open705/VA3BPF, and the SHA-256 of the zip.
2. Fill the site from that very file, from the repository's top level:
   `python3 tools/site_card.py firmware/dist/ShackBox-X.Y.Z.zip --tag vX.Y.Z...`.
   It copies the card files to `site/card/`, writes `SHA256SUMS.txt`,
   `VERSION.txt` and `RELEASE.json` (the Downloads section's version, zip
   size, SHA-256 and links, and each Windows tool's SHA-256). Check
   `RELEASE.json`'s `zip.sha256` against the uploaded file
   (`sha256sum`, `certutil -hashfile ... SHA256`).
3. Run the site's tests: `node tools/site_test/test_site.mjs`,
   `node tools/site_test/test_ideas.mjs`,
   `node tools/site_test/test_release_json.mjs` (it checks that the page
   takes the new `RELEASE.json`), `python3 tools/test_site_card.py`, and
   with real Icom packages on hand
   `node tools/site_test/test_site_real.mjs --zip ShackBox-X.Y.Z.zip 705E140.dat`
   (the web installer's card equals `shackbox-setup`'s).
4. Commit `site/card/` and merge, so the site deploys with the release.
   Open https://shackbox.app/#get and check the version, the SHA-256 lines
   and the zip link.

## Online update (with Bruce's OK; Bruce's key)

The radio's SET > Online Update fetches `https://shackbox.app/update/<channel>/`
(docs/UPDATE_MANIFEST.md). Nothing there is accepted unless the manifest is
signed with the release key, whose secret half is on Bruce's own PC only:
never in the repository, the site, a cloud machine or a chat.

1. Build the release with its number and channel:
   in `firmware/`: `make -C src clean`, then `UPD_SEQ=N UPD_CHANNEL=1 python3 build.py`
   (beta; `UPD_CHANNEL=0` for a release; N one more than the last
   published), then `make_release.py` as above.
2. Lay it out, unsigned, from the repository's top level:
   `cargo build --release -p shackbox-sign`, then
   `python3 tools/site_update.py --seq N --min-seq M --channel beta --notes "one line" firmware/dist/ShackBox-X.Y.Z.zip`
   (M: the oldest release that may update straight to this one). It
   writes `site/update/beta/` with the card files and `MANIFEST.TXT`, and
   refuses a folder already in use: move the old one out first.
3. Sign and check, on Bruce's PC, in one command (Bruce types it; the
   version he types is his "yes, sign this one"):
   `sh tools/sign_update.sh X.Y.Z` (add `release` for the release channel).
   It refuses a manifest that is already signed or is for another version
   or channel, a public key not built into the firmware, and a secret key
   file inside the repository; prints what it signs; signs with
   `shackbox-sign` (the only program that reads the secret); then checks
   it as the radio will (signature, every file's size and SHA-256) and
   leaves the unsigned manifest untouched if anything fails. Keys default
   to ShackBoxKey\ in the Windows user folder (SBX_KEY / SBX_PUB to
   change). From Git Bash it runs itself in WSL. Tests:
   `sh tools/test_sign_update.sh` (throwaway key, never the real one).
   Claude prepares everything up to this command but never runs it: the
   release key can make every ShackBox radio install anything, so a
   person signs each release.
4. (Done by step 3.) By hand, the same check:
   `shackbox-sign verify --pub <the public key file> --dir site/update/beta site/update/beta/MANIFEST.TXT`.
   **Beta builds** (BETA BUILDS ON, folder `site/update/test/`): the same
   steps with `--channel test` and `sh tools/sign_update.sh X.Y.Z test`.
   Only after the full test run, never with transmit code that has not had
   its review and bench check, and signed by Bruce like a release. Numbers
   are one line over all folders. **Lay every release into `test/` too**
   (same number), or radios with BETA BUILDS ON stay on the older beta.
5. **Bring the web installer's card up to the update** (issue #245: it kept
   installing update 5 while update 9 was out), from the repository's top
   level, after the signing:
   `python3 tools/site_card_update.py`.
   It checks the signature with the firmware's public key (it needs no
   secret), copies the update's files to `site/card/`, keeps what an update
   never carries (`BOOT.BIN`, the hook, the spare FPGA, the games, the
   picture), makes the installer's checks, and writes nothing if one fails.
   New FPGA in the update: first put its SHA-256 in `site/install/js/card.js`
   and `test_site.mjs`, and its name in the install page's text. New
   `BOOT.BIN` or hook: that needs a full release (above), not only an update.
   Then `node tools/site_test/test_card_update.mjs` (the site does not
   deploy while the installer's card is older than the released update),
   `test_site.mjs` and `test_release_json.mjs`.
6. Commit `site/update/` and `site/card/` together and merge so the site
   deploys; then on a radio on Wi-Fi: SET > Online Update > CHECK shows the
   new version and its notes, and https://shackbox.app/install/ says the
   same version at its top.
