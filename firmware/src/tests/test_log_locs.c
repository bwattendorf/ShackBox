/* The logbook's station locations (app/log_locs.c): the file read and
 * written, each value checked and put into its form, the usual zones. */
#include "host.h"
#include "lib.h"
#include "log_locs.h"

static struct log_loc l[LOG_LOCS_MAX], back[LOG_LOCS_MAX];
static uint8_t file[LOG_LOCS_FILE_MAX];

static int parse(const char *t)
{
    return log_locs_parse((const uint8_t *)t, strlen(t), l);
}

int main(void)
{
    struct log_loc a;
    uint8_t cq, itu;
    int n, size;

    /* read: our lines, a PC's line ends, what is not right skipped */
    n = parse("# note\r\nGRID AA00\r\nLOC Home\r\nGRID fn42AB\r\nSTATE ma\r\nCNTY Middlesex\r\nCQZ 5\r\n"
              "ITUZ 8\r\nIOTA na148\r\nCOLOUR blue\r\nLOC Cabin\nGRID ZZ99\nCQZ 41\nITUZ x\nSTATE M4\nLOC home\nCQZ 9\n");
    CHECK_EQ(n, 2);
    CHECK_STR(l[0].name, "Home");
    CHECK_STR(l[0].grid, "FN42ab");
    CHECK_STR(l[0].state, "MA");
    CHECK_STR(l[0].county, "Middlesex");
    CHECK_STR(l[0].iota, "NA-148");
    CHECK_EQ(l[0].cqz, 5);                      /* the second "home" is no place of its own */
    CHECK_EQ(l[0].ituz, 8);
    CHECK_STR(l[1].name, "Cabin");
    CHECK(!l[1].grid[0] && !l[1].cqz && !l[1].ituz && !l[1].state[0]);
    CHECK_EQ(parse(""), 0);
    CHECK_EQ(parse("LOC \nLOC\nGRID FN42\n"), 0);

    /* written and read again: the same, eight of them at their longest */
    memset(l, 0, sizeof l);
    for (int i = 0; i < LOG_LOCS_MAX; i++) {
        char t[24];

        format(t, sizeof t, "PLACE NUMBER 1%d", i);
        CHECK(log_loc_set_name(&l[i], t));
        CHECK(log_loc_set_grid(&l[i], "IO91WM"));
        CHECK(log_loc_set_state(&l[i], "tx", 291));
        CHECK(log_loc_set_county(&l[i], "ABCDEFGHIJKLMNOPQRSTUVWXYZABCDE"));
        CHECK(log_loc_set_iota(&l[i], "EU-005"));
        CHECK(log_loc_set_cqz(&l[i], "14") && log_loc_set_ituz(&l[i], "27"));
    }
    size = log_locs_write(l, LOG_LOCS_MAX, file, sizeof file);
    CHECK(size > 0);
    CHECK_EQ(log_locs_parse(file, (uint32_t)size, back), LOG_LOCS_MAX);
    CHECK_EQ(memcmp(l, back, sizeof l), 0);
    for (uint32_t cap = 0; cap < (uint32_t)size; cap += 7)      /* too small a buffer: said */
        CHECK_EQ(log_locs_write(l, LOG_LOCS_MAX, file, cap), -1);
    /* any part of it: no more than eight, nothing out of bounds */
    for (int k = 0; k < size; k += 3)
        CHECK(log_locs_parse(file, (uint32_t)k, back) <= LOG_LOCS_MAX);

    /* put: the one of the name replaced, else added while there is room */
    n = LOG_LOCS_MAX;
    a = l[3];
    log_loc_set_name(&a, "place number 13");
    a.cqz = 40;
    CHECK_EQ(log_locs_put(l, &n, &a), 0);
    CHECK_EQ(n, LOG_LOCS_MAX);
    CHECK_EQ(l[3].cqz, 40);
    log_loc_set_name(&a, "A ninth");
    CHECK_EQ(log_locs_put(l, &n, &a), -1);
    CHECK_EQ(n, LOG_LOCS_MAX);

    /* what is not right leaves what was */
    memset(&a, 0, sizeof a);
    CHECK(log_loc_set_grid(&a, "FN42"));
    CHECK(!log_loc_set_grid(&a, "FN4") && !log_loc_set_grid(&a, "SN42") && !log_loc_set_grid(&a, "FN42YZ"));
    CHECK_STR(a.grid, "FN42");
    CHECK(log_loc_set_grid(&a, "") && !a.grid[0]);
    CHECK(!log_loc_set_state(&a, "ZZ", 291) && !log_loc_set_state(&a, "AK", 291) && !log_loc_set_state(&a, "MA", 1));
    CHECK(log_loc_set_state(&a, "on", 1));
    CHECK_STR(a.state, "ON");
    CHECK(!log_loc_set_cqz(&a, "41") && !log_loc_set_cqz(&a, "0") && !log_loc_set_cqz(&a, "1A"));
    CHECK(!log_loc_set_ituz(&a, "91") && log_loc_set_ituz(&a, "90"));
    CHECK(!log_loc_set_iota(&a, "XX-001") && !log_loc_set_iota(&a, "NA-14") && !log_loc_set_iota(&a, "NA-1488"));
    CHECK(!log_loc_set_county(&a, "MA,Middlesex"));     /* the state is not part of it */
    CHECK(log_loc_set_county(&a, "PRINCE GEORGE"));     /* the radio's keys: capitals only */
    CHECK_STR(a.county, "Prince George");
    CHECK(log_loc_set_county(&a, "DeKalb"));            /* a PC's stays */
    CHECK_STR(a.county, "DeKalb");
    CHECK(!log_loc_set_name(&a, "") && !log_loc_set_name(&a, "SIXTEEN LETTERS!"));

    /* the usual zones */
    CHECK_EQ(log_loc_state_kind(291), LOG_LOC_STATE);
    CHECK_EQ(log_loc_state_kind(1), LOG_LOC_PROVINCE);
    CHECK_EQ(log_loc_state_kind(230), LOG_LOC_NO_STATES);
    CHECK(log_loc_state_zones(291, "ma", &cq, &itu) && cq == 5 && itu == 8);
    CHECK(log_loc_state_zones(6, "AK", &cq, &itu) && cq == 1);
    CHECK(log_loc_state_zones(110, "HI", &cq, &itu) && cq == 31 && itu == 61);
    CHECK(!log_loc_state_zones(230, "MA", &cq, &itu));
    return check_done("test_log_locs");
}
