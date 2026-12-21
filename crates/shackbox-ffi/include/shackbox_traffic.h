/* shackbox_traffic.h: message texts for Emergency mode, Winlink and packet.
 *
 * The ICS-213 General Message (FEMA's form) and the ARRL radiogram (NTS),
 * built and read as plain text: one layout of each that reads back the
 * same (for a Winlink message body, a BBS message, a file on the card),
 * and a screen view wrapped to a width in characters. Fields are set and
 * read as text, so no struct layout is shared. One form of each kind is
 * kept in the library (about 2.6 kB and 1.3 kB). One task; integers and
 * pointers only. Nothing here sends anything.
 *
 * Calls that write into buf always NUL-terminate on success (cap counts
 * the NUL). Rules and sources: docs/cloud/ics-radiogram.md.
 */
#ifndef SHACKBOX_TRAFFIC_H
#define SHACKBOX_TRAFFIC_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Set/get results. */
#define SBX_TR_OK 0
#define SBX_TR_BAD_FIELD (-1) /* no such field number */
#define SBX_TR_TEXT (-2)      /* too long, or not printable ASCII */
#define SBX_TR_VALUE (-3)     /* value cannot be read, or cap too small */

struct sbx_traffic_error {
    uint32_t line;    /* 1-based input line (parse), 0 none */
    uint8_t field;    /* ICS-213: block 1..10; radiogram: SBX_RG_F_* */
    uint8_t kind;     /* per function, below */
    uint16_t reserved;
};

/* ------------------------------------------------------------ ICS-213 */

/* Fields, in the order the layout writes them. Names and positions up to
 * 40 characters, the subject 60, message and reply 1000 (lines kept).
 * Dates YYYY-MM-DD (MM/DD/YYYY also read), times HHMM (HH:MM also read). */
#define SBX_ICS_INCIDENT 0
#define SBX_ICS_TO_NAME 1
#define SBX_ICS_TO_POSITION 2
#define SBX_ICS_FROM_NAME 3
#define SBX_ICS_FROM_POSITION 4
#define SBX_ICS_SUBJECT 5
#define SBX_ICS_DATE 6
#define SBX_ICS_TIME 7
#define SBX_ICS_MESSAGE 8
#define SBX_ICS_APPROVED_NAME 9
#define SBX_ICS_APPROVED_POSITION 10
#define SBX_ICS_APPROVED_SIGNATURE 11 /* typed, e.g. "/s/ J. Example" */
#define SBX_ICS_REPLY 12
#define SBX_ICS_REPLIED_NAME 13
#define SBX_ICS_REPLIED_POSITION 14
#define SBX_ICS_REPLIED_SIGNATURE 15
#define SBX_ICS_REPLY_DATE 16
#define SBX_ICS_REPLY_TIME 17

void sbx_ics213_clear(void);
/* SBX_TR_*; the field is unchanged on an error. Empty clears a date/time. */
int sbx_ics213_set(uint8_t field, const char *value);
/* Length, or SBX_TR_BAD_FIELD / SBX_TR_VALUE (cap too small). */
int sbx_ics213_get(uint8_t field, char *buf, uint32_t cap);
/* Re-wrap SBX_ICS_MESSAGE or SBX_ICS_REPLY to width (40..120), keeping
 * its line breaks. SBX_TR_OK, _BAD_FIELD, _TEXT (does not fit). */
int sbx_ics213_wrap(uint8_t field, uint8_t width);
/* The layout that reads back: "ICS-213 GENERAL MESSAGE", LABEL: value
 * lines, MESSAGE: ... END MESSAGE, ..., "END ICS-213". Message and reply
 * lines at most body_width (40..120); label lines at most 80. Length, or
 * -1 (err: field = block, kind 1 missing, 2 not a real date/time, 3 reply
 * and replied-by do not match, 4 a line longer than body_width, 5 a line
 * that reads as an END line), -2 bad width, -3 cap too small. */
int sbx_ics213_build(uint8_t body_width, int crlf, char *buf, uint32_t cap,
                     struct sbx_traffic_error *err);
/* The screen view, every line at most width (40..120). As build (kinds
 * 1..3). */
int sbx_ics213_view(uint8_t width, int crlf, char *buf, uint32_t cap,
                    struct sbx_traffic_error *err);
/* Read the layout (headers before and notes after are skipped). 0, or -1
 * (err.line; kind 1 no start line, 2 no end, 3 not a LABEL: value line,
 * 4 unknown label, 5 a label twice, 6 value too long, 7 not printable,
 * 8 bad date/time, 9 missing / 10 not a real date or time / 11 reply
 * mismatch with field = block). The form is unchanged on an error. */
int sbx_ics213_parse(const uint8_t *data, uint32_t len, struct sbx_traffic_error *err);

/* ---------------------------------------------------------- radiogram */

/* Fields, set and read as written in the message: "SVC" or "", "207",
 * "TEST P" / "R" / "EMERGENCY", "HXA50 HXC" / "HXCE" / "", "W1AW",
 * "ARL 12" / "13/12", "ANYTOWN RI", "1830Z" / "2215EDT" / "", "DEC 20";
 * the address as up to 6 lines separated by LF; text as groups. */
#define SBX_RG_SERVICE 0
#define SBX_RG_NUMBER 1
#define SBX_RG_PRECEDENCE 2
#define SBX_RG_HANDLING 3
#define SBX_RG_STATION 4
#define SBX_RG_CHECK 5
#define SBX_RG_PLACE 6
#define SBX_RG_TIME 7
#define SBX_RG_DATE 8
#define SBX_RG_ADDRESS 9
#define SBX_RG_PHONE 10
#define SBX_RG_ADDRESS_NOTE 11   /* without "OP NOTE" */
#define SBX_RG_TEXT 12
#define SBX_RG_SIGNATURE 13
#define SBX_RG_SIGNATURE_NOTE 14 /* without "OP NOTE" */
#define SBX_RG_RCVD 15           /* "STATION when", e.g. "W1AW DEC 20 1900Z" */
#define SBX_RG_SENT 16

/* err.field for radiogram errors. */
#define SBX_RG_F_NUMBER 1
#define SBX_RG_F_HANDLING 2
#define SBX_RG_F_STATION 3
#define SBX_RG_F_PLACE 4
#define SBX_RG_F_TIME 5
#define SBX_RG_F_DATE 6
#define SBX_RG_F_ADDRESS 7
#define SBX_RG_F_PHONE 8
#define SBX_RG_F_ADDRESS_NOTE 9
#define SBX_RG_F_TEXT 10
#define SBX_RG_F_SIGNATURE 11
#define SBX_RG_F_SIGNATURE_NOTE 12
#define SBX_RG_F_RECORDS 13

/* Warning bits: the message can still be sent or relayed. */
#define SBX_RG_W_CHECK_MISMATCH 1    /* check != groups in the text */
#define SBX_RG_W_ARL_MISSING 2       /* ARL in the text, not in the check */
#define SBX_RG_W_ARL_EXTRA 4         /* ARL in the check, not in the text */
#define SBX_RG_W_ENDS_WITH_X 8       /* X may not end the text */
#define SBX_RG_W_TEXT_CHARS 16       /* other than A-Z 0-9 / in the text */
#define SBX_RG_W_LONG_TEXT 32        /* more than 25 groups */
#define SBX_RG_W_TEST_NOT_IN_TEXT 64 /* TEST precedence, no TEST/EXERCISE */
#define SBX_RG_W_NO_AR 128           /* read with no AR */

struct sbx_rgram_report { /* what sbx_rgram_convert changed */
    uint16_t periods;     /* written as X */
    uint16_t decimals;    /* written as R */
    uint16_t spelled;     /* written as QUERY, DASH, DOT, ... */
    uint16_t dropped;
    uint8_t trailing_x;   /* an X at the end left out */
    uint8_t reserved[3];
};

void sbx_rgram_clear(void);
/* SBX_TR_*; unchanged on an error. Preamble letters become capitals. */
int sbx_rgram_set(uint8_t field, const char *value);
/* Length, or SBX_TR_BAD_FIELD / SBX_TR_VALUE (cap too small). */
int sbx_rgram_get(uint8_t field, char *buf, uint32_t cap);
/* The check from the text, as the originating station sets it. */
void sbx_rgram_set_check(void);
/* SBX_RG_W_* bits for the radiogram as it is. */
uint16_t sbx_rgram_warnings(void);
/* Groups in a radiogram text; *arl (may be NULL) = 1 if it holds ARL. */
uint32_t sbx_rgram_count(const uint8_t *text, uint32_t len, uint8_t *arl);
/* NR ... BT ... BT ... AR, groups_per_line 5 or 10, CR LF if crlf, "NR"
 * if nr. Length, or -1 (err.field = SBX_RG_F_*, kind 1), -2 bad options,
 * -3 cap too small. A wrong check is written as it is. */
int sbx_rgram_build(uint8_t groups_per_line, int crlf, int nr, char *buf, uint32_t cap,
                    struct sbx_traffic_error *err);
/* The layout wrapped to width (20..120), LF line ends. As build. */
int sbx_rgram_view(uint8_t width, char *buf, uint32_t cap, struct sbx_traffic_error *err);
/* Read a radiogram (a header before the preamble is skipped). Warning
 * bits (>= 0), or -1 (err.line; kind 1 no preamble, 2 a preamble part
 * (field), 3 precedence, 4 check, 5 ended early (field: address, text,
 * signature), 6 a line out of place, 7 too long, 8 not printable, 9 a
 * field not valid (field)). Unchanged on an error. */
int sbx_rgram_parse(const uint8_t *data, uint32_t len, struct sbx_traffic_error *err);
/* Plain text to radiogram text (capitals, X, R, QUERY, DASH ...), NUL-
 * terminated. Length, or -3 cap too small. report may be NULL. */
int sbx_rgram_convert(const uint8_t *src, uint32_t len, int spell_commas, char *out,
                      uint32_t cap, struct sbx_rgram_report *report);

#ifdef __cplusplus
}
#endif

#endif /* SHACKBOX_TRAFFIC_H */
