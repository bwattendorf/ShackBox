# Transverters (#158)

Status: **the list and the sums are built and PC-tested** (`src/app/xvert.c`,
`test_xvert`). The radio does not use them yet.

The idea, the file format and the two QO-100 examples are Jose EA5SW's, from
the QO-100 app sent to us, used under the MIT licence with thanks. The code is
ours.

## Differences from the app

- A transverter with one band for both directions (23 cm on 2 m, say) works
  too, without SPLIT; also 10 m and 6 m as the radio's band.
- VFO A receives and B transmits, always.
- One side turned over and the other not is refused: the radio uses one mode
  for both.
- `max_tx_pct` 0 is receive only.
- A line with anything doubtful is left out, and the page will say which line
  and why.

## Still to do

1. The page: pick, see the frequencies on the air, ACCEPT. Only then VFO A,
   VFO B and SPLIT are set. OFF at each start.
2. The main screen shows the frequency on the air, marked, so that nobody
   takes it for the radio's own.
3. Transmit, in this order, each needing the transmit review and the bench:
   - `xvert_may_tx` asked in `tx_guard` at every key-up, whatever the source;
   - the power cap applied before the first key-up, not after;
   - the wrong band socket: the radio has one antenna socket for all bands, so
     the page says what must be connected before ACCEPT.
4. Cross-band Split checked on the bench first (dummy load, both ways).

## Before transmitting into a transverter

The radio gives up to 10 W (5 W on its battery). Many transverters take far
less, some only milliwatts, and are destroyed at once by more. The radio's
lowest setting may still be too much: measure it into a dummy load, and use an
attenuator that can take the full 10 W.
