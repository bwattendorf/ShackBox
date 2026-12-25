/* The IC-9700's US transmit band entries, in the form of
 * board/ic705/board_tx_bands_us.h: entries only, both edges inside.
 *
 * 47 CFR 97.301(a), ITU Region 2 (eCFR as of 2026-06-05): 2 m 144-148,
 * 70 cm 420-450, 23 cm 1240-1300 MHz; AND Icom's USA version (Basic Manual
 * p. 11-1): 144-148, 430-450, 1240-1300.
 *
 * NOT covered by a band edge, and new with this radio: 47 CFR 97.313(f)
 * holds 70 cm to 50 W PEP in the areas of footnote US270, which include 160
 * km around Otis (Massachusetts) and all of Florida. The IC-9700 makes 75 W.
 * Bruce decides (docs/cloud/port-ic9700.md, questions). */
#ifndef SBX_PORT_IC9700
#error "the IC-9700 port is not in any build: its band tables are for its own test only"
#endif
    {  144000000,  148000000, "2 m" },
    {  430000000,  450000000, "70 cm" },
    { 1240000000, 1300000000, "23 cm" },
