/* JS8 inbox and relay: see js8_inbox.h. A thin layer over
 * sbx_js8_inbox_* (crates/js8 inbox.rs). No FreeRTOS, no LVGL: logic only,
 * host-tested in tests/test_js8_inbox.c. */
#include "lib.h"
#include "js8_inbox.h"

/* Case-insensitive equality of two NUL-ended strings (the firmware has no
 * strcasecmp). */
static int ci_eq(const char *a, const char *b)
{
    for (;; a++, b++) {
        char ca = *a, cb = *b;
        if (ca >= 'a' && ca <= 'z')
            ca = (char)(ca - 32);
        if (cb >= 'a' && cb <= 'z')
            cb = (char)(cb - 32);
        if (ca != cb)
            return 0;
        if (!ca)
            return 1;
    }
}

/* Room for the inbox state the library lends (sbx_js8_inbox_bytes, ~5 kB
 * for 32 notes); checked against the real size at init. */
#define MEM_BYTES  8192
/* The pending send queue: a relay or a delivery the operator may send. */
#define PEND_N     8
#define PEND_LEN   128

static uint8_t mem[MEM_BYTES];
static int ok;
static int relay_on;                    /* RAM only, OFF at every start */
static int dirty;

static struct {
    char text[PEND_LEN];
    int note;                           /* the note delivered when sent, or -1 */
} pend[PEND_N];
static int pend_head, pend_n;

int js8_inbox_init(void)
{
    ok = 0;
    relay_on = 0;
    dirty = 0;
    pend_head = 0;
    pend_n = 0;
    if (sbx_js8_inbox_bytes() > sizeof mem)
        return -1;
    if (sbx_js8_inbox_init(mem, sizeof mem) != 0)
        return -1;
    ok = 1;
    return 0;
}

int js8_inbox_ok(void)
{
    return ok;
}

static void enqueue(const char *text, int note)
{
    int i;

    if (pend_n >= PEND_N || !text || !text[0])
        return;
    i = (pend_head + pend_n) % PEND_N;
    format(pend[i].text, (int)sizeof pend[i].text, "%s", text);
    pend[i].note = note;
    pend_n++;
}

int js8_inbox_feed(const char *my_call, const char *text, uint32_t utc_s)
{
    struct sbx_js8_action a;
    int kind;

    if (!ok)
        return SBX_JS8_INBOX_IGNORE;
    kind = sbx_js8_inbox_handle(mem, my_call, text, utc_s, &a);
    switch (kind) {
    case SBX_JS8_INBOX_STORED:
        dirty = 1;
        break;
    case SBX_JS8_INBOX_QUERY: {
        /* Queue every note held for the station that asked, oldest first. */
        int n = sbx_js8_inbox_count(mem);
        struct sbx_js8_note note;
        char line[PEND_LEN];
        for (int i = 0; i < n && pend_n < PEND_N; i++) {
            if (sbx_js8_inbox_get(mem, i, &note) != 0)
                continue;
            if (!ci_eq(note.to, a.call))
                continue;
            if (sbx_js8_inbox_deliver(mem, i, line, sizeof line) > 0)
                enqueue(line, i);
        }
        break;
    }
    case SBX_JS8_INBOX_RELAY:
        /* Off by default: a relay is only queued once the operator turns
         * relaying on, and even then the operator's send keys it. */
        if (relay_on)
            enqueue(a.text, -1);
        break;
    default:
        break;
    }
    return kind;
}

int js8_inbox_count(void)
{
    return ok ? sbx_js8_inbox_count(mem) : 0;
}

int js8_inbox_note(int i, struct sbx_js8_note *out)
{
    return ok ? sbx_js8_inbox_get(mem, i, out) : -1;
}

void js8_inbox_remove(int i)
{
    if (ok) {
        sbx_js8_inbox_remove(mem, i);
        dirty = 1;
    }
}

void js8_inbox_clear_all(void)
{
    if (ok) {
        sbx_js8_inbox_clear(mem);
        dirty = 1;
    }
}

int js8_inbox_relay(void)
{
    return relay_on;
}

void js8_inbox_set_relay(int on)
{
    relay_on = on ? 1 : 0;
}

int js8_inbox_pending(char *buf, int cap)
{
    int len;

    if (pend_n <= 0 || cap <= 0)
        return 0;
    format(buf, cap, "%s", pend[pend_head].text);
    len = (int)strlen(buf);
    return len;
}

void js8_inbox_pending_done(void)
{
    if (pend_n <= 0)
        return;
    if (ok && pend[pend_head].note >= 0) {
        sbx_js8_inbox_mark(mem, pend[pend_head].note);
        dirty = 1;
    }
    pend_head = (pend_head + 1) % PEND_N;
    pend_n--;
}

int js8_inbox_pending_count(void)
{
    return pend_n;
}

void js8_inbox_queue_deliver(int i)
{
    char line[PEND_LEN];

    if (ok && sbx_js8_inbox_deliver(mem, i, line, sizeof line) > 0)
        enqueue(line, i);
}

void js8_inbox_load(const uint8_t *buf, uint32_t len)
{
    if (ok)
        sbx_js8_inbox_load(mem, buf, len);
    dirty = 0;
}

uint32_t js8_inbox_save(uint8_t *buf, uint32_t cap)
{
    return ok ? sbx_js8_inbox_save(mem, buf, cap) : 0;
}

uint32_t js8_inbox_save_len(void)
{
    return ok ? sbx_js8_inbox_save_len(mem) : 0;
}

int js8_inbox_dirty(void)
{
    return dirty;
}

void js8_inbox_saved(void)
{
    dirty = 0;
}
