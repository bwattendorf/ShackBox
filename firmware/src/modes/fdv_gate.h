/* FreeDV's modem opened only when there is room, and not again at once
 * after a failure (#107, 2026-12-23 review). Pure (no RTOS, no codec2):
 * tests/test_fdv_gate.c.
 *
 * codec2's allocations (modes/fdv_port.c) come from the FreeRTOS heap; a
 * failed pvPortMalloc stops the program (hooks.c, the malloc-failed
 * hook), and codec2 asserts on a null one (the voc task stops there). So
 * fdv_port.c refuses a block that would leave less than heap_room's
 * margin, and fdv.c opens the modem (about 220 KB for 700D) only with
 * FDV_OPEN_ROOM free, and after a refused or failed open waits
 * FDV_RETRY_MS before trying again (it was tried every batch, 8 times a
 * second). */
#ifndef FDV_GATE_H
#define FDV_GATE_H

#include <stdint.h>

#define FDV_OPEN_ROOM (256u * 1024u)    /* freedv_open's ~220 KB (700D) and slack */
#define FDV_RETRY_MS 5000u              /* after a refused or failed open */

struct fdv_gate {
    uint32_t fail_ms;                   /* when the last open failed */
    uint8_t failed;                     /* 1: waiting FDV_RETRY_MS from fail_ms */
};

/* 1 if an open may be tried at @now_ms (ms, wraps) */
static inline int fdv_gate_due(const struct fdv_gate *g, uint32_t now_ms)
{
    return !g->failed || now_ms - g->fail_ms >= FDV_RETRY_MS;
}

/* an open refused (no room) or failed at @now_ms */
static inline void fdv_gate_failed(struct fdv_gate *g, uint32_t now_ms)
{
    g->failed = 1;
    g->fail_ms = now_ms;
}

/* an open that worked */
static inline void fdv_gate_ok(struct fdv_gate *g)
{
    g->failed = 0;
}

#endif
