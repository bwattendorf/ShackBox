# ShackBox beside a stock IC-7110

`tools/shackbox-beside`, stage S2 of `IC7110_GAP.md`, first piece (2026-12-25).
A program on a laptop or a small Linux box follows both receivers over CI-V and
shows them on a page on that same computer. It changes nothing in the radio's
firmware.

    cargo run --release -p shackbox-beside -- --demo --sub 2

Then open http://127.0.0.1:7110/. The radio in the demo is made up.

## The sound modes: WWV, Hell, JT65 and JT9 (2026-12-27)

Receive only. The program listens to the radio's USB sound; it plays nothing
and opens no control port. **Not tested on a real radio.**

| Page | Shows | Radio |
|---|---|---|
| WWV | UTC from the time code, and how far this computer's clock is off | AM, 2.5, 5, 10, 15 or 20 MHz, widest filter |
| HELL | The Feld Hell picture, drawn twice as on paper | USB, tone at 980 Hz (`--hell-tone`) |
| JT65 / JT9 | Messages of each minute, 200 to about 3600 Hz | USB, for example 14.076 MHz |

### First try on the laptop

1. **Before the USB cable goes in**, on the radio: MENU, SET, Connectors: USB
   SEND, USB Keying (CW) and USB Keying (RTTY) all OFF. TX inhibit on, or a
   dummy load. Set the USB output to AF, not IF.
2. Try it without the radio first:

       cargo run --release -p shackbox-beside --example made_up_sound -- .
       cargo run --release -p shackbox-beside -- --wav jt.wav

   Open http://127.0.0.1:7110/. `wwv.wav` and `hell.wav` work the same way.
3. Plug in the radio and find the sound device's name:
   - Linux (needs `arecord`, package `alsa-utils`): `arecord -l`, then
     `--device plughw:1,0` with the card and device number shown.
   - Windows (needs `ffmpeg`): `ffmpeg -list_devices true -f dshow -i dummy`,
     then `--device "Microphone (USB Audio CODEC)"` with the name shown.
   - macOS (needs `ffmpeg`): `ffmpeg -f avfoundation -list_devices true -i ""`,
     then `--device 1` with the number shown.
4. `--side right` or `--side both` picks the other side of a stereo sound.

Any other program can feed it with `--stdin`: raw 16-bit little-endian, 48000 a
second, stereo. Recordings must be 16-bit WAV at 12, 24 or 48 kHz; 44.1 kHz is
refused with a message.

### What is proven, and how

| What | How |
|---|---|
| JT65 and JT9 | Made-up sound, and one real 2013 recording from the WSJT project (not in this repository): 6 JT65 and 3 JT9 messages |
| WWV time, and a clock 1.5 s fast or 0.7 s slow found within 60 ms | Made-up sound only. **No real WWV recording has been tried** |
| Hell picture | Made-up sound only |
| Noise, silence, too loud, gaps, a source that fails, starting in mid-minute | Made-up sound |
| The recorder commands (`arecord`, `ffmpeg`) | Only the command line is tested. **No sound device has been opened** |

### Known limits

- WWV's code is a 100 Hz tone. If the radio cuts the bass on its USB output, WWV
  cannot work; only a try with the radio will tell.
- The clock figure includes the way through the air, the radio and USB. Take it
  as good to about 0.2 s; it is not a precise time source.
- JT65 and JT9 need the computer's clock right to about a second.
- Whether USB sound carries both receivers is not known.

## What the control part does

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

The code that opens a port does not exist yet. It will show these steps first.

## Known limits of the control part

- Everything was tested against a made-up radio, not a real one.
- Sub cannot be read without selecting it: the operator sees it happen.
- If the program is killed in the middle of a look at Sub, the radio stays on
  Sub. Ctrl+C will need to be caught before a real port is used.
- Pressing Main/Sub there and back within four questions (some hundredths of a
  second) can put an S-meter reading under the wrong band.
- Sub's values are up to N seconds old.

## Next

A try with a real radio, receive only: the sound device's name, whether it is
stereo, and a WWV recording to check the 100 Hz tone gets through.
