/* dvstream.c: a network D-STAR stream into frames at 20 ms: the header,
 * the frames in order, lost and late ones, the end, a stream that never
 * ends, two at once, the slow data's message. The packets are those a
 * reflector sends (the DSVT layout in dextra.h), parsed by dextra.c. */
#include "host.h"
#include "../app/dextra.c"
#include "../app/dvstream.c"

static struct dvstream s;
static uint32_t t;
static int played, filled, muted;
static uint8_t last_out[9];

/* the radio header: RPT2, RPT1, UR, MY, MY2 (placeholders) */
static int header(uint8_t *p, uint16_t id, const char *my)
{
    char h[40];

    memset(p, 0, 56);
    memcpy(p, "DSVT", 4);
    p[4] = 0x10;
    p[8] = 0x20;
    p[12] = (uint8_t)id;
    p[13] = (uint8_t)(id >> 8);
    p[14] = 0x80;
    memset(h, ' ', sizeof h);
    h[0] = h[1] = h[2] = 0;
    memcpy(h + 3, "XRF012 G", 8);
    memcpy(h + 11, "XRF012 C", 8);
    memcpy(h + 19, "CQCQCQ", 6);
    memcpy(h + 27, my, strlen(my));
    memcpy(h + 35, "ID51", 4);
    memcpy(p + 15, h, 39);
    return 56;
}

/* the slow data of frame @seq: the sync at 0, the message @msg in frames
 * 1..8, filler after; scrambled as sent */
static void slow(uint8_t *o, int seq, const char *msg)
{
    uint8_t b[3] = { 0x66, 0x66, 0x66 };

    if (seq == 0) {
        o[0] = 0x55;
        o[1] = 0x2D;
        o[2] = 0x16;
        return;
    }
    if (msg && seq <= 8) {
        int blk = (seq - 1) / 2, half = (seq - 1) % 2;
        uint8_t six[6];

        six[0] = (uint8_t)(0x40 | blk);
        for (int i = 0; i < 5; i++)
            six[1 + i] = (uint8_t)msg[blk * 5 + i];
        memcpy(b, six + half * 3, 3);
    }
    o[0] = b[0] ^ 0x70;
    o[1] = b[1] ^ 0x4F;
    o[2] = b[2] ^ 0x93;
}

static int voice(uint8_t *p, uint16_t id, int seq, int last, uint8_t mark, const char *msg)
{
    memset(p, 0, 27);
    memcpy(p, "DSVT", 4);
    p[4] = 0x20;
    p[8] = 0x20;
    p[12] = (uint8_t)id;
    p[13] = (uint8_t)(id >> 8);
    p[14] = (uint8_t)(seq | (last ? 0x40 : 0));
    for (int i = 0; i < 9; i++)
        p[15 + i] = mark;
    slow(p + 24, seq, msg);
    return 27;
}

/* a datagram to the stream, as hotspot.c hands it over */
static void feed(const uint8_t *p, int n)
{
    struct dsvt v;

    switch (dextra_parse(p, n, "N0CALL  ", 'C', &v)) {
    case DX_HEADER:
        dvs_header(&s, t, v.id, v.hdr);
        break;
    case DX_VOICE:
        dvs_voice(&s, t, v.id, v.seq, v.last, v.ambe, v.slow);
        break;
    default:
        break;
    }
}

/* the player: every 5 ms, what is due */
static void pass(uint32_t ms)
{
    for (uint32_t end = t + ms; t < end; t += 5) {
        uint8_t o[9];
        enum dvs_out r;

        while ((r = dvs_tick(&s, t, o)) != DVS_NOTHING) {
            if (r == DVS_PLAY)
                played++;
            else if (r == DVS_FILL)
                filled++;
            else
                muted++;
            if (r != DVS_MUTE)
                memcpy(last_out, o, 9);
        }
    }
}

static void reset(void)
{
    dvs_init(&s);
    played = filled = muted = 0;
    t = 10000;
}

/* @n frames of stream @id from frame counter @seq0, 20 ms apart, frame
 * @mark + k carrying k; @skip: a frame not sent (-1 none); ends if @last */
static void frames(uint16_t id, int seq0, int n, int skip, int last, const char *msg)
{
    uint8_t p[27];

    for (int k = 0; k < n; k++) {
        if (k != skip)
            feed(p, voice(p, id, (seq0 + k) % 21, last && k == n - 1, (uint8_t)k, msg));
        pass(20);
    }
}

static void whole_stream(void)
{
    uint8_t p[56];

    reset();
    feed(p, header(p, 0x0101, "W1AW"));
    CHECK(s.active && s.started && s.changed);
    CHECK_STR(s.call.my, "W1AW");
    CHECK_STR(s.call.sfx, "ID51");
    CHECK_STR(s.call.ur, "CQCQCQ");
    CHECK_STR(s.call.rpt1, "XRF012 C");
    CHECK_STR(s.call.rpt2, "XRF012 G");
    s.started = s.changed = 0;
    frames(0x0101, 0, 50, -1, 1, "HELLO FROM THE TEST ");
    pass(200);
    CHECK_EQ(played, 49);               /* all but the last (the end) */
    CHECK_EQ(filled + muted, 0);
    CHECK_EQ(s.ended, DVS_ENDED);
    CHECK(!s.active);
    CHECK_STR(s.call.msg, "HELLO FROM THE TEST");
    CHECK(s.changed);
    CHECK_EQ(last_out[0], 48);
    /* its stray packets afterwards do not start it again */
    frames(0x0101, 3, 2, -1, 0, 0);
    CHECK(!s.active);
}

static void lost_and_late(void)
{
    uint8_t p[56];

    reset();
    feed(p, header(p, 0x0202, "N0CALL"));
    frames(0x0202, 0, 10, 4, 0, 0);     /* frame 4 lost */
    frames(0x0202, 10, 10, -1, 0, 0);
    /* frames 20..24 lost in a row: two repeats, then silence */
    t += 5 * 20;
    frames(0x0202, 25 % 21, 10, -1, 1, 0);
    pass(300);
    CHECK_EQ(s.ended, DVS_ENDED);
    CHECK_EQ(played, 10 - 1 + 10 + 9);
    CHECK_EQ(filled, 1 + 2);
    CHECK_EQ(muted, 3);
    CHECK_EQ(s.lost, 6);

    /* a frame arriving late, before its turn: put in its place */
    reset();
    feed(p, header(p, 0x0303, "N0CALL"));
    uint8_t v[27];
    feed(v, voice(v, 0x0303, 0, 0, 0, 0));
    feed(v, voice(v, 0x0303, 2, 0, 2, 0));      /* 1 is late */
    feed(v, voice(v, 0x0303, 1, 0, 1, 0));
    feed(v, voice(v, 0x0303, 1, 0, 1, 0));      /* and again: a duplicate, dropped */
    feed(v, voice(v, 0x0303, 3, 1, 3, 0));
    pass(200);
    CHECK_EQ(played, 3);
    CHECK_EQ(filled + muted, 0);
    CHECK_EQ(s.late, 1);
    CHECK_EQ(s.lost, 0);
    CHECK_EQ(last_out[0], 2);
    /* a frame after its turn: dropped */
    reset();
    feed(p, header(p, 0x0404, "N0CALL"));
    frames(0x0404, 0, 6, 2, 0, 0);
    feed(v, voice(v, 0x0404, 2, 0, 2, 0));
    CHECK_EQ(s.late, 1);
}

static void never_ends(void)
{
    uint8_t p[56];

    /* the packets stop without the last flag: over after DVS_IDLE_MS */
    reset();
    feed(p, header(p, 0x0505, "W1AW"));
    frames(0x0505, 0, 30, -1, 0, 0);
    pass(DVS_IDLE_MS - 100);
    CHECK(s.active);
    pass(200);
    CHECK(!s.active);
    CHECK_EQ(s.ended, DVS_TIMED_OUT);
    CHECK_EQ(played, 30);

    /* one that goes on and on: cut at DVS_MAX_MS, ignored until it stops */
    reset();
    feed(p, header(p, 0x0606, "W1AW"));
    for (int k = 0; k < DVS_MAX_MS / 20 + 100; k++) {
        uint8_t v[27];

        feed(v, voice(v, 0x0606, k % 21, 0, 0, 0));
        pass(20);
    }
    CHECK(!s.active);
    CHECK_EQ(s.ended, DVS_TOO_LONG);
    CHECK_EQ(DVS_MAX_MS, 240000);       /* as the other networks' calls (hs_net.h) */
    CHECK_EQ(s.streams, 1);
    pass(DVS_IDLE_MS + 100);            /* it stops: the next one plays */
    feed(p, header(p, 0x0707, "W1AW"));
    CHECK(s.active);
    CHECK_EQ(s.streams, 2);
}

static void two_at_once(void)
{
    uint8_t p[56], v[27];

    reset();
    feed(p, header(p, 0x1111, "W1AW"));
    feed(p, header(p, 0x2222, "N0CALL"));       /* a second one: ignored */
    CHECK_STR(s.call.my, "W1AW");
    for (int k = 0; k < 20; k++) {
        feed(v, voice(v, 0x1111, k, k == 19, 1, 0));
        feed(v, voice(v, 0x2222, k, 0, 2, 0));
        pass(20);
    }
    pass(100);
    CHECK_EQ(s.ended, DVS_ENDED);
    CHECK_EQ(played, 19);
    CHECK_EQ(last_out[0], 1);           /* only the first's frames */
    CHECK(s.ignored >= 1);
    /* the second goes on: still ignored, though the first is over */
    s.ended = 0;
    s.started = 0;
    for (int k = 20; k < 40; k++) {
        feed(v, voice(v, 0x2222, k % 21, 0, 2, 0));
        pass(20);
    }
    CHECK(!s.active);
    CHECK(!s.started);
    /* it ends; a third is taken */
    feed(v, voice(v, 0x2222, 19, 1, 2, 0));
    feed(p, header(p, 0x3333, "N0CALL"));
    CHECK(s.active);
    CHECK_STR(s.call.my, "N0CALL");
}

static void late_entry_and_junk(void)
{
    uint8_t p[64];

    /* joined mid-stream: voice with no header plays, no callsigns yet */
    reset();
    frames(0x4444, 7, 20, -1, 0, 0);
    CHECK(s.active);
    CHECK(!s.have_header);
    CHECK_STR(s.call.my, "");
    CHECK(played >= 15);
    /* a lone end frame starts nothing */
    reset();
    feed(p, voice(p, 0x5555, 4, 1, 0, 0));
    CHECK(!s.active);
    /* bytes of every kind: nothing breaks, the counters stay sane */
    reset();
    for (int n = 0; n < 64; n++) {
        for (int i = 0; i < 64; i++)
            p[i] = (uint8_t)(i * 13 + n * 7);
        memcpy(p, "DSVT", 4);
        p[4] = (uint8_t)(n & 1 ? 0x20 : 0x10);
        feed(p, n & 1 ? 27 : 56);
        pass(5);
    }
    pass(2000);
    CHECK(!s.active);
    dvs_voice(&s, t, 1, 21, 0, p, p);   /* out of range: ignored */
    dvs_voice(&s, t, 1, -1, 0, p, p);
    CHECK(!s.active);
}

static void dropped_for_rf(void)
{
    uint8_t p[56];

    reset();
    feed(p, header(p, 0x6666, "W1AW"));
    dvs_drop(&s, t);
    CHECK(!s.active);
    CHECK_EQ(s.ended, 0);
    frames(0x6666, 0, 5, -1, 0, 0);     /* ignored till it ends */
    CHECK(!s.active);
    CHECK_EQ(played, 0);
}

int main(void)
{
    whole_stream();
    lost_and_late();
    never_ends();
    two_at_once();
    late_entry_and_junk();
    dropped_for_rf();
    return check_done("test_dvstream");
}
