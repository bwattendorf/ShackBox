/* chirp_file.c: MENU > RADIO > MEMORY > CHIRP's IMPORT through shackbox-modes'
 * CHIRP reader (shackbox_chirp.h) and EXPORT, on a FAT16 card image in RAM
 * (as test_memory.c): counts, the refused rows and the receive-only
 * channels by the file's line, nothing changed before the confirm, the
 * .OLD copies before anything is written (and nothing changed when one
 * cannot be made), MEMORY.CSV and MEMEXT.CSV after, the heap given back.
 *
 * With the library's PC build (src/Makefile CHIRP_HOST_LIB) the real
 * reader runs; without it sim/fake_chirp.c stands in (-DCHIRP_FAKE_LIB)
 * and the checks only the library can pass (DCS, cross tones) are left
 * out. The fixtures are tests/data/chirp/'s, written by hand from CHIRP's
 * public CSV documentation, made-up channels and N0CALL-style names. */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include "rtos.h"
#include "../fs/fat.c"
#include "../fs/sd_paths.c"
#include "../app/memory.c"
#include "../app/chirp_csv.c"
#include "../app/chirp_file.c"

/* the IC-705's receive coverage (Icom's published specification), as
 * test_chirp_csv.c */
int radio_can_tune(uint32_t hz)
{
    return (hz >= 30000 && hz < 200000000) || (hz >= 400000000 && hz <= 470000000);
}

int card_open(void)
{
    return E_NOCARD;                    /* ic705_dir is set by the test */
}

static int region_jp;

int radio_region_jp(void)
{
    return region_jp;
}

static char file_buf[8192];

static int load_fixture(const char *name)
{
    static const char *const dirs[] = { "../../tests/data/chirp/", "tests/data/chirp/", "../tests/data/chirp/" };

    for (int i = 0; i < 3; i++) {
        char path[128];
        FILE *fp;
        int n;

        snprintf(path, sizeof path, "%s%s", dirs[i], name);
        if (!(fp = fopen(path, "rb")))
            continue;
        n = (int)fread(file_buf, 1, sizeof file_buf - 1, fp);
        fclose(fp);
        file_buf[n] = 0;
        return n;
    }
    CHECK(!"the fixture was found");
    return 0;
}

/* ------------------------------------------------------------ the card */

static uint8_t image[16 << 20];
static uint8_t zeros[64 * 512] __attribute__((aligned(4)));

static void make_card(void)
{
    uint32_t cluster, size;
    FILE *fp;

    if (system("rm -f chirpf.img; mkfs.vfat -C -F 16 chirpf.img 16384 >/dev/null") ||
        !(fp = fopen("chirpf.img", "rb"))) {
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
    memory_load();                      /* none yet: card_read set, so MEMORY.CSV is written */
}

static void put(const char *name, const char *text, int n)
{
    static uint8_t aligned[64 * 1024] __attribute__((aligned(4)));

    memcpy(aligned, text, (unsigned)n);
    CHECK_EQ(fat_done(fat_write(ic705_dir, name, aligned, (uint32_t)n, 0x5B87, 0)), 0);
}

/* CHIRP.CSV with @t */
static void put_text(const char *t)
{
    put(CHIRP_FILE, t, (int)strlen(t));
}

/* @name's text (NUL-ended) into a static buffer: its length, -1 none */
static char got_text[32 * 1024];

static int get(const char *name)
{
    uint32_t cluster, size;

    got_text[0] = 0;
    if (fat_find_in(ic705_dir, name, 0, &cluster, &size))
        return -1;
    if (!size)
        return 0;
    CHECK(size < sizeof got_text - 512);
    CHECK_EQ(fat_load(cluster, size, (uint8_t *)got_text, sizeof got_text - 1), 0);
    got_text[size] = 0;
    return (int)size;
}

/* where @needle is in @hay, 0 if not */
static const char *find(const char *hay, const char *needle)
{
    for (; *hay; hay++)
        if (!strncmp(hay, needle, strlen(needle)))
            return hay;
    return 0;
}

static int has(const char *hay, const char *needle)
{
    return find(hay, needle) != 0;
}

static int run_job(void)
{
    CHECK_EQ(chirp_file_state(), CHIRP_F_BUSY);
    chirp_file_poll();
    return chirp_file_state();
}

static int is_line(const struct chirp_line *l, int line, int ch, int why)
{
    return l->line == line && l->ch == ch && l->why == why;
}

/* ------------------------------------------------------------ the tests */

static const char old_ext[] = "# old\r\nCH,FREQUENCY,DUPLEX,OFFSET,TXSQ,RXSQ,SKIP,NARROW,TX,COMMENT\r\n"
                               "2,146.000000,,,,,S,,,stale\r\n50,7.074000,,,,,P,,,mine\r\n";

static void test_full(void)
{
    const struct chirp_import *imp;
    struct mem_ch c;
    char t[64];
    size_t heap = host_heap_used;
    int n, ext;

    for (int ch = 0; ch < MEM_N; ch++)
        memory_put(ch, 0);
    memory_put(0, &(struct mem_ch){ .hz = 7074000, .mode = RADIO_USB, .name = "OLD" });
    memory_put(49, &(struct mem_ch){ .hz = 7074000, .mode = RADIO_USB, .name = "KEPT" });
    memory_flush();
    CHECK(get(MEM_FILE) > 0 && has(got_text, "1,7.074000,USB,OLD") && has(got_text, "50,7.074000,USB,KEPT"));
    /* a MEMEXT.CSV from before: channel 50's line stays, channel 2's goes */
    put(MEMEXT_FILE, old_ext, (int)strlen(old_ext));

    /* no file */
    chirp_file_import();
    CHECK_EQ(run_job(), CHIRP_F_NOFILE);
    CHECK(chirp_file_import_list() == 0);
    chirp_file_done();
    CHECK_EQ(host_heap_used, heap);

    /* the full fixture: staged, nothing changed until applied */
    n = load_fixture("full.csv");
    put(CHIRP_FILE, file_buf, n);
    chirp_file_import();
    CHECK_EQ(run_job(), CHIRP_F_READ);
    CHECK(host_heap_used > heap);
    CHECK((imp = chirp_file_import_list()) != 0);
    if (!imp)
        return;
    CHECK_EQ(imp->rows, 13);
    CHECK_EQ(imp->taken, 13);
    CHECK_EQ(imp->skipped, 0);
    /* receive-only: 5 Duplex off, 6 WFM, 7 airband; by the file's line */
    CHECK_EQ(imp->rx_only, 3);
    CHECK_EQ(imp->n_rxo, 3);
    CHECK(is_line(&imp->rxo[0], 6, 5, SBX_CHIRP_WHY_DUPLEX_OFF));
    CHECK(is_line(&imp->rxo[1], 7, 6, SBX_CHIRP_WHY_MODE_RX_ONLY));
    CHECK(is_line(&imp->rxo[2], 8, 7, SBX_CHIRP_WHY_RX_OUTSIDE_BAND));
    CHECK_EQ(imp->ch[4].rx_only, SBX_CHIRP_WHY_DUPLEX_OFF);
    CHECK_EQ(imp->ch[0].rx_only, 0);
    CHECK_EQ(imp->drops[3], 2);                 /* Power on 1 and 2: never imported */
    CHECK_EQ(imp->drops[2], 0);                 /* D-STAR calls: 11's kept */
    CHECK_STR(imp->ch[10].route[0], "CQCQCQ  ");
    CHECK_EQ(imp->ch[1].duplex, SBX_CHIRP_DUPLEX_MINUS);
    CHECK_EQ(imp->ch[1].offset_hz, 600000);
    CHECK_EQ(imp->ch[1].tx_sq, SBX_CHIRP_SQ_TONE);
    CHECK_EQ(imp->ch[1].tx_tone_dhz, 1000);
    CHECK_EQ(imp->ch[2].narrow, 1);
    CHECK_EQ(imp->ch[3].duplex, SBX_CHIRP_DUPLEX_SPLIT);
    CHECK_EQ(imp->ch[3].tx_hz, 441000000);
#ifndef CHIRP_FAKE_LIB
    CHECK_EQ(imp->ch[3].tx_sq, SBX_CHIRP_SQ_DCS);   /* DTCS 047 RN */
    CHECK_EQ(imp->ch[3].tx_dcs_inv, 1);
    CHECK_EQ(imp->ch[4].rx_sq, SBX_CHIRP_SQ_DCS);   /* Cross Tone->DTCS */
#endif
    chirp_file_ranges(t, sizeof t, imp);
    CHECK_STR(t, "1-12, 100");
    CHECK(memory_get(0, &c) && c.hz == 7074000);    /* not yet */
    CHECK(!memory_get(1, &c));
    CHECK(get(MEM_OLD_FILE) < 0);

    /* confirmed: the .OLD copies, then the channels and both files */
    CHECK_EQ(chirp_file_apply(), 1);
    CHECK_EQ(run_job(), CHIRP_F_APPLIED);
    CHECK_EQ(chirp_file_applied(&ext), 13);
    CHECK_EQ(ext, 1);
    chirp_file_done();
    CHECK_EQ(chirp_file_state(), CHIRP_F_IDLE);
    CHECK_EQ(host_heap_used, heap);
    CHECK(memory_get(0, &c) && c.hz == 146520000 && c.mode == RADIO_FM);
    CHECK_STR(c.name, "N0CALL");
    CHECK(memory_get(4, &c) && c.hz == 162550000);  /* receive-only, still a channel */
    CHECK(memory_get(99, &c) && c.hz == 446500000);
    CHECK(memory_get(49, &c) && c.hz == 7074000);   /* not in the file: kept */
    CHECK_STR(c.name, "KEPT");
    CHECK(get(MEM_OLD_FILE) > 0 && has(got_text, "1,7.074000,USB,OLD"));
    CHECK(get(MEM_FILE) > 0 && has(got_text, "1,146.520000,FM,N0CALL") && has(got_text, "50,7.074000,USB,KEPT"));
    CHECK(!has(got_text, "OLD"));
    CHECK(get(MEMEXT_OLD_FILE) == (int)strlen(old_ext) && has(got_text, "stale"));
    CHECK(get(MEMEXT_FILE) > 0);
    CHECK(has(got_text, "CH,FREQUENCY,DUPLEX,OFFSET,TXSQ,RXSQ,SKIP,NARROW,TX,COMMENT\r\n"));
    CHECK(has(got_text, "\r\n2,146.940000,-,0.600000,T100.0,"));
    CHECK(has(got_text, "\r\n3,147.300000,+,0.600000,T123.0,T123.0,S,N,,") ||
          has(got_text, "\r\n3,147.300000,+,0.600000,T88.5,T88.5,S,N,,"));
    CHECK(has(got_text, "\r\n5,162.550000,off,") && has(got_text, "RXONLY:off"));
    CHECK(has(got_text, "RXONLY:mode") && has(got_text, "RXONLY:rx-band"));
    CHECK(has(got_text, "\r\n50,7.074000,,,,,P,,,mine\r\n"));      /* the old one, not named: kept */
    CHECK(!has(got_text, "stale"));                                 /* channel 2's: replaced */
    CHECK(has(got_text, "Simplex calling"));
    CHECK(!has(got_text, "\r\n12,"));                               /* nothing besides frequency, mode, name */
    /* in channel order: 2 before 50 before 100's none */
    CHECK(find(got_text, "\r\n2,") < find(got_text, "\r\n50,"));
}

static void test_refused(void)
{
    const struct chirp_import *imp;
    size_t heap = host_heap_used;
    int n = load_fixture("bad.csv");

    put(CHIRP_FILE, file_buf, n);
    chirp_file_import();
    CHECK_EQ(run_job(), CHIRP_F_READ);
    imp = chirp_file_import_list();
    CHECK(imp != 0);
    if (imp) {
        CHECK_EQ(imp->rows, 16);
        CHECK_EQ(imp->taken, 1);                /* 40, the first; its second row refused */
        CHECK_EQ(imp->skipped, 15);
        CHECK(imp->set[39] && imp->ch[39].rx_hz == 146520000);
        CHECK_STR(imp->ch[39].name, "GOOD");
        CHECK_EQ(imp->n_refused, CHIRP_FIRST);
        CHECK(is_line(&imp->refused[0], 2, 0, SBX_CHIRP_WHY_LOCATION));
        CHECK_EQ(imp->refused[2].line, 4);
        CHECK_EQ(imp->rx_only, 0);
    }
    chirp_file_done();
    CHECK_EQ(host_heap_used, heap);

    /* a Location again: the first row counts, the second refused by its line */
    put_text("Location,Frequency\n7,146.52\n7,146.55\n");
    chirp_file_import();
    CHECK_EQ(run_job(), CHIRP_F_READ);
    imp = chirp_file_import_list();
    CHECK(imp && imp->taken == 1 && imp->ch[6].rx_hz == 146520000);
    CHECK(imp && is_line(&imp->refused[0], 3, 7, SBX_CHIRP_WHY_LOCATION_REPEAT));
    chirp_file_done();

    /* transmit outside the bands after the offset: receive-only, and in Japan
     * the US 2 m top is not amateur */
    put_text("Location,Frequency,Duplex,Offset\n1,147.900,+,0.600\n2,147.000,,\n");
    chirp_file_import();
    CHECK_EQ(run_job(), CHIRP_F_READ);
    imp = chirp_file_import_list();
    CHECK(imp && imp->rx_only == 1 && is_line(&imp->rxo[0], 2, 1, SBX_CHIRP_WHY_TX_OUTSIDE_BAND));
    CHECK(imp && imp->ch[0].tx_hz == 148500000);
    chirp_file_done();
#ifndef CHIRP_FAKE_LIB
    region_jp = 1;                              /* Japan's 2 m: 144-146 MHz */
    chirp_file_import();
    CHECK_EQ(run_job(), CHIRP_F_READ);
    imp = chirp_file_import_list();
    CHECK(imp && imp->rx_only == 2);
    chirp_file_done();
    region_jp = 0;
#endif
    CHECK_EQ(host_heap_used, heap);
}

static void test_cancel_and_errors(void)
{
    struct mem_ch c;
    size_t heap = host_heap_used;

    /* cancelled: nothing changes, no .OLD made, the heap given back */
    CHECK_EQ(fat_done(fat_delete(ic705_dir, MEM_OLD_FILE)), 0);
    put_text("Location,Frequency\r\n50,146.55\r\n");
    chirp_file_import();
    CHECK_EQ(run_job(), CHIRP_F_READ);
    chirp_file_done();
    CHECK_EQ(host_heap_used, heap);
    CHECK(memory_get(49, &c) && c.hz == 7074000);
    CHECK_EQ(chirp_file_apply(), 0);
    CHECK(get(MEM_OLD_FILE) < 0);

    /* done while the job waits: its outcome let go */
    chirp_file_import();
    chirp_file_done();
    CHECK_EQ(run_job(), CHIRP_F_IDLE);
    CHECK_EQ(host_heap_used, heap);

    /* APPLY let go before it began: nothing changed */
    chirp_file_import();
    CHECK_EQ(run_job(), CHIRP_F_READ);
    CHECK_EQ(chirp_file_apply(), 1);
    chirp_file_done();
    CHECK_EQ(run_job(), CHIRP_F_IDLE);
    CHECK(memory_get(49, &c) && c.hz == 7074000);
    CHECK(get(MEM_OLD_FILE) < 0);
    CHECK_EQ(host_heap_used, heap);

    /* the .OLD copy cannot be written: not imported, nothing changed */
    chirp_file_import();
    CHECK_EQ(run_job(), CHIRP_F_READ);
    CHECK_EQ(chirp_file_apply(), 1);
    {                                           /* MEMORY.OLD's directory entry not written */
        char n83[11];
        uint32_t lba;
        int index, found;

        name83(MEM_OLD_FILE, n83);
        CHECK_EQ(dir_slot(ic705_dir, n83, &lba, &index, &found), 0);
        CHECK(!found);
        host_card_fail_write(lba, 1);
    }
    CHECK_EQ(run_job(), CHIRP_F_NOBACKUP);
    CHECK(host_card_failed());
    host_card_fail_write(0, 0);
    chirp_file_done();
    CHECK(memory_get(49, &c) && c.hz == 7074000);
    CHECK_STR(c.name, "KEPT");
    CHECK_EQ(host_heap_used, heap);

    /* not CHIRP's; empty */
    put_text("CH,FREQUENCY,MODE,NAME\r\n1,146.52,FM,X\r\n");
    chirp_file_import();
    CHECK_EQ(run_job(), CHIRP_F_NOTCHIRP);
    chirp_file_done();
    put_text("");
    chirp_file_import();
    CHECK_EQ(run_job(), CHIRP_F_EMPTY);
    chirp_file_done();
    CHECK_EQ(host_heap_used, heap);

    /* a file of many sectors, a row across each sector's end */
    {
        static char big[60000];
        const struct chirp_import *imp;
        int len = format(big, sizeof big, "Location,Name,Frequency,Mode,Comment\r\n");

        for (int i = 0; len < (int)sizeof big - 200; i++)
            len += format(big + len, (int)sizeof big - len, "%d,ROW %d,146.%03d,FM,padding padding padding\r\n",
                          i % 120 + 1, i, i % 1000);
        put(CHIRP_FILE, big, len);
        chirp_file_import();
        CHECK_EQ(run_job(), CHIRP_F_READ);
        imp = chirp_file_import_list();
        CHECK(imp && imp->taken == MEM_N && imp->rows > 900);
        CHECK(imp && imp->skipped == imp->rows - MEM_N);
        CHECK(imp && imp->ch[99].rx_hz == 146099000);
        chirp_file_done();
    }

    /* too big */
    {
        static char huge[CHIRP_FILE_MAX + 2];

        memset(huge, 'x', sizeof huge);
        memcpy(huge, "Location,Frequency\n", 19);
        CHECK_EQ(fat_done(fat_write(ic705_dir, CHIRP_FILE, (const uint8_t *)huge, sizeof huge - 1, 0x5B87, 0)), 0);
        chirp_file_import();
        CHECK_EQ(run_job(), CHIRP_F_BIG);
        chirp_file_done();
        CHECK_EQ(host_heap_used, heap);
    }

    /* no heap: refused, nothing changes */
    host_heap_largest = 1000;
    put_text("Location,Frequency\r\n1,146.55\r\n");
    chirp_file_import();
    CHECK_EQ(run_job(), CHIRP_F_NOMEM);
    chirp_file_done();
    chirp_file_export(1);
    CHECK_EQ(run_job(), CHIRP_F_NOMEM);
    chirp_file_done();
    host_heap_largest = (size_t)-1;
    CHECK_EQ(host_heap_full, 0);
    CHECK(memory_get(0, &c) && c.hz == 146520000);
}

static void test_export(void)
{
    const struct chirp_import *imp;
    struct mem_ch c;
    size_t heap = host_heap_used;
    int ext;

    /* EXPORT: never over a file without being asked */
    chirp_file_export(0);
    CHECK_EQ(run_job(), CHIRP_F_EXISTS);
    chirp_file_done();
    CHECK(get(CHIRP_FILE) == 30);               /* the last one put there */
    chirp_file_export(1);
    CHECK_EQ(run_job(), CHIRP_F_WROTE);
    CHECK_EQ(chirp_file_exported(), 14);        /* 13 imported, 1 kept */
    chirp_file_done();
    CHECK_EQ(host_heap_used, heap);

    /* and back: the same channels */
    {
        static struct mem_ch before[MEM_N];

        for (int ch = 0; ch < MEM_N; ch++)
            memory_get(ch, &before[ch]);
        for (int ch = 0; ch < MEM_N; ch++)
            memory_put(ch, 0);
        chirp_file_import();
        CHECK_EQ(run_job(), CHIRP_F_READ);
        imp = chirp_file_import_list();
        CHECK(imp && imp->taken == 14 && imp->skipped == 0);
        CHECK_EQ(chirp_file_apply(), 1);
        CHECK_EQ(run_job(), CHIRP_F_APPLIED);
        CHECK_EQ(chirp_file_applied(&ext), 14);
        chirp_file_done();
        for (int ch = 0; ch < MEM_N; ch++) {
            CHECK(memory_get(ch, &c) == (before[ch].hz != 0));
            CHECK_EQ(c.hz, before[ch].hz);
            if (before[ch].hz) {
                CHECK_EQ(c.mode, before[ch].mode);
                CHECK_STR(c.name, before[ch].name);
            }
        }
    }

    /* with \SHACKBOX\CONFIG (sd_paths.h): \IC-705's used while it is
     * there (not moved), else CONFIG, the panel saying which */
    {
        static const char head[12] __attribute__((aligned(4))) = "Location\r\n";
        uint32_t home, cfg, cl, sz;

        CHECK_EQ(fat_mkdir(0, SDP_NEW_HOME, 0x5B87, 0, &home), 0);
        CHECK_EQ(fat_mkdir(home, SDP_D_CONFIG, 0x5B87, 0, &cfg), 0);
        CHECK_EQ(fat_done(fat_write(ic705_dir, CHIRP_FILE, (const uint8_t *)head, 10, 0x5B87, 0)), 0);
        CHECK_EQ(chirp_file_dir(), ic705_dir);
        CHECK_STR(chirp_file_path(), "\\IC-705\\CHIRP.CSV");
        CHECK_EQ(fat_done(fat_delete(ic705_dir, CHIRP_FILE)), 0);
        CHECK_EQ(chirp_file_dir(), cfg);
        CHECK_STR(chirp_file_path(), "\\SHACKBOX\\CONFIG\\CHIRP.CSV");
        chirp_file_export(1);
        CHECK_EQ(run_job(), CHIRP_F_WROTE);
        chirp_file_done();
        CHECK_EQ(fat_find_in(cfg, CHIRP_FILE, 0, &cl, &sz), 0);
        CHECK_EQ(fat_find_in(ic705_dir, CHIRP_FILE, 0, &cl, &sz), E_NOFILE);
    }

    /* no card */
    ic705_dir = 0;
    chirp_file_import();
    CHECK_EQ(run_job(), CHIRP_F_NOCARD);
    chirp_file_done();
    chirp_file_export(1);
    CHECK_EQ(run_job(), CHIRP_F_NOCARD);
    chirp_file_done();
}

static int has_end(const char *s, const char *end)
{
    size_t a = strlen(s), b = strlen(end);

    return a >= b && !strcmp(s + a - b, end);
}

static void test_ranges_and_extras(void)
{
    static struct chirp_import imp;
    sbx_chirp_chan c;
    char t[64];

    memset(&imp, 0, sizeof imp);
    chirp_file_ranges(t, sizeof t, &imp);
    CHECK_STR(t, "");
    imp.set[0] = imp.set[2] = imp.set[3] = imp.set[4] = imp.set[99] = 1;
    chirp_file_ranges(t, sizeof t, &imp);
    CHECK_STR(t, "1, 3-5, 100");
    memset(imp.set, 0, sizeof imp.set);
    for (int ch = 0; ch < MEM_N; ch += 2)
        imp.set[ch] = 1;
    chirp_file_ranges(t, 24, &imp);
    CHECK(strlen(t) < 24);
    CHECK(has_end(t, "..."));
    memset(&c, 0, sizeof c);
    CHECK(!chirp_file_has_extras(&c));
    c.skip = SBX_CHIRP_SKIP_SKIP;
    CHECK(chirp_file_has_extras(&c));
    c.skip = 0;
    c.rx_only = SBX_CHIRP_WHY_RX_OUTSIDE_BAND;
    CHECK(chirp_file_has_extras(&c));
    CHECK_STR(chirp_file_drop_name(3), "power");
    CHECK_STR(chirp_file_drop_name(9), "?");
}

int main(void)
{
    make_card();
    test_full();
    test_refused();
    test_cancel_and_errors();
    test_export();
    test_ranges_and_extras();
    return check_done("test_chirp_file");
}
