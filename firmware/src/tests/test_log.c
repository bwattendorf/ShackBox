/* log.c: the ring in RAM, as BOOT.BIN and APP.BIN share it, across
 * restarts that keep RAM (watchdog, crash, the chip's reset) and power-ons
 * that do not */
#include <stdio.h>
#include "host.h"
#include "../lib/log.c"

/* the ring's lines from the oldest, in @out: their count */
static int lines(char *out, int room)
{
    uint32_t at = log_oldest();
    int n = 0, k, count = 0;

    out[0] = 0;
    while (n < room - 1 && (k = log_read_line(&at, out + n, room - n)) > 0) {
        n += k;
        count++;
    }
    return count;
}

/* the lines written since position @at (log_head() then), as lines() */
static void lines_since(uint32_t at, char *out, int room)
{
    int n = 0, k;

    out[0] = 0;
    while (n < room - 1 && (k = log_read_line(&at, out + n, room - n)) > 0)
        n += k;
}

static int has(const char *text, const char *s)
{
    for (const char *p = text; *p; p++) {
        int i = 0;

        while (s[i] && p[i] == s[i])
            i++;
        if (!s[i])
            return 1;
    }
    return 0;
}

static char text[LOG_SIZE + 1];

int main(void)
{
    /* RAM as after the power was off: whatever is in it, not a log */
    for (uint32_t i = 0; i < sizeof host_log_ram / 4; i++)
        host_log_ram[i] = 0x5A5A0000u + i * 2654435761u;
    CHECK(!log_ring_sound());
    log_init(1);
    CHECK(log_ring_sound());
    CHECK_EQ(log_head(), 0);
    CHECK_EQ(log_saved(), 0);
    LOGI("BOOT.BIN after power-on");
    LOGI("one");
    CHECK_EQ(lines(text, sizeof text), 2);

    /* a restart that keeps RAM (APP.BIN after BOOT.BIN, "boot", the
     * watchdog): the log goes on */
    log_init(0);
    LOGI("APP.BIN");
    CHECK_EQ(lines(text, sizeof text), 3);
    CHECK(has(text, "one\n"));

    /* E and W lines: to the card at once (log_urgent) until saved */
    CHECK(!log_urgent());
    LOGW("a warning");
    CHECK(log_urgent());
    log_set_saved(log_head());
    CHECK_EQ(log_saved(), log_head());
    CHECK(!log_urgent());
    log_set_saved(log_head() - 5);      /* never back */
    CHECK_EQ(log_saved(), log_head());
    log_set_saved(log_head() + 5);      /* never past the head */
    CHECK_EQ(log_saved(), log_head());
    LOGI("not on the card yet");
    LOGE("the last line before the hang");
    {
        uint32_t saved = log_saved();

        /* power-on with the ring still sound (the chip's reset after a
         * hang, BOOT.BIN cold): the lines kept, a mark, the part not on
         * the card still to go there */
        log_init(1);
        CHECK(log_ring_sound());
        CHECK_EQ(log_saved(), saved);
        LOGI("BOOT.BIN after power-on");
        CHECK_EQ(lines(text, sizeof text), 8);
        CHECK(has(text, "the last line before the hang\n----- power-on"));
        {
            char l[LOG_LINE_MAX];
            uint32_t at = saved;

            log_read_line(&at, l, sizeof l);
            CHECK(has(l, "not on the card yet"));
        }
        /* the times begin again at the power-on */
        CHECK(has(text, "    0.0"));
    }

    /* a line cut by the reset (in RAM half written): ended, then the mark */
    {
        uint32_t cpsr = irq_save();

        put("12.000 I app    half a li", 25);
        irq_restore(cpsr);
        log_init(1);
        lines(text, sizeof text);
        CHECK(has(text, "half a li\n----- power-on"));
    }

    /* another program (the stock firmware, held POWER) wrote over part of
     * the ring: not text, a new log */
    for (int i = 100; i < 300; i++)
        RING[i] = 0;
    CHECK(!log_ring_sound());
    log_init(1);
    CHECK_EQ(log_head(), 0);
    CHECK_EQ(log_saved(), 0);
    CHECK_EQ(lines(text, sizeof text), 0);

    /* the header damaged: a new log, even on a restart that keeps RAM */
    LOGI("x");
    LOG->check ^= 1;
    log_init(0);
    CHECK_EQ(log_head(), 0);

    /* saved past the head (a damaged header): not sound */
    LOGI("y");
    LOG->saved = LOG->head + 100;
    CHECK(!log_ring_sound());

    /* many lines: the oldest overwritten, the ring still sound, kept at
     * power-on */
    log_init(1);
    for (int i = 0; i < 3000; i++)
        LOGI("line %d of many, with some words to fill the ring", i);
    CHECK(log_head() > LOG_SIZE);
    CHECK(log_ring_sound());
    log_init(1);
    CHECK(log_head() > LOG_SIZE);
    lines(text, sizeof text);
    CHECK(has(text, "line 2999 of many"));
    CHECK(!has(text, "line 1 of many"));
    /* secrets (the Wi-Fi and console passwords): never in the ring, in
     * whatever line they would come, each occurrence stars */
    log_init(1);
    log_secret(0, "hunter2-wpa-key");
    log_secret(1, "consolePW");
    LOGI("joining with %s", "hunter2-wpa-key");
    LOGW("PASSWORD=%s CONSOLE_PASSWORD=%s again hunter2-wpa-key", "hunter2-wpa-key", "consolePW");
    LOGI("a line %s%s", "xxhunter2-wpa-keyyy", " and consolePWconsolePW");
    lines(text, sizeof text);
    CHECK(!has(text, "hunter2"));
    CHECK(!has(text, "consolePW"));
    CHECK(has(text, "joining with ***************\n"));
    CHECK(has(text, "CONSOLE_PASSWORD=********* again"));
    CHECK(has(text, "xx***************yy"));
    CHECK(has(text, "******************\n"));
    /* changed: the new one masked, the old one no more a secret */
    log_secret(0, "new-wpa-key-2");
    LOGI("old hunter2-wpa-key, new new-wpa-key-2");
    lines(text, sizeof text);
    CHECK(has(text, "old hunter2-wpa-key, new *************\n"));
    /* forgotten, and too short to be one (it would mask ordinary words) */
    log_secret(0, 0);
    log_secret(1, "abc");
    LOGI("abc new-wpa-key-2");
    lines(text, sizeof text);
    CHECK(has(text, "abc new-wpa-key-2\n"));
    /* a slot out of range: nothing */
    log_secret(-1, "whatever-long");
    log_secret(LOG_SECRETS, "whatever-long");
    LOGI("whatever-long");
    lines(text, sizeof text);
    CHECK(has(text, "whatever-long\n"));
    log_secret(1, 0);
    /* the network's name (SSID) is one too (wifi.c): a line that would
     * hold it, from any module, gets stars; with both passwords at once */
    uint32_t from = log_head();         /* (the old key above was written as it is) */

    log_secret(0, "hunter2-wpa-key");
    log_secret(1, "consolePW");
    log_secret(LOG_SECRET_SSID, "MyHomeNet 5G");
    LOGI("joined MyHomeNet 5G; key hunter2-wpa-key; console consolePW");
    LOGW("SSID=MyHomeNet 5G again MyHomeNet 5G");
    lines_since(from, text, sizeof text);
    CHECK(!has(text, "MyHomeNet"));
    CHECK(!has(text, "hunter2"));
    CHECK(!has(text, "consolePW"));
    CHECK(has(text, "joined ************; key"));
    CHECK(has(text, "SSID=************ again ************\n"));
    /* what wifi.c logs in its place: the first character and the length,
     * never the name; nothing for no name; a short name not spelled out */
    {
        char t[LOG_MASKED_MAX];

        CHECK_STR(log_mask_name(t, sizeof t, "MyHomeNet 5G"), "M... (12 characters)");
        CHECK_STR(log_mask_name(t, sizeof t, ""), "(none)");
        CHECK_STR(log_mask_name(t, sizeof t, 0), "(none)");
        CHECK_STR(log_mask_name(t, sizeof t, "ab"), "a... (2 characters)");
        CHECK_STR(log_mask_name(t, sizeof t, "x"), "x... (1 characters)");
        log_mask_name(t, sizeof t, "a-name-of-thirty-two-characters!");
        CHECK(!has(t, "name"));
        CHECK(has(t, "(32 characters)"));
        CHECK_STR(log_mask_name(t, 4, "MyHomeNet"), "M..");  /* cut, never past @size */
        CHECK_STR(log_mask_name(t, sizeof t, "\x01net"), "?... (4 characters)");  /* no control character */
        from = log_head();
        LOGI("joining %s", log_mask_name(t, sizeof t, "MyHomeNet 5G"));
        lines_since(from, text, sizeof text);
        CHECK(has(text, "joining M... (12 characters)\n"));
    }
    /* Winlink's API key and password (wl_cfg.c, wl_run.c): masked as the
     * others, all five at once */
    from = log_head();
    log_secret(LOG_SECRET_WLKEY, "0123456789ABCDEF0123456789ABCDEF");
    log_secret(LOG_SECRET_WLPASS, "mailPW-77");
    LOGI("key=0123456789ABCDEF0123456789ABCDEF pass mailPW-77 wifi hunter2-wpa-key on MyHomeNet 5G");
    lines_since(from, text, sizeof text);
    CHECK(!has(text, "0123456789ABCDEF"));
    CHECK(!has(text, "mailPW"));
    CHECK(!has(text, "hunter2"));
    CHECK(!has(text, "MyHomeNet"));
    CHECK(has(text, "key=******************************** pass ********* wifi"));
    log_secret(LOG_SECRET_WLKEY, 0);
    log_secret(LOG_SECRET_WLPASS, 0);
    /* the hotspot's DMR network password (hs_net.c): its own slot, with
     * the others still held */
    from = log_head();
    log_secret(LOG_SECRET_HOTSPOT, "fake-hs-pass");
    LOGI("login fake-hs-pass with hunter2-wpa-key");
    lines_since(from, text, sizeof text);
    CHECK(!has(text, "fake-hs-pass"));
    CHECK(!has(text, "hunter2"));
    CHECK(has(text, "login ************ with"));
    log_secret(LOG_SECRET_HOTSPOT, 0);
    from = log_head();
    LOGI("fake-hs-pass");
    lines_since(from, text, sizeof text);
    CHECK(has(text, "fake-hs-pass\n"));     /* forgotten */
    log_secret(0, 0);
    log_secret(1, 0);
    log_secret(LOG_SECRET_SSID, 0);
    return check_done("test_log");
}
