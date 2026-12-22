/* The IC-705's US transmit band table: the board's half of the band
 * plan (docs/PORTING.md), the legal amateur segments this radio's
 * transmitter covers. Entries only, { lo Hz, hi Hz, name } with both edges
 * inside, in rising order: drivers/tx_guard.c includes this file INSIDE the
 * initializer of tx_guard_bands[] (through include/board_tx_bands_us.h),
 * and owns the array, its count and every decision made from it. No include guard:
 * included once, there. Another radio supplies its own
 * board/NAME/board_tx_bands_us.h.
 *
 * Moved here from tx_guard.c unchanged, entries and #if alike
 * (cloud/porting-layer, 2026-12-21); tests/test_tx_bands.c holds the old
 * values and checks them entry by entry.
 *
 * US amateur allocations the IC-705 transmits on (160 m .. 70 cm), from
 * 47 CFR 97.301(a)-(d) and 97.303 as read on eCFR 2026-12-01 (a
 * programmer's reading, not legal advice). The union over the licence
 * classes: the class is not known here. Left out on purpose:
 *   - 2200 m, 630 m: below the radio's 160 m filter, and 97.303(g).
 *   - 60 m: five channels (97.303(h)) of 2.8 kHz each, plus the
 *     5351.5-5366.5 kHz segment at 9.15 W ERP (97.313(i)), an ERP that
 *     depends on the antenna. Refused here until it is done properly.
 *   - 4 m (70 MHz): no US allocation.
 *   - 1.25 m and up: the IC-705 does not transmit there.
 *   - 420-430 MHz: see TX_GUARD_70CM_FROM_420 (Line A).
 *   - 4630 kHz (Alaska emergency, 97.401(c)): not amateur service. */
    {   1800000,   2000000, "160 m" },
    {   3500000,   4000000, "80 m" },
    {   7000000,   7300000, "40 m" },
    {  10100000,  10150000, "30 m" },
    {  14000000,  14350000, "20 m" },
    {  18068000,  18168000, "17 m" },
    {  21000000,  21450000, "15 m" },
    {  24890000,  24990000, "12 m" },
    {  28000000,  29700000, "10 m" },
    {  50000000,  54000000, "6 m" },
    { 144000000, 148000000, "2 m" },
#if TX_GUARD_70CM_FROM_420
    { 420000000, 450000000, "70 cm" },
#else
    { 430000000, 450000000, "70 cm" },
#endif
