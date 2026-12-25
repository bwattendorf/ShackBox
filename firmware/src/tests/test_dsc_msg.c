/* dsc_msg.c: the list of DSC calls heard (the oldest dropped for room),
 * the ITU-R M.493 named fields, the MMSI/position/time in words, a call as
 * the page's row and the reader's lines and as the card's record, and when
 * DSC.TXT is full. The ship MMSIs 316.. and 338.. and the position are
 * made up (test fixtures). */
#include "host.h"
#include "../apps/dsc/dsc_msg.c"

static struct dsc_list l;

/* 1 if @n is a substring of @h (lib has no strstr) */
static int sub(const char *h, const char *n)
{
    int ln = (int)strlen(n);

    for (int i = 0; h[i]; i++)
        if (!strncmp(h + i, n, (unsigned)ln))
            return 1;
    return 0;
}

static struct sbx_dsc_call distress(void)
{
    struct sbx_dsc_call c;

    memset(&c, 0, sizeof c);
    c.format = 112;                     /* distress */
    c.category = 112;
    c.has_self_id = 1;
    { const uint8_t d[9] = { 3, 1, 6, 1, 2, 3, 4, 5, 6 }; memcpy(c.self_id, d, 9); }
    c.nature = 105;                     /* sinking */
    c.position = 1;
    c.quadrant = 1;                     /* NW */
    c.lat_deg = 41;
    c.lat_min = 18;
    c.lon_deg = 70;
    c.lon_min = 42;
    c.have_time = 1;
    c.hour = 14;
    c.minute = 32;
    c.telecommand1 = 126;               /* no information (distress carries nature, not a telecommand) */
    c.eos = 127;
    c.ecc_ok = 1;
    return c;
}

static struct sbx_dsc_call routine(void)
{
    struct sbx_dsc_call c;

    memset(&c, 0, sizeof c);
    c.format = 120;                     /* individual */
    c.category = 100;                   /* routine */
    c.has_self_id = 1;
    { const uint8_t s[9] = { 3, 3, 8, 6, 5, 4, 3, 2, 1 }; memcpy(c.self_id, s, 9); }
    c.has_address = 1;
    { const uint8_t a[9] = { 3, 1, 6, 1, 2, 3, 4, 5, 6 }; memcpy(c.address, a, 9); }
    c.nature = 255;
    c.telecommand1 = 100;               /* F3E/G3E simplex telephony */
    c.telecommand2 = 126;
    c.message_len = 3;                  /* a working-frequency message */
    c.message[0] = 21;
    c.message[1] = 87;
    c.message[2] = 50;
    c.eos = 117;                        /* RQ */
    c.ecc_ok = 1;
    return c;
}

static void test_list(void)
{
    struct sbx_dsc_call c = routine();
    int ids_ok = 1;

    dsc_list_clear(&l);
    l.next_id = 0;
    CHECK_EQ(dsc_list_add(&l, &c, 2185800u, 0x5D99, 0x7200), 0);
    CHECK_EQ(l.n, 1);
    CHECK_EQ(l.e[0].id, 1);
    CHECK_EQ(l.e[0].hz, 2185800u);
    CHECK_EQ(l.e[0].c.format, 120);

    for (int i = 0; i < DSC_LIST + 5; i++)
        dsc_list_add(&l, &c, 2185800u, 0, 0);
    CHECK_EQ(l.n, DSC_LIST);
    CHECK_EQ(l.e[DSC_LIST - 1].id, DSC_LIST + 6);
    CHECK_EQ(dsc_list_find(&l, 1), -1);
    CHECK_EQ(dsc_list_find(&l, DSC_LIST + 6), DSC_LIST - 1);
    for (int i = 1; i < l.n; i++)
        ids_ok &= l.e[i].id == l.e[i - 1].id + 1;
    CHECK(ids_ok);
}

static void test_names(void)
{
    CHECK_STR(dsc_format_name(112), "Distress");
    CHECK_STR(dsc_format_name(116), "All ships");
    CHECK_STR(dsc_format_name(120), "Individual");
    CHECK_STR(dsc_format_name(99), "");
    CHECK_STR(dsc_category_name(100), "Routine");
    CHECK_STR(dsc_category_name(110), "Urgency");
    CHECK_STR(dsc_category_name(7), "");
    CHECK_STR(dsc_nature_name(105), "Sinking");
    CHECK_STR(dsc_nature_name(110), "Person overboard");
    CHECK_STR(dsc_nature_name(111), "");         /* 111 is not a listed nature */
    CHECK_STR(dsc_telecommand_name(100), "F3E/G3E simplex telephony");
    CHECK_STR(dsc_telecommand_name(126), "No information");
    CHECK_STR(dsc_telecommand_name(99), "");
    CHECK_STR(dsc_telecommand2_name(102), "Busy");
    CHECK_STR(dsc_eos_name(117), "RQ (acknowledgement requested)");
    CHECK_STR(dsc_eos_name(122), "BQ (acknowledgement)");
    CHECK_STR(dsc_eos_name(127), "EOS");
    CHECK_STR(dsc_eos_name(0), "");
}

static void test_fields(void)
{
    struct sbx_dsc_call c = distress();
    char t[40];

    { const uint8_t d[9] = { 3, 1, 6, 1, 2, 3, 4, 5, 6 };
      dsc_mmsi_text(t, sizeof t, d); CHECK_STR(t, "316123456"); CHECK_STR(dsc_mmsi_kind(d), "ship"); }
    { const uint8_t coast[9] = { 0, 0, 3, 1, 6, 0, 0, 1, 0 };
      CHECK_STR(dsc_mmsi_kind(coast), "coast"); }
    { const uint8_t group[9] = { 0, 3, 1, 6, 0, 0, 0, 0, 0 };
      CHECK_STR(dsc_mmsi_kind(group), "group"); }

    dsc_pos_text(t, sizeof t, &c);
    CHECK_STR(t, "41 18'N 070 42'W");
    c.position = 2;
    dsc_pos_text(t, sizeof t, &c);
    CHECK_STR(t, "no position sent");
    c.position = 0;
    dsc_pos_text(t, sizeof t, &c);
    CHECK_STR(t, "");

    c = distress();
    dsc_time_text(t, sizeof t, &c);
    CHECK_STR(t, "14:32 UTC");
    c.have_time = 2;
    dsc_time_text(t, sizeof t, &c);
    CHECK_STR(t, "no time sent");

    c = routine();
    dsc_message_text(t, sizeof t, &c);
    CHECK_STR(t, "218750");
}

static void test_row_detail(void)
{
    struct dsc_entry e;
    char t[256];

    memset(&e, 0, sizeof e);
    e.c = distress();
    e.date = 0x5D99;                    /* a date so a time shows */
    e.time = (14u << 11) | (32u << 5);
    dsc_row(t, sizeof t, &e);
    CHECK(sub(t, "14:32"));
    CHECK(sub(t, "DIST"));
    CHECK(sub(t, "316123456"));
    CHECK(sub(t, "Sinking"));

    dsc_detail(t, sizeof t, &e);
    CHECK(sub(t, "Distress"));
    CHECK(sub(t, "From: 316123456 ship"));
    CHECK(sub(t, "Nature: Sinking"));
    CHECK(sub(t, "Position: 41 18'N 070 42'W"));
    CHECK(sub(t, "Time: 14:32 UTC"));

    memset(&e, 0, sizeof e);
    e.c = routine();
    dsc_row(t, sizeof t, &e);
    CHECK(sub(t, "--:--"));
    CHECK(sub(t, "INDV"));
    CHECK(sub(t, "338654321"));
    dsc_detail(t, sizeof t, &e);
    CHECK(sub(t, "To: 316123456"));
    CHECK(sub(t, "F3E/G3E simplex telephony"));
    CHECK(sub(t, "Message: 218750"));
}

static void test_file_rotate(void)
{
    struct dsc_entry e;
    char rec[DSC_RECORD];
    int n;

    memset(&e, 0, sizeof e);
    e.c = distress();
    e.hz = 2187500;
    e.date = 0x5D99;
    e.time = (14u << 11) | (32u << 5) | 10;
    n = dsc_file_text(rec, sizeof rec, &e);
    CHECK(n > 0);
    CHECK(sub(rec, "\r\n"));
    CHECK(sub(rec, "Distress"));
    CHECK(sub(rec, "2187.500 kHz"));     /* hz shown in kHz */

    CHECK_EQ(dsc_rotate_due(0, 100), 0);         /* an empty file never rotates */
    CHECK_EQ(dsc_rotate_due(DSC_FILE_MAX, 1), 1);
    CHECK_EQ(dsc_rotate_due(10, 10), 0);
}

static void test_channels(void)
{
    int mf = 0, vhf = 0;

    for (int i = 0; i < DSC_CHANS; i++) {
        CHECK(dsc_chans[i].channel == SBX_DSC_MF || dsc_chans[i].channel == SBX_DSC_VHF);
        CHECK(dsc_chans[i].dial_hz > 0 && dsc_chans[i].shown_hz > 0);
        if (dsc_chans[i].channel == SBX_DSC_MF) {
            mf++;
            CHECK_EQ(dsc_chans[i].shown_hz - dsc_chans[i].dial_hz, 1700u);   /* USB, carrier 1.7 kHz below */
        } else {
            vhf++;
        }
    }
    CHECK(mf >= 1 && vhf == 1);
    CHECK_EQ(dsc_chans[0].shown_hz, 2187500u);   /* MF distress first */
}

int main(void)
{
    test_list();
    test_names();
    test_fields();
    test_row_detail();
    test_file_rotate();
    test_channels();
    return check_done("dsc_msg");
}
