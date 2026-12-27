# Job 18 — Winlink over packet

Branch `cloud/rc1-18-winlink-packet`, from `cloud/b4-rc-next`. Winlink
mail over the AX.25 connected mode that already exists (the one the BBS
and the packet TERM connection use), a third route on the WINLINK page
beside TELNET and ARDOP. The paid VARA speeds are not a packet thing and
stay out. No settings byte: the packet gateway and the saved route live
in Winlink's own file, `WINLINK.TXT`.

## What is built

All PC-tested; the cloud cannot do the ARM build or touch a radio.

1. **A raw byte stream over the AX.25 connected mode** —
   `firmware/src/app/pkt_link.{h,c}`. A new link owner `PKT_DATA` beside
   `PKT_AUTO` (the BBS) and `PKT_HAND` (the TERM connection): the
   operator's own OUTGOING connection to a packet RMS gateway, carrying
   raw bytes (Winlink's B2F) both ways.
   - `pkt_link_data_attach/detach` take/return two `PKT_DATA_RING`
     (2048-byte) rings from the heap; `pkt_link_data_connect(peer)` asks
     the aprs task to `sbx_ax25_connect` to the gateway;
     `pkt_link_data_read/write`, `pkt_link_data_link(&idle)` and
     `pkt_link_data_bye`.
   - The bytes move only in the aprs task (`data_move`, the library's one
     caller), between the rings and `sbx_ax25_send/read`. Attach/detach
     and read/write are the Winlink remote task's, serialised there; the
     pipe pointer is freed safely with the ardop `pipe_using`/`free_later`
     pattern.
   - One owner at a time: `PKT_DATA` is refused while the BBS has the link
     (AUTO or TERM), and the BBS/TERM are refused while `PKT_DATA` has it.
   - **Transmit untouched.** It keys through the very same path as the BBS
     and the TERM connection — `gen_tx`, `TXG_SRC_BBS`, the `pkt_mode`
     modulator, `GEN_TX_BENCH_BBS`. `drivers/tx_guard.*`, the keying, the
     watchdog, the SWR/PA/heat/battery protections and the band plans are
     not changed. `tools/test_tx_paths.py` is unchanged. The connection
     starts only by the operator's CONNECT on the page; power-on starts
     nothing.

2. **The PACKET route in the Winlink session machine** —
   `firmware/src/apps/winlink/wl_run.{h,c}`. `WL_ROUTE_PACKET` runs the
   B2F session over `pkt_link_data_*` exactly as the ARDOP route runs it
   over `ardop_data_*` (the two link states line up — WAIT/UP/ENDED =
   0/1/2 — asserted with `_Static_assert`). `job_connect` attaches the
   packet stream and waits for the operator's CONNECT; `session_turn`
   reads/writes it through a small `ota_*` dispatch; `session_end`
   detaches it and the page ends the link (`want_disc`). B2F's bytes are
   never dropped when the stream takes only part. `wl_run` also reads
   `WINLINK.TXT`'s `PACKET_GW` and `ROUTE` at page load into `wl_status`
   (the KEY in the same file is parsed but never kept, shown or logged
   here; `wlgw_run` owns the key).

3. **`PACKET_GW` and `ROUTE` in `WINLINK.TXT`** —
   `firmware/src/apps/winlink/wl_cfg.{h,c}`. `PACKET_GW=` is the packet
   RMS gateway (`CALL` or `CALL-SSID`, upper-cased, validated); `ROUTE=`
   keeps only `PACKET` (TELNET and ARDOP stay in the settings file, so a
   missing or other value means "use the settings file"). Round-trips
   through `wl_cfg_format`/`wl_cfg_parse`. No settings byte (job 18); jobs
   17–22 all use card files, so there is no `pad_j18` and `SETTINGS_MAP.md`
   needs no change.

4. **The Winlink page offers the route** —
   `firmware/src/apps/winlink/wl_ui.c`. The ROUTE key cycles
   TELNET → ARDOP → PACKET. For PACKET, CONNECT calls `wl_ask_connect` +
   `pkt_link_data_connect`; DISCONNECT and the end of the mail call
   `pkt_link_data_bye`. The packet gateway defaults from `WINLINK.TXT`
   (shown in the status line) with a typed RAM override (new field
   `F_PGW`); `ROUTE=PACKET` selects the route when the page opens.
   `dig_cfg2` keeps only TELNET/ARDOP, so its route byte range is
   unchanged (the `wl_ui` static assert is relaxed to `<=`). New on-screen
   words `WL_ROUTE_PACKET` and `WL_PGW_LINE` in English and Japanese
   (`tools/lang.py gen`).

## Test results (host, with the shackbox-modes PC build)

| test | checks | failed |
|---|---|---|
| `test_pkt_link` (adds `by_hand_data`: connect, UA, bytes both ways, DISC/UA, detach, the locks) | 782 | 0 |
| `test_wl_run` (adds a full PACKET session: connect timeout, ended-before-up, a whole exchange with the password never travelling; and `packet_cfg`: WINLINK.TXT read) | 265 | 0 |
| `test_wl_text` (adds `PACKET_GW`/`ROUTE` parse, format round-trip, `wl_packet_gw_ok`) | 843 | 0 |
| `test_wlgw_run` (the wl_cfg struct grew) | 183 | 0 |
| `tools/lang.py gen --check` | 1 | 0 |
| `tools/test_lang.py` | 2567 | 0 |

`wl_ui.c` compiles clean (no errors or new warnings) against the
simulator include paths (`-Isim/include -Ithird_party/lvgl ...`); it is
not otherwise run here (no sim run, no radio in the cloud).

Built each test by hand with the host library
(`target/release/libshackbox_modes.a`, `cargo build -p shackbox-ffi
--release`) and the firmware host-test flags; `mkfs.vfat` (dosfstools) is
needed for the `test_wl_run` card image.

## What is not done / what the merge needs

- **The ARM build.** The cloud cannot build for the radio. The merge
  (laptop) runs `python3 build.py`, the full host tests
  (`make -C firmware/src test`) and `tools/stack_depth.py` / RAM-margin
  checks. The two 2048-byte rings come from the heap only while a packet
  Winlink session runs; nothing new is a large buffer on a stack
  (`data_move` uses a 64-byte scratch).
- **The Makefile** now links `apps/winlink/wl_cfg.c` into `test_wl_run`
  (wl_run calls it).

## What must be seen on the radio (a separate safety review, bench)

The PACKET route transmits, so it is **bench-locked** and radio-untested,
exactly like the BBS and the packet TERM connection:

- It is refused today (`GEN_TX_BENCH_BBS` is 0); `gen_tx unlock bbs` on
  the USB console unlocks it for a bench check (not saved), as for the BBS.
- Bruce at the bench, Transmit ON, a real packet RMS gateway (or a second
  TNC standing in), dummy load or antenna where packet is allowed: a whole
  Winlink session over 1200-baud packet — connect, log in (the password
  only as its MD5 answer, never on the air), send the outbox, receive mail,
  DISC — and the BBS/packet-TERM/Winlink-packet owners never fighting over
  the one link.
- The on-radio UI (the ROUTE cycle to PACKET, the packet-gateway keyboard,
  the status line, and `ROUTE=PACKET` opening on the packet route) needs a
  look on the radio or in the simulator; it was only compile-checked here.
- Persisting a packet gateway typed on the radio is left to editing
  `WINLINK.TXT` (like the KEY); an on-radio save could come later.
