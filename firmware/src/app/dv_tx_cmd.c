/* The console's "dvtx": each DV mode's transmit settings, what a PTT sends
 * now (the fixed values while locked), and the bench unlock (USB only,
 * not saved, NOT bench-tested). modes/dv_tx.h has the rest. */
#define LOG_TAG "dvtx"
#include "dv_tx_cmd.h"
#include "dr.h"
#include "dv_send.h"
#include "../modes/dmr_rptx.h"
#include "../modes/dv_tx.h"     /* (no -Imodes here: not the VFP's) */
#include "lib.h"
#include "log.h"
#include "remote.h"
#include "settings.h"
#include "tx_guard.h"


static const char *const field_names[DVTX_F_N] = {
    [DVTX_F_DMR_TG] = "TG", [DVTX_F_DMR_CONTACT] = "contact", [DVTX_F_DMR_CC] = "CC",
    [DVTX_F_YSF_DGID] = "DG-ID", [DVTX_F_YSF_DST] = "to",
    [DVTX_F_P25_NAC] = "NAC", [DVTX_F_P25_TG] = "TG",
    [DVTX_F_NXDN_RAN] = "RAN", [DVTX_F_NXDN_GRP] = "group",
    [DVTX_F_M17_CAN] = "CAN", [DVTX_F_M17_DST] = "to",
};

const char *dv_tx_field_name(int f)
{
    return f >= 0 && f < DVTX_F_N ? field_names[f] : "";
}

/* "TG 91, contact -, CC 1" for @mode's fields of @c into @out */
void dv_tx_line(const struct dv_tx_cfg *c, int mode, char *out, int size)
{
    int n = 0;

    if (size <= 0)
        return;
    out[0] = 0;
    for (int f = 0; f < DVTX_F_N && n < size - 1; f++) {
        char v[16];

        if (dv_tx_field_mode(f) != mode)
            continue;
        dv_tx_text(c, f, v, sizeof v);
        n += format(out + n, size - n, "%s%s %s", n ? ", " : "", field_names[f], v);
    }
}

int dv_tx_cmd(int argc, char **argv)
{
    struct settings s;

    if (argc >= 2 && (same_text(argv[0], "unlock") || same_text(argv[0], "lock"))) {
        int m = dv_tx_mode_of(argv[1]), on = same_text(argv[0], "unlock");
        int k = dv_send_kind_of(argv[1]);

        if (same_text(argv[1], "rpt")) {        /* D-STAR through a repeater with an offset (dr.h) */
            if (dr_dup_unlock(on, on && tx_guard_console_ok("unlock", remote_local())))
                say("dvtx unlock: refused; the USB console only (not Wi-Fi or Bluetooth)\n");
            else if (on)
                LOGW("D-STAR through a repeater unlocked from the console (NOT bench-checked)");
            say("  rpt %s\n", dr_dup_locked() ? "locked" : "open");
            return CMD_OK;
        }

        if (k >= 0) {                   /* D-STAR's memory send, auto reply (dv_send.h) */
            if (dv_send_unlock(k, on, on && tx_guard_console_ok("unlock", remote_local())))
                say("dvtx unlock: refused; the USB console only (not Wi-Fi or Bluetooth)\n");
            dv_send_say();
            return CMD_OK;
        }
        if (m < 0)
            return CMD_USAGE;
        if (dv_tx_unlock(m, on, on && tx_guard_console_ok("unlock", remote_local()))) {
            say("dvtx unlock: refused; the USB console only (not Wi-Fi or Bluetooth)\n");
        } else if (on) {
            LOGW("%s TX settings unlocked from the console (NOT bench-checked)", dv_tx_mode_name(m));
        }
    } else if (argc) {
        return CMD_USAGE;
    }
    settings_get(&s);
    for (int m = 0; m < DVTX_N; m++) {
        struct dv_tx_cfg c;
        char t[96];

        dv_tx_effective(m, &s, &c);
        dv_tx_line(&c, m, t, sizeof t);
        say("%4s %8s sends %s\n", dv_tx_mode_name(m), dv_tx_locked(m) ? "locked" : "UNLOCKED", t);
    }
    dv_send_say();
    return CMD_OK;
}

/* "dmrrpt": DMR through a repeater, its lock and the bench's delay
 * (modes/dmr_rptx.h, firmware/docs/DMR_REPEATER.md) */
int dmr_rpt_cmd(int argc, char **argv)
{
    uint32_t v;
    int ok;

    if (argc == 1 && (same_text(argv[0], "unlock") || same_text(argv[0], "lock"))) {
        int on = same_text(argv[0], "unlock");

        if (dmr_rptx_unlock(on, on && tx_guard_console_ok("unlock", remote_local())))
            say("dmrrpt unlock: refused; the USB console only (not Wi-Fi or Bluetooth)\n");
        else if (on)
            LOGW("DMR through a repeater unlocked from the console (NOT bench-checked)");
    } else if (argc == 2 && same_text(argv[0], "delay")) {
        v = parse_number(argv[1], 10, &ok);
        if (!ok || v > DMR_RPTX_DELAY_MAX || dmr_rptx_set_delay((int)v))
            return CMD_USAGE;
    } else if (argc) {
        return CMD_USAGE;
    }
    say("DMR repeater: transmit %s; %s; delay %d samples (24 a ms)%s\n",
        dmr_rptx_locked() ? "locked (not bench-checked)" : "UNLOCKED", dmr_rptx_state(), dmr_rptx_delay(),
        DMR_RPT_TX_BENCHED ? "" : ", an estimate");
    if (dmr_rptx_why())
        say("the last: %s\n", dmr_rptx_why());
    return CMD_OK;
}
