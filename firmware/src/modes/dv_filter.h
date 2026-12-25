/* The receive filters of the digital voice modes other than D-STAR, and
 * what each last heard (dv_filter.c), for SET > DV Modes (app/dvmode_ui.c).
 *
 * The filters are read by the receivers (dmr.c, ysf.c, p25.c, nxdn.c,
 * m17.c) in the vocoders' task, and set by the gui task from the settings;
 * each is a word or two compared, nothing more, on the receive path. Their
 * "any" values are the receivers' behaviour before there were filters:
 * every call on the channel is played.
 *
 *   DMR   colour code (any, 0..15): data bursts' slot type and the voice
 *         bursts' EMB; with one set, a late entry starts at the first EMB
 *         (burst B) instead of the sync of burst A;
 *         timeslot (both, 1, 2);
 *         talk group (any, 1..16777215): only group calls to it, a call
 *         played once its LC (the header's, or the embedded one) says so;
 *         with a talk group set, the RX group list adds up to
 *         DVF_DMR_GROUP_MORE more talk groups heard as well (with the talk
 *         group ANY it is kept but not used: every call plays);
 *   YSF   DG-ID (0 all, as Yaesu's radios, 1..99): the FICH's SQ code;
 *   P25   NAC (any, 000..FFF; F7E also any, as TIA-102.BAAA says);
 *   NXDN  RAN (0 any, 1..63): the SACCH's; a call starts on a SACCH;
 *   M17   CAN (any, 0..15): the LSF's TYPE bits 7..10.
 */
#ifndef DV_FILTER_H
#define DV_FILTER_H
#include <stdint.h>

#define DVF_P25_NAC_ANY 0xF7E           /* P25: "any NAC", the standard's */
#define DVF_DMR_TG_MAX  0xFFFFFFu       /* 24-bit IDs */
#define DVF_DMR_GROUP_MORE 3            /* the RX group list: talk groups besides dmr_tg */

struct dv_filter {
    int dmr_cc;                         /* -1 any, 0..15 */
    int dmr_ts;                         /* 0 both, 1, 2 */
    uint32_t dmr_tg;                    /* 0 any call; else group calls to it only */
    int ysf_dgid;                       /* 0 all, 1..99 */
    int p25_nac;                        /* -1 any, 0..0xFFF */
    int nxdn_ran;                       /* 0 any, 1..63 */
    int m17_can;                        /* -1 any, 0..15 */
    /* DMR's RX group list (settings dv_dmr_tg_more): more talk groups
     * heard while dmr_tg is set; 0 an empty place */
    uint32_t dmr_tg_more[DVF_DMR_GROUP_MORE];
};
extern struct dv_filter dv_filter;

/* the checks, each a comparison or two */
int dvf_dmr_ts_ok(const struct dv_filter *f, int ts);  /* ts: 0 timeslot 1, 1 timeslot 2 */
int dvf_dmr_cc_ok(const struct dv_filter *f, int cc);
int dvf_dmr_tg_on(const struct dv_filter *f);           /* a call waits for its LC */
int dvf_dmr_lc_ok(const struct dv_filter *f, int group, uint32_t dst);
int dvf_ysf_ok(const struct dv_filter *f, int dgid);
int dvf_p25_ok(const struct dv_filter *f, int nac);
int dvf_nxdn_ok(const struct dv_filter *f, int ran);
int dvf_m17_ok(const struct dv_filter *f, int can);
/* an M17 LSF's channel access number (its TYPE, bytes 12 and 13) */
int dvf_m17_can(const uint8_t *lsf);

/* the modes, as the pages are */
enum { DVF_DMR, DVF_YSF, DVF_P25, DVF_NXDN, DVF_M17, DVF_N };

#define DVF_CALL_LEN 12
/* what a mode's receiver last heard (written by its receiver, read by the
 * page: a field may be a frame old, never past its end) */
struct dv_heard {
    uint32_t seen;                      /* times something below was set: the page redraws */
    uint32_t passed, blocked;           /* calls (or frames) the filter let through, held back */
    int code;                           /* CC, DG-ID, NAC, RAN, CAN; -1 none yet */
    int ts;                             /* DMR: the timeslot heard, 1 or 2; 0 none */
    int ids;                            /* 1: src, dst, group hold an LC's IDs */
    uint32_t src, dst;
    int group;                          /* dst is a talk group */
    char src_call[DVF_CALL_LEN], dst_call[DVF_CALL_LEN];   /* YSF, M17; "" none */
    uint32_t codes;                     /* times a code was decoded, the same one too (radio.h radio_dmr_cc) */
};
extern struct dv_heard dv_heard[DVF_N];
/* DMR's color codes decoded so far, counted; *@cc the last, -1 none (the radio task: radio_dmr_cc) */
uint32_t dvf_dmr_codes(int *cc);

void dvf_heard_code(int mode, int code);
void dvf_heard_ts(int ts);              /* DMR: 1 or 2 */
void dvf_heard_ids(int mode, int group, uint32_t src, uint32_t dst);
void dvf_heard_call(int mode, int dst, const char *s);  /* dst: 1 the destination, 0 the caller */
void dvf_heard_pass(int mode, int passed);

/* the settings' fields (rtos/settings.h, dv_*) into the filters, a value
 * out of range taken as "any"; and back */
struct settings;
void dvf_load(struct dv_filter *f, const struct settings *s);
void dvf_store(const struct dv_filter *f, struct settings *s);

/* the page's fields */
enum { DVF_F_DMR_CC, DVF_F_DMR_TS, DVF_F_DMR_TG, DVF_F_YSF_DGID, DVF_F_P25_NAC, DVF_F_NXDN_RAN,
       DVF_F_M17_CAN, DVF_F_N };
int dvf_get(const struct dv_filter *f, int field);
/* @v into the field, kept in range (out of it: "any") */
void dvf_set(struct dv_filter *f, int field, int v);
/* the value @steps on (- back), wrapping through "any" */
int dvf_step(int field, int v, int steps);
int dvf_any(int field);                 /* the field's "any" value */
/* what was heard into the field: 1, or 0 when nothing to take (nothing heard,
 * DMR's TG not a group call) */
int dvf_use_heard(struct dv_filter *f, int field, const struct dv_heard *h);
/* the value as shown: "ANY", "ALL", "BOTH", "5", "293" (P25 hex) */
void dvf_text(int field, int v, char *out, int size);

/* DMR's RX group list (SET > DV Modes > DMR, its GROUP key). _parse: the
 * entry's text, talk groups 1..DVF_DMR_TG_MAX apart by spaces or '/', at
 * most DVF_DMR_GROUP_MORE; "" or "-" an empty list. 0 and @f's list
 * replaced (empty places last); -1 (anything else: a letter, a number out
 * of range, one too many) and @f unchanged. _text: the list as the entry
 * takes it back ("9 91"), "-" when empty. _count: its talk groups. */
int dvf_group_parse(struct dv_filter *f, const char *text);
void dvf_group_text(const struct dv_filter *f, char *out, int size);
int dvf_group_count(const struct dv_filter *f);

#endif
