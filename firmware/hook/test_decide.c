/* Host test of decide.h: the hook's start decision and its way into deep
 * standby, run on a register file. hook/test.sh builds and runs it. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

/* the register file: what the steps read and write, in order */
#define NREG 16
static struct { uint32_t addr, v; } reg[NREG];
static int nreg;
static struct { uint32_t addr, v; int write; } log_[64];
static int nlog;

static uint32_t *cell(uint32_t addr)
{
    for (int i = 0; i < nreg; i++)
        if (reg[i].addr == addr)
            return &reg[i].v;
    if (nreg == NREG) {
        printf("too many registers\n");
        exit(1);
    }
    reg[nreg].addr = addr;
    reg[nreg].v = 0;
    return &reg[nreg++].v;
}

static void set(uint32_t addr, uint32_t v)
{
    *cell(addr) = v;
}

static uint32_t rd(uint32_t addr)
{
    uint32_t v = *cell(addr);

    log_[nlog].addr = addr, log_[nlog].v = v, log_[nlog++].write = 0;
    return v;
}

static void wr(uint32_t addr, uint32_t v)
{
    *cell(addr) = v;
    log_[nlog].addr = addr, log_[nlog].v = v, log_[nlog++].write = 1;
}

#define DS_RD8(a)      (uint8_t)rd(a)
#define DS_RD16(a)     (uint16_t)rd(a)
#define DS_RD32(a)     rd(a)
#define DS_WR8(a, v)   wr(a, (uint8_t)(v))
#define DS_WR16(a, v)  wr(a, (uint16_t)(v))
#define DS_WR32(a, v)  wr(a, v)
#include "decide.h"

static int failures, checks;

#define CHECK(c) do { checks++; if (!(c)) { failures++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

/* index of the last (or first) access to @addr, -1 if none */
static int last_write(uint32_t addr)
{
    int at = -1;

    for (int i = 0; i < nlog; i++)
        if (log_[i].addr == addr && log_[i].write)
            at = i;
    return at;
}

static int first(uint32_t addr, int write)
{
    for (int i = 0; i < nlog; i++)
        if (log_[i].addr == addr && log_[i].write == write)
            return i;
    return -1;
}

static void test_decide(void)
{
    /* every DSFR value, cable in and out */
    for (uint32_t d = 0; d <= 0xFFFF; d++) {
        if (d & HOOK_DSFR_PWRK) {
            CHECK(hook_decide((uint16_t)d, 0) == HOOK_CARD);
            CHECK(hook_decide((uint16_t)d, 1) == HOOK_CARD);
        } else {
            CHECK(hook_decide((uint16_t)d, 0) == HOOK_STOCK);
            CHECK(hook_decide((uint16_t)d, 1) == HOOK_SLEEP);
        }
    }
    /* the cases by name */
    CHECK(hook_decide(0x0400, 1) == HOOK_CARD);        /* POWER, cable in: the card */
    CHECK(hook_decide(0x0404, 0) == HOOK_CARD);        /* POWER with another bit */
    CHECK(hook_decide(0x0000, 1) == HOOK_SLEEP);       /* a cold start with the cable in */
    CHECK(hook_decide(0x0004, 1) == HOOK_SLEEP);       /* woken by another source, cable in */
    CHECK(hook_decide(0x0000, 0) == HOOK_STOCK);       /* a cold start, no cable: as before */
    CHECK(hook_decide(0x0004, 0) == HOOK_STOCK);
}

static void test_standby(void)
{
    nreg = nlog = 0;
    set(DS_PIBC8, 0x0101);              /* other input buffers on: kept */
    set(DS_DSSSR, 0x0404);              /* a source besides POWER armed: dropped */
    set(DS_DSESR, 0xFFFF);              /* all on the rising edge: POWER's back to falling, the rest kept */
    set(DS_DSFR, 0x8004);               /* IOKEEP and a factor: cleared */
    set(DS_DSCTR, 0xC0);
    set(DS_STBCR1, 0x00);
    set(DS_ICCICR, 1);
    hook_standby_run_steps(hook_standby_steps, HOOK_STANDBY_STEPS);

    CHECK(*cell(DS_PIBC8) == 0x0181);
    CHECK(*cell(DS_DSSSR) == HOOK_DSFR_PWRK);
    CHECK(*cell(DS_DSESR) == (0xFFFF & ~HOOK_DSFR_PWRK));
    CHECK(*cell(DS_DSFR) == 0);
    CHECK(*cell(DS_DSCTR) == 0);
    CHECK(*cell(DS_L2_PWR) == 1);
    CHECK(*cell(DS_ICCICR) == 0);
    CHECK(*cell(DS_STBCR1) == 0xC0);

    /* the watchdog: stopped, with the keys, and WOVF not cleared (0x5A key) */
    CHECK((*cell(DS_WTCSR) & 0xFF00) == 0xA500 && !(*cell(DS_WTCSR) & 0x20));
    CHECK(*cell(DS_WRCSR) == 0x5A00);

    /* the order: STBCR1 written last, then read back, nothing after */
    CHECK(last_write(DS_STBCR1) == nlog - 2);
    CHECK(log_[nlog - 1].addr == DS_STBCR1 && !log_[nlog - 1].write);
    /* DSFR read before it is cleared, after the sources are armed */
    CHECK(first(DS_DSFR, 0) >= 0 && first(DS_DSFR, 0) < first(DS_DSFR, 1));
    CHECK(last_write(DS_DSSSR) < first(DS_DSFR, 1));
    CHECK(last_write(DS_DSESR) < first(DS_DSFR, 1));
    /* POWER's input buffer, L2 standby, the watchdog and the GIC before STBCR1 */
    CHECK(last_write(DS_PIBC8) < last_write(DS_STBCR1));
    CHECK(last_write(DS_L2_PWR) < last_write(DS_STBCR1));
    CHECK(last_write(DS_WRCSR) < last_write(DS_STBCR1));
    CHECK(last_write(DS_ICCICR) < last_write(DS_STBCR1));
    /* only these registers are touched */
    CHECK(nreg == 10);
}

int main(void)
{
    test_decide();
    test_standby();
    printf("test_decide: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
