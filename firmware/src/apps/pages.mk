# The card apps that were ShackBox pages (docs/APP_PLATFORM.md, "A page as
# an app"): each a line in PAGE_APPS and its own files in NAME_PAGE. The
# firmware (src/Makefile) links them on PAGE_KIT, the simulator
# (sim/sim.mk) on its own parts. NAME_STACK: its decoder's task against the
# deepest it can go (tools/stack_depth.py: TASK HEADER:SIZE SPARE ...).
PAGE_APPS := NAVTEX

NAVTEX_PAGE := apps/navtex/navtex_app.c apps/navtex/navtex_ui.c apps/navtex/navtex_rx.c \
               apps/navtex/navtex_msg.c apps/navtex/navtex_dec.c apps/rxkit/dig_app.c \
               app/dig_ui.c app/dig_text.c app/dig_half.c app/dig_tune.c app/audio_spec.c \
               app/dig_cfg.c app/dig_cfg2.c app/recfile.c
NAVTEX_STACK := dig_app_task apps/rxkit/dig_app.h:DIG_APP_STACK 2048 --via navtex_tune,navtex_push,navtex_turn

# where the moved pages' headers are, for them, dig_cfg.c (the settings all
# of them share), the tests and the simulator
PAGE_INC := -Iapps/kit -Iapps/rxkit -Iapps/navtex
