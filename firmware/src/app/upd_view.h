/* What SET > Online Update shows (upd_view.c): its lines and which keys
 * may be touched, from the update's status (upd_run.h) and the radio's
 * conditions. Pure C on the screen's words (lang.h): host-tested
 * (tests/test_upd_view.c); upd_ui.c only draws it.
 *
 *   Running    ShackBox (update 4)
 *   Offered    0.6.1 (release 7, 3 files, 2410 KB): newer
 *   Notes      Fixes: FM squelch. 70 cm still in testing.
 *   Status     Downloading: 1200 of 2410 KB
 *   (a hint: Transmit ON, Wi-Fi not joined, the battery low ...)
 *   [CHECK] [DOWNLOAD] [INSTALL] [GO BACK]            [return]
 *
 * Every failure says why (the transport's reason, the planner's, the
 * card's): never a bare "failed". Nothing here can key the radio. */
#ifndef UPD_VIEW_H
#define UPD_VIEW_H

#include <stdint.h>
#include "upd_run.h"

/* the radio as the page sees it */
struct upd_view_in {
    uint32_t seq;                       /* this build's release number, 0 a test build */
    int beta;                           /* BETA BUILDS is ON */
    int keys;                           /* release keys built in */
    int keyed;                          /* transmitting now */
    int tx_on;                          /* SET > Function > Transmit ON */
    int battery_ok;
    int wifi_joined;
};

enum { UPV_CHECK, UPV_GET, UPV_INSTALL, UPV_BACK, UPV_KEYS };

#define UPV_LINE 112
struct upd_view {
    char running[UPV_LINE];
    char offered[UPV_LINE];
    char notes[UPV_LINE];
    char status[UPV_LINE];
    char hint[UPV_LINE];
    int status_bad;                     /* the status is a refusal or a failure (drawn in the warning colour) */
    int key_on[UPV_KEYS];               /* may be touched */
    int beta_on;                        /* BETA BUILDS may be switched */
    int hint_bad;                       /* the hint says why keys are off (amber) */
    int consent;                        /* DOWNLOAD's consent (UPR_OLDER, UPR_CHANNEL) for the offer shown */
};

void upd_view_make(const struct upd_run_status *s, const struct upd_view_in *in, struct upd_view *v);

#endif
