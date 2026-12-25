/* The dPMR page's settings (dpmr_cfg.c), ShackBox's own bytes
 * (rtos/settings.h dpmr_*): kept as they were when the page moved here. */
#ifndef DPMR_CFG_H
#define DPMR_CFG_H

#include "settings.h"

/* SET > DV Modes > dPMR (dpmr_ui.c): its channel kept, 1..VOICE_DPMR_CHANS
 * (dpmr_rx.h DPMR446_CHANS), 0 none; and the page's voice, polarity and
 * channel (0, the frequency found, is not kept) into @s */
#define VOICE_DPMR_CHANS 16
int voice_set_dpmr_chan(const struct settings *s);
void voice_set_dpmr(struct settings *s, int voice_on, int invert, int chan);

struct dpmr_cfg { int voice_on, invert, chan; };        /* chan: 0 none, 1..16 */
void dpmr_cfg_load(struct dpmr_cfg *c);
void dpmr_cfg_save(const struct dpmr_cfg *c);

#endif
