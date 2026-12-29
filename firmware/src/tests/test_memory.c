/* memory.c: MEMORY.CSV's text both ways, and the file on a FAT16 card
 * image in RAM (as test_settings.c), in \IC-705 or (made) in
 * \SHACKBOX\CONFIG (sd_paths.h) */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include "rtos.h"
#include "../fs/fat.c"
#include "fat_fail.h"
#include "../fs/sd_paths.c"
#include "../app/memory.c"

static uint8_t image[16 << 20];
static uint8_t zeros[64 * 512] __attribute__((aligned(4)));
static struct mem_ch got[MEM_N];

/* @needle somewhere in @hay */
static int has(const char *hay, const char *needle)
{
    for (; *hay; hay++)
        if (!strncmp(hay, needle, strlen(needle)))
            return 1;
    return 0;
}

/* a file in \SHACKBOX\CONFIG (or \IC-705) read into @out (NUL-ended): its
 * length, or -1 if there is none */
static int read_file(const char *name, char *out, int size)
{
    uint32_t dir, cluster, len;

    if (!sdp_file_dir(SDF_MEMEXT, &dir) && !fat_find_in(dir, name, 0, &cluster, &len) &&
        (int)len < size && !fat_load(cluster, len, (uint8_t *)out, (uint32_t)size)) {
        out[len] = 0;
        return (int)len;
    }
    return -1;
}

static void make_card(void)
{
    uint32_t cluster, size;
    FILE *fp;

    if (system("rm -f mem.img; mkfs.vfat -C -F 16 mem.img 16384 >/dev/null") ||
        !(fp = fopen("mem.img", "rb"))) {
        CHECK(!"mkfs.vfat made an image");
        exit(1);
    }
    CHECK_EQ(fread(image, 1, sizeof image, fp), sizeof image);
    fclose(fp);
    host_card(image, sizeof image);
    CHECK_EQ(fat_mount(), 0);
    CHECK(v.spc * 512 <= sizeof zeros);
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
}

static void test_parse(void)
{
    int bad = -1;
    int n = memory_parse("# a comment\r\n"
                         "CH,FREQUENCY,MODE,NAME\r\n"
                         "1,146.520000,FM,Calling\r\n"
                         "  2 , 7.074 , usb , FT8 40m  \n"       /* spaces, case, LF only */
                         "3,145230000,fm\r\n"                      /* Hz; no name */
                         "\r\n"
                         "100,162.55,FM,NOAA\r\n"
                         "101,146.52,FM,past the end\r\n"          /* bad: CH */
                         "4,146.52,XX,no such mode\r\n"            /* bad: mode */
                         "5,abc,FM,not a number\r\n"               /* bad: frequency */
                         "6,1.2345678,FM,seven decimals\r\n"       /* bad: frequency */
                         "7,146.52,FM,a,comma\r\n"                 /* bad: a comma in the name */
                         "8,0,FM,zero\r\n"                         /* bad: no frequency */
                         "9,146.52,FM,a name much longer than sixteen", got, &bad);

    CHECK_EQ(n, 5);
    CHECK_EQ(bad, 6);
    CHECK_EQ(got[0].hz, 146520000u);
    CHECK_EQ(got[0].mode, RADIO_FM);
    CHECK(host_same(got[0].name, "Calling"));
    CHECK_EQ(got[1].hz, 7074000u);
    CHECK_EQ(got[1].mode, RADIO_USB);
    CHECK(host_same(got[1].name, "FT8 40m"));
    CHECK_EQ(got[2].hz, 145230000u);
    CHECK(host_same(got[2].name, ""));
    CHECK_EQ(got[99].hz, 162550000u);
    CHECK_EQ(got[3].hz, 0u);
    CHECK_EQ(got[6].hz, 0u);
    CHECK_EQ(got[8].hz, 146520000u);
    CHECK(host_same(got[8].name, "a name much long"));      /* MEM_NAME characters */

    /* nothing at all; a file of comments */
    CHECK_EQ(memory_parse("", got, &bad), 0);
    CHECK_EQ(bad, 0);
    CHECK_EQ(memory_parse("# only\r\n# comments\r\n", got, 0), 0);
    /* a channel given twice: the last line wins, counted once */
    CHECK_EQ(memory_parse("1,146.52,FM,a\r\n1,147.0,FM,b\r\n", got, 0), 1);
    CHECK_EQ(got[0].hz, 147000000u);
}

/* Open705 0.8.0's own MEMORY.CSV: other columns, 1000 channels at most */
static void test_open705(void)
{
    static char t[70000], back[70000];
    uint32_t dir, cluster, size;
    struct mem_ch out, c = { .hz = 145500000, .mode = RADIO_FM, .name = "NEW" };
    int bad = -1, n;

    CHECK_EQ(memory_parse("# Open705 memory channels (MENU > MEMORY): a line a channel.\r\n"
                          "Group,CH,Name,Frequency,Mode\r\n"
                          "00,,HF\r\n"
                          "00,00,40M FT8,7.074000,USB\r\n"
                          "01,,\"VHF, near\"\r\n"
                          "01,05,\"a \"\"b\"\", c\",145.500000,FM\r\n"
                          "02,07,,145,dv\r\n"
                          "03,01,bad mode,145.5,XX\r\n"
                          "03,100,bad CH,145.5,FM\r\n", got, &bad), 3);
    CHECK_EQ(bad, 2);
    CHECK_EQ(got[0].hz, 7074000u);
    CHECK_EQ(got[0].mode, RADIO_USB);
    CHECK_STR(got[0].name, "40M FT8");
    CHECK_EQ(got[1].hz, 145500000u);
    CHECK_STR(got[1].name, "a \"b\"  c");
    CHECK_EQ(got[2].hz, 145000000u);
    CHECK_EQ(got[2].mode, RADIO_DV);

    /* 1000 of them on the card: the first 100 read, and the file, with the
     * other 900, still there after ours is written */
    make_card();
    memset(chans, 0, sizeof chans);
    n = sprintf(t, "Group,CH,Name,Frequency,Mode\r\n");
    for (int i = 0; i < 1000; i++)
        n += sprintf(t + n, "%02d,%02d,\"Channel, number %d\",%d.%06d,FM\r\n", i / 100, i % 100, i, 144 + i / 500, i);
    CHECK_EQ(fat_write(ic705_dir, MEM_FILE, (const uint8_t *)t, (uint32_t)n, 0x5B87, 0), 0);
    host_text_clear();
    memory_load();
    CHECK(host_text_has("100 of its channels read, 900 more"));
    CHECK_EQ(memory_get(99, &out), 1);
    CHECK_EQ(out.hz, 144000099u);
    CHECK_STR(out.name, "Channel  number ");
    CHECK_EQ(host_heap_used, 0);
    memory_put(0, &c);
    host_rtos_ticks += SAVE_DELAY;
    memory_poll();
    CHECK_EQ(unsaved, 0);
    CHECK_EQ(sdp_file_dir(SDF_MEMORY, &dir), 0);
    CHECK_EQ(fat_find_in(dir, MEM_705_FILE, 0, &cluster, &size), 0);
    CHECK_EQ(size, (uint32_t)n);
    CHECK_EQ(fat_load(cluster, size, (uint8_t *)back, sizeof back), 0);
    CHECK(!memcmp(back, t, (size_t)n));
    memset(chans, 0, sizeof chans);
    memory_load();                      /* ours now */
    CHECK_EQ(memory_get(0, &out), 1);
    CHECK_STR(out.name, "NEW");
    CHECK_EQ(memory_get(99, &out), 1);
    CHECK_EQ(memory_get(98, &out), 1);
    memory_put(1, &c);                  /* a second change does not touch it */
    host_rtos_ticks += SAVE_DELAY;
    memory_poll();
    CHECK_EQ(fat_find_in(dir, MEM_705_FILE, 0, &cluster, &size), 0);
    CHECK_EQ(size, (uint32_t)n);
    memset(chans, 0, sizeof chans);
}

/* the fields on their own, for other files (mpad.c) */
static void test_fields(void)
{
    uint32_t hz = 0;

    CHECK_EQ(memory_parse_hz("7.074", &hz), 1);
    CHECK_EQ(hz, 7074000u);
    CHECK_EQ(memory_parse_hz("145230000", &hz), 1);
    CHECK_EQ(hz, 145230000u);
    CHECK_EQ(memory_parse_hz("1.2345678", &hz), 0);
    CHECK_EQ(memory_parse_hz("", &hz), 0);
    CHECK_EQ(memory_parse_mode("cw-r"), RADIO_CWR);
    CHECK_EQ(memory_parse_mode("rtty-r"), RADIO_RTTYR);     /* saved and recalled by name */
    CHECK_STR(memory_mode_name(RADIO_RTTYR), "RTTY-R");
    CHECK_EQ(memory_parse_mode("NXDN-N"), RADIO_NXDN48);
    CHECK_EQ(memory_parse_mode("XX"), -1);
}

/* format, then parse: the same channels */
static void test_round_trip(void)
{
    static struct mem_ch a[MEM_N];
    static char t[MEM_N * 80 + 512];
    int n;

    memset(a, 0, sizeof a);
    a[0] = (struct mem_ch){ .hz = 146520000, .mode = RADIO_FM, .name = "Calling" };
    a[41] = (struct mem_ch){ .hz = 3573000, .mode = RADIO_USB };
    a[99] = (struct mem_ch){ .hz = 1000000000, .mode = RADIO_AM, .name = "edge" };
    n = memory_format(t, sizeof t, a);
    CHECK(n > 0);
    CHECK(has(t, "1,146.520000,FM,Calling\r\n"));
    CHECK(has(t, "42,3.573000,USB,\r\n"));
    CHECK_EQ(memory_parse(t, got, 0), 3);
    CHECK(!memcmp(a, got, sizeof a));
    /* every channel full, the longest names: still fits the file's buffer */
    for (int i = 0; i < MEM_N; i++) {
        a[i] = (struct mem_ch){ .hz = 470000000 + (uint32_t)i, .mode = RADIO_NXDN48 };
        memset(a[i].name, 'W', MEM_NAME);
    }
    {
        static struct file_job j;

        CHECK(memory_format(j.text, TEXT_MAX, a) > 0);
    }
    /* too small a buffer: -1, not a cut file */
    CHECK_EQ(memory_format(t, 300, a), -1);
}

/* a change goes to the card SAVE_DELAY after it, and comes back at a start */
static void test_card(void)
{
    struct mem_ch c = { .hz = 162550000, .mode = RADIO_FM, .name = "NOAA" }, out;
    uint32_t cluster, size;

    make_card();
    memset(chans, 0, sizeof chans);
    card_read = unsaved = 0;
    memory_load();                      /* no file yet */
    CHECK_EQ(fat_find_in(ic705_dir, MEM_FILE, 0, &cluster, &size), E_NOFILE);
    memory_put(4, &c);
    CHECK_EQ(memory_get(4, &out), 1);
    CHECK_EQ(memory_get(5, &out), 0);
    memory_poll();                      /* too soon */
    CHECK(fat_find_in(ic705_dir, MEM_FILE, 0, &cluster, &size) != 0);
    host_rtos_ticks += SAVE_DELAY;
    memory_poll();
    CHECK_EQ(fat_find_in(ic705_dir, MEM_FILE, 0, &cluster, &size), 0);

    memset(chans, 0, sizeof chans);       /* as after a restart */
    card_read = 0;
    memory_load();
    CHECK_EQ(memory_get(4, &out), 1);
    CHECK_EQ(out.hz, 162550000u);
    CHECK(host_same(out.name, "NOAA"));

    memory_put(4, 0);                   /* emptied: gone from the file too */
    host_rtos_ticks += SAVE_DELAY;
    memory_poll();
    memset(chans, 0, sizeof chans);
    memory_load();
    CHECK_EQ(memory_get(4, &out), 0);

    /* a card error as the old file's clusters are given back: the file
     * is written, so not "again in a while" (and again, and again) */
    memory_put(6, &c);
    CHECK(fail_freeing(ic705_dir, MEM_FILE));
    host_text_clear();
    host_rtos_ticks += SAVE_DELAY;
    memory_poll();
    CHECK(host_card_failed());
    CHECK(host_text_has("old space not freed; run a disk check"));
    CHECK(!host_text_has(MEM_FILE));
    CHECK_EQ(unsaved, 0);
    memset(chans, 0, sizeof chans);
    memory_load();
    CHECK_EQ(memory_get(6, &out), 1);
    CHECK_EQ(out.hz, 162550000u);
    host_card_fail_after(0, 0);

    /* the file's text and channels from the heap only while read or
     * written; no room: not written now, still unsaved, written later */
    CHECK_EQ(host_heap_used, 0);
    memory_put(7, &c);
    host_heap_largest = sizeof(struct file_job) - 1;
    host_rtos_ticks += SAVE_DELAY;
    memory_poll();
    CHECK_EQ(unsaved, 1);
    CHECK_EQ(host_heap_full, 0);
    memset(chans, 0, sizeof chans);
    memory_load();                      /* no room to read: nothing changed */
    CHECK_EQ(memory_get(6, &out), 0);
    host_heap_largest = (size_t)-1;
    memory_put(7, &c);
    host_rtos_ticks += SAVE_DELAY;
    memory_poll();
    CHECK_EQ(unsaved, 0);
    memset(chans, 0, sizeof chans);
    memory_load();
    CHECK_EQ(memory_get(7, &out), 1);
    CHECK_EQ(memory_get(6, &out), 0);   /* (emptied by the memset before the write) */
    CHECK_EQ(host_heap_used, 0);
}

/* with \SHACKBOX\CONFIG on the card: written and read there; one left
 * in \IC-705 (not moved: the card was full) used there until it is */
static void test_card_config(void)
{
    struct mem_ch c = { .hz = 145500000, .mode = RADIO_FM, .name = "CALL" }, out;
    uint32_t cluster, size, home, cfg;

    make_card();
    memset(chans, 0, sizeof chans);
    card_read = unsaved = 0;
    CHECK_EQ(fat_mkdir(0, SDP_NEW_HOME, 0x5B87, 0, &home), 0);
    CHECK_EQ(fat_mkdir(home, SDP_D_CONFIG, 0x5B87, 0, &cfg), 0);
    memory_load();
    memory_put(2, &c);
    host_rtos_ticks += SAVE_DELAY;
    memory_poll();
    CHECK_EQ(fat_find_in(cfg, MEM_FILE, 0, &cluster, &size), 0);
    CHECK_EQ(fat_find_in(ic705_dir, MEM_FILE, 0, &cluster, &size), E_NOFILE);
    memset(chans, 0, sizeof chans);
    card_read = 0;
    memory_load();
    CHECK_EQ(memory_get(2, &out), 1);
    CHECK_EQ(out.hz, 145500000u);

    /* only \IC-705's: read and written there */
    CHECK_EQ(fat_rename(cfg, MEM_FILE, "X.CSV"), 0);
    CHECK_EQ(fat_find_in(cfg, "X.CSV", 0, &cluster, &size), 0);
    {
        static uint8_t copy[4096] __attribute__((aligned(4)));

        CHECK(size < sizeof copy);
        CHECK_EQ(fat_load(cluster, size, copy, sizeof copy), 0);
        CHECK_EQ(fat_write(ic705_dir, MEM_FILE, copy, size, 0x5B87, 0), 0);
    }
    memset(chans, 0, sizeof chans);
    card_read = 0;
    memory_load();
    CHECK_EQ(memory_get(2, &out), 1);
    memory_put(3, &c);
    host_rtos_ticks += SAVE_DELAY;
    memory_poll();
    CHECK_EQ(fat_find_in(cfg, MEM_FILE, 0, &cluster, &size), E_NOFILE);
    memset(chans, 0, sizeof chans);
    memory_load();
    CHECK_EQ(memory_get(3, &out), 1);
}

/* MEMORY.CSV's one cross-version change: beta.4 added the "FreeDV" mode
 * name (RADIO_FDV). A beta.0..beta.3 file (the modes LSB..NXDN) loads
 * unchanged; beta.4 parses the new "FreeDV" name too. The other way, an
 * older build (no "FreeDV") treats that mode as an unknown name and skips
 * the channel, keeping the rest of the file and never crashing: the same
 * path as any unknown mode (memory_parse_mode returns -1). */
static void test_upgrade(void)
{
    int bad = -1;
    int n;

    /* a file an older version wrote (every mode name that existed before
     * beta.4), loaded by beta.4: all parse, in order, mode kept */
    n = memory_parse("CH,FREQUENCY,MODE,NAME\r\n"
                     "1,1.840,LSB,a\r\n"
                     "2,14.074,USB,b\r\n"
                     "3,7.030,CW,c\r\n"
                     "4,7.030,CW-R,d\r\n"
                     "5,14.083,RTTY,e\r\n"
                     "6,1.000,AM,f\r\n"
                     "7,146.52,FM,g\r\n"
                     "8,101.1,WFM,h\r\n"
                     "9,145.0,DV,i\r\n"
                     "10,441.0,DMR,j\r\n"
                     "11,146.0,YSF,k\r\n"
                     "12,440.0,P25,l\r\n"
                     "13,433.0,M17,m\r\n"
                     "14,445.0,NXDN-N,n\r\n"
                     "15,445.0,NXDN,o\r\n", got, &bad);
    CHECK_EQ(n, 15);
    CHECK_EQ(bad, 0);
    CHECK_EQ(got[0].mode, RADIO_LSB);
    CHECK_EQ(got[1].mode, RADIO_USB);
    CHECK_EQ(got[13].mode, RADIO_NXDN48);
    CHECK_EQ(got[14].mode, RADIO_NXDN96);

    /* beta.4's new name parses to the new mode; older names still do */
    CHECK_EQ(memory_parse_mode("FreeDV"), RADIO_FDV);
    CHECK_EQ(memory_parse_mode("freedv"), RADIO_FDV);
    CHECK_EQ(memory_parse_mode("LSB"), RADIO_LSB);

    /* the reverse: a beta.4 file whose first channel is in the new mode,
     * read by a build that does not know the name. memory_parse_mode
     * returns -1 for any name not in its table, so such a channel is a bad
     * line and skipped while the rest load. Shown here with a name no
     * build knows, the same mechanism a pre-beta.4 build hits on "FreeDV" */
    n = memory_parse("1,14.236,NEWMODE,lost\r\n"
                     "2,14.074,USB,kept\r\n", got, &bad);
    CHECK_EQ(n, 1);                      /* only the known-mode channel */
    CHECK_EQ(bad, 1);                    /* the unknown-mode line counted bad, not a crash */
    CHECK_EQ(got[1].mode, RADIO_USB);
    CHECK(host_same(got[1].name, "kept"));
}

/* MEMEXT.CSV: a channel's repeater shift, tone/squelch and FM-N width,
 * both ways, byte for byte as the CHIRP import writes them */
static void test_ext(void)
{
    char line[160];
    struct mem_ch c;
    int ch, n;

    /* format: DUP-, 600 kHz, TSQL on 88.5 Hz (index 8), FM-N */
    memset(&c, 0, sizeof c);
    c.hz = 146520000u;
    c.dup = MEM_DUP_MINUS;
    c.offset = 600000u;
    c.tmode = TONE_TSQL;
    c.ctcss = 8;
    c.narrow = 1;
    CHECK(memory_ext_any(&c));
    n = memory_ext_format_line(line, sizeof line, 5, &c);
    CHECK(n > 0);
    CHECK_STR(line, "5,146.520000,-,0.600000,T88.5,T88.5,,N,,\r\n");

    /* TONE (sent only), no shift */
    memset(&c, 0, sizeof c);
    c.hz = 145230000u;
    c.tmode = TONE_TONE;
    c.ctcss = 12;                       /* 100.0 Hz */
    CHECK(memory_ext_any(&c));
    n = memory_ext_format_line(line, sizeof line, 7, &c);
    CHECK_STR(line, "7,145.230000,,,T100.0,,,,,\r\n");

    /* DTCS 023 reversed, DUP+ */
    memset(&c, 0, sizeof c);
    c.hz = 440000000u;
    c.dup = MEM_DUP_PLUS;
    c.offset = 5000000u;
    c.tmode = TONE_DTCS;
    c.dcs = 023;                        /* octal 023 = 19 */
    c.dcs_inv = 1;
    n = memory_ext_format_line(line, sizeof line, 9, &c);
    CHECK_STR(line, "9,440.000000,+,5.000000,D023R,D023R,,,,\r\n");

    /* a channel with nothing: no line is wanted for it */
    memset(&c, 0, sizeof c);
    c.hz = 7074000u;
    CHECK(!memory_ext_any(&c));

    /* parse a line the way the CHIRP import writes it (DUP-, TSQL, FM-N,
     * with SKIP/COMMENT the import's) */
    strcpy(line, "5,146.520000,-,0.600000,T88.5,T88.5,S,N,,repeater");
    CHECK_EQ(memory_ext_parse_line(line, &ch, &c), 1);
    CHECK_EQ(ch, 5);
    CHECK_EQ(c.hz, 146520000u);
    CHECK_EQ(c.dup, MEM_DUP_MINUS);
    CHECK_EQ(c.offset, 600000u);
    CHECK_EQ(c.tmode, TONE_TSQL);
    CHECK_EQ(c.ctcss, 8);
    CHECK_EQ(c.narrow, 1);
    CHECK_EQ(c.ext_keep, 1);

    /* a DCS line */
    strcpy(line, "9,440.000000,+,5.000000,D023R,D023R,,,,");
    CHECK_EQ(memory_ext_parse_line(line, &ch, &c), 1);
    CHECK_EQ(c.tmode, TONE_DTCS);
    CHECK_EQ(c.dcs, 023);
    CHECK_EQ(c.dcs_inv, 1);

    /* "split": OFFSET is where it transmits, as written, never a shift;
     * "off" keeps the line but adds no shift here */
    strcpy(line, "3,146.520000,split,0.600000,,,,,,");
    CHECK_EQ(memory_ext_parse_line(line, &ch, &c), 1);
    CHECK_EQ(c.dup, MEM_DUP_SPLIT);
    CHECK_EQ(c.offset, 600000);
    CHECK_EQ(c.ext_keep, 1);
    strcpy(line, "4,146.520000,off,,,,,,RXONLY:off,");
    CHECK_EQ(memory_ext_parse_line(line, &ch, &c), 1);
    CHECK_EQ(c.dup, MEM_DUP_SIMPLEX);

    /* the header and a comment: nothing to read */
    strcpy(line, "CH,FREQUENCY,DUPLEX,OFFSET,TXSQ,RXSQ,SKIP,NARROW,TX,COMMENT");
    CHECK_EQ(memory_ext_parse_line(line, &ch, &c), 0);
    strcpy(line, "# a comment");
    CHECK_EQ(memory_ext_parse_line(line, &ch, &c), 0);

    /* bad lines: wrong field count, an unknown duplex, a tone not in the
     * table, a bad DCS */
    strcpy(line, "5,146.52,-,0.6,T88.5,T88.5,,N,,too,many");    /* 11 fields */
    CHECK_EQ(memory_ext_parse_line(line, &ch, &c), -1);
    strcpy(line, "5,146.52,X,,,,,,,");
    CHECK_EQ(memory_ext_parse_line(line, &ch, &c), -1);
    strcpy(line, "5,146.52,,,T11.1,,,,,");                      /* no 11.1 Hz tone */
    CHECK_EQ(memory_ext_parse_line(line, &ch, &c), -1);
    strcpy(line, "5,146.52,,,D999N,,,,,");                      /* no DCS 999 */
    CHECK_EQ(memory_ext_parse_line(line, &ch, &c), -1);

    /* format then parse: the extras come back the same */
    memset(&c, 0, sizeof c);
    c.hz = 441000000u;
    c.dup = MEM_DUP_PLUS;
    c.offset = 5000000u;
    c.tmode = TONE_TONE;
    c.ctcss = 20;
    n = memory_ext_format_line(line, sizeof line, 42, &c);
    CHECK(n > 0 && line[n - 1] == '\n');
    line[n - 2] = 0;                    /* drop the CRLF before parsing */
    {
        struct mem_ch back;

        CHECK_EQ(memory_ext_parse_line(line, &ch, &back), 1);
        CHECK_EQ(ch, 42);
        CHECK_EQ(back.hz, c.hz);
        CHECK_EQ(back.dup, c.dup);
        CHECK_EQ(back.offset, c.offset);
        CHECK_EQ(back.tmode, c.tmode);
        CHECK_EQ(back.ctcss, c.ctcss);
        CHECK_EQ(back.narrow, 0);
    }
}

/* split, and D-STAR's route in three more columns */
static void test_ext_more(void)
{
    static const char *const bad[] = {
        "3,145.670000,-,0.600000,,,,,,,CQCQCQ,Q1ABC B,Q2XYZ G",     /* another's gateway */
        "3,145.670000,-,0.600000,,,,,,,CQCQCQ,,Q1ABC G", "3,145.670000,-,0.600000,,,,,,,CQ#,,",
        "3,145.670000,,,,,,,,,CQCQCQ,", "3,145.670000,split,abc,,,,,,", "3,145.670000,,,,,,,,,A,B,C,D",
    };
    char line[192];
    struct mem_ch c, back;
    int ch;

    strcpy(line, "2,14.195000,split,14.205000,,,,,,");
    CHECK_EQ(memory_ext_parse_line(line, &ch, &c), 1);
    CHECK_EQ(c.dup, MEM_DUP_SPLIT);
    CHECK_EQ(c.offset, 14205000);
    CHECK(memory_ext_any(&c));
    CHECK(memory_ext_format_line(line, sizeof line, 2, &c) > 0);
    CHECK(!strcmp(line, "2,14.195000,split,14.205000,,,,,,\r\n"));
    strcpy(line, "2,14.195000,split,,,,,,,");   /* no frequency: as before, nothing */
    CHECK_EQ(memory_ext_parse_line(line, &ch, &c), 1);
    CHECK_EQ(c.dup, MEM_DUP_SIMPLEX);

    strcpy(line, "3,145.670000,-,0.600000,,,,,,Hill,cqcqcq,Q1ABC B,Q1ABC  G");
    CHECK_EQ(memory_ext_parse_line(line, &ch, &c), 1);
    CHECK(!strcmp(c.ur, "CQCQCQ  ") && !strcmp(c.r1, "Q1ABC  B") && !strcmp(c.r2, "Q1ABC  G"));
    strcpy(line, "3,145.670000,,,,,,,,,U,,");   /* a command */
    CHECK_EQ(memory_ext_parse_line(line, &ch, &c), 1);
    CHECK(!strcmp(c.ur, "       U") && !c.r1[0]);
    CHECK(memory_ext_format_line(line, sizeof line, 3, &c) > 0);
    CHECK(!strcmp(line, "3,145.670000,,,,,,,,,U,,\r\n"));
    line[strlen(line) - 2] = 0;                 /* the readers take the line end off */
    CHECK_EQ(memory_ext_parse_line(line, &ch, &back), 1);
    CHECK(!strcmp(back.ur, c.ur));
    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        strcpy(line, bad[i]);
        CHECK_EQ(memory_ext_parse_line(line, &ch, &c), -1);
    }
}

/* the extras on the card: stored with a channel, read back; a MEMEXT.CSV
 * line the radio does not own (its COMMENT) kept while the channel it is on
 * is not re-stored */
static void test_card_ext(void)
{
    struct mem_ch c, out;
    static char text[EXT_MAX + 1];

    make_card();
    memset(chans, 0, sizeof chans);
    card_read = unsaved = 0;
    memory_load();                      /* no files yet */

    /* a channel stored with a shift, a tone and FM-N */
    memset(&c, 0, sizeof c);
    c.hz = 146520000u;
    c.mode = RADIO_FM;
    strcpy(c.name, "RPT");
    c.dup = MEM_DUP_MINUS;
    c.offset = 600000u;
    c.tmode = TONE_TSQL;
    c.ctcss = 8;
    c.narrow = 1;
    memory_put(4, &c);
    host_rtos_ticks += SAVE_DELAY;
    memory_poll();
    CHECK(read_file(MEMEXT_FILE, text, sizeof text) > 0);
    CHECK(has(text, "5,146.520000,-,0.600000,T88.5,T88.5,,N,,"));

    memset(chans, 0, sizeof chans);     /* as after a restart */
    card_read = 0;
    memory_load();
    CHECK_EQ(memory_get(4, &out), 1);
    CHECK_EQ(out.dup, MEM_DUP_MINUS);
    CHECK_EQ(out.offset, 600000u);
    CHECK_EQ(out.tmode, TONE_TSQL);
    CHECK_EQ(out.ctcss, 8);
    CHECK_EQ(out.narrow, 1);
    CHECK_EQ(out.ext_keep, 1);

    /* a MEMEXT line the CHIRP import left with a COMMENT (and a SKIP) on
     * channel 5: a store of a DIFFERENT channel keeps channel 5's line,
     * its comment and skip and all */
    {
        static const char withcom[] =
            "# extras\r\nCH,FREQUENCY,DUPLEX,OFFSET,TXSQ,RXSQ,SKIP,NARROW,TX,COMMENT\r\n"
            "5,146.520000,-,0.600000,T88.5,T88.5,S,N,,my repeater\r\n";
        uint32_t edir;

        CHECK_EQ(sdp_file_dir(SDF_MEMEXT, &edir), 0);
        CHECK_EQ(fat_done(fat_write(edir, MEMEXT_FILE, (const uint8_t *)withcom,
                                    (uint32_t)strlen(withcom), 0x5B87, 0)), 0);
    }
    memset(chans, 0, sizeof chans);
    card_read = 0;
    memory_load();                      /* reads the commented line */
    CHECK_EQ(memory_get(4, &out), 1);
    CHECK_EQ(out.ext_keep, 1);
    memset(&c, 0, sizeof c);
    c.hz = 7074000u;
    c.mode = RADIO_USB;
    memory_put(9, &c);                  /* channel 10, no extras */
    host_rtos_ticks += SAVE_DELAY;
    memory_poll();
    CHECK(read_file(MEMEXT_FILE, text, sizeof text) > 0);
    CHECK(has(text, "5,146.520000,-,0.600000,T88.5,T88.5,S,N,,my repeater"));

    /* re-storing channel 5 with no extras drops its line (comment and all) */
    memset(&c, 0, sizeof c);
    c.hz = 146520000u;
    c.mode = RADIO_FM;
    memory_put(4, &c);
    host_rtos_ticks += SAVE_DELAY;
    memory_poll();
    read_file(MEMEXT_FILE, text, sizeof text);
    CHECK(!has(text, "5,146.520000,-"));
    memset(chans, 0, sizeof chans);
    memory_load();
    CHECK_EQ(memory_get(4, &out), 1);
    CHECK_EQ(out.tmode, TONE_OFF);
    CHECK_EQ(out.dup, MEM_DUP_SIMPLEX);
}

/* a list sent from the computer: checked whole, in use at once */
static void test_file_put(void)
{
    static char text[8192];
    static const char list[] = "CH,FREQUENCY,MODE,NAME\r\n3,146.940000,FM,Hill\r\n100,7.074000,USB,FT8\r\n";
    static const char ext[] = "CH,FREQUENCY,DUPLEX,OFFSET,TXSQ,RXSQ,SKIP,NARROW,TX,COMMENT\r\n"
                              "3,146.940000,-,0.600000,T100.0,,,N,,note\r\n";
    static const char old[] = "Group,CH,Name,Frequency,Mode\r\n01,01,Old,146.94,FM\r\n";
    struct mem_ch c;
    uint32_t dir, cl, size, seq;

    make_card();
    memory_load();
    strcpy(text, list);
    CHECK(!memory_file_why(0, text));
    CHECK(!strcmp(text, list));             /* only read */
    strcpy(text, ext);
    CHECK(!memory_file_why(1, text));
    strcpy(text, "CH,FREQUENCY,MODE,NAME\r\n3,146.94,FM,Hill\r\n4,abc,FM,x\r\n");
    CHECK(has(memory_file_why(0, text), "1 lines"));
    strcpy(text, "CH,FREQUENCY,MODE,NAME\r\n");
    CHECK(has(memory_file_why(0, text), "no channels"));
    strcpy(text, "Group,CH,Name,Frequency,Mode\r\n01,01,Hill,146.94,FM\r\n");
    CHECK(has(memory_file_why(0, text), "Open705"));
    strcpy(text, "CH,FREQUENCY,DUPLEX\r\n3,146.94,sideways,0,,,,,,\r\n");
    CHECK(has(memory_file_why(1, text), "line 2"));

    seq = memory_seq();
    CHECK_EQ(memory_file_put(1, (const uint8_t *)ext, sizeof ext - 1, 0x5B87, 0), 0);
    CHECK_EQ(memory_seq(), seq);            /* the extras wait for the list */
    CHECK_EQ(memory_file_put(0, (const uint8_t *)list, sizeof list - 1, 0x5B87, 0), 0);
    CHECK(memory_seq() != seq);
    CHECK(memory_get(2, &c) && c.hz == 146940000 && !strcmp(c.name, "Hill"));
    CHECK(c.dup == MEM_DUP_MINUS && c.offset == 600000 && c.tmode == TONE_TONE && c.narrow);
    CHECK(memory_get(99, &c) && c.hz == 7074000);
    CHECK(!memory_get(0, &c));
    CHECK(!memory_unsaved());
    /* the next change on the radio keeps what came with it */
    CHECK(memory_get(99, &c));
    memory_put(4, &c);
    CHECK(memory_unsaved());
    memory_flush();
    CHECK(!memory_unsaved());
    CHECK(read_file("MEMEXT.CSV", text, sizeof text) > 0 && has(text, ",note"));
    CHECK(read_file("MEMORY.CSV", text, sizeof text) > 0 && has(text, "5,7.074000"));

    /* Open705's own list on the card: kept beside ours */
    CHECK_EQ(sdp_file_dir(SDF_MEMORY, &dir), 0);
    CHECK_EQ(fat_write(dir, "MEMORY.CSV", (const uint8_t *)old, sizeof old - 1, 0x5B87, 0), 0);
    memory_load();
    if (keep_file) {
        CHECK_EQ(memory_file_put(0, (const uint8_t *)list, sizeof list - 1, 0x5B87, 0), 0);
        CHECK_EQ(fat_find_in(dir, "MEMORY.705", 0, &cl, &size), 0);
        CHECK(!keep_file && memory_get(2, &c));
    } else {
        CHECK(!"Open705's list known");
    }
}

int main(void)
{
    test_parse();
    test_upgrade();
    test_fields();
    test_round_trip();
    test_ext();
    test_ext_more();
    test_card();
    test_open705();
    test_card_config();
    test_card_ext();
    test_file_put();
    return check_done("test_memory");
}
