/* Winlink mail on the card, the parts with no card and no screen in them
 * (wl_msg.c, docs/WINLINK.md), so the host tests reach all of it.
 *
 * Each message is one file in \SHACKBOX\WINLINK (sd_paths.h SDP_WINLINK):
 * a 128-byte head (below), then the message as Winlink sends it, LZHUF
 * compressed (shackbox_winlink.h: kept compressed, as the B2F session
 * takes and gives it). The box is the name's first letter:
 *   I0000042.WLM  inbox     (received)
 *   O0000007.WLM  outbox    (written here, waiting to go)
 *   S0000007.WLM  sent      (an outbox file renamed once delivered)
 * 8.3 names (fat.c has no long names), numbers 1..9999999 a box.
 *
 * The head, little-endian:
 *    0   8  magic "SBXWLM1\0"
 *    8  13  message ID, NUL-padded (Winlink's MID, 1..12 characters)
 *   21   3  zero
 *   24   4  uncompressed size
 *   28   4  compressed size (the bytes after the head)
 *   32   4  date, Unix seconds UTC (0 not known)
 *   36   2  flags (WL_F_*)
 *   38  24  From (inbox) or To (outbox, sent), NUL-padded
 *   62  62  Subject, NUL-padded
 *  124   4  CRC-32 (zlib's) of bytes 0..123
 * Printable ASCII only in the texts. A head that fails its CRC or its
 * magic: the file is not a message and is left alone. */
#ifndef WL_MSG_H
#define WL_MSG_H

#include <stdint.h>

#define WL_HEAD       128
#define WL_MID_MAX    12
#define WL_WHO_MAX    23                /* characters kept of From/To */
#define WL_SUBJ_MAX   61                /* characters kept of the subject */
#define WL_ADDR_MAX   40                /* one address typed: a call or call@winlink.org */
#define WL_TO_MAX     4                 /* addresses in one To line typed (; or , between) */
#define WL_SUBJECT_IN 60                /* a subject typed, at most */
#define WL_BODY_IN    4000              /* a body typed, at most (CRLF counted) */

enum { WL_IN, WL_OUT, WL_SENT, WL_BOXES };

#define WL_F_CATALOG 1                  /* an outbox catalog request (To INQUIRY) */

struct wl_head {
    char mid[WL_MID_MAX + 1];
    uint32_t size, csize, date;
    uint16_t flags;
    char who[WL_WHO_MAX + 1];
    char subject[WL_SUBJ_MAX + 1];
};

/* @h into @out (WL_HEAD bytes); texts cut to fit, non-printable bytes as '?' */
void wl_head_pack(const struct wl_head *h, uint8_t *out);
/* @in (WL_HEAD bytes) into *@h: 0, or -1 not a message head (magic, CRC) */
int wl_head_unpack(const uint8_t *in, struct wl_head *h);

/* "I0000042.WLM" for box @box, number @n (1..9999999) into @out (13
 * bytes): 0, or -1 a bad box or number */
int wl_name(int box, uint32_t n, char *out);
/* @name's box and number: 0, or -1 not one of ours */
int wl_name_parse(const char *name, int *box, uint32_t *n);

/* A To line typed: one to WL_TO_MAX addresses, ';' or ',' or spaces
 * between. Each a call sign (CALL or CALL-SSID) or name@domain, printable,
 * no spaces, at most WL_ADDR_MAX characters; upper-cased if a call. Into
 * @out (WL_TO_MAX x (WL_ADDR_MAX + 1)): the count, or -1 none or a bad one */
int wl_to_split(const char *line, char out[][WL_ADDR_MAX + 1]);
/* a subject typed: printable ASCII, 1..WL_SUBJECT_IN: 0 or -1 */
int wl_subject_ok(const char *s);
/* a body typed into what Winlink sends: lines ending CRLF (a lone LF or
 * CR becomes CRLF), bytes outside printable ASCII and tab as '?'. Into
 * @out (@cap): its length, or -1 too long */
int wl_body_crlf(const char *in, char *out, int cap);

/* a list row for the page: "12-18 14:05  K1ABC        Subject" (date
 * as MM-DD hh:mm UTC, "--" not known) into @out (@size) */
void wl_row_text(char *out, int size, const struct wl_head *h);
/* @secs as "2026-12-18 14:05 UTC" ("" for 0) */
void wl_date_text(char *out, int size, uint32_t secs);
/* Unix seconds into the date Winlink's header wants: 0, or -1 for 0 */
int wl_unix_split(uint32_t secs, int *y, int *mo, int *d, int *hh, int *mm);
/* the other way: 0 for a date out of range (before 1970, past 2105) */
uint32_t wl_unix_from(int y, int mo, int d, int hh, int mm);

#endif
