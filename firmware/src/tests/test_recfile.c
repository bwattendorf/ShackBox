/* recfile.c: the WAV header, the names, the times, the ring; rec.c on a
 * FAT16 card image in RAM: a recording made, listed, its header's lengths
 * right, deleted; only RECORD's files touched; a card error after a
 * file's entry is written (E_NOTFREED, FAT16 and FAT32): done, kept. Once
 * \SHACKBOX\RECORD is there: recordings go to it, numbered after the old
 * folder's, both listed, an old one deleted where it is;
 * rec_save (instant replay's): a file of samples already heard, at their
 * own rate, over several turns, dated from the GPS, refused while
 * recording, nothing left behind when there is nothing to save */
#include <stdio.h>
#include <stdlib.h>
#include "rtos.h"                        /* the counted heap (host_heap_used/blocks): rec.c lends block[]/first[] from it */
#include "host.h"
#include "../fs/fat.c"
#include "fat_fail.h"
#include "../fs/sd_paths.c"
#include "../app/recfile.c"
#include "../app/sd_text.c"
#include "../app/rec.c"

struct gps_state gps;
static int audio_users;

void radio_audio_use(int who, int on)
{
    audio_users = on ? audio_users | who : audio_users & ~who;
}

static uint8_t image[66000 << 10];      /* FAT32's; FAT16's is 16 MB */
static long image_size;
static char t[32];

static const char *time_text(uint32_t s)
{
    rec_time(t, sizeof t, s);
    return t;
}

static const char *name_of(int n)
{
    rec_name(t, n);
    return t;
}

static void test_text(void)
{
    uint8_t h[REC_HEADER + 4];
    uint32_t rate, data;
    static const uint8_t want[REC_HEADER] = {
        'R', 'I', 'F', 'F', 36 + 0x10, 0x27, 0, 0, 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ',
        16, 0, 0, 0, 1, 0, 1, 0, 0x80, 0x3E, 0, 0, 0, 0x7D, 0, 0, 2, 0, 16, 0,
        'd', 'a', 't', 'a', 0x10, 0x27, 0, 0,
    };

    /* the header, byte for byte, and read back */
    rec_wav_header(h, 16000, 10000);
    CHECK(!memcmp(h, want, REC_HEADER));
    CHECK_EQ(rec_wav_check(h, REC_HEADER, &rate, &data), 0);
    CHECK_EQ(rate, 16000);
    CHECK_EQ(data, 10000);
    CHECK_EQ(rec_wav_check(h, REC_HEADER - 1, &rate, &data), -1);   /* too short */
    h[22] = 2;                                                      /* stereo: not ours */
    CHECK_EQ(rec_wav_check(h, REC_HEADER, &rate, &data), -1);
    rec_wav_header(h, 8000, 0);
    h[34] = 8;                                                      /* 8 bits */
    CHECK_EQ(rec_wav_check(h, REC_HEADER, &rate, &data), -1);
    memset(h, 0, sizeof h);
    CHECK_EQ(rec_wav_check(h, REC_HEADER, &rate, &data), -1);

    /* the names: RECORD's own only */
    CHECK_EQ(rec_number("REC00001.WAV"), 1);
    CHECK_EQ(rec_number("rec12345.wav"), 12345);
    CHECK_EQ(rec_number("REC99999.WAV"), 99999);
    CHECK_EQ(rec_number("REC00000.WAV"), -1);
    CHECK_EQ(rec_number("REC0001.WAV"), -1);
    CHECK_EQ(rec_number("REC000001.WAV"), -1);
    CHECK_EQ(rec_number("REC00001.WAVX"), -1);
    CHECK_EQ(rec_number("REC00001.MP3"), -1);
    CHECK_EQ(rec_number("REC00001"), -1);
    CHECK_EQ(rec_number("MEMORY.CSV"), -1);
    CHECK_EQ(rec_number("REX00001.WAV"), -1);
    CHECK_EQ(rec_number("REC0000A.WAV"), -1);
    CHECK_EQ(rec_number(""), -1);
    CHECK_STR(name_of(1), "REC00001.WAV");
    CHECK_STR(name_of(42), "REC00042.WAV");
    CHECK_STR(name_of(99999), "REC99999.WAV");

    /* lengths and times */
    CHECK_EQ(rec_seconds(32000, 16000), 1);
    CHECK_EQ(rec_seconds(31999, 16000), 0);
    CHECK_EQ(rec_seconds(0xFFFFFFFFu, 16000), 134217);
    CHECK_EQ(rec_seconds(1000, 0), 0);
    CHECK_STR(time_text(0), "0:00");
    CHECK_STR(time_text(65), "1:05");
    CHECK_STR(time_text(3599), "59:59");
    CHECK_STR(time_text(3600), "1:00:00");
    CHECK_STR(time_text(3723), "1:02:03");
    CHECK_STR(time_text(400000), "111:06:40");
    CHECK_EQ(rec_fat_date(2025, 12, 7), 0x5B87);
    CHECK_EQ(rec_fat_time(23, 59, 59), (23 << 11) | (59 << 5) | 29);
}

static void test_ring(void)
{
    static int16_t buf[16];
    struct rec_ring r = { buf, 16, 0, 0, 0 };
    int16_t out[32];

    CHECK_EQ(rec_ring_count(&r), 0);
    CHECK_EQ(rec_ring_take(&r, out, 32), 0);
    for (int i = 0; i < 10; i++)
        rec_ring_put(&r, (int16_t)i);
    CHECK_EQ(rec_ring_take(&r, out, 4), 4);
    CHECK_EQ(out[0], 0);
    CHECK_EQ(out[3], 3);
    CHECK_EQ(rec_ring_take(&r, out, 32), 6);
    CHECK_EQ(out[5], 9);
    /* round the end */
    for (int i = 10; i < 24; i++)
        rec_ring_put(&r, (int16_t)i);
    CHECK_EQ(rec_ring_take(&r, out, 32), 14);
    CHECK_EQ(out[0], 10);
    CHECK_EQ(out[13], 23);
    CHECK_EQ(r.lost, 0);
    /* overrun: the oldest lost, counted */
    for (int i = 0; i < 20; i++)
        rec_ring_put(&r, (int16_t)(100 + i));
    CHECK_EQ(rec_ring_count(&r), 16);
    CHECK_EQ(r.lost, 4);
    CHECK_EQ(rec_ring_take(&r, out, 32), 16);
    CHECK_EQ(out[0], 104);
    CHECK_EQ(out[15], 119);
    /* skipped: from now */
    for (int i = 0; i < 5; i++)
        rec_ring_put(&r, (int16_t)i);
    rec_ring_skip(&r);
    CHECK_EQ(rec_ring_count(&r), 0);
}

/* ------------------------------------------------------------ on a card */

static void make_card32(int fat32)
{
    uint32_t size;
    FILE *fp;

    image_size = fat32 ? 66000 << 10 : 16 << 20;
    if (system(fat32 ? "rm -f rec.img; mkfs.vfat -C -F 32 -s 1 rec.img 66000 >/dev/null" :
                       "rm -f rec.img; mkfs.vfat -C -F 16 rec.img 16384 >/dev/null") ||
        !(fp = fopen("rec.img", "rb"))) {
        CHECK(!"mkfs.vfat made an image");
        exit(1);
    }
    CHECK_EQ(fread(image, 1, image_size, fp), image_size);
    fclose(fp);
    host_card(image, image_size);
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_mkdir(0, "IC-705", DATE, 0, &ic705_dir), 0);
    CHECK_EQ(fat_write(ic705_dir, "MEMORY.CSV", (const uint8_t *)"1,7.074,USB,x\n", 14, DATE, 0), 0);
    (void)size;
}

static void make_card(void)
{
    make_card32(0);
}

static int fsck(void)
{
    FILE *fp = fopen("rec.img", "wb");

    fwrite(image, 1, image_size, fp);
    fclose(fp);
    return system("fsck.fat -n rec.img >fsck.out 2>&1 || { cat fsck.out; exit 1; }") == 0;
}

/* a card write error on @name's directory entry in @dir (the next write that
 * covers that sector): fat_stream_end's naming then fails with a card error,
 * so finish() abandons the recording/save */
static void fail_entry(uint32_t dir, const char *name)
{
    char n83[11];
    uint32_t lba;
    int index, found;

    name83(name, n83);
    CHECK_EQ(dir_slot(dir, n83, &lba, &index, &found), 0);
    CHECK(found);
    host_card_fail_write(lba, 1);
}

/* the card's task's turns until the page's job is done */
static void turns(int n)
{
    for (int i = 0; i < n; i++)
        rec_poll();
}

/* @n samples of the feed, a ramp from @from */
static void feed_n(int n, int from)
{
    for (int i = 0; i < n; i++)
        rec_sample((int16_t)(from + i));
}

/* \IC-705\REC\@name: its header's lengths, and its samples a ramp */
static int holds(const char *name, uint32_t samples)
{
    static uint8_t buf[4 << 20] __attribute__((aligned(4)));
    uint32_t dir, cluster, size, rate, data;

    if (fat_find_in(ic705_dir, "REC", 1, &dir, &size) || fat_find_in(dir, name, 0, &cluster, &size) ||
        size != REC_HEADER + samples * 2 || fat_load(cluster, size, buf, sizeof buf) ||
        rec_wav_check(buf, (int)size, &rate, &data) || rate != REC_RATE || data != samples * 2)
        return 0;
    for (uint32_t i = 1; i < samples; i++) {
        int16_t a = (int16_t)(buf[REC_HEADER + 2 * i - 2] | buf[REC_HEADER + 2 * i - 1] << 8);
        int16_t b = (int16_t)(buf[REC_HEADER + 2 * i] | buf[REC_HEADER + 2 * i + 1] << 8);

        if ((int16_t)(a + 1) != b)
            return 0;
    }
    return 1;
}

static void test_card(void)
{
    struct rec_status s;
    struct rec_file f;
    uint32_t dir, cluster, size, free0;

    make_card();

    /* looked at: no folder, nothing listed, the free space counted */
    rec_ask(REC_LOOK, 0);
    turns(1);
    rec_status(&s);
    CHECK(s.open);
    CHECK(s.looked);
    CHECK_EQ(s.n, 0);
    CHECK(s.counted < 100);
    rec_ask(REC_START, 0);              /* not before the count is done */
    turns(1);
    rec_status(&s);
    CHECK(!s.recording);
    turns(200);
    rec_status(&s);
    CHECK_EQ(s.counted, 100);
    free0 = s.free_kb;
    CHECK(free0 > 15000);
    CHECK_EQ(fat_find_in(ic705_dir, "REC", 1, &dir, &size), E_NOFILE);

    /* a short one: under a block, so its header written whole at the end */
    rec_ask(REC_START, 0);
    turns(1);
    rec_status(&s);
    CHECK(s.recording);
    CHECK_STR(s.name, "REC00001.WAV");
    CHECK(audio_users & RADIO_AUDIO_REC);
    CHECK_EQ(fat_find_in(ic705_dir, "REC", 1, &dir, &size), 0);
    CHECK_EQ(fat_find_in(dir, "REC00001.WAV", 0, &cluster, &size), 0);  /* its name kept, empty */
    CHECK_EQ(size, 0);
    feed_n(16000, 0);
    turns(1);
    rec_status(&s);
    CHECK_EQ(s.bytes, 32000);
    rec_ask(REC_STOP, 0);
    turns(1);
    rec_status(&s);
    CHECK(!s.recording);
    CHECK(!(audio_users & RADIO_AUDIO_REC));
    CHECK(holds("REC00001.WAV", 16000));
    CHECK_EQ(s.n, 1);
    CHECK_EQ(rec_list(0, &f), 0);
    CHECK_STR(f.name, "REC00001.WAV");
    CHECK_EQ(f.seconds, 1);
    CHECK_EQ(f.bytes, REC_HEADER + 32000);
    CHECK(fsck());

    /* a long one: blocks written as it goes, the header's lengths put in
     * its first sector at the end; samples before START not in it */
    feed_n(500, -500);
    rec_ask(REC_START, 0);
    turns(1);
    for (int i = 0; i < 10; i++) {      /* 10 x 16000, about 5 blocks */
        feed_n(16000, i * 16000);
        turns(1);
    }
    rec_status(&s);
    CHECK_STR(s.name, "REC00002.WAV");
    CHECK_EQ(s.bytes, 320000);
    CHECK(s.free_kb < free0 - 32);
    CHECK_EQ(fat_find_in(dir, "REC00002.WAV", 0, &cluster, &size), 0);
    CHECK_EQ(size, 0);                  /* not a file until STOP */
    rec_ask(REC_STOP, 0);
    turns(1);
    CHECK(holds("REC00002.WAV", 160000));
    CHECK(holds("REC00001.WAV", 16000));
    rec_status(&s);
    CHECK_EQ(s.n, 2);
    CHECK_EQ(rec_list(0, &f), 0);       /* the newest first */
    CHECK_STR(f.name, "REC00002.WAV");
    CHECK_EQ(f.seconds, 10);
    CHECK(fsck());

    /* nothing heard: not kept */
    rec_ask(REC_START, 0);
    turns(1);
    rec_ask(REC_STOP, 0);
    turns(1);
    CHECK_EQ(fat_find_in(dir, "REC00003.WAV", 0, &cluster, &size), E_NOFILE);
    rec_status(&s);
    CHECK_EQ(s.n, 2);

    /* deleting: RECORD's own only */
    CHECK_EQ(fat_write(dir, "NOTES.TXT", (const uint8_t *)"keep", 4, DATE, 0), 0);
    rec_ask(REC_DELETE, "NOTES.TXT");
    turns(1);
    CHECK_EQ(fat_find_in(dir, "NOTES.TXT", 0, &cluster, &size), 0);
    rec_ask(REC_DELETE, "MEMORY.CSV");
    turns(1);
    CHECK_EQ(fat_find_in(ic705_dir, "MEMORY.CSV", 0, &cluster, &size), 0);
    rec_ask(REC_DELETE, "REC00001.WAV");
    turns(1);
    CHECK_EQ(fat_find_in(dir, "REC00001.WAV", 0, &cluster, &size), E_NOFILE);
    CHECK(holds("REC00002.WAV", 160000));
    rec_status(&s);
    CHECK_EQ(s.n, 1);

    /* the one being recorded is not deleted; the next number after the highest */
    rec_ask(REC_START, 0);
    turns(1);
    rec_status(&s);
    CHECK_STR(s.name, "REC00003.WAV");
    rec_ask(REC_DELETE, "REC00003.WAV");
    turns(1);
    rec_status(&s);
    CHECK(s.recording);
    feed_n(100, 0);
    rec_flush();                        /* switching off: ended and kept */
    rec_status(&s);
    CHECK(!s.recording);
    CHECK(holds("REC00003.WAV", 100));
    CHECK(fsck());

    /* a card error as a deleted recording's clusters are given back: it
     * is gone, so "deleted", not "not deleted"; the free space as it was
     * (those clusters lost until a disk check) */
    rec_status(&s);
    free0 = s.free_kb;
    CHECK(fail_freeing(dir, "REC00002.WAV"));
    host_text_clear();
    rec_ask(REC_DELETE, "REC00002.WAV");
    turns(1);
    CHECK(host_card_failed());
    CHECK_EQ(fat_find_in(dir, "REC00002.WAV", 0, &cluster, &size), E_NOFILE);
    rec_status(&s);
    CHECK_EQ(s.error, 0);
    CHECK_STR(s.note, "REC00002.WAV deleted");
    CHECK(host_text_has("old space not freed; run a disk check"));
    CHECK_EQ(s.free_kb, free0);
    CHECK_EQ(s.n, 1);
    host_card_fail_after(0, 0);

    /* the card gone while recording: stopped, the feed let go */
    rec_ask(REC_START, 0);
    turns(1);
    ic705_dir = 0;
    turns(1);
    rec_status(&s);
    CHECK(!s.recording);
    CHECK(!s.open);
    CHECK(!(audio_users & RADIO_AUDIO_REC));
}

/* FAT32: STOP with a card error after the entry is written (the FSInfo
 * sector's: the empty file named first had no clusters to give back):
 * the recording is named, so it is kept, not deleted as if it was not;
 * no space is left unfreed (the free count is only a hint), so no W
 * line asks for a disk check */
static void test_not_freed(void)
{
    struct rec_status s;
    uint32_t dir, size;
    int b0;

    make_card32(1);
    CHECK(v.fat32);
    st.open = st.looked = 0;            /* a new card */
    rec_dir = 0;
    counted = 0;
    rec_ask(REC_LOOK, 0);
    turns(300);
    rec_status(&s);
    CHECK_EQ(s.counted, 100);
    b0 = host_heap_blocks;
    rec_ask(REC_START, 0);
    turns(1);
    rec_status(&s);
    CHECK(s.recording);
    CHECK_STR(s.name, "REC00001.WAV");
    CHECK_EQ(fat_find_in(ic705_dir, "REC", 1, &dir, &size), 0);
    feed_n(16000, 0);
    turns(1);
    CHECK(fail_freeing(dir, "REC00001.WAV"));
    host_text_clear();
    rec_ask(REC_STOP, 0);
    turns(1);
    CHECK(host_card_failed());
    rec_status(&s);
    CHECK(!s.recording);
    CHECK_EQ(s.error, 0);
    CHECK(!host_text_has("disk check"));
    CHECK(holds("REC00001.WAV", 16000));
    CHECK_EQ(s.n, 1);
    CHECK_EQ(host_heap_blocks, b0);     /* the lent block given back, card error and all */
    host_card_fail_after(0, 0);
}

static void test_folders(void)
{
    static uint8_t riff[4] __attribute__((aligned(4))) = { 'R', 'I', 'F', 'F' };
    struct rec_status s;
    struct rec_file f;
    uint32_t old, nw, cluster, size;

    make_card32(0);
    st.open = st.looked = 0;            /* a new card */
    rec_dir = 0;
    counted = 0;
    /* an older card's recording, then the start makes \SHACKBOX\RECORD */
    CHECK_EQ(fat_mkdir(ic705_dir, REC_DIR, DATE, 0, &old), 0);
    CHECK_EQ(fat_write(old, "REC00004.WAV", riff, sizeof riff, DATE, 0), 0);
    CHECK_EQ(sdp_start(), 0);
    CHECK_EQ(sdp_new_dir(SDP_RECORD, &nw), 0);
    rec_ask(REC_LOOK, 0);
    turns(300);
    rec_status(&s);
    CHECK_EQ(s.counted, 100);
    CHECK_EQ(s.n, 1);
    rec_ask(REC_START, 0);
    turns(1);
    rec_status(&s);
    CHECK(s.recording);
    CHECK_STR(s.name, "REC00005.WAV");  /* after the old folder's */
    feed_n(16000, 0);
    turns(1);
    rec_ask(REC_STOP, 0);
    turns(1);
    CHECK_EQ(fat_find_in(nw, "REC00005.WAV", 0, &cluster, &size), 0);
    CHECK_EQ(size, REC_HEADER + 32000);
    CHECK_EQ(fat_find_in(old, "REC00005.WAV", 0, &cluster, &size), E_NOFILE);
    rec_status(&s);
    CHECK_EQ(s.n, 2);
    CHECK_EQ(rec_list(0, &f), 0);
    CHECK_STR(f.name, "REC00005.WAV");
    CHECK_EQ(f.seconds, 1);
    CHECK_EQ(rec_list(1, &f), 0);
    CHECK_STR(f.name, "REC00004.WAV");
    /* the old one deleted where it is */
    rec_ask(REC_DELETE, "REC00004.WAV");
    turns(1);
    rec_status(&s);
    CHECK_STR(s.note, "REC00004.WAV deleted");
    CHECK_EQ(fat_find_in(old, "REC00004.WAV", 0, &cluster, &size), E_NOFILE);
    CHECK_EQ(s.n, 1);
    CHECK(fsck());
}

/* ------------------------------------------------------------ rec_save */

/* a source: a ramp of @left samples from @next, at 8 kHz */
struct ramp {
    uint32_t left;
    int16_t next;
    int calls, done, error;
    char name[13];
    uint32_t bytes;
};

static uint32_t ramp_take(void *ctx, int16_t *out, uint32_t max)
{
    struct ramp *r = ctx;
    uint32_t n = r->left < max ? r->left : max;

    for (uint32_t i = 0; i < n; i++)
        out[i] = r->next++;
    r->left -= n;
    r->calls++;
    return n;
}

static void ramp_done(void *ctx, int error, const char *name, uint32_t bytes)
{
    struct ramp *r = ctx;

    r->done++;
    r->error = error;
    format(r->name, sizeof r->name, "%s", name);
    r->bytes = bytes;
}

static struct ramp ramp;
static const struct rec_source ramp_src = { 8000, ramp_take, ramp_done, &ramp };

static void ramp_set(uint32_t samples, int16_t from)
{
    memset(&ramp, 0, sizeof ramp);
    ramp.left = samples;
    ramp.next = from;
}

/* \IC-705\REC\@name: an 8 kHz WAV of @samples of a ramp from @from, its
 * header parsed back */
static int holds8k(const char *name, uint32_t samples, int16_t from)
{
    static uint8_t buf[4 << 20] __attribute__((aligned(4)));
    uint32_t dir, cluster, size, rate, data;

    if (fat_find_in(ic705_dir, "REC", 1, &dir, &size) || fat_find_in(dir, name, 0, &cluster, &size) ||
        size != REC_HEADER + samples * 2 || fat_load(cluster, size, buf, sizeof buf) ||
        rec_wav_check(buf, (int)size, &rate, &data) || rate != 8000 || data != samples * 2)
        return 0;
    for (uint32_t i = 0; i < samples; i++)
        if ((int16_t)(buf[REC_HEADER + 2 * i] | buf[REC_HEADER + 2 * i + 1] << 8) != (int16_t)(from + i))
            return 0;
    return 1;
}

/* the directory entry of @name83 ("REC00001WAV"): its date, or -1 */
static int entry_date(const char *name83)
{
    for (long i = 0; i + 32 <= image_size; i += 32)
        if (!memcmp(image + i, name83, 11) && image[i] != 0xE5)
            return image[i + 24] | image[i + 25] << 8;
    return -1;
}

static void test_save(void)
{
    struct rec_status s;
    uint32_t dir, cluster, size;

    make_card();
    st.open = st.looked = 0;            /* a new card */
    rec_dir = 0;
    counted = 0;
    max_no = 0;

    /* the first: the folder made, REC00001, from one turn (under 64 KB);
     * dated from the GPS's clock */
    gps.time_ok = 1;
    gps.year = 2026;
    gps.month = 12;
    gps.day = 17;
    gps.hh = 14;
    gps.mm = 30;
    gps.ss = 10;
    ramp_set(8000, 100);
    rec_save(&ramp_src);
    rec_status(&s);
    CHECK(s.saving);
    turns(1);
    CHECK_EQ(ramp.done, 1);
    CHECK_EQ(ramp.error, 0);
    CHECK_STR(ramp.name, "REC00001.WAV");
    CHECK_EQ(ramp.bytes, 16000);
    CHECK(holds8k("REC00001.WAV", 8000, 100));
    CHECK_EQ(entry_date("REC00001WAV"), rec_fat_date(2026, 12, 17));
    rec_status(&s);
    CHECK(!s.saving);
    CHECK(!s.recording);
    CHECK_STR(s.note, "REC00001.WAV kept, 0:01");
    CHECK_EQ(s.n, 1);
    {
        struct rec_file f;

        CHECK_EQ(rec_list(0, &f), 0);
        CHECK_EQ(f.seconds, 1);         /* the length from its header's rate */
    }
    CHECK(fsck());

    /* longer than a block: 64 KB a turn, a file only at the end, the
     * header's lengths patched in */
    ramp_set(100000, -5000);
    rec_save(&ramp_src);
    turns(1);
    CHECK_EQ(ramp.done, 0);
    CHECK_EQ(fat_find_in(ic705_dir, "REC", 1, &dir, &size), 0);
    CHECK_EQ(fat_find_in(dir, "REC00002.WAV", 0, &cluster, &size), 0);
    CHECK_EQ(size, 0);                  /* its name kept, not yet a file */
    rec_ask(REC_START, 0);              /* no recording meanwhile */
    turns(1);
    rec_status(&s);
    CHECK(!s.recording);
    CHECK(s.saving);
    turns(5);
    CHECK_EQ(ramp.done, 1);
    CHECK_EQ(ramp.error, 0);
    CHECK_STR(ramp.name, "REC00002.WAV");
    CHECK(holds8k("REC00002.WAV", 100000, -5000));
    CHECK(holds8k("REC00001.WAV", 8000, 100));
    CHECK(fsck());

    /* nothing to save: no file left, E_EMPTY */
    ramp_set(0, 0);
    rec_save(&ramp_src);
    turns(1);
    CHECK_EQ(ramp.done, 1);
    CHECK_EQ(ramp.error, E_EMPTY);
    CHECK_STR(ramp.name, "");
    CHECK_EQ(fat_find_in(dir, "REC00003.WAV", 0, &cluster, &size), E_NOFILE);

    /* while recording: refused, the recording goes on */
    rec_ask(REC_LOOK, 0);
    turns(300);
    rec_ask(REC_START, 0);
    turns(1);
    rec_status(&s);
    CHECK(s.recording);
    ramp_set(100, 0);
    rec_save(&ramp_src);
    turns(1);
    CHECK_EQ(ramp.done, 1);
    CHECK_EQ(ramp.error, E_BUSY);
    CHECK_EQ(ramp.calls, 0);
    rec_status(&s);
    CHECK(s.recording);
    CHECK(!s.saving);
    feed_n(100, 0);
    rec_ask(REC_STOP, 0);
    turns(1);
    CHECK(holds("REC00003.WAV", 100));

    /* asked twice before a turn: the first told E_BUSY, the second saved */
    {
        static struct ramp other;
        static const struct rec_source other_src = { 8000, ramp_take, ramp_done, &other };

        memset(&other, 0, sizeof other);
        other.left = 10;
        rec_save(&other_src);
        ramp_set(20, 7);
        rec_save(&ramp_src);
        CHECK_EQ(other.done, 1);
        CHECK_EQ(other.error, E_BUSY);
        turns(1);
        CHECK_EQ(ramp.done, 1);
        CHECK_STR(ramp.name, "REC00004.WAV");
        CHECK(holds8k("REC00004.WAV", 20, 7));
    }

    /* switched off in the middle: given back, no empty name left */
    ramp_set(100000, 0);
    rec_save(&ramp_src);
    turns(1);
    CHECK_EQ(fat_find_in(dir, "REC00005.WAV", 0, &cluster, &size), 0);
    rec_flush();
    CHECK_EQ(ramp.done, 1);
    CHECK(ramp.error != 0);
    CHECK_EQ(fat_find_in(dir, "REC00005.WAV", 0, &cluster, &size), E_NOFILE);
    CHECK(fsck());

    /* no card: told so */
    ramp_set(10, 0);
    ic705_dir = 0;
    rec_save(&ramp_src);
    turns(1);
    CHECK_EQ(ramp.done, 1);
    CHECK_EQ(ramp.error, E_NOCARD);
    gps.time_ok = 0;
}

/* rec_save once \SHACKBOX\RECORD is there: to it, as a recording, numbered
 * after the old folder's; the old folder not written */
static void test_save_folders(void)
{
    static uint8_t riff[4] __attribute__((aligned(4))) = { 'R', 'I', 'F', 'F' };
    struct rec_file f;
    uint32_t old, nw, cluster, size;

    make_card32(0);
    st.open = st.looked = 0;            /* a new card */
    rec_dir = 0;
    counted = 0;
    max_no = 0;
    CHECK_EQ(fat_mkdir(ic705_dir, REC_DIR, DATE, 0, &old), 0);
    CHECK_EQ(fat_write(old, "REC00004.WAV", riff, sizeof riff, DATE, 0), 0);
    CHECK_EQ(sdp_start(), 0);
    CHECK_EQ(sdp_new_dir(SDP_RECORD, &nw), 0);
    rec_ask(REC_LOOK, 0);
    turns(1);
    ramp_set(8000, 1);
    rec_save(&ramp_src);
    turns(1);
    CHECK_EQ(ramp.done, 1);
    CHECK_EQ(ramp.error, 0);
    CHECK_STR(ramp.name, "REC00005.WAV");
    CHECK_EQ(fat_find_in(nw, "REC00005.WAV", 0, &cluster, &size), 0);
    CHECK_EQ(size, REC_HEADER + 16000);
    CHECK_EQ(fat_find_in(old, "REC00005.WAV", 0, &cluster, &size), E_NOFILE);
    CHECK_EQ(rec_list(0, &f), 0);
    CHECK_STR(f.name, "REC00005.WAV");
    CHECK(fsck());
}

/* ------------------------------------------------------------ the lent block
 *
 * block[] and first[] (~64 KB) are lent from the heap only while a recording
 * or a save is being written (rec.c stage_take/stage_free), not kept in .bss.
 * Every way out of a recording or a save must give them back. Each check of
 * host_heap_blocks returning to its baseline is a leak check; the "lent while
 * on" checks (host_heap_used/blocks UP during a recording or save) fail
 * against the old .bss buffers, which allocate nothing. */
static void heap_setup(void)
{
    struct rec_status s;

    make_card();
    st.open = st.looked = 0;
    rec_dir = 0;
    counted = 0;
    max_no = 0;
    rec_ask(REC_LOOK, 0);
    turns(300);
    rec_status(&s);
    CHECK_EQ(s.counted, 100);
}

static void test_heap(void)
{
    struct rec_status s;
    size_t h0;
    int b0;
    uint32_t dir, size;

    heap_setup();
    h0 = host_heap_used;
    b0 = host_heap_blocks;

    /* a recording: the block lent while on, given back when stopped */
    rec_ask(REC_START, 0);
    turns(1);
    rec_status(&s);
    CHECK(s.recording);
    CHECK(host_heap_used > h0);         /* lent: 0 with the old .bss buffers */
    CHECK_EQ(host_heap_blocks, b0 + 1);
    feed_n(2000, 0);
    turns(1);
    rec_ask(REC_STOP, 0);
    turns(1);
    rec_status(&s);
    CHECK(!s.recording);
    CHECK(holds(s.name, 2000));         /* still byte-identical */
    CHECK_EQ(host_heap_used, h0);       /* given back */
    CHECK_EQ(host_heap_blocks, b0);

    /* nothing heard: abandon() gives it back */
    rec_ask(REC_START, 0);
    turns(1);
    CHECK_EQ(host_heap_blocks, b0 + 1);
    rec_ask(REC_STOP, 0);
    turns(1);
    rec_status(&s);
    CHECK(!s.recording);
    CHECK_EQ(host_heap_blocks, b0);

    /* a card write error naming the file: finish()'s abandon gives it back */
    rec_ask(REC_START, 0);
    turns(1);
    rec_status(&s);
    CHECK(s.recording);
    feed_n(400, 0);
    CHECK_EQ(fat_find_in(ic705_dir, "REC", 1, &dir, &size), 0);
    fail_entry(dir, s.name);
    host_text_clear();
    rec_ask(REC_STOP, 0);
    turns(1);
    CHECK(host_card_failed());
    rec_status(&s);
    CHECK(!s.recording);
    CHECK_EQ(host_heap_used, h0);       /* given back on the error path too */
    CHECK_EQ(host_heap_blocks, b0);
    host_card_fail_write(0, 0);

    /* switched off while recording (rec_flush -> stop): given back */
    rec_ask(REC_START, 0);
    turns(1);
    feed_n(600, 0);
    rec_flush();
    rec_status(&s);
    CHECK(!s.recording);
    CHECK(holds(s.name, 600));
    CHECK_EQ(host_heap_blocks, b0);

    /* no room in the heap: the recording refused, nothing lent */
    host_heap_largest = 1000;           /* smaller than the block */
    rec_ask(REC_START, 0);
    turns(1);
    rec_status(&s);
    CHECK(!s.recording);
    CHECK_EQ(s.error, E_NOMEM);
    CHECK_EQ(host_heap_used, h0);
    CHECK_EQ(host_heap_blocks, b0);
    host_heap_largest = (size_t)-1;

    /* ---- rec_save (instant replay) ---- */

    /* a short save (one turn): lent during it, given back, byte-identical */
    ramp_set(8000, 100);
    rec_save(&ramp_src);
    turns(1);
    CHECK_EQ(ramp.done, 1);
    CHECK_EQ(ramp.error, 0);
    CHECK(holds8k(ramp.name, 8000, 100));
    CHECK_EQ(host_heap_used, h0);
    CHECK_EQ(host_heap_blocks, b0);

    /* a long save: the block lent across turns, then given back */
    ramp_set(100000, -5000);
    rec_save(&ramp_src);
    turns(1);
    CHECK_EQ(host_heap_blocks, b0 + 1); /* still lent between turns */
    CHECK_EQ(ramp.done, 0);
    turns(5);
    CHECK_EQ(ramp.done, 1);
    CHECK(holds8k(ramp.name, 100000, -5000));
    CHECK_EQ(host_heap_used, h0);
    CHECK_EQ(host_heap_blocks, b0);

    /* nothing to save: E_EMPTY, abandon gives it back */
    ramp_set(0, 0);
    rec_save(&ramp_src);
    turns(1);
    CHECK_EQ(ramp.error, E_EMPTY);
    CHECK_EQ(host_heap_blocks, b0);

    /* a card write error during a save: abandon gives it back */
    ramp_set(100000, 3);
    rec_save(&ramp_src);
    turns(1);
    rec_status(&s);
    CHECK(s.saving);
    CHECK_EQ(host_heap_blocks, b0 + 1);
    CHECK_EQ(fat_find_in(ic705_dir, "REC", 1, &dir, &size), 0);
    fail_entry(dir, s.name);
    host_text_clear();
    turns(10);
    CHECK(host_card_failed());
    CHECK_EQ(ramp.done, 1);
    CHECK(ramp.error != 0);
    CHECK_EQ(host_heap_blocks, b0);
    host_card_fail_write(0, 0);

    /* a save asked while recording: refused (E_BUSY) without taking the
     * block, and the recording keeps the one it holds */
    rec_ask(REC_START, 0);
    turns(1);
    rec_status(&s);
    CHECK(s.recording);
    CHECK_EQ(host_heap_blocks, b0 + 1);
    ramp_set(100, 0);
    rec_save(&ramp_src);
    turns(1);
    CHECK_EQ(ramp.error, E_BUSY);
    rec_status(&s);
    CHECK(s.recording);
    CHECK_EQ(host_heap_blocks, b0 + 1); /* the recording's block was not freed under it */
    feed_n(100, 0);
    rec_ask(REC_STOP, 0);
    turns(1);
    rec_status(&s);
    CHECK(!s.recording);
    CHECK_EQ(host_heap_blocks, b0);

    /* no room in the heap: the save refused, nothing lent */
    host_heap_largest = 1000;
    ramp_set(10, 0);
    rec_save(&ramp_src);
    turns(1);
    CHECK_EQ(ramp.error, E_NOMEM);
    CHECK_EQ(host_heap_blocks, b0);
    host_heap_largest = (size_t)-1;

    /* a save switched off mid-way (rec_flush -> abandon): given back */
    ramp_set(100000, 0);
    rec_save(&ramp_src);
    turns(1);
    CHECK_EQ(host_heap_blocks, b0 + 1);
    rec_flush();
    CHECK_EQ(ramp.done, 1);
    CHECK(ramp.error != 0);
    CHECK_EQ(host_heap_blocks, b0);

    /* the card gone while recording: the lent block given back */
    rec_ask(REC_START, 0);
    turns(1);
    CHECK_EQ(host_heap_blocks, b0 + 1);
    ic705_dir = 0;
    turns(1);
    rec_status(&s);
    CHECK(!s.recording);
    CHECK_EQ(host_heap_blocks, b0);

    /* the card gone while saving: the lent block given back */
    heap_setup();
    CHECK_EQ(host_heap_blocks, b0);
    ramp_set(100000, 0);
    rec_save(&ramp_src);
    turns(1);
    CHECK_EQ(host_heap_blocks, b0 + 1);
    ic705_dir = 0;
    turns(1);
    CHECK_EQ(ramp.done, 1);
    CHECK_EQ(ramp.error, E_NOCARD);
    CHECK_EQ(host_heap_blocks, b0);
}

int main(void)
{
    test_text();
    test_ring();
    test_card();
    test_not_freed();
    test_folders();
    test_save();
    test_save_folders();
    test_heap();
    return check_done("test_recfile");
}
