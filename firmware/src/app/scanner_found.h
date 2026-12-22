/* scanner_found.c: for the scanner's AUTO search (app/scanner_ui.c), the
 * count of VALIDATED decodes a digital mode's receiver has made. Receive
 * only: it reads the decoders' counters; nothing here keys or tunes. */
#ifndef SCANNER_FOUND_H
#define SCANNER_FOUND_H
#include <stdint.h>

/* How many frames, data units or voice/control bursts @mode's decoder has
 * accepted after its own error checks. A raw frame-sync match is NOT
 * counted: the D-STAR (24-bit) and DMR (48-bit) bit-sync patterns, matched
 * with a few bit errors, turn up in FM voice and in noise, so the raw sync
 * counters rise on an analog signal; this counter does not, so the AUTO
 * search cannot stick on a digital mode on an FM channel. 0 for a mode
 * with no such receiver. */
uint32_t scanner_found_count(int mode);

#endif
