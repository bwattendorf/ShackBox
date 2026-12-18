/* Our SHARC program's load numbers in words (dsp_load.h). */
#include "dsp_load.h"
#include "lib.h"

uint32_t dsp_load_ask(int which)
{
    return which == DSP_LOAD_MAX ? 0xDB000027u : 0xDB000026u;
}

long dsp_load_answer(uint32_t w, int which)
{
    uint32_t tag = which == DSP_LOAD_MAX ? 0x47u : 0x46u;

    return w >> 24 == tag ? (long)(w & DSP_LOAD_TOP) : -1;
}

uint32_t dsp_load_percent(uint32_t cycles)
{
    /* at most 0xFFFFFF * 100 + 2560: inside 32 bits */
    if (cycles > DSP_LOAD_TOP)
        cycles = DSP_LOAD_TOP;
    return (cycles * 100u + DSP_LOAD_FRAME / 2) / DSP_LOAD_FRAME;
}

static const char *more(long v)
{
    return v >= (long)DSP_LOAD_TOP ? " or more" : "";
}

void dsp_load_text(long avg, long most, char *out, int max)
{
    char tail[80];

    if (avg < 0 || most < 0) {
        format(out, max, "SHARC load: no answer (a DSPPROG.BIN without the load numbers, "
               "or the flash's program)");
        return;
    }
    if (most > (long)DSP_LOAD_LEAD)
        format(tail, sizeof tail, "; over the %u a frame may take: input was lost",
               (unsigned)DSP_LOAD_LEAD);
    else if (most > (long)DSP_LOAD_FRAME)
        format(tail, sizeof tail, "; the rings cover up to %u", (unsigned)DSP_LOAD_LEAD);
    else
        tail[0] = 0;
    if (avg == 0) {
        format(out, max, "SHARC load: not measured yet (the first 1600 frames); "
               "the most one frame took %ld cycles%s (%lu%%)%s", most, more(most),
               (unsigned long)dsp_load_percent((uint32_t)most), tail);
        return;
    }
    format(out, max, "SHARC load: %ld cycles%s a frame on average, %lu%% of the %u a frame has; "
           "the most one frame took %ld%s (%lu%%)%s", avg, more(avg),
           (unsigned long)dsp_load_percent((uint32_t)avg), (unsigned)DSP_LOAD_FRAME, most,
           more(most), (unsigned long)dsp_load_percent((uint32_t)most), tail);
}
