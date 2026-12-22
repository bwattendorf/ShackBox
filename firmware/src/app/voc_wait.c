/* voc_wait.h: which voc task job answers which console command */
#include "voc_wait.h"

uint8_t voc_wait_begin(struct voc_wait *w)
{
    if (++w->next == 0)
        w->next = 1;
    w->done = 0;
    w->want = w->next;
    return w->next;
}

int voc_wait_done(struct voc_wait *w, uint8_t seq)
{
    if (!seq || w->want != seq)
        return 0;                       /* given up (or another's): the block is the voc task's */
    w->done = seq;
    return 1;
}

int voc_wait_got(const struct voc_wait *w, uint8_t seq)
{
    return seq && w->done == seq;
}

int voc_wait_give_up(struct voc_wait *w, uint8_t seq)
{
    if (voc_wait_got(w, seq))
        return 1;                       /* it ended at the last moment: the command's after all */
    if (w->want == seq)
        w->want = 0;
    return 0;
}

int voc_wait_secs(int frames, int passes)
{
    long ms = (long)(frames > 0 ? frames : 0) * (passes > 0 ? passes : 0) * 40;

    if (ms > 3600L * 1000)
        ms = 3600L * 1000;
    return 10 + (int)(ms / 1000);
}
