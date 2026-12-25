/* scout.c and scout_run.c: the band hopping against a made-up UTC clock
 * (the order, the unticked bands skipped, the wrap, a hop only between
 * slots, midnight, no time), the frequency given back at the stop, the
 * hotspot and the FT8 page, the summary and the map's places from fed
 * decodes, and that no Scout path ever asks for transmit. */
#include "host.h"
#define portTICK_PERIOD_MS 1
#include "../app/ft8_slot.c"
#include "../app/ft8_view.c"
#include "../ui/lanes.c"
#include "../app/maiden.c"
#include "../app/scout.c"
#include "../app/scout_run.c"
#include "world_map.h"                 /* world_map.c, sun.c: TEST_SRC_scout (src/Makefile) */

/* ---- the radio and the rest, as scout_run.c sees them */
struct radio_state radio;
struct gps_state gps;
static int requests;
static uint32_t req_hz[64];
static int req_mode[64];
static int32_t req_utc[64];
static int32_t utc_now = -1;            /* ft8_rx_utc_ms's answer */
static int scout_asked;                 /* ft8_rx_scout's last */
static int hs_linked;
static char my_grid[6] = "FN31";

void radio_request(uint32_t hz, int mode)
{
    if (requests < 64) {
        req_hz[requests] = hz;
        req_mode[requests] = mode;
        req_utc[requests] = utc_now;
    }
    requests++;
    radio.hz = hz;                      /* the radio task does it at once */
    if (mode >= 0)
        radio.mode = mode;
}

/* cp_tune.c's for a page that borrows the radio: from channel @from_ch (0
 * the operator's VFO), and back on it there, not by radio_request */
static uint16_t from_ch;
static int homes;
static uint32_t home_hz;
static int home_mode;
void cp_tune_from(struct cp_tune_way *w)
{
    memset(w, 0, sizeof *w);
    w->c.ch = from_ch;
    w->hz = radio.hz;
    w->mode = radio.mode;
}
int cp_tune_home(const struct cp_tune_way *w, uint32_t hz, int mode)
{
    CHECK_EQ(w->c.ch, from_ch);
    if (!w->c.ch)
        return 0;
    homes++;
    home_hz = hz;
    home_mode = mode;
    return 1;
}

void settings_get(struct settings *s)
{
    lib_memset(s, 0, sizeof *s);
    lib_memcpy(s->ft8_grid, my_grid, sizeof s->ft8_grid);
}

void hotspot_status(struct hs_status *s)
{
    lib_memset(s, 0, sizeof *s);
    s->started = hs_linked;
    s->link_on = hs_linked;
}

/* the FT8 receiver's list: the test puts decodes in */
static struct ft8_lines rx_lines;

int32_t ft8_rx_utc_ms(void) { return utc_now; }
uint32_t ft8_rx_seq(void) { return rx_lines.seq; }
int ft8_rx_line(uint32_t i, struct ft8_line *out) { return ft8_lines_get(&rx_lines, i, out); }
void ft8_rx_scout(int on) { scout_asked = on; }

/* ---- every transmit entry point (drivers/radio.h, tx_guard.h, ft8_tx.h):
 * counted; no Scout path may reach one. The FT8 TX lock stays as it is. */
static int tx_calls, ft8_locked = 1;
void radio_tx_ask(int seconds, int src) { tx_calls++; }
int tx_guard_may_key(void) { tx_calls++; return 0; }
int tx_guard_auto_reply(void) { tx_calls++; return 0; }
int ft8_tx_cq(void) { tx_calls++; return -1; }
int ft8_tx_answer(const struct ft8_line *l) { tx_calls++; return -1; }
void ft8_tx_poll(void) { tx_calls++; }
void ft8_tx_stop(void) { tx_calls++; }
void ft8_tx_heard(const char *t, int snr) { tx_calls++; }
int ft8_cmd(int argc, char **argv) { tx_calls++; ft8_locked = 0; return 0; }
int ft8_tx_locked(void) { return ft8_locked; }

#define T(h, m, s) ((int32_t)(((h) * 3600 + (m) * 60 + (s)) * 1000))

static void line(const char *text, uint32_t slot_s, int ft4)
{
    struct ft8_line l;
    int i;

    lib_memset(&l, 0, sizeof l);
    for (i = 0; text[i] && i < FT8_TEXT - 1; i++)
        l.text[i] = text[i];
    l.slot_s = slot_s;
    l.mode = (uint8_t)(ft4 ? FT8_M_FT4 : FT8_M_FT8);
    l.hz = 1000;
    ft8_lines_put(&rx_lines, &l);
}

/* run @s from UTC @from for @ms in steps of @step, the hops into @hz[],
 * their times into @at[]; how many */
static int run(struct scout *s, int32_t from, int32_t ms, int step, uint32_t *hz, int32_t *at, int max)
{
    int n = 0;

    for (int32_t t = from; t < from + ms; t += step) {
        uint32_t h;
        int32_t u = t % 86400000;

        if (scout_poll(s, u, (uint32_t)t, &h)) {
            if (n < max) {
                hz[n] = h;
                at[n] = u;
            }
            n++;
        }
    }
    return n;
}

static int band_of_hz(uint32_t hz)
{
    for (int i = 0; i < scout_n_bands(); i++)
        if (scout_band_hz(i) == hz)
            return i;
    return -1;
}

/* the bands are FT8's dials, every one in the receiver's range, named */
static void bands(void)
{
    int n;
    const uint32_t *t = ft8_dials(0, &n);

    CHECK_EQ(scout_n_bands(), n);
    CHECK(n >= 10 && n <= SCOUT_BANDS);
    for (int i = 0; i < n; i++) {
        CHECK_EQ(scout_band_hz(i), t[i]);
        CHECK(scout_band_hz(i) >= 30000 && scout_band_hz(i) < 200000000);   /* HF to 2 m */
        CHECK(scout_band_name(i)[0] != '?');
        if (i)
            CHECK(scout_band_hz(i) > scout_band_hz(i - 1));
    }
    CHECK_STR(scout_band_name(4), "20");
    CHECK_EQ(scout_band_hz(n), 0);
    CHECK_EQ(scout_band_hz(-1), 0);
}

/* all bands in order, SCOUT_SLOTS_DEF slots each, round again; a hop only
 * between slots */
static void order_and_timing(void)
{
    static struct scout s;
    uint32_t tune, hz[64];
    int32_t at[64];
    int n, nb = scout_n_bands();

    scout_init(&s);
    CHECK_EQ(s.slots, 2);
    CHECK_EQ(scout_start(&s, T(10, 0, 0), 7200000, RADIO_LSB, 0, 0, &tune), SCOUT_OK);
    CHECK_EQ(tune, scout_band_hz(0));
    CHECK_EQ(scout_band_at(&s, 10 * 3600), 0);     /* the slot just begun: the first band's */
    /* the first slots, each on its band */
    CHECK_EQ(run(&s, T(10, 0, 0) + 100, 45000, 100, hz, at, 64), 1);
    CHECK_EQ(scout_band_at(&s, 10 * 3600 + 15), 0);
    CHECK_EQ(scout_band_at(&s, 10 * 3600 + 30), 1);
    CHECK_EQ(scout_band_at(&s, 10 * 3600 + 45), 1);
    CHECK_EQ(scout_band_at(&s, 10 * 3600 + 7), -1);    /* not a slot's start */
    CHECK_EQ(scout_band_at(&s, 10 * 3600 + 60), -1);   /* not planned yet */
    /* 100 ms steps on: a whole round and one hop more, to the first band */
    n = 1 + run(&s, T(10, 0, 45) + 100, nb * 2 * FT8_SLOT_MS - 15000 + 500, 100, hz + 1, at + 1, 63);
    CHECK_EQ(n, nb + 1);
    for (int i = 0; i < n && i < 64; i++) {
        int into = (int)(at[i] % FT8_SLOT_MS);

        CHECK_EQ(band_of_hz(hz[i]), (i + 1) % nb);     /* the next band, then round to the first */
        CHECK(into >= SCOUT_HOP_MS);                    /* between slots, the signals over */
        CHECK_EQ(at[i], T(10, 0, 0) + (2 * i + 1) * FT8_SLOT_MS + SCOUT_HOP_MS);  /* two slots a band */
    }

    /* three slots a band */
    scout_init(&s);
    scout_set_slots(&s, 3);
    CHECK_EQ(scout_start(&s, T(10, 0, 0), 0, RADIO_USB, 0, 0, &tune), SCOUT_OK);
    n = run(&s, T(10, 0, 0) + 100, 4 * 3 * FT8_SLOT_MS, 100, hz, at, 64);
    CHECK_EQ(n, 4);
    CHECK_EQ(at[0], T(10, 0, 0) + 2 * FT8_SLOT_MS + SCOUT_HOP_MS);
    CHECK_EQ(at[1], T(10, 0, 0) + 5 * FT8_SLOT_MS + SCOUT_HOP_MS);
    scout_set_slots(&s, 0);
    CHECK_EQ(s.slots, 1);
    scout_set_slots(&s, 99);
    CHECK_EQ(s.slots, SCOUT_SLOTS_MAX);
}

/* unticked bands skipped, the last ticked one kept, one band only never hops */
static void unticked(void)
{
    static struct scout s;
    uint32_t tune, hz[64];
    int32_t at[64];
    int n, nb = scout_n_bands();

    scout_init(&s);
    CHECK_EQ(scout_tick_band(&s, 0, 0), 0);
    CHECK_EQ(scout_tick_band(&s, 2, 0), 0);
    CHECK_EQ(scout_tick_band(&s, nb - 1, 0), 0);
    CHECK_EQ(scout_tick_band(&s, nb, 0), -1);
    CHECK_EQ(scout_start(&s, T(12, 0, 0), 0, RADIO_USB, 0, 0, &tune), SCOUT_OK);
    CHECK_EQ(band_of_hz(tune), 1);
    n = run(&s, T(12, 0, 0) + 100, nb * 2 * FT8_SLOT_MS, 100, hz, at, 64);
    CHECK(n >= nb - 3);
    {
        int want = 1;

        for (int i = 0; i < n && i < 64; i++) {
            do
                want = (want + 1) % nb;
            while (want == 0 || want == 2 || want == nb - 1);
            CHECK_EQ(band_of_hz(hz[i]), want);
        }
    }
    /* unticked while on it: off at the next hop's chance, not before */
    scout_init(&s);
    CHECK_EQ(scout_start(&s, T(12, 0, 0), 0, RADIO_USB, 0, 0, &tune), SCOUT_OK);
    CHECK_EQ(scout_tick_band(&s, 0, 0), 0);
    n = run(&s, T(12, 0, 0) + 100, FT8_SLOT_MS, 100, hz, at, 64);
    CHECK_EQ(n, 1);
    CHECK_EQ(at[0], T(12, 0, 0) + SCOUT_HOP_MS);
    CHECK_EQ(band_of_hz(hz[0]), 1);

    /* all but one unticked: the last refused, and no hop ever */
    scout_init(&s);
    for (int i = 0; i < nb - 1; i++)
        CHECK_EQ(scout_tick_band(&s, i, 0), 0);
    CHECK_EQ(scout_tick_band(&s, nb - 1, 0), -1);
    CHECK_EQ(s.ticked, 1u << (nb - 1));
    CHECK_EQ(scout_start(&s, T(12, 0, 0), 0, RADIO_USB, 0, 0, &tune), SCOUT_OK);
    CHECK_EQ(band_of_hz(tune), nb - 1);
    CHECK_EQ(run(&s, T(12, 0, 0) + 100, 10 * FT8_SLOT_MS, 100, hz, at, 64), 0);
    CHECK_EQ(scout_band_at(&s, 12 * 3600 + 9 * 15), nb - 1);
    CHECK_EQ(scout_tick_band(&s, 3, 1), 0);
    CHECK_EQ(s.ticked, (1u << (nb - 1)) | 8u);
}

/* started mid-slot, late, at the window; the glue late; never mid-slot */
static void windows(void)
{
    static struct scout s;
    uint32_t tune, hz[64];
    int32_t at[64];

    /* mid-slot: that slot not used, two whole ones from the next */
    scout_init(&s);
    CHECK_EQ(scout_start(&s, T(8, 0, 5), 0, RADIO_USB, 0, 0, &tune), SCOUT_OK);
    CHECK_EQ(scout_band_at(&s, 8 * 3600), -1);
    CHECK_EQ(run(&s, T(8, 0, 5) + 100, 60000, 100, hz, at, 64), 1);
    CHECK_EQ(at[0], T(8, 0, 30) + SCOUT_HOP_MS);
    CHECK_EQ(scout_band_at(&s, 8 * 3600 + 15), 0);
    CHECK_EQ(scout_band_at(&s, 8 * 3600 + 30), 0);
    CHECK_EQ(scout_band_at(&s, 8 * 3600 + 45), 1);

    /* in the window before a slot: that slot is the first */
    scout_init(&s);
    CHECK_EQ(scout_start(&s, T(8, 0, 14) + 700, 0, RADIO_USB, 0, 0, &tune), SCOUT_OK);
    CHECK_EQ(scout_band_at(&s, 8 * 3600 + 15), 0);
    CHECK_EQ(run(&s, T(8, 0, 14) + 800, 31000, 100, hz, at, 64), 1);
    CHECK_EQ(at[0], T(8, 0, 30) + SCOUT_HOP_MS);

    /* the glue only now and then: a hop up to SCOUT_LATE_MS into the slot,
     * never later, never in the middle */
    scout_init(&s);
    CHECK_EQ(scout_start(&s, T(8, 0, 0), 0, RADIO_USB, 0, 0, &tune), SCOUT_OK);
    CHECK_EQ(scout_poll(&s, T(8, 0, 20), 1, &tune), 0);
    CHECK_EQ(scout_poll(&s, T(8, 0, 29), 2, &tune), 0);     /* 14.0 s: not yet */
    CHECK_EQ(scout_poll(&s, T(8, 0, 30) + 900, 3, &tune), 1);  /* missed the window: 0.9 s late */
    CHECK_EQ(band_of_hz(tune), 1);
    CHECK_EQ(scout_band_at(&s, 8 * 3600 + 30), 1);
    CHECK_EQ(scout_poll(&s, T(8, 0, 45) + 1500, 4, &tune), 0); /* 1.5 s late: the slot stays as it is */
    CHECK_EQ(scout_poll(&s, T(8, 0, 52), 5, &tune), 0);
    CHECK_EQ(scout_band_at(&s, 8 * 3600 + 45), -1);   /* not planned: its decodes not taken */
    /* the next chance: slot 8:01:00; the band had 8:00:30 and (unplanned) 8:00:45 */
    CHECK_EQ(scout_poll(&s, T(8, 0, 59) + 600, 6, &tune), 1);
    CHECK_EQ(band_of_hz(tune), 2);

    /* every 37 ms for ten minutes: each hop between slots */
    scout_init(&s);
    CHECK_EQ(scout_start(&s, T(8, 0, 0), 0, RADIO_USB, 0, 0, &tune), SCOUT_OK);
    {
        int n = run(&s, T(8, 0, 0) + 37, 600000, 37, hz, at, 64);

        CHECK_EQ(n, 20);
        for (int i = 0; i < n && i < 64; i++) {
            int into = (int)(at[i] % FT8_SLOT_MS);

            CHECK(into >= SCOUT_HOP_MS && into < SCOUT_HOP_MS + 37);
        }
    }
}

/* past midnight: the slots of the next day go on */
static void midnight(void)
{
    static struct scout s;
    uint32_t tune, hz[8];
    int32_t at[8];

    scout_init(&s);
    CHECK_EQ(scout_start(&s, T(23, 59, 30), 0, RADIO_USB, 0, 0, &tune), SCOUT_OK);
    CHECK_EQ(run(&s, T(23, 59, 30) + 100, 60000, 100, hz, at, 8), 2);
    CHECK_EQ(at[0], T(23, 59, 45) + SCOUT_HOP_MS);
    CHECK_EQ(at[1], T(0, 0, 15) + SCOUT_HOP_MS);
    CHECK_EQ(scout_band_at(&s, 86400 - 30), 0);
    CHECK_EQ(scout_band_at(&s, 86400 - 15), 0);
    CHECK_EQ(scout_band_at(&s, 0), 1);
    CHECK_EQ(scout_band_at(&s, 15), 1);
    CHECK_EQ(scout_band_at(&s, 30), 2);
    CHECK_EQ(scout_band_at(&s, 86400), -1);
}

/* no time: tuned to the first band, no hop until the GPS gives the time */
static void no_time(void)
{
    static struct scout s;
    uint32_t tune, hz[8];
    int32_t at[8];
    int secs;

    scout_init(&s);
    CHECK_EQ(scout_start(&s, -1, 0, RADIO_USB, 0, 0, &tune), SCOUT_OK);
    CHECK_EQ(tune, scout_band_hz(0));
    for (int i = 0; i < 100; i++)
        CHECK_EQ(scout_poll(&s, -1, (uint32_t)i * 100, &tune), 0);
    CHECK_EQ(scout_next(&s, -1, &secs), -1);
    CHECK_EQ(s.start_s, -1);
    /* the time comes mid-slot: from the next slot on, two slots there */
    CHECK_EQ(run(&s, T(9, 0, 7), 40000, 100, hz, at, 8), 1);
    CHECK_EQ(at[0], T(9, 0, 30) + SCOUT_HOP_MS);
    CHECK_EQ(s.start_s, 9 * 3600 + 7);
    CHECK_EQ(scout_next(&s, T(9, 0, 46), &secs), 2);
    CHECK_EQ(secs, 29);                 /* 80 m's second slot 9:01:00, the hop at 9:01:14.5 */
}

/* the stop: the frequency and mode given back; tuned away: left alone */
static void stop_and_restore(void)
{
    static struct scout s;
    uint32_t tune, hz = 0;
    int mode = -1;

    scout_init(&s);
    CHECK_EQ(scout_stop(&s, SCOUT_END_STOP, T(1, 0, 0), 0, &hz, &mode), 0);    /* not running */
    CHECK_EQ(scout_start(&s, T(1, 0, 0), 145500000, RADIO_FM, 0, 1000, &tune), SCOUT_OK);
    CHECK_EQ(scout_start(&s, T(1, 0, 0), 145500000, RADIO_FM, 0, 1000, &tune), SCOUT_E_RUNNING);
    CHECK_EQ(scout_stop(&s, SCOUT_END_STOP, T(1, 0, 20), 21000, &hz, &mode), 1);
    CHECK_EQ(hz, 145500000);
    CHECK_EQ(mode, RADIO_FM);
    CHECK_EQ(s.running, 0);
    CHECK_EQ(s.end, SCOUT_END_STOP);
    CHECK_EQ(s.have_scan, 1);           /* the scan kept */
    CHECK_EQ(scout_poll(&s, T(1, 0, 29) + 600, 30000, &tune), 0);   /* stopped: no more hops */
    /* the slot under way when it stopped is not the scan's */
    CHECK_EQ(scout_band_at(&s, 3600), 0);
    CHECK_EQ(scout_band_at(&s, 3600 + 15), -1);

    /* stopped in a slot planned at the window: the slot ended counted, the
     * one under way not (the band's count and LAST time once showed it) */
    scout_init(&s);
    CHECK_EQ(scout_start(&s, T(1, 0, 0), 7074000, RADIO_USB, 0, 0, &tune), SCOUT_OK);
    CHECK_EQ(scout_poll(&s, T(1, 0, 14) + 600, 1, &tune), 0);   /* 1:00:15 planned, still 160 m */
    CHECK_EQ(s.b[0].slots, 0);          /* none ended yet */
    CHECK_EQ(s.b[0].last_s, 0);
    CHECK_EQ(scout_stop(&s, SCOUT_END_STOP, T(1, 0, 20), 20000, &hz, &mode), 1);
    CHECK_EQ(s.b[0].slots, 1);
    CHECK_EQ(s.b[0].last_s, 3600);
    CHECK_EQ(scout_band_at(&s, 3600 + 15), -1);
    /* ... and when the only slot of a band goes, the band shows none */
    scout_init(&s);
    CHECK_EQ(scout_start(&s, T(1, 0, 0), 7074000, RADIO_USB, 0, 0, &tune), SCOUT_OK);
    CHECK_EQ(scout_poll(&s, T(1, 0, 29) + 600, 1, &tune), 1);   /* 80 m from 1:00:30 */
    CHECK_EQ(scout_stop(&s, SCOUT_END_STOP, T(1, 0, 30) + 200, 31000, &hz, &mode), 1);
    CHECK_EQ(s.b[1].slots, 0);
    CHECK_EQ(s.b[1].last_s, 0);
    CHECK_EQ(s.b[0].slots, 1);          /* 1:00:15 not planned (no poll then): not counted */
    CHECK_EQ(s.b[0].last_s, 3600);

    /* tuned away: noticed SCOUT_MOVED_MS after the hop, then not given back */
    scout_init(&s);
    CHECK_EQ(scout_start(&s, T(1, 0, 0), 7074000, RADIO_USB, 0, 1000, &tune), SCOUT_OK);
    CHECK_EQ(scout_moved(&s, tune, 1, 1000 + 10000), 0);
    CHECK_EQ(scout_moved(&s, 7000000, 1, 1000 + SCOUT_MOVED_MS - 1), 0);  /* a hop settling */
    CHECK_EQ(scout_moved(&s, 7000000, 1, 1000 + SCOUT_MOVED_MS), 1);
    CHECK_EQ(scout_moved(&s, tune, 0, 1000 + SCOUT_MOVED_MS), 1);         /* the mode changed */
    hz = 0;
    CHECK_EQ(scout_stop(&s, SCOUT_END_TUNED, T(1, 0, 5), 6000, &hz, &mode), 0);
    CHECK_EQ(hz, 0);
    CHECK_EQ(scout_moved(&s, 7000000, 1, 99999), 0);   /* stopped */
}

/* the hotspot linked: refused */
static void hotspot(void)
{
    static struct scout s;
    uint32_t tune = 0;

    scout_init(&s);
    CHECK_EQ(scout_start(&s, T(1, 0, 0), 7074000, RADIO_USB, 1, 0, &tune), SCOUT_E_HOTSPOT);
    CHECK_EQ(s.running, 0);
    CHECK_EQ(tune, 0);
}

/* the summary and the map's places, from decodes fed in */
static void summary_and_map(void)
{
    static struct scout s;
    uint32_t tune, hz[8];
    int32_t at[8], fn31_lat, fn31_lon;
    struct ft8_line l;
    int x, y, x2, y2;

    CHECK_EQ(maiden_pos("FN31", &fn31_lat, &fn31_lon), 0);
    scout_init(&s);
    CHECK_EQ(scout_start(&s, T(14, 0, 0), 0, RADIO_USB, 0, 0, &tune), SCOUT_OK);
    CHECK_EQ(run(&s, T(14, 0, 0) + 100, 45000, 100, hz, at, 8), 1);    /* 160 m 14:00:00, :15; 80 m :30 */
    lib_memset(&l, 0, sizeof l);
#define FEED(t, slot) do { \
        int i_; \
        lib_memset(&l, 0, sizeof l); \
        for (i_ = 0; (t)[i_]; i_++) \
            l.text[i_] = (t)[i_]; \
        l.slot_s = (slot); \
    } while (0)
    FEED("CQ DL1ABC JO62", 14 * 3600);
    CHECK_EQ(scout_heard(&s, &l, 1, fn31_lat, fn31_lon), 0);
    FEED("CQ JA1XYZ PM95", 14 * 3600 + 15);
    CHECK_EQ(scout_heard(&s, &l, 1, fn31_lat, fn31_lon), 0);
    FEED("K1ABC W9XYZ EN52", 14 * 3600 + 15);
    CHECK_EQ(scout_heard(&s, &l, 1, fn31_lat, fn31_lon), 0);
    FEED("G4ABC EA7XYZ R-11", 14 * 3600 + 15);         /* no locator: counted, not placed */
    CHECK_EQ(scout_heard(&s, &l, 1, fn31_lat, fn31_lon), 0);
    FEED("CQ DL2XX JO62", 14 * 3600 + 15);             /* the same square, the same band: one place */
    CHECK_EQ(scout_heard(&s, &l, 1, fn31_lat, fn31_lon), 0);
    FEED("CQ DL1ABC JO62", 14 * 3600 + 30);            /* ... on another band: its own */
    CHECK_EQ(scout_heard(&s, &l, 1, fn31_lat, fn31_lon), 1);
    FEED("CQ VK3XYZ QF22", 14 * 3600 + 60);            /* a slot not planned (yet): not taken */
    CHECK_EQ(scout_heard(&s, &l, 1, fn31_lat, fn31_lon), -1);
    FEED("CQ VK3XYZ QF22", 14 * 3600 + 30);
    l.mode = FT8_M_FT4;                                 /* FT4: not Scout's */
    CHECK_EQ(scout_heard(&s, &l, 1, fn31_lat, fn31_lon), -1);

    CHECK_EQ(s.b[0].decodes, 5);
    CHECK_EQ(s.b[1].decodes, 1);
    CHECK_EQ(s.b[2].decodes, 0);
    CHECK_STR(s.b[0].far_call, "JA1XYZ");
    CHECK_EQ(s.b[0].far_km, maiden_km("FN31", "PM95"));
    CHECK(s.b[0].far_km > 10000 && s.b[0].far_km < 12000);
    CHECK_STR(s.b[1].far_call, "DL1ABC");
    CHECK_EQ(s.b[0].slots, 2);
    CHECK_EQ(s.b[1].slots, 1);          /* 14:00:30 ended; :45 under way, not yet */
    CHECK_EQ(s.b[0].last_s, 14 * 3600 + 15);
    CHECK_EQ(s.n_spots, 4);             /* JO62 160, PM95 160, EN52 160, JO62 80 */
    CHECK_EQ(s.spot[0].grid, scout_grid_code("JO62"));
    CHECK_EQ(s.spot[0].band, 0);
    CHECK_EQ(s.spot[0].n, 2);
    CHECK_EQ(s.spot[3].band, 1);
    /* the places on the map: the locator's middle, as world_map's */
    CHECK_EQ(scout_spot_xy(&s.spot[1], WMAP_W, WMAP_H, &x, &y), 0);
    CHECK_EQ(wmap_grid_xy("PM95", WMAP_W, WMAP_H, &x2, &y2), 0);
    CHECK_EQ(x, x2);
    CHECK_EQ(y, y2);
    CHECK(x > 300 && y < 60);           /* Japan: far east, north */
    CHECK_EQ(scout_spot_xy(&s.spot[0], WMAP_W, WMAP_H, &x, &y), 0);
    CHECK_EQ(scout_spot_xy(&s.spot[3], WMAP_W, WMAP_H, &x2, &y2), 0);
    CHECK_EQ(x, x2);                    /* one square, two bands */

    /* no place of ours: counted and placed, no distance */
    FEED("CQ ZS6ABC KG33", 14 * 3600 + 30);
    CHECK_EQ(scout_heard(&s, &l, 0, 0, 0), 1);
    CHECK_STR(s.b[1].far_call, "DL1ABC");
    CHECK_EQ(s.n_spots, 5);

    /* grids: the 4 characters both ways; others refused */
    {
        char g[5];

        CHECK_EQ(scout_grid_code("AA00"), 0);
        CHECK_EQ(scout_grid_code("RR99"), 18 * 18 * 100 - 1);
        CHECK_EQ(scout_grid_code("SA00"), -1);
        CHECK_EQ(scout_grid_code("RR73"), scout_grid_code("RR73"));
        CHECK_EQ(scout_grid_code("FNx1"), -1);
        scout_grid_text(scout_grid_code("FN31"), g);
        CHECK_STR(g, "FN31");
        scout_grid_text(scout_grid_code("RR99"), g);
        CHECK_STR(g, "RR99");
    }

    /* full: the oldest place written over, never more than SCOUT_SPOTS */
    for (int i = 0; i < SCOUT_SPOTS + 10; i++) {
        char t[24] = "CQ K1ABC AA00";

        t[10] = (char)('A' + i / 100 % 18);
        t[11] = (char)('0' + i / 10 % 10);
        t[12] = (char)('0' + i % 10);
        FEED(t, 14 * 3600 + 30);
        (void)scout_heard(&s, &l, 1, fn31_lat, fn31_lon);
    }
    CHECK_EQ(s.n_spots, SCOUT_SPOTS);
    CHECK_EQ(s.spot_next, 15);
#undef FEED
}

/* scout_run.c on the radio's side: tuning only by radio_request, the FT8
 * receiver asked and let go, the hotspot, the decodes fed, the frequency
 * given back; and never a transmit call */
static void glue(void)
{
    int nb = scout_n_bands(), hops = 0;
    uint32_t restore_hz = 7200000;

    radio.hz = restore_hz;
    radio.mode = RADIO_LSB;
    gps.on = 0;

    /* the hotspot linked: refused, nothing tuned or asked */
    hs_linked = 1;
    utc_now = T(16, 0, 0);
    CHECK_EQ(scout_run_start(), SCOUT_E_HOTSPOT);
    CHECK_STR(scout_run_refusal(SCOUT_E_HOTSPOT), "HOTSPOT is linked:\nunlink it first (DV GW)");
    CHECK_EQ(requests, 0);
    CHECK_EQ(scout_asked, 0);
    CHECK_EQ(scout_run_running(), 0);
    hs_linked = 0;

    /* an old decode, before the start: not the scan's */
    line("CQ OLD1 FN20", 16 * 3600 - 15, 0);
    CHECK_EQ(scout_run_start(), SCOUT_OK);
    CHECK_EQ(scout_run_running(), 1);
    CHECK_EQ(scout_asked, 1);
    CHECK_EQ(requests, 1);
    CHECK_EQ(req_hz[0], scout_band_hz(0));
    CHECK_EQ(req_mode[0], RADIO_USB);
    CHECK_EQ(scout_run_start(), SCOUT_E_RUNNING);

    /* five minutes, the gui task's 100 ms */
    for (int i = 1; i <= 3000; i++) {
        utc_now = T(16, 0, 0) + i * 100;
        host_rtos_ticks += 100;
        if (i == 150)                   /* the first slot's decodes come out after it */
            line("CQ DL1ABC JO62", 16 * 3600, 0);
        scout_run_poll();
    }
    hops = requests - 1;
    CHECK_EQ(hops, 10);                 /* 5 min: 20 slots, 2 a band */
    for (int i = 1; i < requests && i < 64; i++) {
        CHECK_EQ(req_hz[i], scout_band_hz(i % nb));
        CHECK_EQ(req_mode[i], RADIO_USB);
        CHECK(req_utc[i] % FT8_SLOT_MS >= SCOUT_HOP_MS);
    }
    CHECK_EQ(scout_run_get()->b[0].decodes, 1);
    CHECK_STR(scout_run_get()->b[0].far_call, "DL1ABC");      /* from the grid set: no GPS fix */
    CHECK(scout_run_get()->b[0].far_km > 5000);

    /* STOP: the receiver let go, the frequency and mode before given back */
    scout_run_stop(SCOUT_END_STOP);
    CHECK_EQ(scout_run_running(), 0);
    CHECK_EQ(scout_asked, 0);
    CHECK_EQ(req_hz[requests - 1], restore_hz);
    CHECK_EQ(req_mode[requests - 1], RADIO_LSB);
    CHECK_EQ(radio.hz, restore_hz);
    {   /* a decode of the last finished slot, out after the stop: still taken */
        int before = scout_run_get()->b[9].decodes + scout_run_get()->b[10].decodes;
        int32_t last_slot = (utc_now / FT8_SLOT_MS - 1) * 15;

        line("CQ JA1XYZ PM95", (uint32_t)last_slot, 0);
        host_rtos_ticks += 100;
        scout_run_poll();
        CHECK_EQ(scout_run_get()->b[9].decodes + scout_run_get()->b[10].decodes, before + 1);
        /* ... but not after the grace, even on a slot of the scan's */
        host_rtos_ticks += SCOUT_GRACE_MS;
        line("CQ JA1XYZ PM95", (uint32_t)last_slot, 0);
        scout_run_poll();
        CHECK_EQ(scout_run_get()->b[9].decodes + scout_run_get()->b[10].decodes, before + 1);
    }
    scout_run_stop(SCOUT_END_STOP);     /* again: nothing */
    CHECK_EQ(req_hz[requests - 1], restore_hz);

    /* started again, then the operator turns the dial: stopped, not given back */
    {
        int r0;

        radio.mode = RADIO_USB;
        radio.hz = 14074000;
        CHECK_EQ(scout_run_start(), SCOUT_OK);
        CHECK_EQ(scout_run_get()->b[0].decodes, 0);    /* a new scan */
        r0 = requests;
        radio.hz = 1850000;             /* the dial */
        for (int i = 0; i < 40; i++) {
            utc_now += 100;
            host_rtos_ticks += 100;
            scout_run_poll();
        }
        CHECK_EQ(scout_run_running(), 0);
        CHECK_EQ(scout_run_get()->end, SCOUT_END_TUNED);
        CHECK_EQ(requests, r0);         /* nothing tuned: the new frequency stays */
        CHECK_EQ(radio.hz, 1850000);
        CHECK_EQ(scout_asked, 0);
    }

    /* started on a code plug channel: back on it, not on its frequency alone */
    {
        int r0;

        radio.mode = RADIO_FM;
        radio.hz = 146520000;
        from_ch = 7;
        CHECK_EQ(homes, 0);
        CHECK_EQ(scout_run_start(), SCOUT_OK);
        r0 = requests;
        scout_run_stop(SCOUT_END_STOP);
        CHECK_EQ(homes, 1);
        CHECK_EQ(home_hz, 146520000);
        CHECK_EQ(home_mode, RADIO_FM);
        CHECK_EQ(requests, r0);
        from_ch = 0;
    }

    /* the FT8 (or WSPR) page opened (menu_ui.c stop_scout): stopped, the
     * frequency and mode given back, FT8 in background free again */
    {
        radio.mode = RADIO_CW;
        radio.hz = 10110000;
        CHECK_EQ(scout_run_start(), SCOUT_OK);
        CHECK_EQ(scout_asked, 1);
        scout_run_stop(SCOUT_END_FT8);
        CHECK_EQ(scout_asked, 0);
        CHECK_EQ(radio.hz, 10110000);
        CHECK_EQ(radio.mode, RADIO_CW);
        CHECK_EQ(scout_run_get()->end, SCOUT_END_FT8);
        CHECK_STR(scout_run_end_text(SCOUT_END_FT8), "stopped: FT8/WSPR page");
    }

    /* never a transmit call, the FT8 lock as it was */
    CHECK_EQ(tx_calls, 0);
    CHECK_EQ(ft8_tx_locked(), 1);
}

int main(void)
{
    bands();
    order_and_timing();
    unticked();
    windows();
    midnight();
    no_time();
    stop_and_restore();
    hotspot();
    summary_and_map();
    glue();
    return check_done("test_scout");
}
