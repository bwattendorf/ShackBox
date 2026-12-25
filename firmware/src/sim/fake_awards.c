/* Stand-ins for shackbox-modes' award tracker (shackbox_awards.h) and ADIF
 * export (shackbox_logsync.h) for the screen simulator, which links no Rust
 * library (sim.mk takes every .c in sim/). AWARDS.BIN reads the card's log
 * through these; here they give canned counts so MENU > DIGITAL > AWARDS
 * shows a plausible screen. It is not the library: the real numbers come
 * from the radio's build. Nothing here is sent; it only counts. */
#include <string.h>

#include "shackbox_awards.h"
#include "shackbox_logsync.h"

static uint32_t added;

uint32_t sbx_awards_work_size(void)
{
    return 64;
}

int sbx_awards_work_init(void *mem, uint32_t len)
{
    added = 0;
    if (!mem)
        return -1;
    if (len < sbx_awards_work_size())
        return -2;
    return 0;
}

void sbx_awards_work_done(void *work)
{
    (void)work;
}

uint32_t sbx_awards_add_adif(void *work, const uint8_t *text, uint32_t len)
{
    uint32_t n = 0, i;

    (void)work;
    for (i = 0; text && i + 4 <= len; i++)
        if (text[i] == '<' && (text[i + 1] | 0x20) == 'e' && (text[i + 2] | 0x20) == 'o' &&
            (text[i + 3] | 0x20) == 'r')
            n++;
    added += n;
    return n;
}

void sbx_awards_clear(void *work)
{
    (void)work;
    added = 0;
}

int sbx_awards_set_accept(void *work, uint32_t award, uint32_t qsl_mask)
{
    (void)work;
    (void)award;
    (void)qsl_mask;
    return 0;
}

uint32_t sbx_awards_slots(void)
{
    return 4 + 22;                      /* mixed, 3 modes, 22 bands (awards band::COUNT) */
}

uint32_t sbx_awards_goal(uint32_t award, uint32_t slot)
{
    (void)slot;
    switch (award) {
    case SBX_AWARD_DXCC:
    case SBX_AWARD_IOTA:
        return 100;
    case SBX_AWARD_WAS:
        return 50;
    case SBX_AWARD_WAZ:
        return 40;
    default:
        return 0;
    }
}

uint32_t sbx_awards_count(void *work, uint32_t award, uint32_t slot, int confirmed)
{
    (void)work;
    if (!added)
        return 0;
    switch (award) {
    case SBX_AWARD_WAS:
        return slot == SBX_SLOT_MIXED ? (confirmed ? 5 : 8) : 0;
    case SBX_AWARD_WAZ:
        return slot == SBX_SLOT_MIXED ? (confirmed ? 9 : 14) : 0;
    case SBX_AWARD_VUCC:
        return slot == 4 + 14 ? (confirmed ? 1 : 2) : 0;   /* a couple of 2 m grids */
    case SBX_AWARD_POTA_HUNTER:
        return slot == SBX_SLOT_MIXED ? 3 : 0;
    case SBX_AWARD_POTA_ACTIVATOR:
        return slot == SBX_SLOT_MIXED ? (confirmed ? 1 : 1) : 0;
    case SBX_AWARD_SOTA_CHASER:
        return slot == SBX_SLOT_MIXED ? 2 : 0;
    case SBX_AWARD_SOTA_ACTIVATOR:
        return 0;
    default:
        return 0;
    }
}

uint32_t sbx_awards_dxcc_count(void *work, uint32_t slot, int confirmed, int deleted)
{
    (void)work;
    if (!added || deleted)
        return 0;
    switch (slot) {
    case SBX_SLOT_MIXED:
        return confirmed ? 7 : 12;
    case SBX_SLOT_CW:
        return confirmed ? 3 : 5;
    case SBX_SLOT_PHONE:
        return confirmed ? 4 : 6;
    case SBX_SLOT_DATA:
        return confirmed ? 2 : 4;
    default:
        return 0;
    }
}

uint32_t sbx_awards_dxcc_needed(void *work, uint32_t slot, int confirmed, uint32_t n)
{
    (void)work;
    (void)slot;
    (void)confirmed;
    static const uint32_t some[] = { 148, 246, 260, 272, 503 };   /* a few ADIF codes */
    return n < sizeof some / sizeof some[0] ? some[n] : 0;
}

int sbx_awards_dxcc_name(uint32_t code, char *out, uint32_t cap)
{
    static const struct {
        uint32_t code;
        const char *name;
    } names[] = { { 148, "Venezuela" }, { 246, "Sov Mil Order of Malta" },
                  { 260, "Monaco" }, { 272, "Senegal" }, { 503, "Czech Republic" } };
    unsigned i;

    for (i = 0; i < sizeof names / sizeof names[0]; i++)
        if (names[i].code == code) {
            uint32_t len = (uint32_t)strlen(names[i].name);
            if (len + 1 > cap)
                return -1;
            memcpy(out, names[i].name, len + 1);
            return (int)len;
        }
    return -1;
}

int sbx_awards_needed(void *work, uint32_t award, uint32_t slot, int confirmed, uint32_t n,
                      char *out, uint32_t cap)
{
    static const char *const states[] = { "AK", "HI", "ND", "SD", "WY", "MT", "VT" };
    (void)work;
    (void)slot;
    (void)confirmed;
    if (award == SBX_AWARD_WAS) {
        if (n >= sizeof states / sizeof states[0])
            return -1;
        if (strlen(states[n]) + 1 > cap)
            return -1;
        strcpy(out, states[n]);
        return (int)strlen(states[n]);
    }
    if (award == SBX_AWARD_WAZ) {
        if (n >= 26 || cap < 4)
            return -1;
        out[0] = (char)('0' + (char)((n + 1) / 10));
        out[1] = (char)('0' + (char)((n + 1) % 10));
        out[2] = 0;
        return 2;
    }
    return -1;
}

uint32_t sbx_awards_totals(void *work, uint32_t *counted, uint32_t *skipped)
{
    (void)work;
    if (counted)
        *counted = added;
    if (skipped)
        *skipped = 0;
    return 0;
}

uint32_t sbx_awards_cty_size(const uint8_t *text, uint32_t len, int exact_calls)
{
    (void)text;
    (void)len;
    (void)exact_calls;
    return 0;                           /* no prefix table in the simulator */
}

int sbx_awards_cty_load(void *work, const uint8_t *text, uint32_t len, int exact_calls, void *mem,
                        uint32_t mem_len, uint32_t *err_line, int *err_kind)
{
    (void)work;
    (void)text;
    (void)len;
    (void)exact_calls;
    (void)mem;
    (void)mem_len;
    (void)err_line;
    (void)err_kind;
    return -4;
}

int sbx_logsync_export_adif(const uint8_t *text, uint32_t len, uint32_t since, uint8_t *out,
                            uint32_t cap, sbx_logsync_exported *res)
{
    (void)text;
    (void)len;
    (void)out;
    (void)cap;
    if (res) {
        memset(res, 0, sizeof *res);
        res->through = since;
    }
    return 0;                           /* nothing to export in the simulator */
}
