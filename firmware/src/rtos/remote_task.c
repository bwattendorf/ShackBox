/* The remote task of FreeRTOS programs: the USB serial port and its command
 * line (src/remote) while the program runs, so that it can be updated at
 * any time:
 *
 *   python3 tools/ic705_update.py src/build/app/APP.BIN --boot
 *
 * puts the new APP.BIN on the card and starts BOOT.BIN in remote mode;
 * "run" there starts the new program. The task owns USB and the SD card,
 * and feeds the watchdog: if it has not run for WATCHDOG_SECONDS the
 * program is taken as hung and BOOT.BIN comes back (watchdog.c). It runs at
 * the lowest priority above idle: it polls every tick, and without pause
 * while a transfer is under way. */
#include "FreeRTOS.h"
#include "task.h"
#include "adc.h"
#include "bt.h"
#include "gps.h"
#include "eeprom.h"
#include "charger.h"
#include "errors.h"
#include "lib.h"
#include "log.h"
#include "mmu.h"
#include "ontime.h"
#include "radio.h"
#include "remote.h"
#include "remote_task.h"
#include "sd.h"
#include "settings.h"
#include "usb.h"
#include "tx_guard.h"
#include "tx_leave.h"
#include "watchdog.h"
#include "wdt.h"

static struct {
    char text[56];
    int kind;                           /* enum remote_event + 1; 0: nothing new */
} note;
static void (*app_info)(void);

int remote_note(char *text, int size)
{
    int kind;

    taskENTER_CRITICAL();
    kind = note.kind;
    if (kind) {
        for (int i = 0; i < size; i++)
            if (!(text[i] = i < size - 1 ? note.text[i] : 0))
                break;
        note.kind = 0;
    }
    taskEXIT_CRITICAL();
    return kind;
}

static void event(enum remote_event e, const char *text)
{
    taskENTER_CRITICAL();
    for (int i = 0; i < (int)sizeof note.text; i++)
        if (!(note.text[i] = i < (int)sizeof note.text - 1 ? text[i] : 0))
            break;
    note.kind = e + 1;
    taskEXIT_CRITICAL();
}

static void info(void)
{
    uint32_t secs = xTaskGetTickCount() / configTICK_RATE_HZ;

    say("FreeRTOS " tskKERNEL_VERSION_NUMBER ": %lu tasks, %u bytes of heap free, up %lu s\n",
        (uint32_t)uxTaskGetNumberOfTasks(), (unsigned)xPortGetFreeHeapSize(), secs);
    say("MMU and L1 caches %s\n", mmu_enabled() ? "on" : "off");
    settings_info();
    if (app_info)
        app_info();
}

/* "boot", "restart": the settings first, and the Bluetooth module told and
 * off (left powered, it stays silent when the next program starts it,
 * until it has been off 10 s); then the program's own (the Wi-Fi module:
 * a network client hears all said until then) */
int remote_to_program;                  /* remote.h */

static void leaving(void)
{
    int r;

    tx_leave();                         /* before the seconds this takes; boot_again gives it back if it cannot */
    r = settings_save();
    /* fed after each step, every one with its own end: together they may take
     * 15 s, and the watchdog gives 5. With the Wi-Fi module slow to stop it
     * called this a hang, and the PC's port went [radio, 2026-12-27] */
    watchdog_feed();
    gps_off_wait(6000);                 /* feeds as it waits */
    watchdog_feed();
    bt_off_wait(2500);
    watchdog_feed();
    app_leaving();
    watchdog_feed();
    if (r && r != E_NOCARD)
        say("settings not saved: %s\n", error_name(r));
}

/* the program again, from the card: a new APP.BIN put there over the
 * network starts without a cable (BOOT.BIN starts it at once) */
static int cmd_restart(int argc, char **argv)
{
    if (!remote_may_leave("restart"))
        return CMD_OK;
    say("restarting: APP.BIN again from the card\n");
    leaving();
    start_boot_run();                   /* back here only if it cannot */
    say("error: BOOT.BIN could not be loaded\n");
    return CMD_OK;
}

/* START on MENU > TOOLS > APPS (app/apps.h): as "restart", to an app */
void remote_task_run_app(const char *file)
{
    remote_to_program = 1;
    leaving();
    start_boot_app(file);               /* back here only if it cannot */
    remote_to_program = 0;
}

static int cmd_off(int argc, char **argv)
{
    say("switching off\n");
    remote_leave_usb();
    app_switch_off();
}

/* to try the way back to BOOT.BIN */
static int cmd_crash(int argc, char **argv)
{
    uint32_t v;

    /* strongly ordered (a register block): unaligned faults with the MMU on
     * or off; in RAM it does not once the MMU is on */
    say("reading a word at an odd register address\n");
    __asm__ volatile("ldr %0, [%1]" : "=r"(v) : "r"(0xE8201001u) : "memory");
    return CMD_OK;
}

static int cmd_hang(int argc, char **argv)
{
    if (argc && same_text(argv[0], "irq")) {
        /* interrupts off for good: the program's watchdog can not see it,
         * only the chip's (wdt.h, "wdt on") resets it. Nor would anything
         * watch the transmitter: off first, and from the USB cable only */
        if (!remote_local()) {
            say("hang irq: on the USB console only\n");
            return CMD_OK;
        }
        if (!remote_may_leave("hang"))
            return CMD_OK;
        tx_leave_for_good();
        say("interrupts off for good: %s\n", wdt_running() ? "the chip's watchdog resets the radio in 131 ms"
                                                          : "the chip's watchdog is off: a battery pull ends it");
        remote_leave_usb();
        __asm__ volatile("cpsid if");
        radio_tx_force_off(0);
        for (;;)
            __asm__ volatile("" ::: "memory");
    }
    if (argc)
        return CMD_USAGE;
    say("the remote task stops; the watchdog has %u s\n", WATCHDOG_SECONDS);
    for (;;)
        __asm__ volatile("" ::: "memory");
    return CMD_OK;
}

/* the chip's own watchdog (drivers/wdt.h): its state; on or off, kept in
 * the settings (off the default) */
static int cmd_wdt(int argc, char **argv)
{
    struct settings s;

    if (argc && (same_text(argv[0], "on") || same_text(argv[0], "off"))) {
        settings_get(&s);
        s.hw_wdt = same_text(argv[0], "on");
        settings_set(&s);
        watchdog_hw(s.hw_wdt);
    } else if (argc) {
        return CMD_USAGE;
    }
    say("the chip's watchdog: %s (%u ms without a kick resets the radio into the stock firmware;"
        " \"hang irq\" tries it)\n", wdt_running() ? "on" : "off", WDT_TIMEOUT_MS);
    return CMD_OK;
}

/* the settings EEPROM, read only, at the stock firmware's addresses */
static int cmd_eeprom(int argc, char **argv)
{
    int ok1, ok2 = 1;
    uint32_t a = parse_number(argv[0], 16, &ok1);
    uint32_t n = argc > 1 ? parse_number(argv[1], 10, &ok2) : 64;
    uint8_t b[16];

    if (!ok1 || !ok2 || n > 4096 || a >= EEPROM_SIZE || n > EEPROM_SIZE - a)
        return CMD_USAGE;
    for (uint32_t i = 0; i < n; i += sizeof b) {
        int part = n - i < sizeof b ? n - i : sizeof b;

        if (eeprom_read(a + i, b, part)) {
            say("the EEPROM did not answer\n");
            return CMD_OK;
        }
        say("%05lx:", a + i);
        for (int j = 0; j < part; j++)
            say(" %02x", b[j]);
        say("\n");
    }
    return CMD_OK;
}

/* charging while on (drivers/charger.c): its state; on or off (kept in
 * the settings, as stock's SET > Function > Charging (Power ON)); regs:
 * the charger's and the detector's registers; batt: the battery's readings
 * and percentage in one line */
static int cmd_charger(int argc, char **argv)
{
    struct charger_state *c = &charger;

    if (argc && (same_text(argv[0], "on") || same_text(argv[0], "off"))) {
        struct settings s;

        settings_get(&s);
        s.charge_off = same_text(argv[0], "off");
        settings_set(&s);
        c->enabled = !s.charge_off;
    } else if (argc && same_text(argv[0], "regs")) {
        charger_dump_wanted = 1;
        for (int i = 0; i < 30 && charger_dump_wanted; i++)
            vTaskDelay(pdMS_TO_TICKS(100));
        if (charger_dump_wanted) {
            charger_dump_wanted = 0;
            say("the charger task did not answer\n");
            return CMD_OK;
        }
        for (int i = 0; i < 32; i++)
            say("%02x: %04x%s", 2 * i, charger_regs[i], i % 8 == 7 ? "\n" : "  ");
        say("detector:");
        for (int i = 0; i < 16; i++)
            say(" %02x", charger_detector_regs[i]);
        say("\n");
        return CMD_OK;
    } else if (argc && !same_text(argv[0], "batt")) {
        return CMD_USAGE;
    }
    if (!c->ok) {
        say("the charger does not answer\n");
        return CMD_OK;
    }
    if (argc && same_text(argv[0], "batt")) {
        char t[256];

        charger_line(t, sizeof t, (int)adc_read(7), radio_vd_mv);
        say("%s\n", t);
        return CMD_OK;
    }
    say("charging while on: %s; source: %s", c->enabled ? "on" : "off",
        c->source ? "yes" : "none");
    if (c->source)
        say(" (kind %d, VBUS %d mV, %d mA), input limit %d mA", c->type, c->vbus_mv, c->iin_ma,
            c->input_ma);
    say("\n%s, set to %d mA; battery %d mV, in %d mA, out %d mA; system %d mV (status %04x)\n",
        c->charging ? "charging" : "not charging", c->charge_ma, c->vbat_mv, c->ichg_ma,
        c->idchg_ma, c->vsys_mv, c->status);
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "off",   "", 0, "switch off",                          cmd_off },
    { "restart", "", 0, "APP.BIN again from the card (BOOT.BIN starts it at once)", cmd_restart },
    { "crash", "", 0, "test: a data abort, then BOOT.BIN",   cmd_crash },
    { "hang",  "[irq]", 0, "test: no remote task, the watchdog; irq: interrupts off, the chip's watchdog", cmd_hang },
    { "wdt",   "[on|off]", 0, "the chip's own watchdog (drivers/wdt.h): its state; on or off (kept; off the default)", cmd_wdt },
    { "eeprom", "ADDR [COUNT]", 1, "the settings EEPROM, read only", cmd_eeprom },
    { "charger", "[on|off|regs|batt]", 0, "charging while on: its state; on or off; the chips' registers; the battery's readings and percentage (drivers/charger.c)", cmd_charger },
    { "time",  "[set YYYY-MM-DD HH:MM:SS.mmm|use MS|clear]", 0, "UTC for the slots (FT8, JS8, WSPR, satellites, POTA): what it is and where from; over USB only: the PC's UTC held, put to use with the round trip MS the PC measured, forgotten (rtos/ontime.h; tools/ic705_update.py --time)", ontime_cmd },
};

/* room for these and the program's (ui_commands); tools/test_cmd_table.py
 * checks both tables fit, and a command that would not is logged at start */
#define MAX_COMMANDS 64
static struct remote_command all[MAX_COMMANDS];     /* these, then the program's */
static int commands_dropped;                        /* remote_task_extend: no room */
static void (*app_started)(void);
static void (*app_poll)(void);

static struct remote_config config = {
    .commands = all,
    .event = event,
    .info = info,
    .leaving = leaving,
};

static volatile int restart_asked;      /* remote_task_restart */

void remote_task_restart(void)
{
    restart_asked = 1;
}

static void remote_task(void *arg)
{
    /* runs shackbox-modes' code (built hard-float: VFP, NEON), the track log's end before a restart; without
       this its VFP registers are not saved on a switch (tools/test_task_fp.py) */
    portTASK_USES_FLOATING_POINT();
    sd_adopt();                         /* the card as BOOT.BIN left it */
    card_open();
    settings_load();
    if (app_started)
        app_started();
    usb_init();
    remote_init(&config);
    watchdog_start();
    {
        struct settings s;

        settings_get(&s);
        if (settings_hw_wdt_on(&s))    /* the chip's watchdog too, if asked for ("wdt") */
            watchdog_hw(1);
    }
    for (;;) {
        watchdog_feed();
        remote_poll();
        if (remote_busy()) {
            taskYIELD();
        } else {
            /* from the screen: as the console's "restart", but one asked while
               keyed waits for the end of it instead of being dropped */
            if (restart_asked && !remote_tx_busy()) {
                restart_asked = 0;
                cmd_restart(0, 0);      /* back here only if BOOT.BIN cannot be loaded */
                tx_guard_card_work(0);  /* an online update's: no restart after all, so key-ups go on */
            }
            settings_poll();            /* a knob left alone a while: to the card */
            ontime_poll();              /* the PC's time, once too old: forgotten */
            if (app_poll)
                app_poll();             /* the program's own work with the card */
            vTaskDelay(1);
        }
    }
}

void remote_task_extend(const struct remote_command *cmds, int n, void (*started)(void))
{
    for (int i = 0; i < n; i++) {
        if (config.n_commands < MAX_COMMANDS - (int)(sizeof commands / sizeof commands[0]))
            all[config.n_commands++] = cmds[i];
        else
            commands_dropped++;
    }
    app_started = started;
}

void remote_task_poll(void (*poll)(void))
{
    app_poll = poll;
}

void remote_task_start(const char *banner, void (*more_info)(void))
{
    int own = sizeof commands / sizeof commands[0];

    /* ours first, the program's (remote_task_extend()) after them */
    memmove(all + own, all, config.n_commands * sizeof all[0]);
    memcpy(all, commands, sizeof commands);
    config.n_commands += own;
    if (commands_dropped)
        log_write(LOG_ERROR, "remote", "%d console commands dropped: no room (MAX_COMMANDS %d)",
                  commands_dropped, MAX_COMMANDS);
    config.banner = banner;
    app_info = more_info;
    xTaskCreate(remote_task, "remote", 2048, 0, 1, 0);
}
