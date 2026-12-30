/* The station page's words (stn_text.c): what is known of a station
 * (stn_look.h) as the page's rows, each with where it came from and how
 * old that is, and why the rest is missing: never a bare "not found". No
 * LVGL, so the host test runs it (tests/test_stn_text.c); the page is
 * stn_ui.c, the web's the same rows (stn_json). */
#ifndef STN_TEXT_H
#define STN_TEXT_H

#include "stn_look.h"

#define STN_AGO_NONE 0xFFFFFFFFu        /* struct stn_heard.ago_s: not known */

/* where the station was heard, by the page that opens this one */
struct stn_heard {
    uint8_t have;                       /* 1: heard; the rest as far as it is known */
    uint8_t has_snr;
    uint8_t not_kept;                   /* !have in a card app that keeps no list of what it hears */
    int16_t snr;                        /* dB */
    uint32_t ago_s;                     /* when, STN_AGO_NONE not known */
    uint32_t hz;                        /* 0 not known */
    char mode[12];                      /* "FT8", "DMR" */
    char text[40];                      /* what more there is: "TG 91 NET" */
    char me[48];                        /* its report of our own signal (heard.h heard_line); "" none */
};

/* what a page asks the station page to show */
struct stn_open {
    struct stn_q q;
    struct stn_heard h;
};

enum { STN_R_NAME, STN_R_PLACE, STN_R_WHERE, STN_R_IDS, STN_R_HEARD, STN_R_LOGS, STN_R_SAVED, STN_ROWS };

struct stn_row {
    char text[96];
    char from[40];                      /* the source and its date or age, "" none */
    uint8_t missing;                    /* text says why there is nothing */
};

/* what the rows need besides the answer */
struct stn_view {
    const struct stn_info *i;
    const struct stn_heard *h;
    int whole;                          /* the look-up is done */
    uint32_t now;                       /* Unix seconds, 0 no clock */
    int have_own;                       /* our own place is known: */
    int32_t own_lat_e6, own_lon_e6;
};

/* the row's name ("NAME"), a STR_* number */
int stn_row_name(int row);
void stn_row(const struct stn_view *v, int row, struct stn_row *out);
/* every source and what it had, for the page's last lines: "Code plug: not
 * in it. IDS.BIN: by ID only, and its ID is not known. ..." */
void stn_looked(const struct stn_view *v, char *out, int size);
/* @f in words: "IDS.BIN 2026-12-07", "QRZ, 12 days ago", "sent 2 min ago" */
void stn_from_text(struct stn_from f, uint32_t now, char *out, int size);

/* The online look-up (lookup_net.c, ShackBox's own; a card app has none):
 * how it stands or ended, each with its own words. */
enum {
    STN_WHY_NO_TLS,                     /* the root certificates are OFF, so no server is checked: nothing was sent */
    STN_WHY_OFF,                        /* the look-up is off */
    STN_WHY_NO_WIFI,
    STN_WHY_NO_ACCOUNT,
    STN_WHY_REFUSED,
    STN_WHY_NO_SUBSCRIPTION,            /* QRZ gives the whole record to its XML subscribers only */
    STN_WHY_DAILY,                      /* the day's limit reached */
    STN_WHY_WAIT,                       /* too soon after the last */
    STN_WHY_NOT_LISTED,                 /* asked: the service does not have it */
    STN_WHY_NO_CALL,                    /* only an ID is known, and it is asked by call */
    STN_WHY_APP,                        /* a card app: it has no look-up of its own */
    STN_WHY_ASKING,                     /* under way */
    STN_WHY_SAVED,                      /* an answer came and is on the card */
    STN_WHY_FRESH,                      /* a saved answer is new enough: nothing was sent */
    STN_WHY_NOT_SAVED,                  /* an answer came, and the card did not take it */
    STN_WHY_NO_LINK,                    /* no connection, or it broke */
    STN_WHY_BUSY,                       /* another page has the one link */
    STN_WHY_NO_CLOCK,                   /* the time is not known: no certificate can be checked */
    STN_WHY_ANSWER,                     /* the service's error, or an answer that is none */
    STN_WHY_NO_MEM,
    STN_WHY_NOT_CHECKED,                /* they are ON, and this server was refused: nothing was sent */
    STN_WHY_N
};
const char *stn_why_text(int why);
/* what LOOK UP says for @i in a program without a look-up: STN_WHY_* */
int stn_lookup_why(const struct stn_info *i);

/* what a page may offer beside a call being typed, never written for the
 * operator: "Bob, MA" ("" nothing known) */
void stn_offer(const struct stn_info *i, char *out, int size);

/* the rows as JSON for the web pages (HEARD left out with v->h 0: the page
 * says that itself): its length, -1 if it does not fit. STN_JSON_MAX holds
 * any. {"call":"K1ABC","whole":1,"rows":[["NAME","Bob","QRZ 3 days ago",0],
 * ...],"looked":"..."}: whole 0: ask again; a row's last 1: why it is
 * missing */
#define STN_JSON_MAX 2560
int stn_json(const struct stn_view *v, char *out, int size);

#endif
