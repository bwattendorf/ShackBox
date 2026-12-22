/* What tells SCAN's AUTO channels a decoder has found its mode (the
 * "synced" of scanner_detect, app/scanner.h): a count of the decoder's
 * own that only moves on that mode's signal, never on analogue FM audio
 * or a channel's noise, and how far it must move (scanner_found.c).
 *
 * Fix 2026-12-22 (found on the radio: an AUTO channel on NOAA 162.550, plain
 * FM, stuck in D-STAR): D-STAR's dstar_stats.syncs counts every 24 bits
 * within two of a sync pattern, about one a second in noise, and NXDN's
 * frames (a 20-bit sync, then a 6-bit CRC on the SACCH) moved in some 5 %
 * of 0.6 s tries on noise. Now: D-STAR a call begun (a good header, or a
 * data sync found again 21 frames on: dstar.c), NXDN three SACCHs with a
 * good CRC; DMR its demodulator's bursts (its syncs count locks, 1 while
 * locked, and from 0 again at each start, so a count left from before
 * read as found, or as not); P25's data units and YSF's FICHs as before
 * (a 48- or 40-bit sync first: none in 2000 tries on noise).
 * tests/test_scanner_found.c. */
#ifndef SCANNER_FOUND_H
#define SCANNER_FOUND_H

#include <stdint.h>

/* @mode's (RADIO_*) count now; 0 for a mode without one */
uint32_t scanner_found_count(int mode);
/* 1 if @mode's count has moved far enough from @from (its count when
 * the radio came to the mode; one that has since started again from 0
 * counts from there) */
int scanner_found(int mode, uint32_t from);

#endif
