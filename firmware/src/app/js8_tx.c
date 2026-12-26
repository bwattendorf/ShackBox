/* JS8 transmit: see js8_tx.h */
#include "gen_tx.h"
#include "gps.h"
#include "js8_dict.h"
#include "js8_rx.h"
#include "js8_tx.h"
#include "lib.h"
#include "modes.h"
#include "radio.h"
#include "settings.h"
#include "shackbox_js8.h"
#include "tx_guard.h"

#define START_WINDOW_MS 300             /* a frame starts this late into its window at most */

/* The message, kept by the gui task before each start and read by the voc
 * task once keyed (gen_tx_start publishes the mode after) */
static struct {
    uint8_t busy;                       /* armed for a message, until its last frame is over */
    uint8_t on_air;                     /* a frame asked for, until gen_tx has let go */
    uint8_t sub;                        /* js8_subs index */
    uint8_t frame;                      /* the frame asked for or next */
    volatile uint8_t n;                 /* the voc task: the message's frames, 0 not known */
    volatile uint8_t bad;               /* the library refused it: js8_tx_check, or the voc task */
    volatile uint32_t ask, checked;     /* messages accepted; the last js8_tx_check has made */
    volatile uint8_t fits;              /* .. and that one can be sent */
    int16_t base;                       /* tone 0, audio Hz */
    int16_t why;                        /* the last start's refusal */
    uint32_t hz;                        /* the dial */
    uint8_t radio_mode;
    uint8_t dict;                       /* text through the JSC dictionary: as at the OK */
    int32_t last_slot;                  /* the slot (UTC ms / slot) of the last frame, -1 */
    char call[16], grid[8];
    char text[JS8_TX_TEXT];
    /* the voc task's */
    uint8_t tones[SBX_JS8_SYMBOLS];
    int16_t q15[8];                     /* each tone's carrier value */
    uint32_t sample, total, per_sym;    /* at JS8_TX_RATE */
} t = { .last_slot = -1 };

int js8_tx_fits(int sub_i, int hz)
{
    int top;

    if (sub_i < 0 || sub_i >= JS8_SUBS)
        return -1;
    top = hz + (7 * 12000 + 12000) / js8_subs[sub_i].sym;  /* tone 7 and its width */
    return hz < JS8_TX_LOW_HZ || top > JS8_TX_HIGH_HZ ? -1 : 0;
}

int js8_tx_q15(int sub_i, int base_hz, int tone)
{
    uint32_t sym;
    uint64_t num;

    if (sub_i < 0 || sub_i >= JS8_SUBS || tone < 0 || tone > 7 || base_hz < 0 || base_hz > 3900)
        return -1;
    sym = js8_subs[sub_i].sym;
    /* (base + tone * 12000 / sym) Hz as Q15 of 4000 Hz: * 32768 / 4000 = * 1024 / 125 */
    num = ((uint64_t)base_hz * sym + (uint64_t)tone * 12000u) * 1024u;
    return (int)(num / (125u * sym));
}

/* the message's frames, 13 bytes each; how many, 0 or less refused */
static int make(char *frames, uint8_t *types)
{
    return sbx_js8_frames(t.call, t.grid, "", t.text, js8_subs[t.sub].lib, 0, t.dict ? js8_dict_read : 0, 0,
                          frames, types, JS8_TX_FRAMES);
}

void js8_tx_check(void)
{
    static char frames[JS8_TX_FRAMES * 13];
    static uint8_t types[JS8_TX_FRAMES], tones[SBX_JS8_SYMBOLS];
    uint32_t ask = t.ask;
    int n, ok;

    if (ask == t.checked)
        return;
    __asm__ volatile("" ::: "memory");  /* the message as it was set before it was asked */
    n = make(frames, types);
    ok = n > 0;
    for (int i = 0; i < n; i++)
        ok = ok && sbx_js8_tones(js8_subs[t.sub].lib, &frames[i * 13], types[i], tones) == 0;
    t.fits = (uint8_t)ok;
    t.checked = ask;                    /* another message since: not its answer, made again */
}

/* the voc task, once keyed: the message's frames made again (the same
 * each time), this one's tones from them */
static void start(void)
{
    static char frames[JS8_TX_FRAMES * 13];
    static uint8_t types[JS8_TX_FRAMES];
    const struct js8_sub *s = &js8_subs[t.sub];
    int n = make(frames, types);

    t.sample = t.total = 0;
    t.bad = n <= 0 || t.frame >= n ||
            sbx_js8_tones(s->lib, &frames[t.frame * 13], types[t.frame], t.tones) != 0;
    t.n = (uint8_t)(n > 0 ? n : 0);
    if (t.bad)
        return;
    for (int k = 0; k < 8; k++)
        t.q15[k] = (int16_t)js8_tx_q15(t.sub, t.base, k);
    t.per_sym = (uint32_t)s->sym * (JS8_TX_RATE / 12000);
    t.total = t.per_sym * SBX_JS8_SYMBOLS;
}

static void stop(void)
{
    t.total = 0;
}

static int freq(int16_t mic, int16_t *out)
{
    int k = 0;

    (void)mic;
    for (; k < LINK_TX_PER && t.sample < t.total; k++, t.sample++)
        out[k] = t.q15[t.tones[t.sample / t.per_sym] & 7];
    for (int j = k; j < LINK_TX_PER; j++)
        out[j] = 0;                     /* the end: the carrier at the dial's offset 0 */
    return k == LINK_TX_PER;
}

static const struct gen_tx_mode js8_mode = {
    .name    = "JS8",
    .kind    = GEN_TX_JS8,
    .src     = TXG_SRC_JS8,
    .carrier = GEN_TX_FREQ,
    .modes   = 1u << RADIO_USB,
    .ask_s   = JS8_TX_ASK_S,
    .start   = start,
    .stop    = stop,
    .freq    = freq,
};

/* our call and grid: the settings', the grid the GPS's when it has a fix */
static int me(char *call, char *grid)
{
    struct settings s;
    char g[8];

    settings_get(&s);
    memcpy(call, s.ft8_call, sizeof s.ft8_call < 16 ? sizeof s.ft8_call : 16);
    call[15] = 0;
    gps_grid(g);
    memcpy(grid, g[0] ? g : s.ft8_grid, 4);
    grid[4] = 0;
    return call[0] && strlen(grid) == 4 ? 0 : -1;
}

static void end(void)
{
    t.busy = 0;
    t.on_air = 0;
    gen_tx_disarm(GEN_TX_JS8);          /* one OK, one message */
}

int js8_tx_send(const char *text, int sub_i, int base_hz, uint32_t hz, int radio_mode)
{
    int n, why;

    if (!tx_guard_enabled())
        return TXG_TX_OFF;              /* the master switch first */
    js8_tx_poll();                      /* the last message over (the page may have been closed) */
    if (radio_mode != RADIO_USB)
        return TXG_NO_MODE;
    if (hz >= JS8_TX_HF_TOP)
        return TXG_OUT_OF_BAND;
    n = text ? (int)strlen(text) : 0;
    if (n == 0 || n >= JS8_TX_TEXT || js8_tx_fits(sub_i, base_hz))
        return TXG_LOCKED;
    for (int i = 0; i < n; i++)
        if (text[i] < ' ' || text[i] > '~')
            return TXG_LOCKED;
    if (t.busy || gen_tx_now() || radio_tx.on)
        return GEN_TX_BUSY;             /* arming now would stop another mode's transmission */
    if (js8_utc_ms() < 0)
        return GEN_TX_NOT_READY;        /* no slots without the time */
    why = gen_tx_check(&js8_mode, hz, radio_mode);  /* the rest of the refusals before arming */
    if (why != TXG_OK)
        return why;
    if (me(t.call, t.grid))
        return TXG_LOCKED;              /* no call or grid set */
    why = gen_tx_arm(GEN_TX_JS8);
    if (why != TXG_OK)
        return why;
    for (int i = 0; i <= n; i++)
        t.text[i] = text[i] >= 'a' && text[i] <= 'z' ? (char)(text[i] - 32) : text[i];
    t.sub = (uint8_t)sub_i;
    t.base = (int16_t)base_hz;
    t.hz = hz;
    t.radio_mode = (uint8_t)radio_mode;
    t.dict = (uint8_t)js8_dict_ready();
    t.frame = 0;
    t.n = 0;
    t.bad = 0;
    t.why = TXG_OK;
    t.last_slot = -1;
    __asm__ volatile("" ::: "memory");  /* all set before js8_tx_check sees it */
    t.ask++;
    t.busy = 1;
    return TXG_OK;
}

void js8_tx_poll(void)
{
    const struct js8_sub *s;
    int32_t utc, slot_ms, into, slot;
    int why;

    if (!t.busy)
        return;
    if (!gen_tx_armed(GEN_TX_JS8)) {    /* STOP, Transmit OFF, a lock: over */
        end();
        return;
    }
    if (t.on_air) {
        if (gen_tx_now() == &js8_mode)
            return;                     /* this frame still on the air */
        t.on_air = 0;
        if (t.bad || t.n == 0 || ++t.frame >= t.n) {
            end();
            return;
        }
    }
    s = &js8_subs[t.sub];
    utc = js8_utc_ms();
    if (utc < 0) {
        t.why = GEN_TX_NOT_READY;
        end();
        return;
    }
    if (t.checked != t.ask)
        return;                         /* not made yet (js8_task): this slot goes by */
    if (!t.fits) {                      /* it cannot be sent: over, nothing asked, nothing keyed */
        t.bad = 1;
        end();
        return;
    }
    slot_ms = (int32_t)s->slot_s * 1000;
    into = utc % slot_ms;
    slot = utc / slot_ms;
    if (slot == t.last_slot || into < s->start_ms || into >= s->start_ms + START_WINDOW_MS)
        return;                         /* not this slot's start */
    t.last_slot = slot;
    why = gen_tx_start(&js8_mode, t.hz, t.radio_mode);
    t.why = (int16_t)why;
    if (why != TXG_OK) {
        end();                          /* refused (the guard's limits, busy): the message ends */
        return;
    }
    t.on_air = 1;
}

void js8_tx_stop(void)
{
    if (t.busy)
        gen_tx_disarm(GEN_TX_JS8);      /* gen_tx ends it at its next poll; js8_tx_poll ends the message */
}

int js8_tx_busy(void)
{
    return t.busy;
}

int js8_tx_frame(void)
{
    return t.frame;
}

int js8_tx_frames(void)
{
    return t.n;
}

int js8_tx_refused(void)
{
    return t.bad;
}

int js8_tx_last_why(void)
{
    return t.why;
}

int js8_tx_locked(void)
{
    return gen_tx_locked(GEN_TX_JS8);
}

int js8_tx_near(void)
{
    return t.busy || gen_tx_now() || radio_tx.on;
}
