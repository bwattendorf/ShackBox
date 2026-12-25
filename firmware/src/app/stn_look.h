/* One station's facts, gathered by one rule for every page (stn_look.c):
 * who it is and where, each part with the source it came from and that
 * source's date. Pure: no RTOS, no card, no screen; stn_card.c brings the
 * card's sources, stn_ui.c shows the answer. docs/LOOKUPS.md.
 *
 * The name, best first: the code plug's own contact, the code plug's
 * people, IDS.BIN (by its ID), a saved online answer. The country alone
 * comes from the call's prefix when none of them has it.
 * The place, best first: what the station sent (a locator, a position),
 * STATIONS.CSV, a saved online answer, the middle of the call's prefix's
 * area (approximate, and marked so).
 *
 * A portable call (W1ABC/P) is asked as it is, then as its home call. The
 * home call's name and IDs are its own; its saved place is said to be the
 * home station's, and is not used at all when the call says it is
 * somewhere else (VE3/W1ABC, W1ABC/6): the prefix says where then. */
#ifndef STN_LOOK_H
#define STN_LOOK_H

#include <stdint.h>

#define STN_CALL 16                     /* a call as heard, "VE3/W1ABC/P", its NUL in */

/* where a part of the answer came from */
enum {
    STN_S_NONE,
    STN_S_SENT,                         /* the station's own: a locator, a position on the air */
    STN_S_CONTACT,                      /* the code plug's own contact (a private destination) */
    STN_S_PEOPLE,                       /* the code plug's people */
    STN_S_IDS,                          /* IDS.BIN */
    STN_S_STATIONS,                     /* STATIONS.CSV */
    STN_S_ONLINE,                       /* a saved online answer; struct stn_from.svc: whose */
    STN_S_PREFIX,                       /* the call's prefix: its country, a place in the middle of it */
};
struct stn_from {
    uint32_t at;                        /* Unix seconds: when it was sent, fetched or its file written; 0 not known */
    uint8_t src;                        /* STN_S_* */
    uint8_t svc;                        /* STN_S_ONLINE: shackbox_lookup.h's service */
};

/* the kinds of ID */
enum { STN_ID_NONE, STN_ID_DMR, STN_ID_NXDN, STN_ID_P25 };

/* a source on the card, as this look-up found it */
enum {
    STN_F_PLUG,                         /* CODEPLUG.BIN */
    STN_F_IDS,                          /* IDS.BIN */
    STN_F_STATIONS,                     /* STATIONS.CSV */
    STN_F_ONLINE,                       /* LOOKUP.BIN, LOOKUP.CSV */
    STN_F_LOGS,                         /* the logs */
    STN_F_N
};
enum {
    STN_ST_WAIT,                        /* not looked at yet */
    STN_ST_FOUND,
    STN_ST_MISS,                        /* read: the station is not in it */
    STN_ST_NOFILE,                      /* none on the card */
    STN_ST_BAD,                         /* there, but damaged or not readable */
    STN_ST_NOID,                        /* it is by ID, and the station's is not known */
    STN_ST_NOCARD,
    STN_ST_NOMEM,                       /* no room to look */
    STN_ST_NOBUILD,                     /* not in this firmware */
    STN_ST_CHECKING,                    /* CODEPLUG.BIN: its check still runs */
};

/* a log's contact, as its file has it */
enum { STN_L_APPS, STN_L_EMG, STN_L_POTA, STN_L_CONTEST, STN_L_N };
struct stn_qso {
    uint32_t date, time;                /* YYYYMMDD, HHMMSS (UTC) */
    char call[STN_CALL], band[8], mode[10];
    uint8_t log;                        /* STN_L_* */
    uint8_t removed;                    /* CONTEST.TXT: this contact taken out again */
};

#define STN_SEEN 24
struct stn_past {
    uint16_t n;                         /* contacts */
    uint8_t cut;                        /* 1: only the newest part of the logs was read */
    struct stn_qso last;                /* the newest; date 0: none */
};

/* what is asked: a call, or an ID, or both; and what the station itself sent */
struct stn_q {
    char call[STN_CALL];
    uint32_t id;
    uint8_t id_kind;                    /* STN_ID_* */
    uint8_t has_pos;
    int32_t lat_e6, lon_e6;
    uint32_t sent_at;                   /* Unix seconds, 0 not known */
    char grid[9];                       /* the locator sent, "" none (has_pos: the grid of the place) */
};

struct stn_info {
    char call[STN_CALL];                /* as asked, in capitals, or the ID's; "" not known */
    char base[STN_CALL];                /* the home call: "W1ABC" */
    uint8_t portable;                   /* call is not base */
    uint8_t away;                       /* ... and says it is somewhere else (VE3/W1ABC) */
    char name[41], city[33], state[17], country[33];
    struct stn_from name_from, place_from, country_from;    /* place: city and state */
    uint8_t has_pos, approx;            /* approx: a prefix's middle */
    uint8_t home;                       /* the place is the home call's, the station portable */
    int32_t lat_e6, lon_e6;
    char grid[9];
    struct stn_from pos_from;
    uint32_t dmr[2], nxdn, p25;         /* 0 none */
    uint8_t n_dmr;                      /* DMR IDs it has (may be more than the 2 here) */
    struct stn_from id_from;
    uint16_t dxcc;                      /* a saved online answer's, 0 not known */
    uint8_t cq, itu;
    uint8_t st[STN_F_N];                /* STN_ST_* */
    struct stn_past past;
};

/* @in as a callsign: in capitals, the brackets, an SSID ("-9") and what
 * comes after a blank left off ("W1ABC 705" is D-STAR's): 0, or -1 (@out
 * "") for what is not one (no letter, no digit, too long, other characters) */
int stn_norm(const char *in, char *out);
/* the home call of @call (stn_norm's): its longest part with a letter and
 * a digit; the call itself when it has no other */
void stn_base(const char *call, char *out);
/* 1: the same station, whatever is before or after the '/' */
int stn_same(const char *a, const char *b);

/* the first call in a decoded message that is not @mine ("" none): FT8 and
 * JT9 "K1ABC W1ABC FN42" is from W1ABC. For a free line of text, its last
 * call. 0, or -1 none */
int stn_in_text(const char *text, char *out);

/* the call at character @at of @text (a finger on decoded text): the word
 * there, else the nearest one within a few characters on that line. 0, or
 * -1 none (@out "") */
int stn_at_text(const char *text, int at, char *out);

/* @i cleared, @q's own facts and the prefix's put in: a whole answer
 * already, with nothing read from the card */
void stn_begin(struct stn_info *i, const struct stn_q *q);
/* the station's call found by its ID: the prefix's country and place with it */
void stn_set_call(struct stn_info *i, const char *call);

/* A source's word: kept if it is better than what is there (the order
 * above), whichever comes first. "" and 0 say nothing. */
void stn_name(struct stn_info *i, struct stn_from f, const char *name);
void stn_place(struct stn_info *i, struct stn_from f, const char *city, const char *state, const char *country);
/* @of_home: @call's own file has the home call only, not the portable one */
void stn_pos(struct stn_info *i, struct stn_from f, int32_t lat_e6, int32_t lon_e6, int of_home);
void stn_ids(struct stn_info *i, struct stn_from f, const uint32_t dmr[2], int n_dmr, uint32_t nxdn, uint32_t p25);

/* the distance (km) and bearing (0..359 true) from a place to the
 * station's: 0, or -1 (no place) */
int stn_path(const struct stn_info *i, int32_t lat_e6, int32_t lon_e6, uint32_t *km, int *deg);
/* a place's locator, 6 characters */
void stn_grid(int32_t lat_e6, int32_t lon_e6, char out[9]);

/* -------------------------------------------------------------- the logs
 * Read a part at a time, any split: an ADIF file (.ADI) or CONTEST.TXT.
 * Each contact of @base's station is counted in @p, the newest kept. */
struct stn_log {
    uint8_t log;                        /* STN_L_* */
    char base[STN_CALL];
    struct stn_past *p;
    /* an ADIF field, or a contest line, on its way in */
    uint8_t state, n, field, over;
    uint32_t left;
    char buf[112];
    struct stn_qso q;
    char sub[10];
    uint32_t khz;
    uint8_t n_seen;
    uint32_t seen[STN_SEEN];            /* the contacts counted: one in two files is one */
};
void stn_log_start(struct stn_log *l, const char *base, struct stn_past *p);
void stn_log_file(struct stn_log *l, int log);  /* a new file: STN_L_CONTEST is CONTEST.TXT, else ADIF */
void stn_log_feed(struct stn_log *l, const char *text, int n);
void stn_log_end(struct stn_log *l);            /* the file's end: a last line without its end */

#endif
