/* The FreeRTOS heap's parts (heap.c, heap_size.h) */
#ifndef HEAP_H
#define HEAP_H

#include <stddef.h>

/* the heap's parts given to heap_5: first thing in main(), before anything
 * is allocated, after log_init() (it logs which parts it took) */
void heap_start(void);
/* its size (HEAP_BYTES, or HEAP_LOW_BYTES alone), and the part of it after
 * BOOT.BIN (0 if not used) */
size_t heap_total(void);
size_t heap_in_gap(void);

#endif
