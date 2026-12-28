/* The note one program leaves the next about the Wi-Fi module, still
 * running and joined (nwp_note.h). No SimpleLink driver here: every
 * program has this file, those without Wi-Fi to let the module go before
 * the power does. */
#include "board.h"
#include "lib.h"
#include "pins.h"
#include "nwp_note.h"

#ifdef NWP_NOTE_TEST
extern struct nwp_note nwp_note_test;   /* tests/test_nwp_pass.c */
#define NWP_NOTE (&nwp_note_test)
#else
#define NWP_NOTE ((struct nwp_note *)RAM_WIFI_NOTE)
#endif
#define NOTE_MAGIC 0x4B494657u          /* "WFIK" */
#define NOTE_CRC(n) crc32((n), (uint32_t)((const uint8_t *)&(n)->crc - (const uint8_t *)(n)))

void nwp_note_put(struct nwp_note *n)
{
    n->magic = NOTE_MAGIC;
    n->size = sizeof *n;
    n->crc = NOTE_CRC(n);
    *NWP_NOTE = *n;
}

int nwp_note_take(struct nwp_note *n)
{
    *n = *NWP_NOTE;
    NWP_NOTE->magic = 0;                /* good once, whatever comes of it */
    if (n->magic != NOTE_MAGIC || n->size != sizeof *n || n->crc != NOTE_CRC(n))
        return 0;
    /* its pins as they were left: driven, and high. After a power-off or a
     * reset they are inputs, and the module is not running */
    return (P(2) & NWP_RUN_PINS) == NWP_RUN_PINS && !(PM(2) & NWP_RUN_PINS) &&
           (PPR(2) & NWP_RUN_PINS) == NWP_RUN_PINS;
}

void nwp_note_drop(void)
{
    struct nwp_note n;

    if (nwp_note_take(&n))
        PSR(2) = (uint32_t)(NWP_NHIB | NWP_NRESET) << 16;       /* both low: in reset, off the air */
}
