/* The pages that take the radio off a code plug channel by themselves,
 * their own code (tests/pages: DR, DV MEMORY, the DV repeater monitor) on
 * test_cp_tune.c's radio, with the real cp_tune.c and tx_guard.c:
 *   - DR and DV MEMORY: their route and their frequency, both or neither;
 *     while the radio transmits neither, and the page says so;
 *   - the DV repeater monitor: the input in the channel's mode, and back on
 *     the channel, a receive-only one still receive only. */
#define main cp_tune_main
#include "test_cp_tune.c"
#undef main
#include "rpt.h"
#include "rpt_file.h"
#include "dv_set.h"
#include "lang.h"

void dr_page_use(int sel);
void dvmem_page_use(int row);
void dvmode_page_filter(int how);
extern int dvmem_page_done;
void dvrpt_page_listen(void);
void dvrpt_page_shift(int k);
void dvrpt_page_close(void);
int dvrpt_page_listening(void);

static const struct rpt rpts[2] = {
    { .name = "ONE", .call = "Q1RPT  B", .gw = "Q1RPT  G", .hz = MHZ(145.61), .mode = RADIO_DV },
    { .name = "TWO", .hz = MHZ(147.06), .mode = RADIO_FM },
};
const struct rpt *rpt_file_list(int *n) { *n = 2; return rpts; }
int rpt_file_state(void) { return RPT_F_OK; }
const char *lang_str(unsigned id) { return &lang_en_pool[lang_en_off(id < STR_N ? id : 0)]; }
const char *memory_mode_name(int mode) { (void)mode; return "DV"; }
int lv_snprintf(char *b, size_t n, const char *f, ...)
{
    va_list ap;
    int k;

    va_start(ap, f);
    k = vformat(b, (int)n, f, ap);
    va_end(ap);
    return k;
}
static char note[160];
void menu_ui_note(const char *text) { format(note, sizeof note, "%s", text); }

/* cs_ui.c's */
void cs_save(int f, const char *v)
{
    char *to = f == DV_CS_UR ? saved.dv_ur : f == DV_CS_R1 ? saved.dv_r1 : saved.dv_r2;

    put_cs(to, v);
    radio_cp_hand = 1;
}

char *strstr(const char *s, const char *part);
static int says(const char *part)
{
    return strstr(note, part) != 0;
}

/* @page's repeater taken while the radio transmits on the channel; the PTT
 * let go, pressed again */
static void route_pages(void)
{
    struct sbx_cp_channel c = fm_tone(MHZ(146.94), MHZ(146.34), 1000);

    for (int page = 0; page < 3; page++) {      /* DR, DV MEMORY's DV row and its FM one */
        uint32_t hz = page == 2 ? MHZ(147.06) : MHZ(145.61);

        for (int how = 0; how < 4; how++) {     /* keyed; a pick under way; free; the VFO */
            struct settings me = mine(), was_on;
            struct sbx_cp_channel b = made(MHZ(146.55), MHZ(146.55), RADIO_FM);
            int off = how < 2;

            if (how != 3)
                pick_c(&c);
            if (how == 1)
                CHECK_EQ(cp_tune(&b, 0), 0);
            radio_tx.on = how == 0;
            was_on = saved;
            requests = 0;
            note[0] = 0;
            dvmem_page_done = 0;
            if (page)
                dvmem_page_use(page - 1);
            else
                dr_page_use(1);
            CHECK_EQ(requests, !off);
            CHECK_EQ(dvmem_page_done, page && !off);
            if (off) {                          /* nothing saved, nothing asked, and said */
                CHECK(!memcmp(&was_on, &saved, sizeof saved));
                CHECK(says(how ? "still tuning" : "while transmitting"));
                CHECK(how || cp_tune_channel() != 0);
            }
            radio_tx.on = 0;
            radio_turn();
            if (off) {
                CHECK(cp_tune_channel() != 0);
                CHECK_EQ(key_up(), TXG_OK);     /* still the channel's */
                tune(MHZ(146.52), -1);
                CHECK(all_is(&me));
                continue;
            }
            CHECK_EQ(radio.hz, hz);
            CHECK(tx_guard_cp_vfo());
            if (page < 2) {                     /* the page's route, where it tuned to */
                CHECK_STR(cs8(saved.dv_r1), "Q1RPT  B");
                CHECK_STR(cs8(saved.dv_r2), "Q1RPT  G");
                CHECK(says("Q1RPT"));
            }
        }
    }
}

/* DR and DV MEMORY after a settings copy was loaded on a channel (the
 * settings held until the restart) and the channel left: they tune */
static void route_held(void)
{
    struct sbx_cp_channel c = fm_tone(MHZ(146.94), MHZ(146.34), 1000);

    for (int page = 0; page < 3; page++) {
        struct settings me = mine();

        pick_c(&c);
        held = 1;
        saved = me;
        tune(MHZ(146.52), -1);
        note[0] = 0;
        if (page)
            dvmem_page_use(page - 1);
        else
            dr_page_use(1);
        CHECK(!says("still tuning"));
        radio_turn();
        CHECK_EQ(radio.hz, page == 2 ? MHZ(147.06) : MHZ(145.61));
        CHECK(tx_guard_cp_vfo());
        held = 0;
    }
}

/* DR's DIRECT row: it tunes nowhere, so it is the VFO's, or by hand the
 * channel's. With the channel being left (the retune behind a transmission
 * or not) neither: said, nothing kept, or the VFO's old route would come
 * back over it */
static void route_direct(void)
{
    struct sbx_cp_channel c = fm_tone(MHZ(146.94), MHZ(146.34), 1000), b = made(MHZ(146.55), MHZ(146.55), RADIO_FM);

    for (int how = 0; how < 7; how++) {
        struct settings me = mine(), was_on;
        int off = how >= 3;

        if (how)
            pick_c(&c);                 /* 0: on the VFO */
        radio_tx.on = how == 2 || how == 3; /* 1, 2: on the channel, 2 keyed there */
        if (how == 3 || how == 4)
            radio_request(MHZ(146.52), -1);     /* tuned away, not carried out */
        if (how == 5)
            CHECK_EQ(cp_tune(&b, 0), 0);        /* a pick under way */
        if (how == 6)
            tx_guard_set_dial(MHZ(146.52));     /* half way off it */
        was_on = saved;
        note[0] = 0;
        dr_page_use(0);
        if (off) {
            CHECK(!memcmp(&was_on, &saved, sizeof saved));
            CHECK(says(how == 3 ? "while transmitting" : "still tuning"));
        } else {
            CHECK_STR(cs8(saved.dv_ur), "CQCQCQ  ");
            CHECK(!saved.dv_r1[0] || saved.dv_r1[0] == ' ');
            CHECK(!says("while transmitting") && !says("still tuning"));
        }
        radio_tx.on = 0;
        radio_turn();
        radio_turn();
        if (how == 3 || how == 4) {     /* off it: again, and kept */
            CHECK(tx_guard_cp_vfo());
            CHECK(all_is(&me));
            dr_page_use(0);
            radio_turn();
            CHECK(!saved.dv_r1[0] || saved.dv_r1[0] == ' ');
        }
    }
}

/* the DV Modes page's receive filters, a channel's own while it is on one:
 * with the retune waiting behind a transmission, or a pick under way, not
 * changed, and said; else changed in force and saved */
static void filters(void)
{
    struct sbx_cp_channel c = fm_tone(MHZ(146.94), MHZ(146.34), 1000), b = made(MHZ(146.55), MHZ(146.55), RADIO_FM);

    for (int how = 0; how < 3; how++)           /* the dial, a key, the RX group list's entry */
        for (int at = 0; at < 5; at++) {        /* the VFO; on it; a retune behind a transmission, before it; a pick */
            struct settings me = mine(), was_on;
            struct dv_filter was_f;

            dv_filter.dmr_tg = 91;
            dvf_store(&dv_filter, &saved);
            me = saved;
            if (at)
                pick_c(&c);
            radio_tx.on = at == 2;
            if (at == 2 || at == 3)
                radio_request(MHZ(146.52), -1);
            if (at == 4)
                CHECK_EQ(cp_tune(&b, 0), 0);
            was_on = saved;
            was_f = dv_filter;
            note[0] = 0;
            dvmode_page_filter(how);
            if (at < 2) {
                CHECK(memcmp(&was_f, &dv_filter, sizeof was_f));
                CHECK(memcmp(&was_on, &saved, sizeof saved));
            } else {
                CHECK(!memcmp(&was_f, &dv_filter, sizeof was_f));
                CHECK(!memcmp(&was_on, &saved, sizeof saved));
                CHECK(says(at == 2 ? "while transmitting" : "still tuning"));
            }
            radio_tx.on = 0;
            radio_turn();
            radio_turn();
            if (at == 2 || at == 3) {
                CHECK(tx_guard_cp_vfo());
                CHECK(all_is(&me));
            }
        }
}

/* the DV repeater monitor from a channel: @leave how it ends */
static void monitor(void)
{
    struct sbx_cp_channel ro = made(MHZ(145.25), 0, RADIO_DV), tx = dstar(MHZ(145.25), MHZ(145.25), "Q1BBB", "", "");
    int first = 0;

    ro.ch = 6;
    tx.ch = 7;
    while (first < DV_RPT_SHIFTS && dv_rpt_input(MHZ(145.25), first) != MHZ(144.65))
        first++;
    CHECK(first < DV_RPT_SHIFTS);
    for (int n = 0; n < 2; n++)
        for (int leave = 0; leave < 4; leave++) {
            const struct sbx_cp_channel *c = n ? &tx : &ro;
            struct settings me = mine();

            saved.dv_rpt_shift = me.dv_rpt_shift = (uint8_t)first;
            pick_c(c);
            CHECK_EQ(key_up(), n ? TXG_OK : TXG_CP_RX_ONLY);
            dvrpt_page_listen();
            CHECK_EQ(dvrpt_page_listening(), 1);
            if (leave != 2) {                   /* 2: closed before the radio's turn */
                radio_turn();
                CHECK_EQ(radio.hz, MHZ(144.65));
                CHECK_EQ(radio.mode, RADIO_DV); /* the channel's: his VFO is on FM */
            }
            if (leave == 3) {                   /* another shift, and one that cannot be: back */
                dvrpt_page_shift(first ^ 1);
                radio_turn();
                CHECK_EQ(radio.mode, RADIO_DV);
                CHECK_EQ(radio.hz, dv_rpt_input(MHZ(145.25), first ^ 1));
                can_tune = 0;
                dvrpt_page_shift(first);
                can_tune = 1;
                CHECK_EQ(dvrpt_page_listening(), 0);
            }
            if (leave == 0)
                dvrpt_page_listen();
            else if (leave < 3)
                dvrpt_page_close();
            for (int i = 0; i < 3; i++) {
                CHECK(key_up() != TXG_OK);      /* on its way back */
                home_turn();
                if (cp_tune_channel())
                    break;
            }
            CHECK_EQ(radio.hz, MHZ(145.25));
            CHECK_EQ(radio.mode, RADIO_DV);
            CHECK_EQ(cp_tune_channel() ? cp_tune_channel()->ch : 0, c->ch);
            CHECK_EQ(key_up(), n ? TXG_OK : TXG_CP_RX_ONLY);
            CHECK_EQ(on_card().hz, MHZ(146.52));
            dvrpt_page_close();                 /* nothing more to give back */
            CHECK_EQ(cp_tune_channel() ? cp_tune_channel()->ch : 0, c->ch);
            tune(MHZ(146.52), -1);
            me.dv_rpt_shift = saved.dv_rpt_shift;
            CHECK(all_is(&me));
        }
    /* on the VFO: as ever, the mode he changed at the input kept */
    mine();
    tune(MHZ(145.25), RADIO_DV);
    dvrpt_page_listen();
    radio_turn();
    CHECK_EQ(radio.hz, MHZ(144.65));
    CHECK_EQ(radio.mode, RADIO_DV);
    tune(MHZ(144.65), RADIO_FM);
    dvrpt_page_listen();
    radio_turn();
    CHECK_EQ(radio.hz, MHZ(145.25));
    CHECK_EQ(radio.mode, RADIO_FM);
    CHECK(tx_guard_cp_vfo());
}

int main(void)
{
    power_on();
    route_pages();
    route_held();
    route_direct();
    filters();
    monitor();
    return check_done("cp_pages");
}
