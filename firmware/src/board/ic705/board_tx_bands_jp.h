/* The IC-705's Japanese transmit band table: the board's half of the band
 * plan (docs/PORTING.md), the legal amateur segments this radio's
 * transmitter covers. Entries only, { lo Hz, hi Hz, name } with both edges
 * inside, in rising order: drivers/tx_guard.c includes this file INSIDE the
 * initializer of tx_guard_bands_jp[] (through include/board_tx_bands_jp.h), and owns
 * the array, its count and every decision made from it. No include guard:
 * included once, there. Another radio supplies its own
 * board/NAME/board_tx_bands_jp.h.
 *
 * Moved here from tx_guard.c unchanged, entries and #if alike
 * (cloud/porting-layer, 2026-12-21); tests/test_tx_bands.c holds the old
 * values and checks them entry by entry.
 *
 * Japan's amateur allocations the IC-705 transmits on (1.9 MHz .. 430 MHz),
 * from the MIC's 「アマチュア業務に使用する電波の型式及び周波数の使用区別」
 * (令和5年3月22日 総務省告示第80号, in force 2023-09-25; last amended by
 * 令和7年7月17日 総務省告示第259号, which changed only 2.4 GHz and up), as
 * drawn in the MIC's chart of it (soumu.go.jp main_content/001040318.pdf),
 * checked edge by edge against the JARL band plan in force from
 * 2025-07-17 (jarl.org .../A-3_Band_Plan/bandplan20250717.pdf); read
 * 2026-12-16. A programmer's reading, not legal advice. Each band's
 * segments by emission are not modelled (as with the US plan): the
 * whole emission is only kept inside a segment. Notes:
 *   - 1.9 MHz is two pieces: 1800-1875 kHz and 1907.5-1912.5 kHz, the
 *     latter for emissions of 500 Hz or less (no SSB or AM phone).
 *   - 3.5 MHz and 3.8 MHz are six pieces, with gaps between them.
 *   - 10 MHz: 10.12-10.15 for 2 kHz or less; HF in general for 3 kHz or
 *     less (A3E 6 kHz): narrower than FM's width here, see tx_guard.c.
 *   - 4630 kHz: the emergency frequency (非常通信) is not an amateur
 *     allocation in the use classification: refused, as in the US plan.
 *   - 135 kHz, 475 kHz: below the radio's transmit range. 4 m, 60 m:
 *     none in Japan. 1200 MHz and up: not this radio. */
    {   1800000,   1875000, "1.9 MHz" },
    {   1907500,   1912500, "1.9 MHz" },
    {   3500000,   3580000, "3.5 MHz" },
    {   3599000,   3612000, "3.5 MHz" },
    {   3662000,   3687000, "3.5 MHz" },
    {   3702000,   3716000, "3.8 MHz" },
    {   3745000,   3770000, "3.8 MHz" },
    {   3791000,   3805000, "3.8 MHz" },
    {   7000000,   7200000, "7 MHz" },
    {  10100000,  10150000, "10 MHz" },
    {  14000000,  14350000, "14 MHz" },
    {  18068000,  18168000, "18 MHz" },
    {  21000000,  21450000, "21 MHz" },
    {  24890000,  24990000, "24 MHz" },
    {  28000000,  29700000, "28 MHz" },
    {  50000000,  54000000, "50 MHz" },
    { 144000000, 146000000, "144 MHz" },
    { 430000000, 440000000, "430 MHz" },
