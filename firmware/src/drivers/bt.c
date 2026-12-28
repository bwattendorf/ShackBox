/* The Bluetooth module (IC1131, Hosiden HRM1016 [SM p87]): its power, its
 * UART and stock's step sequencer, which starts it, connects the headset
 * paired with it and opens the audio link while audio is wanted there.
 *
 * Wiring [SM p87; stock FW]:
 *   P4_10  BTPWS     out  high: the module's supply (BT3R3V) on
 *   P4_11  BTRST     out  low: held in reset (its RST# and VREGENABLE)
 *   P7_1   BT_TXD    SCIF4 TxD -> its UART_RX
 *   P7_2   BT_RXD    SCIF4 RxD <- its UART_TX
 *   P5_6   BTPTT     in   <- PIO[6] (stock reads it; the user's headset
 *                         sends its PTT as frames 1E instead)
 *   P5_7   CPU_DEMP  out  -> PIO[4], data-channel flow control: high
 *   P5_8   BT_DEMP   in   <- PIO[3], the same the other way (not used)
 *   sub-CPU register 2 (radio_sub2_bt, sent by radio_sub2_send()):
 *          bit 4 BTHOP -> PIO[2], high while on; going low, the module
 *          answers "00 00" and switches itself off
 *          bit 3 BT_TEST -> PIO[13], low
 *   BT_AF / BT_MOD: the radio's audio to it / the headset's audio from it.
 *
 * The UART [stock FW]: SCIF4, 8N1, BRR 25 with SMR 0 (P1 / 832: about
 * 77 kbaud). Frames are CI-V like:
 *   FE F1 cmd data... FD
 * F1 addresses the module (and its answers); data bytes FA..FF go as FF,
 * byte & 0x0F. Other addresses carry CI-V frames of a paired data device
 * (not handled here).
 *
 * Found on the radio with the user's BT PTT headset (paired under stock,
 * class 24 04 04):
 *  - The headset's PTT button comes as "1E addr 00" (pressed) and
 *    "1E addr 01" (released); its volume keys as "21 addr level".
 *  - The audio link: "1A addr" opens it, answered 1A 00 00 addr (1A 01 02:
 *    busy, then the 00 00 follows); 1B closes it; 1F / 20 come unasked.
 *    While it is up, radio.c sends the SHARC the headset as the transmit
 *    audio's source and the receive audio to the headset.
 *  - Left powered across a restart of our program, the module stays
 *    silent after a short power-off, and starts after 10 s off.
 *  - It switched itself off now and then while anything else wrote
 *    register 2 (the backlight wrote 0x04 there, BTHOP low). If it does
 *    again, the log shows the last frames sent to the sub-CPU.
 *
 * bt_start() may be called at any time: it powers the module off and on,
 * a reconnect on demand; bt_init() starts the BT task first. Everything
 * the module sends is logged. */

#define LOG_TAG "bt"
#include <stdint.h>

#include "FreeRTOS.h"
#include "task.h"
#include "heap_room.h"
#include "board.h"
#include "bt.h"
#include "bt_frames.h"
#include "irq.h"
#include "lib.h"
#include "log.h"
#include "pins.h"
#include "ptt_line.h"
#include "spin_wait.h"
#include "radio.h"
#include "sublink.h"

#define STBCR4      REG8(0xFCFE0424)        /* bit 3: SCIF4 */
#define SCIF4       0xE8009000
#define SCSMR       REG16(SCIF4 + 0x00)
#define SCBRR       REG8(SCIF4 + 0x04)
#define SCSCR       REG16(SCIF4 + 0x08)
#define SCFTDR      REG8(SCIF4 + 0x0C)
#define SCFSR       REG16(SCIF4 + 0x10)
#define SCFRDR      REG8(SCIF4 + 0x14)
#define SCFCR       REG16(SCIF4 + 0x18)
#define SCFDR       REG16(SCIF4 + 0x1C)     /* 12:8 bytes to send, 4:0 received */
#define SCSPTR      REG16(SCIF4 + 0x20)
#define SCLSR       REG16(SCIF4 + 0x24)     /* bit 0: overrun */
#define SCSCR_TE    0x20
#define SCSCR_RE    0x10
#define SCSCR_RIE   0x40
#define SCSCR_REIE  0x08
/* SCIF4's interrupts: BRI 237, ERI 238, RXI 239 (TXI 240 not used) */
#define SCIF4_IRQ0  237
#define SCIF4_NIRQ  3

#define BTPWS       (1u << 10)              /* P4 */
#define BTRST       (1u << 11)
#define BT_TXD      (1u << 1)               /* P7 */
#define BT_RXD      (1u << 2)
#define BTPTT       (1u << 6)               /* P5 */
#define CPU_DEMP    (1u << 7)               /* P5, out: high as stock keeps it (data flow control) */

volatile uint8_t radio_sub2_bt;             /* radio.c ORs this into sub register 2 */
volatile uint8_t radio_sub2_sent = 0xFF;    /* unknown until radio.c writes it */
struct bt_state bt = { .link_auto = 1 };
uint8_t bt_prefer[6];

/* ------------------------------------------------------------ the UART */

static uint8_t rx_ring[512];
static volatile unsigned rx_in, rx_out;

static void scif4_irq(void)
{
    bt.rx_irqs++;                           /* diagnostics ("bt st") */
    while (SCFDR & 0x1F) {
        uint8_t c = SCFRDR;
        unsigned n = (rx_in + 1) % sizeof rx_ring;

        bt.rx_bytes++;
        if (n != rx_out) {
            rx_ring[rx_in] = c;
            rx_in = n;
        }
    }
    if (SCLSR & 1) {
        SCLSR = 0;
        bt.overruns++;
    }
    SCFSR = SCFSR & ~0x0093u;               /* ER, BRK, RDF, DR cleared */
    (void)SCFSR;
}

static void uart_on(void)
{
    STBCR4 &= ~0x08;                        /* SCIF4's clock */
    (void)STBCR4;
    SCSCR = 0;
    SCFCR = 6;                              /* both FIFOs reset */
    SCFSR = 0;
    SCLSR = 0;
    SCSMR = 0;                              /* asynchronous, 8N1, P1 */
    SCBRR = 25;
    SCSPTR |= 3;
    SCFCR = 0x30;                           /* receive trigger 1 byte */
    pins_function(7, BT_TXD | BT_RXD, 4);
    rx_in = rx_out = 0;
    for (unsigned i = 0; i < SCIF4_NIRQ; i++)
        irq_attach(SCIF4_IRQ0 + i, scif4_irq, IRQ_PRIO_DEFAULT, IRQ_LEVEL);
    SCSCR = SCSCR_TE | SCSCR_RE | SCSCR_RIE | SCSCR_REIE;
}

static void uart_off(void)
{
    SCSCR = 0;
    for (unsigned i = 0; i < SCIF4_NIRQ; i++)
        irq_detach(SCIF4_IRQ0 + i);
    pins_gpio(7, BT_TXD | BT_RXD);
    pins_input(7, BT_TXD | BT_RXD);
}

static void put_byte(uint8_t c)
{
    /* room in the FIFO, at most 10 ms (spin_wait.h: a task switch in the
     * middle does not drop the byte) */
    if (!SPIN_UNTIL((SCFDR >> 8 & 0x1F) < 16, 10 * TICKS_PER_MS, ticks()))
        return;
    SCFTDR = c;
}

/* the frames from it: bytes in (bt_frames.c), the one just read */
static struct bt_rx rx = { .n = -1 };
static uint8_t *const frame = rx.f;         /* address, command, data */

/* A frame's data in the log ("BT >" to it, "BT <" from it), every
 * address in it masked to its last 2 bytes (bt_frames.c): the paired
 * devices' and the one we connect wherever they are */
static void log_frame(int in, uint8_t cmd, const uint8_t *data, int n)
{
    const uint8_t *known[BT_DEVS + 2];
    char hex[3 * BT_FRAME_MAX + 1];         /* the whole frame: an 82's data too */
    int k = 0;

    for (int i = 0; i < bt.paired && i < BT_DEVS; i++)
        known[k++] = bt.dev[i].addr;
    known[k++] = bt.addr;
    known[k++] = bt_prefer;
    bt_frame_text(hex, sizeof hex, in, cmd, data, n, known, k);
    if (in)
        LOGI("BT < %02x %02x%s", frame[0], cmd, hex);
    else
        LOGI("BT > %02x%s", cmd, hex);
}

/* a 16's or 17's data: the headset's link, not another paired device's */
static int link_of_headset(const uint8_t *data, int n)
{
    const uint8_t *other[BT_DEVS];
    int k = 0;

    for (int i = 0; i < bt.paired && i < BT_DEVS; i++)
        if (!BT_IS_HEADSET(&bt.dev[i]))
            other[k++] = bt.dev[i].addr;
    return bt_link_headset(data, n, other, k);
}

/* A frame to the module: FE F1 @cmd @data FD, data escaped */
void bt_send(uint8_t cmd, const uint8_t *data, int n)
{
    if (!bt.on)                             /* off: its UART too */
        return;
    put_byte(0xFE);
    put_byte(0xF1);
    put_byte(cmd);
    for (int i = 0; i < n; i++) {
        if (data[i] >= 0xFA) {
            put_byte(0xFF);
            put_byte(data[i] & 0x0F);
        } else {
            put_byte(data[i]);
        }
    }
    put_byte(0xFD);
    if (bt.log_frames)
        log_frame(0, cmd, data, n);
}

/* ------------------------------------------------------------ frames in */

/* the next whole frame into frame[0..n) (bt_frames.c); 0 if none */
static int next_frame(void)
{
    while (rx_out != rx_in) {
        uint8_t c = rx_ring[rx_out];
        int n;

        rx_out = (rx_out + 1) % sizeof rx_ring;
        n = bt_rx_byte(&rx, c);
        bt.stray = rx.stray;
        if (n)
            return n;
    }
    return 0;
}

/* ------------------------------------------------------------ the BT task */

/* The module is driven by a task of its own, bt_task(), written in the
 * order things happen: power it, wait for its start message, ask it what
 * it has, then stay idle, connecting the headset and opening or closing
 * the audio link. Waiting (wait_frame(), wait_ms()) lets the other tasks
 * run; the frames that come meanwhile are read and handled (handle()).
 *
 * It follows stock's step sequencer [stock FW: the step number at
 * 0x2038006f, its table 0x202d8d2c, run from 0x20013ba8; decoded with
 * re/bt_sm.py]; stock's step numbers are in the comments. Its search
 * and pairing (scan(), pair()) follow its frames (docs/ic705/BT_FRAMES.md).
 * Left out: stock's steps for the data device and the menu's other
 * requests, and its step 13, which writes the module's name when it has
 * none (ours has).
 *
 * bt_start() and bt_stop() only ask (asked); the task does it. Any wait
 * ends early when something was asked, or when the module switched itself
 * off; the task then powers it off and does what was asked. */

/* Connecting the headset: CONNECT_TRIES connects (stock: 3) after the
 * module's start and again after a link was lost, then none, and a
 * headset switched on connects by itself (VA3BPF, Open705 #68). A
 * headset left on was found by the first page, 0.4 to 4.2 s after the
 * module's start [HW, 2026-12-21]. A connect that fails is answered
 * 07 01 20 after 5.1 s (the page time-out). Between tries, if
 * CONNECT_TRIES is raised: bt_connect_gap_ms(conn_tries) (bt_frames.h).
 * The first LOST_WAIT_MS after a link was lost: a connect sent 5 ms after
 * "17" was never answered [HW, 2026-12-12]. CONNECT_ANSWER_MS without
 * any answer: logged (the receive side's state with it), and counted as
 * a try. bt_prefer's choice of headset is read before each (ours).
 *
 * Not for ever, as before (ours backed off to every 5 min; Open705 paged
 * every 6.1 s): paging fills the 2.4 GHz band a few cm from the Wi-Fi
 * module's antenna. With the headset away (5.1 s of every 6.1 s paging)
 * a third of the pings to the radio took 100 ms or more and the web page
 * crawled; with the module off, or the headset connected, pings were 2
 * to 26 ms [HW, VA3BPF, 2026-12-21]. No command he found shortens or
 * stops a page: 01 00 only hides its answer, 04, 08, 10, 11, 14, 27,
 * 28 00, 29, 83, 84 leave it running; 00 switches the module off. */
#define CONNECT_TRIES   BT_CONNECT_TRIES    /* 5.1 s (bt_frames.h) */
#define LOST_WAIT_MS    BT_LOST_WAIT_MS
#define CONNECT_ANSWER_MS 8000
#define AUDIO_GAP_MS    5000                /* a 1A again after one failed (ours) */

static volatile int asked = -1;             /* bt_start: 1, bt_stop: 0; -1 nothing */
static int quit;                            /* end the waits: something was asked */
static int stopping;                        /* we sent 00: its answer 00 is no surprise */
static uint8_t frames[32];                  /* commands received, not yet waited for: a bit each */
static int list_done;                       /* the last paired entry (0C) came */
static int conn_tries;                      /* connects since start-up or the last link */
static uint32_t conn_t0;                    /* the last connect sent, or the link lost */
static int conn_lost;                       /* the link was lost (not a start-up) */
static uint32_t audio_t0;                   /* the last 1A sent */

/* A search (bt_scan): asked from another task, run by the BT task; the
 * list from the heap at the first search, kept until bt_found_forget().
 * Another task reads it with interrupts off (bt_found_get): no task
 * switch while an entry is copied or the list given back. */
static struct bt_found_list *found;
static volatile int scan_secs, scan_modes;  /* asked; scan_modes 0: nothing */
static volatile int scan_stop, forget_asked;
static int scan_mode;                       /* the running search's "02 m" */
static int scan_end_byte;                   /* its 03's byte */

/* A pairing (bt_pair), the same way; its 06 answered from any wait
 * (pump), asked or not */
static volatile int pair_asked;             /* the entry + 1; 0 nothing */
static volatile int pair_stop, answer_asked;    /* answer: 1 yes, 2 no */
static char answer_pin[17];
static int pair_b0;                         /* its 05's first byte */
#define PAIR_MS 30000                       /* from the last question (stock 22.5 s from 05) */

/* A console connect or disconnect (bt_connect_to, bt_disconnect_from),
 * the same way: its frame's data, sent by the BT task */
static volatile int conn_asked;             /* 0x07 or 0x08; 0 nothing */
static uint8_t conn_data[8];
#define CONSOLE_CONNECT_MS 15000            /* its answer (ours to the headset: ~5 s) */

/* frames new to us still to log without "bt log" (handle) */
#define LOUD_MAX 200
static int loud;

/* a frame asked for from another task (the console), sent by the BT task */
static uint8_t req[40];
static volatile int req_n;                  /* bytes in req: command, data */

static void bt_task(void *arg);

int bt_request(const uint8_t *cmd_data, int n)
{
    if (req_n || n < 1 || n > (int)sizeof req)
        return -1;
    memcpy(req, cmd_data, (unsigned)n);
    req_n = n;
    return 0;
}

static int task_started;

/* the BT task, once (APP.BIN; BOOT.BIN has no tasks and only links
 * bt_start/bt_stop for its console) */
void bt_init(void)
{
    if (!task_started) {
        task_started = 1;
        xTaskCreate(bt_task, "bt", 1024, 0, 1, 0);
    }
}

/* on (again: off first, so it reconnects) */
void bt_start(void)
{
    asked = 1;
}

void bt_stop(void)
{
    asked = 0;
}

/* For the radio's power-off: the module told (00) and powered off, as
 * stock's steps 17 and 18 do, @ms at most. From a task, the scheduler
 * running (the BT task does it). */
void bt_off_wait(uint32_t ms)
{
    if (!task_started)
        return;
    asked = 0;
    for (uint32_t t0 = ticks(); (bt.on || asked != -1) && ticks() - t0 < ms * TICKS_PER_MS;)
        vTaskDelay(pdMS_TO_TICKS(10));
}

/* ---- frames from the module */

static void forget_links(void)
{
    memset(&bt.link, 0, sizeof bt.link);
    memset(frames, 0, sizeof frames);
    bt.ptt = 0;
    bt.connected = 0;
    bt.audio = 0;
    bt.booted = 0;
    bt.paired = 0;
    list_done = 0;
}

/* the frame just read: what it tells about the headset; its command is
 * kept for wait_frame() */
static void handle(int n)
{
    uint8_t cmd = frame[1];

    if (bt.log_frames) {                    /* off by default: one every second */
        log_frame(1, cmd, frame + 2, n - 2);
    } else if (frame[0] != 0xF1 || !bt_cmd_known(cmd) || bt.held) {
        /* (bt.held: every frame, while a console connect is tried) */
        /* new to us (82: a data device's data; a keyboard's report?):
         * logged in full anyway, addresses masked, LOUD_MAX of them from
         * each start or "bt connect" */
        if (frame[0] != 0xF1 || !bt_cmd_known(cmd))
            bt.unknown++;
        if (loud > 0) {
            log_frame(1, cmd, frame + 2, n - 2);
            if (--loud == 0)
                LOGI("BT: more frames new to us not logged (bt log on: every frame)");
        }
    }
    if (cmd == 0x82 && frame[0] == 0xF1)
        bt.data_frames++;
    if (frame[0] != 0xF1) {
        bt.other++;
        return;
    }
    switch (cmd) {
    case 0x00:                              /* it switched itself off */
        if (!stopping && bt.booted) {       /* unasked: stock has no rule for that */
            LOGW("BT: the module switched itself off (sub-CPU register 2 %02x); on again",
                 radio_sub2_sent);
            sublink_recent();
            bt.restarts++;
            asked = 1;
        }
        break;
    case 0x02:                              /* a device found: addr, class, name */
        if (found) {
            struct bt_found f;

            if (bt_found_parse(frame + 2, n - 2, scan_mode, &f)) {
                uint32_t s = pins_irq_off();
                int was = found->n, i = bt_found_add(found, &f);

                pins_irq_restore(s);
                if (i >= 0 && i >= was) {   /* a new one: its address masked */
                    char a[18];

                    bt_addr_text(a, sizeof a, f.addr, 1);
                    LOGI("BT found %d: %s, class %02x %02x %02x (%s), \"%s\", search %d", i + 1, a,
                         f.cls[0], f.cls[1], f.cls[2], bt_kind_name(bt_kind_of(f.cls)), f.name, scan_mode);
                }
            }
        }
        break;
    case 0x05:                              /* a pairing ended: s, x, addr, class.. */
        if (n >= 3) {
            pair_b0 = frame[2];
            bt.pair_b1 = n >= 4 ? frame[3] : 0;
        }
        break;
    case 0x06:                              /* it asks: addr, type, up to 6 bytes */
        if (bt_ask_parse(frame + 2, n - 2, &bt.ask)) {
            char a[18];

            bt.asking = 1;
            bt_addr_text(a, sizeof a, bt.ask.addr, 1);
            LOGI("BT asks for %s: type %d, %s", a, bt.ask.type, bt.ask.type ? bt.ask.digits : "a PIN");
        }
        break;
    case 0x03:                              /* the search ended */
        scan_end_byte = n >= 3 ? frame[2] : 0;
        break;
    case 0x15:                              /* it has started */
        bt.booted = 1;
        break;
    case 0x0C:                              /* one paired entry: i, n, kind, address, class, 5 more, name */
        if (n >= 2 + 9 && bt.paired < BT_DEVS) {
            struct bt_dev *d = &bt.dev[bt.paired];
            int len = n - 19;

            memset(d, 0, sizeof *d);
            memcpy(d->addr, frame + 2 + 3, 6);
            d->kind = frame[4];
            if (n >= 14)
                memcpy(d->cls, frame + 11, 3);
            if (len > (int)sizeof d->name - 1)
                len = (int)sizeof d->name - 1;
            for (int i = 0; i < len; i++)   /* printable only: it goes on the screen */
                d->name[i] = frame[19 + i] >= 0x20 && frame[19 + i] < 0x7F ? (char)frame[19 + i] : '?';
            bt.paired++;
            if (frame[3] >= frame[2])       /* the last of them [inferred] */
                list_done = 1;
        }
        break;
    case 0x07:                              /* our connect: 00 00 addr .. connected */
        if (n >= 3)
            bt.conn_answer = frame[2];
        if (n >= 4 && frame[2] == 0) {
            bt.links++;
            bt.ptt = 0;
            bt.connected = 1;
            conn_tries = 0;
        }
        break;
    case 0x08:                              /* our disconnect: 08 00 addr done */
        if (n >= 3 && frame[2] == 0) {
            bt.connected = 0;
            bt.audio = 0;
            bt.ptt = 0;
        }
        break;
    case 0x1A:                              /* the audio link opened (1A 00 ..; 1A 01 02 busy) */
        if (n >= 3 && frame[2] == 0)
            bt.audio = 1;
        break;
    case 0x1F:                              /* opened unasked */
        bt.audio = 1;
        break;
    case 0x1B:                              /* closed */
    case 0x20:
        bt.audio = 0;
        break;
    case 0x1E:                              /* the headset's PTT button: addr, 0 pressed, 1 released */
        if (!bt.connected)
            bt.links++;                     /* the first told of its connect: this press may be a held button's */
        bt.connected = 1;
        conn_tries = 0;                     /* it is here: the connects' waits from the start */
        if (n >= 2 + 7)
            bt.ptt = frame[2 + 6] == 0;
        break;
    case 0x21:                              /* the headset's volume keys: addr, level */
        if (n >= 2 + 7)
            bt.volume = frame[2 + 6];
        break;
    case 0x16:                              /* a device connected (16 addr 00) or not */
    case 0x17:                              /* the link lost [inferred] */
        bt.link_events++;
        bt.links++;                         /* any link's: a held PTT is let go (bt_ptt) */
        bt.ptt = 0;
        if (n - 2 <= (int)sizeof bt.link) {
            memcpy(bt.link, frame + 2, (unsigned)(n - 2));
            bt.link_n = n - 2;
        }
        if (!link_of_headset(frame + 2, n - 2))
            break;                          /* a phone's or computer's: the headset stays connected */
        bt.connected = cmd == 0x16 && frame[n - 1] == 0;
        if (!bt.connected)
            bt.audio = 0;
        conn_tries = 0;                     /* lost: connects again, */
        conn_t0 = ticks();                  /* the first LOST_WAIT_MS from now */
        conn_lost = 1;
        break;
    default:
        break;
    }
    frames[cmd >> 3] |= (uint8_t)(1u << (cmd & 7));
}

/* ---- waiting */

/* what came meanwhile: frames handled, the console's frame sent, a request
 * noticed (quit) */
static void pump(void)
{
    int n;

    while ((n = next_frame()) > 0)
        handle(n);
    if (req_n) {
        bt_send(req[0], req + 1, req_n - 1);
        req_n = 0;
    }
    if (answer_asked) {                     /* 06 r [PIN]: bt_pair_answer */
        uint8_t d[17];
        int k = bt_answer(d, answer_asked == 1, &bt.ask, answer_pin);

        answer_asked = 0;
        bt.asking = 0;
        bt_send(0x06, d, k);
    }
    if (asked != -1)
        quit = 1;
}

/* a frame with command @cmd came since the last look (taken) */
static int got(uint8_t cmd)
{
    uint8_t m = (uint8_t)(1u << (cmd & 7));

    if (!(frames[cmd >> 3] & m))
        return 0;
    frames[cmd >> 3] &= (uint8_t)~m;
    return 1;
}

/* @ms, or until something was asked */
static void wait_ms(uint32_t ms)
{
    for (uint32_t t0 = ticks(); !quit && ticks() - t0 < ms * TICKS_PER_MS;) {
        pump();
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

/* a frame with command @cmd within @ms: 1, else 0 */
static int wait_frame(uint8_t cmd, uint32_t ms)
{
    for (uint32_t t0 = ticks(); !quit && ticks() - t0 < ms * TICKS_PER_MS;) {
        pump();
        if (got(cmd))
            return 1;
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    return 0;
}

/* *@flag set within @ms */
static int wait_flag(volatile int *flag, uint32_t ms)
{
    for (uint32_t t0 = ticks(); !quit && ticks() - t0 < ms * TICKS_PER_MS;) {
        pump();
        if (*flag)
            return 1;
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    return 0;
}

static void send0(uint8_t cmd)
{
    bt_send(cmd, 0, 0);
}

static void send1(uint8_t cmd, uint8_t v)
{
    bt_send(cmd, &v, 1);
}

/* ---- power */

/* every pin low, the UART off (stock step 18, 0x20010d70) */
static void power_off(void)
{
    if (bt.on)
        uart_off();
    bt.on = 0;
    pins_output(4, BTPWS, 0);
    pins_output(4, BTRST, 0);
    pins_output(5, CPU_DEMP, 0);            /* nothing high into an unpowered module */
    radio_sub2_bt = 0;                      /* BT_TEST, BTHOP low */
    radio_sub2_send();
    forget_links();
}

/* The sub-CPU holds BTHOP, and lcd_on() resets it (sublink_start), in the
 * gui task once the start screen is read: after an online update 2.5 s after
 * our start, with the module up and its first connect under way, which
 * switched it off [radio, 2026-12-28]. So not before that reset is over;
 * after SUB_START_MS all the same (a sub-CPU never started). */
#define SUB_START_MS 8000

static void wait_sub_start(void)
{
    uint32_t t0 = ticks();

    while (!quit && !sublink_stats()->starts && ticks() - t0 < SUB_START_MS * TICKS_PER_MS)
        wait_ms(10);
    if (!quit && !sublink_stats()->starts)
        LOGW("BT: the sub-CPU's start not seen in %u ms; on all the same", SUB_START_MS);
}

/* Power it and start it (stock steps 0..4, 0x20010b10 on): 1 when it sent
 * its start message ("15") */
static int power_on(void)
{
    pins_output(4, BTRST, 0);               /* held in reset */
    pins_output(4, BTPWS, 1);               /* its supply on */
    LOGI("BT on: powering the module");
    vTaskDelay(pdMS_TO_TICKS(16));

    radio_sub2_bt = 0x10;                   /* BT_TEST low, BTHOP high */
    /* BTHOP must be high before reset goes off: written out here, as the
     * radio's loop may not run yet (the DSP still starting) */
    radio_sub2_send();
    for (uint32_t t0 = ticks(); (radio_sub2_sent & 0x18) != 0x10;) {
        if (ticks() - t0 > 1000 * TICKS_PER_MS) {
            LOGW("BT: BTHOP not written out to the sub-CPU");
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }

    pins_output(5, CPU_DEMP, 1);            /* high, as stock's UART start */
    pins_output(4, BTRST, 1);               /* reset off */
    memset(frames, 0, sizeof frames);
    uart_on();
    bt.on = 1;

    return wait_frame(0x15, 1500);          /* "15": it has started */
}

/* the one to connect: bt_prefer if it is paired, else the first headset,
 * else the first of the list (as before the list was kept) */
static void choose(void)
{
    static const uint8_t none[6];
    int pick = -1;

    for (int i = 0; i < bt.paired && pick < 0; i++)
        if (memcmp(bt_prefer, none, 6) && !memcmp(bt.dev[i].addr, bt_prefer, 6))
            pick = i;
    for (int i = 0; i < bt.paired && pick < 0; i++)
        if (BT_IS_HEADSET(&bt.dev[i]))
            pick = i;
    if (pick < 0)
        pick = 0;
    memcpy(bt.addr, bt.dev[pick].addr, 6);
}

static const char *chosen_name(void)
{
    for (int i = 0; i < bt.paired; i++)
        if (!memcmp(bt.dev[i].addr, bt.addr, 6))
            return bt.dev[i].name[0] ? bt.dev[i].name : "(no name)";
    return "?";
}

/* Ask it what it has (stock steps 5..16): its version, name, address, the
 * devices paired with it; each answer waited for 0.5 s at most, as stock */
static void start_up(void)
{
    static const uint8_t settings[4] = { 0, 0, 0, 0 };

    /* Its "18" asks for the headset settings. Stock answers 4 bytes: its
     * settings 0x446, 0x447 (One-Touch PTT, PTT beep [inferred]) and two
     * more of its own; ours all 0 until the menu has them. */
    if (wait_frame(0x18, 500))
        bt_send(0x18, settings, 4);

    send0(0x0F);                            /* its version */
    wait_frame(0x0F, 500);
    send0(0x12);                            /* its name */
    wait_frame(0x12, 500);
    send1(0x0E, 0);                         /* its address */
    wait_frame(0x0E, 500);
    send1(0x0E, 1);
    wait_frame(0x0E, 500);

    bt.paired = 0;                          /* the paired devices: one 0C each */
    list_done = 0;
    send0(0x0C);
    wait_flag(&list_done, 500);

    send1(0x01, 1);
    wait_frame(0x01, 500);
    choose();
    LOGI("BT ready: %d paired; connects %s", bt.paired, bt.paired ? chosen_name() : "none");
}

/* ---- a search (stock steps 35..37 [stock FW 1.41: 02 m, 20 s, 04 to
 * stop it; docs/ic705/BT_FRAMES.md]) */

/* the list's memory back, when asked (bt_found_forget) */
static void forget_found(void)
{
    struct bt_found_list *p;
    uint32_t s;

    if (!forget_asked || bt.scanning)
        return;
    forget_asked = 0;
    s = pins_irq_off();
    p = found;
    found = 0;
    pins_irq_restore(s);
    if (p)
        vPortFree(p);
}

static void scan(void)
{
    int secs = scan_secs, modes = scan_modes;

    if (!found) {
        if (heap_room(sizeof *found))
            found = pvPortMalloc(sizeof *found);
        if (!found) {
            LOGW("BT search: no room for its list");
            bt.scan_end = BT_SCAN_NO_ROOM;
            goto done;
        }
    }
    {
        uint32_t s = pins_irq_off();

        memset(found, 0, sizeof *found);
        pins_irq_restore(s);
    }
    for (int m = 0; m < 8 && !quit && !scan_stop; m++) {
        uint8_t b = (uint8_t)m;
        int end = BT_SCAN_TIMED_OUT;

        if (!(modes >> m & 1))
            continue;
        scan_mode = m;
        bt.scanning = m + 1;
        (void)got(0x03);
        LOGI("BT search %d: %d s", m, secs);
        bt_send(0x02, &b, 1);
        for (uint32_t t0 = ticks(); !quit; vTaskDelay(pdMS_TO_TICKS(5))) {
            pump();
            if (got(0x03)) {
                end = scan_end_byte;
                break;
            }
            if (scan_stop) {
                end = BT_SCAN_STOPPED;
                break;
            }
            if (ticks() - t0 >= (uint32_t)secs * 1000u * TICKS_PER_MS)
                break;
        }
        if (end < 0 && !quit) {             /* still searching: stopped (stock waits 125 ms) */
            send0(0x04);
            if (wait_frame(0x03, 1000))
                LOGI("BT search %d: 04 answered 03 %02x", m, scan_end_byte);
        }
        bt.scan_end = end;
        LOGI("BT search %d: %s %d; %d devices, %d not kept, %d frames", m,
             end >= 0 ? "it ended, 03" : end == BT_SCAN_STOPPED ? "stopped" : "time out", end,
             found->n, found->dropped, found->frames);
    }
done:
    bt.scanning = 0;
    bt.scans++;
    scan_modes = 0;
}

/* ---- a pairing (stock step 22 on: 05, then 06 answered, 05 its end) */

static void pair(int i)
{
    struct bt_found f;
    uint8_t c[9];
    char a[18];
    int end = BT_PAIR_NO_ANSWER;

    if (!bt_found_get(i, &f))
        return;
    memcpy(c, f.addr, 6);
    memcpy(c + 6, f.cls, 3);
    bt.pairing = 1;
    bt.asking = 0;
    bt_addr_text(a, sizeof a, f.addr, 1);
    LOGI("BT pairing with %s, \"%s\"", a, f.name);
    (void)got(0x05);
    (void)got(0x06);
    bt_send(0x05, c, 9);
    for (uint32_t t0 = ticks(); !quit; vTaskDelay(pdMS_TO_TICKS(5))) {
        pump();
        if (got(0x05)) {
            end = pair_b0;
            break;
        }
        if (got(0x06))                      /* asked: time to type a passkey */
            t0 = ticks();
        if (pair_stop) {
            if (bt.asking)
                bt_send(0x06, (const uint8_t[]){ 1 }, 1);
            end = BT_PAIR_STOPPED;
            break;
        }
        if (ticks() - t0 >= PAIR_MS * TICKS_PER_MS)
            break;
    }
    bt.pairing = 0;
    bt.asking = 0;
    bt.pair_end = end;
    bt.pairs++;
    LOGI("BT pairing with %s: %s %d (%02x)", a, end >= 0 ? "it ended, 05" : end == BT_PAIR_STOPPED ?
         "stopped" : "no answer", end, bt.pair_b1);
    if (quit)
        return;
    bt.paired = 0;                          /* its paired list again: a new one shows */
    list_done = 0;
    send0(0x0C);
    wait_flag(&list_done, 1000);
    if (bt.paired)
        choose();
}

/* "07 p addr auto" or "08 00 pp addr" (bt_connect_to, bt_disconnect_from):
 * sent, its answer waited for; logged, frames and all (bt.held: handle) */
static void console_connect(void)
{
    uint8_t cmd = (uint8_t)conn_asked, c[8];
    int answered;
    char a[18];

    memcpy(c, conn_data, sizeof c);
    conn_asked = 0;
    bt.held = 1;                            /* till its 08 (below) or the next start */
    loud = LOUD_MAX;
    bt.conn_answer = -1;
    bt.conns++;
    bt_addr_text(a, sizeof a, c + (cmd == 0x07 ? 1 : 2), 1);
    LOGI("BT: console %s %s, its frame:", cmd == 0x07 ? "connect to" : "disconnect from", a);
    if (!bt.log_frames)                     /* bt_send logs it then */
        log_frame(0, cmd, c, 8);
    (void)got(cmd);
    bt_send(cmd, c, 8);
    answered = wait_frame(cmd, CONSOLE_CONNECT_MS);
    if (!answered)
        LOGI("BT: no %02x answer in %d s", cmd, CONSOLE_CONNECT_MS / 1000);
    else if (cmd == 0x07)
        LOGI("BT: its 07 answer %02x (00 connected, else not [stock]); connected %d", bt.conn_answer,
             bt.connected);
    if (cmd == 0x08) {                      /* undone: the headset's connects again */
        bt.held = 0;
        bt.connected = 0;
        conn_tries = 0;
        conn_t0 = ticks();
    }
}

static int conn_ask(uint8_t cmd, const uint8_t *c)
{
    if (!bt.on || !bt.booted || bt.scanning || scan_modes || bt.pairing || pair_asked || conn_asked)
        return -1;
    memcpy(conn_data, c, sizeof conn_data);
    conn_asked = cmd;                       /* last: the task looks at it */
    return 0;
}

int bt_connect_to(const uint8_t addr[6], int p, int autob)
{
    uint8_t c[8];

    bt_connect_data(c, p, addr, autob);
    return conn_ask(0x07, c);
}

int bt_disconnect_from(const uint8_t addr[6], int kind)
{
    uint8_t c[8];

    bt_disconnect_data(c, kind, addr);
    return conn_ask(0x08, c);
}

int bt_pair(int i)
{
    if (!bt.on || !bt.booted || bt.scanning || scan_modes || bt.pairing || pair_asked ||
        i < 0 || i >= bt_found_count(0))
        return -1;
    pair_stop = 0;
    pair_asked = i + 1;
    return 0;
}

void bt_pair_answer(int yes, const char *pin)
{
    int k = 0;

    for (; pin && pin[k] && k < (int)sizeof answer_pin - 1; k++)
        answer_pin[k] = pin[k];
    answer_pin[k] = 0;
    answer_asked = yes ? 1 : 2;
}

void bt_pair_stop(void)
{
    pair_stop = 1;
}

int bt_scan(int secs, int modes)
{
    if (!bt.on || !bt.booted || bt.scanning || scan_modes || bt.pairing || pair_asked)
        return -1;
    scan_stop = 0;
    scan_secs = secs < 5 ? 5 : secs > 60 ? 60 : secs;
    scan_modes = modes & 0xFF ? modes & 0xFF : BT_SCAN_MODES;  /* last: the task looks at it */
    return 0;
}

void bt_scan_stop(void)
{
    scan_stop = 1;
}

int bt_found_get(int i, struct bt_found *f)
{
    uint32_t s = pins_irq_off();
    int ok = found && i >= 0 && i < found->n;

    if (ok)
        *f = found->dev[i];
    pins_irq_restore(s);
    return ok;
}

int bt_found_count(int *dropped)
{
    uint32_t s = pins_irq_off();
    int n = found ? found->n : 0;

    if (dropped)
        *dropped = found ? found->dropped : 0;
    pins_irq_restore(s);
    return n;
}

void bt_found_forget(void)
{
    forget_asked = 1;
}

/* ---- idle (stock step 21, 0x20012538 on) */

/* 08 00 pp addr: the headset disconnected, before the module goes off
 * (stock 0x2000f9a0, frame 0x20016b3c). pp from the paired entry's kind:
 * stock 3 for kind 4, 1 for kind 2, else 0; 0 for the user's headset
 * [HW, 2026-12-12: 08 00 00 addr answered 20 addr (the audio link
 * closed), then 08 00 addr, about 0.4 s]. Without it, the module just
 * powered off, the headset did not know the link was gone and kept to
 * it until its own time-out: it took some 16 s after our start before
 * it could be connected again. */
static void disconnect_headset(void)
{
    uint8_t c[8] = { 0 };

    memcpy(c + 2, bt.addr, 6);
    (void)got(0x08);
    bt_send(0x08, c, 8);
    wait_frame(0x08, 1500);
}

/* 07 00 addr 01: connect the first paired device, profile 0, one page
 * (stock's automatic connect, 0x200120ec). The last byte is how many
 * pages: 01 failed after 5.1 s, 02 after 12.3 s, 00 (or 03, stock's
 * Manual Connect) after 19.4 s [HW, 2026-12-21]. Answer (stock step 61):
 * 07 00 00 addr 00 connected, 07 01 20 not this time, 07 01 02 busy (a
 * page still going). 0 if no answer at all. */
static int connect_headset(void)
{
    uint8_t c[8] = { 0 };

    memcpy(c + 1, bt.addr, 6);
    c[7] = 1;
    (void)got(0x07);                        /* an answer left from before: not this one's */
    bt_send(0x07, c, 8);
    conn_tries++;
    /* its answer, or the headset connected meanwhile by itself (16 addr
     * 00, or its PTT): then on at once, to the audio link. Its answer
     * (07 01 20) still comes about 5 s later; waiting for that kept the
     * headset without audio for those seconds [HW, 2026-12-12]. */
    int answered = 0;

    for (uint32_t t0 = ticks(); !quit && ticks() - t0 < CONNECT_ANSWER_MS * TICKS_PER_MS;) {
        pump();
        if (got(0x07) || bt.connected) {
            answered = 1;
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    conn_t0 = ticks();
    return answered || quit;
}

static void idle(void)
{
    uint32_t ready_t0 = ticks();
    int was_connected = 0, asked_to = 0, lost = 0, unanswered = 0;

    conn_tries = 0;
    conn_lost = 0;                          /* a start-up: connect at once */
    while (!quit) {
        wait_ms(10);
        if (quit)
            break;
        forget_found();
        if (scan_modes) {                   /* a search asked: no connects meanwhile */
            scan();
            continue;
        }
        if (pair_asked) {                   /* a pairing, the same */
            int i = pair_asked - 1;

            pair_asked = 0;
            pair(i);
            continue;
        }
        if (conn_asked) {                   /* the console's connect or disconnect */
            console_connect();
            continue;
        }
        if (bt.held)                        /* since a console connect: no headset */
            continue;

        if (bt.connected && !was_connected)
            LOGI("BT: headset connected, %lu ms after %s (%s)",
                 (unsigned long)((ticks() - ready_t0) / TICKS_PER_MS),
                 lost ? "the link was lost" : "start-up", asked_to ? "our connect" : "by itself");
        if (!bt.connected && was_connected) {   /* lost: timed from here */
            ready_t0 = ticks();
            asked_to = 0;
            lost = 1;
        }
        was_connected = bt.connected;

        /* not connected: connect (the headset may also connect by itself
         * meanwhile: connect_headset()); how often and how many times:
         * CONNECT_TRIES, bt_connect_gap_ms above: bt_connect_due() */
        if (bt.paired && !bt.connected &&
            bt_connect_due(conn_tries, conn_lost, (ticks() - conn_t0) / TICKS_PER_MS)) {
            asked_to = 1;
            choose();                       /* bt_prefer may have come since (the card's settings) */
            if (connect_headset()) {
                unanswered = 0;
            } else {
                /* the registers once a run of them, not three lines each */
                LOGW("BT: no answer to the connect (%d in a row)", ++unanswered);
                if (unanswered == 1) {
                    LOGW("BT: rx irqs %u bytes %u, SCSCR %04x SCFSR %04x SCFDR %04x SCLSR %04x, RXD pin %d",
                         bt.rx_irqs, bt.rx_bytes, SCSCR, SCFSR, SCFDR, SCLSR, !!(PPR(7) & BT_RXD));
                    LOGW("BT: port 7 PMC %04x PFC %04x PFCE %04x PFCAE %04x PIPC %04x (TxD, RxD: %04x)",
                         PMC(7), PFC(7), PFCE(7), PFCAE(7), PIPC(7), BT_TXD | BT_RXD);
                }
            }
            if (!bt.connected)
                asked_to = 0;               /* a connect after this one is its own */
            if (conn_tries == CONNECT_TRIES && !bt.connected)
                LOGI("BT: no headset; waiting for it to connect");
            continue;
        }

        /* connected: the audio link open, all the time (stock step 67; it
         * may first answer "busy", then "opened"). Stock opens it only
         * while audio is wanted (0x20380084: the receiver's audio, the
         * transmitter, ...) and closes it after (step 66, 1B), but opening
         * takes about 1.1 s: the first second after the headset's PTT was
         * lost [HW, 2026-12-12]. Closed only by the console ("bt link
         * off") or by the headset; then opened again AUDIO_GAP_MS later. */
        if (bt.link_auto && bt.connected && !bt.audio &&
            ticks() - audio_t0 >= AUDIO_GAP_MS * TICKS_PER_MS) {
            bt_send(0x1A, bt.addr, 6);
            audio_t0 = ticks();
            wait_flag(&bt.audio, 3000);
        }
    }
}

/* ---- the task */

static void bt_task(void *arg)
{
    (void)arg;
    for (;;) {
        int on, was_on;

        while (asked == -1) {               /* off: wait to be asked */
            forget_found();
            scan_modes = 0;                 /* nothing to search or pair with */
            pair_asked = 0;
            conn_asked = 0;
            vTaskDelay(pdMS_TO_TICKS(10));
        }
        on = asked;
        asked = -1;
        quit = 0;
        loud = LOUD_MAX;
        bt.held = 0;                        /* a console connect's hold ends */

        /* off first: told so (stock steps 17, 18), then the pins */
        was_on = bt.on;
        if (bt.on) {
            stopping = 1;
            if (bt.connected)
                disconnect_headset();
            send0(0x00);
            wait_frame(0x00, 1000);         /* its answer 00, 1 s at most (stock step 17) */
            stopping = 0;
        }
        power_off();
        if (!on) {
            LOGI("BT off");
            continue;
        }

        /* On: at once, as stock, when it was off (the power-off and "boot"
         * tell it and switch it off: bt_off_wait); 1 s off first when we
         * have just switched it off. Without its "15" (it was left powered,
         * after a crash of ours): off 10 s, as a short off leaves it
         * silent, and again, 3 times. */
        int tries;

        wait_sub_start();
        for (tries = 0; tries < 3 && !quit; tries++) {
            wait_ms(tries ? 10000 : was_on ? 1000 : 0);
            if (quit)
                break;
            if (power_on())
                break;
            power_off();
            LOGW(tries < 2 ? "BT: no start message; off 10 s and again" : "BT: no start message from the module; left off");
        }
        if (quit || tries == 3)
            continue;

        start_up();
        idle();
    }
}

/* PTT: the module reports the headset's button in frames 1E (found with
 * the user's BT PTT); P5_6 (BTPTT) is the wire stock also reads. Counted
 * only once seen let go since the headset connected, this time: a button
 * held while it connects, or a line the module asserts, is no press
 * (ptt_line.h). The radio task's alone. */
int bt_ptt(void)
{
    static struct ptt_link line;

    return ptt_line_fresh(&line, bt.on && bt.booted && bt.connected, bt.links,
                          bt.ptt || (PPR(5) & BTPTT) != 0, ticks(), PTT_LINK_SETTLE_MS * TICKS_PER_MS);
}
