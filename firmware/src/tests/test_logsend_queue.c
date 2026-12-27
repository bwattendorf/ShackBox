/* The LOG SEND upload queue's policy and LOG.STA journal
 * (apps/logsend/logsend_queue.c, docs/LOGGING_DESIGN.md C3): the gate and
 * never-sent decision over the C4.2 rows, the append-only state machine
 * (SENT before / DONE after, latest wins, a cut leaves SENT), a scripted
 * fake server (accepted / rejected / no answer / cut / wrong cert / bad
 * login), bad-login stops the whole service, nothing sent with the
 * switches off, and no secret in anything it writes. Made-up Q-prefix
 * calls only; no network, FFI, card or radio. */
#include <stdio.h>
#include "host.h"
#include "lib.h"
#include "../apps/logsend/logsend_queue.h"

/* small local helpers so the test needs no libc string functions */
static int strlen_(const char *s);
static int memcmp_(const void *a, const void *b, unsigned n);

/* ---- a fake server: the scripted answer for one upload ---- */
enum {
    FS_ACCEPTED = 0, /* the service took it */
    FS_DUP,          /* a duplicate, which counts as taken */
    FS_REJECTED,     /* a "no" for this one contact (e.g. a wrong cert) */
    FS_NO_ANSWER,    /* the link dropped: no answer came back */
    FS_CUT,          /* power cut between SENT and the answer */
    FS_BAD_LOGIN     /* a bad login/key/block: stops the whole service */
};

/* Run one contact through one service exactly as the real adapter does,
 * against the scripted @answer. Writes LOG.STA into @buf. Returns the final
 * per-contact state (or LSQ_HELD when the gate/never-sent held it). */
static int run_one(uint8_t *buf, uint32_t cap, uint32_t *len,
                   const struct ls_contact *c, int svc,
                   const struct ls_queue_cfg *q,
                   uint32_t id, uint16_t rev, int answer)
{
    int reason = LSH_NONE;
    struct ls_sta_rec r = { id, rev, (uint8_t)svc, 0 };

    /* a service stopped by an earlier bad login sends nothing */
    if (logsend_svc_stopped(buf, *len, svc))
        return LSQ_STOP;

    if (!logsend_decide(c, svc, q, &reason)) {
        r.state = LSQ_HELD;
        char m[8];
        format(m, sizeof m, "%d", reason);
        logsend_sta_append(buf, cap, len, &r, m);
        return LSQ_HELD;
    }

    /* resume: do not send what is already done, resend a SENT once */
    struct ls_sta_rec prev;
    int act = LSQ_ACT_SEND;
    if (logsend_sta_latest(buf, *len, id, rev, svc, &prev, 0, 0))
        act = logsend_resume_action(prev.state);
    if (act == LSQ_ACT_SKIP)
        return prev.state;

    /* SENT before the request */
    r.state = LSQ_SENT;
    logsend_sta_append(buf, cap, len, &r, "");

    if (answer == FS_CUT)
        return LSQ_SENT; /* a cut: nothing more is written, LOG.STA ends SENT */

    switch (answer) {
    case FS_ACCEPTED:
    case FS_DUP:
        r.state = LSQ_DONE;
        logsend_sta_append(buf, cap, len, &r, "");
        return LSQ_DONE;
    case FS_REJECTED:
        r.state = LSQ_REFUSED;
        logsend_sta_append(buf, cap, len, &r, "wrong certificate for this call");
        return LSQ_REFUSED;
    case FS_BAD_LOGIN: {
        r.state = LSQ_REFUSED;
        logsend_sta_append(buf, cap, len, &r, "bad login");
        struct ls_sta_rec stop = { 0, 0, (uint8_t)svc, LSQ_STOP };
        logsend_sta_append(buf, cap, len, &stop, "");
        return LSQ_REFUSED;
    }
    case FS_NO_ANSWER:
    default:
        return LSQ_SENT; /* left at SENT: a retry/resend later */
    }
}

static struct ls_queue_cfg all_on(void)
{
    struct ls_queue_cfg q;
    memset(&q, 0, sizeof q);
    q.master_on = 1;
    for (int i = 0; i < LSVC_N; i++) {
        q.svc[i].on = 1;
        q.svc[i].have_login = 1;
        q.svc[i].checked_tls = 1;
    }
    q.svc[LSVC_CLUBLOG].key_missing = 0;
    return q;
}

static struct ls_contact direct(void)
{
    struct ls_contact c = { LS_PATH_DIRECT, 1, 1, 1 };
    return c;
}

int main(void)
{
    static uint8_t buf[8192];
    uint32_t len;

    /* ============ the gate (step 3) ============ */
    {
        struct ls_queue_cfg q = all_on();
        struct ls_contact c = direct();
        int why;

        CHECK(logsend_decide(&c, LSVC_LOTW, &q, &why) == 1);
        CHECK(logsend_decide(&c, LSVC_QRZ, &q, &why) == 1);

        /* master off: nothing goes anywhere */
        q.master_on = 0;
        CHECK(logsend_decide(&c, LSVC_LOTW, &q, &why) == 0 && why == LSH_MASTER_OFF);
        CHECK(logsend_decide(&c, LSVC_QRZ, &q, &why) == 0 && why == LSH_MASTER_OFF);

        /* one service off */
        q = all_on();
        q.svc[LSVC_EQSL].on = 0;
        CHECK(logsend_decide(&c, LSVC_EQSL, &q, &why) == 0 && why == LSH_SVC_OFF);
        CHECK(logsend_decide(&c, LSVC_QRZ, &q, &why) == 1);

        /* no checked TLS: every service holds, and there is no leave to
         * send all the same */
        q = all_on();
        for (int i = 0; i < LSVC_N; i++)
            q.svc[i].checked_tls = 0;
        CHECK(logsend_decide(&c, LSVC_QRZ, &q, &why) == 0 && why == LSH_NO_TLS);
        CHECK(logsend_decide(&c, LSVC_LOTW, &q, &why) == 0 && why == LSH_NO_TLS);
        for (int i = 0; i < LSVC_N; i++)
            CHECK(logsend_decide(&c, i, &q, &why) == 0 && why == LSH_NO_TLS);

        /* made under another call than the login is for: held, and no leave
         * for that; LoTW goes by its certificates instead */
        q = all_on();
        c.other_call = 1;
        for (int i = 0; i < LSVC_N; i++) {
            q.svc[i].allow_log_only = 1;
            CHECK_EQ(logsend_decide(&c, i, &q, &why), i == LSVC_LOTW);
            if (i != LSVC_LOTW)
                CHECK_EQ(why, LSH_OTHER_CALL);
        }
        c.other_call = 0;

        /* a service with no login set */
        q = all_on();
        q.svc[LSVC_HAMQTH].have_login = 0;
        CHECK(logsend_decide(&c, LSVC_HAMQTH, &q, &why) == 0 && why == LSH_NO_LOGIN);

        /* Club Log with no program API key */
        q = all_on();
        q.svc[LSVC_CLUBLOG].key_missing = 1;
        CHECK(logsend_decide(&c, LSVC_CLUBLOG, &q, &why) == 0 && why == LSH_NO_KEY);
    }

    /* ============ never-sent (step 5), the C4.2 rows ============ */
    {
        struct ls_queue_cfg q = all_on();
        int why;

        /* rows 4, 13, 31: a repeater contact -> nothing to LoTW, nothing to
         * the award services (held by its path) */
        struct ls_contact rpt = { LS_PATH_RPT, 1, 1, 1 };
        CHECK(logsend_decide(&rpt, LSVC_LOTW, &q, &why) == 0 && why == LSH_RPT);
        CHECK(logsend_decide(&rpt, LSVC_QRZ, &q, &why) == 0 && why == LSH_RPT);
        /* but the operator may allow a log-only path to a plain station log */
        q.svc[LSVC_QRZ].allow_log_only = 1;
        CHECK(logsend_decide(&rpt, LSVC_QRZ, &q, &why) == 1);
        CHECK(logsend_decide(&rpt, LSVC_LOTW, &q, &why) == 0 && why == LSH_RPT); /* never LoTW */
        q = all_on();

        /* row 5: an internet (hotspot/talk group) contact */
        struct ls_contact net = { LS_PATH_INTERNET, 1, 1, 1 };
        CHECK(logsend_decide(&net, LSVC_LOTW, &q, &why) == 0 && why == LSH_INTERNET);

        /* row 32: an EchoLink contact */
        struct ls_contact ech = { LS_PATH_ECHO, 1, 1, 1 };
        CHECK(logsend_decide(&ech, LSVC_LOTW, &q, &why) == 0 && why == LSH_ECHO);

        /* an IRLP contact */
        struct ls_contact irl = { LS_PATH_IRLP, 1, 1, 1 };
        CHECK(logsend_decide(&irl, LSVC_LOTW, &q, &why) == 0 && why == LSH_IRLP);

        /* rows 3, 7, 8, 34, 35: direct digital voice -> real credit, sent */
        struct ls_contact dv = direct();
        CHECK(logsend_decide(&dv, LSVC_LOTW, &q, &why) == 1);
        CHECK(logsend_decide(&dv, LSVC_QRZ, &q, &why) == 1);

        /* a held-time (typed/coasting) contact: held everywhere */
        struct ls_contact ht = { LS_PATH_DIRECT, 0, 1, 1 };
        CHECK(logsend_decide(&ht, LSVC_LOTW, &q, &why) == 0 && why == LSH_TIME_UNCHECKED);
        CHECK(logsend_decide(&ht, LSVC_QRZ, &q, &why) == 0 && why == LSH_TIME_UNCHECKED);

        /* a LoTW contact with no matching certificate: held for LoTW only */
        struct ls_contact nocert = { LS_PATH_DIRECT, 1, 0, 1 };
        CHECK(logsend_decide(&nocert, LSVC_LOTW, &q, &why) == 0 && why == LSH_NO_CERT);
        CHECK(logsend_decide(&nocert, LSVC_QRZ, &q, &why) == 1); /* QRZ needs no cert */

        /* a card app's contact that failed its ADIF check: held everywhere */
        struct ls_contact badadif = { LS_PATH_DIRECT, 1, 1, 0 };
        CHECK(logsend_decide(&badadif, LSVC_LOTW, &q, &why) == 0 && why == LSH_BAD_ADIF);
        CHECK(logsend_decide(&badadif, LSVC_QRZ, &q, &why) == 0 && why == LSH_BAD_ADIF);
    }

    /* ============ LOG.STA: latest wins, a cut leaves SENT ============ */
    {
        len = 0;
        struct ls_sta_rec r = { 42, 1, LSVC_LOTW, LSQ_SENT };
        CHECK(logsend_sta_append(buf, sizeof buf, &len, &r, "") == 0);
        struct ls_sta_rec got;
        CHECK(logsend_sta_latest(buf, len, 42, 1, LSVC_LOTW, &got, 0, 0) == 1);
        CHECK(got.state == LSQ_SENT);
        /* the DONE append is cut off halfway (no trailing '\n'): the reader
         * ignores the partial line, so the state stays SENT */
        uint32_t cut = len;
        memcpy(buf + len, "S|42|1|LOTW|D", 13); /* no newline: a torn write */
        CHECK(logsend_sta_latest(buf, len + 13, 42, 1, LSVC_LOTW, &got, 0, 0) == 1);
        CHECK(got.state == LSQ_SENT);
        /* now the DONE lands whole */
        len = cut;
        r.state = LSQ_DONE;
        CHECK(logsend_sta_append(buf, sizeof buf, &len, &r, "") == 0);
        CHECK(logsend_sta_latest(buf, len, 42, 1, LSVC_LOTW, &got, 0, 0) == 1);
        CHECK(got.state == LSQ_DONE);
        /* an unknown contact: not found (treat as WAITING) */
        CHECK(logsend_sta_latest(buf, len, 99, 1, LSVC_LOTW, &got, 0, 0) == 0);
        /* a different revision of the same contact is its own entry */
        CHECK(logsend_sta_latest(buf, len, 42, 2, LSVC_LOTW, &got, 0, 0) == 0);
    }

    /* ============ the file is the radio's: qso_log.c's own form ============ */
    {
        struct ls_sta_rec got, r = { 42, 1, LSVC_CLUBLOG, LSQ_SENT, 20261226 };
        struct ls_sta_file f = { "T261226A.TQ8", LSF_REJECTED, 2, 1, 20261226, 70509, "bad\r\ncert|*" };
        struct ls_sta_line l;
        /* as crates/logbook tests/status_lines.rs and app/qso_log.c have it */
        static const char other[] = "S|7|2|EQSL|DONE|20261103*";
        uint8_t x = 0;

        len = 0;
        CHECK(logsend_sta_append(buf, sizeof buf, &len, &r, "") == 0);
        CHECK(!memcmp_(buf, "S|42|1|CLUBLOG|SENT|20261226*", 29) && buf[len - 1] == '\n' && buf[len - 2] == '\r');
        for (unsigned i = 0; i + 1 < sizeof other - 1; i++)
            x ^= (uint8_t)other[i];
        len += (uint32_t)format((char *)buf + len, 60, "%s%02X\r\n", other, x);
        CHECK(logsend_sta_latest(buf, len, 7, 2, LSVC_EQSL, &got, 0, 0) == 1);
        CHECK(got.state == LSQ_DONE && got.date == 20261103);
        buf[len - 12] ^= 1;                     /* a byte gone bad: the line is none */
        CHECK(logsend_sta_latest(buf, len, 7, 2, LSVC_EQSL, &got, 0, 0) == 0);

        len = 0;
        CHECK(logsend_sta_sum(buf, sizeof buf, &len, 42, 3, 0x89ABCDEFu) == 0);
        CHECK(logsend_sta_line(buf, len, &l) && l.kind == 'K' && l.sum == 0x89ABCDEFu && l.r.id == 42 && l.r.rev == 3);
        len = 0;
        CHECK(logsend_sta_file(buf, sizeof buf, &len, &f) == 0);
        CHECK(logsend_sta_line(buf, len, &l) && l.kind == 'B' && l.f.state == LSF_REJECTED);
        CHECK_STR(l.f.name, "T261226A.TQ8");
        CHECK(l.f.tries == 2 && l.f.date == 20261226 && l.f.time == 70509);
        CHECK_STR(l.f.words, "bad  cert  ");
        for (uint32_t n = 0; n < len - 2; n++)  /* a cut anywhere in it */
            CHECK(!logsend_sta_line(buf, n, &l));
        {
            uint8_t hash[32];
            uint32_t at = 0;

            for (int i = 0; i < 32; i++)
                hash[i] = (uint8_t)(i * 37 + 5);
            CHECK(logsend_sta_hash(buf + len, (uint32_t)sizeof buf - len, &at, "T261226A.TQ8", hash) == 0);
            CHECK(at == 2 + 12 + 1 + 64 + 3 + 2);
            CHECK(logsend_sta_line(buf + len, at, &l) && l.kind == 'F' && !strcmp(l.f.name, "T261226A.TQ8"));
            CHECK(!memcmp(l.hash, hash, sizeof hash));
            for (uint32_t n = 0; n < at - 2; n++)
                CHECK(!logsend_sta_line(buf + len, n, &l));
            CHECK(!logsend_sta_line((const uint8_t *)"F|T261226A.TQ8|0123*7A\n", 24, &l));
        }
        CHECK(logsend_sta_file(buf, len - 1, &(uint32_t){ 0 }, &f) == -1);

        /* a contact in a signed file: no S line, so the rest of the radio
         * still has it as not sent */
        len = 0;
        CHECK(logsend_sta_own(buf, sizeof buf, &len, 42, 3, LSQ_SIGNED, 0x89ABCDEFu) == 0);
        CHECK(!memcmp_(buf, "G|42|3|LOTW|SIGNED|89", 21));
        CHECK(logsend_sta_line(buf, len, &l) && l.kind == 'G' && l.r.state == LSQ_SIGNED && l.sum == 0x89ABCDEFu &&
              l.r.id == 42 && l.r.rev == 3 && l.r.svc == LSVC_LOTW);
        CHECK(logsend_sta_latest(buf, len, 42, 3, LSVC_LOTW, &got, 0, 0) == 0);
        for (uint32_t n = 0; n < len - 2; n++)
            CHECK(!logsend_sta_line(buf, n, &l));
        len = 0;
        CHECK(logsend_sta_own(buf, sizeof buf, &len, 42, 3, LSQ_BYHAND, 7) == 0);
        CHECK(logsend_sta_line(buf, len, &l) && l.kind == 'G' && l.r.state == LSQ_BYHAND && l.sum == 7);
        CHECK(logsend_sta_own(buf, sizeof buf, &len, 42, 3, LSQ_DONE, 7) == -1);
        for (int st = LSF_SENT; st <= LSF_BYHAND; st++) {
            f.state = (uint8_t)st;
            len = 0;
            CHECK(logsend_sta_file(buf, sizeof buf, &len, &f) == 0);
            CHECK(logsend_sta_line(buf, len, &l) && l.kind == 'B' && l.f.state == st);
        }
    }

    /* ============ LoTW asks where it was made, a mode, a living certificate ============ */
    {
        struct ls_queue_cfg q = all_on();
        struct ls_contact c = direct();
        int why;

        c.no_place = 1;
        CHECK(logsend_decide(&c, LSVC_LOTW, &q, &why) == 0 && why == LSH_NO_PLACE);
        CHECK(logsend_decide(&c, LSVC_QRZ, &q, &why) == 1);
        c = direct();
        c.no_mode = 1;
        CHECK(logsend_decide(&c, LSVC_LOTW, &q, &why) == 0 && why == LSH_NO_MODE);
        c = direct();
        c.ended = 1;
        CHECK(logsend_decide(&c, LSVC_LOTW, &q, &why) == 0 && why == LSH_CERT_ENDED);
    }

    /* ============ the message round-trips ============ */
    {
        len = 0;
        struct ls_sta_rec r = { 7, 3, LSVC_EQSL, LSQ_REFUSED };
        CHECK(logsend_sta_append(buf, sizeof buf, &len, &r, "Result: 0 out of 1") == 0);
        struct ls_sta_rec got;
        char msg[64];
        CHECK(logsend_sta_latest(buf, len, 7, 3, LSVC_EQSL, &got, msg, sizeof msg) == 1);
        CHECK(got.state == LSQ_REFUSED);
        CHECK_STR(msg, "Result: 0 out of 1");
    }

    /* ============ resume action ============ */
    {
        CHECK(logsend_resume_action(LSQ_WAITING) == LSQ_ACT_SEND);
        CHECK(logsend_resume_action(LSQ_SENT) == LSQ_ACT_RESEND);
        CHECK(logsend_resume_action(LSQ_DONE) == LSQ_ACT_SKIP);
        CHECK(logsend_resume_action(LSQ_REFUSED) == LSQ_ACT_SKIP);
        CHECK(logsend_resume_action(LSQ_HELD) == LSQ_ACT_SKIP);
    }

    /* ============ retry delays ============ */
    {
        CHECK(logsend_retry_delay_s(0) == 60);
        CHECK(logsend_retry_delay_s(1) == 300);
        CHECK(logsend_retry_delay_s(2) == 1800);
        CHECK(logsend_retry_delay_s(3) == -1);
        CHECK(logsend_retry_delay_s(99) == -1);
    }

    /* ============ the fake server, end to end ============ */
    {
        struct ls_queue_cfg q = all_on();
        struct ls_contact c = direct();

        /* accepted -> DONE; sending it again is SKIP (no double upload) */
        len = 0;
        CHECK(run_one(buf, sizeof buf, &len, &c, LSVC_LOTW, &q, 1, 1, FS_ACCEPTED) == LSQ_DONE);
        uint32_t after_done = len;
        CHECK(run_one(buf, sizeof buf, &len, &c, LSVC_LOTW, &q, 1, 1, FS_ACCEPTED) == LSQ_DONE);
        CHECK(len == after_done); /* nothing appended: it was skipped */

        /* no answer -> SENT; the next run resends and this time is accepted */
        len = 0;
        CHECK(run_one(buf, sizeof buf, &len, &c, LSVC_QRZ, &q, 2, 1, FS_NO_ANSWER) == LSQ_SENT);
        struct ls_sta_rec got;
        CHECK(logsend_sta_latest(buf, len, 2, 1, LSVC_QRZ, &got, 0, 0) && got.state == LSQ_SENT);
        CHECK(run_one(buf, sizeof buf, &len, &c, LSVC_QRZ, &q, 2, 1, FS_DUP) == LSQ_DONE);

        /* a power cut between SENT and the answer -> SENT; a resend finishes */
        len = 0;
        CHECK(run_one(buf, sizeof buf, &len, &c, LSVC_EQSL, &q, 3, 1, FS_CUT) == LSQ_SENT);
        CHECK(logsend_sta_latest(buf, len, 3, 1, LSVC_EQSL, &got, 0, 0) && got.state == LSQ_SENT);
        CHECK(run_one(buf, sizeof buf, &len, &c, LSVC_EQSL, &q, 3, 1, FS_ACCEPTED) == LSQ_DONE);

        /* a wrong-certificate rejection -> REFUSED, and it is not resent */
        len = 0;
        CHECK(run_one(buf, sizeof buf, &len, &c, LSVC_LOTW, &q, 4, 1, FS_REJECTED) == LSQ_REFUSED);
        uint32_t after_ref = len;
        CHECK(run_one(buf, sizeof buf, &len, &c, LSVC_LOTW, &q, 4, 1, FS_ACCEPTED) == LSQ_REFUSED);
        CHECK(len == after_ref);

        /* a bad login stops the WHOLE service: the next contact is not sent
         * until the operator reopens the page (a CLEAR) */
        len = 0;
        CHECK(logsend_svc_stopped(buf, len, LSVC_CLUBLOG) == 0);
        CHECK(run_one(buf, sizeof buf, &len, &c, LSVC_CLUBLOG, &q, 5, 1, FS_BAD_LOGIN) == LSQ_REFUSED);
        CHECK(logsend_svc_stopped(buf, len, LSVC_CLUBLOG) == 1);
        /* a different contact to the stopped service does nothing */
        uint32_t before = len;
        CHECK(run_one(buf, sizeof buf, &len, &c, LSVC_CLUBLOG, &q, 6, 1, FS_ACCEPTED) == LSQ_STOP);
        CHECK(len == before);
        /* another service is unaffected */
        CHECK(logsend_svc_stopped(buf, len, LSVC_QRZ) == 0);
        /* the operator reopens the page: a CLEAR, and sending works again */
        struct ls_sta_rec clear = { 0, 0, LSVC_CLUBLOG, LSQ_CLEAR };
        logsend_sta_append(buf, sizeof buf, &len, &clear, "");
        CHECK(logsend_svc_stopped(buf, len, LSVC_CLUBLOG) == 0);
        CHECK(run_one(buf, sizeof buf, &len, &c, LSVC_CLUBLOG, &q, 6, 1, FS_ACCEPTED) == LSQ_DONE);
    }

    /* ============ nothing sent with every switch off ============ */
    {
        struct ls_queue_cfg q = all_on();
        q.master_on = 0;
        struct ls_contact c = direct();
        len = 0;
        for (int svc = 0; svc < LSVC_N; svc++)
            CHECK(run_one(buf, sizeof buf, &len, &c, svc, &q, 10, 1, FS_ACCEPTED) == LSQ_HELD);
        /* not one SENT record was written */
        struct ls_sta_rec got;
        for (int svc = 0; svc < LSVC_N; svc++) {
            CHECK(logsend_sta_latest(buf, len, 10, 1, svc, &got, 0, 0) == 1);
            CHECK(got.state == LSQ_HELD);
        }
        /* and no byte of LOG.STA names a secret (the queue is never given
         * one, so this must hold by construction too) */
        const char *secrets[] = { "rhodeisland73", "battery staple", "PASSWORD", "APIKEY" };
        for (unsigned i = 0; i < sizeof secrets / sizeof secrets[0]; i++) {
            int found = 0;
            unsigned sl = (unsigned)strlen_(secrets[i]);
            for (uint32_t p = 0; p + sl <= len; p++)
                if (!memcmp_(buf + p, secrets[i], sl)) { found = 1; break; }
            CHECK(found == 0);
        }
    }

    /* ============ the SEND page's count tally (latest per key) ============ */
    {
        len = 0;
        struct ls_sta_rec r;
        /* contact 1 LoTW: SENT then DONE (latest DONE) */
        r = (struct ls_sta_rec){ 1, 1, LSVC_LOTW, LSQ_SENT };
        logsend_sta_append(buf, sizeof buf, &len, &r, "");
        r.state = LSQ_DONE;
        logsend_sta_append(buf, sizeof buf, &len, &r, "");
        /* contact 2 LoTW: HELD */
        r = (struct ls_sta_rec){ 2, 1, LSVC_LOTW, LSQ_HELD };
        logsend_sta_append(buf, sizeof buf, &len, &r, "no cert");
        /* contact 3 LoTW: REFUSED */
        r = (struct ls_sta_rec){ 3, 1, LSVC_LOTW, LSQ_REFUSED };
        logsend_sta_append(buf, sizeof buf, &len, &r, "rejected");
        /* contact 4 QRZ: SENT (left waiting for an answer) */
        r = (struct ls_sta_rec){ 4, 1, LSVC_QRZ, LSQ_SENT };
        logsend_sta_append(buf, sizeof buf, &len, &r, "");

        int nc[LSQ_HELD + 1];
        logsend_sta_tally(buf, len, LSVC_LOTW, nc);
        CHECK(nc[LSQ_DONE] == 1);      /* contact 1, latest DONE (not its earlier SENT) */
        CHECK(nc[LSQ_HELD] == 1);      /* contact 2 */
        CHECK(nc[LSQ_REFUSED] == 1);   /* contact 3 */
        CHECK(nc[LSQ_SENT] == 0);      /* contact 1's SENT is superseded */
        logsend_sta_tally(buf, len, -1, nc); /* all services */
        CHECK(nc[LSQ_DONE] == 1 && nc[LSQ_HELD] == 1 && nc[LSQ_REFUSED] == 1 &&
              nc[LSQ_SENT] == 1); /* the QRZ SENT */
    }

    return check_done("test_logsend_queue");
}

/* small local helpers so the test needs no libc string functions */
static int strlen_(const char *s)
{
    int n = 0;
    while (s[n])
        n++;
    return n;
}
static int memcmp_(const void *a, const void *b, unsigned n)
{
    const uint8_t *x = a, *y = b;
    for (unsigned i = 0; i < n; i++)
        if (x[i] != y[i])
            return 1;
    return 0;
}
