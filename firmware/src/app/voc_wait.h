/* A console command waiting for a voc task job (voc_cmd.c: "voc bench",
 * "voc xbench", "voc test"): which job's end answers which command, and
 * who owns the job's result block, so a job that ends after its command
 * gave up can not answer the next command with its results.
 *
 * The waiter numbers each job (voc_wait_begin), sends it with that number
 * and waits; the voc task at the job's end calls voc_wait_done: 1 the
 * command still waits (notify it; the block is the command's), 0 it gave
 * up (the block is the voc task's to free). The waiter, at a notify or a
 * timeout, asks voc_wait_got: 1 its own job ended (the block is its), and
 * at the last timeout voc_wait_give_up: 1 it ended after all, 0 given up
 * (the block the voc task's). voc_wait_done, voc_wait_got and
 * voc_wait_give_up are each called inside a critical section on the
 * radio (one CPU: taskENTER_CRITICAL), so ending and giving up never
 * cross. Integer code only. */
#ifndef VOC_WAIT_H
#define VOC_WAIT_H

#include <stdint.h>

struct voc_wait {
    uint8_t next;                       /* the last number given */
    volatile uint8_t want;              /* the job a command waits for; 0 none */
    volatile uint8_t done;              /* the last job that ended while waited for */
};

uint8_t voc_wait_begin(struct voc_wait *w);     /* the next job's number (never 0) */
int voc_wait_done(struct voc_wait *w, uint8_t seq);
int voc_wait_got(const struct voc_wait *w, uint8_t seq);
int voc_wait_give_up(struct voc_wait *w, uint8_t seq);
/* seconds to wait for a job of @frames frames of 20 ms through @passes
 * coders each: 10, and each frame's 20 ms per pass twice over (a frame
 * slower than real time would stop a call anyway: hs_xcode.h's guard) */
int voc_wait_secs(int frames, int passes);

#endif
