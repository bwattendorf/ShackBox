/* A USB serial port (CDC-ACM) on the IC-705's USB socket: USB0 of the
 * RZ/A1H in function mode, polled.
 *
 * The path to the socket (service manual p87, MAIN UNIT 8/8):
 *
 *   socket - MAX14656 - TUSB2046 hub - port 2: USB0 (USB_0P/0M, VBUS0)
 *                                   - port 4: PCM2901 audio codec
 *
 * - P3_9 (VBUS) is the socket's VBUS, low with a cable in;
 * - P7_13 (UPWS), output high, switches the hub's 3.3 V (USB3R3V) on. The
 *   stock firmware does that only while P3_9 is low, and so does this;
 * - the hub is a USB 1.1 hub: USB0 runs at full speed, 64-byte packets;
 * - VBUS0 at USB0 comes up once the host has set the hub up and switched
 *   its port 2 on. Then D+ is pulled up (SYSCFG0.DPRPU) and the host
 *   enumerates USB0;
 * - the MAX14656 needs no set-up: the stock firmware never addresses it.
 *
 * USB0's start-up is the stock firmware's (seen in the emulator): STBCR7
 * bit 1 cleared, BUSWAIT = 3, SUSPMODE = 0, SYSCFG0.UPLLE (48 MHz on
 * USB_X1, UCKSEL = 0), wait, SUSPMODE.SUSM, SYSCFG0.USBE. Register use as
 * the Linux renesas_usbhs driver on the RZ/A1: the hardware answers
 * SET_ADDRESS itself. CFIFO in 32-bit mode; a packet's last 1 to 3 bytes
 * go in as the stock firmware writes them (fifo_put).
 *
 * Pipes: DCP (endpoint 0), pipe 1 bulk OUT (EP1), pipe 2 bulk IN (EP2),
 * pipe 6 interrupt IN (EP3, the CDC notification endpoint, never used).
 *
 * With the CI-V port (usb_civ_enable, before usb_init: SET > Function >
 * CI-V USB, docs/CIV.md) the device is two CDC-ACM functions
 * (usb_desc.h), and the second has pipe 3 bulk OUT (EP4), pipe 4 bulk IN
 * (EP5) and pipe 7 interrupt IN (EP6, never used). Without it, everything
 * here is as it always was.
 *
 * With USB audio (usb_audio_enable, before usb_init: SET > Function > USB
 * Audio, docs/USB_AUDIO.md) a USB Audio 1.0 function follows: the receive
 * audio to the PC on an isochronous IN endpoint (EP7). Only pipes 1 and 2
 * can be isochronous, and the console has both: with audio its bulk OUT
 * (EP1, the same endpoint for the PC) moves to pipe 5, and pipe 1 is the
 * audio's, double-buffered (buffers 12-13), so two packets wait for the
 * PC and usb_poll() may be up to 2 ms late. The PC opens the stream with
 * SET_INTERFACE (alternate setting 1) and closes it with 0. Nothing is
 * ever read from the PC on it: there is no audio OUT endpoint. */
#include <stdint.h>
#include "board.h"
#include "usb.h"
#include "usb_desc.h"
#include "usb_pkt.h"
#include "lib.h"


#define STBCR7   REG8(0xFCFE0430)
#define MSTP71   (1u << 1)              /* USB0 */

#define P7       REG16(0xFCFE301C)
#define PM7      REG16(0xFCFE331C)
#define PMC7     REG16(0xFCFE341C)
#define PPR3     REG16(0xFCFE320C)
#define PIBC3    REG16(0xFCFE700C)
#define UPWS     (1u << 13)             /* P7_13 */
#define VBUS     (1u << 9)              /* P3_9, low = cable in */

#define USB0      0xE8010000u
#define SYSCFG0   REG16(USB0 + 0x00)
#define BUSWAIT   REG16(USB0 + 0x02)
#define SYSSTS0   REG16(USB0 + 0x04)
#define DVSTCTR0  REG16(USB0 + 0x08)
#define CFIFO     REG32(USB0 + 0x14)
#define CFIFO_H   REG16(USB0 + 0x16)    /* 16 bits into the 32-bit port */
#define CFIFO_B3  REG8(USB0 + 0x17)     /* 8 bits */
#define CFIFOSEL  REG16(USB0 + 0x20)
#define CFIFOCTR  REG16(USB0 + 0x22)
#define INTENB0   REG16(USB0 + 0x30)
#define INTENB1   REG16(USB0 + 0x32)
#define BRDYENB   REG16(USB0 + 0x36)
#define NRDYENB   REG16(USB0 + 0x38)
#define BEMPENB   REG16(USB0 + 0x3A)
#define SOFCFG    REG16(USB0 + 0x3C)
#define INTSTS0   REG16(USB0 + 0x40)
#define BRDYSTS   REG16(USB0 + 0x46)
#define NRDYSTS   REG16(USB0 + 0x48)
#define BEMPSTS   REG16(USB0 + 0x4A)
#define USBADDR   REG16(USB0 + 0x50)
#define USBREQ    REG16(USB0 + 0x54)
#define USBVAL    REG16(USB0 + 0x56)
#define USBINDX   REG16(USB0 + 0x58)
#define USBLENG   REG16(USB0 + 0x5A)
#define DCPMAXP   REG16(USB0 + 0x5E)
#define DCPCTR    REG16(USB0 + 0x60)
#define PIPESEL   REG16(USB0 + 0x64)
#define PIPECFG   REG16(USB0 + 0x68)
#define PIPEBUF   REG16(USB0 + 0x6A)
#define PIPEMAXP  REG16(USB0 + 0x6C)
#define PIPEPERI  REG16(USB0 + 0x6E)
#define PIPECTR(n) REG16(USB0 + 0x70 + 2 * ((n) - 1))
#define SUSPMODE  REG16(USB0 + 0x102)

#define USBE   (1u << 0)
#define UPLLE  (1u << 1)
#define DPRPU  (1u << 4)
#define SUSM   (1u << 14)

#define VBINT  (1u << 15)
#define DVST   (1u << 12)
#define CTRT   (1u << 11)
#define VBSTS  (1u << 7)
#define VALID  (1u << 3)
#define DVSQ(s) (((s) >> 4) & 7)
#define CTSQ(s) ((s) & 7)

#define MBW32  (2u << 10)
#define MBW_MASK (3u << 10)
#define ISEL   (1u << 5)
#define BVAL   (1u << 15)
#define BCLR   (1u << 14)
#define FRDY   (1u << 13)
#define DTLN(c) ((c) & 0xFFF)

#define PID_NAK   0u
#define PID_BUF   1u
#define PID_STALL 2u
#define CCPL      (1u << 2)
#define SQCLR     (1u << 8)
#define SQSET     (1u << 7)             /* the next packet DATA1 */
#define ACLRM     (1u << 9)

#define TYPE_BULK (1u << 14)
#define TYPE_INT  (2u << 14)
#define TYPE_ISO  (3u << 14)
#define DBLB      (1u << 9)             /* double buffer */
#define SHTNAK    (1u << 7)
#define DIR_IN    (1u << 4)

#define PIPE_OUT  1
#define PIPE_IN   2
#define PIPE_NOTE 6
#define PIPE_OUT2 3                     /* the CI-V port's */
#define PIPE_IN2  4
#define PIPE_NOTE2 7
#define PIPE_AUDIO 1                    /* USB audio's: isochronous IN (pipes 1, 2 only) */
#define PIPE_OUT_A 5                    /* the console's OUT, with USB audio */
#define EP_OUT    USB_EP_OUT
#define EP_IN     USB_EP_IN
#define EP_NOTE   USB_EP_NOTE
#define MAXP      USB_MAXP

static const uint8_t str_langs[4] = { 4, 3, 0x09, 0x04 };

/* ------------------------------------------------------------- state */

static enum usb_state state;
static struct usb_stats stats;
static uint8_t configuration;
static uint32_t vbus_since;
static int vbus_stable;
static int civ_asked;                   /* usb_civ_enable(): from the next usb_init() */
static int civ_on;                      /* the CI-V port, since usb_init() */
static int audio_asked;                 /* usb_audio_enable(): from the next usb_init() */
static int audio_on;                    /* USB audio, since usb_init() */
static int (*audio_pull)(uint8_t *pkt, int max);
static uint8_t audio_alt;               /* the streaming interface's setting: 1 streaming */

/* a serial port: its pipes and its queues (sizes powers of two) */
struct chan {
    uint8_t pipe_out, pipe_in, ep_out, ep_in;
    uint8_t *rxq, *txq;
    unsigned rx_size, tx_size;
    unsigned rx_head, rx_tail, tx_head, tx_tail;
    int tx_busy;                        /* a packet waits in the IN pipe's buffer */
    int rx_due;                         /* a packet came (its BRDY is cleared) and is not fetched yet */
    int zlp_due;                        /* the last packet a full one: a zero-length one ends it */
    uint16_t line_state;
    uint8_t line_coding[7];
    uint32_t *rx_count, *tx_count;
};

#define RX_SIZE 1024
#define TX_SIZE 4096
#define CIV_RX_SIZE 256
#define CIV_TX_SIZE 512
static uint8_t rxq[RX_SIZE], txq[TX_SIZE];
static uint8_t civ_rxq[CIV_RX_SIZE], civ_txq[CIV_TX_SIZE];
static struct chan con = {
    PIPE_OUT, PIPE_IN, EP_OUT & 0xF, EP_IN & 0xF, rxq, txq, RX_SIZE, TX_SIZE,
    .line_coding = { 0x00, 0xC2, 0x01, 0x00, 0, 0, 8 },     /* 115200 8N1 */
    .rx_count = &stats.rx, .tx_count = &stats.tx,
};
static struct chan civ = {
    PIPE_OUT2, PIPE_IN2, USB_EP_OUT2 & 0xF, USB_EP_IN2 & 0xF, civ_rxq, civ_txq, CIV_RX_SIZE, CIV_TX_SIZE,
    .line_coding = { 0x00, 0xC2, 0x01, 0x00, 0, 0, 8 },
    .rx_count = &stats.civ_rx, .tx_count = &stats.civ_tx,
};

static uint32_t ms_since(uint32_t t)
{
    return (ticks() - t) / TICKS_PER_MS;
}

static void wait_us(uint32_t us)
{
    uint32_t t = ticks();

    while (ticks() - t < us * (TICKS_PER_MS / 1000))
        ;
}

/* clear INTSTS0 bits: write 0 to them, 1 to the others */
static void int_clear(uint16_t bits)
{
    INTSTS0 = (uint16_t)~bits;
}

/* CFIFO to pipe @n; for the DCP, @write sets the direction */
static int fifo_select(int n, int write)
{
    uint16_t sel = MBW32 | (write ? ISEL : 0) | n;
    uint32_t t = ticks();

    CFIFOSEL = sel;
    /* the time first, then the register: a task that took the CPU between
     * the two would otherwise end the wait for something long there */
    for (;;) {
        int late = ms_since(t) > 5;

        if ((CFIFOSEL & (ISEL | 0xF)) == (sel & (ISEL | 0xF)))
            return 0;
        if (late)
            return -1;
    }
}

static int fifo_ready(int timeout_ms)
{
    uint32_t t = ticks();

    for (;;) {
        int late = ms_since(t) >= (uint32_t)timeout_ms;     /* first, as in fifo_select() */

        if (CFIFOCTR & FRDY)
            return 0;
        if (late)
            return -1;
    }
}

/* write one packet (n <= the pipe's maximum) into the selected pipe; a
 * short one is sent with BVAL */
static void fifo_put(const uint8_t *p, int n, int maxp)
{
    int i = 0;

    for (; i + 4 <= n; i += 4)
        CFIFO = p[i] | p[i + 1] << 8 | p[i + 2] << 16 | (uint32_t)p[i + 3] << 24;
    /* The last 1 to 3 bytes. In 32-bit mode a narrower access goes to the
     * port's top end: one byte at CFIFO + 3, two at CFIFO + 2, as the stock
     * firmware writes them; at CFIFO + 0 or + 1 they do not arrive as such.
     * Three bytes do not go in that way (two, then one, is not taken on the
     * radio): for them the port goes to 8-bit mode, as Renesas's own code
     * does it, the bytes at CFIFO + 3, then back to 32 bits. */
    if (n - i == 3) {
        uint16_t sel = CFIFOSEL;

        CFIFOSEL = sel & ~MBW_MASK;
        for (int k = 0; k < 100 && (CFIFOSEL & MBW_MASK); k++)
            ;
        CFIFO_B3 = p[i];
        CFIFO_B3 = p[i + 1];
        CFIFO_B3 = p[i + 2];
        if (n < maxp)
            CFIFOCTR = BVAL;
        CFIFOSEL = sel;
        return;
    }
    if (n - i == 2)
        CFIFO_H = p[i] | p[i + 1] << 8;
    else if (n - i == 1)
        CFIFO_B3 = p[i];
    if (n < maxp)
        CFIFOCTR = BVAL;
}

static int fifo_get(uint8_t *p, int max)
{
    int n = DTLN(CFIFOCTR);

    if (n == 0) {
        CFIFOCTR = BCLR;                /* a zero-length packet */
        return 0;
    }
    if (n > max)
        n = max;
    for (int i = 0; i < n; i += 4) {
        uint32_t w = CFIFO;

        for (int j = 0; j < 4 && i + j < n; j++)
            p[i + j] = w >> (8 * j);
    }
    return n;
}

/* ------------------------------------------------------- control pipe */

static void dcp_stall(void)
{
    DCPCTR = PID_STALL;
}

/* status stage, or a request without data: done */
static void dcp_done(void)
{
    DCPCTR = PID_BUF | CCPL;
}

/* the next packet of a control read, as the stock firmware does it: the
 * DCP's buffer empty (BEMP), the flag cleared, the DCP selected again. FRDY
 * alone, without selecting again, does not come back on the radio.
 *
 * Never on BEMP alone: a BEMP that came late, after FRDY had already let the
 * packet before go in, would let the next one be written over it. Only
 * answers of three packets and more could meet it: the configuration with
 * the CI-V port (141 bytes) or USB audio (174), not the console's (75).
 * FRDY without BEMP counts after 2 ms, as before. */
static int dcp_next(int timeout_ms)
{
    uint32_t t = ticks();
    int empty = 0;

    for (;;) {
        if (BEMPSTS & 1) {
            BEMPSTS = (uint16_t)~1u;
            empty = 1;
        }
        if (!fifo_select(0, 1) && (CFIFOCTR & FRDY) && (empty || ms_since(t) >= 2)) {
            BEMPSTS = (uint16_t)~1u;
            return 0;
        }
        if (ms_since(t) >= (uint32_t)timeout_ms) {
            stats.timeouts++;
            return -1;
        }
    }
}

/* control read: send @n bytes (at most what the host asked for) */
static void dcp_send(const uint8_t *p, int n)
{
    int want = USBLENG;

    if (n > want)
        n = want;
    if (fifo_select(0, 1)) {
        dcp_stall();
        return;
    }
    /* as the stock firmware: buffer cleared, the first packet in, then
     * BUF with the data stage's toggle set to DATA1 (the hardware does not
     * do it after a SETUP: without it the host drops the packet as a
     * repeat and gives up, "Code 43") */
    CFIFOCTR = BCLR;
    for (int off = 0;; ) {
        int k = n - off > 64 ? 64 : n - off;

        if (off && dcp_next(50))        /* the host stopped asking */
            return;
        fifo_put(p + off, k, 64);
        if (!off) {
            BEMPSTS = (uint16_t)~1u;
            DCPCTR = SQSET | PID_BUF;
        }
        off += k;
        if (k < 64 || off >= want)
            return;                     /* short packet, or all asked for */
        if (off >= n) {                 /* a whole packet ended the data: */
            if (!dcp_next(50))          /* a zero-length packet ends it */
                CFIFOCTR = BVAL;
            return;
        }
    }
}

/* control write: receive the data stage */
static int dcp_receive(uint8_t *p, int max)
{
    int n = 0, want = USBLENG;

    if (fifo_select(0, 0))
        return -1;
    BRDYSTS = (uint16_t)~1u;
    DCPCTR = SQSET | PID_BUF;           /* the data stage starts with DATA1 */
    while (n < want) {
        uint32_t t = ticks();

        while (!(BRDYSTS & 1))          /* a packet in the DCP's buffer */
            if (ms_since(t) >= 50) {
                stats.timeouts++;
                return -1;
            }
        BRDYSTS = (uint16_t)~1u;
        if (fifo_select(0, 0) || fifo_ready(5))
            return -1;
        n += fifo_get(p + n, max - n);
        if (n >= max)
            break;
    }
    return n;
}

static void string_desc(const char *s)
{
    uint8_t d[2 + 2 * 32];
    int n = 0;

    while (s[n] && n < 32) {
        d[2 + 2 * n] = s[n];
        d[3 + 2 * n] = 0;
        n++;
    }
    d[0] = 2 + 2 * n;
    d[1] = 3;
    dcp_send(d, d[0]);
}

static int running;                     /* between usb_init() and usb_stop() */

/* usb_pass_on()'s note to the next program */
struct usb_note {
    uint32_t magic;
    uint8_t size, flags;                /* sizeof; desc_flags() */
    uint8_t address, audio_alt;
    uint16_t con_line, civ_line;        /* DTR and RTS */
    uint8_t con_coding[7], civ_coding[7];
    uint8_t busy;                       /* bit 0, 1: a packet waits in the IN pipe (console, CI-V); 2, 3: in the OUT pipe */
    uint8_t zlp;                        /* the same: a zero-length packet is due */
    uint32_t crc;                       /* CRC-32 of everything before it */
};
#define NOTE_MAGIC 0x4B425355u          /* "USBK" */
#ifndef USB_NOTE
#define USB_NOTE ((struct usb_note *)RAM_USB_NOTE)
#endif
#define NOTE_CRC(n) crc32((n), (uint32_t)((const uint8_t *)&(n)->crc - (const uint8_t *)(n)))

static void pipe_setup(int n, uint16_t cfg, uint16_t buf, uint16_t maxp, uint16_t ctr_pid)
{
    PIPECTR(n) = PID_NAK;
    PIPESEL = n;
    PIPECFG = cfg;
    PIPEBUF = buf;
    PIPEMAXP = maxp;
    PIPEPERI = 0;
    PIPESEL = 0;
    PIPECTR(n) = ACLRM;                 /* empty the buffer */
    PIPECTR(n) = 0;
    PIPECTR(n) = SQCLR;                 /* DATA0 */
    PIPECTR(n) = ctr_pid;
}

static void chan_empty(struct chan *c)
{
    c->rx_head = c->rx_tail = c->tx_head = c->tx_tail = 0;
    c->zlp_due = 0;
    c->tx_busy = 0;
    c->rx_due = 0;
}

static void pipes_on(void)
{
    /* buffers: 64 bytes each (BUFSIZE 0), numbers 8 and 9; pipe 6 has its own */
    /* no SHTNAK: it would set the OUT pipe to NAK after each short packet.
     * Pipe 6's buffer is number 4, as the stock firmware's (0 to 3 are the
     * DCP's) */
    pipe_setup(con.pipe_out, TYPE_BULK | (EP_OUT & 0xF), 0 << 10 | 8, MAXP, PID_BUF);
    pipe_setup(PIPE_IN, TYPE_BULK | DIR_IN | (EP_IN & 0xF), 0 << 10 | 9, MAXP, PID_BUF);
    pipe_setup(PIPE_NOTE, TYPE_INT | DIR_IN | (EP_NOTE & 0xF), 0 << 10 | 4, 8, PID_NAK);
    BRDYSTS = (uint16_t)~(1u << con.pipe_out);
    BEMPSTS = (uint16_t)~(1u << PIPE_IN);
    con.tx_busy = con.rx_due = 0;
    if (civ_on) {
        /* the CI-V port the same way: buffers 10 and 11 after the
         * console's; pipe 7's is number 5 (the interrupt pipes 6..9 have
         * 4..7). Not seen on the radio yet: docs/CIV.md */
        pipe_setup(PIPE_OUT2, TYPE_BULK | (USB_EP_OUT2 & 0xF), 0 << 10 | 10, MAXP, PID_BUF);
        pipe_setup(PIPE_IN2, TYPE_BULK | DIR_IN | (USB_EP_IN2 & 0xF), 0 << 10 | 11, MAXP, PID_BUF);
        pipe_setup(PIPE_NOTE2, TYPE_INT | DIR_IN | (USB_EP_NOTE2 & 0xF), 0 << 10 | 5, 8, PID_NAK);
        BRDYSTS = (uint16_t)~(1u << PIPE_OUT2);
        BEMPSTS = (uint16_t)~(1u << PIPE_IN2);
        civ.tx_busy = civ.rx_due = 0;
    }
    if (audio_on) {
        /* the audio's: isochronous IN, double-buffered 64-byte blocks
         * (buffers 12 and 13, after the CI-V port's), every frame
         * (PIPEPERI 0); NAK until the PC opens the stream. Not seen on the
         * radio yet: docs/USB_AUDIO.md */
        pipe_setup(PIPE_AUDIO, TYPE_ISO | DBLB | DIR_IN | (USB_EP_AUDIO & 0xF), 0 << 10 | 12,
                   USB_AUDIO_MAXP, PID_NAK);
        audio_alt = 0;
    }
}

static void pipes_off(void)
{
    PIPECTR(con.pipe_out) = PID_NAK;
    PIPECTR(PIPE_IN) = PID_NAK;
    PIPECTR(PIPE_NOTE) = PID_NAK;
    chan_empty(&con);
    if (civ_on) {
        PIPECTR(PIPE_OUT2) = PID_NAK;
        PIPECTR(PIPE_IN2) = PID_NAK;
        PIPECTR(PIPE_NOTE2) = PID_NAK;
    }
    chan_empty(&civ);
    if (audio_on)
        PIPECTR(PIPE_AUDIO) = PID_NAK;
    audio_alt = 0;
}

/* the layout the host sees (usb_desc.h) */
static int desc_flags(void)
{
    return (civ_on ? USB_DESC_CIV : 0) | (audio_on ? USB_DESC_AUDIO : 0);
}

/* USB audio's streaming interface (wIndex) */
static int is_audio_as(uint16_t idx)
{
    return audio_on && (idx & 0xFF) == usb_audio_if(desc_flags()) + 1;
}

/* the PC opens (1) or closes (0) the stream: the pipe emptied either way */
static void audio_set_alt(int alt)
{
    PIPECTR(PIPE_AUDIO) = PID_NAK;
    PIPECTR(PIPE_AUDIO) = ACLRM;
    PIPECTR(PIPE_AUDIO) = 0;
    audio_alt = (uint8_t)alt;
    if (alt) {
        PIPECTR(PIPE_AUDIO) = PID_BUF;
        stats.audio_starts++;
    }
}

/* the port a class request is for: its interface (wIndex) */
static struct chan *chan_of(uint16_t idx)
{
    return civ_on && (idx & 0xFF) == USB_CIV_IF ? &civ : &con;
}

static void setup_packet(void)
{
    uint16_t req = USBREQ, val = USBVAL, idx = USBINDX;
    uint8_t type = req & 0xFF, r = req >> 8;
    uint8_t b[8];
    struct chan *c;
    const char *s;
    int len;

    stats.setups++;
    switch (type << 8 | r) {
    case 0x8006:                        /* GET_DESCRIPTOR */
        switch (val >> 8) {
        case 1:
            dcp_send(usb_desc_device(desc_flags()), 18);
            return;
        case 2: {
            const uint8_t *d = usb_desc_config(desc_flags(), &len);

            dcp_send(d, len);
            return;
        }
        case 3:
            if ((val & 0xFF) == 0)
                dcp_send(str_langs, sizeof str_langs);
            else if ((s = usb_desc_string(desc_flags(), val & 0xFF)))
                string_desc(s);
            else
                dcp_stall();
            return;
        }
        dcp_stall();                    /* device qualifier and others: full speed only */
        return;
    case 0x0005:                        /* SET_ADDRESS: the hardware does it */
        dcp_done();
        return;
    case 0x0009:                        /* SET_CONFIGURATION */
        if (val > 1) {
            dcp_stall();
            return;
        }
        configuration = val;
        if (val)
            pipes_on();
        else
            pipes_off();
        con.line_state = civ.line_state = 0;
        dcp_done();
        return;
    case 0x8008:                        /* GET_CONFIGURATION */
        b[0] = configuration;
        dcp_send(b, 1);
        return;
    case 0x8000:                        /* GET_STATUS: device */
        b[0] = 1;                       /* self powered */
        b[1] = 0;
        dcp_send(b, 2);
        return;
    case 0x8100:                        /* interface */
    case 0x8200:                        /* endpoint */
        b[0] = b[1] = 0;
        dcp_send(b, 2);
        return;
    case 0x0201:                        /* CLEAR_FEATURE (endpoint halt) */
        for (int k = 0; k < 1 + civ_on; k++) {
            c = k ? &civ : &con;
            if ((idx & 0x7F) == c->ep_out || (idx & 0x7F) == c->ep_in) {
                int n = (idx & 0x7F) == c->ep_out ? c->pipe_out : c->pipe_in;

                PIPECTR(n) = PID_NAK;
                PIPECTR(n) = SQCLR;
                PIPECTR(n) = PID_BUF;
            }
        }
        dcp_done();
        return;
    case 0x010B:                        /* SET_INTERFACE */
        if (is_audio_as(idx)) {         /* USB audio: open or close the stream */
            if (val > 1) {
                dcp_stall();
                return;
            }
            audio_set_alt(val);
        }
        dcp_done();
        return;
    case 0x0203:                        /* SET_FEATURE (endpoint halt) */
    case 0x0003:                        /* SET_FEATURE (device) */
    case 0x0001:                        /* CLEAR_FEATURE (device) */
        dcp_done();
        return;
    case 0x810A:                        /* GET_INTERFACE */
        b[0] = is_audio_as(idx) ? audio_alt : 0;
        dcp_send(b, 1);
        return;
    case 0x2201:                        /* audio SET_CUR, endpoint: the sampling rate */
        if (audio_on && (idx & 0xFF) == USB_EP_AUDIO) {
            /* one rate only, and no control said to be there (usb_desc.c):
             * a host that sets it anyway is answered, the value let go */
            dcp_receive(b, 3);
            return;                     /* the status stage comes as CTRT */
        }
        break;
    case 0xA281:                        /* audio GET_CUR, endpoint: the sampling rate */
        if (audio_on && (idx & 0xFF) == USB_EP_AUDIO) {
            b[0] = USB_AUDIO_RATE & 0xFF;
            b[1] = (USB_AUDIO_RATE >> 8) & 0xFF;
            b[2] = USB_AUDIO_RATE >> 16;
            dcp_send(b, 3);
            return;
        }
        break;
    case 0x2120:                        /* CDC SET_LINE_CODING */
        c = chan_of(idx);
        if (dcp_receive(b, 7) == 7)
            for (int i = 0; i < 7; i++)
                c->line_coding[i] = b[i];
        return;                         /* the status stage comes as CTRT */
    case 0xA121:                        /* CDC GET_LINE_CODING */
        dcp_send(chan_of(idx)->line_coding, 7);
        return;
    case 0x2122:                        /* CDC SET_CONTROL_LINE_STATE */
        c = chan_of(idx);
        c->line_state = val;
        /* the CI-V port: a program opening or closing it. What was queued
         * for the last one goes (a reply nobody read would greet the next
         * program). DTR and RTS key nothing here. */
        if (c == &civ)
            civ.tx_tail = civ.tx_head;
        dcp_done();
        return;
    case 0x2123:                        /* CDC SEND_BREAK */
        dcp_done();
        return;
    }
    dcp_stall();
}

/* --------------------------------------------------------------- data */

static void move_chan(struct chan *c)
{
    unsigned out = 1u << c->pipe_out, in = 1u << c->pipe_in;

    /* host to us: a packet is in when the pipe's BRDY is set (as the stock
     * firmware and Linux's renesas_usbhs wait for it); then FRDY comes a
     * few microseconds after the pipe is selected. Not there in time: the
     * packet stays due for the next turn. BRDY does not come again for it,
     * and until it is fetched the PC can send nothing more. */
    while ((c->rx_due || (BRDYSTS & out)) && c->rx_size - (c->rx_head - c->rx_tail) >= MAXP) {
        uint8_t p[MAXP];
        int n;

        if (!c->rx_due) {
            BRDYSTS = (uint16_t)~out;
            c->rx_due = 1;
        }
        if (fifo_select(c->pipe_out, 0) || fifo_ready(2)) {
            if (c->rx_due == 1) {       /* counted once ("info") */
                c->rx_due = 2;
                stats.late++;
            }
            break;
        }
        c->rx_due = 0;                  /* before the buffer is emptied: the next packet's BRDY is its own */
        n = fifo_get(p, MAXP);
        for (int i = 0; i < n; i++)
            c->rxq[c->rx_head++ & (c->rx_size - 1)] = p[i];
        *c->rx_count += n;
    }
    /* us to the host: a packet at a time, the next once the buffer is
     * empty again (BEMP) */
    if (c->tx_busy && (BEMPSTS & in)) {
        BEMPSTS = (uint16_t)~in;
        c->tx_busy = 0;
    }
    if (!c->tx_busy && usb_next_in_len(c->tx_head - c->tx_tail, c->zlp_due, MAXP) >= 0) {
        uint8_t p[MAXP];
        int n = 0;

        if (fifo_select(c->pipe_in, 1) || fifo_ready(2))
            return;
        while (n < MAXP && c->tx_tail != c->tx_head)
            p[n++] = c->txq[c->tx_tail++ & (c->tx_size - 1)];
        BEMPSTS = (uint16_t)~in;
        fifo_put(p, n, MAXP);           /* n 0: BVAL alone, a zero-length packet */
        c->zlp_due = n == MAXP;
        c->tx_busy = 1;
        *c->tx_count += n;
    }
}

/* USB audio to the PC: a packet into each free buffer of the pipe (two:
 * double-buffered), never waiting; none ready (still filling), nothing
 * written: the PC gets an empty packet that frame */
static void move_audio(void)
{
    for (int k = 0; k < 2; k++) {
        uint8_t p[USB_AUDIO_MAXP];
        int n;

        int ready = 0;

        if (fifo_select(PIPE_AUDIO, 1))
            return;
        /* FRDY a few microseconds after the selection, if a buffer is
         * free; a few reads of the register, not fifo_ready()'s
         * milliseconds: with both buffers waiting for the PC it stays 0 */
        for (int i = 0; i < 64 && !ready; i++)
            ready = (CFIFOCTR & FRDY) != 0;
        if (!ready)
            return;
        n = audio_pull ? audio_pull(p, sizeof p) : 0;
        if (n <= 0)
            return;
        fifo_put(p, n & ~1, USB_AUDIO_MAXP);
        stats.audio_packets++;
        stats.audio_bytes += n & ~1;
    }
}

static void move_data(void)
{
    move_chan(&con);
    if (civ_on)
        move_chan(&civ);
    if (audio_on && audio_alt)
        move_audio();
}

/* ------------------------------------------------------------- public */

/* USB0 is on, attached and set up by the PC at @address, as usb_pass_on()
 * left it; the clock first: without it the registers cannot be read */
static int still_attached(uint8_t address)
{
    unsigned sq;

    if ((STBCR7 & MSTP71) || !(P7 & UPWS) || (PPR3 & VBUS))
        return 0;
    if ((SYSCFG0 & (USBE | UPLLE | DPRPU)) != (USBE | UPLLE | DPRPU) || !(SUSPMODE & SUSM))
        return 0;
    sq = DVSQ(INTSTS0);                 /* 3: configured; 7: and suspended */
    return (INTSTS0 & VBSTS) && (sq == 3 || sq == 7) && (USBADDR & 0x7F) == address;
}

/* The last program's connection, if its note is here and true: 1 and
 * running. @any: whatever ports the PC sees. The note is good once. */
static int take_over(int any)
{
    struct usb_note n = *USB_NOTE;

    USB_NOTE->magic = 0;
    if (n.magic != NOTE_MAGIC || n.size != sizeof n || n.crc != NOTE_CRC(&n))
        return 0;
    if (STBCR7 & MSTP71)
        return 0;                       /* stopped since: nothing to detach */
    civ_on = (n.flags & USB_DESC_CIV) != 0;
    audio_on = (n.flags & USB_DESC_AUDIO) != 0;
    con.pipe_out = audio_on ? PIPE_OUT_A : PIPE_OUT;
    running = 1;
    if ((!any && (civ_on != civ_asked || audio_on != audio_asked)) || !still_attached(n.address)) {
        usb_stop();                     /* the PC sees it go; then afresh */
        return 0;
    }
    chan_empty(&con);
    chan_empty(&civ);
    con.line_state = n.con_line;
    civ.line_state = n.civ_line;
    for (int i = 0; i < 7; i++) {
        con.line_coding[i] = n.con_coding[i];
        civ.line_coding[i] = n.civ_coding[i];
    }
    con.tx_busy = n.busy & 1;
    civ.tx_busy = n.busy >> 1 & 1;
    con.rx_due = n.busy >> 2 & 1;
    civ.rx_due = n.busy >> 3 & 1;
    con.zlp_due = n.zlp & 1;
    civ.zlp_due = n.zlp >> 1 & 1;
    audio_alt = n.audio_alt;
    configuration = 1;
    vbus_stable = 2;
    stats.address = n.address;
    stats.kept = 1;
    state = (con.line_state & 1) ? USB_OPEN : USB_CONFIGURED;
    return 1;
}

static void start_afresh(void);

void usb_init(void)
{
    if (!take_over(0))
        start_afresh();
}

void usb_init_between(void)
{
    if (!take_over(1))
        start_afresh();
}

int usb_pass_on(void)
{
    struct usb_note n = { 0 };

    if (!running)
        return 0;
    if (!configuration || vbus_stable != 2 || !still_attached(USBADDR & 0x7F)) {
        usb_stop();
        return 0;
    }
    n.magic = NOTE_MAGIC;
    n.size = sizeof n;
    n.flags = (uint8_t)desc_flags();
    n.address = USBADDR & 0x7F;
    n.audio_alt = audio_alt;
    n.con_line = con.line_state;
    n.civ_line = civ.line_state;
    for (int i = 0; i < 7; i++) {
        n.con_coding[i] = con.line_coding[i];
        n.civ_coding[i] = civ.line_coding[i];
    }
    n.busy = (uint8_t)((con.tx_busy != 0) | (civ.tx_busy != 0) << 1 | (con.rx_due != 0) << 2 | (civ.rx_due != 0) << 3);
    n.zlp = (uint8_t)((con.zlp_due != 0) | (civ.zlp_due != 0) << 1);
    n.crc = NOTE_CRC(&n);
    *USB_NOTE = n;
    running = 0;                        /* usb_poll() touches nothing more; usb_flush() ends at once */
    configuration = 0;
    state = USB_NO_CABLE;
    return 1;
}

static void start_afresh(void)
{
    running = 1;
    civ_on = civ_asked;                 /* the layout the host is about to see */
    audio_on = audio_asked;
    audio_alt = 0;
    con.pipe_out = audio_on ? PIPE_OUT_A : PIPE_OUT;    /* pipe 1 is the audio's then */
    STBCR7 &= ~MSTP71;                  /* USB0's module clock */
    (void)STBCR7;
    PIBC3 |= VBUS;                      /* read P3_9 */
    PMC7 &= ~UPWS;
    P7 &= ~UPWS;                        /* hub off until a cable is in */
    PM7 &= ~UPWS;

    /* as the stock firmware */
    BUSWAIT = 3;
    REG16(USB0 + 0x10) = 0;
    REG16(USB0 + 0x12) = 0;
    SUSPMODE = 0;
    SYSCFG0 = UPLLE;                    /* USB_X1, 48 MHz */
    wait_us(1000);
    SUSPMODE = SUSM;
    SYSCFG0 = UPLLE | USBE;
    DVSTCTR0 = 0;
    INTENB0 = 0;
    INTENB1 = 0;
    /* BRDYSTS and BEMPSTS are set only for pipes enabled here (the stock
     * firmware enables the DCP's BEMP before each control read). INTENB0
     * stays 0: no interrupt reaches the CPU, all is polled. */
    BRDYENB = 1u << 0 | 1u << con.pipe_out | 1u << PIPE_IN | (civ_on ? 1u << PIPE_OUT2 | 1u << PIPE_IN2 : 0);
    NRDYENB = 0;
    BEMPENB = 1u << 0 | 1u << PIPE_IN | (civ_on ? 1u << PIPE_IN2 : 0);
    SOFCFG = 0;
    DCPMAXP = 64;
    int_clear(0xFFFF);
    BRDYSTS = 0;
    BEMPSTS = 0;
    state = USB_NO_CABLE;
}

void usb_poll(void)
{
    uint16_t st;
    int cable = !(PPR3 & VBUS);

    if (!running)
        return;

    /* the cable: power the hub while it is in */
    if (!cable) {
        if (state != USB_NO_CABLE) {
            SYSCFG0 &= ~DPRPU;
            pipes_off();
            configuration = 0;
            con.line_state = civ.line_state = 0;
            P7 &= ~UPWS;
            state = USB_NO_CABLE;
        }
        return;
    }
    if (state == USB_NO_CABLE) {
        P7 |= UPWS;
        state = USB_HUB;
        vbus_stable = 0;
    }

    st = INTSTS0;
    if (st & VBINT)
        int_clear(VBINT);
    /* VBUS0: the hub's port 2, debounced over 10 ms */
    if (st & VBSTS) {
        if (!vbus_stable) {
            vbus_since = ticks();
            vbus_stable = 1;
        } else if (vbus_stable == 1 && ms_since(vbus_since) >= 10) {
            vbus_stable = 2;
            SYSCFG0 |= DPRPU;           /* attach: D+ pull-up */
            state = USB_ATTACHED;
        }
    } else if (vbus_stable) {
        vbus_stable = 0;
        SYSCFG0 &= ~DPRPU;
        pipes_off();
        configuration = 0;
        con.line_state = civ.line_state = 0;
        state = USB_HUB;
    }
    if (vbus_stable < 2)
        return;

    if (st & DVST) {
        int_clear(DVST);
        if (DVSQ(st) == 1) {            /* bus reset: default state */
            stats.resets++;
            pipes_off();
            configuration = 0;
            con.line_state = civ.line_state = 0;
        }
    }
    if (st & VALID) {
        int_clear(VALID | CTRT);
        setup_packet();
    } else if (st & CTRT) {
        int_clear(CTRT);
        if (CTSQ(st) == 2 || CTSQ(st) == 4)
            dcp_done();                 /* the status stage */
    }
    stats.address = USBADDR & 0x7F;

    if (configuration)
        move_data();
    state = !configuration ? USB_ATTACHED : (con.line_state & 1) ? USB_OPEN : USB_CONFIGURED;
}

enum usb_state usb_state(void)
{
    return state;
}

const char *usb_state_name(enum usb_state s)
{
    static const char *const names[] = {
        "no cable", "hub powered, waiting for the host", "attached, being set up",
        "ready, port closed", "port open",
    };

    return names[s];
}

const struct usb_stats *usb_stats(void)
{
    return &stats;
}

static int chan_read(struct chan *c, uint8_t *buf, int max)
{
    int n = 0;

    while (n < max && c->rx_tail != c->rx_head)
        buf[n++] = c->rxq[c->rx_tail++ & (c->rx_size - 1)];
    return n;
}

static int chan_write(struct chan *c, const void *buf, int n)
{
    const uint8_t *p = buf;
    int i = 0;

    if (!configuration)
        return 0;
    while (i < n && c->tx_head - c->tx_tail < c->tx_size)
        c->txq[c->tx_head++ & (c->tx_size - 1)] = p[i++];
    return i;
}

int usb_read(uint8_t *buf, int max)
{
    return chan_read(&con, buf, max);
}

int usb_write(const void *buf, int n)
{
    return chan_write(&con, buf, n);
}

void usb_civ_enable(int on)
{
    civ_asked = on != 0;
}

int usb_civ_on(void)
{
    return running && civ_on;
}

int usb_civ_ready(void)
{
    return running && civ_on && configuration;
}

int usb_civ_dtr(void)
{
    return usb_civ_ready() && (*(volatile uint16_t *)&civ.line_state & 1);
}

int usb_civ_read(uint8_t *buf, int max)
{
    return civ_on ? chan_read(&civ, buf, max) : 0;
}

int usb_civ_write(const void *buf, int n)
{
    if (!civ_on || !configuration || civ.tx_size - (civ.tx_head - civ.tx_tail) < (unsigned)n)
        return 0;                       /* all of it, or nothing */
    return chan_write(&civ, buf, n);
}

void usb_audio_enable(int on, int (*pull)(uint8_t *pkt, int max))
{
    audio_asked = on != 0;
    audio_pull = pull;
}

int usb_audio_on(void)
{
    return running && audio_on;
}

int usb_audio_streaming(void)
{
    return running && audio_on && configuration && audio_alt;
}

void usb_puts(const char *s)
{
    int n = 0;

    while (s[n])
        n++;
    usb_write(s, n);
}

/* Until everything queued has gone to the host, at most @ms. */
void usb_flush(uint32_t ms)
{
    uint32_t t = ticks();

    /* the queue empty and its last packet taken by the host */
    while ((con.tx_head != con.tx_tail || con.tx_busy) && configuration && ms_since(t) < ms)
        usb_poll();
}

/* Detach and switch the hub off: as before usb_init(), for the next program. */
void usb_stop(void)
{
    if (!running)
        return;                         /* stopped already: USB0 has no clock */
    running = 0;
    SYSCFG0 &= ~DPRPU;
    wait_us(10000);                     /* the host sees the device go */
    pipes_off();
    configuration = 0;
    con.line_state = civ.line_state = 0;
    SYSCFG0 = 0;
    SUSPMODE = 0;
    P7 &= ~UPWS;
    STBCR7 |= MSTP71;
    (void)STBCR7;
    state = USB_NO_CABLE;
}
