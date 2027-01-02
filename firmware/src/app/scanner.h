/* SCANNER (scanner.c): conventional scanning of a channel list for public
 * safety listening, receive only (docs/SCANNER.md). Nothing here keys,
 * transmits or touches a transmit setting: it only says where to tune.
 *
 * The list: the user's own SCANNER.CSV on the card (sd_paths.h), read a
 * piece at a time with scanner_rd_*, or the memory channels
 * (scanner_list_from_mem) when there is no file, or what SOURCE says
 * (struct scanner_src; scanner_sets.h). No agency's frequencies are
 * shipped. A line of the file:
 *
 *   # a comment; the header line (FREQUENCY first) is skipped too
 *   FREQUENCY,MODE,NAME,GROUP,PRIORITY,LOCKOUT
 *   155.475000,FM,County Fire Disp,FIRE,1,0
 *
 * or a time:
 *
 *   SET,RESUME_S,3
 *
 * FREQUENCY in MHz (up to 6 decimals; in Hz without a '.'); MODE one of
 * FM AM P25 DMR NXDN NXDN-N DV (also D-STAR, DSTAR) YSF, or AUTO (also
 * DIGITAL: the mode found on the air, scanner_detect); NAME up to
 * SCNR_NAME characters (more are cut), in double quotes if it has a
 * comma; GROUP up to SCNR_GNAME characters, kept in capitals, empty is
 * OTHER, at most SCNR_GROUPS different; PRIORITY and LOCKOUT 1/Y/YES or
 * 0/N/NO or empty, may be left off; CODE (a seventh column, may be left
 * off) the digital channel's own code (scanner_parse_code). A bad line is
 * skipped and counted (the first SCNR_FIRST kept with their line and
 * reason). SET lines set the scan's times (scanner_cfg, the names below).
 *
 * The cellular bands (824-849 and 869-894 MHz) are never scanned:
 * scanner_hz_blocked() refuses them in the file, in the memory list, when
 * a channel is chosen and again before each tune.
 *
 * The scan: like scan.c, a state machine driven by scanner_poll() with
 * the time and the squelch, the same on the radio and in the tests
 * (tests/test_scanner.c). Each channel: tuned, settled, listened to for
 * the dwell; left as soon as the DSP's readings say that nothing is there
 * (scan_look.h, fed by the caller), unless the list asks for a longer
 * dwell than SCNR_DWELL_MS: that is given in full. The squelch open: received (SCNR_EV_HEARD) until it has
 * been shut the resume delay, then on (SCNR_EV_ENDED). Also:
 *
 *   - groups on and off (scanner_group_set): only channels of groups
 *     that are on are scanned;
 *   - lockout (the file's flag, or scanner_lockout on the channel now):
 *     never stopped on; scanner_unlock_all clears them (not the file);
 *   - priority: the first usable channel flagged PRIORITY is looked at
 *     every pri_ms, also while another channel is being received or
 *     held; a signal there takes over;
 *   - hold (scanner_hold): stays on the channel now (priority still
 *     checked);
 *   - a carrier that stays open busy_ms (not held) is left and skipped
 *     for skip_ms;
 *   - scanner_skip: leave the channel now, skipped for a while (the UI
 *     uses it for a call the decoder flags encrypted: never decoded).
 *
 * Several lists at once (#293): the lists and the built-in sets that are
 * ON go into one struct scanner_list, a part each (struct scanner_from:
 * its channels, its groups, its times), and are scanned as one pass.
 * Each part keeps its own groups, lockouts and SET times; the priority
 * channel is the first usable one of them all. A channel that is in two
 * parts (the same frequency, mode and code) is scanned once: as the first
 * part's whose group of it is on; locked out in one of them, it is not
 * scanned while that one is on.
 *
 * The heard log: a CSV line for each reception (scanner_log_line), see
 * SCNR_LOG_HEAD. */
#ifndef SCANNER_H
#define SCANNER_H

#include <stdint.h>
#include "scan_look.h"

#define SCNR_MAX_CH     200             /* channels in a list */
#define SCNR_GROUPS     8               /* ... and its groups */
#define SCNR_LISTS      9               /* lists: SCANNER.CSV and eight more */
#define SCNR_LIST_NAME  8               /* NAME of NAME.CSV */
#define SCNR_LIST_FIRST "SCANNER"       /* the first list's */
#define SCNR_LISTS_CH   600             /* channels in all the lists that are on */
#define SCNR_ALL_CH     700             /* ... and the built-in sets' named ones */
#define SCNR_ALL_GROUPS 96              /* nine lists' eight, and the sets' */
#define SCNR_FROMS      16              /* parts: the lists, then the sets (scanner_sets.h) */
#define SCNR_NAME       16
#define SCNR_GNAME      10
#define SCNR_LINE       160             /* a file line's bytes kept; longer: skipped */
#define SCNR_FIRST      3               /* bad lines' reasons kept */

#define SCNR_SETTLE_MS  100
#define SCNR_DWELL_MS   150             /* each channel listened to, the squelch shut */
#define SCNR_TUNE_MS    1000
#define SCNR_RESUME_MS  2000            /* the resume delay, after the squelch shuts */
#define SCNR_PRI_MS     2000            /* the priority channel looked at this often */
#define SCNR_BUSY_MS    60000           /* a carrier open this long (not held): left */
#define SCNR_SKIP_MS    60000           /* ... and skipped this long */
#define SCNR_SKIPS      4               /* channels skipped at once; the oldest makes room */
#define SCNR_OTHER_MS   10000           /* a call with another code: the channel left this long */

/* a channel's flags */
#define SCNR_PRI   1
#define SCNR_LOCK  2
#define SCNR_AUTO  4                    /* MODE AUTO: mode is the digital one found (or tried) last */
#define SCNR_ANALOG 8                   /* ... tuned in FM: looked at, or none synced (scanner_ch_mode) */
#define SCNR_TWIN  16                   /* another part has the same channel (scanner_list_twins) */

/* AUTO channels: looked at in FM, for its squelch (a digital mode has
 * none), as fast as any FM channel. Once it opens the decoders are tried in
 * turn (scanner_detect), each SCNR_TRY_MS from when the radio is in its
 * mode, until one has synced; none of them: FM (analog, or a mode not
 * known) for the rest of the reception */
#define SCNR_TRY_MS 600

struct scanner_ch {
    uint32_t hz;
    int8_t mode;                        /* RADIO_* */
    uint8_t group;                      /* 0 .. n_groups - 1 */
    uint8_t flags;                      /* SCNR_PRI | SCNR_LOCK */
    char name[SCNR_NAME + 1];
};

/* why a line was skipped */
enum { SCNR_W_OK, SCNR_W_FREQ, SCNR_W_RANGE, SCNR_W_MODE, SCNR_W_GROUP, SCNR_W_FLAG, SCNR_W_FULL,
       SCNR_W_LONG, SCNR_W_CELL, SCNR_W_SET, SCNR_W_CODE, SCNR_W_N };

struct scanner_bad {
    int line, why;
};

/* the scan's times (scanner_cfg_default; a list's SET lines change them) */
struct scanner_cfg {
    uint32_t pri_ms, busy_ms, skip_ms, resume_ms, dwell_ms;     /* busy_ms 0: never left */
};

/* a SET line's names, their units and ranges (docs/SCANNER.md):
 * DWELL_MS 50..5000, RESUME_S 0..60, PRIORITY_S 1..60, BUSY_S 0 (never)
 * or 10..3600, SKIP_S 5..3600 */

/* a digital channel's code (scanner_list.code[]): 0 any; else
 * SCNR_CODE_ON with P25's NAC in bits 0..11, DMR's colour code in 0..3
 * and its timeslot in 4..5 (0 either), NXDN's RAN in 0..5 */
#define SCNR_CODE_ON 0x8000u
#define SCNR_CODE_TEXT 16                /* scanner_code_text's room */

/* a run of channels a step apart, worked out as the scan comes to them
 * (a band of hundreds takes no room in ch[]): each named by its frequency.
 * step3 is the step in thirds of a hertz, so 8.33 kHz (25/3) is exact */
#define SCNR_BANDS   16                 /* every set of a region at once: 14 */
#define SCNR_BAND_CH 2400               /* channels in all a list's bands: 118-137 MHz at 8.33 kHz fits */
struct scanner_band {
    uint32_t lo, step3;
    uint16_t n;
    int8_t mode;
    uint8_t group;
};

/* one part of a list made of several: a list of the card's, or a set */
struct scanner_from {
    char name[12];                      /* "FIRE", "2 m FM": for the screen */
    uint8_t id;                         /* the caller's number for it */
    uint8_t g0, n_g;                    /* its groups: group[g0] and on */
    uint16_t c0, n_c;                   /* its channels written out: ch[c0] and on */
    uint16_t n;                         /* all its channels, its bands' too */
    uint16_t bad;                       /* its lines skipped */
    uint16_t list_sig, group_sig;       /* as read (struct scanner_keep) */
    struct scanner_cfg cfg;             /* its times */
};

/* n channels: first those written out (ch[], all of them when there is no
 * band), then the bands' one after another */
struct scanner_list {
    struct scanner_ch ch[SCNR_ALL_CH];
    struct scanner_band band[SCNR_BANDS];
    int n_bands;
    uint8_t band_lock[(SCNR_BAND_CH + 7) / 8];  /* the bands' channels locked out, a bit each */
    uint8_t band_twin[(SCNR_BAND_CH + 7) / 8];  /* ... and those ch[] has too */
    struct scanner_ch band_ch;          /* the one scanner_cur gave last */
    uint16_t code[SCNR_ALL_CH];         /* each channel's code, 0 any */
    struct scanner_cfg cfg;             /* the defaults and the file's SET lines */
    int n;
    char group[SCNR_ALL_GROUPS][SCNR_GNAME + 1];
    int n_groups;
    int c0, g0;                         /* where the part being filled begins */
    struct scanner_from from[SCNR_FROMS];
    int n_from;                         /* 0: one list, not made of parts */
    uint8_t group_from[SCNR_ALL_GROUPS];        /* each group's part */
    int rows;                           /* lines with a channel on them, good or bad */
    int bad;                            /* of them skipped */
    int n_first;
    struct scanner_bad first[SCNR_FIRST];
};

/* the reader of the file, fed as the bytes come off the card */
struct scanner_rd {
    struct scanner_list *l;
    int (*can_tune)(uint32_t hz);
    int line;                           /* the line now, from 1 */
    int len, over;                      /* its bytes kept; it was longer than SCNR_LINE */
    int bom;                            /* bytes of a UTF-8 BOM matched (only at the start) */
    char buf[SCNR_LINE + 1];
};

/* @l emptied, its times the defaults */
void scanner_list_clear(struct scanner_list *l);
/* @l emptied, then ready for the file; @can_tune: 1 for a frequency the
 * receiver covers (radio_can_tune) */
void scanner_rd_init(struct scanner_rd *rd, struct scanner_list *l, int (*can_tune)(uint32_t hz));
/* the same, @l not emptied: a list after what is in it (scanner_from_begin) */
void scanner_rd_more(struct scanner_rd *rd, struct scanner_list *l, int (*can_tune)(uint32_t hz));
void scanner_rd_feed(struct scanner_rd *rd, const char *p, int n);
void scanner_rd_end(struct scanner_rd *rd);         /* the last line without a line end */
/* the memory channels (memory_get, MEM_N of them) in the modes a scanner
 * takes, group MEMORY, into @l (emptied first): how many */
struct mem_ch;
int scanner_list_from_mem(struct scanner_list *l, int (*get)(int ch, struct mem_ch *out), int n_mem);
/* @l's channels (scanner_list_from_mem's) in groups by band instead of
 * one: HF, LOW VHF, AIR, 2 M, WX (162.400-162.550), VHF, 70 CM, UHF, those
 * there are, in that order; so the weather, say, is turned off by one key */
void scanner_group_by_band(struct scanner_list *l);

/* what is scanned: the SOURCE key. The numbers are the settings': none is
 * given another meaning. SCNR_SRC_SET + SCNR_SET_*: a built-in receive set */
enum { SCNR_SRC_FILE, SCNR_SRC_MEM, SCNR_SRC_BAND, SCNR_SRC_SET };
struct scanner_src {
    uint8_t kind;
    int8_t mode;                        /* the band's: the mode it is scanned in */
    uint32_t lo, hi, step3;             /* the band's; lo 0: none given yet */
};

/* A list made of parts: scanner_list_clear, then for each part
 * scanner_from_begin, its channels (scanner_rd_more, scanner_ch_add) and
 * scanner_from_end; the bands after all of them, each with l->g0 its
 * part's (scanner_sets_add); then scanner_list_twins once. _begin: 0, or
 * -1 with SCNR_FROMS there already; _drop instead of _end: as if it had
 * not begun (its file could not be read through). */
int scanner_from_begin(struct scanner_list *l, int id, const char *name);
void scanner_from_end(struct scanner_list *l);
void scanner_from_drop(struct scanner_list *l);
/* the channels two parts have, marked: how many there are too many */
int scanner_list_twins(struct scanner_list *l);
/* the part with the caller's number @id, or the one group @g is of: or 0 */
const struct scanner_from *scanner_from_id(const struct scanner_list *l, int id);
const struct scanner_from *scanner_from_group(const struct scanner_list *l, int g);

/* a group of @l named @g (capitals, cut; "" OTHER), made if new: its
 * number, or -1 with SCNR_GROUPS there already (in the part being filled) */
int scanner_group_add(struct scanner_list *l, const char *g);
/* a channel, a band of @n from @lo, added to @l: 0, or -1 when it does not
 * fit (or a channel is added after a band). @step3 as struct scanner_band */
int scanner_ch_add(struct scanner_list *l, uint32_t hz, int mode, const char *name, const char *group);
int scanner_band_add(struct scanner_list *l, uint32_t lo, uint32_t step3, int n, int mode, const char *group);
/* a mode's name as the file has it: RADIO_*, or -1 (not one a scanner takes) */
int scanner_parse_mode(const char *s);
int scanner_mode_ok(int mode);          /* RADIO_* is one a scanner takes */
/* MHz ("155.475") or Hz ("155475000") into *@hz: 1, or 0 */
int scanner_parse_hz(const char *s, uint32_t *hz);
const char *scanner_why_name(int why);              /* "frequency", "mode" ... */
/* 1 for a frequency in the cellular bands (824-849, 869-894 MHz): never
 * scanned */
int scanner_hz_blocked(uint32_t hz);
/* a CODE column for a channel in @mode into *@code: 1, or 0 if not one
 * (empty: 0, any). P25: the NAC in hex, 000..FFF ("293", "0x293"); DMR:
 * the colour code 0..15, and a timeslot after a slash ("1/2"); NXDN: the
 * RAN 1..63 (0 is what the decoder says when it has none). Other modes
 * take none. */
int scanner_parse_code(int mode, const char *s, uint16_t *code);
/* the code a call of @mode carries, from call_rx's x1 and x2 (DMR:
 * timeslot, colour code; NXDN: RAN; P25: the NAC's two bytes): SCNR_CODE_ON
 * and the code, or 0 if it says none */
uint16_t scanner_code_heard(int mode, int x1, int x2);
/* @heard (scanner_code_heard, 0 none) on a channel of @mode whose code is
 * @want: 1 if it may be the channel's (no code set, none heard, the same;
 * DMR: the colour code, and the timeslot if @want has one), 0 not */
int scanner_code_match(int mode, uint16_t want, uint16_t heard);
/* @code as the page and the log show it ("NAC 293", "CC 1 TS 2", "RAN 5";
 * "" for none) into @out (SCNR_CODE_TEXT): its length */
int scanner_code_text(char *out, int mode, uint16_t code);

/* what a reception on a digital channel is, from the decoder's counters
 * since it began */
enum { SCNR_K_NONE, SCNR_K_VOICE, SCNR_K_DATA, SCNR_K_NOSYNC, SCNR_K_N };
#define SCNR_NOSYNC_MS 1000             /* open this long without a sync: NO SYNC */
/* @syncs frames synced and @voice voice frames since the reception began,
 * @ms ago; @mode's decoder: SCNR_K_* (NONE: not a mode told apart, or not
 * known yet) */
int scanner_kind(int mode, uint32_t syncs, uint32_t voice, uint32_t ms);
const char *scanner_kind_name(int kind);            /* "voice", "data", "nosync", "" */

/* ---- the scan ---- */
enum scanner_state { SCNR_OFF, SCNR_EMPTY, SCNR_TUNING, SCNR_WAITING, SCNR_SETTLING, SCNR_LISTENING,
                     SCNR_RECEIVING };

/* scanner_poll's answer, bits */
#define SCNR_EV_TUNE  1                 /* tune to *hz, *mode */
#define SCNR_EV_HEARD 2                 /* a reception began on cur */
#define SCNR_EV_ENDED 4                 /* one ended: on ended_ch, ended_ms long */

struct scanner {
    struct scanner_list *l;
    struct scanner_cfg cfg;
    uint16_t list_sig, group_sig;       /* the list's, as read (scanner_init) */
    enum scanner_state state;
    uint8_t on[SCNR_ALL_GROUPS];        /* a group scanned */
    int cur;                            /* the channel tuned (or going to be) */
    int hold;                           /* the user's HOLD */
    int pri_look;                       /* cur is a look at the priority channel */
    int ret, ret_rx;                    /* ... the channel to go back to, receiving there */
    uint32_t t;                         /* when the state began (LISTENING: or would have, by the times alone) */
    struct scan_look look;              /* what the readings say of cur */
    uint32_t last_open;                 /* receiving: the squelch last open */
    uint32_t rx_start;                  /* receiving: since */
    uint32_t ret_start;                 /* ret's reception: since */
    uint32_t ret_carrier;               /* ... its carrier: since */
    uint32_t ret_shut;                  /* ... and how long its squelch was shut then */
    uint32_t pri_due;                   /* the next look at the priority channel */
    int skip_ch[SCNR_SKIPS];            /* -1 none */
    uint32_t skip_until[SCNR_SKIPS];
    int ev;                             /* events waiting for scanner_poll */
    int ended_ch;
    uint32_t ended_ms;
    /* an AUTO channel's reception: scanner_detect */
    uint8_t det;                        /* 0 not begun, 1 trying, 2 found (or FM) */
    uint8_t det_n;                      /* modes tried after the first */
    int8_t det_first;                   /* the mode tried first */
    uint32_t det_t;                     /* the mode now tried: since */
    uint32_t det_ask;                   /* the radio last asked to tune */
};

/* the defaults above */
void scanner_cfg_default(struct scanner_cfg *c);
/* ready on @l (every group on), not running */
void scanner_init(struct scanner *s, struct scanner_list *l, const struct scanner_cfg *cfg);
/* from the top of the list: 0, or -1 if nothing is scanned (it waits in
 * SCNR_EMPTY, running, until a group comes on) */
int scanner_start(struct scanner *s, uint32_t now);
void scanner_stop(struct scanner *s);
int scanner_running(const struct scanner *s);
/* every few ms: the radio on @hz_now (0 not known), its squelch @open.
 * SCNR_EV_* bits; with SCNR_EV_TUNE, *@hz and *@mode */
int scanner_poll(struct scanner *s, uint32_t now, uint32_t hz_now, int open, uint32_t *hz, int *mode);
/* the channel now, or 0 (empty, off); a band's: good until the next call */
const struct scanner_ch *scanner_cur(const struct scanner *s);
uint16_t scanner_cur_code(const struct scanner *s);     /* ... its own code, 0 any */
void scanner_hold(struct scanner *s, int on);
/* the channel now locked out, and on */
void scanner_lockout(struct scanner *s, uint32_t now);
void scanner_unlock_all(struct scanner *s);
int scanner_locked(const struct scanner *s);        /* how many */
int scanner_groups_off(const struct scanner *s);    /* how many of the list's groups are off */
void scanner_groups_on(struct scanner *s);          /* every group on */
/* leave the channel now; not stopped on again for @ms */
void scanner_skip(struct scanner *s, uint32_t now, uint32_t ms);
/* the code heard (scanner_code_heard) on the channel being received: 1 if
 * it is not the channel's (it is left and skipped SCNR_OTHER_MS, but
 * not while held), else 0 */
int scanner_heard_code(struct scanner *s, uint32_t now, uint16_t heard);
void scanner_group_set(struct scanner *s, int g, int on, uint32_t now);
/* the times of the channel now: its part's own */
const struct scanner_cfg *scanner_cfg_now(const struct scanner *s);
/* how many channels a pass has: those of groups that are on, not locked
 * out, one in two parts once; and how long it takes, about, in seconds */
int scanner_count(const struct scanner *s);
#define SCNR_CH_MS 150                  /* a channel with nothing on it: 6.7 a second, measured on the radio 2027-01-01 */
#define SCNR_DV_MS 850                  /* one in a digital voice mode: its decoder's time (dv_look_dwell) and the tune */
int scanner_count_dv(const struct scanner *s);  /* how many of them are in such a mode */
int scanner_pass_s(int n, int n_dv);    /* @n channels, @n_dv of them */
/* the mode @c is tuned in: its own; an AUTO channel's the one found or
 * tried now, FM when it is looked at or none synced (SCNR_ANALOG). Always a
 * receive mode. */
int scanner_ch_mode(const struct scanner_ch *c);
/* An AUTO channel being received, every poll: the radio in @mode_now,
 * @synced 1 once that mode's decoder has synced (frames, data units)
 * since the radio came to it. 1 and *@mode: tune that mode now, the first
 * try at a new reception, the next one (or FM, none found); else 0 (not AUTO, not receiving, found, still trying). The
 * mode found stays the channel's first try next time. Receive only: it
 * only names a mode to listen in. */
int scanner_detect(struct scanner *s, uint32_t now, int mode_now, int synced, int *mode);
/* the priority channel: its index, or -1 */
int scanner_pri(const struct scanner *s, uint32_t now);

/* ---- kept between starts ----
 *
 * The groups turned off and the lockouts (the file's and the radio's, as
 * they are now: UNLOCK's too) in a few bytes the settings keep (settings.h
 * scan_*), put back on the list at the next start, but only on the list
 * they were made on: each part carries a signature of what it applies to,
 * the lockouts the whole list as read (every channel's frequency, mode,
 * group and the file's flags), the groups their names. A file changed
 * since: the lockouts dropped (the file's LOCKOUT column stands), the
 * groups kept if their names are the same. A signature is never 0: 0 is
 * nothing saved (settings from before, a reset). A list with bands keeps
 * neither: its lockouts and groups last until the scanner stops. */
#define SCNR_LOCK_BYTES ((SCNR_MAX_CH + 7) / 8)

struct scanner_saved {
    uint16_t lock_sig;                  /* the list lock[] is of; 0 none */
    uint16_t group_sig;                 /* the groups groups_off is of; 0 none */
    uint8_t groups_off;                 /* bit g: group g off */
    uint8_t lock[SCNR_LOCK_BYTES];      /* bit i (lock[i / 8], 1 << i % 8): channel i locked out */
    struct scanner_src src;             /* SOURCE; scanner_saved_get leaves it 0 (the file) */
};

/* The same for several lists (\SHACKBOX\CONFIG\SCAN\STATE.TXT): which
 * are ON, and each one's groups and lockouts; which sets are ON (theirs
 * last until the scanner stops). l[0] is always SCANNER.CSV. */
struct scanner_lkeep {
    char name[SCNR_LIST_NAME + 1];
    uint8_t on;
    uint8_t groups_off;                 /* as struct scanner_saved's, of this list alone */
    uint16_t lock_sig, group_sig;
    uint8_t lock[SCNR_LOCK_BYTES];
};
struct scanner_keep {
    uint8_t n;                          /* lists; 0: nothing read yet */
    uint16_t sets;                      /* bit SCNR_SET_*: that set is on */
    struct scanner_lkeep l[SCNR_LISTS];
};
#define SCNR_KEEP_TEXT 1024             /* scanner_keep_text's room */
/* SCANNER alone, ON, with the groups and lockouts the settings had */
void scanner_keep_first(struct scanner_keep *k, const struct scanner_saved *sv);
/* @name is a list's: 1 to 8 of A-Z 0-9 _ - ~ */
int scanner_list_name_ok(const char *name);
int scanner_keep_find(const struct scanner_keep *k, const char *name);  /* its number, or -1 */
int scanner_keep_on(const struct scanner_keep *k);      /* how many lists are on */
/* list @name put in, OFF, after SCANNER by the alphabet: its number, or -1
 * (there already, full, or no name) */
int scanner_keep_add(struct scanner_keep *k, const char *name);
void scanner_keep_drop(struct scanner_keep *k, int i);  /* (never 0) */
/* part @f's groups and lockouts now into @out, and back: as scanner_saved_* */
void scanner_from_get(const struct scanner *s, const struct scanner_from *f, struct scanner_lkeep *out);
int scanner_from_apply(struct scanner *s, const struct scanner_from *f, const struct scanner_lkeep *in);
/* the file's text, and read back (@n bytes): a damaged line is passed
 * over; 1 if it had SCANNER's line, else 0 and @k as it was */
int scanner_keep_text(char *out, int size, const struct scanner_keep *k);
int scanner_keep_read(struct scanner_keep *k, const char *text, int n);

/* scanner_saved_apply's answer, bits */
#define SCNR_SAVED_GROUPS 1             /* the groups were put back */
#define SCNR_SAVED_LOCKS  2             /* the lockouts were */

uint16_t scanner_list_sig(const struct scanner_list *l);
uint16_t scanner_group_sig(const struct scanner_list *l);
/* the scanner's groups and lockouts now, for the settings */
void scanner_saved_get(const struct scanner *s, struct scanner_saved *out);
/* @in put back on a scanner just made (scanner_init, before
 * scanner_start), each part only if its signature is the list's; bits
 * for channels or groups the list has not are not used: SCNR_SAVED_* */
int scanner_saved_apply(struct scanner *s, const struct scanner_saved *in);
/* where the settings keep it (settings.h scan_*): out of them, into them
 * (nothing else in @set changed) */
struct settings;
void scanner_saved_load(struct scanner_saved *sv, const struct settings *set);
void scanner_saved_store(struct settings *set, const struct scanner_saved *sv);

/* ---- a channel added to SCANNER.CSV ---- */
#define SCNR_ADD_HEAD "FREQUENCY,MODE,NAME,GROUP,PRIORITY,LOCKOUT"
#define SCNR_ADD_LINE 80
/* a line of the file (no line end) for a channel, into @out (SCNR_ADD_LINE):
 * its length, or 0: a mode the file has no name for */
int scanner_add_line(char *out, uint32_t hz, int mode, const char *name, const char *group);

/* ---- the heard log ---- */
struct scanner_heard {
    uint16_t date;                      /* FAT date (UTC); 0 not known */
    uint16_t code;                      /* the code heard (SCNR_CODE_ON ...), 0 none */
    uint32_t sod;                       /* UTC second of the day, with date */
    uint32_t up_s;                      /* the radio's uptime, s */
    uint32_t hz;
    int8_t mode;
    uint8_t crypt;                      /* the decoder flagged it encrypted */
    uint8_t ids;                        /* src and dst are the decoder's */
    uint8_t to_group;                   /* dst is a talkgroup */
    uint32_t src, dst;
    uint32_t len_s;
    char name[SCNR_NAME + 1];
    char group[SCNR_GNAME + 1];
    uint8_t kind;                       /* SCNR_K_* */
};

#define SCNR_LOG_HEAD "utc,uptime_s,frequency_mhz,mode,group,name,seconds,unit_id,to_id,to_group,encrypted,code,kind\r\n"
#define SCNR_LOG_LINE 160               /* a line's room, CR LF and 0 */
/* @h as a line (CR LF) into @out (SCNR_LOG_LINE); @mode_name the mode's
 * name: its length */
int scanner_log_line(char *out, const struct scanner_heard *h, const char *mode_name);

#endif
