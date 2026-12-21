/* The console's "update" (app/update.h), for testing the online update on
 * the radio before the Wi-Fi transport and the SET page exist: a release
 * copied to the card under \SHACKBOX\UPDATE\IN (its MANIFEST.TXT, each
 * file under its card path: IN\IC-705\APP.BIN ...) stands in for the
 * server. Not wired into start-up, menus or the Wi-Fi task; the trusted
 * release keys come from update_keys.h (none built in yet: then nothing
 * is accepted). Runs in the remote task, which owns the card. */
#include "FreeRTOS.h"
#include "errors.h"
#include "fat.h"
#include "lib.h"
#include "page_mem.h"
#include "radio.h"
#include "batt_low.h"
#include "remote.h"
#include "sd_paths.h"
#include "update.h"
#include "update_cmd.h"
#include "update_keys.h"

/* ------------------------------------------- the card as the transport */

static struct {
    struct fat_reader rd;
    uint32_t off;
} in;

/* \SHACKBOX\UPDATE\IN\@path (up to 5 folders): its first cluster and size */
static int in_find(const char *path, uint32_t *cluster, uint32_t *size)
{
    char p[96], part[13];
    uint32_t dir = 0, c, s;
    int n = 0, r;

    format(p, sizeof p, "%s/%s/%s/%s", SDP_NEW_HOME, SDP_D_UPDATE, SDP_D_UPD_IN, path);
    for (const char *q = p;; q++) {
        if (*q == '/' || !*q) {
            if (!n || n > 12)
                return E_NOFILE;
            part[n] = 0;
            if (!*q)
                break;
            if ((r = fat_find_in(dir, part, 1, &c, &s)))
                return r;
            dir = c;
            n = 0;
            continue;
        }
        if (n >= 12)
            return E_NOFILE;
        part[n++] = *q;
    }
    return fat_find_in(dir, part, 0, cluster, size);
}

static int in_manifest(void *ctx, uint8_t *buf, uint32_t room, uint32_t *len)
{
    uint32_t c, size;

    (void)ctx;
    if (in_find(SDP_UPD_IN_MF, &c, &size) || !size || size > room || fat_load(c, size, buf, room))
        return -1;
    *len = size;
    return 0;
}

static int in_open(void *ctx, uint32_t index, const char *card_path, uint32_t size)
{
    uint32_t c, s;

    (void)ctx, (void)index, (void)size;
    if (in_find(card_path, &c, &s))
        return -1;
    fat_reader_open(&in.rd, c, s);
    in.off = 0;
    return 0;
}

/* whole sectors (all but the last part), as fat_read_at gives them */
static int in_read(void *ctx, uint8_t *buf, uint32_t room)
{
    uint32_t n = in.rd.size - in.off;

    (void)ctx;
    room &= ~511u;
    if (!n)
        return 0;
    if (!room)
        return -1;
    if (n > room)
        n = room;
    if (fat_read_at(&in.rd, in.off, buf, n))
        return -1;
    in.off += n;
    return (int)n;
}

static int in_battery_ok(void *ctx)
{
    (void)ctx;
    return radio_vd_mv >= BATT_CLEAR_MV;
}

static int in_transmitting(void *ctx)
{
    (void)ctx;
    return radio_tx.on;
}

static void in_restart(void *ctx)
{
    (void)ctx;
    say("update: the card is changed; restart the radio (console \"restart\")\n");
}

static const struct upd_io card_io = {
    .fetch_manifest = in_manifest,
    .file_open = in_open,
    .file_read = in_read,
    .battery_ok = in_battery_ok,
    .transmitting = in_transmitting,
    .restart = in_restart,
};

/* ------------------------------------------------------------ the command */

static uint8_t *work;

/* the work memory (update.h) from the heap while an update is open */
static int open_work(void)
{
    uint32_t n = 3 * UPD_MANIFEST_MAX + 64 * 1024u, need = upd_sweep_need();
    int r;

    if (work)
        return 0;
    if (UPD_NKEYS < 1) {
        fail("no release key is built in (app/update_keys.h): nothing would be accepted\n");
        return -1;
    }
    if (need > n)
        n = need;
    if (n > 320 * 1024u)
        n = 320 * 1024u;                /* a card of very many clusters: no sweep, a disk check */
    n = (n + 3) & ~3u;
    if (!(work = page_mem_take(n, "update"))) {
        fail("no room in the heap for the update (%u bytes)\n", (unsigned)n);
        return -1;
    }
    if ((r = upd_init(&card_io, upd_keys, UPD_NKEYS, UPD_INSTALLED_SEQ, UPD_CHANNEL, work, n))) {
        vPortFree(work);
        work = 0;
        fail("update: %d\n", r);
        return -1;
    }
    return 0;
}

static void close_work(void)
{
    int st = upd_state();

    if (work && st != 1 && st != 2) {   /* nothing on offer, nothing under way */
        vPortFree(work);
        work = 0;
    }
}

static int consent(int argc, char **argv)
{
    int c = 0;

    for (int i = 1; i < argc; i++) {
        if (same_text(argv[i], "older"))
            c |= 1;
        else if (same_text(argv[i], "channel"))
            c |= 2;
    }
    return c;
}

int cmd_update(int argc, char **argv)
{
    char line[200];
    int r = 0;

    if (argc && !same_text(argv[0], "status") && open_work())
        return CMD_OK;
    if (!argc || same_text(argv[0], "status")) {
        if (work)
            upd_status(line, sizeof line);
        else
            format(line, sizeof line, "update: idle");
        say("%s\n", line);
        return CMD_OK;
    }
    if (same_text(argv[0], "check"))
        r = upd_check(0);
    else if (same_text(argv[0], "get"))
        r = upd_get(consent(argc, argv));
    else if (same_text(argv[0], "install"))
        r = upd_install(consent(argc, argv));
    else if (same_text(argv[0], "rollback"))
        r = upd_rollback();
    else if (same_text(argv[0], "recover"))
        r = upd_recover();
    else {
        close_work();
        return CMD_USAGE;
    }
    upd_status(line, sizeof line);
    say("update %s: %d (card error %d)\n%s\n", argv[0], r, upd_card_error(), line);
    close_work();
    return CMD_OK;
}
