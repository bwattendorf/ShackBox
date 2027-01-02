/* What SET > Online Update shows: see upd_view.h */
#include "lang.h"
#include "lib.h"
#include "update.h"
#include "upd_net.h"
#include "upd_view.h"

/* the transport's reason in the screen's words */
static const char *net_why(int err)
{
    static const uint16_t ids[UPN_N] = {
        [UPN_NO_WIFI] = STR_UPD_N_NO_WIFI, [UPN_BUSY] = STR_UPD_N_BUSY, [UPN_NO_MEM] = STR_UPD_N_NO_MEM,
        [UPN_NO_HOST] = STR_UPD_N_NO_HOST, [UPN_REFUSED] = STR_UPD_N_REFUSED, [UPN_TLS] = STR_UPD_N_TLS,
        [UPN_TIMEOUT] = STR_UPD_N_TIMEOUT, [UPN_LOST] = STR_UPD_N_LOST, [UPN_HTTP] = STR_UPD_N_HTTP,
        [UPN_REDIRECT] = STR_UPD_N_REDIRECT, [UPN_TOO_BIG] = STR_UPD_N_TOO_BIG, [UPN_SIZE] = STR_UPD_N_SIZE,
        [UPN_SHORT] = STR_UPD_N_SHORT, [UPN_BAD_ANSWER] = STR_UPD_N_BAD_ANSWER,
    };

    return err > 0 && err < UPN_N && ids[err] ? tr_id(ids[err]) : tr(STR_UPD_N_UNKNOWN);
}

static void result_line(const struct upd_run_status *s, struct upd_view *v)
{
    int r = s->result;
    char why[UPV_LINE], at[40] = "";
    unsigned a = s->net_addr;

    /* the module's code and the address: what a photo of the page tells us */
    if (s->net_code)
        format(at, sizeof at, " (%d%s", s->net_code, a ? ", " : ")");
    if (a)
        format(at + strlen(at), sizeof at - strlen(at), "%s%u.%u.%u.%u)", s->net_code ? "" : " (", a >> 24,
               a >> 16 & 255, a >> 8 & 255, a & 255);

    v->status_bad = 1;
    if (s->net_err == UPN_HTTP && s->http > 0)
        format(why, sizeof why, "%s (HTTP %d)", net_why(s->net_err), s->http);
    else
        format(why, sizeof why, "%s%s", net_why(s->net_err), s->net_err ? at : "");
    switch (r) {
    case UPD_E_FETCH:
        format(v->status, UPV_LINE, tr(STR_UPD_E_FETCH), why);
        return;
    case -22:
    case -21:
        format(v->status, UPV_LINE, "%s", tr(STR_UPD_E_SIG));
        return;
    case -31:
        format(v->status, UPV_LINE, "%s", tr(STR_UPD_E_BOOT_OTA));
        return;
    case -11:
        format(v->status, UPV_LINE, "%s", tr(STR_UPD_E_MODEL));
        return;
    case -3:
        format(v->status, UPV_LINE, "%s", tr(STR_UPD_E_TOO_OLD));
        return;
    case -6:
        format(v->status, UPV_LINE, "%s", tr(STR_UPD_E_BATTERY));
        return;
    case -7:
        format(v->status, UPV_LINE, "%s", tr(STR_UPD_E_TX));
        return;
    case -8:
        format(v->status, UPV_LINE, "%s", tr(STR_UPD_E_NOTHING_BACK));
        return;
    case -30:
        format(v->status, UPV_LINE, "%s", tr(STR_UPD_E_KEPT_MISSING));
        return;
    case UPD_E_FULL:
        format(v->status, UPV_LINE, "%s", tr(STR_UPD_E_FULL));
        return;
    case UPD_E_RECOVER:
        format(v->status, UPV_LINE, "%s", tr(STR_UPD_E_RECOVER));
        return;
    case UPD_E_NOMEM:
        format(v->status, UPV_LINE, "%s", tr(STR_UPD_E_NOMEM));
        return;
    case UPD_E_CARD:
    case UPD_E_NOTREADY:
        format(v->status, UPV_LINE, tr(STR_UPD_E_CARD), s->card_err ? s->card_err : r);
        return;
    case UPD_E_BROKEN:
        format(v->status, UPV_LINE, "%s", tr(STR_UPD_E_BROKEN));
        return;
    case UPD_E_FAILED:
        switch (s->reason) {
        case 1:
            format(v->status, UPV_LINE, "%s", tr(STR_UPD_R_HASH));
            return;
        case 2:
            format(v->status, UPV_LINE, "%s", tr(STR_UPD_R_LONG));
            return;
        case 3:
            if (s->card_err)            /* the card full or failing while a file came */
                format(v->status, UPV_LINE, tr(STR_UPD_R_CARD), s->card_err);
            else
                format(v->status, UPV_LINE, tr(STR_UPD_R_CUT), why);
            return;
        case 4:
            format(v->status, UPV_LINE, "%s", tr(STR_UPD_R_BATTERY));
            return;
        case 5:
            format(v->status, UPV_LINE, "%s", tr(STR_UPD_R_TX));
            return;
        case 6:
            format(v->status, UPV_LINE, tr(STR_UPD_R_CARD), s->card_err);
            return;
        case 8:
            format(v->status, UPV_LINE, "%s", tr(STR_UPD_E_KEPT_MISSING));
            return;
        default:
            format(v->status, UPV_LINE, "%s", tr(STR_UPD_R_ABORTED));
            return;
        }
    default:
        if (r <= -20 && r >= -29)
            format(v->status, UPV_LINE, tr(STR_UPD_E_MANIFEST), r);
        else
            format(v->status, UPV_LINE, tr(STR_UPD_E_OTHER), r);
        return;
    }
}

void upd_view_make(const struct upd_run_status *s, const struct upd_view_in *in, struct upd_view *v)
{
    static const uint16_t verdicts[5] = { STR_UPD_V_NEWER, STR_UPD_V_SAME, STR_UPD_V_OLDER, STR_UPD_V_CHANNEL,
                                          STR_UPD_V_TOO_OLD };
    int blocked = in->keyed || in->tx_on || !in->battery_ok;
    char no[40];

    memset(v, 0, sizeof *v);
    if (in->seq)
        format(no, sizeof no, tr(STR_OTHERS_UPDATE_NO), (unsigned long)in->seq);
    else
        format(no, sizeof no, "%s", tr(STR_OTHERS_TEST_BUILD));
    format(v->running, UPV_LINE, "ShackBox (%s)", no);
    if (s->offered) {
        int vd = s->info.verdict >= 0 && s->info.verdict <= 4 ? s->info.verdict : 4;
        char label[sizeof s->info.label + 1];

        memcpy(label, s->info.label, sizeof s->info.label);
        label[sizeof s->info.label] = 0;
        format(v->offered, UPV_LINE, tr(STR_UPD_OFFER), label, (unsigned)s->info.seq, (unsigned)s->info.nfiles,
               (unsigned)((s->info.total + 1023) / 1024), tr_id(verdicts[vd]));
        format(v->notes, UPV_LINE, "%s", s->notes[0] ? s->notes : tr(STR_UPD_NO_NOTES));
        v->consent = vd == 1 || vd == 2 ? UPR_OLDER : vd == 3 ? UPR_CHANNEL : 0;
    } else {
        format(v->offered, UPV_LINE, "%s", s->busy && s->op == UPR_CHECK ? tr(STR_UPD_CHECKING) : tr(STR_UPD_NOT_CHECKED));
    }

    /* the status line: under way, else the last job's end */
    if (s->busy) {
        if (s->op == UPR_GET || (s->op == UPR_INSTALL && !s->downloaded && s->total && s->done < s->total))
            format(v->status, UPV_LINE, tr(STR_UPD_DOWNLOADING), (unsigned)(s->done / 1024),
                   (unsigned)((s->total + 1023) / 1024));
        else if (s->op == UPR_INSTALL)
            format(v->status, UPV_LINE, "%s", tr(STR_UPD_INSTALLING));
        else if (s->op == UPR_ROLLBACK)
            format(v->status, UPV_LINE, "%s", tr(STR_UPD_GOING_BACK));
        else
            format(v->status, UPV_LINE, "%s", tr(STR_UPD_CHECKING));
    } else if (in->beta && s->op == UPR_CHECK && s->result < 0 && s->net_err == UPN_HTTP && s->http == 404) {
        format(v->status, UPV_LINE, "%s", tr(STR_UPD_NO_BETA));
    } else if (s->op != UPR_NONE && s->result < 0) {
        result_line(s, v);
    } else if (s->downloaded) {
        format(v->status, UPV_LINE, "%s", tr(STR_UPD_DOWNLOADED));
    } else if (s->op == UPR_INSTALL && s->result == 0) {
        format(v->status, UPV_LINE, "%s", tr(STR_UPD_INSTALLED));
    } else if (s->op == UPR_ROLLBACK && s->result == 0) {
        format(v->status, UPV_LINE, "%s", tr(STR_UPD_WENT_BACK));
    } else if (s->offered && s->info.verdict == 1) {
        format(v->status, UPV_LINE, "%s", tr(STR_UPD_UP_TO_DATE));
    } else if (s->offered && s->info.verdict != 4) {
        format(v->status, UPV_LINE, "%s", tr(STR_UPD_OFFER_READY));
    } else if (s->offered) {
        format(v->status, UPV_LINE, "%s", tr(STR_UPD_E_TOO_OLD));
        v->status_bad = 1;
    } else {
        format(v->status, UPV_LINE, "%s", tr(STR_UPD_IDLE));
    }

    /* the hint: what stops it now, or what this start did */
    if (!in->keys)
        format(v->hint, UPV_LINE, "%s", tr(STR_UPD_E_NOKEY));
    else if (in->keyed || in->tx_on)
        format(v->hint, UPV_LINE, "%s", tr(STR_UPD_H_TX));
    else if (s->busy && s->op == UPR_GET)
        format(v->hint, UPV_LINE, "%s", tr(STR_UPD_H_BACKGROUND));
    else if (!in->battery_ok)
        format(v->hint, UPV_LINE, "%s", tr(STR_UPD_H_BATTERY));
    else if (s->start_err && s->unread)
        format(v->hint, UPV_LINE, tr(STR_UPD_H_UNREAD), s->start_err);
    else if (s->start_err)
        format(v->hint, UPV_LINE, tr(STR_UPD_H_START_ERR), s->start_err);
    else if (s->trial_err)
        format(v->hint, UPV_LINE, tr(STR_UPD_H_TRIAL_ERR), s->trial_err);
    else if (s->mixed)
        format(v->hint, UPV_LINE, "%s", tr(STR_UPD_H_MIXED));
    else if (s->mended)
        format(v->hint, UPV_LINE, "%s", tr(STR_UPD_H_MENDED));
    else if (!in->wifi_joined && !s->downloaded)
        format(v->hint, UPV_LINE, "%s", tr(STR_UPD_H_WIFI));
    else
        format(v->hint, UPV_LINE, "%s", tr(STR_UPD_H_CHECKED));

    v->hint_bad = !in->keys || blocked || (!in->wifi_joined && !s->downloaded);

    /* the keys: nothing while a job runs or with no key built in; nothing
     * that writes the card while keyed, Transmit ON or the battery low */
    if (s->busy || !in->keys)
        return;
    v->beta_on = !s->downloaded;        /* not between a download and its INSTALL */
    v->key_on[UPV_CHECK] = !s->downloaded && in->wifi_joined;
    v->key_on[UPV_GET] = !blocked && in->wifi_joined && s->offered && !s->downloaded && s->info.verdict != 4;
    v->key_on[UPV_INSTALL] = !blocked && s->downloaded;
    v->key_on[UPV_BACK] = !blocked && !s->downloaded;
}
