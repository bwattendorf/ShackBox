/* A received call's information to drivers/call_rx.c: dv_call.h. */
#include <string.h>
#include "dv_call.h"
#include "call_rx.h"

#define CI_ALIVE 1
#define CI_END   2
#define CI_IDS   3
#define CI_TEXT  4
#define ALIVE_MS 500

static int mode, active;
void (*volatile dv_call_tap)(int type, int a, uint32_t src, uint32_t dst, const uint8_t *d, int n);
static uint32_t alive_at, now_ms;

static void post_mode(int type)
{
    uint8_t m = (uint8_t)mode;

    call_rx_post(type, &m, 1);
}

int dv_speaker_only;

void dv_call_relay(int codec, const uint8_t *b, int n)
{
    if (dv_call_tap)
        dv_call_tap(DV_TAP_FRAME, codec, 0, 0, b, n);
}

void dv_call_voice(int codec, const uint8_t *b, int n)
{
    if (!dv_speaker_only)
        dv_call_relay(codec, b, n);
}

#define PAGES 8
static struct dv_page pages[PAGES];
static volatile uint32_t page_wr, page_rd;

void dv_call_page(int m, int flags, uint32_t src, uint32_t dst)
{
    if (page_wr - page_rd >= PAGES)
        return;
    pages[page_wr % PAGES] = (struct dv_page){ src, dst, (uint8_t)m, (uint8_t)flags };
    __asm__ volatile("" ::: "memory");  /* the entry in place before the count */
    page_wr++;
}

int dv_call_paged(struct dv_page *out)
{
    if (page_rd == page_wr)
        return 0;
    __asm__ volatile("" ::: "memory");
    *out = pages[page_rd % PAGES];
    __asm__ volatile("" ::: "memory");
    page_rd++;
    return 1;
}

void dv_call_begin(int m)
{
    if (active && m == mode)
        return;
    if (active)
        post_mode(CI_END);
    mode = m;
    active = 1;
    if (dv_call_tap)
        dv_call_tap(DV_TAP_BEGIN, m, 0, 0, 0, 0);
    post_mode(CI_ALIVE);
    alive_at = now_ms;
}

void dv_call_end(void)
{
    if (!active)
        return;
    if (dv_call_tap)
        dv_call_tap(DV_TAP_END, 0, 0, 0, 0, 0);
    active = 0;
    post_mode(CI_END);
}

int dv_call_active(void)
{
    return active;
}

void dv_call_ids(int flags, uint32_t src, uint32_t dst, int x1, int x2)
{
    uint8_t p[10];

    if (!active)
        return;
    if (dv_call_tap)
        dv_call_tap(DV_TAP_IDS, flags, src, dst, 0, 0);
    p[0] = (uint8_t)mode;
    p[1] = (uint8_t)flags;
    p[2] = (uint8_t)(src >> 16);
    p[3] = (uint8_t)(src >> 8);
    p[4] = (uint8_t)src;
    p[5] = (uint8_t)(dst >> 16);
    p[6] = (uint8_t)(dst >> 8);
    p[7] = (uint8_t)dst;
    p[8] = (uint8_t)x1;
    p[9] = (uint8_t)x2;
    call_rx_post(CI_IDS, p, 10);
}

void dv_call_text(int field, const char *s, int n)
{
    uint8_t p[POST_MAX];

    if (!active)
        return;
    if (n > POST_MAX - 2)
        n = POST_MAX - 2;
    if (dv_call_tap)
        dv_call_tap(DV_TAP_TEXT, field, 0, 0, (const uint8_t *)s, n);
    p[0] = (uint8_t)mode;
    p[1] = (uint8_t)field;
    for (int i = 0; i < n; i++) {
        int c = s[i] & 0xFF;

        p[2 + i] = (uint8_t)(c >= 0x20 && c < 0x7F ? c : '?');
    }
    call_rx_post(CI_TEXT, p, n + 2);
}

void dv_call_tick(uint32_t ms)
{
    now_ms = ms;
    if (active && ms - alive_at >= ALIVE_MS) {
        post_mode(CI_ALIVE);
        alive_at = ms;
    }
}
