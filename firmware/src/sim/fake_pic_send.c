/* MENU > DV > PICTURE's SEND without a transmitter: "dvpic on" in a script puts
 * this in app/dv_send.c's place for the page (sim.mk names it for pic.c and
 * pic_ui.c alone). The picture's frames are made as on the radio, 50 a
 * second, and thrown away; tx_guard is neither asked nor told anything.
 * "dvpic off": app/dv_send.c itself answers, so SEND is refused as on a
 * radio with Transmit OFF. */
#include <stdint.h>
#include "lib.h"
#include "log.h"
#include "FreeRTOS.h"
#include "task.h"
#include "radio.h"
#include "settings.h"
#include "tx_guard.h"
#include "dv_send.h"
#include "picfile.h"
#include "sim.h"

static struct {
    int open, on, talk;
    uint32_t t0;
    uint32_t hz, ms;                    /* its frames taken up to here */
    struct pic_tx tx;
} fp;

void sim_dvpic_talk(int on)
{
    fp.talk = on;
}

int sim_pic_talking(int *left_s)
{
    uint32_t s = ((uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS - fp.t0) / 1000;

    if (!fp.open)
        return dv_send_talking(left_s);
    if (left_s)
        *left_s = s < 178 ? (int)(178 - s) : 0;
    return fp.on && fp.talk;
}

void sim_dvpic(int on)
{
    struct settings s;

    settings_get(&s);
    if (on && !s.my_call[0]) {
        format(s.my_call, sizeof s.my_call, "Q0ME");
        s.dv_call_own = 1;              /* not SET > My Station's */
        settings_set(&s);
    }
    fp.open = on;
}

static void over(void)
{
    LOGI("made-up picture: %s", fp.tx.done ? "sent" : "stopped");
    fp.on = 0;
    radio_tx.on = 0;
}

void sim_dvpic_poll(void)
{
    static const uint8_t quiet[9];
    uint32_t now = (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
    uint8_t f[12];

    if (fp.on && radio.hz != fp.hz)
        over();
    for (; fp.on && now - fp.ms >= 20; fp.ms += 20) {
        fp.tx.talk = fp.talk;
        pic_tx_frame(&fp.tx, quiet, f);
        if (fp.tx.done && !fp.talk)
            over();
    }
}

int sim_pic_start(const uint8_t *p, uint32_t n)
{
    if (!fp.open)
        return dv_send_pic_start(p, n);
    if (radio.mode != RADIO_DV)
        return TXG_LOCKED;
    pic_tx_begin(&fp.tx, p, n);
    fp.ms = fp.t0 = (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
    fp.hz = radio.hz;
    fp.on = 1;
    radio_tx.on = 1;                    /* the status bar's TX */
    LOGI("made-up picture: %u bytes", (unsigned)n);
    return TXG_OK;
}

int sim_pic_busy(void)
{
    return fp.on ? DVS_PIC : dv_send_busy();
}

uint32_t sim_pic_at(int *all)
{
    if (!fp.open)
        return dv_send_pic_at(all);
    if (all)
        *all = fp.tx.done;
    return fp.tx.at;
}

void sim_pic_stop(void)
{
    if (fp.on)
        over();
    else
        dv_send_stop();
}

/* "swrtrip": what app/tx_box_ui.c alone is told (sim.mk) */
static int tripped;

void sim_swrtrip(void)
{
    tripped = 1;
}

int sim_guard_latched(void)
{
    return tripped ? TXG_HIGH_SWR : TXG_OK;
}

int sim_guard_clear(void)
{
    tripped = 0;
    return 0;
}
