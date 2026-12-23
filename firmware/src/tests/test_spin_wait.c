/* SPIN_UNTIL (drivers/spin_wait.h): a task switch inside a wait does not
 * make it time out after its condition came true. Fix 2026-12-23 (issue
 * #91): on the radio the FPGA's load from the image flash stopped with
 * "RSPI transfer timed out" on 2 of 7 starts, each time as the gui task's
 * lcd_on() (a 50 ms busy wait, the sub-CPU's reset) ran over the dsp
 * task's wait for a byte that had long arrived. And drivers/dsp.c keeps
 * none of the old waits (clock looked at last, then give up), nor do
 * the sub-CPU link, the scope and the BT and GPS UARTs. */
#include "host.h"
#include "../drivers/spin_wait.h"

#include <stdio.h>
#include <string.h>

/* a clock and a condition the test drives: at the @jump_at'th read the
 * clock jumps @jump ahead (another task ran) and the condition comes
 * true while it was away */
static struct {
    uint32_t now, reads, jump_at, jump, cond_at_jump;
    uint32_t cond_reads, true_from;     /* the condition: true from the clock's @true_from */
    int cond;
} c;

static uint32_t clk(void)
{
    c.reads++;
    if (c.jump_at && c.reads == c.jump_at) {
        c.now += c.jump;
        if (c.cond_at_jump)
            c.cond = 1;
    } else {
        c.now += 1;
    }
    return c.now;
}

static int cond(void)
{
    c.cond_reads++;
    return c.cond || (c.true_from && c.now >= c.true_from);
}

static void reset(uint32_t start)
{
    memset(&c, 0, sizeof c);
    c.now = start;
}

/* the old way, as drivers/dsp.c had it: here only to show the test bites */
static int old_wait(uint32_t limit)
{
    uint32_t t0 = clk();

    while (!cond())
        if (clk() - t0 > limit)
            return 0;
    return 1;
}

static void task_switch(void)
{
    /* the condition false at the first look; then, before the clock is
     * read, another task runs 50 000 ticks and the byte arrives */
    reset(1000);
    c.jump_at = 2, c.jump = 50000, c.cond_at_jump = 1;
    CHECK_EQ(old_wait(10), 0);                  /* the bug: a false timeout */
    reset(1000);
    c.jump_at = 2, c.jump = 50000, c.cond_at_jump = 1;
    CHECK_EQ(SPIN_UNTIL(cond(), 10u, clk()), 1);        /* fixed: it came true */
}

static void real_timeout(void)
{
    reset(1000);
    CHECK_EQ(SPIN_UNTIL(cond(), 100u, clk()), 0);       /* never true: a timeout */
    CHECK(c.now - 1000 > 100 && c.now - 1000 < 110);    /* after the limit, not long after */
    /* a task switch past the limit with the condition still false: still a timeout */
    reset(1000);
    c.jump_at = 3, c.jump = 50000;
    CHECK_EQ(SPIN_UNTIL(cond(), 100u, clk()), 0);
}

static void at_once_and_late(void)
{
    reset(1000);
    c.cond = 1;
    CHECK_EQ(SPIN_UNTIL(cond(), 100u, clk()), 1);
    CHECK_EQ(c.reads, 1);                       /* one clock read: no loop */
    reset(1000);
    c.true_from = 1050;
    CHECK_EQ(SPIN_UNTIL(cond(), 100u, clk()), 1);       /* true inside the limit */
    CHECK(c.now < 1060);
}

static void clock_wraps(void)
{
    reset(0xFFFFFFF0u);
    CHECK_EQ(SPIN_UNTIL(cond(), 100u, clk()), 0);       /* across 0: still the limit */
    CHECK(c.now > 0x50 && c.now < 0x60);
    reset(0xFFFFFFF0u);
    c.true_from = 0;
    c.jump_at = 5, c.jump = 0x30, c.cond_at_jump = 1;   /* lands at 0x24: inside */
    CHECK_EQ(SPIN_UNTIL(cond(), 100u, clk()), 1);
}

/* the drivers: no wait that reads the clock last and gives up on it
 * (dsp.c's FPGA and SHARC loads, the sub-CPU link, the scope's frame
 * clock, the BT and GPS UARTs); @min_spin waits use SPIN_UNTIL */
static void file_waits(const char *path, int min_spin)
{
    FILE *f = fopen(path, "rb");
    char line[512], prev[512] = "";
    int n = 0, old = 0, spin = 0;

    CHECK(f != 0);
    if (!f)
        return;
    while (fgets(line, sizeof line, f)) {
        n++;
        if (strstr(line, "SPIN_UNTIL("))
            spin++;
        if (strstr(prev, "if (ticks() - t0 >") && strstr(line, "return")) {
            old++;
            printf("%s:%d: the old wait (clock last, then give up)\n", path + 6, n - 1);
        }
        strcpy(prev, line);
    }
    fclose(f);
    CHECK(n > 50);
    CHECK_EQ(old, 0);
    CHECK(spin >= min_spin);
}

int main(void)
{
    task_switch();
    real_timeout();
    at_once_and_late();
    clock_wraps();
    file_waits("../../drivers/dsp.c", 7);
    file_waits("../../drivers/sublink.c", 1);
    file_waits("../../drivers/scope_rx.c", 1);
    file_waits("../../drivers/bt.c", 1);
    file_waits("../../drivers/gps.c", 1);
    return check_done("test_spin_wait");
}
