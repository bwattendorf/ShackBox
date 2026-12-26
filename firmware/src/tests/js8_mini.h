/* A small JSC dictionary file for tests, in JS8JSC.BIN's layout
 * (crates/js8/src/jsc.rs), made of our own words: none of JS8Core's data */
#ifndef JS8_MINI_H
#define JS8_MINI_H

#include <stdint.h>
#include "lib.h"

static const char *const js8_mini_words[] = {
    "E", "THE", "T", "A", "HELLO", "WORLD", "HE", "LL", "O", "W", "R", "BENCH", "FROM", "H", "L", "D",
};
#define JS8_MINI_N ((int)(sizeof js8_mini_words / sizeof js8_mini_words[0]))

static uint8_t *js8_mini_u32(uint8_t *p, uint32_t v)
{
    for (int i = 0; i < 4; i++)
        *p++ = (uint8_t)(v >> 8 * i);
    return p;
}

/* the file into @out (1000 bytes are enough); its size */
static uint32_t js8_mini(uint8_t *out)
{
    int order[JS8_MINI_N];
    uint32_t text = 0;
    uint8_t *p = out;

    for (int i = 0; i < JS8_MINI_N; i++) {
        int k = i;

        text += (uint32_t)strlen(js8_mini_words[i]);
        for (; k > 0 && strcmp(js8_mini_words[order[k - 1]], js8_mini_words[i]) > 0; k--)
            order[k] = order[k - 1];
        order[k] = i;
    }
    memcpy(p, "JS8JSC\0\1", 8);
    p = js8_mini_u32(p + 8, (uint32_t)JS8_MINI_N);
    p = js8_mini_u32(p, text);
    p = js8_mini_u32(p, 5);                     /* the longest word */
    p = js8_mini_u32(p, 0);
    p = js8_mini_u32(p, 0);
    p = js8_mini_u32(p, 0);
    text = 0;
    p = js8_mini_u32(p, 0);
    for (int i = 0; i < JS8_MINI_N; i++)
        p = js8_mini_u32(p, text += (uint32_t)strlen(js8_mini_words[i]));
    for (int i = 0; i < JS8_MINI_N; i++)
        p = js8_mini_u32(p, (uint32_t)order[i]);
    for (int i = 0; i < JS8_MINI_N; i++) {
        memcpy(p, js8_mini_words[i], strlen(js8_mini_words[i]));
        p += strlen(js8_mini_words[i]);
    }
    return (uint32_t)(p - out);
}

#endif
