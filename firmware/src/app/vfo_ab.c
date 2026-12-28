/* VFO A and VFO B, the pure part: see vfo_ab.h */
#include "vfo_ab.h"

void vfo_ab_swap(struct vfo_ab *v, uint32_t *hz, int *mode)
{
    uint32_t h = v->hz ? v->hz : *hz;
    int m = v->hz ? v->mode : *mode;

    v->hz = *hz;
    v->mode = *mode;
    v->on_b = !v->on_b;
    *hz = h;
    *mode = m;
}

void vfo_ab_copy(struct vfo_ab *v, uint32_t hz, int mode)
{
    v->hz = hz;
    v->mode = mode;
}

void vfo_ab_load(struct vfo_ab *v, uint32_t hz, int mode1, int sel, int (*can)(uint32_t hz, int mode))
{
    int ok = hz && mode1 > 0 && can(hz, mode1 - 1);

    v->hz = ok ? hz : 0;
    v->mode = ok ? mode1 - 1 : 0;
    v->on_b = sel == 1;
}
