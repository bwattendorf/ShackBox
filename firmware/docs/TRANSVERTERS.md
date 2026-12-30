# Transverters (#158)

Status: **receive is built and PC-tested, transmitting is locked.** Not yet
tried on a radio.

The idea, the file format and the two QO-100 examples are Jose EA5SW's, from
the QO-100 app sent to us, used under the MIT licence with thanks. The code is
ours.

## Use

1. Put your list on the card: `\SHACKBOX\CONFIG\XVERT.CSV` (Jose's
   `TRANSVERT.CSV` under a name the card reader finds; at most 8).
2. SET > Function > Transverter: touch one. The page shows the receive and
   transmit frequency on the air, and the radio's own beside them.
3. ACCEPT. The radio tunes to the transverter's receive frequency, SPLIT holds
   its transmit one, and with `link_rx_tx` it follows the dial. The large
   digits stay the radio's own; the line above them on the right shows
   the frequency on the air ("XV 10489.750.0").
4. OFF puts SPLIT, Cross-band Split and DUP back. **Disconnect the transverter
   before you transmit again**: the radio has its full power back.

```
name,rx_vfo,tx_vfo,if_rx_hz,lo_rx_hz,rx_high_side,if_tx_hz,tx_if_min_hz,tx_if_max_hz,lo_tx_hz,tx_high_side,link_rx_tx,duplex_hz,max_tx_pct
QO-100-70R-2T,A,B,432500000,10057000000,0,144500000,144000000,146000000,2255500000,0,1,-8089500000,10
QO-100-2R-70T,A,B,144500000,10345000000,0,432500000,430000000,440000000,1968000000,0,1,-8089500000,10
```

## Differences from Jose's app

- A transverter with one band for both directions (23 cm on 2 m, say) works
  too, without SPLIT; also 10 m and 6 m as the radio's band.
- VFO A receives and B transmits, always.
- One side turned over and the other not is refused: the radio uses one mode
  for both.
- `max_tx_pct` 0 is receive only.
- A line with anything doubtful is left out, and the page says which line and
  why.

## Transmit

Locked: `XVERT_TX_BENCHED` 0 (src/app/xvert_run.h). With a transverter on,
nothing keys, whoever asks. `xvert unlock` on the USB console opens it for the
bench, not saved. Then `tx_guard`, at every key-up and while on the air:

- lets out only an emission wholly inside `tx_if_min_hz`..`tx_if_max_hz`, so
  the receive frequency, another band, or a dial that leaves the limits is
  refused, never moved to the limit;
- holds every power ceiling, the antenna sweep's too, to `max_tx_pct`, before
  the first key-up.

After a restart, or in a card app, with one on: nothing transmits until the
page has it again (ACCEPT) or it is turned OFF. The radio cannot tell whether
the transverter is still connected.

Still to do, before the lock comes off:

1. An effort-high review of the transmit side.
2. Cross-band Split on the bench, dummy load, 1 %, both ways: the frequency and
   which filter path is used.
3. Limits, power cap, OFF and the hold after a restart, seen at the attenuator.

## Before transmitting into a transverter

The radio gives up to 10 W (5 W on its battery). Many transverters take far
less, some only milliwatts, and are destroyed at once by more. The radio's
lowest setting may still be too much: measure it into a dummy load, and use an
attenuator that can take the full 10 W. The radio has one antenna socket for
all bands: with two bands in use, receive and transmit leave and arrive there.
