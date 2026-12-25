/* app/stn_offer.c: the name and state offered while a callsign is typed.
 * Nothing is asked while typing goes on, only once the call has been left
 * alone; the keyboard is asked again when the answer comes, once; another
 * call never shows the last one's name; the typed text is never written; an
 * answer that comes when the call's entry has closed is shown nowhere. */
#include "host.h"
#include <string.h>
#include "FreeRTOS.h"
#include "../app/stn_offer.h"
#include "../app/stn_text.h"
#include "../app/stn_card.h"

extern uint32_t host_rtos_ticks;
#define clock_ms host_rtos_ticks
static int asks, whole;
static char asked[STN_CALL];

static char offered[64];
static int entry;                       /* the entry popup open, a new number each; 0 none */
void ui_entry_offer(const char *who) { strcpy(offered, who); }
int ui_entry_now(void) { return entry; }

int stn_ask(const struct stn_q *q, int logs, struct stn_info *out)
{
    asks++;
    CHECK_EQ(logs, 0);
    memcpy(asked, q->call, sizeof asked);
    memset(out, 0, sizeof *out);
    if (whole && !strcmp(q->call, "K1ABC")) {
        memcpy(out->name, "Test", 5);
        memcpy(out->state, "CT", 3);
    }
    return whole;
}

int main(void)
{
    char typed[16] = "K1ABC";

    clock_ms = 5000;
    entry = 1;
    stn_offer_call("K");
    clock_ms += 1000;
    stn_offer_poll();
    stn_offer_call("K1");
    clock_ms += 1000;
    stn_offer_poll();
    CHECK_EQ(asks, 0);                  /* not a call yet */
    for (int n = 3; n <= 5; n++) {      /* K1A, K1AB, K1ABC, 100 ms apart */
        char part[16];

        memcpy(part, typed, 16);
        part[n] = 0;
        stn_offer_call(part);
        clock_ms += 100;
        stn_offer_poll();
    }
    CHECK_EQ(asks, 0);                  /* still typing: nothing asked */
    clock_ms += 400;
    stn_offer_poll();
    CHECK_EQ(asks, 1);
    CHECK_STR(asked, "K1ABC");
    CHECK_STR(offered, "");             /* the card is still being read */
    whole = 1;
    stn_offer_poll();
    CHECK_STR(offered, "Test, CT");
    CHECK_STR(typed, "K1ABC");
    offered[0] = 0;
    stn_offer_call(typed);              /* the keyboard shown again: at once */
    CHECK_STR(offered, "Test, CT");
    clock_ms += 5000;
    stn_offer_poll();
    CHECK_EQ(asks, 2);                  /* answered: not asked again and again */
    stn_offer_call("K1ABD");
    CHECK_STR(offered, "");             /* another call: not the last one's name */
    clock_ms += 500;
    stn_offer_poll();
    CHECK_EQ(asks, 3);
    CHECK_STR(offered, "");             /* nothing known of it */
    stn_offer_call(typed);
    stn_offer_call("");
    CHECK_STR(offered, "");             /* rubbed out */
    clock_ms += 500;
    stn_offer_poll();
    CHECK_EQ(asks, 3);

    /* the call typed and ENT at once, then the log's NOTE field opened
     * (EMERGENCY): the answer, late, is not shown beside the note */
    whole = 0;
    entry = 2;
    stn_offer_call("K1AB");
    stn_offer_call("K1ABC");
    clock_ms += 500;
    stn_offer_poll();                   /* asked, the card still being read */
    CHECK_EQ(asks, 4);
    strcpy(offered, "(note)");
    entry = 3;
    whole = 1;
    stn_offer_poll();
    CHECK_STR(offered, "(note)");
    clock_ms += 5000;
    stn_offer_poll();
    CHECK_STR(offered, "(note)");
    /* closed, and none open: nothing asked any more */
    entry = 4;
    stn_offer_call("K1ABD");
    entry = 0;
    clock_ms += 500;
    stn_offer_poll();
    CHECK_EQ(asks, 4);
    /* the next contact's call: offered again, the same one too */
    entry = 5;
    stn_offer_call("K1ABC");
    clock_ms += 500;
    stn_offer_poll();
    CHECK_STR(offered, "Test, CT");
    return check_done("test_stn_offer");
}
