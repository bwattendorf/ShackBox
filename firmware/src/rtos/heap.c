/* The FreeRTOS heap (heap_5) in its two parts (heap_size.h): one in .bss,
 * and the bulk in BOOT.BIN's megabyte after BOOT.BIN (boot_gap.h), the
 * second only once BOOT.BIN in RAM is known to end below it. */
#include "FreeRTOS.h"
#include "board.h"
#include "boot_gap.h"
#include "heap.h"
#include "heap_size.h"
#include "lib.h"
#include "log.h"

#undef LOG_TAG
#define LOG_TAG "heap"

static uint8_t low[HEAP_LOW_BYTES] __attribute__((aligned(8)));
/* .bootgap: not loaded, not cleared by start.S (it may be BOOT.BIN's yet):
 * cleared here once it is known to be ours */
static uint8_t gap[HEAP_GAP_BYTES] __attribute__((section(".bootgap"), aligned(8)));
static size_t total, in_gap;

void heap_start(void)
{
    HeapRegion_t parts[3] = { { low, sizeof low }, { 0, 0 }, { 0, 0 } };
    uint32_t end;
    const char *why;

    if (boot_gap_usable((const uint32_t *)RAM_BOOT, (uint32_t)gap, (uint32_t)gap + sizeof gap, &end, &why)) {
        memset(gap, 0, sizeof gap);
        parts[1].pucStartAddress = gap;
        parts[1].xSizeInBytes = sizeof gap;
        in_gap = sizeof gap;
    }
    total = sizeof low + in_gap;
    vPortDefineHeapRegions(parts);      /* before anything is allocated */
    if (in_gap)
        LOGI("%lu bytes: %lu in .bss, %lu at %08lx (BOOT.BIN ends at %08lx)", (unsigned long)total,
             (unsigned long)sizeof low, (unsigned long)in_gap, (unsigned long)(uint32_t)gap,
             (unsigned long)end);
    else
        LOGW("%lu bytes only, in .bss: the %lu at %08lx not used, %s (ends at %08lx)",
             (unsigned long)total, (unsigned long)sizeof gap, (unsigned long)(uint32_t)gap, why,
             (unsigned long)end);
}

size_t heap_total(void)
{
    return total;
}

size_t heap_in_gap(void)
{
    return in_gap;
}
