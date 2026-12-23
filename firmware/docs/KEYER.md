# CW keyer memories (MENU > DIGITAL > KEYER)

Eight CW messages, M1..M8, with contest fields filled in from the
contact, for a contest or Field Day run. PC-tested only: nothing here has
run on a radio yet. SEND keys CW through the per-element keyer (docs/HF_TX.md),
bench-checked only with Bruce, into a dummy load (see Transmit).

## The page

    > M1  CQ TEST N0CALL TEST
      M2  K1ABC 599 001
      ...
    [CALL K1ABC] [NR 001] [RST 599] [CUT off] [SEND]  [LOAD] [SAVE]
    TX: Transmit OFF (SET > Function > Transmit)
    KEYER.TXT: 8 memories read, 0 lines skipped

Each row is the memory as it would be sent now; one that cannot be made
says why (an empty field, a character CW cannot send). A touch or MULTI
picks a memory. CALL (their call) and NR (the serial number) are typed;
RST steps 599, 579, 559, 339; CUT steps off, `0=T 9=N`, all (1..9, 0 as
A U V 4 E 6 B D N T). MYCALL is SET > My Station's FT8 call (or the
D-STAR call), GRID its grid; EXCH, NAME, CLASS and SECT are not on the
page yet, so a memory with them says "a field it needs is empty".

## MACRO: the text macros

MACRO switches the eight rows between the keyer memories (M1..M8) and
the shared CW text macros (F1..F8: shackbox-modes' `sbx_macro_*`, the
same set the RTTY and PSK pages' TX line offers; `app/macro_set.h`). The
shipped set is CQ, REPLY and 73; their tokens come from the station (SET
> My call or the FT8 call, the grid, the GPS's UTC) and this page's CALL,
RST and NR. A row shows why a macro cannot be sent now (REPLY needs a
name and QTH, which are not set anywhere yet). SEND sends the selected
macro's text through `kmem_send(KMEM_SEND_TEXT, ...)`: the same one way
out as a memory (Transmit OFF first, then `cw_key_send`, tx_guard).
The macros' memory (about 6.8 KB) is lent from the heap while the page is
open; MACROS.TXT on the card is not read yet. MEM goes back to the
memories.

## The file: `\SHACKBOX\CONFIG\KEYER.TXT`

One memory a line, written on a PC:

    # my contest memories
    1=CQ TEST {MYCALL} TEST
    2={CALL} {RST} {NR}
    3=TU {MYCALL}

`N=` (1..8) then the text, up to 63 characters, with the fields
`{MYCALL} {CALL} {RST} {NR} {EXCH} {NAME} {CLASS} {SECT} {GRID}`. `#`
lines and blank lines are skipped; a memory not in the file keeps the
library's contest default. Read when the page opens and by LOAD; SAVE
writes all eight out (a start for your own file). The text is checked by
the library (shackbox-modes `sbx_kmem_set`): a line it refuses is counted
as skipped.

## Transmit

SEND makes the message and hands it to CW's one way out,
`cw_key_send()` (`src/drivers/cw_key.c`, docs/HF_TX.md: CW keyed per
element through the SHARC), at SET's KEY SPEED in the radio's mode.
Transmit OFF refuses first (in `kmem_send()`, and again in
`cw_key_send()`); outside CW and CW-R it is "no transmit in this mode";
a KEY SPEED outside 6..48 WPM ("TX refused: KEY SPEED outside 6..48
WPM") or a message still going out ("TX refused: a message is still
going out") is refused, each with its own reason. A message (a memory
filled in, or a CW text macro of up to 160 characters) may be up to 255
characters, what the library's keyer queues (`CW_KEY_TEXT`); longer is
refused as "too long: 255 characters at most" (#109 A3; it was 95, and
longer ones were refused as if KEY SPEED were wrong). CW's key-down
limit (TXG_SRC_CW, 60 s: about 120 characters at 20 WPM) still ends a
longer message on the air. Otherwise the transmission is asked for by
`radio_tx_ask(CW_KEY_ASK_S, TXG_SRC_CW)` and nothing else, so the
Transmit switch, the band plan, the Max TX Power ceiling, the SWR trip,
the time-out timer, CW's key-down limit and the automatic-transmit
watchdog all hold; the note says "M1: sending at 20 WPM", or tx_guard's
own note says why it refused.

`kmem_send()` (`src/app/kmem.c`) is the only way a memory can go out.
`tools/test_tx_paths.py` checks it: the keyer's files name no transmit
entry point outside `kmem_send()`, Transmit OFF refuses there first,
its one way out is `cw_key_send()` (which checks Transmit first and asks
only `radio_tx_ask(CW_KEY_ASK_S, TXG_SRC_CW)`), only `kmem_send()` calls
`cw_key_send()`, and nothing else calls `kmem_send()`.
`tests/test_kmem.c` runs it with `cw_key.c` itself: Transmit OFF asks
nothing and queues nothing; outside CW nothing is asked; in CW the text
is queued and exactly one `radio_tx_ask(30, TXG_SRC_CW)` is made; a
second SEND while the first waits, or a speed out of range, asks nothing.

## Not done

- The bench check of SEND on the air (docs/HF_TX.md's CW list), with
  Bruce, into a dummy load at 1% power.
- Editing a memory on the radio (the on-screen keyboard has no braces
  and takes 16 characters): edit KEYER.TXT on a PC.
- EXCH, NAME, CLASS, SECT on the page; NR counting up after a QSO (with
  the contest page's log).
