/* Transverters: xvert.h */
#include "lib.h"
#include "xvert.h"

enum { C_NAME, C_RX_VFO, C_TX_VFO, C_IF_RX, C_LO_RX, C_RX_HIGH, C_IF_TX, C_TX_MIN, C_TX_MAX, C_LO_TX, C_TX_HIGH,
       C_LINK, C_DUPLEX, C_MAX, COLS };

const char *xvert_why(int why)
{
    static const char *const t[XVERT_WHYS] = {
        "ok", "not 14 columns of numbers", "the name", "the radio's band", "the two bands", "the transmit limits",
        "one side only turned over", "the frequency on the air", "the power", "receive only",
        "outside the transverter's transmit limits", "more power than the transverter takes",
    };

    return why >= 0 && why < XVERT_WHYS ? t[why] : "?";
}

/* 1 10 m, 2 6 m, 3 2 m, 4 70 cm; 0 none. The band plan and the region stay
 * tx_guard's; this only says what a transverter is put on */
static int if_band(int64_t hz)
{
    return hz >= 28000000 && hz <= 30000000 ? 1 : hz >= 50000000 && hz <= 54000000 ? 2
         : hz >= 144000000 && hz <= 148000000 ? 3 : hz >= 430000000 && hz <= 450000000 ? 4 : 0;
}

/* a whole number, all of @s[0..n); at most 12 digits */
static int number(const char *s, int n, int64_t *v)
{
    int neg = n > 0 && *s == '-';

    s += neg, n -= neg;
    if (n < 1 || n > 12)
        return 0;
    for (*v = 0; n; n--, s++) {
        if (*s < '0' || *s > '9')
            return 0;
        *v = *v * 10 + (*s - '0');
    }
    if (neg)
        *v = -*v;
    return 1;
}

static int64_t air(int64_t lo, int high, uint32_t hz)
{
    int64_t f = high ? lo - hz : lo + hz;

    return f > 0 && f <= XVERT_AIR_MAX ? f : 0;
}

int64_t xvert_rx_air(const struct xvert *x, uint32_t hz)
{
    return air(x->lo_rx, x->rx_high, hz);
}

int64_t xvert_tx_air(const struct xvert *x, uint32_t hz)
{
    return air(x->lo_tx, x->tx_high, hz);
}

int xvert_tx_for(const struct xvert *x, uint32_t rx, uint32_t *tx)
{
    int64_t f = x->if_tx;

    if (x->link) {
        f = xvert_rx_air(x, rx);
        if (!f)
            return 0;
        f += x->duplex;
        f = x->tx_high ? x->lo_tx - f : f - x->lo_tx;
    }
    if (f < x->tx_min || f > x->tx_max)
        return 0;
    *tx = (uint32_t)f;
    return 1;
}

int xvert_in_band(const struct xvert *x, uint32_t hz)
{
    return if_band(hz) == if_band(x->if_rx);
}

int xvert_split(const struct xvert *x)
{
    uint32_t tx;

    return !xvert_tx_for(x, x->if_rx, &tx) || tx != x->if_rx || !x->link;
}

int xvert_may_tx(const struct xvert *x, uint32_t hz, int pct)
{
    if (!x->max_pct)
        return XVERT_RX_ONLY;
    if (hz < x->tx_min || hz > x->tx_max)
        return XVERT_TX_LIMITS;
    if (pct < 0 || pct > x->max_pct)
        return XVERT_TX_POWER;
    return XVERT_OK;
}

static int line(const char *s, int n, struct xvert *x)
{
    const char *col[COLS];
    int len[COLS], cols = 0, from = 0, rx_band, tx_band;
    int64_t v[COLS];
    uint32_t tx;

    memset(x, 0, sizeof *x);
    for (int i = 0; i <= n; i++) {
        if (i < n && s[i] != ',')
            continue;
        if (cols == COLS)
            return XVERT_COLUMNS;
        while (from < i && s[from] == ' ')
            from++;
        col[cols] = s + from;
        len[cols] = i - from;
        while (len[cols] && col[cols][len[cols] - 1] == ' ')
            len[cols]--;
        cols++;
        from = i + 1;
    }
    if (cols != COLS)
        return XVERT_COLUMNS;
    if (len[C_NAME] < 1 || len[C_NAME] >= XVERT_NAME)
        return XVERT_BAD_NAME;
    for (int i = 0; i < len[C_NAME]; i++)
        if (col[C_NAME][i] < ' ' || col[C_NAME][i] > '~')
            return XVERT_BAD_NAME;
    memcpy(x->name, col[C_NAME], (unsigned)len[C_NAME]);
    /* the VFOs: receive on A, transmit on B, the only way the radio does it */
    if (len[C_RX_VFO] != 1 || *col[C_RX_VFO] != 'A' || len[C_TX_VFO] != 1 || *col[C_TX_VFO] != 'B')
        return XVERT_COLUMNS;
    for (int c = C_IF_RX; c < COLS; c++)
        if (!number(col[c], len[c], &v[c]) || (v[c] < 0 && c != C_DUPLEX))
            return XVERT_COLUMNS;
    if (v[C_RX_HIGH] > 1 || v[C_TX_HIGH] > 1 || v[C_LINK] > 1)
        return XVERT_COLUMNS;
    rx_band = if_band(v[C_IF_RX]);
    tx_band = if_band(v[C_IF_TX]);
    if (!rx_band || !tx_band)
        return XVERT_BAD_IF;
    if (rx_band != tx_band && (rx_band < 3 || tx_band < 3))
        return XVERT_BAD_PAIR;
    if (v[C_TX_MIN] > v[C_IF_TX] || v[C_IF_TX] > v[C_TX_MAX] || if_band(v[C_TX_MIN]) != tx_band ||
        if_band(v[C_TX_MAX]) != tx_band)
        return XVERT_BAD_LIMITS;
    if (v[C_RX_HIGH] != v[C_TX_HIGH])
        return XVERT_BAD_SIDE;
    if (v[C_MAX] > 100)
        return XVERT_BAD_POWER;
    x->lo_rx = v[C_LO_RX], x->lo_tx = v[C_LO_TX], x->duplex = v[C_DUPLEX];
    x->if_rx = (uint32_t)v[C_IF_RX], x->if_tx = (uint32_t)v[C_IF_TX];
    x->tx_min = (uint32_t)v[C_TX_MIN], x->tx_max = (uint32_t)v[C_TX_MAX];
    x->rx_high = (uint8_t)v[C_RX_HIGH], x->tx_high = (uint8_t)v[C_TX_HIGH], x->link = (uint8_t)v[C_LINK];
    x->max_pct = (uint8_t)v[C_MAX];
    if (!xvert_rx_air(x, x->if_rx) || !xvert_tx_air(x, x->tx_min) || !xvert_tx_air(x, x->tx_max) ||
        !xvert_tx_for(x, x->if_rx, &tx))
        return XVERT_BAD_AIR;
    return XVERT_OK;
}

int xvert_parse(const char *text, uint32_t n, struct xvert list[XVERT_MAX], int *bad, int *why)
{
    int count = 0, at = 0;

    *bad = 0;
    *why = XVERT_OK;
    for (uint32_t i = 0; i < n && count < XVERT_MAX;) {
        uint32_t e = i;
        int len, w;

        while (e < n && text[e] != '\n')
            e++;
        len = e - i > 255 ? 256 : (int)(e - i);
        if (len && len < 256 && text[i + (uint32_t)len - 1] == '\r')
            len--;
        at++;
        if (len && text[i] != '#' && !(len > 5 && !memcmp(text + i, "name,", 5))) {
            w = len > 255 ? XVERT_COLUMNS : line(text + i, len, &list[count]);
            if (w == XVERT_OK)
                count++;
            else if (!*bad)
                *bad = at, *why = w;
        }
        i = e + 1;
    }
    return count;
}

void xvert_text(char *t, int size, int64_t hz)
{
    uint32_t mhz = (uint32_t)(hz / 1000000), r = (uint32_t)(hz % 1000000);

    if (hz <= 0)
        format(t, size, "---");
    else
        format(t, size, "%lu.%03lu.%02lu MHz", (unsigned long)mhz, (unsigned long)(r / 1000),
               (unsigned long)(r % 1000 / 10));
}
