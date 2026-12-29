/* DMR through a repeater (modes/dmr_rpt.c): the wake-up burst, and a made-up
 * repeater whose signal starts, stops, is busy, or is another one. */
#include <stdio.h>
#include <string.h>
#include "../modes/dmr_rpt.h"
#include "../modes/dmr_l2.h"

static int checks, failed;
#define CHECK(c) do { checks++; if (!(c)) { failed++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
#define MS DMR_RPT_MS

static struct dmr_rpt r;

struct bs { int up; uint32_t t0; int cc, busy[2]; uint32_t next; int n; };

/* 1 ms steps from *now for @ms; bursts are told 30 ms after their start (the
 * receiver's delay); returns at a change of state */
static int run(struct bs *b, uint32_t *now, int ms, int carrier)
{
    int s0 = r.state;

    for (int i = 0; i < ms; i++) {
        *now += MS(1);
        while (b->up && (int32_t)(*now - (b->next + MS(30))) >= 0) {
            int tc = b->n & 1;

            dmr_rpt_burst(&r, b->next, 1, (uint8_t)b->busy[tc], (uint8_t)tc, b->cc);
            b->n++;
            b->next += MS(30);
        }
        if (dmr_rpt_step(&r, *now, carrier || b->up) != s0)
            return r.state;
    }
    return r.state;
}

static void bs_start(struct bs *b, uint32_t t, int cc)
{
    memset(b, 0, sizeof *b);
    b->up = 1, b->t0 = b->next = t, b->cc = cc;
}

static void wake_burst(void)
{
    uint8_t d[12], b[DMR_BURST_BYTES], got[12], cc, dt;

    dmr_rpt_wake_make(d, 0x123456, 0xABCDEF);
    static const uint8_t want[10] = { 0xB8, 0, 0, 0, 0x12, 0x34, 0x56, 0xAB, 0xCD, 0xEF };
    CHECK(!memcmp(d, want, 10) && dmr_crc_ccitt_check(d, DMR_MASK_CSBK));
    dmr_burst_data(b, d, 7, DMR_DT_CSBK, DMR_SYNC_MS_DATA);
    CHECK(dmr_slot_type(b, &cc, &dt) && cc == 7 && dt == DMR_DT_CSBK);
    CHECK(dmr_sync_kind(dmr_burst_middle(b), 0) == DMR_SYNC_MS_DATA);
    CHECK(dmr_bptc196(b, got) && !memcmp(got, d, 12));
}

/* asleep; answers the wake-up number @answer (0: never). From @now, slot @ts */
static void asleep(uint32_t now, int ts, int answer)
{
    struct bs b = { 0 };
    uint32_t t, t2;
    int wakes = 0;

    dmr_rpt_forget(&r);
    dmr_rpt_begin(&r, 1, (uint8_t)ts, now);
    CHECK(!dmr_rpt_slot(&r, now, &t));
    for (int i = 0; i < 8 && r.state < DMR_RPT_GO; i++) {
        run(&b, &now, 2000, 0);
        if (r.state == DMR_RPT_WAKE) {
            CHECK(!dmr_rpt_slot(&r, now, &t));
            now += MS(30);
            wakes++;
            dmr_rpt_wake_sent(&r, now);
            CHECK(r.state == DMR_RPT_WAIT);
            if (wakes == answer)
                bs_start(&b, now + MS(83) + 5, 1);
        }
    }
    CHECK(wakes == (answer ? answer : DMR_RPT_WAKES));
    if (!answer) {
        CHECK(r.state == DMR_RPT_NO_ANSWER && !dmr_rpt_slot(&r, now, &t));
        return;
    }
    CHECK(r.state == DMR_RPT_GO);
    CHECK(dmr_rpt_slot(&r, now, &t));
    CHECK((int32_t)(t - now) >= 0 && t - now < MS(60));
    /* inbound slot n lies one slot after outbound slot n */
    CHECK((t - b.t0) % MS(60) == (ts ? 0u : MS(30)));
    CHECK(dmr_rpt_slot(&r, t, &t2) && t2 == t);
    CHECK(dmr_rpt_slot(&r, t + 1, &t2) && t2 == t + MS(60));
}

int main(void)
{
    struct bs b;
    uint32_t now, t;

    wake_burst();
    for (int ts = 0; ts < 2; ts++)
        for (int a = 0; a <= DMR_RPT_WAKES; a++) {
            asleep(1000, ts, a);
            asleep(0u - MS(200), ts, a);        /* the time wraps on the way */
            asleep(0x7FFFFFFFu - MS(200), ts, a);
        }

    /* on the air already: no wake-up, granted, and the slot right */
    for (int ts = 0; ts < 2; ts++) {
        dmr_rpt_forget(&r);
        now = 5000;
        bs_start(&b, now, 3);
        run(&b, &now, 400, 0);
        dmr_rpt_begin(&r, 3, (uint8_t)ts, now);
        while (r.state < DMR_RPT_GO)
            run(&b, &now, 1000, 0);
        CHECK(r.state == DMR_RPT_GO && r.wakes == 0);
        CHECK(dmr_rpt_slot(&r, now, &t) && (t - b.t0) % MS(60) == (ts ? 0u : MS(30)));
        dmr_rpt_end(&r);
        CHECK(!dmr_rpt_slot(&r, now, &t));
    }
    /* our slot in use: refused; the other one in use: granted */
    for (int busy = 0; busy < 2; busy++) {
        dmr_rpt_forget(&r);
        now = 0;
        bs_start(&b, now, 3);
        b.busy[busy] = 1;
        dmr_rpt_begin(&r, 3, 1, now + MS(100));
        now += MS(100);
        while (r.state < DMR_RPT_GO)
            run(&b, &now, 3000, 1);
        CHECK(r.state == (busy ? DMR_RPT_BUSY : DMR_RPT_GO) && r.wakes == 0);
    }
    /* another colour code: refused, no wake-up over it */
    dmr_rpt_forget(&r);
    now = 0;
    bs_start(&b, now, 4);
    dmr_rpt_begin(&r, 3, 0, now);
    while (r.state < DMR_RPT_GO)
        run(&b, &now, 3000, 1);
    CHECK(r.state == DMR_RPT_OTHER_CC && r.wakes == 0);
    /* a signal that is no DMR: refused, no wake-up over it */
    memset(&b, 0, sizeof b);
    dmr_rpt_forget(&r);
    dmr_rpt_begin(&r, 3, 0, now);
    while (r.state < DMR_RPT_GO)
        run(&b, &now, 3000, 1);
    CHECK(r.state == DMR_RPT_NOT_DMR && r.wakes == 0);
    /* its CACHs never read, or never a colour code: not sent blind */
    for (int k = 0; k < 2; k++) {
        dmr_rpt_forget(&r);
        now = 0;
        dmr_rpt_begin(&r, 3, 0, now);
        for (int i = 0; i < 100 && r.state < DMR_RPT_GO; i++) {
            dmr_rpt_burst(&r, now, k, 0, (uint8_t)(i & 1), k ? -1 : 3);
            now += MS(30);
            dmr_rpt_step(&r, now, 1);
        }
        CHECK(r.state == DMR_RPT_UNCLEAR && !dmr_rpt_slot(&r, now, &t));
    }
    /* two time lines mixed (two repeaters heard): never granted */
    dmr_rpt_forget(&r);
    now = 0;
    dmr_rpt_begin(&r, 3, 0, now);
    for (int i = 0; i < 100 && r.state < DMR_RPT_GO; i++) {
        dmr_rpt_burst(&r, now + (i & 1 ? MS(11) : 0), 1, 0, (uint8_t)(i & 1), 3);
        now += MS(30);
        dmr_rpt_step(&r, now, 1);
    }
    CHECK(r.state == DMR_RPT_UNCLEAR);
    /* a wake_sent that was not asked for changes nothing */
    dmr_rpt_end(&r);
    dmr_rpt_wake_sent(&r, now);
    CHECK(r.state == DMR_RPT_OFF);
    printf("test_dmr_rpt: %d checks, %d failed\n", checks, failed);
    return failed != 0;
}
