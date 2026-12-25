# cloud/b4-net-voice: NET VOICE

Branch `cloud/b4-net-voice`, based on `origin/cloud/b4-rc` (the beta.4
release candidate). No radio in this session: **not tried on a radio.** ARM
was not built here (no `arm-none-eabi-gcc`); that check did not run.

## What it does

**MENU > DIGITAL > NET VOICE** (Digital voice section): one easy place to
pick a voice network and a room, listen, and see who is talking. It is a
front door over ShackBox's own engines — the DV GW hotspot (`app/hotspot.c`,
receive-only link) and Network Terminal (`app/nt.c`, talk) — and adds **no
network of its own**, opens no socket, and has **no transmit key**. Design,
name, icon, screen and code are our own; the "QSO One" app it was inspired
by is not copied and not connected to. See `docs/NET_VOICE.md` and the
`docs/MANUAL.md` "NET VOICE" section.

- Eight network tiles: D-STAR, DMR, YSF, M17 (carried by the hotspot),
  then P25, NXDN, AllStar, EchoLink. Each shows its readiness: ready, or
  what is missing in plain words (Wi-Fi / your callsign / your DMR ID), or
  "not built yet" (dimmed; a touch says so). P25/NXDN turn ready by a caps
  bit when `cloud/b4-net-nxdn-p25` lands — no change here. AllStar/EchoLink
  are tiles only (their terms are open); they connect to nothing.
- FAVORITES in their own card file `\SHACKBOX\CONFIG\NETVOICE.TXT`
  (`NET;LABEL;HOST;ROOM`; comments and bad lines skipped, never a crash),
  plus RECENT (RAM). Touch a room to link and listen; **Save room** adds
  the linked room to favorites.
- The status line: Not linked / linked / Listening / Talking, with the
  room. The last call heard is shown; a touch opens that station's info
  page (`stn_open_call`, issue #130 — no lookup of our own).
- LISTEN/STOP reuses the hotspot's receive-only link; **nothing keys the
  radio**. TALK shows Network Terminal's lock state and how to unlock it on
  the USB console — it never unlocks it and never transmits.
- First-use help on the page: set your callsign (SET > My Station) and turn
  Wi-Fi on (SET > WLAN Set); DMR also needs your DMR ID.

## Screens (PC simulator)

`docs/cloud/b4-net-voice-page.png` — the page with no Wi-Fi/call set: the
eight tiles (D-STAR/DMR/YSF/M17 "Wi-Fi", P25/NXDN "not yet",
AllStar/EchoLink dimmed), "Not linked", LISTEN / Save room / TALK, and the
first-use help line. Reproduce:

```
make -C firmware/src sim SDL=0
printf 'ui open NET VOICE\nwait 1500\nui page\nshot nv.png\n' > s.txt
firmware/src/build/sim/shackbox-sim -v -o . s.txt
```

The "ready + linked + rooms" states need Wi-Fi joined and a callsign set,
which the PC simulator does not drive, so they are not shown here; the
readiness, favorites and recent logic behind them is covered by
`test_net_voice` (below).

## Files

| File | What |
|---|---|
| `app/net_voice.c` / `.h` | pure core: networks, readiness, favorites parser/writer, recent list |
| `app/net_voice_ui.c` / `.h` | the LVGL page over the core, hotspot, Network Terminal, the card file |
| `tests/test_net_voice.c` | the core's host test |
| `fs/sd_paths.{h,c}` | `SDF_NETVOICE` = `NETVOICE.TXT` in `\SHACKBOX\CONFIG` |
| `ui/lang/en.txt`, `ja.txt` | the page's text, English and Japanese |
| menu wiring | `menu_nav.{h,c}` (P_NETVOICE, tile, name), `menu_ui.c` (icon, dispatch) |

## Kit calls and settings added

- **No app-kit calls added** (this is an APP.BIN page over the existing
  hotspot/Network Terminal, not a card app on the kit).
- **No new settings bytes** (`test_settings_bytes` passes). It reuses the
  hotspot's existing `hsx_net`, `hsx_host`, `hsx_tg` and `ft8_call` /
  `dmr_id`, and keeps its favorites in its own card file.
- One new SD file name: `SDF_NETVOICE` (`NETVOICE.TXT`).

## Tests and checks

Ran and passed in this session:

- `test_net_voice` — **109 checks, 0 failed** (names, readiness matrix,
  favorites parse/round-trip with bad lines, add/remove, recent).
- `tools/test_sim_all_pages.py` — **1377 checks, 0 failed**: NET VOICE
  opens, renders non-blank, and EXIT reaches the radio screen; no page
  broken.
- `tools/test_menu_tiles.py` — **619, 0**: NET VOICE has its own icon,
  shared with no other tile, in the Digital voice section.
- `tools/test_lang.py` — **13204, 0**; `tools/test_lang_font.py` — **110,
  0**; `tools/lang.py gen --check` — **0 failed** (English and Japanese
  valid; `str_id.h`/`str_en.c` regenerated).
- `tools/test_sd_paths.py` — **229, 0**; `tools/test_settings_bytes.py` —
  **205, 0**; `tools/test_stack_depth.py` — **151, 0**.
- `tools/test_tx_paths.py` — **64595, 0**: **no transmit path added**;
  tx_guard stays as strict.
- The PC simulator builds with `make -C firmware/src sim SDL=0`
  (`shackbox-sim`); the page compiles and renders.

Did **not** run (said plainly so no one reads a miss as a pass):

- **The ARM build** (`python3 firmware/build.py`): `arm-none-eabi-gcc` is
  not in this environment. ARM RAM, code size and stack were not measured.
- `cargo test --workspace`, clippy, `cargo fmt --check`: this change is
  C-only (no Rust crate touched), so the Rust workspace is unchanged from
  base; not re-run here.
- The full `make -C firmware/src test` has **pre-existing, environmental
  failures** in this sandbox unrelated to NET VOICE: the card/filesystem
  tests (`test_fat`, `test_transfer`, `test_sd_layout`, and several
  "stopped status 1") fail because `mkfs.vfat` (dosfstools) is not
  installed here, and `test_menu_nav` lines 178/181 fail on the **base
  branch too** (stale CODE PLUG tile-position assertions from other work,
  confirmed by running the base files: 2 failed). NET VOICE's own change
  adds **zero** new failures: `test_menu_nav`'s `MENU_DIGI_N` check was
  updated 61→62 for the added mode, and no card test touches our files.

## To test it on the radio

1. Build beta.4 with NET VOICE (ARM), load the card.
2. MENU > DIGITAL (Digital voice section) > **NET VOICE**: the page opens,
   eight tiles, the return key fully on screen, in English and Japanese
   (SET > Display language); check every tile's label fits.
3. With no callsign and Wi-Fi off: the built tiles show "Wi-Fi"; the
   first-use help shows; tapping a built tile says it needs Wi-Fi / a call.
4. Set your callsign (SET > My Station) and join Wi-Fi (SET > WLAN Set):
   the four hotspot tiles go bright; DMR still shows it needs a DMR ID
   until one is set.
5. Put a `\SHACKBOX\CONFIG\NETVOICE.TXT` with a couple of rooms (and a `#`
   comment and a bad line): the good rooms appear under the chosen network,
   the bad line is ignored, no crash. An empty/missing file: no rooms, the
   "no saved rooms" help; a damaged/huge file: a plain message, no crash.
6. Touch a room: it links (receive only) like DV GW's LINK; the status line
   shows linked/Listening and the room; **Save room** adds a linked room to
   the file; it appears under RECENT next time.
7. Key a station on the linked network from another radio: its call shows
   on the "Heard" line; touch it to open the station page.
8. **Transmit is never keyed by this page.** Confirm the mic PTT behaves as
   on DV GW (nothing on the air from NET VOICE); TALK only shows the
   Network Terminal lock and how to unlock it on the USB console.
9. P25/NXDN once `cloud/b4-net-nxdn-p25` is merged: those tiles should go
   from "not yet" to ready with no change to NET VOICE.
