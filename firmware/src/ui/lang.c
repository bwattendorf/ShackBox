/* The screen's words: see lang.h and docs/LANGUAGES.md */
#include "lib.h"
#include "lang.h"

_Static_assert(LANG_ARENA < 0x7FFFFFFF, "at[] holds 32-bit offsets");
/* ShackBox's own table (STR_N_BASE ids, lang.h LANG_MEM) must stay a small
 * part of the arena, so a loaded translation's table never crowds out its
 * text: the same limit test_lang_card checks, caught here at build time so
 * a new app's words that would break it fail to compile (run
 * tools/lang.py gen to see how much room is left) */
_Static_assert((uint32_t)STR_N_BASE * 4u < (uint32_t)LANG_ARENA / 8u,
               "the base string table outgrew LANG_ARENA/8: move more pages' words to a card app "
               "(ui/lang/apps.txt) or drop unused keys; see docs/LANGUAGES.md");
/* the translation in use, in the memory lang_begin() was given: */
static const uint32_t *at;              /* a string's offset in text + 1; 0: English */
static const char *text;
static volatile int active;

const char *lang_en(unsigned id)
{
    return id < STR_N ? lang_en_pool + lang_en_at[id] : "";
}

const char *lang_str(unsigned id)
{
    if (id >= STR_N)
        return "";
    /* id < lang_str_n: the loaded table has a slot for it. A card app's id
     * in ShackBox's APP.BIN is beyond the base table (and never stored, so
     * never drawn there), so its English is shown and at[] is not read out
     * of bounds (lang_str_n = STR_N_BASE there, the whole STR_N in a card
     * app) */
    if (active && id < lang_str_n && at[id])
        return text + at[id] - 1;
    return lang_en_pool + lang_en_at[id];
}

int lang_active(void)
{
    return active;
}

void lang_forget(void)
{
    active = 0;
    at = 0;
    text = 0;
}

/* ------------------------------------------------------------ checks */

/* the next conversion of @s at or after *@i: its argument letters into
 * @sig ("*" for a * width or precision, then the length and conversion,
 * as "d", "ld", "s"; "!" for a % that starts no conversion, a plain %);
 * 1 if one was found, 0 if none is left. @sig: 8 bytes */
static int next_conv(const char *s, int *i, char *sig)
{
    int k = 0, at;

    for (;;) {
        while (s[*i] && s[*i] != '%')
            (*i)++;
        if (!s[*i])
            return 0;
        (*i)++;
        if (s[*i] == '%') {
            (*i)++;
            continue;
        }
        break;
    }
    at = *i;
    while (s[*i] && strchr("-+ #0", s[*i]))
        (*i)++;
    if (s[*i] == '*') {
        sig[k++] = '*';
        (*i)++;
    } else
        while (s[*i] >= '0' && s[*i] <= '9')
            (*i)++;
    if (s[*i] == '.') {
        (*i)++;
        if (s[*i] == '*') {
            sig[k++] = '*';
            (*i)++;
        } else
            while (s[*i] >= '0' && s[*i] <= '9')
                (*i)++;
    }
    /* length: h hh l ll z j t L */
    for (int n = 0; n < 2 && s[*i] && strchr("hlzjtL", s[*i]); n++)
        sig[k++] = s[(*i)++];
    if (!s[*i] || !strchr("diouxXeEfgGcsp", s[*i])) {
        *i = at;                        /* a plain %: what follows is text */
        sig[0] = '!';
        sig[1] = 0;
        return 1;
    }
    sig[k++] = s[(*i)++];
    sig[k] = 0;
    return 1;
}

int lang_fmt_same(const char *a, const char *b)
{
    int i = 0, j = 0;

    for (;;) {
        char sa[8], sb[8];
        int ra = next_conv(a, &i, sa), rb = next_conv(b, &j, sb);

        if (ra != rb)
            return 0;
        if (!ra)
            return 1;
        if (strcmp(sa, sb))
            return 0;
    }
}

int lang_utf8_ok(const uint8_t *s, uint32_t n)
{
    uint32_t i = 0;

    while (i < n) {
        uint8_t c = s[i];
        uint32_t need, cp;

        if (c < 0x80) {
            i++;
            continue;
        }
        if (c >= 0xC2 && c <= 0xDF)
            need = 1, cp = c & 0x1F;
        else if (c >= 0xE0 && c <= 0xEF)
            need = 2, cp = c & 0x0F;
        else if (c >= 0xF0 && c <= 0xF4)
            need = 3, cp = c & 0x07;
        else
            return 0;
        if (n - i <= need)
            return 0;
        for (uint32_t k = 1; k <= need; k++) {
            if ((s[i + k] & 0xC0) != 0x80)
                return 0;
            cp = cp << 6 | (s[i + k] & 0x3F);
        }
        if ((need == 2 && cp < 0x800) || (need == 3 && (cp < 0x10000 || cp > 0x10FFFF)) ||
            (cp >= 0xD800 && cp <= 0xDFFF))
            return 0;
        i += need + 1;
    }
    return 1;
}

int lang_builtin(uint32_t cp)
{
    static const uint16_t signs[] = { 0xB0, 0xB1, 0xB7, 0x2190, 0x2192, 0x25B2, 0x25B6, 0x25BC, 0x25C0 };

    if (cp >= 0x20 && cp <= 0x7E)
        return 1;
    for (unsigned i = 0; i < sizeof signs / sizeof signs[0]; i++)
        if (cp == signs[i])
            return 1;
    return 0;
}

/* 1 if well-formed UTF-8 @s has a character the built-in fonts lack (a
 * new line is not drawn: not one) */
static int beyond_builtin(const char *s)
{
    const uint8_t *u = (const uint8_t *)s;

    while (*u) {
        uint32_t cp = *u, k = 0;

        if (cp >= 0xF0)
            cp &= 0x07, k = 3;
        else if (cp >= 0xE0)
            cp &= 0x0F, k = 2;
        else if (cp >= 0xC0)
            cp &= 0x1F, k = 1;
        for (uint32_t j = 1; j <= k; j++)
            cp = cp << 6 | (u[j] & 0x3F);
        if (cp != '\n' && !lang_builtin(cp))
            return 1;
        u += k + 1;
    }
    return 0;
}

/* ------------------------------------------------------------ the file */

static uint32_t fnv1a(const char *s, uint32_t n)
{
    uint32_t h = 2166136261u;

    for (uint32_t i = 0; i < n; i++)
        h = (h ^ (uint8_t)s[i]) * 16777619u;
    return h;
}

/* the id of key @k (@n characters), or -1. A look through every hash: a
 * file's lines are read once, at start, and an id table to search faster
 * would cost 2 KB for good */
static int key_id(const char *k, uint32_t n)
{
    uint32_t h = fnv1a(k, n);

    for (int i = 0; i < STR_N - 1; i++)
        if (lang_key_hash[i] == h)
            return i + 1;
    return -1;
}

int lang_begin(struct lang_load *l, void *mem, uint32_t size)
{
    memset(l, 0, sizeof *l);
    l->start = 1;
    l->lineno = 1;
    l->room = LANG_ARENA;
    if (active || (mem && size < LANG_MEM(0))) {
        l->refused = 1;
        format(l->why, sizeof l->why, active ? "a translation is in use already" : "no memory for it");
        return -1;
    }
    if (mem) {
        l->at = mem;
        l->text = (char *)mem + LANG_MEM(0);
        if (size - LANG_MEM(0) < l->room)
            l->room = size - LANG_MEM(0);
        memset(l->at, 0, LANG_MEM(0));
    }
    return 0;
}

static void problem(struct lang_load *l, const char *what)
{
    if (!l->why[0])
        format(l->why, sizeof l->why, "line %lu: %s", (unsigned long)l->lineno, what);
}

static void skip(struct lang_load *l, const char *what)
{
    l->bad++;
    problem(l, what);
}

static int key_char(char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

/* the line in l->line (no end of line), a whole one */
static void take_line(struct lang_load *l)
{
    char *s = l->line, *k, *t;
    uint32_t n = l->len, kn, tn = 0;
    int id;

    if (n && s[n - 1] == '\r')
        n--;
    s[n] = 0;
    if (l->start && n >= 3 && (uint8_t)s[0] == 0xEF && (uint8_t)s[1] == 0xBB && (uint8_t)s[2] == 0xBF)
        s += 3, n -= 3;                 /* a byte-order mark */
    l->start = 0;
    while (*s == ' ' || *s == '\t')
        s++;
    if (!*s || *s == '#')
        return;
    if (!lang_utf8_ok((const uint8_t *)s, strlen(s))) {
        skip(l, "not UTF-8 text");
        return;
    }
    k = s;
    while (key_char(*s))
        s++;
    kn = (uint32_t)(s - k);
    while (*s == ' ' || *s == '\t')
        s++;
    if (*s != '=' || !kn) {
        skip(l, "not KEY=text");
        return;
    }
    if (kn > LANG_KEY_MAX) {
        skip(l, "the key is too long");
        return;
    }
    s++;
    if ((id = key_id(k, kn)) < 0) {
        skip(l, "a key this firmware does not have");
        return;
    }
    if (!lang_en(id)[0])
        return;                         /* a card app's words (lang/apps.txt): in its table, not in ours */
    if (l->seen[id / 8] & 1 << id % 8) {
        skip(l, "the key again (the first kept)");
        return;
    }
    /* the text, unescaped in place: it only gets shorter */
    t = s;
    for (char *p = s; *p; p++) {
        char c = *p;

        if ((uint8_t)c < 0x20) {
            skip(l, "a control character (write \\n for a new line)");
            return;
        }
        if (c == '\\') {
            p++;
            if (*p == 'n')
                c = '\n';
            else if (*p == '\\')
                c = '\\';
            else {
                skip(l, "a \\ that is not \\n or \\\\");
                return;
            }
        }
        t[tn++] = c;
    }
    t[tn] = 0;
    if (!tn)
        return;                         /* KEY= : the English */
    if (!lang_fmt_same(t, lang_en(id))) {
        skip(l, "its % conversions differ from the English's");
        return;
    }
    if (l->used + tn + 1 > l->room) {
        skip(l, "no room left for the text (the file is too big)");
        return;
    }
    if (l->at) {
        memcpy(l->text + l->used, t, tn + 1);
        l->at[id] = l->used + 1;
    }
    l->seen[id / 8] |= (uint8_t)(1 << id % 8);
    l->beyond |= beyond_builtin(t);
    l->used += tn + 1;
    l->good++;
}

void lang_feed(struct lang_load *l, const uint8_t *data, uint32_t n)
{
    if (l->refused)
        return;
    for (uint32_t i = 0; i < n; i++) {
        uint8_t c = data[i];

        if (!c) {
            if (!l->nul)
                problem(l, "a NUL byte: not a text file");
            l->nul = 1;
            continue;
        }
        if (c == '\n') {
            if (l->over)
                skip(l, "the line is too long");
            else
                take_line(l);
            l->len = 0;
            l->over = 0;
            l->start = 0;               /* a byte-order mark only at the start */
            l->lineno++;
            continue;
        }
        if (l->over)
            continue;
        if (l->len >= LANG_LINE_MAX)
            l->over = 1;
        else
            l->line[l->len++] = (char)c;
    }
}

int lang_end(struct lang_load *l)
{
    if (l->refused)
        return -1;
    if (l->over)
        skip(l, "the line is too long");
    else if (l->len)
        take_line(l);                   /* the last line, without an end of line */
    l->len = 0;
    l->over = 0;
    if (l->nul || l->bad > l->good || !l->good) {
        if (!l->nul && !l->good && !l->bad)
            format(l->why, sizeof l->why, "no translated strings in it");
        else if (!l->nul && l->bad > l->good) {
            char first[sizeof l->why];

            memcpy(first, l->why, sizeof first);
            format(l->why, sizeof l->why, "more bad lines (%d) than good (%d); %s", l->bad, l->good,
                   first);
        }
        return -1;
    }
    if (l->at) {
        at = l->at;
        text = l->text;
        __asm__ volatile("" ::: "memory");  /* the table in place before it is used */
        active = 1;
    }
    return l->good;
}
