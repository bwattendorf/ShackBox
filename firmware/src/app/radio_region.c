/* The radio's region, E or J: see radio_region.h. Reads only. */
#define LOG_TAG "region"
#include "eeprom.h"
#include "lib.h"
#include "log.h"
#include "radio_region.h"
#include "sublink.h"
#include "tx_guard.h"

static struct radio_region rr;
static unsigned blocks_seen;            /* the sub-CPU's whole blocks at the last poll */

static int is_digit(uint8_t c)
{
    return c >= '0' && c <= '9';
}

static int region_letter(uint8_t c)
{
    return c == 'E' || c == 'J';
}

int radio_region_sub_letter(const uint8_t *regs)
{
    uint8_t a = regs[0x06], b = regs[0x0C];

    /* "120E00101E00": two versions, "1.20-E00" and "1.01-E00" */
    if (!is_digit(regs[0x03]) || !is_digit(regs[0x04]) || !is_digit(regs[0x05]) || !region_letter(a))
        return '?';
    if (region_letter(b) && b != a)
        return '?';                     /* the two disagree */
    return a;
}

int radio_region_tag_letter(const uint8_t *t)
{
    static const char head[] = "SX4075 V";

    /* "SX4075 V4.51-E00" */
    if (memcmp(t, head, sizeof head - 1))
        return 0;
    if (!is_digit(t[8]) || t[9] != '.' || !is_digit(t[10]) || !is_digit(t[11]) || t[12] != '-')
        return 0;
    return region_letter(t[13]) ? t[13] : 0;
}

int radio_region_decide(int sub, int tag)
{
    int jp = sub == 'J' || tag == 'J';

    if (sub == 'E' || sub == 'J') {
        if (tag == 'E' || tag == 'J')
            return tag == sub ? (jp ? RADIO_REGION_JP : 0) : RADIO_REGION_JP | RADIO_REGION_HOLD;
        return jp ? RADIO_REGION_JP : 0;    /* the tag has no letter: the sub-CPU's word */
    }
    if (sub && tag == 'J')
        return RADIO_REGION_JP;         /* the sub-CPU's letter unreadable: the tag's J */
    return (jp ? RADIO_REGION_JP : 0) | RADIO_REGION_HOLD;
}

/* radio_region.h has where each entry comes from */
const struct radio_region_code radio_region_codes[] = {
    { { 0xf1, 0x4f, 0x70 }, { 0xf1, 0x4f, 0x70, 0x00 }, TXG_REGION_US, "US (the development radio)" },
    { { 0xe9, 0x2f, 0x71 }, { 0xe9, 0x2f, 0x71, 0x00 }, TXG_REGION_EU, "EU (a radio sold in Spain, #215)" },
};
const int radio_region_n_codes = (int)(sizeof radio_region_codes / sizeof radio_region_codes[0]);

static int code_entry(const uint8_t *sub, const uint8_t *ee)
{
    if (!sub || !ee)
        return -1;                      /* both records, or nothing */
    for (int i = 0; i < radio_region_n_codes; i++)
        if (!memcmp(sub, radio_region_codes[i].sub, 3) && !memcmp(ee, radio_region_codes[i].ee, 4))
            return i;
    return -1;
}

int radio_region_plan(const uint8_t *sub, const uint8_t *ee)
{
    int i = code_entry(sub, ee);

    return i < 0 ? TXG_REGION_NARROW : radio_region_codes[i].plan;
}

const struct radio_region *radio_region_get(void)
{
    return &rr;
}

int radio_region_jp(void)
{
    return tx_guard_region() == TXG_REGION_JP;
}

int radio_region_us(void)
{
    return tx_guard_region() == TXG_REGION_US;
}

int radio_region_rx(void)
{
    switch (tx_guard_region()) {
    case TXG_REGION_US: case TXG_REGION_CA: return RADIO_RX_AMERICAS;
    case TXG_REGION_UK: case TXG_REGION_EU: return RADIO_RX_EUROPE;
    case TXG_REGION_JP: return RADIO_RX_JAPAN;
    default: return RADIO_RX_UNKNOWN;
    }
}

void radio_region_begin(void)
{
    tx_guard_hold(TXG_HOLD_WAIT);
    tx_guard_set_radio_plan(TXG_REGION_NARROW);     /* until the code is read */
}

static void printable(char *out, const uint8_t *in, int n)
{
    for (int i = 0; i < n; i++)
        out[i] = in[i] >= ' ' && in[i] <= '~' ? (char)in[i] : '.';
    out[n] = 0;
}

static void decide(int reported)
{
    uint8_t tag[16];

    if (reported) {
        const uint8_t *r = sublink_regs();

        rr.sub = radio_region_sub_letter(r);
        printable(rr.sub_ver, r + 0x03, 12);
        memcpy(rr.sub_code, r, sizeof rr.sub_code);
    }
    /* the EEPROM: the tag, and the code's copy (16 + 4 bytes, read only;
     * nowhere near the serial number at 0x3FF50) */
    rr.ee_tag = eeprom_read(RADIO_REGION_EE_TAG, tag, sizeof tag);
    if (!rr.ee_tag) {
        printable(rr.tag, tag, sizeof tag);
        rr.tag_letter = radio_region_tag_letter(tag);
    }
    rr.ee_code_ok = !eeprom_read(RADIO_REGION_EE_CODE, rr.ee_code, sizeof rr.ee_code);
    if (!rr.ee_code_ok)
        memset(rr.ee_code, 0, sizeof rr.ee_code);
    rr.verdict = radio_region_decide(rr.sub, rr.tag_letter);
    rr.state = reported ? 1 : 2;
    rr.plan = radio_region_plan(reported ? rr.sub_code : 0, rr.ee_code_ok ? rr.ee_code : 0);

    if (rr.verdict & RADIO_REGION_JP) {
        rr.plan = TXG_REGION_JP;
        tx_guard_set_radio_jp();
    } else {
        tx_guard_set_radio_plan(rr.plan);   /* before the hold is let go */
        if (rr.plan == TXG_REGION_NARROW)
            LOGW("destination code not recognised: the narrowest transmit plan (\"tx region\" from the USB console widens it)");
        else
            LOGI("destination code recognised: the %s transmit plan", tx_guard_region_name(rr.plan));
    }
    tx_guard_hold(rr.verdict & RADIO_REGION_HOLD ? TXG_HOLD_STUCK : TXG_HOLD_NONE);
    if (rr.verdict & RADIO_REGION_HOLD)
        LOGW("not known: transmit refused until power-off; sub-CPU %c \"%s\", EEPROM tag %c \"%s\"",
             rr.sub ? rr.sub : '-', rr.sub_ver, rr.tag_letter ? rr.tag_letter : '-', rr.tag);
    else
        LOGI("%s; sub-CPU %c \"%s\", EEPROM tag %c \"%s\"", rr.verdict & RADIO_REGION_JP ? "J (Japan)" : "E (export)",
             rr.sub, rr.sub_ver, rr.tag_letter ? rr.tag_letter : '-', rr.tag);
    LOGI("destination code: sub-CPU %02x %02x %02x, EEPROM %02x %02x %02x %02x%s", rr.sub_code[0], rr.sub_code[1],
         rr.sub_code[2], rr.ee_code[0], rr.ee_code[1], rr.ee_code[2], rr.ee_code[3],
         rr.ee_code_ok ? "" : " (EEPROM not read)");
}

void radio_region_poll(uint32_t ms)
{
    unsigned b;

    if (rr.state)
        return;
    b = sublink_stats()->blocks;
    /* a whole block seen at the last poll as well: its version is in (the
     * input task writes it as it counts it) */
    if (b && blocks_seen) {
        decide(1);
        return;
    }
    blocks_seen = b;
    if (ms >= RADIO_REGION_WAIT_MS && !b)
        decide(0);
}

void radio_region_line(char *out, int size)
{
    if (!rr.state)
        format(out, size, "checking");
    else if (rr.verdict & RADIO_REGION_HOLD)
        format(out, size, "not known: transmit off");
    else
        format(out, size, "%s", rr.verdict & RADIO_REGION_JP ? "J (Japan)" : "E (export)");
}

static int add(char *out, int size, int at, const char *fmt, ...) __attribute__((format(printf, 4, 5)));
static int add(char *out, int size, int at, const char *fmt, ...)
{
    va_list ap;

    if (at >= size)
        return at;
    va_start(ap, fmt);
    at += vformat(out + at, size - at, fmt, ap);
    va_end(ap);
    return at;
}

void radio_region_report(char *out, int size)
{
    char line[40];
    int at = 0;

    if (size <= 0)
        return;
    out[0] = 0;
    radio_region_line(line, sizeof line);
    at = add(out, size, at, "region: %s\n", line);
    if (!rr.state)
        return;
    if (rr.sub)
        at = add(out, size, at, "  sub-CPU: %c, version \"%s\", code %02x %02x %02x\n", rr.sub, rr.sub_ver,
                 rr.sub_code[0], rr.sub_code[1], rr.sub_code[2]);
    else
        at = add(out, size, at, "  sub-CPU: no report in %d s\n", RADIO_REGION_WAIT_MS / 1000);
    if (rr.ee_tag)
        at = add(out, size, at, "  EEPROM tag: not read\n");
    else
        at = add(out, size, at, "  EEPROM tag: %c, \"%s\"\n", rr.tag_letter ? rr.tag_letter : '-', rr.tag);
    if (rr.ee_code_ok)
        at = add(out, size, at, "  EEPROM code: %02x %02x %02x %02x\n", rr.ee_code[0], rr.ee_code[1],
                 rr.ee_code[2], rr.ee_code[3]);
    else
        at = add(out, size, at, "  EEPROM code: not read\n");
    add(out, size, at, "  transmit: band plan %s (the code's: %s), J lock %s, region hold %s\n",
        tx_guard_region_name(tx_guard_region()), tx_guard_region_name(rr.plan), tx_guard_radio_jp() ? "yes" : "no",
        tx_guard_held() == TXG_HOLD_NONE ? "no" : tx_guard_held() == TXG_HOLD_WAIT ? "waiting" : "until power-off");
}
