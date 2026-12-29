/* POTA / SOTA (pota.c): the logic of MENU > DIGITAL > POTA (pota_ui.c),
 * apart from LVGL, FreeRTOS and the card, so the host tests run it
 * (tests/test_pota.c). docs/POTA_SOTA.md says what it does and why.
 *
 *   - references: a POTA park ("US-1234", "K-1234", "VE-0001") or a SOTA
 *     summit ("W1/AM-001", "G/LD-001"), the form checked, nothing looked up;
 *   - the contacts made on the page (struct pota_log, in RAM), the dupe rule
 *     and the activation's count;
 *   - ADIF 3 text, a record written and read back;
 *   - the card's file names and the self-spot queue's lines.
 *
 * The dupe rules (docs/POTA_SOTA.md has the sources):
 *   POTA: a contact counts once per (call, band, mode, UTC day, park), the
 *         mode as logged (SSB and FM on one band are two): POTA's rules
 *         (docs.pota.app/docs/rules.html), the upload tool's dupe check
 *         on CALL, MODE, QSO_DATE, BAND, MY_SIG_INFO. 10 make an activation.
 *         The logbook crate of shackbox-modes (crates/logbook/src/lib.rs,
 *         Log::count_unique) groups modes into CW, phone and data
 *         instead, so it counts SSB and FM on one band once: stricter
 *         than POTA. That crate has no SOTA reference either, so this is
 *         C here until the library grows both.
 *   WWFF: once per (call, band, mode, UTC day, reference), 44 for a
 *         reference, which may add up over many days (WWFF Global Rules
 *         5.10, 4.6 and 4.7); one reference at a time (3.5).
 *   SOTA: a station counts once per (call, UTC day, summit), whatever the
 *         band or mode; 4 make an activation's points.
 * Time is whole numbers: date YYYYMMDD, time HHMMSS, frequency in Hz. */
#ifndef POTA_H
#define POTA_H

#include <stdint.h>
#include "sd_paths.h"                   /* POTA_DIR, POTA_QUEUE_FILE */

enum { POTA_PROG_NONE, POTA_PROG_POTA, POTA_PROG_SOTA, POTA_PROG_WWFF, POTA_PROGS };

#define POTA_NEED        10             /* contacts for a valid POTA activation */
#define SOTA_NEED        4              /* contacts for a SOTA activation's points */
#define WWFF_NEED        44             /* contacts for a WWFF reference (they add up over days) */
#define POTA_REF_MAX     16             /* a reference's characters at most, its 0 not counted */
#define POTA_CALL_MAX    13
#define POTA_MODE_MAX    7
#define POTA_LOG_N       128            /* the contacts the page keeps in RAM */

/* @in a reference of program @prog? Case and spaces around ignored; the
 * reference in capitals into @out (POTA_REF_MAX + 1 bytes; "" if not).
 * 1 yes, 0 no. The form only (no list of parks or summits):
 *   POTA  PREFIX-NNNN: 1..4 letters and digits, a letter among them, a
 *         dash, 4 or 5 digits ("US-1234", "K-1234", "VE-0001", "US-10012")
 *   SOTA  ASSOC/RR-NNN: 1..4 letters and digits (a letter among them), a
 *         slash, 2 letters or digits (a letter among them), a dash, 3
 *         digits ("W1/AM-001", "VK3/VC-012", "G/LD-001")
 *   WWFF  PREFIXFF-NNNN: 1..3 letters and digits (a letter among them),
 *         FF, a dash, 4 digits ("KFF-1234", "ONFF-0010"); POTA's form
 *         refuses these */
int pota_ref_valid(int prog, const char *in, char *out);
/* the program @ref's form belongs to, POTA_PROG_NONE: neither */
int pota_ref_prog(const char *ref);
const char *pota_prog_name(int prog);   /* "POTA", "SOTA", "WWFF"; "" else */
/* a WWFF reference in 4 bytes (the settings') and back: 1, or 0 not one
 * (@b all 0, @out "") */
int pota_wwff_pack(const char *ref, uint8_t b[4]);
int pota_wwff_unpack(const uint8_t b[4], char *out);

/* "14062.5" in kHz (@mul 1000) or "14.0625" MHz (@mul 1000000), spaces
 * around allowed, as Hz; 0 if not a frequency or past 32 bits */
uint32_t pota_hz(const char *s, int n, uint32_t mul);
/* the band of @hz, as ADIF names it ("20M", "2M"); "" outside the bands */
const char *pota_band(uint32_t hz);

struct pota_qso {
    char call[POTA_CALL_MAX + 1];
    uint32_t date, time;                /* UTC: YYYYMMDD, HHMMSS */
    uint32_t hz;
    char mode[POTA_MODE_MAX + 1];       /* "CW", "SSB", "FM", "AM", "FT8", "FT4", "DSTAR" ... */
    char rst_sent[4], rst_rcvd[4];
    uint8_t my_prog, their_prog;        /* POTA_PROG_*: our reference's, theirs */
    char my_ref[POTA_REF_MAX + 1];      /* activating: ours */
    char their_ref[POTA_REF_MAX + 1];   /* hunting (or park to park): theirs */
};

struct pota_log {
    struct pota_qso q[POTA_LOG_N];
    int n;
};

/* the same contact for the dupe rule of @prog (above)? */
int pota_same(int prog, const struct pota_qso *a, const struct pota_qso *b);
/* @q would be a dupe in @log for an activation of @prog */
int pota_is_dupe(const struct pota_log *log, int prog, const struct pota_qso *q);
/* contacts that count for the activation of @ref (@prog) on UTC @date */
int pota_count(const struct pota_log *log, int prog, const char *ref, uint32_t date);
/* @q added: 0, -1 log full, -2 not a contact (pota_qso_ok) */
int pota_log_add(struct pota_log *log, const struct pota_qso *q);
/* 0: a record worth keeping (a call, a date, a time, a mode); else -1 */
int pota_qso_ok(const struct pota_qso *q);

/* ADIF 3 (adif.org, docs/PROVENANCE.md). The header; one record, ending
 * with a newline, @my_call as STATION_CALLSIGN ("" left out). Bytes
 * written, -1 if @size is too small (POTA_ADIF_REC_MAX always does). */
#define POTA_ADIF_REC_MAX 400
/* the ADIF MODE and SUBMODE ("" none) for our mode name ("FT4": MFSK and
 * FT4; "DSTAR", "DMR", "C4FM", "M17": DIGITALVOICE and the name) */
void pota_adif_mode(const char *mode, const char **m, const char **sub);
int pota_adif_header(char *out, int size);
int pota_adif_record(char *out, int size, const struct pota_qso *q, const char *my_call);
/* The next record of ADIF text @s (@n bytes) from *@at on, into *@q: 1, or
 * 0 at the end. A header is skipped; unknown fields are skipped; a field
 * whose length runs past the end ends the reading. *@at moves on. Records
 * that are not contacts (pota_qso_ok) are given too: the caller checks. */
int pota_adif_next(const char *s, int n, int *at, struct pota_qso *q);

/* The card's files, in POTA_DIR (pota_card.c; the names in fs/sd_paths.h):
 *   A<yymmdd><k>.ADI  an activation: the contacts made from reference
 *                     number k ('A'..'Z') of that UTC day, in the order
 *                     they were first used
 *   H<yymmdd>.ADI     the day's hunted contacts
 *   SPOTQ.TXT         the self-spot queue (pota_queue_line)
 *   POTASPOT.JSN, SOTASPOT.JSN   spot lists (pota_spot.h)
 * @k: 0 'A' .. 25 'Z'; -1 the hunter's file. 0, or -1 (@date or @k bad). */
int pota_file_name(char *out, int size, uint32_t date, int k);

/* A self-spot waiting for Wi-Fi (phase 2 sends it), one line of
 * SPOTQ.TXT: "<prog> <ref> <kHz> <mode> <yyyymmdd> <hhmmss> <comment>",
 * e.g. "POTA US-1234 14062.0 CW 20261217 141500 QRT 1500z". Bytes written,
 * -1 if it does not fit or a field is bad. */
struct pota_selfspot {
    uint8_t prog;
    char ref[POTA_REF_MAX + 1];
    uint32_t hz;
    char mode[POTA_MODE_MAX + 1];
    uint32_t date, time;
    char comment[32];
};
int pota_queue_line(char *out, int size, const struct pota_selfspot *s);
/* a line back (to @n bytes, the newline left out): 0, or -1 if it is not one */
int pota_queue_parse(const char *line, int n, struct pota_selfspot *s);

#endif
