/* The base of a ShackBox app (app_kit.h, docs/APPS.md): main(), the fixed
 * tasks, the radio started as ShackBox starts it, the way back. */
#define LOG_TAG "app"
#include "mod_in.h"
#include "nwp_note.h"
#include "ontime.h"
#include "FreeRTOS.h"
#include "task.h"
#include "app_kit.h"
#include "kit_batt.h"
#include "kit_keys.h"
#include "kit_knob.h"
#include "cp_kit.h"
#include "board.h"
#include "boot_gap.h"
#include "charge_off.h"
#include "charger.h"
#include "dials.h"
#include "dsp.h"
#include "dsp_files.h"
#include "duplex.h"
#include "fpga_choice.h"
#include "fpga_start.h"
#include "gen_tx.h"
#include "handover.h"
#include "heap.h"
#include "irq.h"
#include "kit_launch.h"
#include "kit_station.h"
#include "kit_radio.h"
#include "kit_ui.h"
#include "lcd.h"
#include "lib.h"
#include "log.h"
#include "log_card.h"
#include "lv_port.h"
#include "power.h"
#include "play_tx.h"
#include "radio.h"
#include "radio_region.h"
#include "remote.h"
#include "remote_task.h"
#include "scope_rx.h"
#include "settings.h"
#include "stage_mem.h"
#include "tone_sql.h"
#include "tx_enable.h"
#include "tx_guard.h"
#include "tx_leave.h"
#include "ui_inject.h"
#include "txfreq.h"
#include "usb.h"
#include "watchdog.h"

#define KIT_COMMANDS 24                 /* the app's console commands at most, ours besides */

/* ------------------------------------------------------------- the heap */

/* FreeRTOS's heap: the tasks' stacks and the little the drivers take; an
 * app's megabytes come from app_kit_spans, not from here */
#ifndef APP_KIT_HEAP
#define APP_KIT_HEAP (160 * 1024)
#endif
#ifndef APP_KIT_GUI_STACK
#define APP_KIT_GUI_STACK 4096          /* words: the screen's task */
#endif
static uint8_t rtos_heap[APP_KIT_HEAP] __attribute__((aligned(8)));

void heap_start(void)
{
    HeapRegion_t parts[2] = { { rtos_heap, sizeof rtos_heap }, { 0, 0 } };

    vPortDefineHeapRegions(parts);
}

size_t heap_total(void)
{
    return sizeof rtos_heap;
}

size_t heap_in_gap(void)
{
    return 0;
}

/* app.ld: past the program, below BOOT.BIN; APP.BIN's .highram; the end
 * of BOOT.BIN's megabyte */
extern uint8_t __kit_free_start[], __kit_free_end[], __kit_high_start[], __kit_high_end[];
static uint8_t gap[RAM_FB - 0x20750000u] __attribute__((section(".bootgap"), aligned(8)));
/* the staging area's cached part (lib/mmu.c: its first part shares the
 * frame buffer's uncached megabyte): APP.BIN's .stagemem when it runs
 * (include/stage_mem.h), free while an app runs in its place */
#define STAGE_CACHED     STAGE_MEM_START
static int spans_given;

void app_kit_waiting(void)
{
    watchdog_feed();
}

int app_kit_spans(struct app_kit_span *out, int max)
{
    uint32_t end;
    const char *why;
    int n = 0;

    if (spans_given || max < 1)
        return 0;
    spans_given = 1;
    out[n].at = __kit_free_start;
    out[n].len = (uint32_t)(__kit_free_end - __kit_free_start);
    out[n++].what = "below BOOT.BIN";
    if (n < max) {
        remote_stage_lent = 1;          /* put, get and load refused from now on (remote.h) */
        out[n].at = (uint8_t *)STAGE_CACHED;
        out[n].len = RAM_TRAMP - STAGE_CACHED;
        out[n++].what = "BOOT.BIN's staging area";
    }
    if (n < max && boot_gap_usable((const uint32_t *)RAM_BOOT, (uint32_t)gap, (uint32_t)gap + sizeof gap,
                                   &end, &why)) {
        out[n].at = gap;
        out[n].len = sizeof gap;
        out[n++].what = "after BOOT.BIN";
    } else if (n < max) {
        LOGW("the %lu bytes after BOOT.BIN not lent: %s", (unsigned long)sizeof gap, why);
    }
    if (n < max) {
        out[n].at = __kit_high_start;
        out[n].len = (uint32_t)(__kit_high_end - __kit_high_start);
        out[n++].what = "APP.BIN's high RAM";
    }
    return n;
}

/* ------------------------------------------------------------ the state */

static volatile int radio_state;        /* app_kit_radio_up */
static volatile int exit_asked;
static volatile int exiting;            /* asked for, and not (yet) failed */
static volatile uint32_t last_input_ms;

static uint32_t now_ms(void)
{
    return (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
}

void app_kit_exit(void)
{
    exiting = 1;
    exit_asked = 1;
}

int app_kit_exiting(void)
{
    return exiting;
}

int app_kit_radio_up(void)
{
    return radio_state;
}

uint32_t app_kit_now_ms(void)
{
    return last_input_ms;
}

/* ------------------------------------------------------------------ gui */

static volatile int batt_off;           /* the battery nearly empty (kit_batt.h): power_task switches off */

static volatile int mod_usb;            /* MOD Input is at USB: said once (#280) */

/* a note over the app's screen for 8 s, plain LVGL as kit_knob_box.c */
static void screen_note(const char *text)
{
    lv_obj_t *l = lv_label_create(lv_layer_top());

    lv_label_set_text(l, text);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(l, LV_HOR_RES - 40);
    lv_obj_set_style_text_color(l, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_bg_color(l, lv_color_hex(0x5A1814), 0);
    lv_obj_set_style_bg_opa(l, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(l, 6, 0);
    lv_obj_align(l, LV_ALIGN_BOTTOM_MID, 0, -40);
    lv_obj_delete_delayed(l, 8000);
}

static void gui_task(void *arg)
{
    TickType_t last = xTaskGetTickCount();
    struct input_event e;
    int charger_tenths = 0;             /* towards once a second */

    lv_port_init();
    lv_obj_set_style_bg_color(lv_screen_active(), lv_color_hex(0x10141C), 0);
    if (app_def.shell)
        app_def.shell->first(lv_screen_active());
    else if (app_def.gui_build)
        app_def.gui_build(lv_screen_active());
    lv_refr_now(0);                     /* the first frame in place, then light */
    lcd_on((const void *)FB);
    lcd_auto_backlight(1);
    input_dials_drop();                 /* as app/main.c: the encoders settling, nobody's */
    for (;;) {
        for (;;) {                      /* the panel's, then the console's "ui" (kit_ui.h) */
            int hand = input_get(&e);

            if (hand && !e.from_start)  /* (a key stuck since the start is none) */
                tx_guard_operator();    /* a hand on the radio (tx_guard.h): not the console's */
            if (!hand && !ui_inject_get(&e))
                break;
            last_input_ms = now_ms();
            if (e.type == INPUT_TOUCH)
                lv_port_touch(e.id != TOUCH_UP, e.x, e.y);
            if (app_def.station && app_def.station->input(&e))
                ;                       /* EXIT closed the station page, not the app's */
            else if (app_def.shell)
                app_def.shell->input(&e);
            else if (!app_def.input || !app_def.input(&e)) {
                if (!kit_knob_input(&e, &kit_knob_plain) && kit_key_leaves(&e, 0))
                    app_kit_exit();
            }
        }
        if (app_def.shell)
            app_def.shell->pass();
        lv_timer_handler();
        if (xTaskGetTickCount() - last >= pdMS_TO_TICKS(100)) {
            last += pdMS_TO_TICKS(100);
            lcd_auto_backlight(0);      /* the light sensor, as BOOT.BIN */
            radio_sub_apply();          /* the sub-CPU's part of tuning */
            radio_region_poll(now_ms());    /* E or J, once the sub-CPU has reported */
            if (++charger_tenths % 10 == 0) {   /* once a second, as app/main.c: the battery on the status bar */
                uint8_t off = 0;

                SETTINGS_FIELD(charge_off, &off);   /* one byte, no 960-byte struct on the gui stack */
                charger.enabled = !off;         /* charging while on, as SET says */
                charger.transmitting = radio_tx.on;
                charger_poll();         /* the source, the charger's limits, the CHARGE LED */
                {   /* the battery: said when low, switched off before it browns out, as app/main.c */
                    const char *say = 0;

                    if (kit_batt_second(radio_vd_mv, radio_tx.on, &say))
                        batt_off = 1;
                    if (say)
                        screen_note(say);
                    else if (mod_usb) {
                        mod_usb = 0;
                        screen_note("MOD Input is at USB, but inside an app the PTT sends the microphone");
                    }
                }
            }
            if (app_def.gui_tick)
                app_def.gui_tick();
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

/* ---------------------------------------------------------------- power */

/* drivers/gps.h's, in an app that has the GNSS receiver (MAP, HAMCLOCK, JS8,
 * NETS, WEAK, a kit_page app); not there in the others */
void gps_off_wait(uint32_t ms) __attribute__((weak));

void app_switch_off(void)
{
    tx_leave_for_good();                /* the transmitter off first, and no key-up from here on */
    /* the GNSS receiver, started again by this app: stopped and saved, as
     * ShackBox's own switch-off does and stock's. Left positioning, it goes
     * on for as long as the radio is off, from the battery (#243) */
    if (gps_off_wait)
        gps_off_wait(6000);
    if (app_def.switching_off)
        app_def.switching_off();
    vTaskSuspendAll();                  /* nobody else draws or touches USB now */
    radio_tx_force_off(0);              /* and nobody watches the transmitter any more: before the card's work */
    watchdog_stop();
    /* the Wi-Fi module: joined for ShackBox by the program before (an app
     * without Wi-Fi), or this app's own and not stopped in its 3 s: off for
     * sure, or it stays on the network from the battery all night (#243) */
    if (nwp_off_now())
        LOGI("the Wi-Fi module was still running: switched off now");
    if (!remote_busy()) {
        log_write(LOG_INFO, "power", "switching off: battery %d mV (AN7 %d mV), %d %%", charger.vbat_mv, radio_vd_mv,
                  charger_percent());
        log_card_save_all(2000);
    }
    for (int i = 0; i < LCD_W * LCD_H; i++)
        FB[i] = 0;
    usb_stop();
    charge_off_run();                   /* as app/main.c: off, or charging on USB or DC */
}

/* the knobs as the app leaves them, to the settings ShackBox starts from:
 * AF GAIN, RF GAIN and SQL, as its own loop keeps them (app/main.c). The
 * station is not: that is the hand-over's (keep_tune) */
static int keep_knobs(struct settings *s, void *arg)
{
    const struct kit_rx *r = arg;

    if (s->af == r->volume && s->rf == r->rf_gain && s->sql == r->sql)
        return 0;
    if (!s->rx_saved)
        return 0;                       /* nothing of ShackBox's saved yet: its defaults left */
    s->af = (uint8_t)r->volume;
    s->rf = (uint8_t)r->rf_gain;
    s->sql = (uint8_t)r->sql;
    return 1;
}

/* "boot", "restart", going back: the app's work stopped first */
void app_leaving(void)
{
    watchdog_feed();                    /* rtos/remote_task.c leaving(): after each step */
    if (app_def.leaving)
        app_def.leaving();
    watchdog_feed();
    if (app_def.keep_tune) {
        struct kit_rx r;

        if (!kit_rx_get(KIT_RX_MAIN, &r) && r.up)
            kit_out_tuned(KIT_RX_MAIN, r.hz, r.mode);
    }
    log_card_save_all(2000);            /* the log's last lines (log_card.h) */
    kit_launch_finalize();              /* the logged contacts' ages (kit_launch.h) */
}

static void power_task(void *arg)
{
    TickType_t held = 0;

    while (power_key())                 /* still held from the press that started ShackBox */
        vTaskDelay(pdMS_TO_TICKS(20));
    for (;;) {
        vTaskDelay(1);                  /* 1 ms: the encoders' every step */
        dials_sample();
        if (!power_key())
            held = 0;
        else if (!held)
            held = xTaskGetTickCount();
        else if (xTaskGetTickCount() - held >= pdMS_TO_TICKS(1000))
            app_switch_off();
        if (batt_off)                   /* the battery nearly empty: as the key */
            app_switch_off();
    }
}

/* ------------------------------------------------------------------ dsp */

static volatile int fpga_choice_now;
/* ShackBox's Transmit and TX on Test FPGA at the hand-over (tx_enable.h
 * TX_CARRY_*), taken once by card_ready; 0 after a power-on */
static volatile int tx_carried;

/* the FPGA and the DSP as ShackBox starts them (app/main.c dsp_task), then
 * the radio where ShackBox left it */
#define KIT_DSP_STACK 1536      /* words: 2832 bytes deep (tools/stack_depth.py) */
static void dsp_task(void *arg)
{
    const struct dsp_image *fpga, *prog;
    struct settings s;
    int e;

    portTASK_USES_FLOATING_POINT();     /* gen_tx_poll runs the modes' callbacks here, as in
                                           ShackBox's dsp_task: the library is hard-float */
    dsp_files_wait(5000, &fpga, &prog);
    settings_get(&s);
    if (s.ref_trim)
        radio_ref_trim(s.ref_trim - 1);
    {
        const char *note;

        e = fpga_start(fpga_choice_now, fpga, prog, tx_carried, &note);     /* as ShackBox (fpga_start.h) */
    }
    if (e != DSP_OK) {
        LOGE("the DSP did not start: %s", dsp_error(e));
        radio_state = -1;
        for (;;)
            vTaskDelay(portMAX_DELAY);
    }
    radio_init();
    radio_volume(s.rx_saved ? s.af : 0x36);
    tone_cfg_load(&radio_tone, s.tone_mode, s.tone_ctcss, s.tone_dcs, s.tone_dcs_inv);    /* FM's tone too */
    radio_tx_power = s.multi_saved ? s.rf_power : 100;
    if (s.rx_saved) {
        radio.rf_gain = s.rf;
        radio_sql(s.sql);
    }
    {
        const struct launch_in *in = kit_launch();
        uint32_t hz = s.hz && radio_can_tune(s.hz) ? s.hz : 14105000u;
        int mode = s.mode && radio_mode_ok(s.mode - 1, hz) ? s.mode - 1 : RADIO_USB;

        /* where ShackBox was, or where it said for the main receiver (this
           radio's one: another's is left out). Receive tuning only */
        if (in->has_tune && in->tune.rx == 0 && radio_can_tune(in->tune.hz)) {
            hz = in->tune.hz;
            if (in->tune.mode)
                mode = in->tune.mode - 1;
            if (!radio_mode_ok(mode, hz))
                mode = hz >= 30000000u ? RADIO_FM : RADIO_USB;
            cp_kit_start(in, 1, &hz, &mode);
        } else {
            cp_kit_start(in, 0, &hz, &mode);    /* on the code plug channel ShackBox is on */
        }
        radio_set(hz, mode);
    }
    scope_start();
    radio_state = 1;
    LOGI("the radio is up");
    if (app_def.radio_up)
        app_def.radio_up();
    for (;;) {
        if (app_def.radio_tick)
            for (int k = 0; k < 5; k++) {
                vTaskDelay(pdMS_TO_TICKS(2));
                app_def.radio_tick();
            }
        else
            vTaskDelay(pdMS_TO_TICKS(10));
        radio_poll();
        scope_poll();
        play_poll();                    /* the sound line to the DSP: gen_tx's AUDIO modes feed it */
        gen_tx_poll();                  /* the shared transmit path (gen_tx.h) */
        if (app_def.radio_poll)
            app_def.radio_poll();
    }
}

/* --------------------------------------------------------------- remote */

static void card_ready(void)
{
    struct settings s;

    ontime_arrive(ONTIME_TO_APP);       /* the PC's time ShackBox had (ontime.h) */
    settings_get(&s);
    tx_guard_set_tot(tx_guard_tot_of(s.tx_tot_min));     /* SET > Function > Time-Out Timer */
    tx_guard_load_region(s.tx_region);  /* the operator's band plan, if chosen */
    tx_guard_set_class(s.us_class);     /* SET > Function > US License Class: only narrows. An app has its own
                                           tx_guard, so without this the class did nothing in it (#280) */
    /* Transmit: OFF, unless ShackBox handed over with it ON (RAM only,
       this start only: the file's "left ON" is ShackBox's own); Max TX Power: 100 % and Auto TX
       minutes 10 unless saved */
    tx_carried = handover_tx_take(HANDOVER);
#ifdef APP_KIT_RX_ONLY                  /* the SDK's kit (app_kit_sdk.c): Transmit OFF in its apps, whatever ShackBox had */
    tx_carried &= ~(TX_CARRY_ON | TX_CARRY_FPGA);
#endif
    if (!cp_kit_load(kit_launch()) && (tx_carried & TX_CARRY_CP))   /* a code plug channel in force before it */
        LOGW("the code plug channel ShackBox is on did not come with the start: Transmit OFF");
    tx_enable_load_carried(&s, tx_carried);
    duplex_load(&s);                    /* DUP-/DUP+, Auto Repeater, the offsets as ShackBox has them (duplex.h):
                                           a key-up in an app on the frequency it has there; after the region */
    txfreq_load(&s);                    /* dTX and SPLIT as ShackBox has them (txfreq.h) */
    tx_guard_set_bcl(tx_guard_bcl_of(s.bcl_on));    /* Busy Lockout too */
#ifndef APP_KIT_RX_ONLY
    mod_usb = s.mod_in == MOD_IN_SAVED_USB;         /* not taken over: an app's PTT sends the microphone; only said */
#endif
    if (tx_guard_enabled())
        LOGW("Transmit ON, as the operator left it in ShackBox");
    fpga_choice_now = fpga_choice_decode(s.fpga_choice);
    dsp_files_load(fpga_choice_try(fpga_choice_now, 1));
    if (app_def.shell)
        app_def.shell->card();
    if (app_def.card_ready)
        app_def.card_ready();
}

/* the remote task's turn, the card's owner: the app's, then going back */
static void card_poll(void)
{
    static uint32_t since;              /* the exit asked at, while the card has work; 0 not */

    log_card_poll(xTaskGetTickCount() * portTICK_PERIOD_MS);
    if (app_def.shell)
        app_def.shell->card_turn();
    if (app_def.station)
        app_def.station->card_turn();
    if (app_def.card_poll)
        app_def.card_poll();
    if (exit_asked && !remote_busy()) {
        if (app_def.card_busy && app_def.card_busy()) {
            since = since ? since : now_ms() | 1;
            if (now_ms() - since < (app_def.busy_ms ? app_def.busy_ms : KIT_BUSY_MS))
                return;                 /* its files, its session's end first */
            LOGW("%s's work is still not over: left as it is", app_def.name);
        }
        since = 0;
        exit_asked = 0;
        LOGI("%s over: back to ShackBox", app_def.name);
        tx_leave();                     /* before the seconds this takes; start_boot_home gives it back if it cannot */
        remote_to_program = 1;
        app_leaving();
        {
            struct kit_rx r;

            if (!kit_rx_get(KIT_RX_MAIN, &r) && r.up)
                settings_update(keep_knobs, &r);
        }
        settings_flush();               /* a choice made just before: not yet on the card */
        start_boot_home();              /* back here only if BOOT.BIN cannot be loaded */
        LOGE("BOOT.BIN could not be loaded: still in %s", app_def.name);
        remote_to_program = 0;
        exiting = 0;
    }
}

static int cmd_exit(int argc, char **argv)
{
    say("back to ShackBox (APP.BIN)\n");
    app_kit_exit();
    return CMD_OK;
}

#define KIT_OWN 2                       /* exit, ui */
static struct remote_command commands[KIT_COMMANDS + KIT_OWN];

static void info(void)
{
    say("Heap (FreeRTOS): %lu bytes, %lu free, at least %lu free since the start\n",
        (unsigned long)heap_total(), (unsigned long)xPortGetFreeHeapSize(),
        (unsigned long)xPortGetMinimumEverFreeHeapSize());
    if (app_def.info)
        app_def.info();
}

static void audio_sample(int16_t s)
{
    kit_rx_sample(KIT_RX_MAIN, s);      /* the IC-705's one receiver */
    if (app_def.audio_sample)
        app_def.audio_sample(s);
}

/* The library is built with panic=abort: nothing unwinds. Its tables name
 * the ARM EABI personality routine all the same; this one, so that
 * libgcc's unwinder (and the C library it wants) is not linked. Never
 * called: if it were, the program has gone wrong. */
void __aeabi_unwind_cpp_pr0(void) __attribute__((weak));
void __aeabi_unwind_cpp_pr0(void)
{
    vAssertCalled(__FILE__, __LINE__);
}

/* ----------------------------------------------------------------- main */

int main(void)
{
    int n = app_def.n_commands < KIT_COMMANDS ? app_def.n_commands : KIT_COMMANDS;

    ticks_start();
    log_init(0);                        /* BOOT.BIN's log goes on */
    LOGI("%s, a ShackBox app", app_def.name);
    kit_launch_take();                  /* what ShackBox told it (kit_launch.h) */
    heap_start();
    power_init();
    power_led(1);
    irq_init();
    radio_region_begin();               /* no keying until the region is known */
    input_start();
    xTaskCreate(gui_task, "gui", APP_KIT_GUI_STACK, 0, 2, 0);
    xTaskCreate(power_task, "power", 512, 0, 3, 0);
    xTaskCreate(dsp_task, "dsp", KIT_DSP_STACK, 0, 1, 0);
    if (app_def.shell)
        app_def.shell->start();
    if (app_def.start)
        app_def.start();
    commands[0] = (struct remote_command){ "exit", "", 0, "back to ShackBox (APP.BIN)", cmd_exit };
    commands[1] = (struct remote_command){ "ui", "page|open [NAME]|touch X Y [MS]|key NAME|dial NAME N", 1,
                                           "the app's page; inputs as the panel's (for tests)", kit_ui_cmd };
    for (int i = 0; i < n; i++)
        commands[KIT_OWN + i] = app_def.commands[i];
    remote_task_extend(commands, KIT_OWN + n, card_ready);
    remote_task_poll(card_poll);
    scope_audio_sample = audio_sample;
    remote_task_start(app_def.name, info);
    vTaskStartScheduler();
    vAssertCalled(__FILE__, __LINE__);
    return 0;
}
