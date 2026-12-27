/* The FreeRTOS heap's size, for FreeRTOSConfig.h and the host tests alike.
 *
 * 576 KB until 2026-12-18: on the radio (2026-12-16, then 512 KB) the BBS
 * and HOME, which go on running once opened, left 183696 bytes free, short
 * of SSTV's task, picture and margin (heap_room.h); 64 KB more let SSTV
 * open after them. It all came out of .bss.
 *
 * Now two parts (heap_5, rtos/heap.c):
 *
 *   HEAP_LOW_BYTES   in .bss, always. Alone it must start the program: the
 *                    tasks made at start take about 277 KB (FT8's 160 KB
 *                    stack, the screen's and the vocoders' 32 KB each, the
 *                    rest 4-8 KB each), so 320 KB; 304 KB since ramfree
 *                    (2026-12-23), 288 KB since the online update
 *                    (2026-12-24), each 16 KB moved to the gap below, and
 *                    304 KB again since rc.2 (2026-12-27).
 *   HEAP_GAP_BYTES   the .bootgap section (rtos/app.ld): BOOT.BIN's
 *                    megabyte from 0x2074C000 (0x20748000 from the
 *                    online update to rc.1)
 *                    to its end, unused while
 *                    APP.BIN runs (boot_gap.h). Taken at start only when
 *                    BOOT.BIN in RAM ends below it; otherwise the heap is
 *                    the first part alone and the log says why.
 *
 * HEAP_BYTES, the two together, is the heap the pages normally have (the
 * simulator and the host tests count that much). */
#ifndef HEAP_SIZE_H
#define HEAP_SIZE_H
#define HEAP_LOW_BYTES (304 * 1024)
#define HEAP_GAP_BYTES (720 * 1024)     /* app.ld's BOOTGAP, all of it */
#define HEAP_BYTES     (HEAP_LOW_BYTES + HEAP_GAP_BYTES)
#endif
