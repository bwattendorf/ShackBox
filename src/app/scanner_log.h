/* The scanner's heard log on the card (scanner_log.c): the lines of
 * scanner.h's scanner_log_line appended to \SHACKBOX\LOGS\SCANLOG.CSV (its header
 * first in a new file). Bounded: a file past @max bytes becomes
 * SCANLOG1.CSV (an older one there deleted) and a new SCANLOG.CSV is
 * begun, so the log never takes more than about twice @max.
 *
 * Only the card here (fat.c), no RTOS: the remote task, the card's owner,
 * calls it; the host tests run it on a card image (tests/test_scanner.c).
 * Receive only: nothing here keys or transmits. */
#ifndef SCANNER_LOG_H
#define SCANNER_LOG_H

#include <stdint.h>
#include "sd_paths.h"                  /* SCAN_LOG, SCAN_LOG_OLD */

#define SCNR_LOG_MAX (64u * 1024u)      /* SCANLOG.CSV's size before it is turned over */

/* @n bytes of lines into the log in folder @dir (its first cluster);
 * @date and @time FAT's: 0 or an E_ code */
int scanner_log_write(uint32_t dir, const char *data, uint32_t n, uint32_t max, uint16_t date, uint16_t time);

#endif
