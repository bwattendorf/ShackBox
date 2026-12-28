# Wi-Fi networks

MENU > SET > WLAN Set. The radio keeps up to 8 networks with their
passwords, in `WIFI.TXT` on the card (plain text; [card.md](card.md)).

| Key | |
|---|---|
| SCAN | the networks heard, strongest first. One the radio knows is joined at once; a new one asks for its password and is saved |
| SAVED | the networks the radio knows. Touch a name to join it, EDIT for its password, FORGET twice to remove it, ADD to type one that is not on the air now |
| EDIT | the password of the network chosen |

**The password is not lost by looking at it.** EDIT opens with the saved
password in the box, as stars. SHOW spells it out, only when touched by hand
on the radio, not from the web page or the console. OK on an empty box keeps
the password as it was; FORGET is the way to remove one.

**Moving between places.** When the network chosen is not heard, or has
refused the radio twice, the strongest saved one heard is joined and becomes
the one chosen. While it is connected the radio does not change networks by
itself. A network saved with a password is never joined where the same name
is on an open network. Networks that hide their name are not picked by
themselves: touch them in SAVED.

An older release (v1.0.0-rc.2 and before) reads `WIFI.TXT` as before, but
leaves the `SAVED_` lines out if it writes the file.

Code: `src/wifi/wifi_nets.c` (the list; `tests/test_wifi_nets.c`),
`roam()` in `src/wifi/wifi.c`, `src/app/wifi_ui.c`; simulator script
`sim/scripts/wifi_saved.txt`.
