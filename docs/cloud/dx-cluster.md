# cloud/dx-cluster: DX cluster spots (offline library only)

Branch `cloud/dx-cluster`, 2026-12-22, cloud session. Crate
`crates/dxcluster` and its C interface (`include/shackbox_dxc.h`,
`sbx_dxc_*`, `crates/shackbox-ffi/src/dxc_if.rs`).

Library only. Nothing transmits and there is **no network code**: the
firmware owns the telnet socket; this crate only turns the bytes it reads
into structured events and keeps the recent spots. `no_std`, no
allocation, no floating point. No firmware/, site/ or CLAUDE.md change.

## Line formats handled (`line` module)

One cluster line parses into a `Line`:

- **Spot** — `DX de <spotter>:  <freq_kHz>  <dx>  <comment ...>  [HHMMZ]`.
  The spotter is read up to the `:`; the frequency (kHz, with up to three
  fractional digits) is kept in Hz; the DX call and the free-text comment
  follow; a trailing `HHMMZ` is read as minutes since 00:00 UTC. The mode
  class (CW, phone, FT8, FT4, RTTY, PSK, other digital, or unknown) is read
  from a mode word in the comment — never guessed from the frequency. The
  band index comes from the frequency.
- **WWV** — `WWV de <call> <<hour>> :  SFI=.., A=.., K=.., ...`. SFI, A, K
  and the `<hour>` are read; absent fields are -1.
- **WCY** — `WCY de <call> <<hour>> : K=.. A=.. R=.. SFI=.. ...`. Same plus
  R; `expK=..` and the `SA/GMF/Au` text are ignored (an exact key match, so
  `expK` is not read as `K`).
- **Announcement** — `To ALL de <call>: <text>` (or `To LOCAL de ...`): the
  announcer call and the text.
- **Ignore** — login prompts, menus, welcome banners, user chatter, blank
  lines and anything that does not match the above.

A malformed or truncated line (no colon, a non-numeric frequency, no DX
call, an overflowing frequency, junk bytes) parses to `Ignore` (or, for a
`WWV`/`WCY` line, a `Solar` with whatever fields were readable), never a
panic. The parser works on a single line slice; the C `sbx_dxc_feed`
assembles lines from a raw stream, holding an unfinished trailing line
across calls, and truncates a line longer than 256 bytes rather than
growing.

## Spot store (`store` module)

`SpotStore<N>` is a fixed array of up to `N` spots. The caller passes a
monotonic time in seconds on every `add` (the store reads no clock).

- **Dedup**: a report with the same spotter and DX call and a frequency
  within a tolerance, when the held entry was last seen within the dedup
  window, refreshes that entry (its last-seen time and a count move) instead
  of adding a new one. The same spot after the window is a fresh entry.
- **Age-out**: `prune(now)` (also run at the start of each `add`) drops
  entries last seen more than the maximum age ago (0 = never).
- **Full**: a new spot replaces the oldest entry.
- Entries can be read newest-first.

## Continent and DXCC entity (`prefix` module)

A built-in callsign-prefix table gives a spotted call's continent and ADIF
DXCC entity code. A lookup first takes the part of the call that says where
the station is (`VE3/W1XYZ` → `VE3`, `W1XYZ/KH6` → `KH6`, `/P` `/M` etc.
dropped, `/MM` `/AM` → no entity), then finds the longest table prefix that
starts it (so `KH6` beats `K`, `EA8` beats `EA`).

The table is facts (prefix block → country → continent, ADIF DXCC code),
from the public ARRL DXCC List prefix cross-reference and the ITU prefix
allocation, with the ADIF 3.1.8 entity codes; no file copied
(`docs/PROVENANCE.md`). **Every DXCC code in the table was cross-checked by
a throwaway script against this repo's authoritative ADIF code→name list in
`crates/awards/src/entities.rs`**, so each prefix resolves to the country
its comment names. The table covers the common blocks, not every rare
exception; an unknown prefix resolves to none, a prefix that spans several
entities has DXCC code 0 (continent still given). This is why the crate
does **not** depend on `crates/awards` (nor on `cloud/awards`): it needs
only continent and an entity code from a prefix, and `awards`' own
prefix table is read at run time from an operator-supplied file, while a DX
cluster page wants a continent filter that works with no extra file. The
two tables agree on entity codes by construction (both the ADIF 3.1.8
enumeration).

## Filter (`filter` module)

`Filter` holds band, mode and continent bitmasks. An empty mask means
"any". A spot passes when it matches every non-empty mask. A call that does
not resolve to a continent is dropped only when a continent mask is set (so
an unknown station is never kept by a continent filter and never dropped
when no continent filter is on).

## Needed marks (`worked` module)

`mark(spot, worked)` resolves the DX call to a DXCC entity and asks the
worked list (the `WorkedList` trait, so the crate needs no logbook
dependency; the firmware backs it from `crates/logbook`) whether that
entity/band/mode is worked. It returns `Worked`, `NewSlot` (entity worked,
not this band/mode), `NewEntity` (never worked) or `Unknown` (call not
resolved). `needed(...)` is true for `NewSlot` or `NewEntity`; an unresolved
call is never flagged, so there is no false "needed". `WorkedSet<M>` is a
ready-made fixed worked list (a `band` of 0xFF matches any band, a mode of
`Unknown` matches any mode).

## C interface (`sbx_dxc_*`)

State in caller-lent memory (`sbx_dxc_work_size/_init/_done`, about 12 kB):
the store (64 spots), the worked list (512 triples), the filter and a
256-byte line buffer. `sbx_dxc_feed` parses a stream chunk and returns new
spots stored; `sbx_dxc_feed_line` parses one line; `sbx_dxc_last_kind`,
`_last_solar`, `_last_announce` surface the non-spot lines;
`sbx_dxc_get`/`_get_filtered` read the store newest-first with each spot's
continent, DXCC code and needed mark; `sbx_dxc_set_filter`,
`sbx_dxc_worked_add`/`_clear`, `sbx_dxc_prune`, and the stateless
`sbx_dxc_resolve`/`sbx_dxc_band_of`/`sbx_dxc_band_bit`. Integers and
pointers only.

## Tested

Host, on hand-written streams only (made-up calls; W1BAW is Bruce's own):

- `tests/line.rs` — good spots (freq to Hz, fractional kHz, VHF), spotter
  node suffixes, mode-from-comment, CR/LF and leading-space trim, WWV, WCY
  (R and not confusing `expK`), announcements, a table of prompts/chatter
  and malformed lines all ignored, every prefix of a real line parsed
  without panic, an overflowing frequency rejected.
- `tests/prefix.rs` — continent and entity per continent, longest-prefix
  (EA8 vs EA), European vs Asiatic Russia by call area, unknown prefix is
  none, call splitting (portable, area change, modifiers), maritime/aero
  mobile, bad calls rejected.
- `tests/store.rs` — dedup within the window, same spot after the window is
  new, different spotter/call/freq separate, frequency tolerance, age-out
  (drop and keep), full-store eviction of the oldest, newest-first order,
  clear.
- `tests/filter_needed.rs` — empty filter keeps all, band/mode/continent
  filters, unresolved call excluded only when a continent filter is on,
  combined filter, needed vs worked (Worked/NewSlot/NewEntity/Unknown),
  WorkedSet insert rules.
- `tests/fuzz.rs` — the line parser on 200k random, alphabet-random and
  mutated-seed inputs: no panic, always returns (an endless loop would hang
  the test); each spot is also fed to the store.
- `crates/shackbox-ffi/c/test_dxc.c` — the C interface end to end: lend
  memory, feed a split stream (a line held across feeds), dedup refresh,
  newest-first read with continent/entity/needed, mark an entity worked and
  see the spot flip to Worked, continent and band+mode filters, a WWV line
  read back, stateless resolve, a garbage line, clear and done.

Checks run (2026-12-22): `cargo test --workspace --release` (dxcluster: 36
tests pass), `cargo clippy --workspace --all-targets -- -D warnings`
(clean), `cargo build --release -p shackbox-ffi --target armv7a-none-eabihf`
(builds), and the C tests (`make -C crates/shackbox-ffi/c`, `test_dxc`
passes).

## Not done

- No firmware page: the DX cluster screen (a list with the filter, solar
  panel and needed highlight), the telnet client that feeds `sbx_dxc_feed`,
  and the worked list built from the logbook are the firmware's, on the
  laptop, not in this branch.
- The prefix table is the common blocks, not every DXCC exception; rare or
  one-off prefixes resolve to none (no continent, not needed). It is not
  re-derived from a live ARRL download; extend it from the public list as
  needed.
- Not tested against a real cluster feed (only hand-written lines), and not
  on a radio.
