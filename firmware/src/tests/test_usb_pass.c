/* The USB connection from one program to the next (drivers/usb.c
 * usb_pass_on, usb_init, usb_init_between) on the host's registers: kept
 * only when the note in RAM and USB0 agree and the PC sees the ports the
 * program wants; in every other case the PC sees a detach and the start is
 * the one it always was. */
#include "host.h"
#include "board.h"

static _Alignas(8) unsigned char note_mem[128];
#define USB_NOTE ((struct usb_note *)note_mem)
/* the control pipe's buffer: free (FRDY) after so many looks at the clock */
static int looks_left = -1;
static uint32_t model_ticks(void)
{
    if (looks_left > 0 && !--looks_left)
        REG16(0xE8010000u + 0x22) |= 1u << 13;
    return ticks();
}
#define ticks model_ticks
#include "../drivers/usb.c"
#undef ticks

/* the next packet of a long answer waits for a free buffer, whatever an
 * "empty" flag left from the packet before says */
static void dcp_packets(void)
{
    CFIFOCTR = 0;
    BEMPSTS = 1;                        /* stale: the buffer is still full */
    looks_left = 40;
    CHECK_EQ(dcp_next(50), 0);
    CHECK(CFIFOCTR & FRDY);             /* not before it was free */
    CHECK_EQ(BEMPSTS & 1, 0);           /* nothing stale for the next one */

    BEMPSTS = 0;                        /* the flag never comes: FRDY does */
    CHECK_EQ(dcp_next(50), 0);
    CHECK_EQ(BEMPSTS & 1, 0);

    CFIFOCTR = 0;                       /* the PC stopped asking */
    looks_left = -1;
    BEMPSTS = 1;
    CHECK_EQ(dcp_next(50), -1);
}

static void connected(int with_civ, int with_audio);
static void new_program(int want_civ, int want_audio);

/* A packet from the PC whose buffer was not ready in the time given it (the
 * screen's task had the CPU just then): it is fetched on a later turn. Its
 * flag comes once; forgotten with it, the pipe stays full and the PC can
 * send nothing more until the radio is switched off [radio, 2026-12-30]. */
static void late_packet(int with_civ)
{
    struct chan *c = with_civ ? &civ : &con;
    uint16_t out;
    uint8_t b[8];

    connected(with_civ, 0);
    out = (uint16_t)(1u << c->pipe_out);
    CFIFOCTR = 0;
    looks_left = -1;                    /* not ready, however long it waits */
    BRDYSTS = out;
    move_chan(c);
    CHECK_EQ(chan_read(c, b, sizeof b), 0);
    BRDYSTS = 0;                        /* the hardware says it once */
    move_chan(c);                       /* still not */
    CHECK_EQ(chan_read(c, b, sizeof b), 0);
    CHECK_EQ(stats.late, 1);            /* one packet, however many turns */
    CFIFOCTR = FRDY | 3;                /* now it is: three bytes */
    move_chan(c);
    CHECK_EQ(chan_read(c, b, sizeof b), 3);
    BRDYSTS = 0;
    move_chan(c);                       /* and once only */
    CHECK_EQ(chan_read(c, b, sizeof b), 0);

    /* the program changes with such a packet waiting: the next one gets it */
    CFIFOCTR = 0;
    BRDYSTS = out;
    move_chan(c);
    BRDYSTS = 0;
    CHECK_EQ(usb_pass_on(), 1);
    new_program(0, 0);
    usb_init_between();                 /* BOOT.BIN */
    CHECK_EQ(usb_pass_on(), 1);
    new_program(with_civ, 0);
    usb_init();
    CHECK_EQ(stats.kept, 1);
    CFIFOCTR = FRDY | 2;
    move_chan(c);
    CHECK_EQ(chan_read(c, b, sizeof b), 2);

    /* a bus reset: nothing waits any more */
    CFIFOCTR = 0;
    BRDYSTS = out;
    move_chan(c);
    BRDYSTS = 0;
    pipes_off();
    CFIFOCTR = FRDY | 2;
    move_chan(c);
    CHECK_EQ(chan_read(c, b, sizeof b), 0);
    CFIFOCTR = 0;
}

/* a program just started: its variables as the linker leaves them, the
 * hardware and the RAM note as they are */
static void new_program(int want_civ, int want_audio)
{
    running = civ_on = audio_on = 0;
    configuration = 0;
    vbus_stable = 0;
    state = USB_NO_CABLE;
    chan_empty(&con);
    chan_empty(&civ);
    con.line_state = civ.line_state = 0;
    con.pipe_out = PIPE_OUT;
    con.line_coding[0] = 0;
    audio_alt = 0;
    stats = (struct usb_stats){ 0 };
    usb_civ_enable(want_civ);
    usb_audio_enable(want_audio, 0);
}

/* set up by a PC at address 5, the port open, 9600 baud's first byte */
static void connected(int with_civ, int with_audio)
{
    memset(note_mem, 0, sizeof note_mem);
    REG16(0xFCFE320C) = 0;              /* P3_9 low: a cable */
    new_program(with_civ, with_audio);
    start_afresh();
    P7 |= UPWS;
    SYSCFG0 |= DPRPU;
    INTSTS0 = VBSTS | 3 << 4;
    USBADDR = 5;
    vbus_stable = 2;
    configuration = 1;
    con.line_state = 3;
    con.line_coding[0] = 0x80;
    state = USB_OPEN;
}

static int attached(void) { return (SYSCFG0 & DPRPU) && (P7 & UPWS) && !(STBCR7 & MSTP71); }

/* the next program did not go on: it started afresh, detached first */
static void check_afresh(void)
{
    CHECK_EQ(stats.kept, 0);
    CHECK_EQ(configuration, 0);
    CHECK_EQ(SYSCFG0 & DPRPU, 0);
    CHECK_EQ(P7 & UPWS, 0);
    CHECK_EQ(SYSCFG0, UPLLE | USBE);
    CHECK_EQ(running, 1);
    CHECK_EQ(state, USB_NO_CABLE);
    CHECK_EQ(USB_NOTE->magic, 0);
}

int main(void)
{
    dcp_packets();
    late_packet(0);
    late_packet(1);
    /* ShackBox to an app: BOOT.BIN between them, the PC sees nothing */
    connected(0, 0);
    con.tx_busy = 1;                    /* a packet the PC has not taken */
    con.zlp_due = 1;
    CHECK_EQ(usb_pass_on(), 1);
    CHECK(attached());
    CHECK_EQ(running, 0);
    CHECK_EQ(usb_write("x", 1), 0);     /* nothing more is queued */
    uint32_t t = host_ticks;
    usb_flush(100);
    CHECK(host_ticks - t < 1000);       /* and nothing waits for it */
    CHECK_EQ(usb_pass_on(), 0);         /* once: the note stays as it is */
    CHECK_EQ(USB_NOTE->magic, NOTE_MAGIC);

    new_program(0, 0);
    usb_init_between();
    CHECK(attached());
    CHECK_EQ(stats.kept, 1);
    CHECK_EQ(USB_NOTE->magic, 0);       /* good once */
    CHECK_EQ(usb_state(), USB_OPEN);
    CHECK_EQ(usb_pass_on(), 1);

    new_program(0, 0);
    usb_init();
    CHECK(attached());
    CHECK_EQ(stats.kept, 1);
    CHECK_EQ(usb_stats()->address, 5);
    CHECK_EQ(usb_state(), USB_OPEN);
    CHECK_EQ(con.line_state, 3);
    CHECK_EQ(con.line_coding[0], 0x80);
    CHECK_EQ(con.tx_busy, 1);
    CHECK_EQ(con.zlp_due, 1);
    CHECK_EQ(con.pipe_out, PIPE_OUT);
    CHECK_EQ(usb_write("ok", 2), 2);
    usb_poll();
    CHECK_EQ(usb_state(), USB_OPEN);
    CHECK(attached());

    /* no program has the port open: kept too, and said so */
    connected(0, 0);
    con.line_state = 0;
    CHECK_EQ(usb_pass_on(), 1);
    new_program(0, 0);
    usb_init();
    CHECK_EQ(usb_state(), USB_CONFIGURED);
    CHECK_EQ(stats.kept, 1);

    /* with the CI-V port and audio: BOOT.BIN, which has neither, passes
     * them on; the same program goes on, one without them starts afresh */
    for (int same = 0; same < 2; same++) {
        connected(1, 1);
        audio_alt = 1;
        civ.line_state = 1;
        CHECK_EQ(usb_pass_on(), 1);
        new_program(0, 0);
        usb_init_between();
        CHECK_EQ(stats.kept, 1);
        CHECK_EQ(con.pipe_out, PIPE_OUT_A);
        CHECK_EQ(usb_pass_on(), 1);
        new_program(same, same);
        usb_init();
        if (!same) {
            check_afresh();
            CHECK_EQ(civ_on, 0);
            CHECK_EQ(audio_on, 0);
            CHECK_EQ(con.pipe_out, PIPE_OUT);
            continue;
        }
        CHECK_EQ(stats.kept, 1);
        CHECK_EQ(civ_on, 1);
        CHECK_EQ(audio_on, 1);
        CHECK_EQ(audio_alt, 1);
        CHECK_EQ(civ.line_state, 1);
        CHECK_EQ(con.pipe_out, PIPE_OUT_A);
    }
    /* and a program that wants more than the PC sees */
    connected(0, 0);
    usb_pass_on();
    new_program(1, 0);
    usb_init();
    check_afresh();
    CHECK_EQ(civ_on, 1);

    /* anything not as the note says: afresh */
    for (int what = 0; what < 9; what++) {
        connected(0, 0);
        CHECK_EQ(usb_pass_on(), 1);
        switch (what) {
        case 0: USBADDR = 6; break;                     /* another address */
        case 1: INTSTS0 = VBSTS | 1 << 4; break;        /* a bus reset */
        case 2: INTSTS0 = 3 << 4; break;                /* the hub's port off */
        case 3: SYSCFG0 &= ~DPRPU; break;
        case 4: SUSPMODE = 0; break;
        case 5: P7 &= ~UPWS; break;
        case 6: REG16(0xFCFE320C) = VBUS; break;        /* the cable pulled */
        case 7: note_mem[9] ^= 1; break;                /* the note damaged */
        case 8: memset(note_mem, 0, sizeof note_mem); break;
        }
        new_program(0, 0);
        usb_init();
        check_afresh();
    }
    /* every single bit of the note */
    for (unsigned bit = 0; bit < 8 * sizeof(struct usb_note); bit++) {
        connected(0, 0);
        usb_pass_on();
        note_mem[bit / 8] ^= 1u << bit % 8;
        new_program(0, 0);
        usb_init();
        CHECK_EQ(stats.kept, 0);
        CHECK_EQ(USB_NOTE->magic, 0);
    }
    /* suspended by the PC meanwhile: still ours */
    connected(0, 0);
    usb_pass_on();
    INTSTS0 = VBSTS | 7 << 4;
    new_program(0, 0);
    usb_init();
    CHECK_EQ(stats.kept, 1);

    /* a note and USB0 without its clock (an older BOOT.BIN stopped it): the
     * registers are not touched before the clock is on */
    connected(0, 0);
    usb_pass_on();
    STBCR7 |= MSTP71;
    new_program(0, 0);
    usb_init();
    CHECK_EQ(stats.kept, 0);
    CHECK_EQ(running, 1);
    CHECK_EQ(STBCR7 & MSTP71, 0);

    /* not set up by a PC, or no cable: nothing to keep, stopped as before */
    connected(0, 0);
    configuration = 0;
    CHECK_EQ(usb_pass_on(), 0);
    CHECK_EQ(USB_NOTE->magic, 0);
    CHECK_EQ(running, 0);
    CHECK_EQ(SYSCFG0, 0);
    CHECK_EQ(P7 & UPWS, 0);
    CHECK_EQ(STBCR7 & MSTP71, MSTP71);
    connected(0, 0);
    REG16(0xFCFE320C) = VBUS;
    CHECK_EQ(usb_pass_on(), 0);
    CHECK_EQ(USB_NOTE->magic, 0);

    /* usb_stop() leaves no note: "restart" and a stopped program */
    connected(0, 0);
    usb_stop();
    CHECK_EQ(USB_NOTE->magic, 0);
    new_program(0, 0);
    usb_init();
    CHECK_EQ(stats.kept, 0);
    CHECK_EQ(SYSCFG0, UPLLE | USBE);

    CHECK(sizeof(struct usb_note) <= RAM_HANDOVER - RAM_USB_NOTE);
    return check_done("test_usb_pass");
}
