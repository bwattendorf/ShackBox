# APRS notices and QSY (MENU > PACKET > APRS)

While the APRS page is open, the frames heard are also read for three
things worth pointing out. Each is a note on the screen; nothing is ever
done by itself, and nothing is sent.

## A frequency heard: QSY, offered

A frequency in a position or object comment, a status or a "QSY" message
(WB4APR's APRS frequency spec, read by the library: `shackbox_aprsfreq.h`)
is said in a note ("K1ABC gives 146.940 MHz -0.600 T100.0: touch QSY to
listen"), and for 2 minutes the page's **TUNE** key reads **QSY** (amber).
Touching it tunes the radio to that frequency, by `radio_request()` like
every receive-only page: FM from 10 m up (DV when the packet names a
D-STAR repeater), USB below that from 10 MHz, LSB under. A frequency the
receiver does not cover is refused with a note. The shift and the tone
are shown, not set: this firmware has no repeater offset or CTCSS. After
2 minutes, or once used, the key is TUNE again (144.390 MHz FM, as before).
The radio is never moved without the touch.

## A message to my call

A message addressed to the call in SET > My Station (case aside; its
SSID must match) is shown: "Message from K1ABC: ...". Acknowledgements and
rejections are left out, and a retry of the same message within 30
minutes is not shown again. **No acknowledgement or answer is sent**:
nothing on the APRS page transmits. Without a call set, no message is
anyone's.

## A station nearby

A station heard with a position within 5 km of the GPS's (a fix needed)
is said once: "K1ABC-9 is near: 2.2 km". Not again for 30 minutes.

## The rules

- The same notice (the same station and frequency, message or nearness)
  is not repeated within 30 minutes.
- The notices work while the APRS page is open (the receiver runs then).
- Memory: about 1 KB from the heap while the page is open, given back
  when the receiver's task stops using it; a refused one means no
  notices, nothing else.
- The aprs task reads the frames (the library is that task's alone);
  inside the library's frame callback a frame is only copied.

## The code and the tests

`src/app/aprs_note.c/.h` (the notices), hooks in `src/app/aprs_rx.c` (the
frame copied, the poll, the memory with the page's use) and the QSY key in
`src/app/aprs_ui.c`. `src/tests/test_aprs_note.c`: frames split, messages
(acks, rejects, {id, case), modes, distances, the texts, a frequency
offered with its shift and tone, a QSY message, not repeated, messages to
my call only, one frame waiting at a time, nearby once, without a fix
nothing, the memory back. `src/tests/test_aprs_rx.c`: the notices' memory
taken with the page's use only and given back when it ends.
`tools/test_tx_paths.py`: the APRS files name no transmit entry point;
the notices tune nothing; QSY tunes by `radio_request()`, only from the
key.

## Not yet tried on a radio

To check: a real frequency beacon (an object such as "146.94-NC") shows
the note and QSY; QSY tunes; the key goes back to TUNE after 2 minutes; a
message from another station to your call shows (and is not answered);
a station within 5 km is said once.
