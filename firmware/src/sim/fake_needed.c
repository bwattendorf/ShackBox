/* The simulator's stand-in for the needed-flags module (app/needed.c). The
 * simulator does not link the award-rules engine (crates/needed, the
 * sbx_needed_* interface), so this fakes a plausible answer per call sign so
 * the marks DRAW on every list for the screenshots -- the layout, the letter
 * and the shape, exactly where the real engine would put them. The radio
 * links the real app/needed.c; nothing here ships. The rule below is a
 * deterministic cosmetic stand-in, not the award rules.
 *
 * The flags read ON here so the pictures show the feature; on a radio the
 * operator turns "needed flags" on in SET (OFF by default). */
#include "needed.h"
#include "shackbox_logj.h"

#include <string.h>

static uint32_t g_mask = 0xFFFFFFFFu;

int needed_set_on(int on, uint32_t m) { (void)on; g_mask = m; return 1; }
int needed_is_on(void) { return 1; }
int needed_is_indexed(void) { return 1; }
void needed_set_awards(uint32_t m) { g_mask = m; }
uint32_t needed_awards_mask(void) { return g_mask; }
void needed_set_home(int k, int32_t a, int32_t b) { (void)k; (void)a; (void)b; }
void needed_set_here(int k, int32_t a, int32_t b) { (void)k; (void)a; (void)b; }
void needed_set_now(uint32_t d, uint32_t t) { (void)d; (void)t; }

static unsigned call_hash(const char *c)
{
    unsigned h = 0;
    for (; c && *c; c++)
        h = h * 31u + (unsigned char)*c;
    return h;
}

void needed_flag(const char *call, const char *band, const char *mode, const char *sm,
                 int path, const struct needed_extra *ex, struct needed_result *out)
{
    unsigned h;
    (void)band; (void)mode; (void)sm; (void)ex;
    memset(out, 0, sizeof *out);
    if (!call || !call[0])
        return;
    out->on = 1;
    if (path == NEEDED_PATH_REPEATER || path == NEEDED_PATH_HOTSPOT) {
        strcpy(out->letter, "-");
        out->shape = NEEDED_SHAPE_NONE;
        out->colour = NEEDED_COL_GREY;
        out->reason = path == NEEDED_PATH_REPEATER ? SBX_REASON_VIA_REPEATER : SBX_REASON_VIA_LINK;
        return;
    }
    if (!strncmp(call, "KH6", 3)) {     /* the real one asks dxcc.c: likely Hawaii */
        strcpy(out->letter, "E?");
        out->flag = NEEDED_FLAG_MAYBE_ENTITY;
        out->shape = NEEDED_SHAPE_HOLLOW;
        out->colour = NEEDED_COL_GREY;
        return;
    }
    h = call_hash(call) % 6u;
    switch (h) {
    case 0: strcpy(out->letter, "E");  out->flag = SBX_FLAG_NEW_ENTITY; out->shape = NEEDED_SHAPE_SOLID;  out->colour = NEEDED_COL_ORANGE; break;
    case 1: strcpy(out->letter, "S");  out->flag = SBX_FLAG_NEW_STATE;  out->shape = NEEDED_SHAPE_SOLID;  out->colour = NEEDED_COL_SKY;    break;
    case 2: strcpy(out->letter, "Eb"); out->flag = SBX_FLAG_NEW_ENTITY_BM; out->shape = NEEDED_SHAPE_HOLLOW; out->colour = NEEDED_COL_ORANGE; out->more = 1; break;
    case 3: strcpy(out->letter, "S?"); out->flag = SBX_FLAG_NEW_STATE; out->shape = NEEDED_SHAPE_HOLLOW; out->colour = NEEDED_COL_GREY; out->maybe = 2; break;
    case 4: strcpy(out->letter, "?");  out->flag = SBX_FLAG_NONE; out->shape = NEEDED_SHAPE_DOTTED; out->colour = NEEDED_COL_GREY; break;
    default: out->letter[0] = 0;       out->flag = SBX_FLAG_NONE; out->shape = NEEDED_SHAPE_NONE; out->colour = NEEDED_COL_NONE; break; /* worked+confirmed: no mark */
    }
}

int needed_mark(const char *call, const char *band, const char *mode, const char *sm,
                int path, const struct needed_extra *ex, char *out, uint32_t cap)
{
    struct needed_result r;
    if (!out || cap == 0)
        return 0;
    out[0] = 0;
    needed_flag(call, band, mode, sm, path, ex, &r);
    if (!r.on || !r.letter[0])
        return 0;
    if ((uint32_t)(strlen(r.letter) + 2) > cap)
        return 0;
    strcpy(out, r.letter);
    strcat(out, " ");
    return (int)strlen(out);
}

int needed_detail_text(const char *c, const char *b, const char *m, const char *s,
                       int p, const struct needed_extra *e, int l, char *o, uint32_t cap)
{
    struct needed_result r;
    (void)b; (void)m; (void)s; (void)e;
    if (!cap)
        return 0;
    o[0] = 0;
    needed_flag(c, b, m, s, p, e, &r);
    if (!r.on)
        return 0;
    /* one cosmetic line so the touched-row words show in the pictures */
    if (r.letter[0] == 'E')
        strncpy(o, l ? "DXCC: \xe6\x96\xb0\xe8\xa6\x8f" /* 新規 */ : "DXCC: new entity", cap - 1);
    else if (r.letter[0] == 'S')
        strncpy(o, l ? "WAS: \xe6\x96\xb0\xe8\xa6\x8f\xe5\xb7\x9e" /* 新規州 */ : "WAS: new state", cap - 1);
    else if (r.letter[0] == '-')
        strncpy(o, l ? "\xe4\xb8\xad\xe7\xb6\x99\xe7\xb5\x8c\xe7\x94\xb1" /* 中継経由 */ : "via repeater/link: counts for nothing", cap - 1);
    else
        strncpy(o, l ? "\xe4\xba\xa4\xe4\xbf\xa1\xe6\xb8\x88" /* 交信済 */ : "worked before", cap - 1);
    o[cap - 1] = 0;
    return 1;
}

int needed_line(const char *c, const char *b, const char *m, const char *s,
                    int p, const struct needed_extra *e, int l, char *o, uint32_t cap)
{
    return needed_detail_text(c, b, m, s, p, e, l, o, cap);
}

int needed_sound(int on, uint32_t f, const char *c, int tx, uint32_t t)
{
    (void)c; (void)t;
    if (!on || tx)
        return NEEDED_SOUND_NONE;
    return f == SBX_FLAG_NEW_ENTITY || f == SBX_FLAG_NEW_STATE ? NEEDED_SOUND_NEW
           : f == SBX_FLAG_NEW_ENTITY_BM ? NEEDED_SOUND_BM : NEEDED_SOUND_NONE;
}

uint32_t needed_awards_load(const uint8_t *t, uint32_t n) { (void)t; (void)n; return g_mask; }
int needed_awards_save(uint32_t m, char *o, uint32_t cap) { (void)m; if (cap) o[0] = 0; return -1; }

/* names so the "Awards I flag" page draws real rows in the pictures (the
 * radio links the real engine, which also gives the Japanese names) */
static const char *const aw_names[] = {
    "DXCC Mixed", "DXCC CW", "DXCC Phone", "DXCC Digital", "DXCC Satellite",
    "DXCC Challenge", "DXCC 5-Band", "WAS Mixed", "WAS CW", "WAS Phone",
    "WAS Digital", "WAS RTTY", "WAS Satellite", "WAS Triple Play", "WAS America 250",
    "WAS 5-Band", "VUCC", "Fred Fish Memorial", "WAC Phone", "WAC CW",
    "WAC Digital", "WAC Image", "WAC Satellite", "WAZ", "WPX",
    "IOTA", "USA-CA", "POTA Hunter", "POTA Activator", "SOTA Chaser",
    "SOTA Activator", "WWFF"
};
const char *needed_award_key(uint32_t a) { return a < 32u ? aw_names[a] : 0; }
const char *needed_award_name(uint32_t a, int l) { (void)l; return a < 32u ? aw_names[a] : 0; }
int needed_award_checked(uint32_t a) { return a < 32u ? 1 : -1; }

int needed_store_load(const uint8_t *b, uint32_t n, uint32_t id) { (void)b; (void)n; (void)id; return 1; }
int needed_store_save(uint8_t *o, uint32_t cap) { (void)o; (void)cap; return -1; }
uint32_t needed_store_max_bytes(void) { return 0; }
void needed_index_begin(uint32_t id) { (void)id; }
void needed_index_add_adif(const char *a, int n) { (void)a; (void)n; }
void needed_index_add_qsl(const char *a, int n, int q) { (void)a; (void)n; (void)q; }
void needed_index_done(void) {}
void needed_after_save(const char *a, int n) { (void)a; (void)n; }
void needed_index_drop(void) {}
uint32_t needed_gen(void) { return 0; }
int needed_store_read(const uint8_t *b, uint32_t n, uint32_t *id, uint32_t *sum) { (void)b; (void)n; (void)id; (void)sum; return 0; }
void needed_store_stamp(uint32_t id, uint32_t sum) { (void)id; (void)sum; }
uint32_t needed_store_full(void) { return 0; }

/* BOOK\LOG.STA's lines (needed_card.c): none in the simulator */
int sbx_logj_status_parse(const uint8_t *line, uint32_t len, uint32_t *id, uint32_t *rev, int *service, int *state,
                          uint32_t *yyyymmdd)
{
    (void)line; (void)len; (void)id; (void)rev; (void)service; (void)state; (void)yyyymmdd;
    return -1;
}
