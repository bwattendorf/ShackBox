/* Random bytes for a key in a card app: the Wi-Fi module's true random
 * number generator (kit_wifi.c, wifi/wifi.h wifi_random), looked at before
 * an app gets them (kit_random.c). There is no other source and no way
 * round it: whatever is not plainly good is no bytes at all, and says why.
 *
 * An app that links KIT_WIFI_SRC (apps/pages.mk) and starts the module as
 * kit_wifi.h says. Wi-Fi OFF in ShackBox's settings stays OFF: the module
 * is started for the bytes alone, joins nothing, and is switched off. */
#ifndef KIT_RANDOM_H
#define KIT_RANDOM_H

#include <stdint.h>

enum {
    KIT_RANDOM_OK,
    KIT_RANDOM_NO_MODULE,               /* the module did not start */
    KIT_RANDOM_NO_ANSWER,               /* it gave none, or too few */
    KIT_RANDOM_LATE,                    /* no answer in KIT_RANDOM_MS */
    KIT_RANDOM_SAME                     /* what came is not random: all alike, or as before */
};
#define KIT_RANDOM_MAX 32               /* the most for one call */
#define KIT_RANDOM_MS  45000            /* a module off, tried three times; mostly 1 to 2 s */

/* @n bytes (KIT_RANDOM_MAX at most) into @out: KIT_RANDOM_OK, or why not
 * and @out all zeros. It waits, KIT_RANDOM_MS at most: a task of the app's
 * own, never the gui or the remote task. */
int kit_random(uint8_t *out, int n);

/* The check, of the KIT_RANDOM_LOOK bytes each call takes (more than it
 * hands on): 0 if all are one value, if any two of its 4-byte words are
 * the same (the module gives them 4 at a time: a stuck one repeats), or if
 * either half is one of the halves of @before (the last call's). By
 * chance: once in 35 million. */
#define KIT_RANDOM_LOOK (2 * KIT_RANDOM_MAX)
int kit_random_good(const uint8_t *b, const uint8_t *before);

/* The source: kit_wifi.c's on the radio, and the simulator's or a test's
 * own there. Not weak, on purpose: a program without one does not link,
 * and one with two does not either. KIT_RANDOM_OK .. _LATE. */
int kit_random_source(uint8_t *out, int n, uint32_t ms);

#endif
