/* The operator's own MENU: see menu_lay.h */
#include "menu_lay.h"

#define HEAD "SHACKBOX-MENU 2"
#define HEAD_OLD "SHACKBOX-MENU 1"      /* MENU 1 to 3 and DIGITAL 1 to 7: before the folders, not used */

_Static_assert(ML_PAGES * MENU_TILES + MENU_SET_N <= ML_ITEMS_MAX, "ml_list's room");
_Static_assert(P_N < ML_SCOPE, "a page's number is no special item's");

int ml_default_at(int slot)
{
    if (slot < 0 || slot >= ML_SLOTS)
        return ML_NONE;
    return menu_tiles[slot / MENU_TILES][slot % MENU_TILES];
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

/* the catalogue with repeats: the built-in menu's tiles, then SET's pages */
#define RAW_TILES ML_SLOTS
#define RAW_N     (RAW_TILES + MENU_SET_N)

static int raw(int i)
{
    return i < RAW_TILES ? ml_default_at(i) : (int)menu_nav_set_page(i - RAW_TILES);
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

/* SET on MENU's own page */
static int has_set(const struct menu_lay *l)
{
    for (int i = 0; i < MENU_TILES; i++)
        if (l->at[TP_MENU * MENU_TILES + i] == P_SET)
            return 1;
    return 0;
}

static int is_folder(int item)
{
    return item != ML_NONE && item < P_N && menu_nav_folder((enum page)item) != 0;
}

/* @slot is of a folder's page, not of MENU's own */
static int in_folder(int slot)
{
    return slot / MENU_TILES != TP_MENU;
}

/* why the menu as it is now will not do, 0 if it will */
static int wrong(const struct menu_lay *l)
{
    for (int i = 0; i < ML_SLOTS; i++)
        if (in_folder(i) && is_folder(l->at[i]))
            return ML_E_FOLDER;
    return has_set(l) ? 0 : ML_E_SET;
}

int ml_swap(struct menu_lay *l, int a, int b)
{
    uint8_t t;
    int r;

    if (a < 0 || b < 0 || a >= ML_SLOTS || b >= ML_SLOTS)
        return ML_E_BAD;
    t = l->at[a];
    l->at[a] = l->at[b];
    l->at[b] = t;
    if (!(r = wrong(l)))
        return 0;
    l->at[b] = l->at[a];
    l->at[a] = t;
    return r;
}

int ml_put(struct menu_lay *l, int slot, int item)
{
    uint8_t was;
    int from = -1, r;

    if (slot < 0 || slot >= ML_SLOTS || (item != ML_NONE && !known(item)))
        return ML_E_BAD;
    for (int i = 0; i < ML_SLOTS && item != ML_NONE; i++)
        if (l->at[i] == item && i != slot)
            from = i;                   /* on a page already: it moves here (nothing has two tiles) */
    was = l->at[slot];
    l->at[slot] = (uint8_t)item;
    if (from >= 0)
        l->at[from] = ML_NONE;
    if (!(r = wrong(l)))
        return 0;
    l->at[slot] = was;
    if (from >= 0)
        l->at[from] = (uint8_t)item;
    return r;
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

/* tile page @tp's name in the file into @t (24 bytes): MENU's, or its
 * folder's, and the page's number in the folder after the first */
static void page_word(int tp, char *t)
{
    const char *w = menu_nav_name(menu_nav_tp_page(tp));
    int n = 0, sub = tp - menu_nav_tp(menu_nav_tp_page(tp));

    for (; w[n] && n < 20; n++)
        t[n] = w[n];
    if (sub > 0) {
        t[n++] = ' ';
        t[n++] = (char)('1' + sub);
    }
    t[n] = 0;
}

/* the tile page called @s, -1 none this version has */
static int page_of(const char *s, int n)
{
    char w[24];

    while (n && *s == ' ')
        s++, n--;
    while (n && s[n - 1] == ' ')
        n--;
    for (int tp = 0; tp < ML_PAGES; tp++) {
        page_word(tp, w);
        if (same_n(s, n, w))
            return tp;
    }
    return -1;
}

/* @it, on no page of @l: into an empty place of the page it is on in the
 * built-in menu (@own), or the first empty place, the folders' before
 * MENU's (a folder's icon: MENU's page alone). 1: placed */
static int place(struct menu_lay *l, int it, int own)
{
    int tp = menu_nav_item_tp(it);

    for (int i = 0; own && tp >= 0 && i < MENU_TILES; i++)
        if (l->at[tp * MENU_TILES + i] == ML_NONE) {
            l->at[tp * MENU_TILES + i] = (uint8_t)it;
            return 1;
        }
    for (int k = 0; !own && k < ML_SLOTS; k++) {
        int i = (k + MENU_TILES) % ML_SLOTS;

        if (l->at[i] == ML_NONE && !(in_folder(i) && is_folder(it))) {
            l->at[i] = (uint8_t)it;
            return 1;
        }
    }
    return 0;
}

static int parse(const char *s, const char *end, struct menu_lay *l)
{
    uint8_t hidden[256 / 8] = { 0 };
    int pages = 0, first = 1;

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
            if (same_n(s, (int)(e - s), HEAD_OLD))
                return ML_E_OLD;
            if (!same_n(s, (int)(e - s), HEAD))
                return ML_E_BAD;
            first = 0;
        } else if ((v = after(s, e, "PAGE "))) {
            const char *c = v;
            int tp, i = 0;

            while (c < e && *c != '=')
                c++;
            if (c >= e)
                return ML_E_BAD;
            tp = page_of(v, (int)(c - v));
            v = c + 1;
            if (!pages++)               /* the file's own pages: what it does not place is placed after */
                for (int k = 0; k < ML_SLOTS; k++)
                    l->at[k] = ML_NONE;
            for (; tp >= 0 && i < MENU_TILES; i++) {
                c = v;
                while (c < e && *c != ',')
                    c++;
                l->at[tp * MENU_TILES + i] = (uint8_t)item_of(v, (int)(c - v));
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
    if (!pages)
        return 0;
    /* a folder's icon on a folder's page (a PC's edit): taken off; and an
     * item on two places: the first stays */
    for (int i = 0; i < ML_SLOTS; i++) {
        if (in_folder(i) && is_folder(l->at[i]))
            l->at[i] = ML_NONE;
        for (int k = 0; k < i && l->at[i] != ML_NONE; k++)
            if (l->at[k] == l->at[i])
                l->at[i] = ML_NONE;
    }
    if (!has_set(l))
        return ML_E_SET;
    /* what this version has and the file never heard of: each on its own
     * page while there is room, then the rest wherever there is */
    for (int own = 1; own >= 0; own--)
        for (int r = 0; r < RAW_TILES; r++) {
            int it = raw(r);

            if (it != ML_NONE && !ml_placed(l, it) && !(hidden[it / 8] >> it % 8 & 1))
                place(l, it, own);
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
            char w[24];

            page_word(p, w);
            put(&o, "PAGE ");
            put(&o, w);
            put(&o, "=");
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
