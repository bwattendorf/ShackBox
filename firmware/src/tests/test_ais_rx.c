/* ais_rx.c on a FAT16 card image in RAM, and its task on the host:
 *
 * - the listener: set (and so every keying refused, voc_cmd.c) only once
 *   the block and the task are there, let go at once when the page closes;
 * - a message heard is kept in the ship table and its !AIVDM sentences
 *   appended (the remote task's poll) to \SHACKBOX\AIS\AIS.TXT; past
 *   AIS_FILE_MAX the file becomes AIS1.TXT; SAVE off writes nothing; a
 *   full queue and no card are counted as lost;
 * - the block from the heap: taken when the page starts the decoder, given
 *   back with the task's stack when it stops, after the card has had what
 *   was queued; not the room: refused, nothing taken, no listener;
 * - with shackbox-modes' decoder (the host build of libshackbox_modes.a,
 *   src/Makefile's SBX_MODES_HOST_LIB): bursts made here from ITU-R
 *   M.1371 (training, flags, the message packed most significant bit
 *   first and sent each byte least significant bit first, the HDLC FCS,
 *   bit stuffing, NRZI, GMSK of BT 0.4 and +-2400 Hz) on the discriminator
 *   at 24 kHz (5 units a Hz), through the listener, the ring, the task, the
 *   decoder and the table: MMSI, position, speed and course read back for
 *   a class A (type 1) and a class B (type 18) report, and the card's
 *   sentence checked against the payload armoured here.
 *
 * The bit order is M.1371-1 section 3.3.7's: "grouped in bytes of 8 bits
 * from top to bottom of the table ... Each byte should be output with
 * least significant bit first" (its example: TTTTTTDI out as IDTTTTTT).
 * shackbox-modes 09c4476c reversed each byte once more (crates/ais
 * rx.rs frame()), so with that library the path's field checks FAIL
 * here; b5464d99 put the library right and they pass (docs/AIS.md).
 *
 * MMSIs are made up with country digits no country has (100, 101);
 * positions are open sea. Without the host library the decoder's checks
 * do not run and the test says so. */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "rtos.h"
#include "../fs/fat.c"
#include "../fs/sd_paths.c"
#include "../app/recfile.c"
#include "../app/page_mem.c"
#include "../apps/ais/ais_msg.c"
#include "../apps/ais/ais_rx.c"

double erf(double x);                   /* libm (-lm); math.h would bring the C library's string.h */

struct gps_state gps;
static const struct dv_listen *listening;
static int listen_calls;

void voc_link_listen(const struct dv_listen *l)
{
    listening = l;
    listen_calls++;
}

#ifdef AIS_NO_LIB
int sbx_ais_init(int rate_hz) { return rate_hz == 24000 ? 0 : -1; }
void sbx_ais_push(const int16_t *x, int n) {}
int sbx_ais_read(struct sbx_ais_msg *out, char *nmea, int cap, int channel, int seq) { return 0; }
void sbx_ais_counts(struct sbx_ais_counts *out) { memset(out, 0, sizeof *out); }
#endif

#define DEG 600000
#define MIN 10000

static uint8_t image[16 << 20];
static uint8_t zeros[64 * 512] __attribute__((aligned(4)));
static uint8_t got[AIS_FILE_MAX + 4096] __attribute__((aligned(4)));
static uint32_t ais_dir;

static void make_card(void)
{
    uint32_t cluster, size;
    FILE *fp;

    if (system("rm -f ais.img; mkfs.vfat -C -F 16 ais.img 16384 >/dev/null") || !(fp = fopen("ais.img", "rb"))) {
        CHECK(!"mkfs.vfat made an image");
        exit(1);
    }
    CHECK_EQ(fread(image, 1, sizeof image, fp), sizeof image);
    fclose(fp);
    host_card(image, sizeof image);
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_write(0, "IC-705", zeros, 512 * v.spc, 0x5B87, 0), 0);
    for (uint32_t i = 0; i < v.root_sectors * 512; i += 32) {
        uint8_t *e = image + v.root_lba * 512 + i;

        if (!memcmp(e, "IC-705     ", 11)) {
            e[11] = 0x10;
            e[28] = e[29] = e[30] = e[31] = 0;
        }
    }
    cache_valid = 0;
    CHECK_EQ(fat_find_in(0, "IC-705", 1, &cluster, &size), 0);
    ic705_dir = cluster;
    CHECK_EQ(sdp_start(), 0);
    CHECK_EQ(sdp_new_dir(SDP_AIS, &ais_dir), 0);
}

static int file(const char *name)
{
    uint32_t cl, size;

    if (fat_find_in(ais_dir, name, 0, &cl, &size))
        return -1;
    if (size >= sizeof got)
        return -2;
    CHECK_EQ(fat_load(cl, size, got, sizeof got - 1), 0);
    got[size] = 0;
    return (int)size;
}

static const char *find(const char *s, const char *w)
{
    int n = (int)strlen(w);

    for (; *s; s++)
        if (!memcmp(s, w, n))
            return s;
    return 0;
}

static int has(const char *s)
{
    return find((const char *)got, s) != 0;
}

static struct sbx_ais_msg pos_msg(uint32_t mmsi, int type, int32_t lat, int32_t lon)
{
    struct sbx_ais_msg m;

    memset(&m, 0, sizeof m);
    m.type = type;
    m.mmsi = mmsi;
    m.has_pos = 1;
    m.lat = lat;
    m.lon = lon;
    m.sog = 101;
    m.cog = 900;
    m.heading = 511;
    return m;
}

static void test_card(void)
{
    struct ais_rx_status s;
    struct ais_ship sh;
    struct sbx_ais_msg m;
    int n;

    make_card();
    gps.time_ok = 1;
    gps.year = 2026;
    gps.month = 12;
    gps.day = 17;

    m = pos_msg(100000001, 1, 50 * DEG, -4 * DEG);
    ais_rx_heard(&m, "!AIVDM,1,1,,A,NOT OPEN,0*00\r\n");    /* no page: nothing */
    ais_rx_poll();
    CHECK_EQ(file(AIS_FILE), -1);

    CHECK_EQ(ais_rx_want(1), 0);
    host_tasks_run(1);
    ais_rx_heard(&m, "!AIVDM,1,1,,A,FIRST,0*00\r\n");
    m = pos_msg(101000002, 18, 50 * DEG + 5 * MIN, -4 * DEG);
    ais_rx_heard(&m, "!AIVDM,1,1,,A,SECOND,0*00\r\n");
    CHECK_EQ(file(AIS_FILE), -1);
    ais_rx_poll();
    CHECK(file(AIS_FILE) > 0);
    CHECK(has("!AIVDM,1,1,,A,FIRST,0*00\r\n!AIVDM,1,1,,A,SECOND,0*00\r\n"));
    CHECK(!has("NOT OPEN"));
    ais_rx_status(&s);
    CHECK_EQ(s.heard, 2);
    CHECK_EQ(s.written, 2);
    CHECK_EQ(s.error, 0);
    host_tasks_run(1);                  /* the task's pass counts the ships */
    ais_rx_status(&s);
    CHECK_EQ(s.n, 2);
    CHECK_EQ(ais_rx_get(0, &sh), 0);    /* newest first (same second: either) */
    CHECK(sh.mmsi == 101000002 || sh.mmsi == 100000001);
    CHECK_EQ(ais_rx_get(2, &sh), -1);

    /* full: AIS.TXT becomes AIS1.TXT */
    memset(got, 'x', AIS_FILE_MAX - 10);
    CHECK_EQ(fat_write(ais_dir, AIS_FILE, got, AIS_FILE_MAX - 10, 0x5D91, 0), 0);
    ais_rx_heard(&m, "!AIVDM,1,1,,B,THIRD,0*00\r\n");
    ais_rx_poll();
    CHECK_EQ(file(AIS_FILE_OLD), (int)(AIS_FILE_MAX - 10));
    n = file(AIS_FILE);
    CHECK(n > 0 && n < 100);
    CHECK(has("THIRD") && !has("xxxx"));

    /* SAVE off: kept, not written */
    ais_rx_save(0);
    ais_rx_heard(&m, "!AIVDM,1,1,,A,NOTSAVED,0*00\r\n");
    ais_rx_poll();
    file(AIS_FILE);
    CHECK(!has("NOTSAVED"));
    ais_rx_save(1);

    /* the queue full: counted lost */
    {
        static char big[1100];
        uint32_t lost;

        memset(big, 'Z', sizeof big - 1);
        ais_rx_status(&s);
        lost = s.card_lost;
        ais_rx_heard(&m, big);
        ais_rx_heard(&m, big);
        ais_rx_status(&s);
        CHECK_EQ(s.card_lost, lost + 1);
        ais_rx_poll();
    }

    /* no card: counted lost, the error said */
    ic705_dir = 0;
    ais_rx_heard(&m, "!AIVDM,1,1,,A,NOCARD,0*00\r\n");
    ais_rx_poll();
    ais_rx_status(&s);
    CHECK_EQ(s.error, E_NOCARD);
    CHECK_EQ(cur->queued, 0);
    CHECK_EQ(writing, 0);
    ais_rx_want(0);
    CHECK_EQ(host_tasks_run(3), 0);
}

static void *fill_to(size_t left)
{
    return pvPortMalloc(xPortGetFreeHeapSize() - left);
}

static void test_block(void)
{
    struct ais_rx_status s;
    size_t used = host_heap_used;
    int blocks = host_heap_blocks, made;
    int16_t x[600];
    void *f;

    for (int i = 0; i < 600; i++)
        x[i] = (int16_t)(i * 37);
    CHECK_EQ(ais_rx_want(1), 0);
    CHECK(host_heap_used > used + sizeof(struct ais_blk));
    CHECK(listening != 0 && listening->rx_samples == ais_rx_samples);
    CHECK_STR(listening->name, "AIS");
    CHECK_EQ(host_tasks_run(2), 1);
    ais_rx_status(&s);
    CHECK(s.run && !s.bad && !s.no_mem);
    listening->rx_samples(x, 600);
    CHECK_EQ(ring[599 % AIS_RING], x[599]);
    host_tasks_run(1);
    ais_rx_status(&s);
    CHECK_EQ(s.samples, 600);
    for (int i = 0; i < 16; i++)
        listening->rx_samples(x, 600);
    host_tasks_run(1);
    ais_rx_status(&s);
    CHECK_EQ(s.lost + KEEP_N, 16 * 600);

    /* closed: the listener let go at once, everything back */
    ais_rx_want(0);
    CHECK(listening == 0);
    CHECK_EQ(host_tasks_run(3), 0);
    CHECK_EQ(ring, 0);
    CHECK_EQ(cur, 0);
    CHECK_EQ(host_heap_used, used);
    CHECK_EQ(host_heap_blocks, blocks);
    ais_rx_samples(x, 10);
    CHECK_EQ(ring, 0);

    /* closed with sentences queued and no poll: a second at most, then lost */
    {
        struct sbx_ais_msg m = pos_msg(100000001, 1, 0, 0);
        uint32_t lost;

        ais_rx_want(1);
        host_tasks_run(1);
        ais_rx_heard(&m, "!AIVDM,1,1,,A,LAST,0*00\r\n");
        ais_rx_status(&s);
        lost = s.card_lost;
        ais_rx_want(0);
        CHECK_EQ(host_tasks_run(3), 1);     /* waiting for the card */
        CHECK_EQ(host_tasks_run(DRAIN_PASSES + 3), 0);
        ais_rx_status(&s);
        CHECK_EQ(s.card_lost, lost + 1);
        CHECK_EQ(host_heap_used, used);
    }

    /* not the room: refused, nothing taken, no listener */
    f = fill_to(sizeof(struct ais_blk) + HEAP_MARGIN - 1);
    made = host_tasks_made;
    listen_calls = 0;
    CHECK_EQ(ais_rx_want(1), -1);
    ais_rx_status(&s);
    CHECK(s.no_mem);
    CHECK(listening == 0);
    CHECK_EQ(listen_calls, 0);
    CHECK_EQ(host_tasks_made, made);
    vPortFree(f);
    CHECK_EQ(host_heap_used, used);
    CHECK_EQ(ais_rx_want(1), 0);
    ais_rx_want(0);
    CHECK_EQ(host_tasks_run(3), 0);
    CHECK_EQ(host_heap_used, used);

    /* the channel: A or B only */
    ais_rx_chan('B');
    ais_rx_chan('C');
    ais_rx_status(&s);
    CHECK_EQ(s.chan, 'B');
    ais_rx_chan('A');
}

#ifndef AIS_NO_LIB
/* ---- bursts made here from ITU-R M.1371, on the discriminator at 24 kHz ---- */

static uint8_t msg[64];                 /* the message, most significant bit first */
static int msg_bits;

static void put(uint32_t v, int n)
{
    for (int i = n - 1; i >= 0; i--, msg_bits++)
        if (v >> i & 1)
            msg[msg_bits / 8] |= (uint8_t)(0x80 >> (msg_bits % 8));
}

/* type 1 (class A) or 18 (class B), 168 bits */
static void make_report(int type, uint32_t mmsi, int32_t lat, int32_t lon, int sog, int cog)
{
    memset(msg, 0, sizeof msg);
    msg_bits = 0;
    put((uint32_t)type, 6);
    put(0, 2);
    put(mmsi, 30);
    if (type == 1) {
        put(0, 4);                      /* under way using engine */
        put(0x80, 8);                   /* no rate of turn */
    } else {
        put(0, 8);
    }
    put((uint32_t)sog, 10);
    put(0, 1);
    put((uint32_t)lon & 0x0FFFFFFF, 28);
    put((uint32_t)lat & 0x07FFFFFF, 27);
    put((uint32_t)cog, 12);
    put(511, 9);
    put(30, 6);
    if (type == 1) {
        put(0, 2);
        put(0, 3);
        put(0, 1);
        put(0, 19);
    } else {
        put(0, 2);
        put(1, 1);                      /* CS unit */
        put(0, 5);
        put(0, 1);
        put(0, 20);
    }
}

/* the payload armoured as NMEA's six-bit text */
static void armour(char *out)
{
    for (int i = 0; i < msg_bits; i += 6) {
        int v = 0;

        for (int b = 0; b < 6; b++)
            v = v << 1 | (i + b < msg_bits ? msg[(i + b) / 8] >> (7 - (i + b) % 8) & 1 : 0);
        *out++ = (char)(v < 40 ? v + 48 : v + 56);
    }
    *out = 0;
}

static int16_t *air;
static int alen, acap;
static uint8_t line[600];               /* the NRZ levels, a bit each */
static int nline;

static void make_line(void)
{
    uint8_t raw[400];
    int nraw = 0, ones = 0, level = 1;
    uint16_t crc = 0xFFFF;

    for (int i = 0; i < 24; i++)
        raw[nraw++] = (uint8_t)(i & 1);         /* training 0101... */
    for (int i = 0; i < 8; i++)
        raw[nraw++] = (uint8_t)(0x7E >> i & 1);
    for (int i = 0; i < msg_bits / 8; i++) {
        crc ^= msg[i];
        for (int k = 0; k < 8; k++)
            crc = crc & 1 ? (uint16_t)(crc >> 1 ^ 0x8408) : (uint16_t)(crc >> 1);
    }
    crc = (uint16_t)~crc;
    for (int i = 0; i < msg_bits / 8 + 2; i++) {
        uint8_t by = i < msg_bits / 8 ? msg[i] : (uint8_t)(i == msg_bits / 8 ? crc & 0xFF : crc >> 8);

        for (int k = 0; k < 8; k++) {           /* each byte least significant bit first */
            int bit = by >> k & 1;

            raw[nraw++] = (uint8_t)bit;
            ones = bit ? ones + 1 : 0;
            if (ones == 5) {                    /* stuffed */
                raw[nraw++] = 0;
                ones = 0;
            }
        }
    }
    for (int i = 0; i < 8; i++)
        raw[nraw++] = (uint8_t)(0x7E >> i & 1);
    for (int i = 0; i < 24; i++)
        raw[nraw++] = 0;                        /* buffer */
    nline = 0;
    for (int i = 0; i < 8; i++)
        line[nline++] = (uint8_t)level;         /* ramp up */
    for (int i = 0; i < nraw; i++) {            /* NRZI: a 0 changes the level */
        if (!raw[i])
            level = !level;
        line[nline++] = (uint8_t)level;
    }
}

/* the frequency of GMSK (BT 0.4, h 0.5) at 9600 bit/s on the discriminator at 24 kHz */
static void send_burst(void)
{
    const double T = 1.0 / 9600, sigma = 0.8325546 / (2 * 3.14159265358979 * 0.4 / T);   /* sqrt(ln 2) */
    int n = (int)((nline + 4) * T * 24000);

    for (int s = 0; s < n && alen < acap; s++) {
        double t = s / 24000.0, f = 0;
        int k0 = (int)(t / T);

        for (int k = k0 - 4; k <= k0 + 4; k++) {
            double a, c = (k + 0.5) * T;

            if (k < 0)
                continue;
            a = k < nline ? (line[k] ? 1 : -1) : (line[nline - 1] ? 1 : -1);
            f += a * 0.5 * (erf((t - c + T / 2) / (1.41421356 * sigma)) - erf((t - c - T / 2) / (1.41421356 * sigma)));
        }
        air[alen++] = (int16_t)(f * 2400 * 5);
    }
}

static void quiet(int n)
{
    for (int i = 0; i < n && alen < acap; i++)
        air[alen++] = (int16_t)((rand() % 2001) - 1000);
}

static void test_path(void)
{
    struct ais_rx_status s;
    struct ais_ship sh;
    char want_a[64], want_b[64], t[96];
    struct timespec t0, t1;
    int found_a = 0, found_b = 0;

    acap = 24000 * 4;
    air = malloc((size_t)acap * sizeof *air);
    alen = 0;
    quiet(2400);
    make_report(1, 100000001, 50 * DEG + 12 * MIN + 3456, -(4 * DEG + 30 * MIN + 1234), 123, 2345);
    armour(want_a);
    make_line();
    send_burst();
    quiet(2400);
    make_report(18, 101000002, -(33 * DEG + 51 * MIN), 151 * DEG + 12 * MIN, 55, 900);
    armour(want_b);
    make_line();
    send_burst();
    quiet(4800);

    make_card();
    CHECK_EQ(ais_rx_want(1), 0);
    ais_rx_chan('B');
    host_tasks_run(1);
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (int i = 0; i < alen; i += 2400) {
        listening->rx_samples(air + i, alen - i < 2400 ? alen - i : 2400);
        host_tasks_run(1);
    }
    host_tasks_run(2);
    clock_gettime(CLOCK_MONOTONIC, &t1);
    ais_rx_status(&s);
    CHECK(!s.bad);
    CHECK_EQ(s.n, 2);
    CHECK_EQ(s.heard, 2);
    for (int i = 0; !ais_rx_get(i, &sh); i++) {
        if (sh.mmsi == 100000001) {
            found_a = 1;
            CHECK_EQ(sh.cls, 'A');
            CHECK_EQ(sh.lat, 50 * DEG + 12 * MIN + 3456);
            CHECK_EQ(sh.lon, -(4 * DEG + 30 * MIN + 1234));
            CHECK_EQ(sh.sog, 123);
            CHECK_EQ(sh.cog, 2345);
            CHECK_EQ(sh.status, 0);
        }
        if (sh.mmsi == 101000002) {
            found_b = 1;
            CHECK_EQ(sh.cls, 'B');
            CHECK_EQ(sh.lat, -(33 * DEG + 51 * MIN));
            CHECK_EQ(sh.lon, 151 * DEG + 12 * MIN);
            CHECK_EQ(sh.sog, 55);
        }
    }
    CHECK(found_a && found_b);
    ais_rx_poll();
    CHECK(file(AIS_FILE) > 0);
    format(t, sizeof t, "!AIVDM,1,1,,B,%s,0*", want_a);
    CHECK(has(t));
    format(t, sizeof t, "!AIVDM,1,1,,B,%s,0*", want_b);
    CHECK(has(t));
    printf("ais_rx: the whole path took %.0f us per second of the 24 kHz discriminator on this host\n",
           ((t1.tv_sec - t0.tv_sec) * 1e9 + (t1.tv_nsec - t0.tv_nsec)) / 1e3 / ((double)alen / 24000.0));
    ais_rx_want(0);
    CHECK_EQ(host_tasks_run(DRAIN_PASSES + 3), 0);
    free(air);
}
#endif

int main(void)
{
    test_card();
    test_block();
#ifdef AIS_NO_LIB
    printf("ais_rx: no host libshackbox_modes.a (SBX_MODES_HOST_LIB): the decoder's path NOT tested\n");
#else
    test_path();
#endif
    return check_done("ais_rx");
}
