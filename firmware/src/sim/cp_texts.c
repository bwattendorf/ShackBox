/* The script's "cptexts" (sim.h): every message of the code plug's
 * (docs/CODEPLUG.md), as long as the radio makes it, where it is shown: in
 * a note's box over any page (menu_ui_note_in) and under the CODE PLUG
 * page's list. The names in them are made up, as wide as a code plug's can
 * be. Each prints "page cp:NAME:note" or "page cp:NAME:page", then fit's
 * lines (fit.c), as a script's "echo page" and "fit" do. */
#include <stdio.h>
#include "lvgl.h"
#include "cp_ui.h"
#include "lang.h"
#include "menu_ui.h"
#include "theme.h"
#include "tx_guard.h"
#include "sim.h"

#define NAME "WWWWMMMMWWWWMMMM"         /* 16, the widest letters */

static const char *shots;

static void look(const char *name, const char *where)
{
    char f[96];

    printf("page cp:%s:%s\n", name, where);
    sim_fit_text();
    if (shots) {
        snprintf(f, sizeof f, "%s-%s-%s.png", shots, name, where);
        sim_shot(f);
    }
}

/* @t (message @name) in both places; the page's stays with the note gone */
static void show(const char *name, const char *t)
{
    if ((int)strlen(t) >= CP_UI_NOTE)
        printf("page cp:%s:long\nfit: %d bytes of %d\nfit: 1 faults\n", name, (int)strlen(t), CP_UI_NOTE);
    menu_ui_note_in(t, UI_RED);
    look(name, "note");
    menu_ui_note_in("", UI_RED);
    sim_run(8000);                      /* a note's time over, and the page's one before */
    cp_ui_note(t);
    sim_run(100);
    look(name, "page");
}

void sim_cp_texts(const char *shot)
{
    static const struct { int id; const char *name; } plain[] = {
        { STR_CP_NO_FILE, "NO_FILE" },         { STR_CP_CARD_ERROR, "CARD_ERROR" },
        { STR_CP_NO_SITE, "NO_SITE" },         { STR_CP_GPS_OFF, "GPS_OFF" },
        { STR_CP_NO_FIX, "NO_FIX" },           { STR_CP_PICK_BUSY, "PICK_BUSY" },
        { STR_CP_NO_LOCK, "NO_LOCK" },         { STR_CP_UNLOCK_ALL, "UNLOCK_ALL" },
        { STR_CP_UNLOCK_HAND, "UNLOCK_HAND" }, { STR_CP_UNLOCKED, "UNLOCKED" },
        { STR_CP_UNLOCK_MORE, "UNLOCK_MORE" }, { STR_CP_HELD, "HELD" },
        { STR_CP_UNSAVED, "UNSAVED" },         { STR_CP_TRANSMITTING, "TRANSMITTING" },
    };
    static const int parts[][3] = {     /* what one channel can lack at most (cp_tune.c) */
        { STR_CP_N_SHIFT, STR_CP_N_TONE, STR_CP_N_NARROW }, { STR_CP_N_SHIFT, STR_CP_N_DV, 0 },
        { STR_CP_N_SHIFT, STR_CP_N_ROUTE, 0 },              { STR_CP_N_SHIFT, STR_CP_N_RPT, 0 },
    };
    char t[600], p[300], name[32];

    shots = shot;
    printf("cptexts: %s\n", tr(STR_CP_NO_LOCK));         /* the language they are in */
    for (unsigned i = 0; i < sizeof plain / sizeof plain[0]; i++)
        show(plain[i].name, tr_id(plain[i].id));
    snprintf(t, sizeof t, tr(STR_CP_UNLOCK_AGAIN), 444L, 444L, 444L, 460L);
    show("UNLOCK_AGAIN", t);
    snprintf(t, sizeof t, tr(STR_CP_UNLOCK_CH), 444L, 444L);
    show("UNLOCK_CH", t);
    snprintf(t, sizeof t, tr(STR_CP_UNLOCK_OLD), 444L, 444L);
    show("UNLOCK_OLD", t);
    snprintf(t, sizeof t, tr(STR_CP_FULL), TXG_CP_LOCKS);
    show("FULL", t);
    snprintf(t, sizeof t, tr(STR_CP_CANNOT_TUNE), 60000, NAME);
    show("CANNOT_TUNE", t);
    snprintf(t, sizeof t, tr(STR_CP_TUNED), 60000, NAME);
    snprintf(t + strlen(t), sizeof t - strlen(t), "%s", tr(STR_CP_STILL));
    show("TUNED", t);
    for (int k = 0; k < 4; k++) {
        p[0] = 0;
        for (int i = 0; i < 3 && parts[k][i]; i++)
            snprintf(p + strlen(p), sizeof p - strlen(p), "%s%s", i ? ", " : "", tr_id(parts[k][i]));
        snprintf(t, sizeof t, tr(STR_CP_TUNED_RX), 60000, NAME);
        snprintf(t + strlen(t), sizeof t - strlen(t), tr(STR_CP_NOT_SET), p);
        snprintf(name, sizeof name, "TUNED_RX%d", k);
        show(name, t);
        snprintf(t, sizeof t, tr(STR_CP_TUNED_RX_PARTS), 60000, NAME, p);
        snprintf(name, sizeof name, "PARTS%d", k);
        show(name, t);
    }
}
