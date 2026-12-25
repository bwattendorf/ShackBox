/* The script's "cptexts" (sim.h): every message of the code plug's
 * (docs/CODEPLUG.md), as long as the radio makes it, where it is shown: in
 * a note's box over any page (menu_ui_note_in) and under the CODE PLUG
 * page's list. The names in them are made up, as wide as a code plug's can
 * be. Each prints "page cp:NAME:note" or "page cp:NAME:page", then fit's
 * lines (fit.c), as a script's "echo page" and "fit" do. And its
 * "cpch N": a made-up channel picked, as a touch on it in the list would. */
#include <stdio.h>
#include "lvgl.h"
#include "cp_tune.h"
#include "cp_ui.h"
#include "lang.h"
#include "menu_ui.h"
#include "radio.h"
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
        { STR_CP_TRANSMITTING, "TRANSMITTING" },
    };
    static const int parts[][3] = {     /* what one channel can lack at most (cp_tune.c) */
        { STR_CP_N_SHIFT, STR_CP_N_TONE, STR_CP_N_NARROW }, { STR_CP_N_SHIFT, STR_CP_N_DV, 0 },
        { STR_CP_N_SHIFT, STR_CP_N_ROUTE, 0 },              { STR_CP_N_SHIFT, STR_CP_N_RPT, 0 },
    };
    char t[600], p[300], name[32];

    shots = shot;
    printf("cptexts: %s\n", tr(STR_CP_NOTE));            /* the language they are in */
    for (unsigned i = 0; i < sizeof plain / sizeof plain[0]; i++)
        show(plain[i].name, tr_id(plain[i].id));
    /* a key-up refused on a channel (tx_guard.h): the note, over any page */
    for (int why = TXG_CP_RX_ONLY; why <= TXG_CP_TELL; why++) {
        snprintf(t, sizeof t, "TX refused: %s", tx_guard_why_text(why));
        snprintf(name, sizeof name, "REFUSED%d", why - TXG_CP_RX_ONLY);
        show(name, t);
    }
    snprintf(t, sizeof t, tr(STR_CP_LOST), 60000);
    show("LOST", t);
    snprintf(t, sizeof t, tr(STR_CP_CANNOT_TUNE), 60000, NAME);
    show("CANNOT_TUNE", t);
    snprintf(t, sizeof t, tr(STR_CP_TUNED), 60000, NAME);
    show("TUNED", t);
    snprintf(t + strlen(t), sizeof t - strlen(t), "%s", tr(STR_CP_RULE_CC));
    show("TUNED_CC", t);
    snprintf(t, sizeof t, tr(STR_CP_TUNED), 60000, NAME);
    snprintf(t + strlen(t), sizeof t - strlen(t), "%s", tr(STR_CP_RULE_FREE));
    show("TUNED_FREE", t);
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

int sim_cp_channel(int n)
{
    struct sbx_cp_channel c = { .ch = 60000, .mode = RADIO_FM, .rx_hz = 146940000, .tx_hz = 146340000,
                                .tx_sq_kind = SBX_CP_SQ_TONE, .tx_sq_value = 1000 };

    snprintf(c.name, sizeof c.name, "%s", NAME);
    if (n == 2)                         /* receive only */
        c.rx_hz = 146580000, c.tx_hz = 0, c.flags = SBX_CP_FLAG_TX_OFF;
    if (n == 3)                         /* a transmit rule */
        c.rx_hz = c.tx_hz = 446000000, c.tx_rule = SBX_CP_RULE_FREE;
    return n < 1 || n > 3 || cp_tune(&c, 0) ? -1 : 0;
}
