/* ShackBox award-rules engine: one place that knows which contact counts
 * for which award and why not.
 *
 * classify() is stateless: given a contact and an award variant it says
 * whether the contact counts, and if not, one stable reason code. The store
 * records the units worked and confirmed per award slot in memory the
 * caller lends (about 38 kB; sbx_needed_work_*), and saves and loads it as
 * bytes with a version, the log id it is good through, and a CRC. evaluate()
 * gives the one flag to show for a candidate and how many more apply.
 *
 *   void *w = malloc(sbx_needed_work_size());
 *   sbx_needed_work_init(w, sbx_needed_work_size());
 *   // stream the log through, each contact once, in order
 *   sbx_needed_add(w, &contact);
 *   // then, for a decoded station:
 *   uint32_t flag, more, maybe;
 *   sbx_needed_evaluate(w, &cand, on_mask, 1, 0, 0, &flag, &more, &maybe);
 *
 * Nothing here transmits; there is no network code. One task only.
 *
 * The 32 award variants are a bit each in the on-mask (index == the
 * SBX_NA_* numbers below). The reason numbers and flag numbers are stable;
 * the firmware keys its English and Japanese strings off them. */
#ifndef SHACKBOX_NEEDED_H
#define SHACKBOX_NEEDED_H

#include <stdint.h>
#include "shackbox_awards.h" /* sbx_award_qso, SBX_QSL_* */

#ifdef __cplusplus
extern "C" {
#endif

#define SBX_NEEDED_BAD_WORK (-9)

/* Award variants (the index in the on-mask). */
#define SBX_NA_DXCC_MIXED 0
#define SBX_NA_DXCC_CW 1
#define SBX_NA_DXCC_PHONE 2
#define SBX_NA_DXCC_DIGITAL 3
#define SBX_NA_DXCC_SAT 4
#define SBX_NA_DXCC_CHALLENGE 5
#define SBX_NA_DXCC_5BAND 6
#define SBX_NA_WAS_MIXED 7
#define SBX_NA_WAS_CW 8
#define SBX_NA_WAS_PHONE 9
#define SBX_NA_WAS_DIGITAL 10
#define SBX_NA_WAS_RTTY 11
#define SBX_NA_WAS_SAT 12
#define SBX_NA_WAS_TRIPLEPLAY 13
#define SBX_NA_WAS_AMERICA250 14
#define SBX_NA_WAS_5BAND 15
#define SBX_NA_VUCC 16
#define SBX_NA_FFMA 17
#define SBX_NA_WAC_PHONE 18
#define SBX_NA_WAC_CW 19
#define SBX_NA_WAC_DIGITAL 20
#define SBX_NA_WAC_IMAGE 21
#define SBX_NA_WAC_SAT 22
#define SBX_NA_WAZ 23       /* rules not checked: strict defaults */
#define SBX_NA_WPX 24       /* rules not checked: strict defaults */
#define SBX_NA_IOTA 25      /* rules not checked: strict defaults */
#define SBX_NA_USACA 26     /* rules not checked: no county field */
#define SBX_NA_POTA_HUNTER 27
#define SBX_NA_POTA_ACTIVATOR 28
#define SBX_NA_SOTA_CHASER 29
#define SBX_NA_SOTA_ACTIVATOR 30
#define SBX_NA_WWFF 31      /* no WWFF field in the QSO record */
#define SBX_NA_COUNT 32

/* Reason a contact does not count (0 = it counts). Stable numbers. */
#define SBX_REASON_NONE 0
#define SBX_REASON_VIA_REPEATER 1
#define SBX_REASON_VIA_LINK 2 /* hotspot, reflector, internet */
#define SBX_REASON_DV_IS_PHONE 3
#define SBX_REASON_SIXTY_METERS 4
#define SBX_REASON_SAT_ONLY 5
#define SBX_REASON_HF 6 /* VUCC/FFMA start at 6 m */
#define SBX_REASON_BAND_NOT_IN_AWARD 7
#define SBX_REASON_BEFORE_FIRST_DAY 8
#define SBX_REASON_AFTER_LAST_DAY 9
#define SBX_REASON_CONFIRM_NOT_ACCEPTED 10
#define SBX_REASON_OUTSIDE_LOCATION 11
#define SBX_REASON_SHIP_OR_AIRCRAFT 12
#define SBX_REASON_CROSS_BAND 13
#define SBX_REASON_CROSS_MODE 14
#define SBX_REASON_STATE_NOT_KNOWN 15
#define SBX_REASON_NOT_THIS_UNIT 16
#define SBX_REASON_MODE_NOT_IN_AWARD 17
#define SBX_REASON_BAD_CONTACT 18

/* Per-award status from sbx_needed_status. */
#define SBX_STATUS_DOES_NOT_COUNT 0
#define SBX_STATUS_NEW 1
#define SBX_STATUS_NEW_ON_BAND 2
#define SBX_STATUS_NEW_ON_MODE 3
#define SBX_STATUS_NEW_ON_BAND_AND_MODE 4
#define SBX_STATUS_WORKED_NOT_CONFIRMED 5
#define SBX_STATUS_CONFIRMED 6

/* The one flag to show, highest first (from sbx_needed_evaluate). */
#define SBX_FLAG_NONE 0
#define SBX_FLAG_NEW_ENTITY 1
#define SBX_FLAG_NEW_ZONE 2 /* CQ zone or continent */
#define SBX_FLAG_NEW_STATE 3
#define SBX_FLAG_NEW_ENTITY_BM 4 /* worked entity, new on band or mode */
#define SBX_FLAG_NEW_STATE_BM 5
#define SBX_FLAG_NEW_GRID 6 /* VUCC band, or FFMA */
#define SBX_FLAG_NEW_IOTA 7
#define SBX_FLAG_NEW_REFERENCE 8 /* park, summit */
#define SBX_FLAG_NEW_PREFIX 9
#define SBX_FLAG_MAYBE_STATE 10 /* a guessed state: never the "new" flag */
#define SBX_FLAG_WORKED_NOT_CONFIRMED 11
#define SBX_FLAG_WANTED_CALL 12

/* A contact to classify or evaluate: a QSO plus what one QSO cannot carry.
 * Positions are microdegrees; *_known 0 means "no position". */
typedef struct {
    sbx_award_qso qso;
    int cross_band; /* non-zero: different bands each way */
    int cross_mode; /* non-zero: we and they used different modes */
    int32_t here_lat_e6;
    int32_t here_lon_e6;
    int here_known;
    int32_t home_lat_e6;
    int32_t home_lon_e6;
    int home_known;
    char cont[3]; /* their continent, "EU" (WAC); "" not known */
} sbx_needed_contact;

/* classify: 0 if the contact counts for the award (0.. SBX_NA_COUNT-1),
 * else a SBX_REASON_*. want non-zero asks about a confirmed credit. */
int sbx_needed_classify(const sbx_needed_contact *c, uint32_t award, int want);

/* The store in caller-lent memory. */
uint32_t sbx_needed_work_size(void);
int sbx_needed_work_init(void *mem, uint32_t len);
void sbx_needed_work_done(void *work);
void sbx_needed_clear(void *work);
void sbx_needed_set_log_id(void *work, uint32_t id);
uint32_t sbx_needed_log_id(void *work);
/* The caller's own check value of that log, saved with the store. */
void sbx_needed_set_log_sum(void *work, uint32_t sum);
uint32_t sbx_needed_log_sum(void *work);
/* The lists that ran out of room, a bit each (0 none): 1 VUCC grids, 2 FFMA
 * grids, 4 references, 8 IOTA, 16 prefixes. A full list never says "new". */
uint32_t sbx_needed_full(void *work);

/* Fold a contact into the store (0 ok, -1 bad contact, -9 bad area). */
int sbx_needed_add(void *work, const sbx_needed_contact *c);

/* Where a contact stands for one award: a SBX_STATUS_* (-1 bad). */
int sbx_needed_status(void *work, const sbx_needed_contact *c, uint32_t award);

/* Evaluate a candidate against the awards in on_mask. Writes the one flag,
 * how many more apply, and (for a guessed state) how many possible states
 * are new. maybe_states is a comma list of two-letter codes, used only when
 * state_sure is 0. Returns 0, or -1 on a bad contact. */
int sbx_needed_evaluate(void *work, const sbx_needed_contact *c, uint32_t on_mask,
                        int state_sure, const char *maybe_states, int wanted,
                        uint32_t *out_flag, uint32_t *out_more, uint32_t *out_maybe);

/* Read an AWARDS.TXT file; returns the on-mask (bit per award index). */
uint32_t sbx_needed_read_awards(const uint8_t *text, uint32_t len);

/* Save / load the store. save returns the length (or -1 too small, -9 bad
 * area); load returns 1 ok, 0 refused (store left unchanged), -9 bad area. */
uint32_t sbx_needed_max_bytes(void);
int sbx_needed_save(void *work, uint8_t *out, uint32_t cap);
int sbx_needed_load(void *work, const uint8_t *bytes, uint32_t len);

/* The award table. */
uint32_t sbx_needed_award_count(void);
int sbx_needed_award_checked(uint32_t award); /* 1 checked, 0 strict, -1 bad */

/* English text of a reason code into out (cap bytes, NUL-terminated);
 * returns the text length, -1 for a null buffer. */
int sbx_needed_reason_text(uint32_t code, uint8_t *out, uint32_t cap);

#ifdef __cplusplus
}
#endif

#endif /* SHACKBOX_NEEDED_H */
