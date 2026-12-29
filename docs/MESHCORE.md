# MeshCore through a board of your own

Status: **the protocol library is built and PC-tested** (`crates/meshcore`)
against a made-up board. No screen, no Wi-Fi connection and no real board yet.

A LoRa board (a Heltec V3, say) runs MeshCore's own companion firmware with
Wi-Fi. The IC-705 connects to it over TCP on the same network and shows
channels, messages and nearby nodes. The board does all the radio work, in its
own unlicensed band and under its rules; the IC-705 never sends LoRa.

## Sources

MeshCore, MIT, Copyright (c) 2025 Scott Powell / rippleradios.com, main at
0ec908371c9e (2026-12-10), read 2026-12-29:
`docs/companion_protocol.md`; for what it leaves out, the companion firmware:
`examples/companion_radio/MyMesh.cpp` (contact, confirmation and time frames)
and `src/helpers/wifi/SerialWifiInterface.cpp` (the TCP framing). Our own code;
nothing of F4JGF's `meshcore.c` was opened.

## What to know

- The board serves **one** connection: a second one ends the first. Connecting
  the radio disconnects a phone app that uses Wi-Fi.
- A message read by the radio leaves the board's queue: the app will not get it.
- The board's clock is set to the radio's time, forward only.
- The link is plain TCP without a password. Use it on your own network only.
- Channel secrets and the Bluetooth PIN come in the board's replies. They are
  skipped, never kept, shown or logged.
- A text goes out only when the operator sends it. If the link breaks before
  the board answers, the radio says so and never sends it again by itself.

## Still to do

1. A socket that stays open (`wifi/tcp_client.c` does one short exchange only),
   for the card app; the C interface.
2. The card app: channels, messages, nodes, SETUP (address, port, ON/OFF; OFF
   by default). The port is chosen in the board's build: the user enters it.
3. A row in `docs/SERVICES.md`.
4. A real board.
