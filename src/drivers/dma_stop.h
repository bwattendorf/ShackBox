/* Every DMA channel of the chip's DMAC stopped and reset: before another
 * program is loaded over RAM a channel may still be writing into (the band
 * scope, drivers/scope_rx.c; the SHARC's link, dsp/arm.c). Used by every
 * way out of APP.BIN to BOOT.BIN: remote/restart.c boot_again, and
 * rtos/watchdog.c recover_main when the card failed and BOOT.BIN is
 * started as it still is in RAM. */
#ifndef DMA_STOP_H
#define DMA_STOP_H

#include "board.h"

#define DMA_STOP_CHANNELS 16
/* channel @c's CHCTRL_n: 0..7 at 0xE8200028, 8..15 at 0xE8200428, 0x40 apart */
#define DMA_STOP_CHCTRL(c) ((((c) < 8) ? 0xE8200028u : 0xE8200428u) + 0x40u * ((unsigned)(c) & 7))
#define DMA_STOP_CLREN     0x2u
#define DMA_STOP_SWRST     0x8u

static inline void dma_stop_all(void)
{
    for (int c = 0; c < DMA_STOP_CHANNELS; c++)
        REG32(DMA_STOP_CHCTRL(c)) = DMA_STOP_CLREN | DMA_STOP_SWRST;
}

#endif
