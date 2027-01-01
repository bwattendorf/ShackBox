# D-STAR DR mode (MENU > DV > DR)

Stock's DR screen, as far as this radio can do it: pick where you call
FROM (simplex, or a repeater near you) and who you call (TO), and the
D-STAR transmitter puts that route in its radio header. PC-tested only:
nothing here has run on a radio yet.

## The page

    FROM  N0RPT  B
    > DIRECT (simplex)
      Club 2m          N0RPT  B 145.2500 -0.600  12 km
      ...                                         (RPT.CSV's DV repeaters)
    [USE]  TO [CQ] [GW CQ] [CALL] [LINK] [UNLINK] [ECHO] [INFO]
    UR CQCQCQ     R1 N0RPT  B   R2 N0RPT  G
    RX  K1ABC  via N0RPT  B                       (last D-STAR call heard)
    TX: Transmit OFF (SET > Function > Transmit)

- **FROM**: DIRECT, or a DV repeater of RPT.CSV (nearest first with a
  GPS fix). A touch or MULTI picks a row; USE (or a second touch) takes it:
  R1 and R2 are set, UR goes to CQCQCQ, and the receiver is tuned to the
  repeater's output in DV.
- **TO**: CQ (local CQ), GW CQ (gateway CQ to the repeater picked in the
  list: "/" + its call + module), CALL (callsign routing; the keyboard
  offers the last D-STAR caller heard), LINK (a reflector typed as
  `REF001C`), UNLINK, ECHO, INFO (the gateway commands in UR position 8).
  Every route is built by the library (shackbox-modes `sbx_dstar_route`)
  and kept as MENU > DV > CS's UR/R1/R2, so CS shows (and can change) it.
- **RX**: the newest D-STAR call in the RX HISTORY and the repeater it
  came through.

## The list: `\SHACKBOX\CONFIG\RPT.CSV`

The same file as MENU > DV > DV MEMORY (docs/card.md has its columns): you
write it on a PC; no repeater database ships. Its DV repeaters are the
FROM list, nearest first with a GPS fix, otherwise in the file's order;
FM ones are left out. The page asks for the file again when it opens.

## Transmit

The page itself keys nothing. D-STAR is keyed by the PTT exactly as
before: radio.c `tx_poll` -> `tx_guard_may_key`, so Transmit OFF refuses
first, the Max TX Power ceiling, the SWR trip and the time-out timer all hold.
What changed:

- the header carries the saved route (`modes/dstar.c dstar_tx_start`,
  built by the library's `sbx_dstar_header`) instead of always CQCQCQ /
  DIRECT / DIRECT;
- the radio has **no duplex transmit** (it transmits on the frequency it
  receives), so a call through a repeater is refused before keying
  (`menu_ui_tx_missing` -> `dr_tx_block`) unless the DR page chose that
  repeater, RPT.CSV gives it no offset (a simplex hotspot), and the
  radio is on its frequency. A repeater not picked (or typed on MENU >
  CS and not in RPT.CSV) is refused with the fix: "TX: R1 not picked on
  DR: pick it in DR's list (USE), or DIRECT" (#109 A7). A repeater with
  an input offset is refused
  ("duplex transmit not built yet"), as is one set on MENU > DV > CS by hand
  (its offset unknown) and a route the library will not make a header
  of. Simplex calls go as before. The check is for the source that
  keys (radio.c passes it to `radio_tx_check`): the built-in hotspot's
  D-STAR calls to the handheld carry the hotspot's own header (RPT1/RPT2
  its call, B and G: `app/hs_air.c`), never this route, so the route is
  not asked of `TXG_SRC_HOTSPOT` (`hs_air_own_header`, #109 A6); MY CALL,
  Transmit, the bench lock and all of tx_guard still apply to it.

Tests: `tests/test_dr.c` (the fields, the refusal) and `tools/test_tx_paths.py` (the DR files name no transmit
entry point; the header and the refusal are wired; Transmit OFF comes
first).

## Not done

- Duplex (repeater input) transmit: a radio change (transmit on another
  frequency than the receiver, with the band plan checked on the
  transmit frequency), to be built and bench-checked first.
- The library's own repeater-list reader (`sbx_dstar_list_*`, Icom-style
  CSV by column names) is not used: it would read a second file, and its
  code costs flash and stack; RPT.CSV is read by the firmware's reader
  already there. The "RX>CS" reply route from the header (the library's
  `sbx_dstar_reply`) is not on the page yet.
- Checked on a radio: the header bytes on air (another D-STAR radio or a
  hotspot shows UR/R1/R2), a real repeater's response, the list from a
  real RPT.CSV.
