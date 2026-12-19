/* The receive audio as mono for ShackBox's decoders (audio_pair.h). */
#include "audio_pair.h"

int audio_pair_left(struct audio_pair *p, int16_t s, int16_t *out)
{
    int got = p->held;                  /* the one before had no right: mono */

    if (got)
        *out = p->left;
    p->left = s;
    p->held = 1;
    return got;
}

int audio_pair_right(struct audio_pair *p, int16_t r, int16_t *out)
{
    if (!p->held)                       /* no left before it: dropped */
        return 0;
    *out = (int16_t)(((int32_t)p->left + r) / 2);
    p->held = 0;
    return 1;
}
