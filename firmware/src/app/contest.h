/* Contest logging (contest.c): the logic of MENU > DIGITAL > CONTEST
 * (contest_ui.c), apart from LVGL, FreeRTOS and the card, so the host
 * tests run it (tests/test_contest.c). docs/CONTEST.md says what it does.
 *
 * The scoring, the dupe rule and the Cabrillo text are shackbox-modes'
 * (crates/contest, include/shackbox_contest.h, called by the page); here:
 *
 *   - the contests the page offers (struct contest_preset): ARRL Field
 *     Day as the library has it, and four general ones built from the
 *     library's exchange kinds;
 *   - what is typed: the call and the exchange on one line, each field
 *     checked as the library checks it (so the page says what is wrong
 *     before logging), a missing RST filled in;
 *   - the page's copy of the log (struct contest_book): the same
 *     contacts, in the same order, as the library's, for the screen, the
 *     ADIF and the rates;
 *   - the journal on the card, a line a change, only ever appended: a
 *     contact, a removal, the setup. Each line ends in a checksum, so a
 *     line cut short by a pulled card or a power cut, or garbage, is
 *     skipped when the log is read again, and the next line starts on a
 *     line of its own;
 *   - the rates (contacts an hour over the last 10 and 60 minutes);
 *   - ADIF 3 records with the exchange (STX_STRING, SRX_STRING and the
 *     fields ADIF has for them: CLASS, ARRL_SECT, STATE, CQZ, GRIDSQUARE,
 *     SRX, STX);
 *   - the card's file names.
 *
 * Nothing here keys or tunes: the page reads the radio's frequency and
 * mode, that is all. Time is whole numbers: date YYYYMMDD, time HHMMSS
 * (UTC), frequency in Hz. */
#ifndef CONTEST_H
#define CONTEST_H

#include <stdint.h>
#include "shackbox_contest.h"
#include "shackbox_kmem.h"              /* struct sbx_kmem_ctx: the CW keyer's macros */

#define CONTEST_N         500           /* contacts in a log: the library's (shackbox_contest.h) */
#define CONTEST_CALL_MAX  13            /* as the library keeps them */
#define CONTEST_MODE_MAX  7
#define CONTEST_SENT_MAX  15
#define CONTEST_RCVD_MAX  19
#define CONTEST_TYPED_MAX 22            /* the call and the exchange typed on one line */
#define CONTEST_LINE_MAX  112           /* a journal line, its CR LF in */
#define CONTEST_ADIF_MAX  400           /* an ADIF record at most */

/* the contests offered, in the page's order: Field Day first */
enum { CONTEST_FD, CONTEST_SERIAL, CONTEST_STATE, CONTEST_ZONE, CONTEST_GRID, CONTEST_PRESETS };

/* Field Day bonus kinds, as shackbox_contest.h sbx_fd_bonus numbers them:
 * 0 emergency power (count = transmitters), 1 media, 2 public location,
 * 3 information table, 4 message to SM/SEC, 5 messages handled (count),
 * 6 satellite, 7 alternate power, 8 W1AW bulletin, 9 educational,
 * 10 elected official, 11 agency visit, 12 GOTA contacts (count), 13 GOTA
 * coach, 14 web submission, 15 youth (count), 16 social media, 17 safety
 * officer, 18 site responsibilities. The library caps each and allows it
 * only for the class set; here they are only kept and re-claimed. */
#define CONTEST_BONUS_N 19

#define CONTEST_MY_NONE 0xFF            /* struct contest_preset.my_kind: nothing to set */

struct contest_preset {
    char code[3];                       /* "FD": the journal's setup line, the export's names */
    uint16_t name;                      /* the screen's name (str_id.h) */
    uint16_t rcvd_hint;                 /* what they send, as a hint ("CLASS SECTION") */
    sbx_contest_rules rules;            /* Field Day: sbx_contest_field_day_in()'s, the same */
    uint8_t my_kind;                    /* our part set once: SBX_K_*, CONTEST_MY_NONE */
    uint8_t rst;                        /* an RST first, sent and received */
    uint8_t serial;                     /* we send our serial number */
};

/* preset @i, 0 if there is none */
const struct contest_preset *contest_preset(int i);
/* the preset with code @code ("FD"), -1 none */
int contest_preset_of(const char *code);

/* Field Day's power: the highest output used and where it came from
 * (the multiplier: shackbox_contest.h sbx_fd_set_in) */
enum { CONTEST_PWR_QRP_NATURAL, CONTEST_PWR_QRP, CONTEST_PWR_LOW, CONTEST_PWR_HIGH, CONTEST_PWRS };
uint32_t contest_power_mw(int pwr);     /* 5 W, 5 W, 100 W, 1500 W */
int contest_power_natural(int pwr);     /* 1: batteries, solar ... */
int contest_power_mult(int pwr);        /* 5, 2, 2, 1 */

/* ---- what is typed */

/* @in in capitals, runs of spaces one, none at the ends, only printable
 * ASCII kept (and '|' '*' dropped: the journal's own): into @out (@size);
 * its length */
int contest_norm(const char *in, char *out, int size);
/* the first word of @typed as the call, the rest as the exchange (both
 * through contest_norm); 1 if there is a call */
int contest_split(const char *typed, char *call, int call_size, char *exch, int exch_size);
/* a call the library takes: 3 to 13 letters, digits and '/', a letter
 * and a digit among them (crates/logbook Qso::validate) */
int contest_call_ok(const char *call);
/* @n bytes at @t, one field: does it look like kind @kind (SBX_K_*)?
 * As the library's Kind::accepts, in capitals */
int contest_kind_ok(int kind, const char *t, int n);

enum { CONTEST_EX_OK, CONTEST_EX_EMPTY, CONTEST_EX_SHORT, CONTEST_EX_LONG, CONTEST_EX_BAD };
/* the received exchange @rcvd against @p's fields: CONTEST_EX_*; for
 * _BAD the field's index into *@at (may be 0) */
int contest_exch_check(const struct contest_preset *p, const char *rcvd, int *at);
/* @rcvd with the RST left out filled in (599, 59 on phone) when @p's
 * exchange starts with one and a field is missing: into @out; its length */
int contest_rcvd_fill(const struct contest_preset *p, const char *mode, const char *rcvd, char *out, int size);
/* our part (MY EXCH) as typed: checked for @p and into @out
 * normalised: 1, or 0 if it is not one (Field Day: "1B CT", class and
 * section; else one field of my_kind) */
int contest_my_ok(const struct contest_preset *p, const char *in, char *out, int size);
/* Field Day: the class's transmitters and letter in our part "1B CT": 1, 0 none */
int contest_fd_class(const char *my_exch, int *transmitters, int *letter);

/* ---- modes, time */

enum { CONTEST_CW, CONTEST_PHONE, CONTEST_DATA };
/* the kind of mode @mode is, as the library groups them (mode_group) */
int contest_group(const char *mode);
/* the radio's mode (radio.h RADIO_*) as logged, "" for one not logged */
const char *contest_radio_mode(int radio_mode);
/* the modes the page may log instead of the radio's (MODE): 0 the
 * radio's, then FT8, FT4, RTTY, PSK31; "" past the end */
#define CONTEST_MODES 5
const char *contest_mode_pick(int i);
/* seconds since 2000-01-01 00:00 UTC (0 before; the library's seconds()) */
uint32_t contest_seconds(uint32_t date, uint32_t time);

/* ---- the page's copy of the log */

struct contest_qso {
    char call[CONTEST_CALL_MAX + 1];
    char mode[CONTEST_MODE_MAX + 1];
    char sent[CONTEST_SENT_MAX + 1];
    char rcvd[CONTEST_RCVD_MAX + 1];
    uint32_t date, time, hz;
    uint32_t log_id;                    /* its id in the one whole-radio logbook (0 none); not in CONTEST_FILE, RAM only */
};

struct contest_setup {
    int preset;                         /* CONTEST_FD .. */
    int power;                          /* CONTEST_PWR_* (Field Day) */
    char my_call[CONTEST_CALL_MAX + 1]; /* as the setup line has it ("" none) */
    char my_exch[CONTEST_SENT_MAX + 1]; /* our part: "1B CT", "CT", "5", "FN31"; "" not set */
};

struct contest_book {
    struct contest_setup set;
    uint16_t bonus[CONTEST_BONUS_N];        /* Field Day claims: 0 none, else the count (the plain yes/no bonuses 1); journal B lines, RAM only, cleared by contest_book_clear */
    int n;
    struct contest_qso q[CONTEST_N];
};

/* empty, Field Day, QRP on batteries, nothing set, no bonus claimed */
void contest_book_clear(struct contest_book *b);
/* claim bonus @kind (0..CONTEST_BONUS_N-1) with @count (0 unclaims it;
 * capped at 65535); out of range changes nothing */
void contest_bonus_set(struct contest_book *b, int kind, uint32_t count);
/* bonus @kind's count into *@count: 1 claimed (count > 0), 0 not */
int contest_bonus_get(const struct contest_book *b, int kind, uint32_t *count);

/* ---- bonus claims as a line of tokens, for the editor on the radio
 *
 * One token a claim: a plain bonus is its code ("MEDIA"), a counted one its
 * code and a number ("EMERG 4", "YOUTH 3", "MSGS 2", "GOTA 25"). The codes
 * are contest.c's bonus_code (CONTEST_BONUS_N of them). Case is ignored. */

/* the claims of @b as a token line into @out (@size): its length (0 none) */
int contest_bonus_text(const struct contest_book *b, char *out, int size);
/* @text (a token line) into @b's claims, replacing them all (cleared
 * first): how many claims were set; *@bad the tokens not understood */
int contest_bonus_parse(struct contest_book *b, const char *text, int *bad);
/* bonus @kind's short code ("MEDIA"), "" out of range; and the kind of a
 * code (-1 none). For the editor's help and the parser. */
const char *contest_bonus_code(int kind);
int contest_bonus_kind(const char *code);
/* 1 if @kind takes a count (emergency transmitters, messages handled,
 * GOTA contacts, youth), 0 for a plain yes/no bonus */
int contest_bonus_counted(int kind);
/* 0: a contact the library takes (call, date, time, mode); else -1 */
int contest_qso_ok(const struct contest_qso *q);
/* @q added at the end: 0, -1 not a contact, -2 full */
int contest_book_add(struct contest_book *b, const struct contest_qso *q);
/* contact @i removed (the later ones move down): 0, -1 none */
int contest_book_remove(struct contest_book *b, int i);
/* the last contact like @q (call, date, time): its index, -1 none */
int contest_book_find(const struct contest_book *b, const struct contest_qso *q);
/* the serial number our next contact sends: one more than the last's */
int contest_next_serial(const struct contest_book *b);
/* our exchange for a contact in @mode: @b's part, an RST and the serial
 * as @b's preset has them; its length (0: our part not set) */
int contest_sent(const struct contest_book *b, const char *mode, int serial, char *out, int size);
/* contacts an hour: those of the last 10 minutes times 6, and those of
 * the last 60 minutes, up to @now (contest_seconds); later ones (a clock
 * set back) not counted */
void contest_rates(const struct contest_book *b, uint32_t now, uint32_t *per10, uint32_t *per60);

/* ---- the CW keyer's macros, filled from the log (kmem.h, shackbox_kmem.h)
 *
 * The contest page sends a keyer memory through kmem_send(), which fills
 * its {MYCALL} {CALL} {RST} {NR} {EXCH} {CLASS} {SECT} {GRID} from a
 * context. contest_keyctx builds that context from the setup, the call
 * being worked and the radio's mode. The strings live in @buf; @c points
 * into it, so @buf must outlive @c. Nothing here keys: it only fills the
 * text (the send is the KEYER's one audited way out, kmem_send). */
struct contest_keybuf {
    char rst[8];                        /* 599 / 59 by the mode */
    char exch[CONTEST_SENT_MAX + 1];    /* our sent exchange ("1B CT") */
    char cls[8];                        /* Field Day class ("1B") */
    char sect[8];                       /* Field Day section ("CT") */
    char grid[8];                       /* our grid, GRID contests */
};
/* @mycall our call (SET > My Station), @call the one being worked ("" or
 * NULL: none), @mode the radio's mode; @serial the next serial number */
void contest_keyctx(const struct contest_book *b, const char *mycall, const char *call, const char *mode,
                    int serial, struct contest_keybuf *buf, struct sbx_kmem_ctx *c);

/* ---- the journal: CONTEST_FILE in \SHACKBOX\LOGS (sd_paths.h)
 *
 *   S|FD|K1ABC|1B CT|0*5A        setup: preset, our call, our part, power
 *   Q|20260627|180100|14025000|CW|W1AW|1B CT|3A CT*1C    a contact
 *   X|20260627|180100|W1AW*44    the last such contact removed
 *   B|1|0*73                     a Field Day bonus claimed: kind, count
 *
 * '|' between fields, '*' and two hex digits (the XOR of the bytes before
 * the '*'), CR LF. A line written and read back is the same. */
int contest_line_setup(char *out, int size, const struct contest_setup *s);
int contest_line_qso(char *out, int size, const struct contest_qso *q);
int contest_line_del(char *out, int size, const struct contest_qso *q);
/* a Field Day bonus claim line "B|<kind>|<count>": its length, -1 if
 * @kind is out of range or it does not fit */
int contest_line_bonus(char *out, int size, int kind, uint32_t count);

enum { CONTEST_L_SETUP = 1, CONTEST_L_QSO, CONTEST_L_DEL, CONTEST_L_BONUS };
/* one line (@n bytes, its line end left out) applied to @b: CONTEST_L_*,
 * or -1 not a line (a bad checksum, a field missing or bad), -2 the log
 * full, -3 a removal of a contact not there. A contact the same as the
 * last one, to the second, is that line written twice: not added again. */
int contest_apply(struct contest_book *b, const char *line, int n);

struct contest_load {
    int lines;                          /* applied */
    int bad;                            /* skipped: bad, or past what the log holds */
    int cut;                            /* the last line had no line end (skipped: a write cut short) */
};
/* the journal's text @s (@n bytes) read into @b (cleared first); what
 * was skipped into *@r. Never past @n; any bytes. */
void contest_load(struct contest_book *b, const char *s, int n, struct contest_load *r);

/* ---- ADIF 3 (adif.org): the header, and contact @i of @b with
 * STATION_CALLSIGN @my_call ("" left out): bytes, -1 if @size is too small
 * (CONTEST_ADIF_MAX always does) or there is no contact @i */
int contest_adif_header(char *out, int size);
int contest_adif_record(char *out, int size, const struct contest_book *b, int i, const char *my_call);

/* ---- names on the card (folder: SDP_LOGS, sd_paths.h) */

/* an export: <code><yymmdd>.<ext>, the first contact's UTC day
 * ("FD260627.LOG" Cabrillo, ".ADI" ADIF): 0, -1 no contacts or no room */
int contest_export_name(char *out, int size, const struct contest_book *b, const char *ext);
/* an older journal kept by NEW: CONT0001.TXT .. CONT9999.TXT (@k 1..9999): 0, -1 */
int contest_old_name(char *out, int size, int k);

#endif
