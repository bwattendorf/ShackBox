/* hs_auto.c: the hotspot's automatic RF-mode finder. Pure: no OS, radio,
 * socket or screen; the hotspot task (hotspot.c) and the host tests call it.
 *
 * The IC-705 has ONE receiver, so in AUTO mode (SETUP > RF > RF MODE: AUTO)
 * the hotspot cannot listen for every digital-voice mode at once: between
 * calls it steps the one receiver through the modes the operator enabled,
 * parking in each for a short window, and the radio's own per-mode receiver
 * (src/modes) reports when it hears a call. The mode heard is held for the
 * call and the hang time, and is tried FIRST next time, so a QSO that stays
 * in one mode is caught at once. FIXED mode (the default, and every older
 * settings file) never changes the mode: the operator sets it by hand, as
 * the hotspot has always worked.
 *
 * This module decides only which mode the receiver should be tuned to. The
 * radio driver (the retune), the per-mode sync detection, the floor
 * (hs_core.h hs_floor: one call at a time, the hang time) and transmit all
 * live elsewhere. It never keys the radio and asks nothing of tx_guard. */
#ifndef HS_AUTO_H
#define HS_AUTO_H

#include <stdint.h>

/* The per-mode dwell and the retune settle are the finder's own timing, not
 * the floor's. The dwell is long enough for a DV receiver to see a frame
 * header on the mode it is parked in (measured start loss in
 * firmware/docs/HOTSPOT_AUTO.md); the settle covers the receiver's retune
 * before a "nothing heard" counts. */
#define HS_AUTO_DWELL_MS  400u
#define HS_AUTO_SETTLE_MS  80u

struct hs_auto {
    uint8_t enabled;        /* HSM_BIT()s the hotspot answers on RF (cfg rf_modes) */
    uint8_t active;         /* 1: AUTO on and at least one enabled mode */
    uint8_t held;           /* 1: a call is being received in @mode; mode held */
    int8_t mode;            /* HSM_* the receiver should be in now; -1 none */
    int8_t last;            /* HSM_* heard last, tried first; -1 none */
    uint32_t try_ms;        /* @now the current mode's try began */
    uint32_t dwell_ms;      /* per-mode try window */
    uint32_t settle_ms;     /* retune settle before "nothing" counts */
};

void hs_auto_init(struct hs_auto *a, uint32_t dwell_ms, uint32_t settle_ms);

/* The operator's set changed: @enabled is the HSM_BIT()s the hotspot
 * answers on RF, @auto_on 1 for AUTO (else FIXED). AUTO with at least one
 * enabled mode makes the finder active and parks it in the last-heard mode
 * (else the first enabled). FIXED, or no enabled mode, makes it inactive
 * (@mode -1: the caller leaves the operator's own mode alone). A call being
 * held is dropped if its mode is no longer enabled. Returns 1 when the mode
 * the receiver should be in changed (the caller retunes). */
int hs_auto_set(struct hs_auto *a, unsigned enabled, int auto_on, uint32_t now);

/* The receiver (parked in @a->mode) reports a call has begun: hold this
 * mode and remember it as last-heard. Ignored when inactive. */
void hs_auto_call_begin(struct hs_auto *a, uint32_t now);

/* The held call ended. The caller runs the floor's hang time; while the
 * floor is not free @busy stays 1 and hs_auto_poll changes nothing, so a
 * reply comes back in the same mode. Cycling resumes once the floor frees. */
void hs_auto_call_end(struct hs_auto *a, uint32_t now);

/* A poll between calls. @busy is 1 when the mode must not change: a call on
 * either side, the floor's hang time, the radio transmitting, or the
 * operator working the radio. When inactive or @busy, nothing changes.
 * Otherwise, when the current mode's dwell has passed with no call, the
 * finder steps to the next enabled mode. Returns 1 when the mode changed;
 * then *mode is the new HSM_* to tune to. */
int hs_auto_poll(struct hs_auto *a, int busy, uint32_t now, int *mode);

/* The caller sent the receiver to @mode (HSM_*) itself: a call heard there
 * as the finder moved on, or a network call for the handheld. The finder
 * goes on from it, its dwell anew. Ignored when inactive or not enabled. */
void hs_auto_put(struct hs_auto *a, int mode, uint32_t now);

int hs_auto_mode(const struct hs_auto *a);      /* HSM_* to be in, or -1 (leave the operator's) */
int hs_auto_is_auto(const struct hs_auto *a);    /* 1 when active */
int hs_auto_held(const struct hs_auto *a);       /* 1 when a found call is held */

/* How much of a call's start the finder can lose, in ms, for the enabled
 * set now: the worst case (the call begins just after the finder leaves its
 * mode, so it waits a full cycle of the other modes) and the typical case
 * (the call is in the last-heard mode, tried first: no cycle, only the
 * receiver's own sync time, which is not counted here). */
uint32_t hs_auto_worst_lost_ms(const struct hs_auto *a);
uint32_t hs_auto_typical_lost_ms(const struct hs_auto *a);
int hs_auto_enabled_count(const struct hs_auto *a);

#endif
