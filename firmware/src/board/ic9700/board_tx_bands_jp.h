/* The IC-9700's Japanese transmit band entries, in the form of
 * board/ic705/board_tx_bands_jp.h: entries only, both edges inside.
 *
 * The MIC's use classification (Reiwa 5 notice 80, amended 2025-07-17) and
 * the JARL band plan of the same date, AND Icom's Japanese version:
 * 144-146, 430-440, 1260-1300 MHz. 1260-1270 MHz is for satellites only, so
 * it is left out until satellite mode is known to tx_guard. Other special
 * uses inside 1270-1300 (repeaters, moonbounce) are not modelled. */
#ifndef SBX_PORT_IC9700
#error "the IC-9700 port is not in any build: its band tables are for its own test only"
#endif
    {  144000000,  146000000, "144 MHz" },
    {  430000000,  440000000, "430 MHz" },
    { 1270000000, 1300000000, "1200 MHz" },
