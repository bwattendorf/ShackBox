/* The FPGA configured from an image given, else the image flash's (stock's
 * design), for dsp_start (dsp.c): and which of the two it took. Apart, with
 * the configuring given, so that the host test (tests/test_fpga_start.c)
 * can make it fail. */
#ifndef FPGA_EITHER_H
#define FPGA_EITHER_H

#include "dsp.h"

/* @config: dsp_fpga_config. @n: its bytes clocked out. *@given: 1 only if
 * the FPGA runs @img; 0 the flash's, or nothing. @fell: told of @img's
 * failure before the flash's is tried */
static inline int fpga_either(int (*config)(uint32_t *n, const struct dsp_image *img), const struct dsp_image *img,
                              uint32_t *n, int *given, void (*fell)(int e, uint32_t n))
{
    int e = config(n, img);

    *given = img && e == DSP_OK;
    if (img && e != DSP_OK) {
        fell(e, *n);
        e = config(n, 0);
    }
    return e;
}

#endif
