/* Scout's band hopping and what it heard: see scout.h */
#include "ft8_view.h"
#include "maiden.h"
#include "scout.h"
#include "world_map.h"

#define DAY ((int32_t)SCOUT_DAY_SLOTS)

int scout_n_bands(void)
{
    int n;

    (void)ft8_dials(0, &n);
    return n < SCOUT_BANDS ? n : SCOUT_BANDS;
}

uint32_t scout_band_hz(int i)
{
    int n;
    const uint32_t *t = ft8_dials(0, &n);

    return i >= 0 && i < n && i < SCOUT_BANDS ? t[i] : 0;
}

const char *scout_band_name(int i)
{
    uint32_t hz = scout_band_hz(i);

    if (!hz)
        return "?";
    return hz < 2000000 ? "160" : hz < 4000000 ? "80" : hz < 6000000 ? "60" : hz < 8000000 ? "40"
         : hz < 11000000 ? "30" : hz < 15000000 ? "20" : hz < 19000000 ? "17" : hz < 22000000 ? "15"
         : hz < 25000000 ? "12" : hz < 30000000 ? "10" : hz < 54000000 ? "6" : hz < 148000000 ? "2"
         : "70cm";
}

static void clear_scan(struct scout *s)
{
    for (int i = 0; i < SCOUT_BANDS; i++) {
        struct scout_band *b = &s->b[i];

        b->decodes = b->slots = b->far_km = 0;
        b->far_call[0] = 0;
        b->last_s = 0;
    }
    for (int i = 0; i < SCOUT_HIST; i++) {
        s->hist[i].slot = -1;
        s->hist[i].band = -1;
    }
    s->hist_at = 0;
    s->n_spots = s->spot_next = 0;
    s->have_scan = 0;
    s->end = SCOUT_END_NONE;
    s->start_s = s->last_s = -1;
}

void scout_init(struct scout *s)
{
    s->ticked = (uint16_t)((1u << scout_n_bands()) - 1u);
    s->slots = SCOUT_SLOTS_DEF;
    s->running = 0;
    s->band = -1;
    s->on_band = 0;
    s->planned = -1;
    s->want_hz = s->saved_hz = 0;
    s->saved_mode = 0;
    s->tuned_ms = s->stop_ms = 0;
    s->seq = 0;
    clear_scan(s);
}

int scout_tick_band(struct scout *s, int i, int on)
{
    uint16_t m;

    if (i < 0 || i >= scout_n_bands())
        return -1;
    m = on ? (uint16_t)(s->ticked | 1u << i) : (uint16_t)(s->ticked & ~(1u << i));
    if (!m)
        return -1;                      /* one band at least */
    s->ticked = m;
    s->seq++;
    return 0;
}

void scout_set_slots(struct scout *s, int n)
{
    s->slots = (uint8_t)(n < 1 ? 1 : n > SCOUT_SLOTS_MAX ? SCOUT_SLOTS_MAX : n);
    s->seq++;
}

static int ticked(const struct scout *s, int i)
{
    return i >= 0 && (s->ticked >> i & 1u);
}

/* the first band ticked after @from (from the first with -1), round the
 * end; @from itself if it is the only one */
static int next_ticked(const struct scout *s, int from)
{
    int n = scout_n_bands();

    for (int k = 1; k <= n; k++) {
        int i = ((from < 0 ? -1 : from) + k) % n;

        if (ticked(s, i))
            return i;
    }
    return -1;
}

static void remember(struct scout *s, int slot, int band)
{
    s->hist[s->hist_at].slot = (int16_t)slot;
    s->hist[s->hist_at].band = (int8_t)band;
    s->hist[s->hist_at].done = 0;
    s->hist_at = (uint8_t)((s->hist_at + 1) % SCOUT_HIST);
}

/* the slots planned that have ended by UTC @utc_ms: counted in their
 * band's summary, once */
static void credit(struct scout *s, int32_t utc_ms)
{
    int k;

    if (utc_ms < 0)
        return;
    k = (int)(utc_ms / FT8_SLOT_MS);
    for (int n = 0; n < SCOUT_HIST; n++) {
        int i = (s->hist_at + n) % SCOUT_HIST;     /* the oldest first */
        int slot = s->hist[i].slot, b = s->hist[i].band, ago;

        if (slot < 0 || b < 0 || s->hist[i].done)
            continue;
        ago = (k - slot + DAY) % DAY;
        if (ago < 1 || ago >= DAY / 2)
            continue;                   /* under way, or still to come */
        s->hist[i].done = 1;
        s->b[b].slots++;
        s->b[b].last_s = (uint32_t)slot * 15u;
        s->seq++;
    }
}

/* slot @t (of the day) is coming or has just begun: its band, and a hop
 * there if it is another (1, *@tune_hz) */
static int plan(struct scout *s, int t, uint32_t now_ms, uint32_t *tune_hz)
{
    int hop = 0, nb = s->band;

    if (s->planned >= 0) {
        int32_t skipped = ((int32_t)t - s->planned - 1 + DAY) % DAY;

        /* slots not planned (the glue was late, or the time was lost): the
         * radio stayed on the band all the same */
        skipped = skipped > SCOUT_SLOTS_MAX ? SCOUT_SLOTS_MAX : skipped;
        s->on_band = (uint8_t)(s->on_band + skipped);
    }
    if (!ticked(s, s->band) || s->on_band >= s->slots)
        nb = next_ticked(s, s->band);
    if (nb != s->band) {
        s->band = (int8_t)nb;
        s->on_band = 0;
        s->want_hz = scout_band_hz(nb);
        s->tuned_ms = now_ms;
        *tune_hz = s->want_hz;
        hop = 1;
    } else if (s->on_band >= s->slots) {
        s->on_band = 0;                 /* one band only: round again */
    }
    s->on_band++;
    s->planned = (int16_t)t;
    remember(s, t, s->band);
    s->last_s = t * 15;
    s->seq++;
    return hop;
}

int scout_start(struct scout *s, int32_t utc_ms, uint32_t hz, int mode, int hotspot, uint32_t now_ms,
                uint32_t *tune_hz)
{
    int first;

    if (s->running)
        return SCOUT_E_RUNNING;
    if (hotspot)
        return SCOUT_E_HOTSPOT;
    first = next_ticked(s, -1);
    if (first < 0)
        return SCOUT_E_NO_BANDS;
    clear_scan(s);
    s->running = 1;
    s->have_scan = 1;
    s->saved_hz = hz;
    s->saved_mode = mode;
    s->band = (int8_t)first;
    s->on_band = 0;
    s->planned = -1;
    s->want_hz = scout_band_hz(first);
    s->tuned_ms = now_ms;
    *tune_hz = s->want_hz;
    if (utc_ms >= 0) {
        int k = (int)(utc_ms / FT8_SLOT_MS), into = (int)(utc_ms % FT8_SLOT_MS);
        uint32_t dummy;

        s->start_s = utc_ms / 1000;
        if (into <= SCOUT_LATE_MS) {
            (void)plan(s, k, now_ms, &dummy);   /* in time for this slot */
        } else if (into >= SCOUT_HOP_MS) {
            (void)plan(s, (k + 1) % DAY, now_ms, &dummy);
        } else {
            s->planned = (int16_t)k;    /* the rest of this one: not used */
            s->last_s = k * 15;
        }
    }
    s->seq++;
    return SCOUT_OK;
}

int scout_poll(struct scout *s, int32_t utc_ms, uint32_t now_ms, uint32_t *tune_hz)
{
    int k, into, t;

    if (!s->running || utc_ms < 0)
        return 0;
    if (s->start_s < 0)
        s->start_s = utc_ms / 1000;     /* the time came after the start */
    credit(s, utc_ms);
    k = (int)(utc_ms / FT8_SLOT_MS);
    into = (int)(utc_ms % FT8_SLOT_MS);
    if (into >= SCOUT_HOP_MS)
        t = (k + 1) % DAY;              /* the next slot, its signals not begun */
    else if (into <= SCOUT_LATE_MS)
        t = k;                          /* this one, just begun */
    else
        return 0;                       /* the middle of a slot: never */
    if (t == s->planned)
        return 0;
    return plan(s, t, now_ms, tune_hz);
}

int scout_moved(const struct scout *s, uint32_t hz, int usb, uint32_t now_ms)
{
    if (!s->running || now_ms - s->tuned_ms < SCOUT_MOVED_MS)
        return 0;
    return hz != s->want_hz || !usb;
}

int scout_stop(struct scout *s, int why, int32_t utc_ms, uint32_t now_ms, uint32_t *hz, int *mode)
{
    if (!s->running)
        return 0;
    s->running = 0;
    s->stop_ms = now_ms;
    s->end = (uint8_t)why;
    /* the slots that ended counted; the one under way, and the next if
     * already planned, did not finish on their band: dropped, their
     * decodes not Scout's (with no time: every slot not yet counted) */
    credit(s, utc_ms);
    for (int i = 0; i < SCOUT_HIST; i++)
        if (s->hist[i].slot >= 0 && !s->hist[i].done) {
            s->hist[i].slot = -1;
            s->hist[i].band = -1;
        }
    if (utc_ms >= 0)
        s->last_s = utc_ms / 1000;
    s->band = -1;
    s->seq++;
    if (why == SCOUT_END_TUNED)
        return 0;                       /* the operator's new frequency stays */
    *hz = s->saved_hz;
    *mode = s->saved_mode;
    return 1;
}

int scout_band_at(const struct scout *s, uint32_t slot_s)
{
    int slot;

    if (slot_s % 15u || slot_s >= 86400u)
        return -1;
    slot = (int)(slot_s / 15u);
    for (int i = 0; i < SCOUT_HIST; i++)
        if (s->hist[i].slot == slot && s->hist[i].band >= 0)
            return s->hist[i].band;
    return -1;
}

int scout_grid_code(const char *g)
{
    if (!g || g[0] < 'A' || g[0] > 'R' || g[1] < 'A' || g[1] > 'R' || g[2] < '0' || g[2] > '9' ||
        g[3] < '0' || g[3] > '9')
        return -1;
    return (((g[0] - 'A') * 18 + (g[1] - 'A')) * 10 + (g[2] - '0')) * 10 + (g[3] - '0');
}

void scout_grid_text(int c, char out[5])
{
    out[3] = (char)('0' + c % 10);
    c /= 10;
    out[2] = (char)('0' + c % 10);
    c /= 10;
    out[1] = (char)('A' + c % 18);
    out[0] = (char)('A' + c / 18 % 18);
    out[4] = 0;
}

static void put_spot(struct scout *s, int code, int band)
{
    struct scout_spot *p;

    for (int i = 0; i < s->n_spots; i++)
        if (s->spot[i].grid == code && s->spot[i].band == band) {
            if (s->spot[i].n < 255)
                s->spot[i].n++;
            return;
        }
    if (s->n_spots < SCOUT_SPOTS) {
        p = &s->spot[s->n_spots++];
    } else {                            /* full: over the oldest */
        p = &s->spot[s->spot_next];
        s->spot_next = (uint16_t)((s->spot_next + 1) % SCOUT_SPOTS);
    }
    p->grid = (uint16_t)code;
    p->band = (uint8_t)band;
    p->n = 1;
}

int scout_heard(struct scout *s, const struct ft8_line *l, int have_me, int32_t me_lat, int32_t me_lon)
{
    int band, code;
    char grid[5], call[SCOUT_CALL];
    struct scout_band *b;

    if (l->mode != FT8_M_FT8 || (band = scout_band_at(s, l->slot_s)) < 0)
        return -1;
    b = &s->b[band];
    if (b->decodes < 0xFFFF)
        b->decodes++;
    s->seq++;
    if (ft8_msg_grid(l->text, grid) || (code = scout_grid_code(grid)) < 0)
        return band;
    put_spot(s, code, band);
    if (have_me && !ft8_sender(l->text, call, sizeof call)) {
        int32_t lat, lon;
        uint32_t km;

        if (!maiden_pos(grid, &lat, &lon)) {
            km = maiden_geo_km(me_lat, me_lon, lat, lon);
            km = km > 0xFFFF ? 0xFFFF : km;
            if (km > b->far_km) {
                int i;

                b->far_km = (uint16_t)km;
                for (i = 0; call[i] && i < SCOUT_CALL - 1; i++)
                    b->far_call[i] = call[i];
                b->far_call[i] = 0;
            }
        }
    }
    return band;
}

int scout_feeding(const struct scout *s, uint32_t now_ms)
{
    return s->running || (s->have_scan && now_ms - s->stop_ms < SCOUT_GRACE_MS);
}

int scout_next(const struct scout *s, int32_t utc_ms, int *secs)
{
    int k, into, left, nb;
    int32_t ms;

    if (!s->running || utc_ms < 0 || s->planned < 0 || s->band < 0)
        return -1;
    k = (int)(utc_ms / FT8_SLOT_MS);
    into = (int)(utc_ms % FT8_SLOT_MS);
    left = s->slots > s->on_band ? s->slots - s->on_band : 0;
    nb = next_ticked(s, s->band);
    /* the hop: SCOUT_HOP_MS into the band's last slot */
    ms = (int32_t)(((s->planned - k + DAY) % DAY + left) * FT8_SLOT_MS) + SCOUT_HOP_MS - into;
    *secs = ms < 0 ? 0 : (int)((ms + 999) / 1000);
    return nb;
}

int scout_spot_xy(const struct scout_spot *p, int w, int h, int *x, int *y)
{
    char g[5];

    scout_grid_text(p->grid, g);
    return wmap_grid_xy(g, w, h, x, y);
}
