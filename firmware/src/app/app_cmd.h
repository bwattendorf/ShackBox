/* The console's "app": starts a card app as its tile or MENU > DIGITAL >
 * APPS does (apps.h: the file checked whole first), with arguments for it
 * (lib/launch.h):
 *
 *   app                              the apps on the card
 *   app NAME [FREQ [MODE]] [k=v ...]  APPS\NAME.BIN; the receiver tuned to
 *                                    FREQ (14078000, 14.078) in MODE as it starts
 *
 * Refused while transmitting. It cannot turn Transmit ON, set a power or
 * key anything: Transmit goes to an app only as the operator left it. */
#ifndef APP_CMD_H
#define APP_CMD_H

#include <stdint.h>
#include "app_image.h"
#include "launch.h"

/* the words after "app" into @file ("JT9.BIN") and @in; 0, or why not
 * (nothing started). @can: radio_can_tune, @ok: radio_mode_ok */
const char *app_cmd_parse(int argc, char **argv, int (*can)(uint32_t hz), int (*ok)(int mode, uint32_t hz),
                          char file[APP_FILE_MAX + 1], struct launch_in *in);
int cmd_app(int argc, char **argv);

#endif
