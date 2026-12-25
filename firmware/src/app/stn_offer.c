/* The station of a callsign being typed: see stn_offer.h */
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "entry.h"
#include "stn_card.h"
#include "stn_offer.h"
#include "stn_text.h"

#define STILL_MS 400                    /* left alone this long: looked up */

static struct {
    char call[STN_CALL];                /* the call to look up, "" none */
    uint32_t at;                        /* ms when it was typed */
    int entry;                          /* the entry popup it was typed in (ui_entry_now) */
    int known;                          /* the answer is in text */
    char text[40];
} o;

static uint32_t now_ms(void)
{
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

void stn_offer_call(const char *call)
{
    char c[STN_CALL] = "";

    if (stn_norm(call, c) || strlen(c) < 3) {
        o.call[0] = 0;
        ui_entry_offer("");
        return;
    }
    if (strcmp(c, o.call)) {
        memcpy(o.call, c, sizeof c);
        o.at = now_ms();
        o.known = 0;
        o.text[0] = 0;
    }
    o.entry = ui_entry_now();
    ui_entry_offer(o.known ? o.text : "");
}

void stn_offer_poll(void)
{
    struct stn_q q;
    struct stn_info i;

    if (!o.call[0] || o.known || now_ms() - o.at < STILL_MS)
        return;
    if (o.entry != ui_entry_now()) {    /* it closed: the one open now is not the call's */
        o.call[0] = 0;
        return;
    }
    memset(&q, 0, sizeof q);
    memcpy(q.call, o.call, sizeof o.call);
    if (!stn_ask(&q, 0, &i))
        return;
    stn_offer(&i, o.text, sizeof o.text);
    o.known = 1;
    ui_entry_offer(o.text);
}
