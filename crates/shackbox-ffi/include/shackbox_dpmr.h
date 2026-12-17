/* dPMR receive (ETSI TS 102 658 / TS 102 490) for ShackBox (shackbox-modes,
 * crates/dpmr and crates/shackbox-ffi/src/dpmr_if.rs).
 *
 * Push the FM discriminator (24 kHz, 5 units a Hz, as the SHARC sends it)
 * and read events: headers (FS1 message frames, FS4 packet headers),
 * payload frames with their CCH fields and four raw 72-bit TCH blocks
 * (AMBE+2 voice with its own FEC, for a vocoder; none here), the called
 * and calling IDs of each superframe, END frames, and a lost call. 4FSK
 * at 2400 symbols/s (+-1050, +-350 Hz); any carrier offset and
 * discriminator gain. RECEIVE ONLY. Tested on a test-only encoder's
 * signals; never on a real dPMR radio or recording, and some bit-order
 * details the standard leaves open are assumptions (docs/cloud/dpmr.md).
 * Integers and pointers only; one task. */
#ifndef SHACKBOX_DPMR_H
#define SHACKBOX_DPMR_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SBX_DPMR_HEADER 1
#define SBX_DPMR_FRAME  2
#define SBX_DPMR_IDS    3
#define SBX_DPMR_END    4
#define SBX_DPMR_LOST   5

struct sbx_dpmr_event {
    int32_t kind;          /* SBX_DPMR_* */
    int32_t header_kind;   /* header: 0 message (FS1), 1 packet (FS4) */
    int32_t crc_ok;        /* frame: CCH passed; end: END passed; header: 1 */
    int32_t copies_ok;     /* header: MI copies that passed (1 or 2) */
    int32_t cc;            /* channel code 0..63, -1 unknown / none */
    int32_t mt;            /* header: Message_Type */
    int32_t mode;          /* communications mode M (header, frame) */
    int32_t version;
    int32_t format;        /* comms format F */
    int32_t emergency;
    int32_t mi_type;
    int32_t mi_det;
    uint32_t called;       /* header, ids: 24-bit IDs */
    uint32_t calling;
    int32_t frame;         /* frame: 0..3 in the superframe */
    uint32_t id12;         /* frame: 12 bits of called (0,1) / calling (2,3) */
    uint32_t sld;          /* frame: 18 bits slow data */
    int32_t end_type, arq, tx_wait, status;  /* end */
    uint8_t raw[9];        /* header: the 72 MI bits */
    uint8_t tch[4][9];     /* frame: four 72-bit TCH blocks as received */
    uint8_t _pad[3];
};

struct sbx_dpmr_counts {
    uint32_t headers, frames, cch_bad, ends, lost;
    uint32_t corrected;      /* Hamming blocks with one bit fixed */
    uint32_t uncorrectable;  /* blocks beyond correction */
    uint32_t dropped;        /* events lost: queue (16) full */
};

int  sbx_dpmr_init(void);                       /* restart; 0 */
void sbx_dpmr_set_invert(int on);
void sbx_dpmr_push(const int16_t *disc, int n);
int  sbx_dpmr_read(struct sbx_dpmr_event *out);  /* 1 event, 0 none */
void sbx_dpmr_counts(struct sbx_dpmr_counts *out);
int  sbx_dpmr_cc_for_freq(uint32_t hz, int raster_6k25); /* 0..63 or -1 */

#ifdef __cplusplus
}
#endif

#endif
