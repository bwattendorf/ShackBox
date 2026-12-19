/* The image flash's ID at the DSP's start (drivers/flash_wait.c), against
 * a flash that is not up yet: it answers 00 00 00 (its supply still off,
 * the line low) for the first N ms, then 9d 60 15 (IS25LP016D). Fix
 * 2026-12-19: after a COLD start int16.2 read the ID once, got 00 00 00
 * and the DSP never started. */
#include "host.h"
#include "../drivers/flash_wait.c"

struct sim {
    uint32_t now;               /* ms */
    uint32_t up_at;             /* the flash answers from then on */
    uint32_t pauses;            /* ms paused in all */
    int error_until;            /* an SPI error on reads before this ms */
    uint8_t dead[3];            /* what it reads before @up_at */
    uint32_t reads;
};

static int sim_read(void *ctx, uint8_t id[3])
{
    struct sim *s = ctx;

    s->reads++;
    s->now += 1;                /* a read takes a little time */
    if (s->now < s->up_at) {
        id[0] = s->dead[0];
        id[1] = s->dead[1];
        id[2] = s->dead[2];
    } else {
        id[0] = 0x9D;
        id[1] = 0x60;
        id[2] = 0x15;
    }
    return (int)s->now < s->error_until ? 4 : 0;
}

static uint32_t sim_now(void *ctx)
{
    return ((struct sim *)ctx)->now;
}

static void sim_pause(void *ctx, uint32_t ms)
{
    struct sim *s = ctx;

    s->now += ms;
    s->pauses += ms;
}

static int run(struct sim *s, uint32_t max_ms, struct flash_wait_result *r)
{
    struct flash_wait_ops ops = { s, sim_read, sim_now, sim_pause };

    return flash_wait_id(&ops, max_ms, r);
}

static int is_is25(const struct flash_wait_result *r)
{
    return r->id[0] == 0x9D && r->id[1] == 0x60 && r->id[2] == 0x15;
}

static void answers(void)
{
    static const uint8_t zero[3] = { 0, 0, 0 }, ones[3] = { 0xFF, 0xFF, 0xFF };
    static const uint8_t is25[3] = { 0x9D, 0x60, 0x15 }, low[3] = { 0, 0x60, 0 };

    CHECK(!flash_id_answers(zero));
    CHECK(!flash_id_answers(ones));
    CHECK(flash_id_answers(is25));
    CHECK(flash_id_answers(low));
}

static void settle(void)
{
    CHECK_EQ(flash_settle_left(0), FLASH_RAILS_SETTLE_MS);
    CHECK_EQ(flash_settle_left(20), FLASH_RAILS_SETTLE_MS - 20);
    CHECK_EQ(flash_settle_left(FLASH_RAILS_SETTLE_MS), 0);
    CHECK_EQ(flash_settle_left(0xFFFFFFFFu), 0);
}

/* up at once (every warm start): one read, no wait */
static void at_once(void)
{
    struct sim s = { .now = 1000, .up_at = 0 };
    struct flash_wait_result r;

    CHECK(run(&s, FLASH_WAIT_MAX_MS, &r));
    CHECK(is_is25(&r));
    CHECK_EQ(r.reads, 1);
    CHECK_EQ(r.error, 0);
    CHECK(r.waited_ms <= 1);
    CHECK_EQ(s.pauses, 0);
}

/* 00 00 00 for the first N ms: read again until it answers */
static void late(uint32_t n)
{
    struct sim s = { .now = 1000, .up_at = 1000 + n };
    struct flash_wait_result r;

    CHECK(run(&s, FLASH_WAIT_MAX_MS, &r));
    CHECK(is_is25(&r));
    CHECK_EQ(r.error, 0);
    CHECK(r.reads >= 2);
    CHECK(r.waited_ms >= n - 1);
    CHECK(r.waited_ms <= n + FLASH_WAIT_STEP_MS + 2);       /* found soon after */
    CHECK_EQ(r.reads, s.reads);
}

/* FF FF FF (nothing driving the line) is not an answer either */
static void floating(void)
{
    struct sim s = { .now = 0, .up_at = 300, .dead = { 0xFF, 0xFF, 0xFF } };
    struct flash_wait_result r;

    CHECK(run(&s, FLASH_WAIT_MAX_MS, &r));
    CHECK(is_is25(&r));
    CHECK(r.waited_ms >= 299);
}

/* an SPI error is not an answer: read again; the error kept if it lasts */
static void spi_error(void)
{
    struct sim s = { .now = 0, .up_at = 0, .error_until = 50 };
    struct flash_wait_result r;

    CHECK(run(&s, FLASH_WAIT_MAX_MS, &r));
    CHECK_EQ(r.error, 0);
    CHECK(r.waited_ms >= 49);

    struct sim t = { .now = 0, .up_at = 0, .error_until = 1 << 30 };

    CHECK(!run(&t, 200, &r));
    CHECK_EQ(r.error, 4);
}

/* never up: bounded, the last 00 00 00 kept for the screen */
static void never(void)
{
    struct sim s = { .now = 5, .up_at = 0xFFFFFFFFu };
    struct flash_wait_result r;

    CHECK(!run(&s, FLASH_WAIT_MAX_MS, &r));
    CHECK(!flash_id_answers(r.id));
    CHECK(r.id[0] == 0 && r.id[1] == 0 && r.id[2] == 0);
    CHECK(r.waited_ms >= FLASH_WAIT_MAX_MS);
    CHECK(r.waited_ms <= FLASH_WAIT_MAX_MS + FLASH_WAIT_STEP_MS + 2);
    CHECK(r.reads <= FLASH_WAIT_MAX_MS / FLASH_WAIT_STEP_MS + 2);

    struct sim z = { .now = 5, .up_at = 0xFFFFFFFFu };

    CHECK(!run(&z, 0, &r));     /* no wait asked: one read */
    CHECK_EQ(r.reads, 1);

    /* the clock wrapping during the wait: still bounded */
    struct sim w = { .now = 0xFFFFFF00u, .up_at = 0xFFFFFFFFu };

    CHECK(!run(&w, FLASH_WAIT_MAX_MS, &r));
    CHECK(r.reads <= FLASH_WAIT_MAX_MS / FLASH_WAIT_STEP_MS + 2);
}

/* the limit: long enough for a slow rail, short enough not to hang */
static void limits(void)
{
    CHECK(FLASH_WAIT_MAX_MS >= 500 && FLASH_WAIT_MAX_MS <= 2000);
    CHECK(FLASH_WAIT_STEP_MS > 0 && FLASH_WAIT_STEP_MS <= 20);
}

int main(void)
{
    answers();
    settle();
    at_once();
    late(5);
    late(120);
    late(400);
    late(FLASH_WAIT_MAX_MS - 20);
    floating();
    spi_error();
    never();
    limits();
    return check_done("test_flash_wait");
}
