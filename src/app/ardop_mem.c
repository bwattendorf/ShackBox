/* The library's ARDOP session in .highram (rtos/app.ld): see ardop.h.
 * shackbox-modes keeps it in one static (ardop_if's S, in .bss there:
 * all zero at the start); app.ld takes that section into HIGH, which is
 * not cleared at start, so it is cleared here before the library's first
 * call. The firmware only: the host tests have the library's .bss as
 * the library made it. */
#include <stddef.h>
#include <stdint.h>
#include "ardop.h"
#include "lib.h"

extern uint8_t __ardop_lib_start[], __ardop_lib_end[];

void ardop_mem_clear(void)
{
    memset(__ardop_lib_start, 0, (size_t)(__ardop_lib_end - __ardop_lib_start));
}
