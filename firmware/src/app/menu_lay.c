/* The operator's own MENU: see menu_lay.h */
#include "menu_lay.h"

#define HEAD "SHACKBOX-MENU 1"

/* MENU's three pages as built in: menu_ui.c's menu_tiles, what each opens
 * (tools/test_menu_tiles.py holds the two together) */
static const uint8_t menu_items[ML_MENU_PAGES][MENU_TILES] = {
    { ML_SCOPE, P_AUDIO, P_VMEM, P_METER, P_SWR, P_MEM, P_SCAN, P_MPAD, P_REC, P_SET },
    { P_DVMEM, P_CS, ML_CD, P_REPLY, P_HOTSPOT, P_PIC, P_GPS, P_DTMF, P_DIGI, P_SET },
    { P_FT8, P_APRS, P_CW, P_KEYER, P_MORSE, P_WORLD, P_SCOUT, P_POTA, P_SAT, P_SET },
};

_Static_assert(ML_MENU_PAGES * MENU_TILES + MENU_DIGI_N + MENU_SET_N <= ML_ITEMS_MAX, "ml_list's room");
_Static_assert(P_N < ML_SCOPE, "a page's number is no special item's");

int ml_default_at(int slot)
{
    int p = slot / MENU_TILES, i = slot % MENU_TILES;

    if (slot < 0 || slot >= ML_SLOTS)
        return ML_NONE;
    return p < ML_MENU_PAGES ? menu_items[p][i] : menu_digi_tiles[p - ML_MENU_PAGES][i];
}

void ml_default(struct menu_lay *l)
{
    for (int i = 0; i < ML_SLOTS; i++)
        l->at[i] = (uint8_t)ml_default_at(i);
    for (int i = 0; i < ML_NAMES; i++) {
        l->named[i] = ML_NONE;
        l->name[i][0] = 0;
    }
}

int ml_is_default(const struct menu_lay *l)
{
    for (int i = 0; i < ML_SLOTS; i++)
        if (l->at[i] != ml_default_at(i))
            return 0;
    for (int i = 0; i < ML_NAMES; i++)
        if (l->named[i] != ML_NONE)
            return 0;
    return 1;
}

/* the catalogue with repeats: MENU's tiles, DIGITAL's modes, SET's pages */
#define RAW_MENU (ML_MENU_PAGES * MENU_TILES)
#define RAW_N    (RAW_MENU + MENU_DIGI_N + MENU_SET_N)

static int raw(int i)
{
    if (i < RAW_MENU)
        return menu_items[i / MENU_TILES][i % MENU_TILES];
    i -= RAW_MENU;
    if (i < MENU_DIGI_N)
        return menu_digi_modes[i].page;
    return menu_nav_set_page(i - MENU_DIGI_N);
}

int ml_catalog(int i)
{
    for (int r = 0; r < RAW_N; r++) {
        int it = raw(r), seen = it == ML_NONE;

        for (int k = 0; k < r && !seen; k++)
            seen = raw(k) == it;
        if (!seen && i-- == 0)
            return it;
    }
    return ML_NONE;
}

int ml_list(const struct menu_lay *l, uint8_t *out)
{
    int n = 0;

    for (int placed = 0; placed < 2; placed++) {
        uint8_t seen[256 / 8] = { 1 };  /* (ML_NONE) */

        for (int i = 0; i < ML_SLOTS; i++)
            if (!placed)
                seen[l->at[i] / 8] |= (uint8_t)(1u << l->at[i] % 8);
        for (int k = 0; placed && k < n; k++)
            seen[out[k] / 8] |= (uint8_t)(1u << out[k] % 8);
        for (int r = 0; r < RAW_N; r++) {
            int it = raw(r);

            if (seen[it / 8] >> it % 8 & 1)
                continue;
            seen[it / 8] |= (uint8_t)(1u << it % 8);
            out[n++] = (uint8_t)it;
        }
    }
    return n;
}

static int known(int item)
{
    for (int r = 0; r < RAW_N; r++)
        if (item != ML_NONE && raw(r) == item)
            return 1;
    return 0;
}

int ml_placed(const struct menu_lay *l, int item)
{
    for (int i = 0; i < ML_SLOTS; i++)
        if (item != ML_NONE && l->at[i] == item)
            return 1;
    return 0;
}

static int has_set(const struct menu_lay *l)
{
    for (int i = 0; i < ML_MENU_PAGES * MENU_TILES; i++)
        if (l->at[i] == P_SET)
            return 1;
    return 0;
}

int ml_swap(struct menu_lay *l, int a, int b)
{
    uint8_t t;

    if (a < 0 || b < 0 || a >= ML_SLOTS || b >= ML_SLOTS)
        return ML_E_BAD;
    t = l->at[a];
    l->at[a] = l->at[b];
    l->at[b] = t;
    if (has_set(l))
        return 0;
    l->at[b] = l->at[a];
    l->at[a] = t;
    return ML_E_SET;
}

int ml_put(struct menu_lay *l, int slot, int item)
{
    uint8_t was;

    if (slot < 0 || slot >= ML_SLOTS || (item != ML_NONE && !known(item)))
        return ML_E_BAD;
    was = l->at[slot];
    l->at[slot] = (uint8_t)item;
    if (has_set(l))
        return 0;
    l->at[slot] = was;
    return ML_E_SET;
}

/* ------------------------------------------------------------ the names */

const char *ml_name(const struct menu_lay *l, int item)
{
    for (int i = 0; i < ML_NAMES; i++)
        if (item != ML_NONE && l->named[i] == item)
            return l->name[i];
    return 0;
}

/* @n characters of @s as @item's name: spaces at the ends dropped */
static int rename_n(struct menu_lay *l, int item, const char *s, int n)
{
    int at = -1;

    while (n && s[0] == ' ')
        s++, n--;
    while (n && s[n - 1] == ' ')
        n--;
    if (!known(item) || n > ML_NAME_MAX)
        return ML_E_BAD;
    for (int i = 0; i < n; i++)
        if (s[i] < 0x20 || s[i] > 0x7E)
            return ML_E_BAD;
    for (int i = ML_NAMES - 1; i >= 0; i--)
        if (l->named[i] == ML_NONE)
            at = i;
    for (int i = 0; i < ML_NAMES; i++)
        if (l->named[i] == item)
            at = i;
    if (!n) {
        if (at >= 0 && l->named[at] == item)
            l->named[at] = ML_NONE;
        return 0;
    }
    if (at < 0)
        return ML_E_FULL;
    l->named[at] = (uint8_t)item;
    for (int i = 0; i < n; i++)
        l->name[at][i] = s[i];
    l->name[at][n] = 0;
    return 0;
}

int ml_rename(struct menu_lay *l, int item, const char *name)
{
    int n = 0;

    while (name[n] && n <= ML_NAME_MAX * 2)
        n++;
    return rename_n(l, item, name, n);
}

/* ------------------------------------------------------------ the file */

static const char *word_of(int item)
{
    return item == ML_NONE ? "-" : item == ML_SCOPE ? "SCOPE" : item == ML_CD ? "CD"
           : menu_nav_name((enum page)item);
}

static int same_n(const char *s, int n, const char *w)
{
    int i = 0;

    for (; i < n && w[i]; i++) {
        char a = s[i], b = w[i];

        a = a >= 'a' && a <= 'z' ? (char)(a - 32) : a;
        b = b >= 'a' && b <= 'z' ? (char)(b - 32) : b;
        if (a != b)
            return 0;
    }
    return i == n && !w[i];
}

/* the item called @s, ML_NONE none this version has */
static int item_of(const char *s, int n)
{
    while (n && *s == ' ')
        s++, n--;
    while (n && s[n - 1] == ' ')
        n--;
    for (int r = 0; r < RAW_N; r++)
        if (raw(r) != ML_NONE && same_n(s, n, word_of(raw(r))))
            return raw(r);
    return ML_NONE;
}

/* @key at @s: what follows it, 0 it is not there */
static const char *after(const char *s, const char *end, const char *key)
{
    while (*key)
        if (s >= end || *s++ != *key++)
            return 0;
    return s;
}

static int parse(const char *s, const char *end, struct menu_lay *l)
{
    uint8_t hidden[256 / 8] = { 0 };
    unsigned pages = 0;
    int first = 1;

    ml_default(l);
    if (end - s >= 3 && (uint8_t)s[0] == 0xEF && (uint8_t)s[1] == 0xBB && (uint8_t)s[2] == 0xBF)
        s += 3;                         /* a PC editor's mark */
    while (s < end) {
        const char *e = s, *next, *v;

        while (e < end && *e != '\n')
            e++;
        next = e < end ? e + 1 : e;
        while (e > s && (e[-1] == '\r' || e[-1] == ' '))
            e--;
        if (first) {
            if (!same_n(s, (int)(e - s), HEAD))
                return ML_E_BAD;
            first = 0;
        } else if ((v = after(s, e, "PAGE "))) {
            int p = 0, i = 0;

            while (v < e && *v >= '0' && *v <= '9' && p < 100)
                p = p * 10 + *v++ - '0';
            if (p < 1 || p > ML_PAGES || v >= e || *v++ != '=')
                return ML_E_BAD;
            pages |= 1u << (p - 1);
            for (; i < MENU_TILES; i++) {
                const char *c = v;

                while (c < e && *c != ',')
                    c++;
                l->at[(p - 1) * MENU_TILES + i] = (uint8_t)item_of(v, (int)(c - v));
                v = c < e ? c + 1 : e;
            }
        } else if ((v = after(s, e, "NAME "))) {
            const char *c = v;

            while (c < e && *c != '=')
                c++;
            if (c < e)                  /* a name that will not do is left out, the rest kept */
                rename_n(l, item_of(v, (int)(c - v)), c + 1, (int)(e - c - 1));
        } else if ((v = after(s, e, "HIDDEN="))) {
            while (v < e) {
                const char *c = v;
                int it;

                while (c < e && *c != ',')
                    c++;
                it = item_of(v, (int)(c - v));
                hidden[it / 8] |= (uint8_t)(1u << it % 8);
                v = c < e ? c + 1 : e;
            }
        }                               /* any other line: a comment */
        s = next;
    }
    if (first)
        return ML_E_BAD;
    if (!has_set(l))
        return ML_E_SET;
    if (!pages)
        return 0;
    /* what this version has and the file never heard of */
    for (int r = 0; r < RAW_MENU + MENU_DIGI_N; r++) {
        int it = raw(r);

        if (ml_placed(l, it) || hidden[it / 8] >> it % 8 & 1)
            continue;
        for (int k = 0; k < ML_SLOTS; k++) {        /* DIGITAL's empty places, then MENU's */
            int i = (k + ML_MENU_PAGES * MENU_TILES) % ML_SLOTS;

            if (l->at[i] == ML_NONE) {
                l->at[i] = (uint8_t)it;
                break;
            }
        }
    }
    return 0;
}

int ml_parse(const char *text, int n, struct menu_lay *l)
{
    int r = n > 0 ? parse(text, text + n, l) : ML_E_BAD;

    if (r)
        ml_default(l);
    return r;
}

struct out {
    char *at;
    int n, size;
};

static void put(struct out *o, const char *s)
{
    for (; *s; s++, o->n++)
        if (o->n < o->size - 1)
            o->at[o->n] = *s;
}

int ml_write(const struct menu_lay *l, char *out, int size)
{
    struct out o = { out, 0, size };
    int any = 0;

    if (size < 1)
        return -1;
    put(&o, HEAD "\r\n");
    if (l && !ml_is_default(l)) {
        for (int p = 0; p < ML_PAGES; p++) {
            char no[4] = { (char)('0' + (p + 1) / 10), (char)('0' + (p + 1) % 10), '=', 0 };

            put(&o, "PAGE ");
            put(&o, no[0] == '0' ? no + 1 : no);
            for (int i = 0; i < MENU_TILES; i++) {
                put(&o, i ? "," : "");
                put(&o, word_of(l->at[p * MENU_TILES + i]));
            }
            put(&o, "\r\n");
        }
        for (int i = 0; i < ML_NAMES; i++)
            if (l->named[i] != ML_NONE) {
                put(&o, "NAME ");
                put(&o, word_of(l->named[i]));
                put(&o, "=");
                put(&o, l->name[i]);
                put(&o, "\r\n");
            }
        for (int i = 0, it; (it = ml_catalog(i)) != ML_NONE; i++)
            if (!ml_placed(l, it)) {
                put(&o, any++ ? "," : "HIDDEN=");
                put(&o, word_of(it));
            }
        put(&o, any ? "\r\n" : "");
    }
    if (o.n >= size)
        return -1;
    out[o.n] = 0;
    return o.n;
}
