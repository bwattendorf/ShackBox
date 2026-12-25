/* The simulator as an IC-9700 (docs/SIMULATOR.md, "Another radio"): its
 * bands, its key names and a second receiver, from board/radio_desc.h.
 * Nothing here ran on an IC-9700, and nothing here goes into a program for
 * a radio.
 *
 * ShackBox's screens know one receiver (struct radio_state radio). So the
 * receiver chosen with M/S or OFF is that one, and the other is parked
 * here and shown in a line over the scope's foot. That line is a stand-in
 * for a real two-receiver screen, not a design for one.
 *
 * TRANSMIT does nothing here: the simulator never transmits, and the port
 * has no transmit path. */
#include <stdio.h>
#include <string.h>
#include "FreeRTOS.h"
#include "lib.h"
#include "layout.h"
#include "memory.h"
#include "../board/radio_desc.h"
#include "radio.h"
#include "sim.h"

const struct radio_desc *sim_desc = &radio_desc_ic705;

int sim_is_9700(void)
{
    return sim_desc == &radio_desc_ic9700;
}

struct rx {
    uint32_t hz;
    int mode, on;
};

static struct rx parked;                /* the receiver that is not chosen */
static int chosen = RD_MAIN;            /* which one struct radio_state is */
static int satellite, dualwatch = 1;
static lv_obj_t *strip;

/* the bands as the stand-in for the 705's band records: 2 m as its record
 * 27, 70 cm and 23 cm as 28 (the front end is not simulated) */
int sim_9700_band(uint32_t hz)
{
    if (!radio_desc_receives(sim_desc, hz))
        return -1;
    return hz < 200000000 ? 27 : 28;
}

static int band_index(uint32_t hz)
{
    for (int i = 0; i < sim_desc->n_bands; i++)
        if (hz >= sim_desc->bands[i].lo && hz <= sim_desc->bands[i].hi)
            return i;
    return -1;
}

/* one band cannot be on both receivers (Basic Manual p. 3-4) */
int sim_9700_taken(uint32_t hz)
{
    return parked.on && band_index(hz) == band_index(parked.hz);
}

static struct rx get(int rx)
{
    struct rx r = parked;

    if (rx == chosen) {
        r.hz = radio.hz;
        r.mode = radio.mode;
        r.on = 1;
    }
    return r;
}

/* the receiver a key-up would be on */
static int tx_rx(void)
{
    return radio_desc_tx_rx(sim_desc, satellite);
}

static void name_rx(char *t, size_t size, int rx)
{
    struct rx r = get(rx);
    const char *tx = rx == tx_rx() ? "  TX" : "";

    if (!r.on) {
        snprintf(t, size, "%s off%s", rx == RD_MAIN ? "MAIN" : "SUB", tx);
        return;
    }
    snprintf(t, size, "%s %u.%03u.%02u %s%s", rx == RD_MAIN ? "MAIN" : "SUB", r.hz / 1000000,
             r.hz / 1000 % 1000, r.hz % 1000 / 10, memory_mode_name(r.mode), tx);
}

static void strip_gone(lv_event_t *e)
{
    strip = 0;                          /* the main screen was built again */
}

static void draw(void)
{
    lv_obj_t *f = ui_layout_find("freq");
    char a[60], b[60];

    if (!f)
        return;
    if (!strip) {
        strip = lv_label_create(lv_obj_get_screen(f));
        lv_obj_add_event_cb(strip, strip_gone, LV_EVENT_DELETE, 0);
        lv_obj_set_pos(strip, 0, 221);
        lv_obj_set_size(strip, 480, 18);
        lv_obj_set_style_bg_opa(strip, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(strip, lv_color_hex(0x102840), 0);
        lv_obj_set_style_text_color(strip, lv_color_white(), 0);
        lv_obj_set_style_pad_left(strip, 6, 0);
    }
    name_rx(a, sizeof a, RD_MAIN);
    name_rx(b, sizeof b, RD_SUB);
    /* the chosen one first, marked */
    lv_label_set_text_fmt(strip, "> %s      %s%s", chosen == RD_MAIN ? a : b, chosen == RD_MAIN ? b : a,
                          satellite ? "      SATELLITE" : "");
}

/* choose @rx: what was chosen is parked */
static void choose(int rx)
{
    struct rx now = get(chosen), next = parked;

    if (rx == chosen || !next.on)
        return;
    parked = now;
    chosen = rx;
    radio_set(next.hz, next.mode);
}

/* hold M/S: MAIN's and SUB's frequency and mode change places, the choice
 * stays */
static void swap(void)
{
    struct rx now = get(chosen), next = parked;

    if (!next.on)
        return;
    parked = now;
    radio_set(next.hz, next.mode);
}

/* a key by the name printed on the radio, spaces left out or as "_":
 * 1 done, 0 to the radio's own keys as @key, -1 no such key */
int sim_9700_key(const char *typed, int hold, int *key)
{
    const struct radio_desc_key *k = 0;

    for (int i = 0; !k && i < sim_desc->n_keys; i++) {
        const char *a = sim_desc->keys[i].name, *b = typed;

        while (*a) {
            int x = *a == ' ' ? '_' : *a, y = *b;

            if ((x >= 'a' && x <= 'z' ? x - 32 : x) != (y >= 'a' && y <= 'z' ? y - 32 : y))
                break;
            a++, b++;
        }
        if (!*a && !*b)
            k = &sim_desc->keys[i];
    }
    if (!k)
        return -1;
    if (k->key != KEY_NONE) {
        *key = k->key;
        return 0;
    }
    if (k->rx == RD_MAIN && hold)
        swap();
    else if (k->rx == RD_MAIN)
        choose(RD_MAIN);
    else if (k->rx == RD_SUB && !hold)
        choose(RD_SUB);
    else if (k->rx == RD_SUB) {         /* Dualwatch: MAIN alone, or both */
        if (chosen == RD_SUB)
            choose(RD_MAIN);
        dualwatch = !dualwatch;
        parked.on = dualwatch;
    } else {
        fprintf(stderr, "sim: %s: %s\n", k->name,
                k->keys_tx ? "refused: nothing transmits here" : "no use in ShackBox yet");
    }
    draw();
    return 1;
}

/* "rx": both receivers on stdout; "rx sat on|off": satellite mode, where
 * the uplink is SUB */
int sim_9700_rx(int argc, char **argv)
{
    char a[60], b[60];

    if (sim_desc->receivers < 2)
        return -1;
    if (argc == 3 && !strcmp(argv[1], "sat") && (!strcmp(argv[2], "on") || !strcmp(argv[2], "off")))
        satellite = !strcmp(argv[2], "on");
    else if (argc != 1)
        return -1;
    name_rx(a, sizeof a, RD_MAIN);
    name_rx(b, sizeof b, RD_SUB);
    printf("rx %s | %s | chosen %s\n", a, b, chosen == RD_MAIN ? "MAIN" : "SUB");
    draw();
    return 0;
}

/* where both receivers start: 2 m and 70 cm SSB calling frequencies */
void sim_9700_start(void)
{
    parked = (struct rx){ 432100000, RADIO_USB, 1 };
    radio_set(144200000, RADIO_USB);
    draw();
}

void sim_9700_poll(void)
{
    if (sim_ms % 100 == 0)
        draw();
}
