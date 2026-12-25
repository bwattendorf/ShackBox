# ShackBox beside a stock IC-7110

`tools/shackbox-beside`, stage S2 of `IC7110_GAP.md`, first piece (2026-12-25).
A program on a laptop or a small Linux box follows both receivers over CI-V and
shows them on a page on that same computer. It changes nothing in the radio's
firmware.

    cargo run --release -p shackbox-beside -- --demo --sub 2

Then open http://127.0.0.1:7110/. The radio in the demo is made up.

## What it does

1. Asks whether an IC-7110 is there. Another radio: it stops.
2. Asks three settings: USB SEND, USB Keying (CW), USB Keying (RTTY). If one is
   not OFF, or the radio will not say, it stops for good.
3. Follows Main's frequency, mode and S-meter, and whether the radio transmits.
4. With `--sub N`, looks at the Sub band every N seconds and goes back to Main.
5. If the radio goes quiet, every value is cleared and step 1 starts again.

It has no way to key, tune or change a setting. The page takes no orders and
answers this computer only.

## Why there is no real port yet

On Linux, opening a USB serial port normally raises its DTR and RTS lines. A
radio whose USB SEND is set to one of them would transmit **before** the program
could ask how it is set. Icom ships these settings OFF, but the program cannot
know that beforehand. So the first real try belongs at the bench with Bruce:

1. On the radio: MENU, SET, Connectors, USB SEND/Keying: all three OFF.
2. TX inhibit on, and a dummy load on the antenna sockets.
3. Then open the port, receive only.

The code that opens a port is written for that day, with these steps in front.

## Known limits

- Everything was tested against a made-up radio, not a real one.
- Sub cannot be read without selecting it: the operator sees it happen.
- If the program is killed in the middle of a look at Sub, the radio stays on
  Sub. Ctrl+C will need to be caught before a real port is used.
- Pressing Main/Sub there and back within four questions (some hundredths of a
  second) can put an S-meter reading under the wrong band.
- Sub's values are up to N seconds old.

## Next

USB audio from a recording into the FT8 decoder, with the decodes on the page.
Whether the radio's USB audio carries both receivers is not public, so the
program must work with one.
