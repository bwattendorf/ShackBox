/* LOG SEND's two ways off the screen's task (logsend_job.c):
 *
 *   the worker  a task of the app's own for the sums that take long: the
 *               .p12's reader, the sealing with its 50,000 rounds (seconds)
 *               and the wait for the Wi-Fi module's random numbers. It has
 *               the priority of the remote task, which feeds the 5 s
 *               watchdog, and under the screen's: neither stops.
 *   the card    fat.h is the remote task's alone (its buffers are shared):
 *               ls_on_card() has it done there, at its card_poll.
 *
 * In the simulator (one thread) both are plain calls. */
#ifndef LOGSEND_JOB_H
#define LOGSEND_JOB_H

/* words: sbx_tq8_p12_seal's buffers (the .p12 opened: 8 kB and 4 kB; the
 * key: 4 kB) and its sums; checked at every link (apps/pages.mk
 * LOGSEND_STACK, tools/stack_depth.py) */
#define LS_JOB_STACK 8192

void ls_job_init(void);                 /* app_def.start: before the scheduler */
/* the gui task: @work in the worker. 0, or -1 while one is at work */
int ls_job_start(void (*work)(void));
int ls_job_busy(void);                  /* any task: 1 while one is at work */
/* the gui task: 1 once, when the one started is over */
int ls_job_over(void);
/* any other task, when the app ends and one is still at work: it never runs
 * again, what was on its stack and in the opened .p12's memory on the heap
 * (which stays taken) is overwritten, and ls_job_busy() stays 1 until the
 * radio starts anew. 0; -1 the card is at work for it: its stack left */
int ls_job_kill(void);
int ls_job_dead(void);                  /* any task: 1 after that */

/* the gui task or the worker, each its own one at a time: @fn(@arg) done
 * by the remote task, and waited for. 0, or -1 when that task did not come round to it in LS_CARD_MS (then it is not
 * done, and will not be) */
int ls_on_card(void (*fn)(void *arg), void *arg);
#define LS_CARD_MS 4000
void ls_card_poll(void);                /* app_def.card_poll */
void ls_card_turn(void);                /* any task that waits for the worker: the same if it is the card's own, else nothing */

#endif
