/* ShackBox award tracking: DXCC, WAS, WAZ, VUCC, IOTA, POTA and SOTA.
 *
 * Everything lives in memory the caller lends; there is no static state.
 *
 *   void *w = malloc(sbx_awards_work_size());
 *   sbx_awards_work_init(w, sbx_awards_work_size());
 *   // optional: the operator's prefix table from the card: our own
 *   // format (docs/LOGSYNC.md) or the Country Files cty.csv
 *   // (sbx_awards_cty_size / sbx_awards_cty_load)
 *   uint32_t n = sbx_awards_table_size(text, len);
 *   void *tm = malloc(n);
 *   sbx_awards_table_load(w, text, len, tm, n, &line, &kind);
 *   // stream the log through
 *   sbx_awards_add_adif(w, chunk, chunk_len);  // whole records per chunk
 *   sbx_awards_count(w, SBX_AWARD_DXCC, SBX_SLOT_MIXED, 1);
 *
 * Keep `text` and the table memory unchanged while the table is loaded.
 * Slots: 0 mixed, 1 CW, 2 phone, 3 data, then 4 + band index
 * (sbx_awards_band_slot("20M")). One task only. */
#ifndef SHACKBOX_AWARDS_H
#define SHACKBOX_AWARDS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SBX_AWARDS_BAD_WORK (-9)

#define SBX_AWARD_DXCC 0
#define SBX_AWARD_WAS 1
#define SBX_AWARD_WAZ 2
#define SBX_AWARD_VUCC 3
#define SBX_AWARD_IOTA 4
#define SBX_AWARD_POTA_HUNTER 5
#define SBX_AWARD_POTA_ACTIVATOR 6 /* confirmed=1 asks for parks activated */
#define SBX_AWARD_SOTA_CHASER 7
#define SBX_AWARD_SOTA_ACTIVATOR 8 /* confirmed=1 asks for summits activated */

#define SBX_SLOT_MIXED 0
#define SBX_SLOT_CW 1
#define SBX_SLOT_PHONE 2
#define SBX_SLOT_DATA 3

#define SBX_QSL_CARD 1
#define SBX_QSL_LOTW 2
#define SBX_QSL_EQSL 4

#define SBX_NEW_DXCC (1u << 0)
#define SBX_NEW_DXCC_BAND (1u << 1)
#define SBX_NEW_DXCC_MODE (1u << 2)
#define SBX_NEW_ZONE (1u << 3)
#define SBX_NEW_STATE (1u << 4)
#define SBX_NEW_GRID (1u << 5)
#define SBX_NEW_IOTA (1u << 6)
#define SBX_NEW_PARK (1u << 7)
#define SBX_NEW_SUMMIT (1u << 8)
#define SBX_NEW_ACTIVATION (1u << 9) /* add only: made an activation valid */
#define SBX_NOT_COUNTED (1u << 31)   /* add only: bad call or relayed contact */

/* A contact. Strings may be NULL (empty). */
typedef struct {
    const char *call;
    uint32_t date;    /* UTC YYYYMMDD */
    uint32_t time;    /* UTC HHMMSS */
    uint32_t freq_hz; /* 0 = not known: give band */
    const char *band; /* ADIF band name, "20M" */
    const char *mode;
    const char *grid;
    const char *state;   /* US state for WAS */
    const char *iota;    /* "NA-001" */
    const char *pota;    /* their parks, "K-0001,K-0002" */
    const char *my_pota; /* our parks when activating */
    const char *sota;    /* their summit */
    const char *my_sota; /* our summit when activating */
    const char *vucc;    /* their VUCC_GRIDS on a line or corner */
    const char *prop;    /* ADIF PROP_MODE: "SAT"; RPT/INTERNET count for nothing */
    uint32_t id;         /* ShackBox contact number, 0 = none */
    uint16_t dxcc;       /* ADIF entity code, 0 = look the call up */
    uint8_t cqz;
    uint8_t ituz;
    uint8_t qsl;         /* SBX_QSL_* */
} sbx_award_qso;

typedef struct {
    uint16_t dxcc;
    uint16_t entity; /* index in the table, for sbx_awards_entity_name */
    uint8_t cq;
    uint8_t itu;
    char cont[3];
} sbx_award_entity;

/* A decode, spot or heard station. Strings may be NULL. */
typedef struct {
    const char *call;
    int band_slot;  /* sbx_awards_band_slot(), or -1 */
    int mode_group; /* 1 CW, 2 phone, 3 data, 0 unknown */
    const char *grid;
    const char *park;
    const char *summit;
    const char *state;
    const char *iota;
} sbx_award_cand;

uint32_t sbx_awards_work_size(void);
int      sbx_awards_work_init(void *mem, uint32_t len);   /* 0, -1 NULL, -2 small */
void     sbx_awards_work_done(void *work);

/* Table index memory for `text`; 0 if empty. */
uint32_t sbx_awards_table_size(const uint8_t *text, uint32_t len);
/* Entities loaded, or -1 NULL, -2 memory too small, -3 bad line (*err_line,
 * *err_kind: 1 unknown line, 2 bad entity, 3 prefix before entity, 4 bad
 * prefix, 5 too many, 6 too big). */
int  sbx_awards_table_load(void *work, const uint8_t *text, uint32_t len, void *mem, uint32_t mem_len,
                           uint32_t *err_line, int *err_kind);
void sbx_awards_table_unload(void *work);
/* 0, -1 not a call, -2 maritime/aeronautical mobile, -3 not found, -4 no table. */
int  sbx_awards_lookup(void *work, const char *call, sbx_award_entity *out);
int  sbx_awards_entity_name(void *work, uint32_t entity, char *out, uint32_t cap);

uint32_t sbx_awards_add(void *work, const sbx_award_qso *q);         /* SBX_NEW_* bits */
uint32_t sbx_awards_add_adif(void *work, const uint8_t *text, uint32_t len); /* records read */
void     sbx_awards_clear(void *work);
/* Confirmations an award accepts (default card | LoTW). 0 or -1. */
int      sbx_awards_set_accept(void *work, uint32_t award, uint32_t qsl_mask);

int      sbx_awards_band_slot(const char *band); /* 4 + band index, or -1 */
uint32_t sbx_awards_slots(void);
uint32_t sbx_awards_count(void *work, uint32_t award, uint32_t slot, int confirmed);
uint32_t sbx_awards_goal(uint32_t award, uint32_t slot);
/* The nth still needed for DXCC (entity name, needs a table), WAS (state)
 * or WAZ (zone): length, or -1 past the end. */
int      sbx_awards_needed(void *work, uint32_t award, uint32_t slot, int confirmed, uint32_t n,
                           char *out, uint32_t cap);
uint32_t sbx_awards_new_one(void *work, const sbx_award_cand *c);  /* SBX_NEW_* bits */
uint32_t sbx_awards_progress(void *work, int sota, const char *reference, uint32_t date);
/* Items that did not fit (counts then too low); contacts counted/skipped. */
uint32_t sbx_awards_totals(void *work, uint32_t *counted, uint32_t *skipped);

/* The Country Files cty.csv (AD1C, MIT licence) as the prefix table, the
 * operator's card file; exact_calls 0 leaves out the "=CALL" entries
 * (about 4800 prefixes instead of about 8900 keys: 12 bytes each on the
 * ARM). Returns and errors as sbx_awards_table_load. */
uint32_t sbx_awards_cty_size(const uint8_t *text, uint32_t len, int exact_calls);
int      sbx_awards_cty_load(void *work, const uint8_t *text, uint32_t len, int exact_calls,
                             void *mem, uint32_t mem_len, uint32_t *err_line, int *err_kind);

/* The DXCC entity list ships (ADIF 3.1.8: 340 current, 62 deleted). */
int      sbx_awards_dxcc_status(uint32_t code);  /* 1 current, 2 deleted, 0 not listed */
int      sbx_awards_dxcc_name(uint32_t code, char *out, uint32_t cap); /* length or -1 */
/* Current (deleted 0) or deleted entities in a slot, worked or confirmed. */
uint32_t sbx_awards_dxcc_count(void *work, uint32_t slot, int confirmed, int deleted);
/* Code of the nth current entity still needed; 0 past the end. No table needed. */
uint32_t sbx_awards_dxcc_needed(void *work, uint32_t slot, int confirmed, uint32_t n);
/* SBX_NEW_DXCC* bits for a known entity code (band_slot -1, mode_group 0: unknown). */
uint32_t sbx_awards_new_dxcc(void *work, uint32_t code, int band_slot, int mode_group);

#ifdef __cplusplus
}
#endif
#endif
