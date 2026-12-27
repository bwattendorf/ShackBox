/* DExtra, receive only: see dextra.h (the sources of every layout there) */
#include "lib.h"
#include "dstar_core.h"
#include "dextra.h"


static int up(int c)
{
    return c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c;
}

static int is_digit(int c)
{
    return c >= '0' && c <= '9';
}

static int is_alnum(int c)
{
    return is_digit(c) || (up(c) >= 'A' && up(c) <= 'Z');
}

int dextra_call8(const char *call, char out[DEXTRA_CALL_LEN + 1])
{
    int n = 0;

    memset(out, ' ', DEXTRA_CALL_LEN);
    out[DEXTRA_CALL_LEN] = 0;
    for (; call[n]; n++) {
        if (n == DEXTRA_CALL_LEN || !is_alnum(call[n])) {
            memset(out, 0, DEXTRA_CALL_LEN + 1);
            return -1;                  /* longer than D-STAR's field, or a '/' */
        }
        out[n] = (char)up(call[n]);
    }
    if (!n) {
        out[0] = 0;
        return -1;
    }
    return 0;
}

int dextra_ref(const char *in, char out[DEXTRA_REF_LEN + 1])
{
    int n = 0;

    out[0] = 0;
    while (in[n] && n <= DEXTRA_REF_LEN)
        n++;
    if (n != DEXTRA_REF_LEN || up(in[0]) != 'X' || up(in[1]) != 'R' || up(in[2]) != 'F' ||
        !is_digit(in[3]) || !is_digit(in[4]) || !is_digit(in[5]))
        return -1;
    for (int i = 0; i < DEXTRA_REF_LEN; i++)
        out[i] = (char)up(in[i]);
    out[DEXTRA_REF_LEN] = 0;
    return 0;
}

int dextra_dstar_ref(const char *in, char out[DEXTRA_REF_LEN + 1], int *is_xlx)
{
    int n = 0, xlx;

    out[0] = 0;
    if (is_xlx)
        *is_xlx = 0;
    while (in[n] && n <= DEXTRA_REF_LEN)
        n++;
    if (n != DEXTRA_REF_LEN)
        return -1;
    /* XRF + three digits, or XLX + three letters/digits. XLX reflectors run
     * the DExtra protocol, so the caller links them with the DExtra code it
     * already has (F4FXL, docs/PROVENANCE.md: "to reach XLX208 module C you
     * use XRF208C"). REF (DPlus) and DCS are not here: no open link. */
    xlx = up(in[0]) == 'X' && up(in[1]) == 'L' && up(in[2]) == 'X';
    if (xlx) {
        if (!is_alnum(in[3]) || !is_alnum(in[4]) || !is_alnum(in[5]))
            return -1;
    } else if (up(in[0]) != 'X' || up(in[1]) != 'R' || up(in[2]) != 'F' ||
               !is_digit(in[3]) || !is_digit(in[4]) || !is_digit(in[5])) {
        return -1;
    }
    for (int i = 0; i < DEXTRA_REF_LEN; i++)
        out[i] = (char)up(in[i]);
    out[DEXTRA_REF_LEN] = 0;
    if (is_xlx)
        *is_xlx = xlx;
    return 0;
}

void dextra_ref_host(const char *ref, char *out, int size)
{
    static const char tail[] = ".xreflector.net";
    int n = 0;

    if (size <= 0)
        return;
    for (; ref[n] && n < size - 1; n++)
        out[n] = (char)(ref[n] >= 'A' && ref[n] <= 'Z' ? ref[n] - 'A' + 'a' : ref[n]);
    for (int i = 0; tail[i] && n < size - 1; i++)
        out[n++] = tail[i];
    out[n] = 0;
}

int dextra_host_ok(const char *host)
{
    int n = 0, prev = '.';

    for (; host[n]; n++) {
        int c = host[n];

        if (n == DEXTRA_HOST_MAX)
            return 0;
        if (!is_alnum(c) && c != '.' && c != '-')
            return 0;
        if (c == '.' && (prev == '.' || prev == '-'))
            return 0;                   /* an empty label, or one ending in '-' */
        if (c == '-' && prev == '.')
            return 0;
        prev = c;
    }
    return n > 0 && prev != '.' && prev != '-';
}

int dextra_ipv4(const char *s, uint32_t *ip)
{
    uint32_t a = 0;
    int parts = 0;

    while (parts < 4) {
        int v = 0, digits = 0;

        while (is_digit(*s) && digits < 4) {
            v = v * 10 + (*s++ - '0');
            digits++;
        }
        if (!digits || digits > 3 || v > 255)
            return 0;
        a = a << 8 | (uint32_t)v;
        parts++;
        if (parts < 4 && *s++ != '.')
            return 0;
    }
    if (*s)
        return 0;
    *ip = a;
    return 1;
}

int dextra_link_packet(uint8_t out[DEXTRA_LINK_LEN], const char call8[DEXTRA_CALL_LEN], char ref_mod)
{
    memcpy(out, call8, DEXTRA_CALL_LEN);
    out[8] = DEXTRA_LOCAL_MOD;
    out[9] = (uint8_t)ref_mod;          /* ' ': unlink [V] */
    out[10] = 0;                        /* revision 0 [V] */
    return DEXTRA_LINK_LEN;
}

int dextra_poll_packet(uint8_t out[DEXTRA_POLL_LEN], const char call8[DEXTRA_CALL_LEN])
{
    memcpy(out, call8, DEXTRA_CALL_LEN);
    out[8] = 0;                         /* reserved [V] */
    return DEXTRA_POLL_LEN;
}

/* [K]: the bytes both DSVT packets start with, past the type at 4 */
static void dsvt_start(uint8_t *out, uint8_t type, uint16_t id)
{
    memcpy(out, "DSVT", 4);
    out[4] = type;
    out[5] = 0x00;
    out[6] = 0x00;
    out[7] = 0x00;
    out[8] = 0x20;                      /* a voice stream */
    out[9] = 0x00;
    out[10] = 0x01;
    out[11] = 0x01;
    out[12] = (uint8_t)id;
    out[13] = (uint8_t)(id >> 8);
}

int dsvt_header_packet(uint8_t out[DSVT_HEADER_LEN], uint16_t id, const uint8_t hdr41[41])
{
    dsvt_start(out, 0x10, id);
    out[14] = 0x80;
    memcpy(out + DSVT_HDR_AT, hdr41, 41);
    return DSVT_HEADER_LEN;
}

int dsvt_voice_packet(uint8_t out[DSVT_VOICE_LEN], uint16_t id, int seq, int last, const uint8_t ambe9[9],
                      const uint8_t slow3[3])
{
    dsvt_start(out, 0x20, id);
    out[14] = (uint8_t)((seq >= 0 && seq <= 20 ? seq : 0) | (last ? DSVT_LAST : 0));
    memcpy(out + 15, ambe9, 9);
    memcpy(out + 24, slow3, 3);
    return DSVT_VOICE_LEN;
}

int dextra_relay_header(uint8_t out41[41], const char *ref, char ref_mod, const char call8[DEXTRA_CALL_LEN],
                        const char *my1, const char *my2)
{
    char rpt1[9], rpt2[9], r[DEXTRA_REF_LEN + 1];

    if (dextra_ref(ref, r) || ref_mod < 'A' || ref_mod > 'Z' || !call8 || call8[0] == ' ' || !call8[0])
        return -1;
    format(rpt2, sizeof rpt2, "%s %c", r, ref_mod);
    memcpy(rpt1, call8, 7);
    rpt1[7] = DEXTRA_LOCAL_MOD;
    rpt1[8] = 0;
    dstar_header_make(out41, my1 ? my1 : "", my2 ? my2 : "", "CQCQCQ", rpt1, rpt2);
    return 0;
}

enum dextra_kind dextra_parse(const uint8_t *p, int n, const char call8[DEXTRA_CALL_LEN], char ref_mod,
                              struct dsvt *v)

{
    if (!p || n <= 0)
        return DX_JUNK;
    if ((n == DSVT_HEADER_LEN || n == DSVT_VOICE_LEN) && !memcmp(p, "DSVT", 4)) {
        memset(v, 0, sizeof *v);
        v->id = (uint16_t)(p[12] | p[13] << 8);
        if (n == DSVT_HEADER_LEN && p[4] == 0x10) {
            v->hdr = p + DSVT_HDR_AT;
            return DX_HEADER;
        }
        if (n == DSVT_VOICE_LEN && p[4] == 0x20) {
            v->seq = p[14] & 0x3F;      /* DSVT_LAST and the 0x80 of a header aside */
            v->last = (p[14] & DSVT_LAST) != 0;
            if (v->seq > 20)
                return DX_JUNK;
            v->ambe = p + 15;
            v->slow = p + 24;
            return DX_VOICE;
        }
        return DX_JUNK;
    }
    if (n == DEXTRA_POLL_LEN)
        return DX_POLL;                 /* any 9 bytes [V] */
    if (n == DEXTRA_REPLY_LEN && call8 && !memcmp(p, call8, DEXTRA_CALL_LEN) && p[8] == DEXTRA_LOCAL_MOD) {
        int ack = p[10] == 'A' && p[11] == 'C' && p[12] == 'K';

        if (p[9] == ' ')
            return DX_UNLINKED;
        if (p[9] != (uint8_t)ref_mod)
            return DX_JUNK;             /* an answer to an older request */
        return ack ? DX_ACK : DX_REFUSED;
    }
    return DX_JUNK;
}

/* ------------------------------------------------------------ the link */

void dxl_init(struct dxl *l)
{
    memset(l, 0, sizeof *l);
    l->state = DXL_OFF;
    l->backoff = DXL_BACKOFF_MS;
    l->why = "";
}

static int linked_or_linking(const struct dxl *l)
{
    return l->state == DXL_LINKED || l->state == DXL_LINKING;
}

/* the unlink for the link we had: into @out */
static int unlink_packet(struct dxl *l, uint8_t *out)
{
    return dextra_link_packet(out, l->call8, ' ');
}

void dxl_want(struct dxl *l, int want, const char *call8, char mod)
{
    l->want = want && call8 && call8[0] && mod >= 'A' && mod <= 'Z';
    memset(l->want_call, 0, sizeof l->want_call);
    /* up to its end, at most DEXTRA_CALL_LEN: "" (no call set) is one byte,
       never read past (found by ASan in the simulator) */
    for (int i = 0; call8 && i < DEXTRA_CALL_LEN && call8[i]; i++)
        l->want_call[i] = call8[i];
    l->want_mod = mod;
}

static void fail(struct dxl *l, uint32_t now, const char *why)
{
    l->state = DXL_WAITING;
    l->why = why;
    l->retry_at = now + l->backoff;
    l->backoff = l->backoff * 2 > DXL_BACKOFF_MAX ? DXL_BACKOFF_MAX : l->backoff * 2;
}

static int request(struct dxl *l, uint32_t now, uint8_t *out)
{
    l->state = DXL_LINKING;
    l->sent_at = now;
    l->tries++;
    return dextra_link_packet(out, l->call8, l->mod);
}

int dxl_step(struct dxl *l, uint32_t now, int net, uint8_t out[DEXTRA_LINK_LEN])
{
    int same = !memcmp(l->call8, l->want_call, DEXTRA_CALL_LEN) && l->mod == l->want_mod;

    /* off, or another call or module asked for: the link we had ends */
    if (!l->want || !same) {
        if (linked_or_linking(l) && net) {
            int n = unlink_packet(l, out);

            l->state = DXL_OFF;
            return n;
        }
        l->state = DXL_OFF;
        if (!l->want)
            return 0;
        memcpy(l->call8, l->want_call, sizeof l->call8);
        l->mod = l->want_mod;
        l->backoff = DXL_BACKOFF_MS;
        l->tries = 0;
        l->why = "";
    }
    if (!net) {
        if (l->state == DXL_LINKED)
            l->losses++;
        if (l->state != DXL_WAITING)
            l->state = DXL_NO_NET;
        return 0;
    }
    switch (l->state) {
    case DXL_OFF:
    case DXL_NO_NET:
        l->tries = 0;
        return request(l, now, out);
    case DXL_LINKING:
        if (now - l->sent_at < DXL_ANSWER_MS)
            return 0;
        if (l->tries < DXL_TRIES)
            return request(l, now, out);
        fail(l, now, "no answer");
        return 0;
    case DXL_LINKED:
        if (now - l->heard_at >= DXL_SILENT_MS) {
            l->losses++;
            fail(l, now, "reflector silent");
            l->backoff = DXL_BACKOFF_MS * 2;    /* the first retry soon: a restart */
            l->retry_at = now + DXL_BACKOFF_MS;
            return 0;
        }
        if (now - l->sent_at >= DXL_POLL_MS) {
            l->sent_at = now;
            l->polls++;
            return dextra_poll_packet(out, l->call8);
        }
        return 0;
    case DXL_WAITING:
        if ((int32_t)(now - l->retry_at) < 0)
            return 0;
        l->tries = 0;
        return request(l, now, out);
    }
    return 0;
}

int dxl_unlink_now(struct dxl *l, uint8_t out[DEXTRA_LINK_LEN])
{
    int n = linked_or_linking(l) ? unlink_packet(l, out) : 0;

    l->state = DXL_OFF;
    l->want = 0;
    return n;
}

void dxl_heard(struct dxl *l, uint32_t now, enum dextra_kind k)
{
    switch (k) {
    case DX_ACK:
        if (l->state == DXL_LINKING || l->state == DXL_WAITING) {
            l->state = DXL_LINKED;
            l->links++;
            l->backoff = DXL_BACKOFF_MS;
            l->tries = 0;
            l->refused = 0;
            l->why = "";
            l->sent_at = now;           /* the first keep-alive DXL_POLL_MS on */
        }
        l->heard_at = now;
        break;
    case DX_REFUSED:
        if (l->state == DXL_LINKING) {
            l->refused = 1;
            fail(l, now, "refused");
        }
        break;
    case DX_POLL:
    case DX_HEADER:
    case DX_VOICE:
        l->heard_at = now;
        break;
    default:
        break;
    }
}
