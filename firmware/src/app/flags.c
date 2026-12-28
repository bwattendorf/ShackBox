/* A call's country and its flag (flags.h) */
#include "flags.h"
#include "dxcc.h"
#include "prefix.h"

int call_place(const char *call, const char *grid, struct call_place *out)
{
    struct dxcc_info d;
    int place = prefix_place_of(call), known = dxcc_of(call, grid, &d);

    if (place < 0 || place >= prefix_n_names || place >= flag_n_places)
        return 0;
    out->name = prefix_names[place];
    out->flag = flag_of_place[place];
    out->sure = known && d.sure;
    for (int i = 0; known && i < flag_n_uk; i++)
        if (flag_uk[i].dxcc == d.dxcc) {
            out->name = flag_uk[i].name;
            out->flag = flag_uk[i].flag;
        }
    if (known && !d.sure && d.us)
        out->flag = flag_us;            /* an island's call, maybe on the mainland: right for both */
    return 1;
}

void flag_draw(int n, uint16_t *px)
{
    const struct flag *f = &flags[n >= 0 && n < flag_n ? n : 0];

    for (int i = 0; i < FLAG_W * FLAG_H; i++)
        px[i] = f->pal[f->px[i / 2] >> (i & 1 ? 4 : 0) & 15];
}
