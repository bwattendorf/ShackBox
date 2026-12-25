/* Questions about a radio's description: see radio_desc.h */
#include "radio_desc.h"

int radio_desc_receives(const struct radio_desc *d, uint32_t hz)
{
    for (int i = 0; i < d->n_bands; i++)
        if (hz >= d->bands[i].lo && hz <= d->bands[i].hi)
            return 1;
    return 0;
}

int radio_desc_tx_rx(const struct radio_desc *d, int satellite)
{
    return satellite ? d->tx_rx_sat : d->tx_rx;
}

static int upper(int c)
{
    return c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c;
}

const struct radio_desc_key *radio_desc_key(const struct radio_desc *d, const char *name)
{
    for (int i = 0; i < d->n_keys; i++) {
        const char *a = d->keys[i].name, *b = name;

        while (*a && upper(*a) == upper(*b))
            a++, b++;
        if (!*a && !*b)
            return &d->keys[i];
    }
    return 0;
}
