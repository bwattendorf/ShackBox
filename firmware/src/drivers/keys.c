/* The front-panel keys. The sub-CPU reads them and reports a bitmap in its
 * registers 0x33 and 0x34 (sublink.c), one bit a key, set while it is held.
 * Found on the radio, each key pressed in turn:
 *
 *   0x33  bit 0 TWIN PBT pressed, 1 MULTI pressed, 2 RIT/dTX, 3 MENU,
 *         4 AF/RF-SQL pressed, 5 CALL, 6 VOX, 7 FUNCTION
 *   0x34  bit 0 M.SCOPE, 1 QUICK, 2 EXIT, 3 SPEECH, 4 AUTO TUNE, 5 SCAN,
 *         6 MPAD, 7 XFC
 *
 * The microphone's keys are a resistor ladder on the main CPU's AN6 (MUDL),
 * 10 bits; the stock firmware's windows (docs/ic705/BOARD.md), with the
 * keys as the emulator's panel has them, to be confirmed on the radio:
 *
 *   56..124 V/M, 160..236 a fourth level, 312..397 UP, 509..597 DN,
 *   836 and more: none
 *
 * They go into the same bitmap from bit 16 on, taken when two readings in a
 * row agree. keys_event() compares the bitmap with the one it last reported. */
#include "adc.h"
#include "keys.h"
#include "sublink.h"

#define MUDL 6                              /* AN6 */

#define KEY_REG 0x33

static const struct { unsigned char bit; const char *name; } keys[KEY_COUNT] = {
    [KEY_MENU]      = {  3, "MENU" },
    [KEY_FUNCTION]  = {  7, "FUNCTION" },
    [KEY_MSCOPE]    = {  8, "M.SCOPE" },
    [KEY_QUICK]     = {  9, "QUICK" },
    [KEY_EXIT]      = { 10, "EXIT" },
    [KEY_AUTO_TUNE] = { 12, "AUTO TUNE" },
    [KEY_XFC]       = { 15, "XFC" },
    [KEY_SPEECH]    = { 11, "SPEECH" },
    [KEY_VOX]       = {  6, "VOX" },
    [KEY_CALL]      = {  5, "CALL" },
    [KEY_RIT]       = {  2, "RIT/dTX" },
    [KEY_MPAD]      = { 14, "MPAD" },
    [KEY_SCAN]      = { 13, "SCAN" },
    [KEY_PBT_PUSH]  = {  0, "TWIN PBT push" },
    [KEY_MULTI_PUSH] = { 1, "MULTI push" },
    [KEY_AF_PUSH]   = {  4, "AF/RF-SQL push" },
    [KEY_MIC_UP]    = { 16, "MIC UP" },
    [KEY_MIC_DN]    = { 17, "MIC DN" },
    [KEY_MIC_VM]    = { 18, "MIC V/M" },
    [KEY_MIC_4]     = { 19, "MIC 4th level" },
};

static unsigned reported;                   /* the bitmap as last reported */
static unsigned mic;                        /* the microphone's bit, as taken */
static int mic_known;                       /* ... taken once since the start */
static unsigned seen_up;                    /* the keys seen not pressed since the start */
static int from_start;                      /* keys_from_start() */

#define PANEL 0xFFFFu                       /* the sub-CPU's bits; the microphone's above */

unsigned keys_mic_sample(void)
{
    static const struct { unsigned short from, to; unsigned char key; } level[] = {
        { 56, 124, KEY_MIC_VM }, { 160, 236, KEY_MIC_4 },
        { 312, 397, KEY_MIC_UP }, { 509, 597, KEY_MIC_DN },
    };
    static unsigned last;
    static int read_once;
    unsigned v = adc_read(MUDL), now = 0;
    int between;

    for (unsigned i = 0; i < sizeof level / sizeof level[0]; i++)
        if (v >= level[i].from && v <= level[i].to)
            now = 1u << keys[level[i].key].bit;
    between = v < 836 && !now;
    if (between)                            /* between the windows: as it was */
        now = last;
    if (now == last) {
        mic = now;
        mic_known |= read_once && !between; /* two readings since the start, and it says which */
    }
    read_once = 1;
    last = now;
    return v;
}

const char *key_name(enum key k)
{
    return k > KEY_NONE && k < KEY_COUNT ? keys[k].name : "?";
}

int keys_from_start(void)
{
    return from_start;
}

int keys_event(void)
{
    const unsigned char *r = sublink_regs();
    unsigned now = r[KEY_REG] | r[KEY_REG + 1] << 8 | mic;

    for (int k = KEY_NONE + 1; k < KEY_COUNT; k++) {
        unsigned m = 1u << keys[k].bit;

        if ((now ^ reported) & m) {
            from_start = !(seen_up & m);
            reported ^= m;
            if (!(now & m))
                seen_up |= m;               /* let go: its next press is a fresh one */
            return now & m ? k : -k;
        }
    }
    /* up, as far as known: the panel's once the sub-CPU has told all it has
       (its registers read 0 before that), the microphone's once taken */
    if (sublink_stats()->blocks)
        seen_up |= ~now & PANEL;
    if (mic_known)
        seen_up |= ~now & ~PANEL;
    return 0;
}
