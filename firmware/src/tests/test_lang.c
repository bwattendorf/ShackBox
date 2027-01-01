/* lang.c: the string table, its lookup and English fallback, the
 * translation file's reader against good, bad and random files */
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
#include "lib.h"
#define LANG_KEY_NAMES
#include "../ui/lang.c"
#include "../ui/str_en.c"

static struct lang_load ld;
static uint8_t *mem;                    /* the translation's, as the heap would give it */
static uint32_t mem_size;

/* 1 if @s holds @sub */
static int has(const char *s, const char *sub)
{
    for (; *s; s++) {
        int i = 0;

        while (sub[i] && s[i] == sub[i])
            i++;
        if (!sub[i])
            return 1;
    }
    return 0;
}

/* @text fed in pieces of @piece bytes (0: at once): lang_end()'s answer */
static int load(const char *text, uint32_t n, uint32_t piece)
{
    int counted;
    uint32_t used;

    lang_forget();
    free(mem);
    mem = 0;
    mem_size = 0;
    if (!piece)
        piece = n ? n : 1;
    /* counted first, as app/lang_card.c does */
    if (lang_begin(&ld, 0, 0))
        return -2;
    for (uint32_t i = 0; i < n; i += piece)
        lang_feed(&ld, (const uint8_t *)text + i, n - i < piece ? n - i : piece);
    if ((counted = lang_end(&ld)) < 0)
        return counted;
    if (lang_active())
        return -3;                      /* counting made it used */
    used = ld.used;
    /* then read into memory of just that size (the address checks see
     * a byte past it) */
    mem_size = LANG_MEM(used);
    mem = malloc(mem_size);
    if (lang_begin(&ld, mem, mem_size))
        return -2;
    for (uint32_t i = 0; i < n; i += piece)
        lang_feed(&ld, (const uint8_t *)text + i, n - i < piece ? n - i : piece);
    if (lang_end(&ld) != counted || ld.used != used || !lang_active())
        return -4;                      /* the two readings differ */
    return counted;
}

static int load_s(const char *text)
{
    return load(text, strlen(text), 0);
}

/* 1 if every string lang_str() gives is inside the English pool or the
 * translation's text, NUL-terminated there */
static int all_sane(void)
{
    for (unsigned i = 0; i < STR_N; i++) {
        const char *s = lang_str(i);
        const char *lo, *hi;

        if (mem && s >= (char *)mem + LANG_MEM(0) && s < (char *)mem + mem_size)
            lo = (char *)mem + LANG_MEM(0), hi = (char *)mem + mem_size;
        else if (s == lang_en(i))
            lo = lang_en_pool, hi = lang_en_pool + sizeof lang_en_pool;
        else
            return 0;
        while (s < hi && *s)
            s++;
        if (s >= hi || s < lo)
            return 0;
        if (!lang_fmt_same(lang_str(i), lang_en(i)))
            return 0;
        if (!lang_utf8_ok((const uint8_t *)lang_str(i), strlen(lang_str(i))))
            return 0;
    }
    return 1;
}

static int translated(void)
{
    int n = 0;

    for (unsigned i = 0; i < STR_N; i++)
        n += lang_str(i) != lang_en(i);
    return n;
}

static void table(void)
{
    CHECK(STR_N > 0);
    CHECK(STR_NONE == 0);
    CHECK_STR(lang_str(STR_NONE), "");                  /* a table's gap */
    for (unsigned i = 0; i < STR_N; i++) {
        CHECK(lang_str(i) == lang_en(i));               /* nothing loaded: English */
        CHECK(!lang_en(i)[0] == (i == STR_NONE));       /* no other empty English */
        CHECK(lang_en_off(i) < sizeof lang_en_pool);
        CHECK(key_id(lang_key_names[i], strlen(lang_key_names[i])) == (i ? (int)i : -1));
    }
    for (unsigned i = 0; i < STR_N - 1; i++)            /* no two the same */
        for (unsigned j = i + 1; j < STR_N - 1; j++)
            if (lang_key_hash[i] == lang_key_hash[j])
                CHECK(!"two keys with one hash");
    CHECK_STR(lang_str(STR_N), "");
    CHECK_STR(lang_str(0xFFFFFFFFu), "");
    CHECK_STR(lang_en(STR_N), "");
    CHECK_STR(tr(STR_LANG_NAME), "English");
    CHECK(tr_id(STR_LANG_NAME) == tr(STR_LANG_NAME));
    CHECK_EQ(key_id("LANG_NAMEX", 10), -1);
    CHECK_EQ(key_id("", 0), -1);
}

static void formats(void)
{
    CHECK(lang_fmt_same("no conversions", "none here either"));
    CHECK(lang_fmt_same("%d of %s", "%d / %s"));
    CHECK(lang_fmt_same("%5d", "%-3d"));                /* widths and flags may change */
    CHECK(lang_fmt_same("%.1f", "%.3f"));
    CHECK(lang_fmt_same("%lu.%02lu MB", "%lu,%02lu MB"));
    CHECK(lang_fmt_same("100%%", "100 %%"));
    CHECK(lang_fmt_same("%%%s", "%s%%"));
    CHECK(lang_fmt_same("50%", "50 %"));                /* a plain % as text */
    CHECK(lang_fmt_same("%*d", "%*d"));
    CHECK(!lang_fmt_same("%d of %s", "%s of %d"));      /* the order counts */
    CHECK(!lang_fmt_same("%d", "%ld"));
    CHECK(!lang_fmt_same("%d", "%u"));
    CHECK(!lang_fmt_same("%d", ""));
    CHECK(!lang_fmt_same("", "%s"));
    CHECK(!lang_fmt_same("%s", "%s %s"));
    CHECK(!lang_fmt_same("%*d", "%d"));
    CHECK(!lang_fmt_same("%d", "%n"));                  /* %n is no conversion it takes */
    CHECK(!lang_fmt_same("50%", "50%d"));
    CHECK(!lang_fmt_same("%s", "%"));
    CHECK(!lang_fmt_same("%s", "%%s"));
}

static void utf8(void)
{
    CHECK(lang_utf8_ok((const uint8_t *)"plain", 5));
    CHECK(lang_utf8_ok((const uint8_t *)"\xe5\x91\xa8\xe6\xb3\xa2\xe6\x95\xb0", 9));     /* 周波数 */
    CHECK(lang_utf8_ok((const uint8_t *)"\xc2\xb0", 2));
    CHECK(lang_utf8_ok((const uint8_t *)"\xf0\x9f\x93\xbb", 4));
    CHECK(!lang_utf8_ok((const uint8_t *)"\xe5\x91", 2));           /* cut short */
    CHECK(!lang_utf8_ok((const uint8_t *)"\x80", 1));
    CHECK(!lang_utf8_ok((const uint8_t *)"\xc0\xaf", 2));           /* over-long */
    CHECK(!lang_utf8_ok((const uint8_t *)"\xed\xa0\x80", 3));       /* a surrogate */
    CHECK(!lang_utf8_ok((const uint8_t *)"\xf4\x90\x80\x80", 4));   /* past U+10FFFF */
    CHECK(!lang_utf8_ok((const uint8_t *)"\xff", 1));
}

static void loader(void)
{
    static char big[LANG_LINE_MAX + 64];
    int name = STR_LANG_NAME;

    /* a good file: the key taken, the rest English */
    CHECK_EQ(load_s("# Japanese\nLANG_NAME=\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e\n"), 1);
    CHECK(lang_active());
    CHECK_STR(tr(STR_LANG_NAME), "\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e");
    CHECK_EQ(ld.bad, 0);
    CHECK(all_sane());
    CHECK_EQ(mem_size, LANG_MEM(10));   /* the table, 9 bytes and a NUL: no more */
    /* once in use, never replaced */
    CHECK_EQ(lang_begin(&ld, 0, 0), -1);
    lang_feed(&ld, (const uint8_t *)"LANG_NAME=X\n", 12);
    CHECK_EQ(lang_end(&ld), -1);
    CHECK_STR(tr(STR_LANG_NAME), "\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e");
    lang_forget();
    CHECK_STR(tr(STR_LANG_NAME), "English");

    /* counted only: nothing used, nothing written */
    CHECK_EQ(lang_begin(&ld, 0, 0), 0);
    lang_feed(&ld, (const uint8_t *)"LANG_NAME=Xy\n", 13);
    CHECK_EQ(lang_end(&ld), 1);
    CHECK_EQ(ld.used, 3);
    CHECK(!lang_active());
    CHECK_STR(tr(STR_LANG_NAME), "English");
    /* memory too small for the table: refused, nothing used */
    {
        static uint16_t small[4];

        CHECK_EQ(lang_begin(&ld, small, sizeof small), -1);
        CHECK(has(ld.why, "memory"));
        lang_feed(&ld, (const uint8_t *)"LANG_NAME=Xy\n", 13);
        CHECK_EQ(lang_end(&ld), -1);
        CHECK(!lang_active());
        CHECK_STR(tr(STR_LANG_NAME), "English");
    }
    /* memory for less text than the file has: the lines that fit, the
     * end never passed (the address checks would see it) */
    {
        uint8_t *m = malloc(LANG_MEM(3));

        CHECK_EQ(lang_begin(&ld, m, LANG_MEM(3)), 0);
        lang_feed(&ld, (const uint8_t *)"LANG_NAME=Xy\nMENU_TILE_SET=Z\n", 29);
        CHECK_EQ(lang_end(&ld), 1);
        CHECK(has(ld.why, "line 2:") && has(ld.why, "no room"));
        CHECK_STR(tr(STR_LANG_NAME), "Xy");
        CHECK_STR(tr(STR_MENU_TILE_SET), "SET");
        lang_forget();
        free(m);
    }

    /* CR LF, a byte-order mark, no end of line at the end, spaces */
    CHECK_EQ(load_s("\xef\xbb\xbf# c\r\n  LANG_NAME =  Nihongo \r\n"), 1);
    CHECK_STR(lang_str(name), "  Nihongo ");
    CHECK_EQ(load_s("LANG_NAME=last line"), 1);
    CHECK_STR(lang_str(name), "last line");
    CHECK_EQ(load_s("LANG_NAME=a\\nb\\\\c\n"), 1);
    CHECK_STR(lang_str(name), "a\nb\\c");
    /* the first of two kept; the second a bad line */
    CHECK_EQ(load_s("LANG_NAME=one\nLANG_NAME=two\n"), 1);
    CHECK_STR(lang_str(name), "one");
    CHECK_EQ(ld.bad, 1);
    CHECK(has(ld.why, "line 2"));
    /* KEY= is the English, not a problem */
    CHECK_EQ(load_s("LANG_NAME=\n"), -1);
    CHECK_STR(lang_str(name), "English");
    CHECK(has(ld.why, "no translated"));
    CHECK_EQ(load_s(""), -1);
    CHECK_EQ(load_s("# only comments\n\n   \n"), -1);
    CHECK(!lang_active());

    /* bad lines: skipped, English kept; more bad than good: none used */
    CHECK_EQ(load_s("NO_SUCH_KEY_HERE=x\nLANG_NAME=y\n"), 1);
    CHECK_EQ(ld.bad, 1);
    CHECK(has(ld.why, "line 1") && has(ld.why, "does not have"));
    CHECK_EQ(load_s("NO_SUCH_KEY_HERE=x\nALSO_NOT_A_KEY=z\nLANG_NAME=y\n"), -1);
    CHECK(has(ld.why, "more bad lines"));
    CHECK_STR(lang_str(name), "English");
    CHECK(!lang_active());
    CHECK_EQ(load_s("LANG_NAME=y\nno equals sign\n"), 1);
    CHECK(has(ld.why, "not KEY=text"));
    CHECK_EQ(load_s("LANG_NAME=y\nlang_name=lower case\n"), 1);
    CHECK_EQ(load_s("LANG_NAME=y\n=no key\n"), 1);
    CHECK_EQ(load_s("LANG_NAME=a\\tb\n"), -1);          /* only \n and \\ */
    CHECK(has(ld.why, "\\"));
    CHECK_EQ(load_s("LANG_NAME=a\tb\n"), -1);           /* a control character */
    CHECK(has(ld.why, "control"));
    CHECK_EQ(load_s("LANG_NAME=a\\\n"), -1);            /* a \ at the end */
    CHECK_EQ(load_s("LANG_NAME=%s\n"), -1);             /* English takes no argument */
    CHECK(has(ld.why, "conversions"));
    CHECK_EQ(load_s("LANG_NAME=\xe6\x97\n"), -1);       /* cut in a character */
    CHECK(has(ld.why, "UTF-8"));
    CHECK_EQ(load_s("AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA=x\nLANG_NAME=y\n"), 1);
    CHECK(has(ld.why, "too long"));

    /* a NUL byte anywhere: not a text file, none used */
    CHECK_EQ(load("LANG_NAME=y\n\0\n", 14, 0), -1);
    CHECK(has(ld.why, "NUL"));
    CHECK_STR(lang_str(name), "English");
    CHECK_EQ(load("LANG_NAME=y\0z\n", 14, 0), -1);

    /* a line over LANG_LINE_MAX: skipped to its end, the next one read */
    memset(big, 'x', sizeof big);
    memcpy(big, "LANG_NAME=", 10);
    big[LANG_LINE_MAX + 1] = '\n';
    memcpy(big + LANG_LINE_MAX + 2, "LANG_NAME=ok\n", 13);
    CHECK_EQ(load(big, LANG_LINE_MAX + 15, 0), 1);
    CHECK_EQ(ld.bad, 1);
    CHECK(has(ld.why, "line 1") && has(ld.why, "too long"));
    CHECK_STR(lang_str(name), "ok");
    big[LANG_LINE_MAX] = '\n';                          /* exactly LANG_LINE_MAX: kept */
    CHECK_EQ(load(big, LANG_LINE_MAX + 1, 0), 1);
    CHECK_EQ((int)strlen(lang_str(name)), LANG_LINE_MAX - 10);
    CHECK_EQ(load(big, LANG_LINE_MAX + 1, 7), 1);       /* in pieces: the same */
    CHECK_EQ((int)strlen(lang_str(name)), LANG_LINE_MAX - 10);
    CHECK_EQ(load(big, LANG_LINE_MAX - 3, 0), 1);       /* cut short, no end of line */
    /* an over-long last line without an end of line */
    memset(big, 'x', sizeof big);
    memcpy(big, "LANG_NAME=", 10);
    CHECK_EQ(load(big, sizeof big, 0), -1);
    CHECK(has(ld.why, "too long"));
    CHECK(all_sane());

    /* a real format key: the same conversions taken, others refused */
    CHECK_EQ(load_s("MENU_NOT_YET=%s: noch nicht\n"), 1);
    CHECK_STR(tr(STR_MENU_NOT_YET), "%s: noch nicht");
    CHECK_EQ(load_s("LANG_NAME=x\nMENU_NOT_YET=%d: noch nicht\n"), 1);
    CHECK_STR(tr(STR_MENU_NOT_YET), "%s: not yet");
    CHECK(has(ld.why, "line 2:") && has(ld.why, "conversions"));
    CHECK(all_sane());
}

/* more text than LANG_ARENA: the keys that fit taken, the rest English,
 * the arena's end never passed */
static void arena_full(void)
{
    static char text[160 * 1024];
    uint32_t n = 0;
    int keys = 0, fit = LANG_ARENA / 401;

    for (unsigned i = 1; i < STR_N && keys < fit + 8; i++) {
        if (has(lang_en(i), "%"))
            continue;
        n += (uint32_t)format(text + n, sizeof text - n, "%s=", lang_key_names[i]);
        memset(text + n, 'y', 400);
        n += 400;
        text[n++] = '\n';
        keys++;
    }
    CHECK_EQ(keys, fit + 8);
    CHECK_EQ(load(text, n, 0), fit);
    CHECK_EQ(ld.bad, 8);
    CHECK(has(ld.why, "no room"));
    CHECK(ld.used <= LANG_ARENA);
    CHECK_EQ(translated(), fit);
    CHECK(all_sane());
    CHECK_EQ(load(text, n, 13), fit);   /* in pieces: the same */
    lang_forget();
}

static uint32_t seed = 12345;

static uint32_t rnd(void)
{
    seed = seed * 1103515245u + 12345u;
    return seed >> 8;
}

/* random files, and good files spoilt at random: never a crash, never a
 * string out of bounds, a translation used only if its conversions are
 * the English's; and the same answer whatever the pieces it came in */
static void fuzz(void)
{
    static char good[256 * 1024], buf[256 * 1024];
    uint32_t n = 0, text = 0;
    int sane = 1, same = 1, used = 0, keys = 0;

    /* every key it has room for, each text the English and a "!" */
    for (unsigned i = 1; i < STR_N; i++) {
        const char *e = lang_en(i);

        if (text + strlen(e) + 2 > LANG_ARENA || n + 2 * strlen(e) + 64 > sizeof good)
            break;
        text += strlen(e) + 2;
        keys++;
        n += (uint32_t)format(good + n, sizeof good - n, "%s=", lang_key_names[i]);
        for (; *e; e++) {
            if (*e == '\n' || *e == '\\')
                good[n++] = '\\', good[n++] = *e == '\n' ? 'n' : '\\';
            else
                good[n++] = *e;
        }
        good[n++] = '!';                /* not the English: counted as translated */
        good[n++] = '\n';
    }
    CHECK_EQ(load(good, n, 0), keys);
    CHECK_EQ(translated(), keys);
    CHECK(all_sane());
    for (int round = 0; round < 3000; round++) {
        uint32_t len, piece = 1 + rnd() % 64;
        int r1, r2;
        char why[sizeof ld.why];

        if (round % 3 == 0) {           /* random bytes */
            len = rnd() % 4096;
            for (uint32_t i = 0; i < len; i++)
                buf[i] = (char)(rnd() % 4 ? 32 + rnd() % 95 : rnd());
        } else {                        /* the good file, a few bytes changed, maybe cut */
            len = round % 3 == 1 ? n : rnd() % n;
            memcpy(buf, good, len);
            for (int k = 1 + rnd() % 12; k > 0 && len; k--) {
                static const char evil[] = "%=\\\n\r\0\xe6\x80#ns";
                uint32_t at = rnd() % len;

                buf[at] = rnd() % 2 ? evil[rnd() % (sizeof evil - 1)] : (char)rnd();
            }
        }
        r1 = load(buf, len, 0);
        sane &= all_sane();
        used += r1 > 0;
        memcpy(why, ld.why, sizeof why);
        r2 = load(buf, len, piece);
        same &= r1 == r2 && !strcmp(why, ld.why);
        sane &= all_sane();
        if (r1 < 0)
            sane &= !lang_active() && translated() == 0;
    }
    CHECK(sane);
    CHECK(same);
    CHECK(used > 0);                    /* some spoilt files still used, in part */
    lang_forget();
}

/* the characters the built-in fonts have, and a translation that needs
 * the card's font (l->beyond), counted and read alike */
static void builtin(void)
{
    static const uint32_t have[] = { ' ', 'A', 'z', '~', 0xB0, 0xB1, 0xB7, 0x2190, 0x2192,
                                     0x25B2, 0x25B6, 0x25BC, 0x25C0 };
    static const uint32_t lack[] = { 0, '\n', 0x1F, 0x7F, 0xA0, 0xE9, 0xDF, 0x2191, 0x25B3, 0x3042,
                                     0x65E5, 0xFF01, 0x1F600 };

    for (unsigned i = 0; i < sizeof have / sizeof have[0]; i++)
        CHECK(lang_builtin(have[i]));
    for (unsigned i = 0; i < sizeof lack / sizeof lack[0]; i++)
        CHECK(!lang_builtin(lack[i]));

    /* ASCII, the signs and a new line: no font needed */
    {
        static const char *const no[] = {
            "LANG_NAME=Plain\n", "LANG_NAME=Sun 20\xc2\xb0 \xe2\x86\x90\\nx\n",
            "LANG_NAME=Plain\nNO_SUCH=\xe6\x97\xa5\n",              /* a skipped line does not count */
            "LANG_NAME=Plain\nMENU_TILE_SET=\n",
        };
        static const char *const yes[] = {
            "LANG_NAME=\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e\n",      /* 日本語 */
            "LANG_NAME=Plain\nMENU_TILE_SET=caf\xc3\xa9\n",          /* é, in the second string */
            "LANG_NAME=\xf0\x9f\x98\x80\n",                           /* four bytes */
        };

        for (unsigned i = 0; i < sizeof no / sizeof no[0]; i++) {
            CHECK(load_s(no[i]) >= 1);
            CHECK_EQ(ld.beyond, 0);
        }
        for (unsigned i = 0; i < sizeof yes / sizeof yes[0]; i++) {
            CHECK(load_s(yes[i]) >= 1);
            CHECK_EQ(ld.beyond, 1);
        }
        /* counted only: the same answer */
        lang_forget();
        CHECK_EQ(lang_begin(&ld, 0, 0), 0);
        lang_feed(&ld, (const uint8_t *)yes[0], (uint32_t)strlen(yes[0]));
        CHECK_EQ(lang_end(&ld), 1);
        CHECK_EQ(ld.beyond, 1);
        CHECK(!lang_active());
    }
    lang_forget();
}

/* #109 A7: the D-STAR route refusals (dr_ui_tx_text, shown by radio_ui.c
 * in a 96-byte line) whole in English and in the Japanese file, and the
 * "not chosen" one (a typed R1 not in the list, or not picked) names the
 * fix: the DR page's list and USE, or DIRECT */
static void dr_texts(void)
{
    static const uint16_t ids[] = { STR_DR_TX_NOT_CHOSEN, STR_DR_TX_DUPLEX, STR_DR_TX_OFF_FREQ, STR_DR_TX_SHIFT,
                                    STR_DR_TX_NO_HEADER };
    static char text[512 * 1024];
    static uint16_t jmem[LANG_MEM_MAX(LANG_ARENA) / 2];     /* the whole table, the worst case */
    struct lang_load jl;
    FILE *f = fopen("../../ui/lang/ja.txt", "rb");
    size_t n = f ? fread(text, 1, sizeof text, f) : 0;

    if (f)
        fclose(f);
    for (int pass = 0; pass < 2; pass++) {
        for (unsigned i = 0; i < sizeof ids / sizeof ids[0]; i++)
            CHECK(strlen(tr_id(ids[i])) < 96);
        CHECK(has(tr(STR_DR_TX_NOT_CHOSEN), "DIRECT"));
        CHECK(has(tr(STR_DR_TX_NOT_CHOSEN), "USE"));
        CHECK(has(tr(STR_DR_TX_NOT_CHOSEN), "DR"));
        CHECK(has(tr(STR_DR_TX_NOT_CHOSEN), "R1"));
        if (pass == 0) {                /* then the same in Japanese */
            CHECK(n > 1000 && n < sizeof text);
            if (n < 1000)
                break;
            CHECK_EQ(lang_begin(&jl, jmem, sizeof jmem), 0);
            lang_feed(&jl, (const uint8_t *)text, (uint32_t)n);
            CHECK(lang_end(&jl) > 0);
            CHECK_EQ(jl.bad, 0);
            CHECK(lang_active());
            CHECK(!has(tr(STR_DR_TX_NOT_CHOSEN), "pick it"));   /* the Japanese, not the English */
        }
    }
    lang_forget();
}

/* #109 A8: the RTTY and SSTV pages' "wrong mode" notes say which modes
 * send */
static void send_mode_texts(void)
{
    CHECK(has(tr(STR_RTTY_TX_USB_LSB), "USB") && has(tr(STR_RTTY_TX_USB_LSB), "LSB"));
    CHECK(strlen(tr(STR_RTTY_TX_USB_LSB)) < 96);
    CHECK_STR(tr(STR_SSTV_TX_USB_ONLY), "SSTV send: USB only");
}

int main(void)
{
    table();
    formats();
    utf8();
    loader();
    arena_full();
    fuzz();
    builtin();
    dr_texts();
    send_mode_texts();
    return check_done("test_lang");
}
