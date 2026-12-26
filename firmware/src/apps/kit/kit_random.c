/* Random bytes for a key in a card app: see kit_random.h */
#include <string.h>
#include "kit_random.h"

int kit_random_good(const uint8_t *b, const uint8_t *before)
{
    int alike = 1;

    for (int i = 1; i < KIT_RANDOM_LOOK; i++)
        alike &= b[i] == b[0];
    if (alike)
        return 0;
    for (int i = 0; i < KIT_RANDOM_LOOK; i += 4)
        for (int j = i + 4; j < KIT_RANDOM_LOOK; j += 4)
            if (!memcmp(b + i, b + j, 4))
                return 0;
    for (int i = 0; i < 2; i++)
        for (int j = 0; j < 2; j++)
            if (!memcmp(b + i * KIT_RANDOM_MAX, before + j * KIT_RANDOM_MAX, KIT_RANDOM_MAX))
                return 0;
    return 1;
}

int kit_random(uint8_t *out, int n)
{
    static uint8_t before[KIT_RANDOM_LOOK];     /* no secret: a salt, an IV */
    uint8_t b[KIT_RANDOM_LOOK];
    int r;

    if (n > 0)
        memset(out, 0, (unsigned)n);
    if (n < 1 || n > KIT_RANDOM_MAX)
        return KIT_RANDOM_NO_ANSWER;
    memset(b, 0, sizeof b);
    r = kit_random_source(b, sizeof b, KIT_RANDOM_MS);
    if (r != KIT_RANDOM_OK)
        return r;
    if (!kit_random_good(b, before))
        return KIT_RANDOM_SAME;
    memcpy(before, b, sizeof before);
    memcpy(out, b, (unsigned)n);
    return KIT_RANDOM_OK;
}
