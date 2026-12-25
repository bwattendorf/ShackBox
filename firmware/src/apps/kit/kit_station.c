/* The station page in a card app: see kit_station.h */
#include "ids.h"
#include "keys.h"
#include "kit_station.h"
#include "stn_card.h"
#include "stn_ui.h"
#if __has_include("cp_card.h")
#include "cp_card.h"
#define PLUG_POLL() cp_card_poll()      /* CODEPLUG.BIN opened and checked, a part a turn */
#else
#define PLUG_POLL() ((void)0)
#endif

/* as ShackBox's main.c: each source's file, then the look-up's questions */
static void station_turn(void)
{
    ids_poll();
    PLUG_POLL();
    stn_card_poll();
}

static int station_input(const struct input_event *e)
{
    if (e->type != INPUT_KEY || e->id != KEY_EXIT || !e->value || !stn_ui_is_open())
        return 0;
    stn_ui_close();
    return 1;
}

const struct kit_station_if kit_station = { .card_turn = station_turn, .input = station_input };

void kit_station_open(const char *call)
{
    stn_open_call(call ? call : "");
}

int kit_station_is_open(void)
{
    return stn_ui_is_open();
}
