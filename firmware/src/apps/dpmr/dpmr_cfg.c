/* The dPMR page's settings: see dpmr_cfg.h */
#include "dpmr_cfg.h"

int voice_set_dpmr_chan(const struct settings *s)
{
    return s->dpmr_chan >= 1 && s->dpmr_chan <= VOICE_DPMR_CHANS ? s->dpmr_chan : 0;
}

void voice_set_dpmr(struct settings *s, int voice_on, int invert, int chan)
{
    s->dpmr_voice_off = voice_on ? 0 : 1;
    s->dpmr_invert = invert ? 1 : 0;
    s->dpmr_chan = (uint8_t)(chan >= 1 && chan <= VOICE_DPMR_CHANS ? chan : 0);
}

void dpmr_cfg_load(struct dpmr_cfg *c)
{
    struct settings s;

    settings_get(&s);
    c->voice_on = s.dpmr_voice_off != 1;
    c->invert = s.dpmr_invert == 1;
    c->chan = voice_set_dpmr_chan(&s);
}

void dpmr_cfg_save(const struct dpmr_cfg *c)
{
    struct settings s;

    settings_get(&s);
    voice_set_dpmr(&s, c->voice_on, c->invert, c->chan);
    settings_set(&s);
}
