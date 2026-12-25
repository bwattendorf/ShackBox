/* NAVTEX's pure parts: see navtex_msg.h */
#include "lib.h"
#include "navtex_msg.h"

void navtex_list_clear(struct navtex_list *l)
{
    l->n = 0;
    l->used = 0;
}

/* the oldest message gone, the arena closed up behind it */
static void drop_oldest(struct navtex_list *l)
{
    uint16_t len;

    if (l->n <= 0)
        return;
    len = l->e[0].len;
    memmove(l->arena, l->arena + len, (unsigned)(l->used - len));
    l->used -= len;
    memmove(&l->e[0], &l->e[1], (unsigned)(l->n - 1) * sizeof l->e[0]);
    l->n--;
    for (int i = 0; i < l->n; i++)
        l->e[i].off -= len;
}

int navtex_list_add(struct navtex_list *l, char station, char subject, int serial, int complete,
                    int errors, const char *text, int len, uint32_t hz, uint16_t date, uint16_t time)
{
    struct navtex_entry *e;
    int cut = 0;

    if (len < 0)
        len = 0;
    if (len > NAVTEX_TEXT) {
        len = NAVTEX_TEXT;
        cut = 1;
    }
    while (l->n >= NAVTEX_LIST || l->used + len > NAVTEX_ARENA)
        drop_oldest(l);
    e = &l->e[l->n];
    memset(e, 0, sizeof *e);
    e->station = station;
    e->subject = subject;
    e->serial = (uint8_t)(serial < 0 ? 0 : serial > 99 ? 99 : serial);
    e->complete = complete != 0;
    e->cut = (uint8_t)cut;
    e->errors = (uint16_t)(errors < 0 ? 0 : errors > 65535 ? 65535 : errors);
    e->len = (uint16_t)len;
    e->off = l->used;
    e->hz = hz;
    e->date = date;
    e->time = time;
    e->id = ++l->next_id;
    memcpy(l->arena + l->used, text, (unsigned)len);
    l->used += (uint16_t)len;
    return l->n++;
}

int navtex_list_find(const struct navtex_list *l, uint32_t id)
{
    for (int i = 0; i < l->n; i++)
        if (l->e[i].id == id)
            return i;
    return -1;
}

const char *navtex_list_text(const struct navtex_list *l, int i)
{
    return l->arena + l->e[i].off;
}

int navtex_mandatory(char subject)
{
    return subject == 'A' || subject == 'B' || subject == 'D' || subject == 'L';
}

static uint32_t bit_of(char c)
{
    return c >= 'A' && c <= 'Z' ? 1u << (c - 'A') : 0;
}

int navtex_shows(char station, char subject, int serial, uint32_t stations, uint32_t subjects)
{
    if (serial == 0 || navtex_mandatory(subject))
        return 1;
    return (stations & bit_of(station)) && (subjects & bit_of(subject));
}

static int count_bits(uint32_t m)
{
    int n = 0;

    for (; m; m &= m - 1)
        n++;
    return n;
}

int navtex_hidden_kinds(uint32_t subjects)
{
    uint32_t off = ~subjects & NAVTEX_ALL;

    off &= ~(bit_of('A') | bit_of('B') | bit_of('D') | bit_of('L'));
    return count_bits(off);
}

int navtex_hidden_stations(uint32_t stations)
{
    return count_bits(~stations & NAVTEX_ALL);
}

int navtex_list_shown(const struct navtex_list *l, uint32_t stations, uint32_t subjects, int *out)
{
    int k = 0;

    for (int i = l->n - 1; i >= 0; i--)
        if (navtex_shows(l->e[i].station, l->e[i].subject, l->e[i].serial, stations, subjects))
            out[k++] = i;
    return k;
}

const char *navtex_kind_name(char subject)
{
    switch (subject) {
    case 'A': return "Navigational warning";
    case 'B': return "Meteorological warning";
    case 'C': return "Ice report";
    case 'D': return "Search and rescue, piracy";
    case 'E': return "Meteorological forecast";
    case 'F': return "Pilot and VTS service";
    case 'G': return "AIS service";
    case 'H': return "LORAN";
    case 'J': return "GNSS";
    case 'K': return "Other navigation aids";
    case 'L': return "Navigational warning (more)";
    case 'T': return "Test";
    case 'V': case 'W': case 'X': case 'Y': return "Special service";
    case 'Z': return "No messages on hand";
    default: return subject >= 'A' && subject <= 'Z' ? "Not in use" : "";
    }
}

int navtex_file_name(char *out, char station, char subject, int serial, int try_n)
{
    if (try_n < 0 || try_n > 26 || serial < 0 || serial > 99) {
        out[0] = 0;
        return -1;
    }
    if (try_n == 0)
        format(out, 13, "%c%c%02d.TXT", station, subject, serial);
    else
        format(out, 13, "%c%c%02d%c.TXT", station, subject, serial, 'A' + try_n - 1);
    return 0;
}

/* @s into out at *at, LF as CR LF, as far as @cap - @keep leaves room */
static void put_text(char *out, int cap, int keep, int *at, const char *s, int n)
{
    for (int i = 0; i < n; i++) {
        int need = s[i] == '\n' ? 2 : 1;

        if (*at + need > cap - keep)
            return;
        if (s[i] == '\n')
            out[(*at)++] = '\r';
        out[(*at)++] = s[i];
    }
}

#define TAIL 160                        /* NNNN and the received line at most */

int navtex_file_text(char *out, int cap, const struct navtex_entry *e, const char *text)
{
    char t[TAIL];
    int at = 0, n;

    if (cap < TAIL + 16)
        return 0;
    n = format(t, sizeof t, "ZCZC %c%c%02d\n", e->station, e->subject, e->serial);
    put_text(out, cap, 0, &at, t, n);
    put_text(out, cap, TAIL, &at, text, e->len);
    if (e->date)
        n = format(t, sizeof t, "\nNNNN\nReceived %04d-%02d-%02d %02d:%02d UTC", 1980 + (e->date >> 9),
                   e->date >> 5 & 15, e->date & 31, e->time >> 11, e->time >> 5 & 63);
    else
        n = format(t, sizeof t, "\nNNNN\nReceived (no GPS time)");
    put_text(out, cap, 0, &at, t, n);
    n = format(t, sizeof t, " on %lu.%01lu kHz; %u characters lost%s%s\n", (unsigned long)(e->hz / 1000),
               (unsigned long)(e->hz % 1000 / 100), (unsigned)e->errors, e->complete ? "" : "; cut short",
               e->cut ? "; longer than kept" : "");
    put_text(out, cap, 0, &at, t, n);
    return at;
}
