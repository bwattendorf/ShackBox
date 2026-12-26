/* keys.c: key events from the sub-CPU's bitmap and the microphone ladder */
#include "host.h"
#include "../drivers/keys.c"

static uint8_t sub_regs[SUBLINK_REGS];
static unsigned mic_level = 1023;

const uint8_t *sublink_regs(void)
{
    return sub_regs;
}

static struct sublink_stats sub_stats;

const struct sublink_stats *sublink_stats(void)
{
    return &sub_stats;
}

unsigned adc_read(int ch)
{
    return ch == MUDL ? mic_level : 1023;
}

static void mic_at(unsigned v)
{
    mic_level = v;
    keys_mic_sample();
}

/* held since the start: a front key (the sub-CPU's first whole block has
 * it), a microphone key (stuck): their events come, marked; let go and
 * pressed again they are a hand's */
static void from_the_start(void)
{
    mic_at(350);                                        /* UP, wedged */
    CHECK_EQ(keys_event(), 0);                          /* the registers still all 0 */
    mic_at(350);
    CHECK_EQ(keys_event(), KEY_MIC_UP);
    CHECK_EQ(keys_from_start(), 1);
    CHECK_EQ(keys_event(), 0);
    sub_regs[0x33] = 0x08;                              /* the block: MENU held */
    sub_stats.blocks = 1;
    CHECK_EQ(keys_event(), KEY_MENU);
    CHECK_EQ(keys_from_start(), 1);
    CHECK_EQ(keys_event(), 0);
    sub_regs[0x33] = 0x88;                              /* FUNCTION, fresh, meanwhile */
    CHECK_EQ(keys_event(), KEY_FUNCTION);
    CHECK_EQ(keys_from_start(), 0);
    sub_regs[0x33] = 0;
    CHECK_EQ(keys_event(), -KEY_MENU);
    CHECK_EQ(keys_from_start(), 1);
    CHECK_EQ(keys_event(), -KEY_FUNCTION);
    CHECK_EQ(keys_from_start(), 0);
    CHECK_EQ(keys_event(), 0);
    sub_regs[0x33] = 0x08;
    CHECK_EQ(keys_event(), KEY_MENU);
    CHECK_EQ(keys_from_start(), 0);
    sub_regs[0x33] = 0;
    CHECK_EQ(keys_event(), -KEY_MENU);
    mic_at(1000), mic_at(1000);
    CHECK_EQ(keys_event(), -KEY_MIC_UP);
    CHECK_EQ(keys_from_start(), 1);
    mic_at(350), mic_at(350);
    CHECK_EQ(keys_event(), KEY_MIC_UP);
    CHECK_EQ(keys_from_start(), 0);
    mic_at(1000), mic_at(1000);
    CHECK_EQ(keys_event(), -KEY_MIC_UP);
}

int main(void)
{
    from_the_start();
    CHECK_EQ(keys_event(), 0);

    sub_regs[0x33] = 0x08;                              /* MENU */
    CHECK_EQ(keys_event(), KEY_MENU);
    CHECK_EQ(keys_event(), 0);
    sub_regs[0x33] = 0;
    CHECK_EQ(keys_event(), -KEY_MENU);

    sub_regs[0x33] = 0x81;                              /* FUNCTION and TWIN PBT pushed */
    sub_regs[0x34] = 0x80;                              /* XFC */
    CHECK_EQ(keys_event(), KEY_FUNCTION);               /* in enum key's order */
    CHECK_EQ(keys_event(), KEY_XFC);
    CHECK_EQ(keys_event(), KEY_PBT_PUSH);
    CHECK_EQ(keys_event(), 0);
    sub_regs[0x33] = sub_regs[0x34] = 0;
    CHECK_EQ(keys_event(), -KEY_FUNCTION);
    CHECK_EQ(keys_event(), -KEY_XFC);
    CHECK_EQ(keys_event(), -KEY_PBT_PUSH);

    /* each bit of the two registers is a key of its own */
    for (int bit = 0; bit < 16; bit++) {
        int k;

        sub_regs[0x33 + bit / 8] = 1u << bit % 8;
        k = keys_event();
        CHECK(k > 0 && keys[k].bit == bit);
        sub_regs[0x33 + bit / 8] = 0;
        CHECK_EQ(keys_event(), -k);
    }

    /* the microphone: two readings in a row in a window */
    mic_at(350);                                        /* UP */
    CHECK_EQ(keys_event(), 0);
    mic_at(350);
    CHECK_EQ(keys_event(), KEY_MIC_UP);
    mic_at(280);                                        /* between windows: as it was */
    mic_at(280);
    CHECK_EQ(keys_event(), 0);
    mic_at(1000);                                       /* released */
    CHECK_EQ(keys_event(), 0);
    mic_at(1000);
    CHECK_EQ(keys_event(), -KEY_MIC_UP);

    mic_at(90), mic_at(90);
    CHECK_EQ(keys_event(), KEY_MIC_VM);
    mic_at(550), mic_at(550);                           /* straight to DN */
    CHECK_EQ(keys_event(), KEY_MIC_DN);
    CHECK_EQ(keys_event(), -KEY_MIC_VM);
    mic_at(200), mic_at(200);                           /* in enum key's order again */
    CHECK_EQ(keys_event(), -KEY_MIC_DN);
    CHECK_EQ(keys_event(), KEY_MIC_4);
    mic_at(900), mic_at(900);
    CHECK_EQ(keys_event(), -KEY_MIC_4);

    CHECK_STR(key_name(KEY_MPAD), "MPAD");
    CHECK_STR(key_name(KEY_NONE), "?");
    return check_done("test_keys");
}
