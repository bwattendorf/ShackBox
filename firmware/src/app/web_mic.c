/* The web page's microphone: see web_mic.h.
 *
 * A thin, safe wrapper over shackbox-modes' web microphone
 * (shackbox_webmic.h). It only buffers; it never keys. The transmit
 * checks and the key-up live in the web PTT (app/web_ptt.c) exactly as
 * for the radio microphone; this module adds nothing to that path. */
#define LOG_TAG "webmic"
#include "log.h"
#include "web_mic.h"

/* packets accepted and refused since web_mic_init (for the status line) */
static uint32_t accepted, refused;
/* a lost-session/forgery is worth a log line, but at most now and then so
 * a flood of bad packets cannot flood the log */
static uint32_t last_refuse_log;

void web_mic_init(void)
{
    /* the defaults: gain 1.0, 100 ms prefill, 300 ms gap (audio that
     * stops ends the over well before the web PTT heartbeat), the 2-minute
     * ceiling (clamped inside; it cannot be raised). An over in progress
     * ends. */
    sbx_webmic_init(256, 100, 300, 120000);
    accepted = refused = 0;
    last_refuse_log = 0;
}

int web_mic_push(uint32_t now_ms, const uint8_t *pkt, uint32_t len)
{
    int r;

    if (!pkt)
        return -8;
    r = sbx_webmic_push(now_ms, pkt, len);
    if (r >= 0) {
        accepted++;
    } else {
        refused++;
        /* -5 forged, -4 no session: a sign of a wrong page or tampering.
         * Log at most once a second, never the audio or the signature. */
        if ((r == -5 || r == -4) && now_ms - last_refuse_log >= 1000) {
            last_refuse_log = now_ms;
            LOGW("mic packet refused (%d): not the logged-in session", r);
        }
    }
    return r;
}

int web_mic_pull(uint32_t now_ms, int16_t *out, int n)
{
    if (!out || n <= 0)
        return 0;
    return sbx_webmic_pull(now_ms, out, (uint32_t)n);
}

int web_mic_state(void)
{
    return sbx_webmic_state();
}

void web_mic_level(uint32_t *peak, uint32_t *clipped)
{
    sbx_webmic_level(peak, clipped);
}

void web_mic_counters(uint32_t *acc, uint32_t *ref)
{
    if (acc)
        *acc = accepted;
    if (ref)
        *ref = refused;
}
