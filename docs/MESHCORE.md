# MeshCore through a board of your own

Status: **PC-tested, radio check pending.** The library (`crates/meshcore`), the
link and the page (`MESHCORE.BIN`, `firmware/src/apps/meshcore`) are tested
against a made-up board. No real board has been tried yet.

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

## Use

1. Put MeshCore's companion firmware with Wi-Fi on the board, and set the board
   up with your network, as MeshCore describes.
2. DIGITAL > MESHCORE > **SETUP** > **ADDRESS**: the board's address on your
   network, and its port if it is not 5000.
3. **CONNECT**. **AUTO** connects by itself when the page opens (OFF by default).
4. **TO** picks a channel or a person, **WRITE** sends. A touch on a message
   answers it. A repeater or a sensor takes no messages.

The last 50 messages are kept in `\SHACKBOX\CONFIG\MESHMSG.TXT`; **CLEAR**
removes them. The settings are in `MESH.TXT`; **FORGET** removes the address.

## Still to do

- A real board, on a radio.
