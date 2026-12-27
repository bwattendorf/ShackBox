/* The transmitter off for good before this program ends: every way to
 * BOOT.BIN (remote/restart.c boot_again: "boot", "restart", an online
 * update's, a card app started or left) and switching off (app_switch_off).
 * The list of them all: docs/TX_WATCHDOG.md, "Leaving the program". */
#ifndef TX_LEAVE_H
#define TX_LEAVE_H

/* From here on no key-up begins, whoever asks, one on its way sends
 * nothing (radio.c tx_on) and one that is on is ended by the radio task as
 * always (tx_poll, tx_off); waits for that, TX_LEAVE_MS at most, then
 * radio_tx_force_off(). A task, or with interrupts off (rtos_recover: the
 * radio task runs no more): no wait then. */
#define TX_LEAVE_MS 1000
void tx_leave(void);
/* the same, switching off (app_switch_off): tx_leave_over() does not end it,
 * as a restart in the remote task may fail while the power task waits */
void tx_leave_for_good(void);
/* the program goes on after all (BOOT.BIN could not be loaded): the
 * operator may transmit again */
void tx_leave_over(void);
/* the other tasks' turn, 1 ms; 0: none can run (no tasks, not started yet,
 * interrupts off for good) */
int tx_leave_wait(void);

#endif
