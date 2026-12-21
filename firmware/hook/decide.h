/*
 * The hook's start decision and its way back into deep standby, as plain
 * data and functions with no register access, so that the host test
 * (test_decide.c) runs them as they are.
 *
 * Why (docs/BOOT_USB.md): with the USB cable in, a radio ShackBox switched
 * off restarted without a POWER wake; the hook handed that start to the
 * stock firmware, which with USB power never fully switches off
 * (docs/install.md), so the next press of POWER went to the running stock
 * firmware and not through the hook. Now a start that is not a POWER wake,
 * with the cable in, goes back to deep standby with only POWER armed, as
 * ShackBox's own switch-off leaves it (src/drivers/power.c), and the next
 * press of POWER comes through the hook.
 */
#ifndef HOOK_DECIDE_H
#define HOOK_DECIDE_H

#include <stdint.h>

#define HOOK_DSFR_PWRK  (1u << 10)      /* DSFR: woken from deep standby by POWER (P8_7) */

enum hook_way {
    HOOK_STOCK,                         /* start the stock firmware, as before */
    HOOK_CARD,                          /* a POWER switch-on: the escape, the slot, BOOT.BIN */
    HOOK_SLEEP,                         /* back to deep standby, POWER armed */
};

/* @dsfr as the hook reads it; @usb_in: P3_9 (VBUS) reads low, a cable is
 * in. A POWER wake goes for the card whatever else is set (its escape and
 * its no-card check come after, unchanged). Any other start with the cable
 * in sleeps; without the cable the stock firmware starts as before (after a
 * firmware update, a watchdog reset, a battery put in). */
static inline enum hook_way hook_decide(uint16_t dsfr, int usb_in)
{
    if (dsfr & HOOK_DSFR_PWRK)
        return HOOK_CARD;
    return usb_in ? HOOK_SLEEP : HOOK_STOCK;
}

/* One register access of the way into deep standby. */
enum { DS_W8, DS_W16, DS_W32, DS_R8, DS_R16, DS_R32, DS_SET16, DS_CLR16 };

struct ds_step {
    uint32_t addr;
    uint32_t op;                        /* DS_* */
    uint32_t value;                     /* written, or the bits set/cleared */
};

/* The registers, as src/drivers/power.c names them. */
#define DS_PIBC8    0xFCFE7020u         /* port 8 input buffers */
#define DS_PWRK     (1u << 7)           /* P8_7, POWER */
#define DS_L2_PWR   0x3FFFFF80u         /* PL310 power control */
#define DS_WTCSR    0xFCFE0000u         /* watchdog control (key 0xA5) */
#define DS_WRCSR    0xFCFE0004u         /* watchdog reset control (key 0x5A) */
#define DS_DSCTR    0xFCFF1802u
#define DS_DSSSR    0xFCFF1804u
#define DS_DSESR    0xFCFF1806u
#define DS_DSFR     0xFCFF1808u
#define DS_ICCICR   0xE8202000u         /* GIC CPU interface control */
#define DS_STBCR1   0xFCFE0020u

/* ShackBox's power_init() and power_off() register writes, in their order
 * (power_off: L2 standby, DSCTR, DSSSR, DSESR, DSFR read then 0, watchdog
 * off, GIC CPU interface off, STBCR1), then the WFI (hook.S). Proven on the
 * radio: every ShackBox switch-off goes this way and POWER wakes it. The
 * watchdog stop writes RSTE off with the 0x5A key, which leaves WRCSR.WOVF
 * for BOOT.BIN to report. Run with the MMU off: the loader's map has
 * neither the L2 controller nor the GIC. */
static const struct ds_step hook_standby_steps[] = {
    { DS_PIBC8,  DS_SET16, DS_PWRK },   /* power_init: POWER's input buffer */
    { DS_L2_PWR, DS_W32,   1 },         /* L2 cache controller: standby mode */
    { DS_L2_PWR, DS_R32,   0 },
    { DS_DSCTR,  DS_W8,    0 },         /* wake through the normal boot */
    { DS_DSSSR,  DS_W16,   HOOK_DSFR_PWRK },    /* POWER may wake it, nothing else */
    { DS_DSESR,  DS_CLR16, HOOK_DSFR_PWRK },    /* on the press (falling edge) */
    { DS_DSFR,   DS_R16,   0 },         /* flags clear: read, then write 0 */
    { DS_DSFR,   DS_W16,   0 },
    { DS_WTCSR,  DS_W16,   0xA547 },    /* wdt_stop: TME off */
    { DS_WRCSR,  DS_W16,   0x5A00 },    /* RSTE off */
    { DS_ICCICR, DS_W32,   0 },         /* GIC CPU interface off */
    { DS_STBCR1, DS_W8,    0xC0 },      /* STBY | DEEP */
    { DS_STBCR1, DS_R8,    0 },         /* written before the WFI */
};

#define HOOK_STANDBY_STEPS (sizeof hook_standby_steps / sizeof hook_standby_steps[0])

/* Run @n steps. The includer defines the accesses: hook.c the registers,
 * the host test a register file: DS_RD8/16/32(addr), DS_WR8/16/32(addr, v). */
#ifdef DS_RD8
static inline void hook_standby_run_steps(const struct ds_step *s, unsigned n)
{
    for (unsigned i = 0; i < n; i++, s++) {
        switch (s->op) {
        case DS_W8:    DS_WR8(s->addr, (uint8_t)s->value); break;
        case DS_W16:   DS_WR16(s->addr, (uint16_t)s->value); break;
        case DS_W32:   DS_WR32(s->addr, s->value); break;
        case DS_R8:    (void)DS_RD8(s->addr); break;
        case DS_R16:   (void)DS_RD16(s->addr); break;
        case DS_R32:   (void)DS_RD32(s->addr); break;
        case DS_SET16: DS_WR16(s->addr, (uint16_t)(DS_RD16(s->addr) | s->value)); break;
        case DS_CLR16: DS_WR16(s->addr, (uint16_t)(DS_RD16(s->addr) & ~s->value)); break;
        }
    }
}
#endif

#endif
