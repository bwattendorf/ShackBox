/* ShackBox's own table (ui/lang/str_en_base.c): the card apps' texts are
 * not in it, and a card's translation that has them is read as before:
 * their lines passed over, not bad ones, and the rest used. */
#include <stdlib.h>
#include "host.h"
#include "lib.h"
#define LANG_KEY_NAMES
#include "../ui/lang.c"
#include "../ui/lang/str_en_base.c"

int main(void)
{
    static struct lang_load l;
    static uint8_t mem[64 * 1024] __attribute__((aligned(4)));
    static char text[4096];
    unsigned gone = 0, first = 0, n = 0;

    for (unsigned i = 1; i < STR_N; i++)
        if (!lang_en(i)[0]) {
            first = first ? first : i;
            if (gone++ < 40)
                n += (unsigned)format(text + n, sizeof text - n, "%s=x\n", lang_key_names[i]);
        }
    n += (unsigned)format(text + n, sizeof text - n, "LANG_NAME=Test\n");
    CHECK(gone < STR_N / 2);
    CHECK_STR(lang_en(STR_LANG_NAME), "English");
    CHECK_EQ(lang_begin(&l, 0, 0), 0);
    lang_feed(&l, (const uint8_t *)text, n);
    CHECK_EQ(lang_end(&l), 1);
    CHECK_EQ(l.bad, 0);
    CHECK_EQ(lang_begin(&l, mem, sizeof mem), 0);
    lang_feed(&l, (const uint8_t *)text, n);
    CHECK_EQ(lang_end(&l), 1);
    CHECK_STR(lang_str(STR_LANG_NAME), "Test");
    if (first)
        CHECK_STR(lang_str(first), "");
    return check_done("lang_base");
}
