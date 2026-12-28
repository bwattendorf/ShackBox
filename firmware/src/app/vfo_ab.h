/* VFO A and VFO B (docs/IDEAS.md "VFO A and B"; idea from Open705's #76,
 * written here). The radio is on one of them; the other keeps a frequency
 * and a mode of its own, over a power-off too (settings vfo_b_*):
 *   A/B   the two change places: the radio goes to the other one
 *   A=B   the other one becomes a copy of the one the radio is on
 * With SPLIT on (drivers/txfreq.h) A/B exchanges the receive and the
 * transmit frequency instead, the mode kept, as stock's does; the other
 * VFO is left alone. Receive side only: nothing here keys, and a key-up is
 * judged on the frequency it would use, as ever.
 *
 * The pure part, no radio and no card: tests/test_vfo_ab.c. */
#ifndef VFO_AB_H
#define VFO_AB_H

#include <stdint.h>

struct vfo_ab {
    int on_b;                           /* the radio is on VFO B */
    uint32_t hz;                        /* the other one; 0: never set, a copy of this one */
    int mode;
};

/* A/B, the radio at @hz in @mode: *@hz and *@mode are where to go */
void vfo_ab_swap(struct vfo_ab *v, uint32_t *hz, int *mode);
void vfo_ab_copy(struct vfo_ab *v, uint32_t hz, int mode);     /* A=B */
/* the saved bytes: @hz, @mode + 1 (0 none), @sel (1: on B); anything the
 * radio cannot tune (@can: radio_can_tune and radio_mode_ok) reads unset */
void vfo_ab_load(struct vfo_ab *v, uint32_t hz, int mode1, int sel, int (*can)(uint32_t hz, int mode));

#endif
