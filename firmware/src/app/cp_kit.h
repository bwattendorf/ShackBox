/* The code plug channel ShackBox is on, in a card app it starts
 * (apps/kit/app_kit.c; docs/CODEPLUG.md "Restart, and the apps"). The
 * launch block has it (launch.h LT_CP); the settings file has the
 * operator's own VFO. On the channel's frequency a key-up in the app is
 * held to the channel as in ShackBox (tx_guard.h "A code plug channel");
 * the app tuned elsewhere: off the channel, his own settings, for the rest
 * of this run. ShackBox picks the channel again when the app ends, unless
 * the app hands it another frequency (kit_launch.h kit_out_tuned).
 *
 * An app has no channel's DV codes: a key-up in a digital voice mode on a
 * channel is refused there (radio.h radio_tx_dv not set). */
#ifndef CP_KIT_H
#define CP_KIT_H

#include <stdint.h>
#include "launch.h"

/* before Transmit is judged (tx_enable_load_carried): tx_guard told of it.
 * 1, or 0 none in the block (or one that is no channel) */
int cp_kit_load(const struct launch_in *in);
/* before the first radio_set, at @hz, @mode (the settings', or the launch
 * block's frequency @tuned): on the channel, *@hz and *@mode its own and
 * its tone, width and shift in force; else as they are */
void cp_kit_start(const struct launch_in *in, int tuned, uint32_t *hz, int *mode);

#endif
