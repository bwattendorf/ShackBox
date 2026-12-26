/* The radio's keys in a card app that draws its own screen (no kit_page).
 * EXIT the app does not take leaves it, as the EXIT on its screen does: an
 * app without an input function, or whose own takes no EXIT, could not be
 * left by the key (ALE, CW SKIM, JT9, NWR SAME, WEFAX, XARA: found on the
 * radio, 2026-12-26). app_def.leaving stops the app's work either way. */
#ifndef KIT_KEYS_H
#define KIT_KEYS_H

#include "input.h"
#include "keys.h"

/* 1: go back to ShackBox. @taken: what the app's own input answered. On
 * the key going down only. */
static inline int kit_key_leaves(const struct input_event *e, int taken)
{
    return !taken && e->type == INPUT_KEY && e->id == KEY_EXIT && e->value;
}

#endif
