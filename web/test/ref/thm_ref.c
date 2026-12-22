/* The firmware's own .THM reader and JSONC reader, run over a corpus, to
 * make web/test/theme_golden.txt: the answers web/theme.js and
 * web/layout.js must give. Not part of any build; run by hand when the
 * firmware's readers change (web/test/ref/make_golden.sh):
 *
 *   gcc (the flags in make_golden.sh, as the firmware host tests) \
 *       firmware/src/lib/json.c firmware/src/lib/lib.c -o thm_ref
 *   ./thm_ref corpus.bin > web/test/theme_golden.txt
 *
 * The corpus is made by web/test/theme_corpus.js (records: a kind byte,
 * 'T' a .THM text or 'J' a JSONC text, a 32-bit little-endian length, the
 * bytes; 'P' a PACK.TXT, read by firmware/src/fs/pack.c). One line out per record, then the written built-in themes and a
 * contrast checksum. The firmware's files are only read, never changed. */
#include <stdio.h>
#include <stdlib.h>
#include "../../../firmware/src/ui/theme_set.c"
#include "json.h"
#include "lib.h"
#include "pack.h"

static uint32_t fnv(uint32_t h, const void *p, unsigned n)
{
    const unsigned char *b = p;

    for (unsigned i = 0; i < n; i++)
        h = (h ^ b[i]) * 16777619u;
    return h;
}

static uint32_t fnv_u32(uint32_t h, uint32_t v)
{
    unsigned char b[4] = { v & 255, v >> 8 & 255, v >> 16 & 255, v >> 24 };

    return fnv(h, b, 4);
}

static uint32_t fnv_str(uint32_t h, const char *s)
{
    if (!s)
        return fnv_u32(h, 0xFFFFFFFFu);
    {
        unsigned n = 0;

        while (s[n])
            n++;
        h = fnv_u32(h, n);
        return fnv(h, s, n);
    }
}

/* every node in order: type, line, number, string, key, child count */
static uint32_t tree(uint32_t h, const struct json *j)
{
    for (; j; j = j->next) {
        int kids = 0;

        for (const struct json *c = j->child; c; c = c->next)
            kids++;
        h = fnv_u32(h, j->type);
        h = fnv_u32(h, j->line);
        h = fnv_u32(h, (uint32_t)j->number);
        h = fnv_str(h, j->string);
        h = fnv_str(h, j->key);
        h = fnv_u32(h, (uint32_t)kids);
        h = tree(h, j->child);
    }
    return h;
}

static struct json pool[768];

int main(int argc, char **argv)
{
    FILE *fp;
    static unsigned char buf[1 << 24];
    static char text[(1 << 16) + 1];
    size_t n, at = 0;

    if (argc < 2 || !(fp = fopen(argv[1], "rb"))) {
        fprintf(stderr, "usage: thm_ref corpus.bin\n");
        return 2;
    }
    n = fread(buf, 1, sizeof buf, fp);
    fclose(fp);
    while (at + 5 <= n) {
        int kind = buf[at];
        uint32_t len = buf[at + 1] | buf[at + 2] << 8 | buf[at + 3] << 16 | (uint32_t)buf[at + 4] << 24;

        at += 5;
        if (len > sizeof text - 1 || at + len > n) {
            fprintf(stderr, "bad record\n");
            return 1;
        }
        memcpy(text, buf + at, len);
        text[len] = 0;
        at += len;
        if (kind == 'T') {
            struct ui_theme t;
            struct ui_thm_result r;
            int rc = ui_thm_parse(len ? text : "", (int)len, &t, &r);
            uint32_t h = 2166136261u;

            for (int i = 0; i < UI_ROLES; i++)
                h = fnv_u32(h, t.c[i]);
            printf("T %d %d %d %d %d %d %d %d %d %d %08x\n", rc, r.set, r.unknown, r.bad, r.first_bad, r.fixed,
                   t.wf, t.radius, t.shape, t.list, h);
        } else if (kind == 'J') {
            struct json_error e;
            struct json *root = json_parse(text, pool, 768, &e);

            if (root)
                printf("J ok %08x\n", tree(2166136261u, root));
            else
                printf("J err %d %d %s\n", e.line, e.column, e.what);
        } else if (kind == 'P') {
            struct pack p;
            int rc = pack_parse(text, (int)len, &p);
            uint32_t h = 2166136261u;

            h = fnv_str(h, p.name);
            h = fnv_str(h, p.version);
            h = fnv_str(h, p.author);
            h = fnv_str(h, p.licence);
            printf("P %d %d %08x\n", rc, (int)p.kind, h);
        } else {
            fprintf(stderr, "bad kind\n");
            return 1;
        }
    }
    /* the built-in themes as SAVE writes them */
    for (int k = 0; k < UI_THEMES_BUILT_IN; k++) {
        static char out[UI_THM_MAX];
        int len = ui_thm_write(&ui_themes[k], ui_theme_key(k), out, sizeof out);

        printf("W %d %d %08x\n", k, len, fnv(2166136261u, out, (unsigned)len));
    }
    /* the contrast of 20000 pairs (the firmware test's generator) */
    {
        uint32_t x = 12345, h = 2166136261u;

        for (int i = 0; i < 20000; i++) {
            uint32_t a, b;

            x = x * 1103515245u + 12345u;
            a = x >> 8;
            x = x * 1103515245u + 12345u;
            b = x >> 8;
            h = fnv_u32(h, (uint32_t)ui_contrast(a, b));
            h = fnv_u32(h, ui_luminance(a));
        }
        printf("C %08x\n", h);
    }
    return 0;
}
