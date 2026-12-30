/* The web keyboard's keys and state (web_kbd.h): the Wi-Fi task puts, the
 * gui task takes; no LVGL here (web_kbd_lv.c finds the field), so the
 * host tests run it whole. */
#include "FreeRTOS.h"
#include "task.h"
#include "lib.h"
#include "web_kbd.h"

#define NOTE_MS 5000                    /* a note shown to the page this long */

_Static_assert((WEB_KBD_RING & (WEB_KBD_RING - 1)) == 0, "the ring a power of 2");
_Static_assert(WEB_KBD_PUT_MAX <= WEB_KBD_RING, "a whole POST fits an empty ring");

static uint8_t ring[WEB_KBD_RING];
static volatile unsigned ring_in, ring_out;     /* the Wi-Fi task moves in, the gui task out */
static volatile uint32_t seen_ms;               /* the page's last request */
static volatile uint8_t seen;

/* what the page reads: written by the gui task, read by the Wi-Fi task,
 * each inside a critical section */
static struct {
    char name[WEB_KBD_NAME_MAX + 1];
    char text[WEB_KBD_TEXT_MAX + 1];
    uint8_t focus, flags, note;
    uint32_t note_ms, seq;
} st;

void web_kbd_reset(void)
{
    ring_in = ring_out = 0;
    seen = 0;
    seen_ms = 0;
    memset(&st, 0, sizeof st);
}

static void heard(uint32_t now)
{
    seen_ms = now;
    seen = 1;
}

int web_kbd_put(const uint8_t *keys, int n, uint32_t now)
{
    unsigned in = ring_in;

    heard(now);
    if (n < 0 || n > WEB_KBD_PUT_MAX || (unsigned)n > WEB_KBD_RING - (in - ring_out))
        return -1;
    for (int i = 0; i < n; i++)
        ring[(in + (unsigned)i) & (WEB_KBD_RING - 1)] = keys[i];
    __asm__ volatile("" ::: "memory");  /* the keys in place before the count */
    ring_in = in + (unsigned)n;
    return 0;
}

int web_kbd_waiting(void)
{
    return ring_in != ring_out;
}

int web_kbd_connected(uint32_t now)
{
    return seen && now - seen_ms < WEB_KBD_SEEN_MS;
}

int web_kbd_note(uint32_t *at)
{
    if (at)
        *at = st.note_ms;
    return st.note;
}

static void note(int n, uint32_t now)
{
    taskENTER_CRITICAL();
    st.note = (uint8_t)n;
    st.note_ms = now ? now : 1;
    taskEXIT_CRITICAL();
}

static int is_key(int k)
{
    return (k >= 0x20 && k <= 0x7E) || k == WK_BACK || k == WK_DEL || k == WK_LEFT ||
           k == WK_RIGHT || k == WK_HOME || k == WK_END || k == WK_ENTER || k == WK_ESC;
}

/* @f's name and text for the page (a password's as stars), its flags */
static void keep_state(const struct web_kbd_field *f)
{
    const char *name = f && f->name ? f->name : "";
    const char *text = f && f->text ? f->text(f->ctx) : "";
    int n, from = 0;

    if (!text)
        text = "";
    n = (int)strlen(text);
    if (n > WEB_KBD_TEXT_MAX) {         /* its end, where the typing is */
        from = n - WEB_KBD_TEXT_MAX;
        while (from < n && ((uint8_t)text[from] & 0xC0) == 0x80)
            from++;                     /* not half a character */
    }
    taskENTER_CRITICAL();
    st.focus = f != 0;
    st.flags = f ? (uint8_t)f->flags : 0;
    format(st.name, sizeof st.name, "%s", name);
    if (f && (f->flags & WK_PASSWORD)) {
        int i;

        for (i = 0; i < n - from; i++)
            st.text[i] = '*';
        st.text[i] = 0;
    } else {
        format(st.text, sizeof st.text, "%s", text + from);
    }
    st.seq++;
    taskEXIT_CRITICAL();
}

static uint8_t field_open;              /* a text field was open at the last look */

void web_kbd_run(const struct web_kbd_field *f, uint32_t now)
{
    unsigned out = ring_out, in = ring_in;

    field_open = f != 0;
    int live = f != 0;                  /* keys still go to @f */

    __asm__ volatile("" ::: "memory");  /* the count read before the keys */
    for (; out != in; out++) {
        int k = ring[out & (WEB_KBD_RING - 1)];

        if (!is_key(k))
            continue;
        if (!f) {
            note(WK_NOTE_NO_FIELD, now);
            continue;
        }
        if (!live)
            continue;                   /* after Enter or Esc: the field may be gone */
        if (k == WK_ENTER && !(f->flags & WK_ENTER_OK)) {
            note(WK_NOTE_PRESS_OK, now);        /* the operator's own OK, never ours */
            continue;
        }
        f->key(f->ctx, k);
        if (k == WK_ENTER || k == WK_ESC)
            live = 0;
    }
    ring_out = out;
    if (live || !f)
        keep_state(f);
}

static int json_str(char *out, int size, int at, const char *s)
{
    for (; *s && at < size - 3; s++) {
        uint8_t c = (uint8_t)*s;

        if (c == '"' || c == '\\') {
            out[at++] = '\\';
            out[at++] = (char)c;
        } else if (c == '\n') {           /* a multi-line field's line break */
            out[at++] = '\\';
            out[at++] = 'n';
        } else if (c < 0x20) {
            out[at++] = ' ';            /* any other control: a space (two bytes at most each) */
        } else {
            out[at++] = (char)c;
        }
    }
    if (*s)
        return -1;
    out[at] = 0;
    return at;
}

int web_kbd_json(char *out, int size, uint32_t now)
{
    char name[WEB_KBD_NAME_MAX + 1], text[WEB_KBD_TEXT_MAX + 1];
    unsigned focus, flags, n, seq;
    uint32_t n_ms;
    int at;

    heard(now);
    taskENTER_CRITICAL();
    memcpy(name, st.name, sizeof name);
    memcpy(text, st.text, sizeof text);
    focus = st.focus;
    flags = st.flags;
    n = st.note;
    n_ms = st.note_ms;
    seq = st.seq;
    taskEXIT_CRITICAL();
    if (!n_ms || now - n_ms >= NOTE_MS)
        n = WK_NOTE_NONE;
    if (size < 16)
        return -1;
    at = format(out, size, "{\"field\":\"");
    if ((at = json_str(out, size, at, name)) < 0)
        return -1;
    at += format(out + at, size - at, "\",\"focus\":%u,\"pw\":%u,\"enter\":%u,\"text\":\"", focus,
                 flags & WK_PASSWORD ? 1u : 0u, flags & WK_ENTER_OK ? 1u : 0u);
    if (at >= size - 1 || (at = json_str(out, size, at, text)) < 0)
        return -1;
    at += format(out + at, size - at, "\",\"note\":%u,\"seq\":%u}", n, seq);
    return at < size - 1 ? at : -1;
}

int web_kbd_shown(uint32_t now)
{
    return field_open && web_kbd_connected(now);
}
