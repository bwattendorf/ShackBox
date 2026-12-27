/* The transmitter off before the program ends: see tx_leave.h */
#include "board.h"
#include "radio.h"
#include "tx_guard.h"
#include "tx_leave.h"

/* BOOT.BIN links restart.c too and has no tasks (nor a transmitter); with
 * them: rtos/locks.c's */
__attribute__((weak)) int tx_leave_wait(void)
{
    return 0;
}

static void leave(int how)
{
    tx_guard_leave(how);                /* before the look: a key-up either sees this or is seen here */
    for (uint32_t t = ticks(); tx_guard_keyed_now() && ticks() - t < TX_LEAVE_MS * TICKS_PER_MS;)
        if (!tx_leave_wait())
            break;
    radio_tx_force_off(0);
}

void tx_leave(void)
{
    leave(1);
}

void tx_leave_for_good(void)
{
    leave(TXG_LEAVE_FOR_GOOD);
}

void tx_leave_over(void)
{
    tx_guard_leave(0);
}
