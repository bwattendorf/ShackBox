/* "Is this station needed?" in the firmware (needed.c): one answer, shown
 * the same way on every list, for every station the radio decodes, spots or
 * hears -- needed, worked, or not counting, with the reason.
 *
 * The rules live in shackbox-modes (crates/needed, shackbox_needed.h): this
 * is the radio glue. The store of what is already worked and confirmed is
 * kept in memory lent from the heap, ONLY while "needed flags" is ON (about
 * 38 kB; freed when OFF, so OFF costs no RAM). It is loaded from
 * BOOK\NEEDED.BIN and re-indexed from the logbook when that file is missing
 * or stale ("log not indexed" until then); the card work is needed_card.c,
 * driven by the remote task, so the GUI never blocks on the card.
 *
 * TASKS: needed_flag/mark/line/detail_text/gen and the is_ and mask readers
 * are for any task; needed_sound is the GUI's. Everything that sets, fills,
 * loads or saves is the remote task's alone. needed.c's lock keeps the two
 * apart: the GUI waits a few milliseconds at most, for one contact being
 * added, never for the card.
 *
 * needed_flag() is the one call every caller uses -- the FT8/FT4 decode
 * list, the CW skimmer, the POTA and SOTA spot lists, the D-STAR/DMR/C4FM
 * last-heard and RX-history rows, the entry card. The flag is drawn as a
 * LETTER and a SHAPE at the row's left edge and a THEME colour, never colour
 * alone (so it reads in grey-scale and for a colour-blind operator). A touch
 * on a row builds every award's answer in words (needed_detail_text).
 *
 * Nothing here transmits, keys or tunes. There is no network code. The
 * entity of a call is resolved from the shared awards prefix table
 * (CTY.CSV, the AWARDS app's table): needed adds no second prefix table.
 */
#ifndef NEEDED_H
#define NEEDED_H

#include <stdint.h>
#include "shackbox_needed.h" /* SBX_FLAG_*, SBX_REASON_*, SBX_NA_*, SBX_STATUS_* */

/* NEEDED IN THE FIRMWARE: 1 links it, 0 leaves it out (needed_flag always
 * answers "off", nothing is allocated). */
#ifndef NEEDED_BUILD
#define NEEDED_BUILD 1
#endif

/* The settings byte value (settings.h needed_marks / needed_sound) that
 * means ON: any other value is OFF (the default, a reset, every older
 * file). Both default OFF, so a radio that never turns them on spends no
 * RAM and makes no sound. */
#define NEEDED_SAVED_ON 0x5A

/* The path a contact was heard or made on. It sets the ADIF PROP_MODE the
 * rules read, so a contact through a land repeater or a hotspot/reflector
 * counts for nothing (every award is "-"). */
enum needed_path {
    NEEDED_PATH_DIRECT = 0,   /* simplex or direct: real flags */
    NEEDED_PATH_REPEATER = 1, /* a land repeater: does not count ("via repeater") */
    NEEDED_PATH_HOTSPOT = 2,  /* a hotspot, reflector or internet link ("via hotspot") */
    NEEDED_PATH_SATELLITE = 3 /* via a satellite (counts only for the Satellite award) */
};

/* What a caller knows about a station beyond its call, band and mode. Any
 * field left 0 or NULL is "not known". */
struct needed_extra {
    const char *grid;         /* Maidenhead, 4 or 6 characters, or NULL */
    const char *state;        /* US state code, or NULL */
    int state_sure;           /* 1 the state is certain; 0 a guess (never a "new" flag) */
    const char *maybe_states; /* a comma list of candidate state codes when !state_sure */
    const char *park;         /* their POTA reference, or NULL */
    const char *summit;       /* their SOTA reference, or NULL */
    const char *iota;         /* "NA-001", or NULL */
    uint16_t dxcc;            /* ADIF entity, 0 = not known: worked out from the call (dxcc.h) */
    int wanted;              /* 1 the operator marked this a wanted call */
};

/* needed_result.flag, after the engine's SBX_FLAG_*: the call's likely entity
 * would be a new one, but it does not tell it surely ("E?") */
#define NEEDED_FLAG_MAYBE_ENTITY 100

/* How to draw the mark at the row's left edge. NEVER colour alone: the
 * letter(s) and the shape tell every flag apart in grey-scale. */
enum needed_shape {
    NEEDED_SHAPE_NONE = 0,   /* nothing: worked and confirmed, or no award wants it */
    NEEDED_SHAPE_SOLID = 1,  /* a solid bar: a brand new one */
    NEEDED_SHAPE_HOLLOW = 2, /* a hollow bar: new on band or mode, or a guessed state */
    NEEDED_SHAPE_DOTTED = 3  /* a dotted bar: worked but not confirmed */
};

/* A theme colour (needed.c turns it into a real colour from ui/theme). No
 * red against green: only these four. */
enum needed_colour {
    NEEDED_COL_NONE = 0,
    NEEDED_COL_ORANGE = 1, /* a new entity, zone, prefix, island */
    NEEDED_COL_SKY = 2,    /* a new state */
    NEEDED_COL_YELLOW = 3, /* a new grid, park, summit, or a wanted call */
    NEEDED_COL_GREY = 4    /* a guess, worked-not-confirmed, or does not count */
};

/* The answer for one station. */
struct needed_result {
    int on;         /* 0: the needed system is off or not indexed (letter is empty) */
    uint32_t flag;  /* the one flag to show, an SBX_FLAG_* (0 = none) */
    uint32_t more;  /* how many further awards also flag this station */
    uint32_t maybe; /* when the state is a guess: how many candidate states would be new */
    int reason;     /* the SBX_REASON_* for the "-" (0 when the top flag counts) */
    char letter[6]; /* the letter(s) to draw, NUL-terminated: "E", "Eb", "E?", "S", "S?", "?", "-", "" */
    int shape;      /* enum needed_shape */
    int colour;     /* enum needed_colour */
};

/* ---- the needed system's life (any task may read on/indexed) ---- */

/* Turn the needed system on or off. ON lends ~38 kB from the heap and asks
 * the card owner to load or re-index the store; OFF gives the memory back
 * (so OFF costs no RAM). @awards_mask is the awards that are on (a bit per
 * SBX_NA_*, from needed_awards_load). Returns 1 on, 0 off (ON returns 0 and
 * stays off if the heap could not lend the memory). */
int needed_set_on(int on, uint32_t awards_mask);
int needed_is_on(void);        /* 1 if on and the memory is held */
int needed_is_indexed(void);   /* 1 if the store is loaded and good for the log */
void needed_set_awards(uint32_t awards_mask); /* change which awards are on */
uint32_t needed_awards_mask(void);
/* Changes whenever an answer may be another one than before (a contact
 * logged, the store ready, the awards picked, on or off): a page that draws
 * its marks only when its list changes asks this too. */
uint32_t needed_gen(void);

/* The operator's home position (microdegrees) for the distance rules (the
 * 50-mile VUCC and 200-km-in-own-country IOTA kind). @known 0 clears it. */
void needed_set_home(int known, int32_t lat_e6, int32_t lon_e6);
/* Where we are operating now (for a portable/location award). */
void needed_set_here(int known, int32_t lat_e6, int32_t lon_e6);

/* The UTC now (from the radio's clock), so a decode carries a valid date
 * and time; without it a sensible default is used. @yyyymmdd before
 * 1945-11-01 is ignored. */
void needed_set_now(uint32_t yyyymmdd, uint32_t hhmmss);

/* ---- the one call every list makes ---- */

/* The flag for a station, into @out. @call is its call sign; @band is the
 * ADIF band name ("20M"); @mode is the ADIF mode ("FT8", "USB", "FM",
 * "DSTAR", ...); @submode refines it (may be NULL); @path is where it was
 * heard (enum needed_path); @extra is what else is known (may be NULL).
 * Safe at any time: when the system is off or not indexed @out->on is 0 and
 * the letter is empty; also with no @call or no amateur @band (NULL).
 * Never keys or tunes; never touches the card. */
void needed_flag(const char *call, const char *band, const char *mode,
                 const char *submode, int path, const struct needed_extra *extra,
                 struct needed_result *out);

/* The short row prefix for a list: the flag's LETTER and a trailing space
 * ("E ", "Eb ", "S ", "S? ", "? ", "- "), into @out (@cap bytes, always
 * NUL-terminated when @cap > 0). The letter already tells every flag apart
 * in grey-scale, so a list row needs only to prepend this. Empty (returns 0)
 * when the system is off or not indexed, or the station is worked and
 * confirmed, or what the awards ask of it is not known (no mark). The last
 * few rows' marks are remembered, so a list may ask at every redraw. Same
 * inputs as needed_flag; never keys or tunes. */
int needed_mark(const char *call, const char *band, const char *mode,
                const char *submode, int path, const struct needed_extra *extra,
                char *out, uint32_t cap);

/* ---- for a row the operator touches: the words for every award ---- */

/* Build, into @out (@cap bytes, NUL-terminated), one line per award that is
 * on, saying where @call stands and, when it does not count, why -- in
 * English (@lang 0) or Japanese (@lang 1). Returns the number of lines.
 * The same inputs as needed_flag. */
int needed_detail_text(const char *call, const char *band, const char *mode,
                       const char *submode, int path, const struct needed_extra *extra,
                       int lang, char *out, uint32_t cap);

/* The entry card's one line under the call being logged: a short phrase
 * ("new entity", "worked, not confirmed", "via repeater: counts for
 * nothing", ...) in @lang, into @out. Returns the length. */
int needed_line(const char *call, const char *band, const char *mode,
                    const char *submode, int path, const struct needed_extra *extra,
                    int lang, char *out, uint32_t cap);

/* ---- the alert sound (speaker only; never while transmitting) ---- */

enum needed_sound_kind {
    NEEDED_SOUND_NONE = 0, /* no sound */
    NEEDED_SOUND_NEW = 1,  /* a short two-tone: a brand new one */
    NEEDED_SOUND_BM = 2    /* one tick: new on a band or mode */
};

/* Whether to sound an alert for a station just flagged, and which. @on is
 * the "needed sound" setting (OFF by default: 0 is always silent). @flag is
 * what needed_flag gave; @tx_active non-zero means the radio is keying (then
 * always silent). The same @call is never sounded twice inside ten minutes,
 * and a guess (a possible state) never sounds. @now_ms is the millisecond
 * clock. Returns an enum needed_sound_kind. Call it when a new row appears,
 * not every refresh. */
int needed_sound(int on, uint32_t flag, const char *call, int tx_active, uint32_t now_ms);

/* ---- the awards the operator is working on (AWARDS.TXT) ---- */

/* Read an AWARDS.TXT image (@text, @len bytes) into the on-mask (a bit per
 * SBX_NA_*). A missing or damaged file is read leniently (whatever lines
 * parse); the caller decides a default when nothing does. */
uint32_t needed_awards_load(const uint8_t *text, uint32_t len);

/* Write the AWARDS.TXT for @mask into @out (@cap bytes). Returns the length
 * written, or -1 if it does not fit. One award name a line, so the file
 * stays something a person can read and edit. */
int needed_awards_save(uint32_t mask, char *out, uint32_t cap);

/* The ASCII name used in AWARDS.TXT for an award index (0..SBX_NA_COUNT-1),
 * or NULL for a bad index. Also the on-screen name (English) and whether its
 * rules were checked against the sponsor. */
const char *needed_award_key(uint32_t award);
const char *needed_award_name(uint32_t award, int lang); /* lang 0 EN, 1 JA */
int needed_award_checked(uint32_t award);                /* 1 checked, 0 strict, -1 bad */

/* ---- feeding the store (needed_card.c, or a test) ---- */

/* Hand the store the bytes of BOOK\NEEDED.BIN. Returns 1 loaded and good
 * for the current log, 0 refused or stale (the system stays "not indexed").
 * @log_id is the newest contact number the logbook holds now. */
int needed_store_load(const uint8_t *bytes, uint32_t len, uint32_t log_id);

/* The same, but the caller judges: 1 read (still not indexed: then
 * needed_index_done() says it is good) with the stamp it was saved with, 0
 * refused. */
int needed_store_read(const uint8_t *bytes, uint32_t len, uint32_t *log_id, uint32_t *log_sum);
/* The stamp the next needed_store_save() writes: how far into the log the
 * store goes, and a check value of the log there. */
void needed_store_stamp(uint32_t log_id, uint32_t log_sum);
/* The lists that ran out of room (sbx_needed_full), 0 none. */
uint32_t needed_store_full(void);

/* Save the store to @out (@cap bytes) for BOOK\NEEDED.BIN. Returns the
 * length, or -1 if it does not fit / the system is off. */
int needed_store_save(uint8_t *out, uint32_t cap);
uint32_t needed_store_max_bytes(void);

/* Start a fresh index at @log_id (an empty store), then fold contacts in
 * log order with needed_index_add_adif, and finish with needed_index_done.
 * A store that was good goes on answering until then, if the heap has room
 * for two. */
void needed_index_begin(uint32_t log_id);
/* Fold one logged contact (one ADIF record, @n bytes ending <EOR>). */
void needed_index_add_adif(const char *adif, int n);
/* The same, confirmed by the SBX_QSL_* in @qsl as well as by its own fields. */
void needed_index_add_qsl(const char *adif, int n, int qsl);
/* The index is complete: the store is good, the marks show. */
void needed_index_done(void);
/* Not good any more, or given up half way (a card error, another card): no
 * marks until the next needed_index_done. */
void needed_index_drop(void);

/* A contact saved in the log since (needed_card.c finds it there once the
 * log's writer has appended it): folded into the store at once, so the
 * flags follow it without a re-index. Nothing while not indexed. */
void needed_after_save(const char *adif, int n);

#endif /* NEEDED_H */
