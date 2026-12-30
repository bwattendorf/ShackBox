/* A task of a card app's own, with a stack of its own (docs/MAKE_AN_APP.md
 * "Work that never ends"): for a program that runs in a loop of its own, or
 * that calls itself, neither of which the page can do.
 *
 * Its code is in the app's folder own/. sdk.py keeps the two apart: the page
 * calls none of own/'s functions, it only hands own_main to kit_task(), and
 * own/ calls nothing of the page's and no LVGL. They share variables, under
 * kit_lock() (kit_listen.h).
 *
 *     void own_main(void);                    in own/
 *     kit_task(own_main, 48);                 in build()
 *
 * The task runs beside the page, a little less important than it, and gives
 * way with kit_task_sleep(), at least once in every picture or so: the
 * card, the console and the radio's own work take turns with it. There its
 * stack is looked at too: with less than KIT_TASK_SPARE bytes never used it
 * ends (KIT_TASK_NO_STACK) before anything is written over. */
#ifndef KIT_TASK_H
#define KIT_TASK_H

#include <stdint.h>

#define KIT_TASK_KB_MIN 8
#define KIT_TASK_KB_MAX 64
#define KIT_TASK_SPARE  4096            /* bytes; one function may take half of it (sdk.py) */

enum {
    KIT_TASK_OFF,                       /* none started */
    KIT_TASK_RUNS,
    KIT_TASK_DONE,                      /* own_main came back, or kit_task_end */
    KIT_TASK_NO_STACK,                  /* stopped: its stack was nearly full */
};

/* the gui task: @run on a task with @kb KB of stack; one at a time, and it
 * may be started again once it is done. 0, or -1: one runs, a size not
 * KIT_TASK_KB_MIN to _MAX, no memory */
int kit_task(void (*run)(void), int kb);
int kit_task_state(void);               /* KIT_TASK_*, any task */
uint32_t kit_task_spare(void);          /* the least of its stack that was ever free, bytes, as of its last sleep */

/* the task's own only */
void kit_task_sleep(uint32_t ms);       /* 0: gives way for one turn */
void __attribute__((noreturn)) kit_task_end(void);  /* ends it from anywhere in it */

uint32_t kit_ms(void);                  /* milliseconds since the start, any task */

#endif
