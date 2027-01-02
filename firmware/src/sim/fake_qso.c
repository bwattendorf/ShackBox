/* The simulator's stand-in for the on-card logbook (app/qso_log.c) and its
 * network-time source (app/qso_ntp.c). The simulator has no card logbook
 * and no network, and does not link crates/logbook or crates/sntp, so these
 * do nothing: a save is accepted (a fake rising id), the read side is empty,
 * network time is never known. The pages (contest, POTA) still render and
 * their own files are the real ones; only the unified logbook is faked. */
#include "qso_log.h"
#include "qso_ntp.h"
#include "ontime.h"
#include "lib.h"

static uint32_t fake_id;

int qso_save(struct sbx_logj_entry *e)
{
    if (!e)
        return -1;
    e->id = ++fake_id;
    e->rev = 0;
    return (int)fake_id;
}

int qso_save_adif(const char *adif, int n)
{
    (void)adif;
    (void)n;
    return (int)++fake_id;
}

int qso_del(uint32_t id, uint32_t rev)
{
    (void)rev;
    return id ? 0 : -1;
}

int qso_status(uint32_t id, uint32_t rev, int service, int state, uint32_t yyyymmdd)
{
    (void)id;
    (void)rev;
    (void)service;
    (void)state;
    (void)yyyymmdd;
    return 0;
}

int qso_recent(int i, struct sbx_logj_entry *e, uint8_t *line, uint32_t cap)
{
    (void)line;
    (void)cap;
    /* one canned recent contact so the entry card's DUPE line can be seen
     * in the simulator (made-up K1ABC on 20 m SSB, 2026-11-02): a draft of
     * the same call, band, mode class and day reads as a dupe */
    if (i != 0 || !e)
        return 0;
    memset(e, 0, sizeof *e);
    e->call = "K1ABC";
    e->freq_hz = 14074000;
    e->mode = "SSB";
    e->submode = "USB";
    e->date = 20261102;
    e->time = 180000;
    return 1;
}

/* stand-ins for the logbook library's band and mode-class maps (crates/logbook),
 * which the simulator does not link: the FT8 page's "worked before" needs them.
 * The simulator's qso_worked_answer returns UNKNOWN, so these values are not
 * used to draw anything; they only let the page link and run. */
int sbx_logj_band_id(uint32_t freq_hz)
{
    (void)freq_hz;
    return 255;
}

int sbx_logj_mode_class(const char *mode, const char *submode)
{
    (void)mode;
    (void)submode;
    return 3;
}

void qso_worked_ask(const char *call, int band, int class)
{
    (void)call;
    (void)band;
    (void)class;
}

int qso_worked_answer(const char *call, int band, int class)
{
    (void)call;
    (void)band;
    (void)class;
    return QSO_WB_UNKNOWN;
}

void qso_log_poll(void) {}

void qso_log_status(struct qso_log_status *s)
{
    if (s) {
        s->pend = 0;
        s->written = 0;
        s->next_id = fake_id + 1;
        s->full = 0;
        s->error = 0;
        s->seq = 0;
    }
}

/* NTP Function (app/qso_ntp.h): no network here. What a server answers, or how
 * a question ended, is the script's "ntp"; ON and the server are kept in RAM,
 * and the time in the real rtos/ontime.c */
static struct qso_ntp_status fake_ntp;

uint32_t qso_net_time(uint32_t now_ms)
{
    uint32_t u, age;

    (void)now_ms;
    return ontime_net(&u, &age) ? u : 0;
}

void qso_ntp_poll(void) {}

void fake_ntp_why(int why) { fake_ntp.why = why; }

const char *qso_ntp_listed(int i)
{
    static const char *const names[] = { "time.nist.gov", "time.cloudflare.com", "ntp.se", "ntp.nict.jp" };

    return i >= 0 && i < 4 ? names[i] : 0;
}

int qso_ntp_set(int on, const char *server)
{
    fake_ntp.on = on;
    if (server)
        format(fake_ntp.server, sizeof fake_ntp.server, "%s", server);
    if (!on || server)
        ontime_net_clear();
    return 0;
}

void qso_ntp_status(struct qso_ntp_status *s)
{
    uint32_t u;

    *s = fake_ntp;
    s->have = s->on && ontime_net(&u, &s->age_s);
    s->slots = s->have && ontime_net_slots();
}

/* More logbook FFI (crates/logbook, not linked by the simulator). AWARDS's
 * engine (awards_work.c) uses these for the cross-file "count once"
 * signature; the simulator does not dedup (it has no real card logbook), so
 * sbx_logj_read reads nothing and every record is fed. sbx_logj_band_id and
 * sbx_logj_mode_class are already stubbed above (the FT8 page needs them). */
uint32_t sbx_logj_call_hash32(const char *call)
{
    uint32_t h = 2166136261u;
    if (call)
        while (*call)
            h = (h ^ (uint8_t)*call++) * 16777619u;
    return h;
}

int sbx_logj_read(const uint8_t *data, uint32_t len, uint8_t *line, uint32_t line_cap,
                  int require_ck, void (*cb)(const struct sbx_logj_entry *, void *),
                  void *user, uint32_t *skipped)
{
    (void)data;
    (void)len;
    (void)line;
    (void)line_cap;
    (void)require_ck;
    (void)cb;
    (void)user;
    if (skipped)
        *skipped = 0;
    return 0;                           /* nothing parsed: the sim feeds all records */
}

/* The LOG app's correct/delete serialise a record with sbx_logj_write before
 * appending it. The simulator keeps no real logbook, so this only needs to
 * link and return a short, valid-looking record; the real serialiser (CRC and
 * all) is exercised by tests/test_log_edit.c against the library. */
int sbx_logj_write(const struct sbx_logj_entry *e, uint8_t *out, uint32_t cap)
{
    static const char rec[] = "<APP_SHACKBOX_ID:0>0<APP_SHACKBOX_REV:1>1<EOR>\r\n";
    uint32_t n = 0;

    (void)e;
    if (!out)
        return -1;
    while (rec[n] && n + 1 < cap) {
        out[n] = (uint8_t)rec[n];
        n++;
    }
    out[n] = 0;
    return (int)n;
}

/* The LOG app's export (sbx_logj_export_*). The simulator keeps no real
 * logbook, so the header is a short placeholder and no record is written; the
 * real export is tested by tests/test_log_export.c against the library. */
int sbx_logj_export_header(int format, uint8_t *out, uint32_t cap)
{
    static const char hdr[] = "ShackBox export\n<EOH>\n";
    uint32_t n = 0;

    (void)format;
    if (!out)
        return -1;
    while (hdr[n] && n + 1 < cap) {
        out[n] = (uint8_t)hdr[n];
        n++;
    }
    out[n] = 0;
    return (int)n;
}

int sbx_logj_export_record(const uint8_t *rec, uint32_t n, int format,
                           const char *my_call, uint32_t from, uint32_t to,
                           uint8_t *line, uint32_t line_cap, uint8_t *out, uint32_t cap)
{
    (void)rec;
    (void)n;
    (void)format;
    (void)my_call;
    (void)from;
    (void)to;
    (void)line;
    (void)line_cap;
    (void)out;
    (void)cap;
    return 0;                           /* nothing to export in the simulator */
}

int sbx_logj_import_key(const uint8_t *rec, uint32_t n, uint8_t *line, uint32_t line_cap,
                        uint32_t *call_hash, int *band, int *cls, int64_t *stamp)
{
    (void)rec;
    (void)n;
    (void)line;
    (void)line_cap;
    (void)call_hash;
    (void)band;
    (void)cls;
    (void)stamp;
    return 0;                           /* no records to import in the simulator */
}
