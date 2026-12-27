/* The ways out of the program with the transmitter (remote/restart.c
 * boot_again and drivers/tx_leave.c, the real ones, on the real tx_guard.c;
 * docs/TX_WATCHDOG.md "Leaving the program"): the radio task still runs
 * while BOOT.BIN is read and USB says its last words, played here by
 * radio_turn(), which keys as radio.c tx_poll and tx_on do. At the jump
 * nothing may be on, whatever was pressed and when; a BOOT.BIN that cannot
 * be read gives transmit back; a radio task that hangs does not hold the
 * restart up for more than TX_LEAVE_MS; with interrupts off (a crash)
 * nothing waits. */
#include <setjmp.h>
#include <stdio.h>
#include "host.h"
#include "board.h"
#include "radio.h"
#include "remote.h"
#include "dma_stop.h"
#include "tx_guard.h"
#include "usb.h"
#include "wdt.h"
#include "mmu.h"
#include "stage_mem.h"
#include "sd_paths.h"

/* the machine code of restart.c, noted; the jump, back to the test */
static void noted(const char *asm_text);
static void jump(const void *from, void *to, uint32_t words, uint32_t entry);
static char why_buf[REMOTE_WHY_SIZE];
#undef REMOTE_WHY
#define REMOTE_WHY why_buf
#undef REMOTE_STAY
#define REMOTE_STAY stay
static uint32_t stay;
#undef RAM_TRAMP
#define RAM_TRAMP ((uintptr_t)jump)
#define tramp_end tramp_start
#define __asm__
#define volatile(text) noted(text)
#include "../remote/restart.c"
#undef volatile
#undef __asm__
const uint32_t tramp_start[1];

#include "tx_leave.h"

#define HZ_2M 146520000u

/* ---- the radio task and the hardware */
static int ptt, step, lines, bias;      /* step: 0 not keying, 1.. in tx_on */
static int stuck, rogue;                /* the task hangs; something else keys the lines */
static int tasks_on, delays, offs, irqs_off, off_after;
static int keyups;

static void radio_turn(void)
{
    host_ticks += 10 * TICKS_PER_MS;
    if (stuck || !tasks_on || irqs_off)
        return;
    if (step) {                         /* tx_on, 39 ms and more */
        if (step == 1 && tx_guard_leaving()) {
            step = 0;                   /* nothing touched; tx_poll ends it */
            tx_guard_keyed(0);
            return;
        }
        if (++step == 4)
            lines = 1;
        if (step < 6)
            return;
        step = 0;
        if (!tx_guard_leaving())
            bias = 1;
        radio_tx.on = 1;
        keyups++;
    }
    if (radio_tx.on) {
        if (tx_guard_leaving() || !ptt) {
            lines = bias = radio_tx.on = 0;
            tx_guard_keyed(0);
        }
    } else if (ptt && tx_guard_may_key(TXG_SRC_MIC, HZ_2M, RADIO_FM, 0) == TXG_OK) {
        tx_guard_keyed(1);
        step = 1;
    }
}

struct radio_tx_state radio_tx;
void radio_tx_force_off(int irq)
{
    CHECK_EQ(irq, 0);
    lines = bias = 0;
    offs++;
    off_after = irqs_off;
}

int tx_leave_wait(void)                 /* rtos/locks.c's */
{
    if (!tasks_on)
        return 0;
    delays++;
    radio_turn();
    return 1;
}

static void noted(const char *text)
{
    if (host_same(text, "cpsid if"))
        irqs_off = 1;
}

/* ---- what boot_again calls */
static int press_in_load, card_ok, off_in_load;
static struct header boot_bin = { .size = 64, .load = 0x20700000, .entry = 0x20700000 };
const struct header *load_boot(uint8_t *at)
{
    (void)at;
    for (int i = 0; i < 30; i++) {      /* 0.3 s of the card */
        if (i == press_in_load)
            ptt = 1;
        if (i == off_in_load)           /* POWER held: the power task, app_switch_off */
            tx_leave_for_good();
        radio_turn();
    }
    return card_ok ? &boot_bin : 0;
}
void usb_flush(uint32_t ms) { (void)ms; radio_turn(); }
void usb_poll(void) { radio_turn(); }
static int usb_stopped, usb_passed;
void usb_stop(void) { usb_stopped++; if (rogue) lines = bias = 1; }
int usb_pass_on(void) { usb_passed++; if (rogue) lines = bias = 1; return 1; }
void wdt_stop(void) {}
static int on_at_jump;
void mmu_off(void) { on_at_jump = lines || bias; }

static jmp_buf back;
static int jumps;
static void jump(const void *from, void *to, uint32_t words, uint32_t entry)
{
    (void)from, (void)to, (void)words, (void)entry;
    jumps++;
    on_at_jump |= lines || bias;
    longjmp(back, 1);
}

static void fresh(void)
{
    tx_guard_init();
    tx_guard_set_enabled(1);
    tx_guard_set_ptt_lock(0);
    tx_guard_ptt(0);
    ptt = step = lines = bias = stuck = rogue = 0;
    delays = offs = irqs_off = off_after = keyups = jumps = 0;
    on_at_jump = -1;
    press_in_load = off_in_load = -1;
    tasks_on = card_ok = 1;
    radio_tx.on = 0;
    stay = 0;
}

static void leave(void)
{
    if (!setjmp(back))
        start_boot_app("X.BIN");
}

static void quiet_at_jump(int line)
{
    if (jumps != 1 || on_at_jump || lines || bias || !off_after)
        printf("line %d: jumps %d, on at the jump %d\n", line, jumps, on_at_jump);
    CHECK_EQ(jumps, 1);
    CHECK_EQ(on_at_jump, 0);
    CHECK_EQ(lines + bias, 0);
    CHECK_EQ(off_after, 1);             /* the last word on it after interrupts went off */
}

static void gone_quiet(int line)
{
    quiet_at_jump(line);
    CHECK_EQ(stay, REMOTE_APP_MAGIC);
}

int main(void)
{
    /* the model keys at all */
    fresh();
    ptt = 1;
    for (int i = 0; i < 10; i++)
        radio_turn();
    CHECK_EQ(lines + bias, 2);

    /* receiving, nobody presses */
    fresh();
    leave();
    gone_quiet(__LINE__);
    CHECK_EQ(delays, 0);

    /* the PTT pressed while BOOT.BIN is read, at every moment of it */
    for (int at = 0; at < 30; at++) {
        fresh();
        press_in_load = at;
        leave();
        gone_quiet(__LINE__);
        CHECK_EQ(keyups, 0);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, HZ_2M, RADIO_FM, 0), TXG_CARD_WORK);
    }
    /* a key-up on its way or on: at every step of it */
    for (int n = 1; n < 12; n++) {
        fresh();
        ptt = 1;
        for (int i = 0; i < n; i++)
            radio_turn();
        CHECK_EQ(tx_guard_keyed_now(), 1);
        leave();
        gone_quiet(__LINE__);
        CHECK_EQ(tx_guard_keyed_now(), 0);      /* ended by the radio task as always */
        CHECK(delays > 0 && delays < 20);
    }
    /* the radio task hangs, keyed: not waited for longer than that */
    fresh();
    ptt = 1;
    for (int i = 0; i < 8; i++)
        radio_turn();
    CHECK_EQ(lines + bias, 2);
    stuck = 1;
    leave();
    gone_quiet(__LINE__);
    CHECK(delays * 10 >= TX_LEAVE_MS - 10 && delays * 10 <= TX_LEAVE_MS + 10);
    /* something keys the lines behind the guard's back while USB ends */
    fresh();
    rogue = 1;
    leave();
    gone_quiet(__LINE__);
    /* interrupts off (rtos_recover), keyed: no wait, off at once */
    fresh();
    ptt = 1;
    for (int i = 0; i < 8; i++)
        radio_turn();
    tasks_on = 0;
    leave();
    gone_quiet(__LINE__);
    CHECK_EQ(delays, 0);

    /* no BOOT.BIN: transmit comes back, an update's own hold stays */
    fresh();
    card_ok = 0;
    press_in_load = 5;
    leave();
    CHECK_EQ(jumps, 0);
    CHECK_EQ(lines + bias + keyups, 0);
    CHECK_EQ(irqs_off, 0);
    CHECK_EQ(tx_guard_leaving(), 0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, HZ_2M, RADIO_FM, 0), TXG_OK);
    for (int i = 0; i < 10; i++)
        radio_turn();
    CHECK_EQ(lines + bias, 2);          /* and it does transmit */
    /* the hold already there from before the seconds of leaving(): given
       back all the same */
    fresh();
    card_ok = 0;
    tx_leave();
    leave();
    CHECK_EQ(tx_guard_leaving(), 0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, HZ_2M, RADIO_FM, 0), TXG_OK);
    /* ... but not while the radio switches off, whenever that began: the
       failed restart takes back its own hold only */
    for (int at = 0; at < 30; at++)
        for (int press = 0; press < 30; press += 7) {
            fresh();
            card_ok = 0;
            off_in_load = at;
            press_in_load = press;
            leave();
            CHECK_EQ(jumps, 0);
            CHECK_EQ(tx_guard_leaving(), 1);
            CHECK_EQ(tx_guard_card_working(), 1);
            for (int i = 0; i < 20; i++)
                radio_turn();
            CHECK_EQ(lines + bias + keyups, 0);
            CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, HZ_2M, RADIO_FM, 0), TXG_CARD_WORK);
        }
    fresh();
    CHECK_EQ(tx_guard_leaving(), 0);    /* a new start */
    fresh();
    card_ok = 0;
    tx_guard_card_work(1);
    leave();
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, HZ_2M, RADIO_FM, 0), TXG_CARD_WORK);
    tx_guard_card_work(0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, HZ_2M, RADIO_FM, 0), TXG_OK);
    /* to an app and back the PC keeps its port; "restart", "boot" and a
     * program that stopped let it go */
    for (int way = 0; way < 4; way++) {
        fresh();
        usb_stopped = usb_passed = 0;
        if (!setjmp(back)) {
            if (way == 0)
                start_boot_app("X.BIN");
            else if (way == 1)
                start_boot_home();
            else if (way == 2)
                start_boot_run();
            else
                start_boot("stopped");
        }
        quiet_at_jump(__LINE__);
        CHECK_EQ(usb_passed, way < 2);
        CHECK_EQ(usb_stopped, way >= 2);
    }
    return check_done("test_leave");
}
