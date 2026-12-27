# RC1 job 01 — Memory channels: shift, tone/squelch, FM-N

Branch `cloud/rc1-01-memory-ch` from `cloud/b4-rc-next`. Built by a cloud
session (no radio): host tests and the simulator only.

## What the job asked

> Repeater shift, tone and squelch codes used when a normal memory channel
> is recalled (`app/memory.h`; the CHIRP import already saves them in
> MEMEXT.CSV, code plug channels already set them), saved when a channel is
> stored, shown in the list, exported again.

## What was already there

- `MEMEXT.CSV` is the CHIRP import's side table (`crates/chirp`,
  `firmware/src/app/chirp_file.c`, `firmware/docs/CHIRP.md`): per channel a
  line `CH,FREQUENCY,DUPLEX,OFFSET,TXSQ,RXSQ,SKIP,NARROW,TX,COMMENT`, a
  line counting only when its CH and FREQUENCY match `MEMORY.CSV`. The
  import wrote it; nothing read it back, and a recall set only frequency
  and mode (`struct mem_ch` held hz, mode, name).
- The repeater shift (`drivers/duplex.c`, `duplex_set/_offset`), the CTCSS/
  DCS tone and squelch (`drivers/tone_sql.c`, `radio_tone`) and the FM-N
  filter already exist and are applied by code plug channels and the func
  keys. Only the normal memory channel did not carry or use them.

## What was built

- `struct mem_ch` (`app/memory.h`) grew the extras a recall applies and a
  store captures: `dup` (MEM_DUP_SIMPLEX/MINUS/PLUS), `offset` (Hz),
  `tmode` (TONE_OFF/TONE/TSQL/DTCS), `ctcss` (index), `dcs`/`dcs_inv`,
  `narrow`, and `ext_keep` (a MEMEXT line was loaded for this channel).
  `MEMORY.CSV` is unchanged (still `CH,FREQUENCY,MODE,NAME`, every build
  reads it); the extras live only in `MEMEXT.CSV`.
- `memory.c`:
  - `memory_ext_parse_line` / `memory_ext_format_line` read and write one
    `MEMEXT.CSV` line, byte-compatible with the CHIRP import's (the CTCSS/
    DCS tables are `drivers/tone_sql.c`'s). TXSQ/RXSQ map to our one
    combined tone mode: a CTCSS tone sent → TONE, sent and wanted back →
    TSQL, a DCS code → DTCS. A `split`/`off` duplex is kept (ext_keep) but
    adds no shift on this radio (the IC-705 has no split memory shift).
  - `memory_load` now also reads `MEMEXT.CSV` and merges each matching
    line into its channel (`memext_load`).
  - `save` now rewrites `MEMEXT.CSV` beside `MEMORY.CSV` (`memext_save`),
    keeping a channel's own line verbatim — its SKIP, receive-only mark
    and COMMENT, the import's — while the channel has not been re-stored
    (`ext_keep`); a re-stored channel gets a fresh line from the radio
    (its comment dropped, deliberately, since it was reprogrammed); a
    channel with no extra is left out.
  - `memory_reload_ext` re-reads `MEMEXT.CSV` into the channels; the CHIRP
    import (`chirp_file.c` apply) calls it after it writes the file, so the
    imported extras are in RAM with `ext_keep` and a later save keeps them
    instead of wiping the file.
- `memory_ui.c` (the MEMORY page):
  - a recall (tune) applies the shift, tone/squelch and FM-N — on FM and
    the digital voice modes, the way the operator would set them by hand:
    receive side and settings only, never keying (`apply_extras`).
  - WRITE captures the radio's shift, tone/squelch and FM-N
    (`capture_extras`), `ext_keep` cleared so a fresh line is written.
  - the list shows a short tag per channel: `-`, `+`, `T`, `TSQL`, `DCS`,
    `N`.

## Transmit safety

Nothing here keys the radio or changes `drivers/tx_guard.*`, `radio.c`'s
keying, the watchdog, the time-out, the SWR or the band plans. A recall
sets the operator's own shift/tone/filter (the same setters the func keys
and the tone page use); `tx_guard` still decides at every key-up, and it
judges the transmit frequency the shift gives. `tools/test_tx_paths.py`
passes with its meaning unchanged (its CHIRP-apply allowed-call set now
lists `memory_reload_ext`, a card re-read that touches no transmit,
tuning or setting).

## Settings bytes

None. Job 01 uses no `pad_j01` byte; the extras are a card file
(`MEMEXT.CSV`). `firmware/docs/SETTINGS_MAP.md` updated to say so.

## Tests

Run in this cloud (host `gcc`):

- `test_memory` `test_ext` (new): `memory_ext_format_line` exact strings
  for DUP-/TSQL/FM-N, TONE-only, DTCS/DUP+; `memory_ext_parse_line` of
  CHIRP-style lines (with SKIP/COMMENT), DCS, split/off (kept, no shift),
  header/comment (skipped), bad lines (wrong field count, unknown duplex,
  a tone not in the table, a bad DCS); format→parse round-trip. **Passes**
  (the other non-card tests in `test_memory` — `test_parse`,
  `test_upgrade`, `test_fields`, `test_round_trip` — pass too).
- `test_chirp_csv`: **1466 checks, 0 failed** (now links `drivers/tone_sql.c`).
- `test_page_mem`: **615 checks, 0 failed**.
- `test_tx_paths.py`: **81021 checks, 0 failed**.
- `test_settings_bytes.py`: **300 checks, 0 failed**.
- `test_mpad` and `test_chirp_file` compile and link with
  `drivers/tone_sql.c` added; their non-card parts run.

Could not run here (no `mkfs.vfat`/`dosfstools` in this cloud; the proxy
blocks `apt`): the FAT-card parts of `test_memory` (`test_card`,
`test_card_config`, and the new **`test_card_ext`**), `test_mpad` and
`test_chirp_file`. `test_card_ext` (added) covers: a channel stored with a
shift/tone/FM-N written to `MEMEXT.CSV` and read back with `ext_keep`; a
CHIRP-style line with a SKIP and COMMENT kept verbatim when a different
channel is stored; the line dropped when the channel is re-stored with no
extra. **These must be run at the merge** (`make -C firmware/src test`,
which has `mkfs.vfat`).

## What the merge needs

1. `make -C firmware/src test` on the laptop (has `mkfs.vfat`): confirm
   `test_memory` (incl. `test_card_ext`), `test_mpad`, `test_chirp_file`
   pass, and the whole suite is green.
2. The ARM build (the cloud cannot do it): RAM margin and stack depth.
   Notes for it:
   - `chans[MEM_N]` grew ~12 bytes/channel (~1.2 KB more `.bss`).
   - `memext_save` takes a transient heap buffer `struct ext_job`
     (~26 KB: two `EXT_MAX` 11352-byte buffers, a channel snapshot and the
     index), guarded by `heap_room`; freed at once. `memext_load` /
     `memory_reload_ext` take a transient `EXT_MAX+1` buffer. No large
     buffer on a stack.

## What must be seen on the radio

- Store a repeater channel (DUP-, a tone, FM-N) with WRITE; power-off and
  on; recall it: the shift, tone and width come back, the list shows the
  tag. Key up (Bruce, at the bench): it transmits on the shifted frequency
  with the tone, through `tx_guard` as any key-up. A simplex/no-tone
  channel recalled clears them.
- Import a `CHIRP.CSV` with offsets and tones: the channels recall with
  their shift/tone; a later WRITE/CLEAR on an untouched channel keeps the
  imported `MEMEXT.CSV` comments/skip; re-storing a channel rewrites its
  line.
- The MEMORY page's new per-row tag does not overflow the row at either
  language width (the simulator/UI self-test).

## Not done (boundaries, deliberate)

- CHIRP **EXPORT** (`CHIRP.CSV`) still writes blank Duplex/Tone columns;
  the extras are in `MEMEXT.CSV`. Carrying them into CHIRP's own columns on
  export is a follow-up (noted in `firmware/docs/CHIRP.md`).
- Split/off memory channels keep their `MEMEXT.CSV` line but add no shift
  on recall (the IC-705 has no split memory shift here).
- The receive-only mark stays a note, not a lock (as before); `tx_guard`
  refuses out-of-band anyway.
