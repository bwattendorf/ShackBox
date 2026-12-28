# Tuning on the digital modes' pages

PSK, RTTY, Olivia, Hell and SSTV (MENU > DIGITAL). Code:
`src/apps/kit/kit_tune.c` (lists and steps, `tests/test_kit_tune.c`) and
`kit_page.c`; a page asks for it with `struct kit_page.tune`.

- **MAIN tunes the radio**, 10 Hz a step, longer steps when turned fast (up
  to 200 Hz). NAVTEX too. MULTI stays the mark, the carrier or the tone.
- **The page opens on the mode's usual frequency** of the band the radio is
  on, in the mode it needs. Not moved: already among the mode's stations, a
  band with no usual frequency, or RTTY opened in RTTY mode.
- **Touch the frequency** (title bar, left) for the list, all bands.
- On EXIT the radio goes back where it was, unless you tuned or sent.
- Nothing tunes while transmitting. Nothing here keys.

FT8, FT4, JS8, JT9, WSPR, Winlink and ARDOP have their own frequencies.

## Where the frequencies come from

Custom, not rules; lists differ. The Americas' frequency is first on 40 m
and 80 m, IARU Region 1's is also in the list. Read 2026-12-28:

| Mode | Source |
|---|---|
| Hell | [Feld Hell Club](https://www.sites.google.com/site/feldhellclub/Home/frequencies); 40 m Region 1 from the table below |
| Olivia 8/250 | [Wikipedia, Olivia MFSK](https://en.wikipedia.org/wiki/Olivia_MFSK): its dial frequencies, the signal 1500 Hz up |
| PSK | [Wikipedia, PSK31](https://en.wikipedia.org/wiki/PSK31); 15 m 21.070 from its note and the table below |
| RTTY, SSTV, Region 1 | [EW2WW's IARU Region 1 table](https://www.qsl.net/ew2ww/infoham/digi_en.html), its North America note for 40 m; SSTV 3.845 and 7.171 from the US lists |
