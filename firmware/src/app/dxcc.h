/* The DXCC entity, the CQ zone and the continent a call sign stands for
 * (dxcc.c), from its prefix: dxcc_tab.c, made by tools/mkdxcc.py from the
 * Country Files. Pure: no RTOS, no card, no screen.
 *
 * A wrong entity is worse than none: what the call can not tell surely has
 * @sure 0 and is the likely one only (KH6ABC may live in Ohio; 3D2AB may be
 * on Conway Reef), and what it does not tell at all is no answer. The
 * station's own grid helps where the American prefixes do not. */
#ifndef DXCC_H
#define DXCC_H

#include <stdint.h>

struct dxcc_info {
    uint16_t dxcc;              /* ADIF's entity number */
    uint8_t cq;                 /* 0: not known (the entity has several: dxcc_zones()) */
    uint8_t sure;               /* 1: the call tells it; 0: only the likely one */
    uint8_t us;                 /* an American call: when not @sure, it may be in the USA too */
    char cont[3];
};

#define DXCC_USA 291

/* @call as heard ("W1AW", "KH6/W1AW", "UA9ABC/3", "DL1ABC/P"), @grid its
 * locator (4 characters or more), or NULL: 1 and *@out, 0 not known (no
 * call, no such prefix, at sea or in the air, two places in one call) */
int dxcc_of(const char *call, const char *grid, struct dxcc_info *out);

/* The continent and the CQ zone of entity @dxcc: "" and 0 when it has more
 * than one or is not in the table. */
void dxcc_about(uint16_t dxcc, char cont[3], uint8_t *cq);

/* The CQ zones of entity @dxcc when it lies in several, bit n for zone n; 0
 * for all others. @index: 0..DXCC_MANY-1, one for each such entity. */
#define DXCC_MANY 8
uint64_t dxcc_zones(uint16_t dxcc, int *index);

/* ---- the table (dxcc_tab.c) ---- */
#define DXCC_V_CONT   0x0F      /* 0..6: NA SA EU AF OC AS AN */
#define DXCC_V_LIKELY 0x10      /* stations of another entity have this prefix */
#define DXCC_V_US     0x20      /* one of the American island prefixes */
struct dxcc_val { uint16_t dxcc; uint8_t cq, bits; };
extern const uint32_t dxcc_tab_id;      /* another number for another table */
extern const uint16_t dxcc_n_keys;
extern const struct dxcc_val dxcc_vals[];
extern const uint32_t dxcc_keys[];
extern const uint16_t dxcc_key_val[];

#endif
