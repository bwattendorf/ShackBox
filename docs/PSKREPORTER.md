# PSKReporter spots

ShackBox can report the stations its own decoders hear to
[PSKReporter](https://pskreporter.info), as a receiving station, over
the radio's Wi-Fi. Nothing goes on the air: this is Wi-Fi only.

**Not in the firmware yet.** `PSKREP_BUILD` (`src/app/pskrep.h`) is 0.
The library's state (the queue of 128 spots and the calls heard, about
10.9 KB) is no longer in its `.bss`: since int18 it is lent from the heap
only while reporting is active (`sbx_psk_rep_work_*`) and given back when
it stops. What is left is the code, about 17 KB: with 1, build.py found
18,888 bytes free below the MMU table in int18, under its 32,768 floor
(35,840 with 0, 2026-12-20). With 0 the menu row is greyed, the console's
`pskrep` says why, and nothing is linked. Set it to 1 once RAM is found.

## What it does (with PSKREP_BUILD 1)

- **Which decodes:** FT8, FT4, JT65 (the FT8 page's decoder) and WSPR.
  PSK31 and CW are not reported: their decoders give text, not a sender's
  call. A hashed call (`<...>`), free text and our own call are never
  reported. A spot whose dial moved during the slot is dropped.
- **What is sent, and nothing else:** our call (the FT8 call, SET > My
  call), our locator **cut to 4 characters** (a 6-character GPS or
  settings grid is never sent: `pskrep_grid4`, tested), the software
  name `ShackBox` and the version, and for each station: its call, its
  4-character locator when its message had one, the frequency, the mode
  and the slot's start time. No SNR, no antenna text, no position.
- **When:** only with SET > Function > PSKReporter ON (ON by default;
  settings byte 861), a call and a locator set, the GPS time known and
  the Wi-Fi joined. The first report goes 1 to 5 minutes after it is
  turned on, then at most one every 5 minutes (PSKReporter's rules,
  kept by the library), a station at most once in 5 minutes and once an
  hour on a band. Spots wait (128 at most) while the Wi-Fi is down.
- **Where:** UDP to report.pskreporter.info, port 4739, from local port
  4739 (any port if that one is taken). DNS each time the socket opens;
  a failure waits 5 s, doubling to 60 s.
- **Console:** `pskrep`: on or off, our call and 4-character grid, the
  socket, the next report, the spot counts.

## Files

- `src/app/pskrep.c` the glue (no RTOS): the setting, the 4-character
  grid, decodes to spots. Host tested: `src/tests/test_pskrep.c`, on the
  library's PC build when there is one (`src/Makefile`,
  `TEST_SRC_pskrep`).
- `src/app/pskrep_run.c` once a second from main.c's dsp task (it has
  the VFP the library is built for): the decoders' rings, the GPS time.
- `src/wifi/udp_psk.c` the Wi-Fi task's sender: one 1400-byte buffer.
- `src/sim/fake_modes.c` the simulator's stand-in: never on.

## Before turning it on

- RAM: find about 27 KB, or shrink the library's queue.
- On a real network, once: watch `pskrep` until "sent" counts, then look
  for the call on pskreporter.info. The library has a test bit
  (`sbx_psk_rep_set_test`) not used here.
