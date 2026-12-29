/* Parks and summits on the DX CLUSTER page, and SPOT ME (dxc_act.c, #147).
 *
 * dxc_act_find: the POTA, SOTA or WWFF reference in a spot's comment
 * ("cq pota US-1234 tnx"), by its form (app/pota.h); nothing looked up.
 *
 * dxc_act_line: the one line SPOT ME may send, "DX 14062.0 W1BAW CW POTA
 * US-1234": the frequency in kHz, our own call, the mode, the program and
 * our own reference, all from the radio's settings and checked here, so
 * nothing typed or received can add a command to it. It is sent only when
 * the operator turned SPOT ME on, touched it, was shown this line, and
 * touched SEND (dxc_ui.c). Pure. */
#ifndef DXC_ACT_H
#define DXC_ACT_H

#include <stdint.h>
#include "pota.h"

#define DXC_LINE_MAX   72
#define DXC_SPOT_GAP_S 120              /* between two spots of ours, at least */

/* POTA_PROG_*, the reference into @ref ("" none) */
int dxc_act_find(const char *comment, char ref[POTA_REF_MAX + 1]);
/* the line, no line end, into @out: its length, or -1: no call, no
 * reference of @prog's form, no mode, or a frequency outside the bands */
int dxc_act_line(char *out, int size, uint32_t hz, const char *call, const char *mode, int prog, const char *ref);

#endif
