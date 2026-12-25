/*
 * ShackBox code plug card file (CODEPLUG.BIN): open it through the
 * firmware's own block reader and look things up a block at a time.
 * See docs/CODEPLUG.md and crates/shackbox-ffi/src/codeplug_if.rs.
 *
 * The state lives in a work area the caller gives (sbx_cp_size() bytes,
 * about 0.7 kB, any alignment); nothing is allocated. One task. No float
 * crosses this interface.
 *
 * Nothing here allows transmit: a channel's TX frequency is only what the
 * file says; tx_guard decides at every key-up.
 */
#ifndef SHACKBOX_CODEPLUG_H
#define SHACKBOX_CODEPLUG_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* sbx_cp_open's refusals (and, negated, the lookups' faults). */
#define SBX_CP_BAD_READ 1     /* a block could not be read */
#define SBX_CP_BAD_MAGIC 2    /* not a code plug file */
#define SBX_CP_BAD_VERSION 3  /* from a newer builder */
#define SBX_CP_BAD_GEOMETRY 4 /* sizes do not add up: damaged */
#define SBX_CP_BAD_CRC 5      /* damaged (sbx_cp_verify) */
#define SBX_CP_NULL (-1)      /* work area null */
#define SBX_CP_SMALL (-2)     /* work area smaller than sbx_cp_size() */
#define SBX_CP_NOT_OPEN (-9)  /* a lookup on a work area not open */

/* Sections, for sbx_cp_count. */
#define SBX_CP_S_CHANNELS 0
#define SBX_CP_S_ZONES 1
#define SBX_CP_S_ZONE_MEMBERS 2
#define SBX_CP_S_GROUPS 3
#define SBX_CP_S_DESTS 4
#define SBX_CP_S_PEOPLE 5
#define SBX_CP_S_IDS 6
#define SBX_CP_S_SITES 7
#define SBX_CP_S_SITE_CHANNELS 8
#define SBX_CP_S_NEAR 9

/* sbx_cp_channel.flags */
#define SBX_CP_FLAG_NARROW 1
#define SBX_CP_FLAG_SKIP 2
#define SBX_CP_FLAG_POS 4
#define SBX_CP_FLAG_TX_OFF 8

/* Transmit rules (sbx_cp_channel.tx_rule): asked at a key-up, and only
 * ever refuse one. */
#define SBX_CP_RULE_ALWAYS 0  /* nothing asked; every file without the rule */
#define SBX_CP_RULE_FREE 1    /* not while there is a signal */
#define SBX_CP_RULE_CC_FREE 2 /* DMR: not while its color code is heard */

/* Destination kinds (sbx_cp_channel.dest_kind, sbx_cp_dest.kind). */
#define SBX_CP_KIND_NONE 0
#define SBX_CP_KIND_GROUP 1
#define SBX_CP_KIND_PRIVATE 2
#define SBX_CP_KIND_ALL 3
#define SBX_CP_KIND_REFLECTOR 4
#define SBX_CP_KIND_CALL 5 /* channel only: dest_text is the UR / M17 call */

/* ID kinds for sbx_cp_person_by_id. */
#define SBX_CP_ID_DMR 1
#define SBX_CP_ID_NXDN 2
#define SBX_CP_ID_P25 3

/* Squelch kinds (tx_sq_kind, rx_sq_kind): value is the tone in 0.1 Hz or
 * the 9-bit DCS code. */
#define SBX_CP_SQ_NONE 0
#define SBX_CP_SQ_TONE 1
#define SBX_CP_SQ_DCS 2

/* Read block `block` (512 bytes at block * 512) into buf; return 1. */
typedef int (*sbx_cp_read_fn)(void *ctx, uint32_t block, uint8_t *buf);

/* Strings are NUL-terminated. mode is RADIO_* (chirp's Mode numbers:
 * FM 6, DV 8, DMR 9, YSF 10, P25 11, M17 12, NXDN-N 13, NXDN 14, ...). */
struct sbx_cp_channel {
    uint32_t rx_hz;
    uint32_t tx_hz; /* 0: TX OFF */
    uint32_t dest_id;
    int32_t lat_e6;
    int32_t lon_e6;
    uint16_t ch;
    uint16_t nac;
    uint16_t tx_sq_value;
    uint16_t rx_sq_value;
    uint16_t dest_index;
    uint8_t mode;
    uint8_t flags;
    uint8_t code_a; /* DMR colour code, YSF TX DG-ID, NXDN RAN, M17 CAN */
    uint8_t code_b; /* DMR slot, YSF RX DG-ID */
    uint8_t dest_kind;
    uint8_t rxgroup; /* 0xFF none */
    uint8_t module;  /* reflector module 'A'.., or 0 */
    uint8_t tx_sq_kind;
    uint8_t tx_sq_inv;
    uint8_t rx_sq_kind;
    uint8_t rx_sq_inv;
    uint8_t tx_rule; /* SBX_CP_RULE_*; another value: as FREE */
    char name[17];
    char dest_text[17];
    char rpt1[9];
    char rpt2[9];
    char comment[25];
    char site[11];
};

struct sbx_cp_person {
    uint32_t dmr1; /* the first two DMR IDs; n_dmr says how many it has */
    uint32_t dmr2;
    uint32_t nxdn;
    uint32_t p25;
    uint8_t n_dmr;
    char call[11];
    char name[25];
    char city[17];
    char state[13];
    char country[17];
};

struct sbx_cp_dest {
    uint32_t id;
    uint16_t port;
    uint8_t mode;
    uint8_t kind;
    uint8_t module;
    char name[17];
    char network[9];
    char host[31];
};

struct sbx_cp_zone {
    uint32_t first;
    uint16_t n;
    char name[17];
};

struct sbx_cp_site {
    uint32_t first;
    int32_t lat_e6;
    int32_t lon_e6;
    uint16_t n;
    uint8_t has_pos;
    char call[11];
};

struct sbx_cp_near {
    uint32_t km;
    uint16_t ch;
};

uint32_t sbx_cp_size(void);
/* 0, SBX_CP_BAD_* (refused; mem left unused), SBX_CP_NULL, SBX_CP_SMALL. */
int sbx_cp_open(void *mem, uint32_t len, sbx_cp_read_fn read, void *ctx);
/* Reads every block once: 0, SBX_CP_BAD_READ or SBX_CP_BAD_CRC. */
int sbx_cp_verify(void *mem);
void sbx_cp_done(void *mem);
uint32_t sbx_cp_count(void *mem, uint32_t section);
uint32_t sbx_cp_reads(void *mem);

/* 1 found, 0 not found, negative on a fault. */
int sbx_cp_channel(void *mem, uint16_t ch, struct sbx_cp_channel *out);
int sbx_cp_channel_at(void *mem, uint32_t i, struct sbx_cp_channel *out);
int sbx_cp_zone(void *mem, uint32_t i, struct sbx_cp_zone *out);
int sbx_cp_zone_channel(void *mem, const struct sbx_cp_zone *z, uint16_t k);
int sbx_cp_dest(void *mem, uint8_t mode, uint8_t kind, uint32_t id, struct sbx_cp_dest *out);
int sbx_cp_person_by_id(void *mem, uint8_t kind, uint32_t id, struct sbx_cp_person *out);
int sbx_cp_person_by_call(void *mem, const char *call, struct sbx_cp_person *out);
/* The number written (up to max), or negative. */
int sbx_cp_people_by_call(void *mem, const char *prefix, uint32_t skip, struct sbx_cp_person *out, uint32_t max);
int sbx_cp_site(void *mem, const char *call, struct sbx_cp_site *out);
int sbx_cp_site_channel(void *mem, const struct sbx_cp_site *site, uint16_t k);
/* Nearest first, up to max (at most 32); ring 0..3 one-degree squares. */
int sbx_cp_near(void *mem, int32_t lat_e6, int32_t lon_e6, int32_t ring, struct sbx_cp_near *out, uint32_t max);
const char *sbx_cp_bad_text(int code);

#ifdef __cplusplus
}
#endif

#endif
