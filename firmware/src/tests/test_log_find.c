/* LOG.BIN's card driver with its search (apps/log/log_card.c) on a small
 * logbook in RAM: what FIND starts from, and what APPLY then lists. The
 * calls are made up. Needs the library (SBX_MODES_HOST_LIB). */

#include "host.h"

#ifdef LOG_SEARCH_NO_LIB
int main(void)
{
    printf("test_log_find: not run: no shackbox-modes PC build (SBX_MODES_HOST_LIB)\n");
    return check_done("test_log_find");
}
#else
/* the one part of apps/kit/app_kit.h this needs (the rest wants LVGL) */
#define APP_KIT_H
struct app_kit_span {
    uint8_t *at;
    uint32_t len;
    const char *what;
};
int app_kit_spans(struct app_kit_span *out, int max);
#include "../apps/log/log_card.c"

static const char BOOK[] =
    "ShackBox logbook <EOH>\n"
    "<CALL:5>K1AAA <QSO_DATE:8>20261201 <TIME_ON:6>120000 <BAND:3>20M <FREQ:9>14.074000 <MODE:3>FT8 <EOR>\n"
    "<CALL:5>K2BBB <QSO_DATE:8>20261202 <TIME_ON:6>120000 <BAND:3>40M <FREQ:8>7.030000 <MODE:2>CW <LOTW_QSL_RCVD:1>Y <EOR>\n"
    "<CALL:5>K3CCC <QSO_DATE:8>20261203 <TIME_ON:6>120000 <BAND:3>20M <FREQ:9>14.250000 <MODE:3>SSB <EOR>\n";
static uint8_t ram[32768] __attribute__((aligned(8)));

int app_kit_spans(struct app_kit_span *s, int max)
{
    (void)max;
    s[0].at = ram;
    s[0].len = sizeof ram;
    return 1;
}

int sdp_find(int d, const char *name, uint32_t *dir, uint32_t *cl, uint32_t *size)
{
    (void)d, (void)name;
    *dir = *cl = 2;
    *size = sizeof BOOK - 1;
    return 0;
}

void fat_reader_open(struct fat_reader *r, uint32_t cluster, uint32_t size)
{
    r->first = cluster;
    r->size = size;
}

/* whole sectors, never past the file's end, as fat.c's */
int fat_read_at(struct fat_reader *r, uint32_t off, uint8_t *dst, uint32_t n)
{
    if (off % 512 || off > r->size || n > r->size - off)
        return E_TOOBIG;
    memset(dst, 0, (n + 511) / 512 * 512);
    memcpy(dst, BOOK + off, n);
    return 0;
}

static struct log_snap s;

static void settle(void)
{
    for (int i = 0; i < 20; i++)
        log_poll();
    log_snap_get(&s);
}

int main(void)
{
    struct log_filter f;

    log_start();
    settle();
    CHECK_EQ(s.state, LGB_READY);
    CHECK_EQ(s.total, 3);
    CHECK(!strcmp(s.page[0].call, "K3CCC"));

    /* FIND the first time: "any" everywhere, and APPLY at once keeps all */
    memset(&f, 0x55, sizeof f);
    log_filter_get(&f);
    CHECK_EQ(f.band, -1);
    CHECK_EQ(f.mode_class, -1);
    CHECK(!log_filter_active(&f));
    log_search_set(&f);
    settle();
    CHECK_EQ(s.total, 3);
    CHECK(!log_filter_on());

    /* only the band picked: the mode stays "any" */
    log_filter_get(&f);
    f.band = 8;                         /* 20 m */
    log_search_set(&f);
    settle();
    CHECK(log_filter_on());
    CHECK_EQ(s.total, 2);
    CHECK(!strcmp(s.page[0].call, "K3CCC") && !strcmp(s.page[1].call, "K1AAA"));

    /* not confirmed, any band */
    log_filter_all(&f);
    f.unconfirmed = 1;
    log_search_set(&f);
    settle();
    CHECK_EQ(s.total, 2);

    /* cleared: FIND starts from "any" again */
    log_search_set(0);
    settle();
    CHECK_EQ(s.total, 3);
    CHECK(!log_filter_on());
    log_filter_get(&f);
    CHECK_EQ(f.band, -1);
    CHECK_EQ(f.mode_class, -1);
    return check_done("test_log_find");
}
#endif
