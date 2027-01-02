/* The one station look-up on a card (app/stn_card.c, stn_cp.c): a FAT16
 * card image with STATIONS.CSV, LOOKUP.BIN, LOOKUP.CSV and logs, the code
 * plug through the library's own reader (its PC build): the order of the
 * sources, a call in two of them, a portable call, by ID, files missing,
 * damaged and cut short, no card, no memory, a kept answer read once, a
 * page that asks more calls than are kept, and a code plug of 100,000
 * people in a few blocks. Made-up stations only. */
#include <stdio.h>
#include <stdlib.h>
#ifdef STN_NO_LIB
#include "host.h"
int main(void)
{
    printf("test_stn_card: not run: no PC build of the library with sbx_cp_* and sbx_lookup_*\n");
    return check_done("test_stn_card");
}
#else
#include "rtos.h"
#include "../fs/fat.c"
#include "../fs/sd_paths.c"
#include "../app/stn_card.c"
#include "cp_card.h"

static uint8_t image[16 << 20];
static uint32_t shack, config_dir, logs_dir, pota_dir, book_dir;
static uint8_t *plug;                   /* a CODEPLUG.BIN, 0 none */
static uint32_t plug_len, plug_reads;
static int plug_state = CPC_NONE;
static uint8_t cp_mem[1024];
static struct ids_info id_entry;
static uint32_t id_has, id_asked, id_stamp;
static int id_state;

int card_open(void)
{
    return 1;
}

/* ---- the code plug, in memory */

static int plug_read(void *ctx, uint32_t block, uint8_t *buf)
{
    (void)ctx;
    if ((block + 1) * 512 > plug_len)
        return 0;
    memcpy(buf, plug + block * 512, 512);
    plug_reads++;
    return 1;
}

int cp_card_state(void)
{
    return plug_state;
}

void *cp_card_reader(void)
{
    return plug_state == CPC_READY ? cp_mem : 0;
}

static int load_plug(const char *path)
{
    FILE *fp = fopen(path, "rb");
    long n;

    free(plug);
    plug = 0;
    plug_state = CPC_NONE;
    if (!fp)
        return 0;
    fseek(fp, 0, SEEK_END);
    n = ftell(fp);
    rewind(fp);
    plug = malloc((size_t)n);
    plug_len = (uint32_t)fread(plug, 1, (size_t)n, fp);
    fclose(fp);
    CHECK(sbx_cp_size() <= sizeof cp_mem);
    CHECK_EQ(sbx_cp_open(cp_mem, sizeof cp_mem, plug_read, 0), 0);
    plug_state = CPC_READY;
    return 1;
}

/* ---- IDS.BIN's answers (ids.c has a card of its own) */

void ids_want(uint32_t id)
{
    id_asked = id;
}

int ids_get(uint32_t id, struct ids_info *out)
{
    if (id != id_asked)
        return -1;
    if (id != id_has || id_state < 1)
        return 0;
    *out = id_entry;
    return 1;
}

int ids_state(void)
{
    return id_state;
}

int ids_stored(uint32_t *records, uint32_t *stamp)
{
    *records = id_state > 0;
    *stamp = id_state > 0 ? id_stamp : 0;
    return id_state;
}

/* ---- the card */

static void make_card(void)
{
    FILE *fp;

    if (system("rm -f stn_card.img; mkfs.vfat -C -F 16 stn_card.img 16384 >/dev/null") ||
        !(fp = fopen("stn_card.img", "rb"))) {
        CHECK(!"mkfs.vfat made an image");
        exit(1);
    }
    CHECK_EQ(fread(image, 1, sizeof image, fp), sizeof image);
    fclose(fp);
    host_card(image, sizeof image);
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_mkdir(0, "IC-705", 0x5B87, 0, &ic705_dir), 0);
    CHECK_EQ(fat_mkdir(0, SDP_NEW_HOME, 0x5B87, 0, &shack), 0);
    CHECK_EQ(fat_mkdir(shack, SDP_D_CONFIG, 0x5B87, 0, &config_dir), 0);
    CHECK_EQ(fat_mkdir(shack, SDP_D_LOGS, 0x5B87, 0, &logs_dir), 0);
    CHECK_EQ(fat_mkdir_n(logs_dir, SDP_D_POTA, 256, 0x5B87, 0, &pota_dir), 0);
    CHECK_EQ(fat_mkdir(logs_dir, SDP_D_BOOK, 0x5B87, 0, &book_dir), 0);
}

static uint8_t file[64 * 1024] __attribute__((aligned(4)));

static void put_file(uint32_t dir, const char *name, const void *data, uint32_t n)
{
    CHECK(n <= sizeof file);
    memcpy(file, data, n);
    CHECK_EQ(fat_done(fat_write(dir, name, file, n, 0x5B87, 0x6000)), 0);  /* 2025-12-07 12:00:00 */
}

static void put_text(uint32_t dir, const char *name, const char *text)
{
    put_file(dir, name, text, (uint32_t)strlen(text));
}

/* a new question: the remote task's turns until it is answered */
static int turns;
static struct stn_info look(const struct stn_q *q, int logs)
{
    struct stn_info i;

    stn_forget();
    for (int k = 0; k < STN_KEEP; k++)
        slots[k].gen = 0;
    for (turns = 0; turns < 3000 && !stn_ask(q, logs, &i); turns++)
        stn_card_poll();
    CHECK(turns < 3000);
    CHECK_EQ(host_heap_used, 0);
    return i;
}

static struct stn_info look_call(const char *call)
{
    struct stn_q q = { 0 };

    strcpy(q.call, call);
    return look(&q, 0);
}

static uint32_t put_rec(uint8_t *to, const char *call, const char *name, int svc, uint32_t at, int pos)
{
    struct sbx_lookup_rec r;

    memset(&r, 0, sizeof r);
    strcpy(r.call, call);
    strcpy(r.name, name);
    strcpy(r.qth, "Onlinetown");
    strcpy(r.state, "ON");
    strcpy(r.country, "Testland");
    r.source = svc;
    r.fetched = at;
    r.dxcc = 291;
    r.cq = 5;
    r.itu = 8;
    r.has_pos = pos;
    r.lat_e6 = 41000000;
    r.lon_e6 = -72000000;
    CHECK_EQ(sbx_lookup_cache_pack(&r, to, SBX_LOOKUP_CACHE_LEN), SBX_LOOKUP_CACHE_LEN);
    return SBX_LOOKUP_CACHE_LEN;
}

static void test_missing(void)
{
    struct stn_info i;
    struct stn_q q = { .call = "K1ABC" };

    /* no card at all: the prefix's word, and why there is no more */
    ic705_dir = 0;
    i = look_call("K1ABC");
    CHECK_STR(i.country, "United States");
    CHECK_EQ(i.approx, 1);
    CHECK_EQ(i.st[STN_F_ONLINE], STN_ST_NOCARD);
    make_card();
    /* an empty one: each file's own answer */
    i = look(&q, 1);
    CHECK_EQ(i.st[STN_F_PLUG], STN_ST_NOFILE);
    CHECK_EQ(i.st[STN_F_IDS], STN_ST_NOID);
    CHECK_EQ(i.st[STN_F_STATIONS], STN_ST_NOFILE);
    CHECK_EQ(i.st[STN_F_ONLINE], STN_ST_NOFILE);
    CHECK_EQ(i.st[STN_F_LOGS], STN_ST_NOFILE);
    CHECK_STR(i.name, "");
    q.id = 9990001;
    q.id_kind = STN_ID_DMR;
    i = look(&q, 0);
    CHECK_EQ(i.st[STN_F_IDS], STN_ST_NOFILE);
    plug_state = CPC_CHECKING;
    CHECK_EQ(look_call("K1ABC").st[STN_F_PLUG], STN_ST_CHECKING);
    plug_state = CPC_BAD;
    CHECK_EQ(look_call("K1ABC").st[STN_F_PLUG], STN_ST_BAD);
    plug_state = CPC_NONE;
    /* no room for the work: said, nothing taken */
    host_heap_largest = 100;
    CHECK_EQ(look_call("K1ABC").st[STN_F_STATIONS], STN_ST_NOMEM);
    host_heap_largest = (size_t)-1;
    /* not a call: answered at once, nothing asked */
    memset(&q, 0, sizeof q);
    strcpy(q.call, "CQCQCQ");
    CHECK_EQ(stn_ask(&q, 1, &i), 1);
    CHECK_STR(i.call, "");
}

/* the station page's draws and the remote task's turns until it is
 * answered: 1, or 0 not within @most turns */
static int page_asks(const struct stn_q *q, int most)
{
    struct stn_info i;

    for (int n = 0; n < most; n++) {
        if (stn_ask(q, STN_ASK_PAGE, &i))
            return 1;
        stn_card_poll();
        host_rtos_ticks += 1;
    }
    return 0;
}

/* SAVED on the station page: the records are those of the station on show,
 * whoever asked for what in between, and within the minute an answer is
 * kept too (the rows were there and SAVED was blank) */
static void test_saved(void)
{
    struct stn_q a = { .call = "K1ABC" }, b = { .call = "W2XYZ" };
    struct sbx_lookup_rec r;
    struct stn_info i;
    uint32_t was;

    CHECK(page_asks(&a, 500));
    CHECK_EQ(stn_saved(&a, 0, &r), 1);
    CHECK_STR(r.call, "K1ABC");
    CHECK_EQ(stn_saved(&a, 1, &r), 1);
    CHECK_EQ(stn_saved(&a, 2, &r), 0);
    CHECK_EQ(stn_saved(&b, 0, &r), 0);
    CHECK(page_asks(&b, 500));                          /* another station's page ... */
    CHECK_EQ(stn_saved(&b, 0, &r), 1);
    CHECK_STR(r.name, "Portable Pat");
    CHECK(page_asks(&a, 500));                          /* ... and the first one's again */
    CHECK_EQ(stn_saved(&a, 0, &r), 1);
    CHECK_EQ(stn_saved(&a, 1, &r), 1);
    /* the web page asks for another call meanwhile: the page's stay */
    while (!stn_ask(&b, STN_ASK_LOGS, &i))
        stn_card_poll();
    CHECK(page_asks(&a, 500));
    CHECK_EQ(stn_saved(&a, 0, &r), 1);
    /* the web page asked for it first, then the station page */
    stn_forget();
    for (int k = 0; k < STN_KEEP; k++)
        slots[k].gen = 0;
    CHECK(page_asks(&a, 500));
    while (!stn_ask(&b, STN_ASK_LOGS, &i))
        stn_card_poll();
    CHECK(page_asks(&b, 500));
    CHECK_EQ(stn_saved(&b, 0, &r), 1);
    /* both at once, for a while: neither makes the other ask for ever */
    was = answered;
    for (int n = 0; n < 2000; n++) {
        (void)stn_ask(&b, STN_ASK_PAGE, &i);
        if (n % 5 == 0)
            (void)stn_ask(&a, STN_ASK_LOGS, &i);
        stn_card_poll();
        host_rtos_ticks += 1;
    }
    CHECK(answered - was <= 1);
    CHECK_EQ(stn_saved(&b, 0, &r), 1);
    /* a station with none saved, and no card: settled too */
    strcpy(a.call, "K1ABD");
    CHECK(page_asks(&a, 500));
    CHECK_EQ(stn_saved(&a, 0, &r), 0);
    was = answered;
    for (int n = 0; n < 200; n++) {
        CHECK_EQ(stn_ask(&a, STN_ASK_PAGE, &i), 1);
        stn_card_poll();
    }
    CHECK_EQ(answered, was);
    was = ic705_dir;
    ic705_dir = 0;
    host_card(0, 0);
    strcpy(a.call, "K1ABE");
    CHECK(page_asks(&a, 5));
    CHECK_EQ(stn_ask(&a, STN_ASK_PAGE, &i), 1);
    ic705_dir = was;
    host_card(image, sizeof image);
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(host_heap_used, 0);
}

static void test_files(void)
{
    struct stn_info i;
    struct stn_q q = { .call = "K1ABC" };
    static uint8_t bin[60 * SBX_LOOKUP_CACHE_LEN];
    uint32_t n = 0;
    char call[STN_CALL];

    put_text(config_dir, STATIONS_FILE, "# mine\r\nW1ABC,FN42\r\nK1ABC,41.5,-72.5\r\nW1ABC/P,FN31pr\r\nQ1AAA,FN42");
    for (int k = 0; k < 50; k++) {      /* the ones wanted far into the file */
        format(call, sizeof call, "Q%dZZ%c", k % 10, 'A' + k % 26);
        n += put_rec(bin + n, call, "Someone", SBX_LOOKUP_QRZ, 1000, 1);
    }
    n += put_rec(bin + n, "K1ABC", "Old Name", SBX_LOOKUP_HAMQTH, 1700000000, 1);
    n += put_rec(bin + n, "K1ABC", "New Name", SBX_LOOKUP_QRZ, 1760000000, 1);
    n += put_rec(bin + n, "W2XYZ", "Portable Pat", SBX_LOOKUP_QRZ, 1760000000, 1);
    put_file(config_dir, LOOKUPS_FILE, bin, n);

    i = look(&q, 0);
    CHECK_STR(i.name, "New Name");                      /* the newer of two saved answers */
    CHECK_EQ(i.name_from.src, STN_S_ONLINE);
    CHECK_EQ(i.name_from.svc, SBX_LOOKUP_QRZ);
    CHECK_EQ(i.name_from.at, 1760000000);               /* its age */
    CHECK_STR(i.city, "Onlinetown");
    CHECK_EQ(i.dxcc, 291);
    CHECK_EQ(i.lat_e6, 41500000);                       /* STATIONS.CSV over the online place */
    CHECK_EQ(i.pos_from.src, STN_S_STATIONS);
    CHECK_EQ(i.pos_from.at, timeset_unix_of(2025, 12, 7, 12, 0, 0));    /* the file's date */
    CHECK_EQ(i.st[STN_F_STATIONS], STN_ST_FOUND);
    CHECK_EQ(i.st[STN_F_ONLINE], STN_ST_FOUND);
    /* what it sent is over both, and is not kept for the next question */
    strcpy(q.grid, "FN54");
    CHECK_EQ(stn_ask(&q, 0, &i), 1);
    CHECK_EQ(i.pos_from.src, STN_S_SENT);
    CHECK_STR(i.grid, "FN54");
    q.grid[0] = 0;
    CHECK_EQ(stn_ask(&q, 0, &i), 1);
    CHECK_EQ(i.pos_from.src, STN_S_STATIONS);
    /* kept: asked again, the card is not read */
    {
        uint32_t was = answered;

        for (int k = 0; k < 20; k++) {
            CHECK_EQ(stn_ask(&q, 0, &i), 1);
            stn_card_poll();
        }
        CHECK_EQ(answered, was);
        host_rtos_ticks += STN_KEEP_MS + 1000;          /* until it is old */
        CHECK_EQ(stn_ask(&q, 0, &i), 0);
        CHECK_STR(i.name, "New Name");                  /* shown meanwhile */
        stn_card_poll();
        CHECK_EQ(stn_ask(&q, 0, &i), 0);
        CHECK_STR(i.name, "New Name");
        for (int k = 0; k < 100; k++)
            stn_card_poll();
        CHECK_EQ(answered, was + 1);
    }

    test_saved();

    /* the last line of a file, with no line end */
    CHECK_EQ(look_call("Q1AAA").st[STN_F_STATIONS], STN_ST_FOUND);
    /* portable: its own line first, whatever the order in the file */
    i = look_call("W1ABC/P");
    CHECK_EQ(i.pos_from.src, STN_S_STATIONS);
    CHECK_EQ(i.home, 0);
    CHECK_STR(i.grid, "FN31pr");
    /* else its home call's, said so */
    i = look_call("W1ABC/M");
    CHECK_EQ(i.home, 1);
    CHECK_EQ(i.lat_e6, 42500000);
    i = look_call("W2XYZ/P");
    CHECK_STR(i.name, "Portable Pat");
    CHECK_EQ(i.home, 1);
    CHECK_EQ(i.pos_from.src, STN_S_ONLINE);
    /* somewhere else: the name still, not the home's place */
    i = look_call("VE3/W2XYZ");
    CHECK_STR(i.name, "Portable Pat");
    CHECK_EQ(i.pos_from.src, STN_S_PREFIX);
    CHECK_EQ(i.approx, 1);
    /* not there */
    i = look_call("K1ABD");
    CHECK_EQ(i.st[STN_F_STATIONS], STN_ST_MISS);
    CHECK_EQ(i.st[STN_F_ONLINE], STN_ST_MISS);
    CHECK_STR(i.name, "");

    /* LOOKUP.CSV: a place by call, below STATIONS.CSV */
    put_text(config_dir, HSC_FILE, "Q9AAA,10.5,20.5,1,1750000000\nK1ABC,1,1,0,1760000001\n");
    i = look_call("Q9AAA");
    CHECK_EQ(i.lat_e6, 10500000);
    CHECK_EQ(i.pos_from.svc, 1);
    CHECK_EQ(i.pos_from.at, 1750000000);
    CHECK_EQ(look_call("K1ABC").lat_e6, 41500000);

    /* damaged: a record's byte turned over (its CRC): not used; garbage and a cut file: no fault */
    bin[51 * SBX_LOOKUP_CACHE_LEN + 20] ^= 0x40;
    put_file(config_dir, LOOKUPS_FILE, bin, n - 100);
    i = look_call("K1ABC");
    CHECK_STR(i.name, "Old Name");
    for (unsigned k = 0; k < sizeof bin; k++)
        bin[k] = (uint8_t)(k * 7919 >> 3);
    put_file(config_dir, LOOKUPS_FILE, bin, 5000);
    put_file(config_dir, STATIONS_FILE, bin, 5000);
    i = look_call("K1ABC");
    CHECK_EQ(i.st[STN_F_STATIONS], STN_ST_MISS);
    CHECK_STR(i.name, "");
    /* a read that fails: said, and the rest still answers */
    {
        uint32_t c, s;

        put_text(config_dir, STATIONS_FILE, "K1ABC,FN42\r\n");
        CHECK_EQ(fat_find_in(config_dir, STATIONS_FILE, 0, &c, &s), 0);
        host_card_fail_read(v.data_lba + (c - 2) * v.spc, 1);
        i = look_call("K1ABC");
        CHECK(host_card_read_failed());
        CHECK_EQ(i.st[STN_F_STATIONS], STN_ST_BAD);
        CHECK_EQ(i.st[STN_F_ONLINE], STN_ST_FOUND);
        host_card_fail_read(0, 0);
    }
}

static void test_ids(void)
{
    struct stn_q q = { .id = 9990009, .id_kind = STN_ID_DMR };
    struct stn_info i;

    memset(&id_entry, 0, sizeof id_entry);
    strcpy(id_entry.callsign, "K1ABC");
    strcpy(id_entry.name, "Database Dan");
    strcpy(id_entry.city, "Idtown");
    strcpy(id_entry.country, "United States");
    id_has = 9990009;
    id_state = 1;
    id_stamp = 0x5E210000u;             /* 2027-01-01 00:00, as FAT has it */
    id_asked = 0;
    i = look(&q, 0);                    /* by the ID alone: the call, then what is known by it */
    CHECK_EQ(i.name_from.at, 1798761600);       /* the list's date, wherever the file is */
    CHECK_STR(i.call, "K1ABC");
    CHECK_STR(i.name, "Database Dan");
    CHECK_EQ(i.name_from.src, STN_S_IDS);
    CHECK_EQ(i.st[STN_F_IDS], STN_ST_FOUND);
    CHECK_EQ(i.st[STN_F_STATIONS], STN_ST_FOUND);
    CHECK_EQ(i.lat_e6, 42500000);
    q.id = 9990010;
    i = look(&q, 0);
    CHECK_EQ(i.st[STN_F_IDS], STN_ST_MISS);
    CHECK_STR(i.call, "");
    CHECK_EQ(i.dmr[0], 9990010);
    id_state = -1;
    CHECK_EQ(look(&q, 0).st[STN_F_IDS], STN_ST_BAD);
    id_state = 1;
    /* an ID that is another station's in the database: its name is not used */
    q.id = 9990009;
    strcpy(q.call, "W1ABC");
    i = look(&q, 0);
    CHECK_STR(i.name, "");
    CHECK_STR(i.call, "W1ABC");
    /* no answer from it ever: given up on */
    q.id = 5;
    id_asked = 0;
    CHECK(look(&q, 0).st[STN_F_IDS] == STN_ST_MISS);
    id_state = 0;
}

static void test_logs(void)
{
    struct stn_q q = { .call = "K1ABC" };
    struct stn_info i;
    char name[13], t[128];

    put_text(logs_dir, APPLOG_FILE,
             "x<EOH><CALL:5>K1ABC<QSO_DATE:8>20261101<TIME_ON:6>120000<BAND:3>20m<MODE:3>FT8<EOR>\n");
    put_text(logs_dir, CONTEST_FILE, "Q|20260627|180102|14250000|SSB|K1ABC|3A MA|2B CT*11\r\n");
    i = look(&q, 1);
    CHECK_EQ(i.past.n, 2);
    CHECK_EQ(i.past.last.date, 20261101);
    CHECK_EQ(i.past.last.log, STN_L_APPS);
    CHECK_EQ(i.past.cut, 0);
    CHECK_EQ(i.st[STN_F_LOGS], STN_ST_FOUND);
    i = look(&q, 0);                    /* a list does without */
    CHECK_EQ(i.past.n, 0);
    CHECK_EQ(i.st[STN_F_LOGS], STN_ST_WAIT);
    /* ... then the station page asks for them: a new look-up */
    CHECK_EQ(stn_ask(&q, 1, &i), 0);
    while (!stn_ask(&q, 1, &i))
        stn_card_poll();
    CHECK_EQ(i.past.n, 2);
    /* 80 days of POTA: the newest 64 read, and said to be cut */
    for (int k = 0; k < 80; k++) {
        format(name, sizeof name, "H26%02d%02d.ADI", 1 + k / 28, 1 + k % 28);
        format(t, sizeof t, "<EOH><CALL:5>W1ABC<QSO_DATE:8>2026%02d%02d<TIME_ON:6>120000<BAND:3>40m<MODE:2>CW<EOR>",
               1 + k / 28, 1 + k % 28);
        put_text(pota_dir, name, t);
    }
    strcpy(q.call, "W1ABC");
    i = look(&q, 1);
    CHECK_EQ(i.past.n, 64);
    CHECK_EQ(i.past.cut, 1);
    CHECK_EQ(i.past.last.date, 20260324);
    CHECK_EQ(i.past.last.log, STN_L_POTA);
    /* no contact with it: read, and none */
    strcpy(q.call, "K1ABD");
    i = look(&q, 1);
    CHECK_EQ(i.past.n, 0);
    CHECK_EQ(i.st[STN_F_LOGS], STN_ST_MISS);
}

/* more stations asked for than are kept: each is answered in the end, and
 * one dropped while it was looked up stops */
static void test_many(void)
{
    struct stn_info i;
    struct stn_q q = { 0 };
    int whole = 0;

    for (int k = 0; k < STN_KEEP * 3; k++) {
        format(q.call, sizeof q.call, "K%dABC", k % 10);
        q.id_kind = STN_ID_NXDN;
        q.id = (uint32_t)k + 1;
        CHECK_EQ(stn_ask(&q, 0, &i), 0);
        stn_card_poll();
        host_rtos_ticks += 10;
    }
    for (int n = 0; n < 500 && w; n++)
        stn_card_poll();
    for (int n = 0; n < 2000; n++)
        stn_card_poll();
    CHECK_EQ(host_heap_used, 0);
    for (int k = STN_KEEP * 2; k < STN_KEEP * 3; k++) {
        format(q.call, sizeof q.call, "K%dABC", k % 10);
        q.id = (uint32_t)k + 1;
        whole += stn_ask(&q, 0, &i);
    }
    CHECK_EQ(whole, STN_KEEP);
}

static void test_plug(void)
{
    struct stn_info i;
    struct stn_q q = { 0 };

    /* the Rust golden: Q1AAA is DMR 9990001, a private contact and a person */
    CHECK(load_plug(STN_GOLDEN));
    q.id = 9990001;
    q.id_kind = STN_ID_DMR;
    id_has = 9990001;                   /* and in IDS.BIN: a call in two sources */
    id_state = 1;
    strcpy(id_entry.callsign, "Q1AAA");
    i = look(&q, 0);
    CHECK_STR(i.call, "Q1AAA");
    CHECK_EQ(i.name_from.src, STN_S_CONTACT);
    CHECK_STR(i.city, "Testville");
    CHECK_EQ(i.place_from.src, STN_S_PEOPLE);
    CHECK_EQ(i.st[STN_F_PLUG], STN_ST_FOUND);
    i = look_call("Q1AAA");             /* by the call: the same */
    CHECK_STR(i.city, "Testville");
    CHECK_EQ(i.dmr[0], 9990001);
    i = look_call("Q1AAA/P");
    CHECK_STR(i.city, "Testville");
    i = look_call("Q0ZZZ");
    CHECK_EQ(i.st[STN_F_PLUG], STN_ST_MISS);
    CHECK_STR(i.name, "");
    /* a read that fails in the middle: said, no wrong name */
    plug_len = 1024;
    sbx_cp_open(cp_mem, sizeof cp_mem, plug_read, 0);
    i = look_call("Q1AAA");
    CHECK_EQ(i.st[STN_F_PLUG], STN_ST_BAD);
    CHECK_EQ(i.name_from.src, STN_S_NONE + (i.name[0] ? 99 : 0));
}

static void test_big(void)
{
    struct stn_q q = { 0 };
    struct stn_info i;
    uint32_t worst = 0, total = 0;
    int bad = 0, tries = 0;

    if (!load_plug(STN_BIG_DIR "/people100k.bin")) {
        printf("test_stn_card: the 100,000-person file is not there: that part not run\n"
               "  (cargo run --release -p codeplug --example big_people -- people100k.bin 100000)\n");
        return;
    }
    id_state = 0;
    CHECK_EQ(sbx_cp_count(cp_mem, SBX_CP_S_PEOPLE), 100000);
    for (int k = 0; k < 100000; k += 997, tries++) {
        char want[24];
        uint32_t at;

        memset(&q, 0, sizeof q);
        if (tries & 1) {
            q.id = 1000000u + 7u * (uint32_t)k;
            q.id_kind = STN_ID_DMR;
        } else {
            format(q.call, sizeof q.call, "Q%d%c%d", k % 10, 'A' + k / 10 % 26, k / 260);
        }
        CHECK_EQ(sbx_cp_open(cp_mem, sizeof cp_mem, plug_read, 0), 0);
        at = plug_reads;
        i = look(&q, 0);
        at = plug_reads - at;
        worst = at > worst ? at : worst;
        total += at;
        format(want, sizeof want, "Person %d", k);
        if (!k)
            strcpy(want, "OWN CONTACT");
        bad += strcmp(i.name, want) != 0;
        if (strcmp(i.name, want))
            printf("%s %u: %s, not %s\n", q.call, (unsigned)q.id, i.name, want);
    }
    CHECK_EQ(bad, 0);
    CHECK(worst <= 24);
    printf("test_stn_card: 100,000 people: %u blocks of 512 bytes at most a look-up, %u on average\n",
           (unsigned)worst, (unsigned)(total / (uint32_t)tries));
    q = (struct stn_q){ .call = "Q0A99999" };
    CHECK_EQ(look(&q, 0).st[STN_F_PLUG], STN_ST_MISS);
}

/* The one logbook's revisions: the station page must show the latest
 * revision of a contact and not show a deleted one (made-up calls). */
static void test_book_revisions(void)
{
    struct stn_q q = { 0 };
    struct stn_info i;

    make_card();                        /* a new one: no other log's "there is more" */
    /* BOOK\LOG.ADI, one ADIF record per line (no CK needed here):
     *  K7AAA (id 7) logged, then deleted  -> not worked
     *  K7BBB (id 8) logged                -> worked once
     *  K7CCC (id 9) logged 20M, then edited to 40M -> worked once, 40M */
    put_text(book_dir, BOOK_LOG_FILE,
        "<CALL:5>K7AAA<QSO_DATE:8>20261220<TIME_ON:6>120000<BAND:3>20M<MODE:3>FT8"
        "<APP_SHACKBOX_ID:1>7<APP_SHACKBOX_REV:1>0<EOR>\r\n"
        "<APP_SHACKBOX_ID:1>7<APP_SHACKBOX_REV:1>1<APP_SHACKBOX_DEL:1>Y<EOR>\r\n"
        "<CALL:5>K7BBB<QSO_DATE:8>20261220<TIME_ON:6>130000<BAND:3>20M<MODE:3>FT8"
        "<APP_SHACKBOX_ID:1>8<APP_SHACKBOX_REV:1>0<EOR>\r\n"
        "<CALL:5>K7CCC<QSO_DATE:8>20261220<TIME_ON:6>140000<BAND:3>20M<MODE:3>FT8"
        "<APP_SHACKBOX_ID:1>9<APP_SHACKBOX_REV:1>0<EOR>\r\n"
        "<CALL:5>K7CCC<QSO_DATE:8>20261220<TIME_ON:6>140000<BAND:3>40M<MODE:3>FT8"
        "<APP_SHACKBOX_ID:1>9<APP_SHACKBOX_REV:1>1<EOR>\r\n");

    strcpy(q.call, "K7AAA");            /* deleted: not shown as worked */
    i = look(&q, 1);
    CHECK_EQ(i.past.n, 0);
    CHECK_EQ(i.st[STN_F_LOGS], STN_ST_MISS);

    strcpy(q.call, "K7BBB");            /* a plain contact: worked once */
    i = look(&q, 1);
    CHECK_EQ(i.past.n, 1);
    CHECK_EQ(i.past.last.log, STN_L_APPS);

    strcpy(q.call, "K7CCC");            /* edited: once, at the latest band */
    i = look(&q, 1);
    CHECK_EQ(i.past.n, 1);
    CHECK_STR(i.past.last.band, "40M");
    CHECK_EQ(i.past.cut, 0);
}

int main(void)
{
    test_missing();
    test_files();
    test_ids();
    test_logs();
    test_many();
    test_plug();
    test_big();
    test_book_revisions();
    printf("test_stn_card: an answer kept takes %u bytes, %u are kept; the work area %u bytes of heap\n",
           (unsigned)sizeof(struct slot), STN_KEEP, (unsigned)sizeof(struct work));
    return check_done("test_stn_card");
}
#endif
