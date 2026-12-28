# Helping with ShackBox

Bug reports, ideas and pull requests are all welcome. (`firmware/CONTRIBUTING.md`
is the Open705 project's own guide, kept with its code; for ShackBox this page
counts.)

## How to send a change

1. **Say what you want to work on first**, in the issue for it (or a new one),
   so two people don't build the same thing.
2. Fork the repository and make a branch from **`rc3`**, the branch the next
   release is built on.
3. **One topic in one pull request**, sent to `rc3`. Small ones are read sooner.
4. In the description say what it changes, how you tested it, and on which
   radio. "Tested on the PC only" is a fine answer: say so, and it waits for a
   check on a radio.
5. Bruce (W1BAW) reads it, runs all the tests and merges it. You are named in
   the release notes.

Made with an AI assistant? Fine: say so, and read the change yourself first.

## Bugs are ours

A bug we find ourselves gets an issue like anybody else's: what is wrong, who it
touches, how to see it, and who is fixing it. It is closed when the fix is in and
checked, not before. A bug in a release is named in its release notes.

## What has to be tested

| Change | Needed in the pull request |
|---|---|
| Words, documents, screen layout | the tests pass; a simulator picture for a screen |
| Receive, menus, files, Wi-Fi | the same, with a test for the new code; on a radio if you can |
| Anything that transmits | PC tests only. It stays locked until Bruce has checked it at the bench into a dummy load |

In `firmware/src`: `make test` (the host tests) and `make sim` (the screen
simulator, firmware/docs/SIMULATOR.md). In the main folder: `cargo test`.

## What is never accepted

- A way around the transmit switch, the power limit, the band plan, the SWR
  trip or the time-out: every keying goes through `tx_guard`.
- Writing to the radio's own flash or EEPROM, or files from Icom's firmware.
- Code copied from a project under another licence (GPL, LGPL, "no licence").
  ShackBox is MIT. Say which published document you worked from.
- Decoding encrypted traffic.
- A connection to somebody's service without their terms allowing it
  (docs/SERVICES.md), or one that is on by default.
- Passwords, keys, your position, or logs that hold them.

## Good things to take on

Free to take; ask in the issue first.

| Work | What is wanted | Note |
|---|---|---|
| DMR through a repeater | slot timing and the wake-up burst, from ETSI TS 102 361, as a library with tests | transmit locked until the bench |
| Satellite transmit (#27) | the uplink and Doppler plan on the SAT page | transmit locked until the bench |
| VFO A and B | a second VFO with its own mode, A/B and A=B | SPLIT stays as it is |
| MSK144, VDL2, MeshCore | see docs/IDEAS.md | receive first |
| HamClock web page (#25) | see docs/HAMCLOCK_WEB.md | |
| Memories over USB in the browser | the site's tools reading and writing the card's files | never the transmit settings |

Not open now: POTA and SOTA spots (POTA said no, SOTA has not answered),
EchoLink and WIRES-X (need their owners' word), FST4 and Doom (their own
repositories, GPL).
