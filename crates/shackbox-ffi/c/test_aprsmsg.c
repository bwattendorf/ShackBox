/* Host test of the APRS message C interface (shackbox_aprsmsg.h).
 * Made-up calls only. Nothing is transmitted: tick hands back info fields. */
#include <stdio.h>
#include <string.h>
#include <assert.h>
#include "shackbox_aprs.h"
#include "shackbox_aprsmsg.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

_Static_assert(sizeof(sbx_aprs_msg_out) == 87, "out layout");
_Static_assert(sizeof(sbx_aprs_msg_in) == 92, "in layout");
_Static_assert(sizeof(sbx_aprs_msg_post) == 96, "post layout");
_Static_assert(sizeof(sbx_aprs_msg_thread) == 84, "thread layout");

static int tick_str(uint32_t now, char *s, uint32_t *tok)
{
    uint8_t buf[SBX_APRS_MSG_INFO_MAX];
    int n = sbx_aprs_msg_tick(now, buf, sizeof buf, tok);
    if (n > 0) { memcpy(s, buf, (size_t)n); s[n] = 0; } else s[0] = 0;
    return n;
}

static int rx(const char *tnc2, uint32_t now, int *slot)
{
    return sbx_aprs_msg_rx_tnc2(tnc2, (int)strlen(tnc2), now, slot);
}

int main(void)
{
    char s[128], line[160];
    uint32_t tok;
    int slot;

    CHECK(sbx_aprs_msg_init("bad call with spaces") == -1);
    CHECK(sbx_aprs_msg_init("W1BAW-9") == 0);

    /* Bad input and timing outside the limits are refused. */
    CHECK(sbx_aprs_msg_send("N0CALL-7", "a|b", 0) == -1);
    CHECK(sbx_aprs_msg_send("N0CALL-7", "", 0) == -1);
    CHECK(sbx_aprs_msg_send("WAYTOOLONGCALL", "x", 0) == -1);
    CHECK(sbx_aprs_msg_set_timing(10000, 480000, 7, 3600000, 1) == -1);
    CHECK(sbx_aprs_msg_set_timing(30000, 480000, 7, 60000, 1) == -1);
    CHECK(sbx_aprs_msg_set_timing(30000, 480000, 7, 3600000, 1) == 0);

    /* Send, tick, report sent, ack. */
    int o = sbx_aprs_msg_send("N0CALL-7", "Hello there", 1000);
    CHECK(o >= 0);
    CHECK(tick_str(999, s, &tok) == 0);            /* not due yet */
    int n = tick_str(1000, s, &tok);
    CHECK(n > 0);
    CHECK(strncmp(s, ":N0CALL-7 :Hello there{", 23) == 0);
    sbx_aprs_msg_out m;
    CHECK(sbx_aprs_msg_out_get(o, &m) == 0);
    CHECK(m.state == SBX_APRS_MSG_OUT_QUEUED && m.kind == 0);
    CHECK(sbx_aprs_send_info((const uint8_t *)s, n) == 0);   /* queued on the modem only */
    CHECK(sbx_aprs_msg_sent(tok, 1000) == 1);
    CHECK(sbx_aprs_msg_out_get(o, &m) == 0);
    CHECK(m.state == SBX_APRS_MSG_OUT_WAITING && m.tries == 1);
    CHECK(tick_str(30999, s, &tok) == 0);
    CHECK(tick_str(31000, s, &tok) > 0);           /* first retry at 30 s */
    CHECK(sbx_aprs_msg_refused(tok, 31000) == 1);  /* guard said no */
    CHECK(sbx_aprs_msg_out_get(o, &m) == 0 && m.tries == 1);
    CHECK(tick_str(46000, s, &tok) > 0);           /* tried again 15 s later */
    CHECK(sbx_aprs_msg_sent(tok, 46000) == 1);

    snprintf(line, sizeof line, "N0CALL-7>APRS,WIDE1-1*::W1BAW-9  :ack%s", m.id);
    CHECK(rx(line, 50000, &slot) == SBX_APRS_MSG_RX_ACKED && slot == o);
    CHECK(sbx_aprs_msg_out_get(o, &m) == 0 && m.state == SBX_APRS_MSG_OUT_ACKED);
    CHECK(sbx_aprs_msg_sent(tok, 50001) == 0);     /* stale token */

    /* A message to us: shown, acked; its copy not shown again. */
    CHECK(rx("KX0AAA>APRS::W1BAW-9  :Testing{003", 60000, &slot) == SBX_APRS_MSG_RX_NEW);
    sbx_aprs_msg_in im;
    CHECK(sbx_aprs_msg_in_get(slot, &im) == 0);
    CHECK(strcmp(im.from, "KX0AAA") == 0 && strcmp(im.text, "Testing") == 0);
    CHECK(strcmp(im.id, "003") == 0 && im.unread == 1 && im.group == 0);
    CHECK(sbx_aprs_msg_unread() == 1 && sbx_aprs_msg_in_newest(0) == slot);
    CHECK(tick_str(60000, s, &tok) > 0 && strcmp(s, ":KX0AAA   :ack003") == 0);
    CHECK(sbx_aprs_msg_sent(tok, 60000) == 1);
    CHECK(rx("KX0AAA>APRS::W1BAW-9  :Testing{003", 70000, NULL) == SBX_APRS_MSG_RX_DUPLICATE);
    CHECK(sbx_aprs_msg_in_count() == 1);
    CHECK(tick_str(70000, s, &tok) == 0);          /* acks 30 s apart */
    CHECK(tick_str(90000, s, &tok) > 0 && strcmp(s, ":KX0AAA   :ack003") == 0);
    CHECK(sbx_aprs_msg_sent(tok, 90000) == 1);
    CHECK(sbx_aprs_msg_in_read(slot) == 0 && sbx_aprs_msg_unread() == 0);

    /* Bulletins: shown on the board, never acked. */
    CHECK(rx("KX0AAA>APRS::BLN4WX   :Stand by your snowplows", 100000, &slot) == SBX_APRS_MSG_RX_POST);
    sbx_aprs_msg_post p;
    CHECK(sbx_aprs_msg_post_get(slot, &p) == 0);
    CHECK(strcmp(p.tag, "BLN4WX") == 0 && p.kind == 1 && p.unread == 1);
    CHECK(sbx_aprs_msg_acks_pending() == 0);
    CHECK(rx("KX0AAA>APRS::N0QBF-11 :PARM.Batt", 100000, NULL) == SBX_APRS_MSG_RX_TELEMETRY);
    CHECK(rx("KX0AAA>APRS::K1ABC    :hi{1", 100000, NULL) == SBX_APRS_MSG_RX_NOT_FOR_US);
    CHECK(rx("W1BAW-9>APRS::N0CALL-7 :echo{1", 100000, NULL) == SBX_APRS_MSG_RX_IGNORED);
    CHECK(rx("garbage", 100000, NULL) == SBX_APRS_MSG_RX_IGNORED);

    /* Our bulletin goes out, repeats 20 min later. */
    int b = sbx_aprs_msg_bulletin('3', "", "Net at 8", 200000);
    CHECK(b >= 0);
    CHECK(tick_str(200000, s, &tok) > 0 && strcmp(s, ":BLN3     :Net at 8") == 0);
    CHECK(sbx_aprs_msg_sent(tok, 200000) == 1);
    CHECK(tick_str(200000 + 1199999, s, &tok) == 0);
    CHECK(tick_str(200000 + 1200000, s, &tok) > 0);
    CHECK(sbx_aprs_msg_bulletin('X', "", "x", 0) == -1);
    CHECK(sbx_aprs_msg_announce('q', "x", 0) == -1);

    /* Conversation threads (a fresh box). */
    CHECK(sbx_aprs_msg_init("W1BAW-9") == 0);
    CHECK(sbx_aprs_msg_thread_count() == 0);
    rx("N0CALL-7>APRS::W1BAW-9  :hi there{01", 1000, NULL);
    CHECK(sbx_aprs_msg_send("N0CALL-7", "hello back", 2000) >= 0);
    rx("K1ABC-1>APRS::W1BAW-9  :ping{01", 3000, NULL);
    CHECK(sbx_aprs_msg_thread_count() == 2);
    char who[12];
    CHECK(sbx_aprs_msg_thread_call(0, who, sizeof who) == 0 && strcmp(who, "K1ABC-1") == 0);
    CHECK(sbx_aprs_msg_thread_call(1, who, sizeof who) == 0 && strcmp(who, "N0CALL-7") == 0);
    CHECK(sbx_aprs_msg_thread_call(2, who, sizeof who) == -1);
    CHECK(sbx_aprs_msg_thread_len("N0CALL-7") == 2);
    CHECK(sbx_aprs_msg_thread_unread("N0CALL-7") == 1);
    sbx_aprs_msg_thread th;
    CHECK(sbx_aprs_msg_thread_get("N0CALL-7", 0, &th) == 0 && th.outgoing == 0
          && strcmp(th.text, "hi there") == 0 && th.at_ms == 1000 && th.state == 0xFF);
    CHECK(sbx_aprs_msg_thread_get("N0CALL-7", 1, &th) == 0 && th.outgoing == 1
          && strcmp(th.text, "hello back") == 0 && th.state != 0xFF && th.at_ms == 0);
    CHECK(sbx_aprs_msg_thread_get("N0CALL-7", 2, &th) == -1);
    CHECK(sbx_aprs_msg_thread_mark_read("N0CALL-7") == 1);
    CHECK(sbx_aprs_msg_thread_unread("N0CALL-7") == 0);
    CHECK(sbx_aprs_msg_thread_len("NOBODY-1") == 0);
    /* A callsign buffer that is too small is refused, not overrun. */
    char tinybuf[4];
    CHECK(sbx_aprs_msg_thread_call(0, tinybuf, sizeof tinybuf) == -1);

    /* A full outbox. */
    int full = 0;
    for (int i = 0; i < 20; i++) {
        int r = sbx_aprs_msg_send("N0CALL-7", "fill", 300000);
        if (r == -2) { full = 1; break; }
    }
    CHECK(full);
    CHECK(sbx_aprs_msg_cancel(0) == 0 || sbx_aprs_msg_out_delete(0) == 0);

    /* Small buffer: nothing taken. */
    uint8_t tiny[4];
    CHECK(sbx_aprs_msg_tick(400000, tiny, sizeof tiny, &tok) == -1);

    CHECK(sbx_aprs_msg_set_next_number(0) == -1);
    CHECK(sbx_aprs_msg_set_next_number(1295) == 0);
    CHECK(sbx_aprs_msg_last_number() == 1294);

    if (fails) { printf("test_aprsmsg: %d failed\n", fails); return 1; }
    printf("test_aprsmsg: ok\n");
    return 0;
}
