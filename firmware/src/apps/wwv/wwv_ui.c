/* WWV.BIN's screen: see wwv_ui.h */
#include "wwv_ui.h"
#include "kit_page.h"
#include "kit_radio.h"
#include "kit_time.h"
#include "lang.h"
#include "theme.h"
#include "wwv_rx.h"

#define X        12
#define NOTE_W   456

/* WWV/WWVH standard frequencies, kHz -> Hz. Both stations carry the same
 * time code; 10 MHz is usually the best all-round. Public NIST facts. */
static const uint32_t WWV_HZ[] = { 2500000u, 5000000u, 10000000u, 15000000u, 20000000u, 25000000u };
#define WWV_N ((int)(sizeof WWV_HZ / sizeof WWV_HZ[0]))
#define WWV_DEFAULT 2                   /* 10 MHz */

static struct {
    lv_obj_t *freq, *status, *time, *date, *flags, *info, *note, *hint;
    void (*exit)(void);
    int station;                        /* index into WWV_HZ */
    int tuned;                          /* the radio was tuned at least once */
    uint32_t shown;                     /* the second last drawn (so the clock steps once a second) */
} u;

static const char *freq_name(int i)
{
    switch (i) {
    case 0: return "2.5 MHz";
    case 1: return "5 MHz";
    case 2: return "10 MHz";
    case 3: return "15 MHz";
    case 4: return "20 MHz";
    default: return "25 MHz";
    }
}

/* tune the main receiver to WWV frequency @i in AM and forget the decode;
 * a note if the radio cannot receive it */
static void set_station(int i)
{
    u.station = (i % WWV_N + WWV_N) % WWV_N;
    if (kit_rx_can(KIT_RX_MAIN, WWV_HZ[u.station], KIT_AM) &&
        kit_rx_tune(KIT_RX_MAIN, WWV_HZ[u.station], KIT_AM) == 0)
        u.tuned = 1;
    else
        kit_note_in(lang_str(STR_WWV_CANT_RX), UI_AMBER);
    wwv_rx_reset();
    u.shown = 0xFFFFFFFFu;
}

void wwv_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    u.exit = exit;
    if (u.station <= 0 || u.station >= WWV_N)
        u.station = WWV_DEFAULT;
    u.tuned = 0;
    u.shown = 0xFFFFFFFFu;

    u.freq = ui_text(root, &ui_font_bold_16, UI_FG, "");
    lv_obj_set_pos(u.freq, X, top + 6);
    u.status = ui_text(root, &ui_font_semi_14, UI_DIM, "");
    lv_obj_set_pos(u.status, X, top + 30);
    u.time = ui_text(root, &ui_font_bold_28, UI_CYAN, "--:--:--");
    lv_obj_set_pos(u.time, X, top + 52);
    u.date = ui_text(root, &ui_font_bold_16, UI_FG, "");
    lv_obj_set_pos(u.date, X, top + 92);
    u.flags = ui_text(root, &ui_font_semi_14, UI_FG, "");
    lv_obj_set_pos(u.flags, X, top + 114);
    u.info = ui_text(root, &ui_font_semi_12, UI_DIM, "");
    lv_obj_set_pos(u.info, X, top + 138);
    u.hint = ui_text(root, &ui_font_semi_12, UI_DIM, lang_str(STR_WWV_HINT));
    lv_obj_set_pos(u.hint, X, top + 162);
    u.note = ui_text(root, &ui_font_semi_12, UI_DIM, lang_str(STR_WWV_NOTE));
    lv_obj_set_pos(u.note, X, top + 186);
    lv_obj_set_width(u.note, NOTE_W);
    lv_label_set_long_mode(u.note, LV_LABEL_LONG_WRAP);

    wwv_rx_start(KIT_RX_RATE);
    kit_rx_audio(KIT_RX_MAIN, wwv_rx_sample);    /* the main receiver's AM audio, until closed() */
    set_station(u.station);
}

void wwv_ui_closed(void)
{
    kit_rx_audio(KIT_RX_MAIN, 0);
    wwv_rx_stop();
}

void wwv_ui_dial(int steps)             /* MAIN: fine tune, 100 Hz a step */
{
    struct kit_rx rx;

    if (!kit_rx_get(KIT_RX_MAIN, &rx) && rx.up)
        kit_rx_tune(KIT_RX_MAIN, rx.hz + (uint32_t)(steps * 100), KIT_MODE_KEEP);   /* refused off-band: stays */
}

void wwv_ui_multi(int steps)            /* MULTI: next/previous WWV frequency */
{
    if (steps)
        set_station(u.station + (steps > 0 ? 1 : -1));
}

/* "S9+3 dB" or "no signal" into @t */
static void smeter(char *t, int cap, const struct kit_rx *rx)
{
    if (rx->s_db == KIT_S_NONE)
        lv_snprintf(t, cap, "%s", lang_str(STR_WWV_NO_SIG));
    else
        lv_snprintf(t, cap, "S9%+d dB", rx->s_db);
}

void wwv_ui_update(void)
{
    struct wwv_rx_status s;
    struct kit_rx rx;
    char t[80], sm[24];
    uint32_t now, sec;
    unsigned col;

    now = ticks() / TICKS_PER_MS;
    wwv_rx_pump(now);                    /* drain the audio into the decoder, take the frames */
    wwv_rx_status(&s);
    if (u.tuned)                        /* retry a tune the radio refused at first (not up yet) */
        ;
    else if (!kit_rx_get(KIT_RX_MAIN, &rx) && rx.up)
        set_station(u.station);

    kit_rx_get(KIT_RX_MAIN, &rx);
    smeter(sm, sizeof sm, &rx);
    lv_snprintf(t, sizeof t, "WWV/WWVH %s  %s  %s", freq_name(u.station), kit_mode_name(rx.mode), sm);
    lv_label_set_text(u.freq, t);

    if (!s.running) {
        lv_label_set_text(u.status, lang_str(STR_WWV_OFF));
        col = UI_DIM;
    } else if (s.state & SBX_WWV_SYNCED) {
        lv_snprintf(t, sizeof t, "%s  (%s %u%%)", lang_str(STR_WWV_SYNCED), lang_str(STR_WWV_CONF),
                    s.have ? s.last.confidence : 0);
        lv_label_set_text(u.status, t);
        col = UI_GREEN;
    } else if (s.state & SBX_WWV_LOCKED) {
        lv_label_set_text(u.status, lang_str(STR_WWV_LOCKED));
        col = UI_CYAN;
    } else if (s.state & SBX_WWV_SIGNAL) {
        lv_label_set_text(u.status, lang_str(STR_WWV_SIGNAL));
        col = UI_AMBER;
    } else {
        lv_label_set_text(u.status, lang_str(STR_WWV_SEARCHING));
        col = UI_AMBER;
    }
    lv_obj_set_style_text_color(u.status, ui_c(col), 0);

    /* the time: a live clock run on from the last trusted frame, else the
     * last decoded minute, else nothing yet */
    if (s.live) {
        sec = ((uint32_t)s.last.hour * 3600u + (uint32_t)s.last.minute * 60u + (now - s.ref_ms) / 1000u) % 86400u;
        if (sec != u.shown) {
            u.shown = sec;
            lv_snprintf(t, sizeof t, "%02u:%02u:%02u", sec / 3600u, sec / 60u % 60u, sec % 60u);
            lv_label_set_text(u.time, t);
        }
        lv_obj_set_style_text_color(u.time, ui_c(UI_GREEN), 0);
    } else if (s.have) {
        lv_snprintf(t, sizeof t, "%02u:%02u", s.last.hour, s.last.minute);
        lv_label_set_text(u.time, t);
        lv_obj_set_style_text_color(u.time, ui_c(UI_CYAN), 0);
        u.shown = 0xFFFFFFFFu;
    } else {
        lv_label_set_text(u.time, s.running ? lang_str(STR_WWV_WAITING) : "--:--:--");
        lv_obj_set_style_text_color(u.time, ui_c(UI_DIM), 0);
        u.shown = 0xFFFFFFFFu;
    }

    if (s.have) {
        lv_snprintf(t, sizeof t, "%04u-%02u-%02u  %s %u  %s", s.last.year, s.last.month, s.last.day,
                    lang_str(STR_WWV_DAY), s.last.day_of_year, lang_str(STR_WWV_UTC));
        lv_label_set_text(u.date, t);
        lv_snprintf(t, sizeof t, "%s  %s  %s %c0.%u s", s.last.dst2 ? lang_str(STR_WWV_DST_ON) : lang_str(STR_WWV_DST_STD),
                    s.last.leap_warning ? lang_str(STR_WWV_LEAP) : (s.last.dst1 ? lang_str(STR_WWV_DST_CHANGE) : ""),
                    lang_str(STR_WWV_UT1), s.last.ut1_positive ? '+' : '-', s.last.ut1_dsec);
        lv_label_set_text(u.flags, t);
        lv_snprintf(t, sizeof t, "%s %u  %s %u  %u s", lang_str(STR_WWV_AGREE), s.last.agree,
                    lang_str(STR_WWV_FRAMES), s.frames, (now - s.last_ms) / 1000u);
        lv_label_set_text(u.info, t);
    } else {
        lv_label_set_text(u.date, "");
        lv_label_set_text(u.flags, "");
        lv_snprintf(t, sizeof t, "%s %lu", lang_str(STR_WWV_FRAMES), (unsigned long)s.frames);
        lv_label_set_text(u.info, t);
    }
}
