# site/card/: the release's card files for the web installer

Empty on purpose until a release is published. The web installer
(`site/install/index.html`) fetches ShackBox's own card files from here, checks
them against `SHA256SUMS.txt`, and makes the card with them. Until they are
here, the page says it has no release files and points to the release zip
and `shackbox-setup`.

To fill it from a release zip made by `firmware/tools/make_release.py`:

    python3 tools/site_card.py firmware/dist/ShackBox-<version>.zip

That copies `IC-705/BOOT.BIN`, `APP.BIN`, `DSPPROG.BIN`, `WORLD.MAP` (and
`SPLASH.BMP` if the release has one) and `tools/hook/hook.bin`, each checked
against the zip's own SHA256SUMS.txt and through `firmware/tools/release.py`'s
refusals, and writes `SHA256SUMS.txt` and `VERSION.txt` here. Commit them
with the release.

It also writes `RELEASE.json`, which fills the home page's Downloads section
(`site/assets/home.js`): the version, the git tag (`--tag`, default
`v<version>`), the zip's name, size and SHA-256 with its GitHub Releases
links, and the SHA-256 of each Windows tool and launcher in the zip
(`ShackBox-Setup.bat`, `shackbox-setup.py`, `ShackBox-Update.bat`,
`tools/ic705_update.py`, `ShackBox-EEPROM-Backup.bat`,
`tools/eeprom_backup.py`, `README-WINDOWS.txt`). Run it on the very zip you
upload to the release, under its own name `ShackBox-<version>.zip`: the
SHA-256 on the page is that file's. Until `RELEASE.json` is here the page
shows "filled in at release" in place of the version and checksums, and the
zip button points to the Releases page.

`IC-705/FPGATEST.BIN` is Open705's FPGA (VA3BPF, MIT; Open705 v0.3.0, commit
`5c13e93`), the radio's default FPGA. It is pinned by SHA-256
(`64aeef0a5acb592c26932a5cd38c5859d08ac113ad4afdc9a50e7f5200005f65`) in
`site_card.py` and `site/install/js/card.js`: `site_card.py` takes it from
`--fpgatest FILE`, else the zip, else keeps the one already here, and refuses
any other. The page refuses a release whose FPGATEST.BIN is not the pinned one.

**Never put an Icom file here** (`705E140.dat`, Icom's `FPGA.BIN`, `705SDB40.dat`,
anything made from Icom's firmware): users make those from their own copy, in
their own browser. `site_card.py` refuses them.
