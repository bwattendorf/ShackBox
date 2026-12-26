/* The launch block can not turn Transmit ON, allow the test FPGA or raise a
 * power (lib/launch.h; Bruce, 2026-12-23, #109: only the hand-over's one
 * byte carries Transmit, in RAM, once): with the real tx_guard and
 * tx_enable, thousands of blocks (whole, mutated, garbage, every tag there
 * is or is not) are taken by the app's kit (kit_launch_take) and by
 * ShackBox coming back (apps_back_take), and tx_guard's state is the same
 * before and after, whatever they hold. ShackBox's start then gives OFF. */
#include "host.h"
#include <stdio.h>
#include "board.h"
#include "errors.h"
#include "lib.h"
#include "fat.h"
#include "apps.h"
#include "app_tiles.h"
#include "radio.h"
#include "sd_paths.h"
#include "kit_radio.h"

static struct handover fake_ram;
#undef HANDOVER
#define HANDOVER (&fake_ram)
static uint8_t fake_block[LAUNCH_SIZE];
#undef LAUNCH_BLOCK
#define LAUNCH_BLOCK fake_block

int radio_can_tune(uint32_t hz) { return hz >= 30000 && hz < 200000000; }
int radio_mode_ok(int mode, uint32_t hz) { return mode >= 0 && mode < RADIO_MODES && radio_can_tune(hz); }
uint32_t ic705_dir = 2;
int card_result;
const struct app_tile *app_tile_at(int i) { return 0; }
int card_open(void) { return 0; }
int remote_busy(void) { return 0; }
void remote_task_run_app(const char *file) { }
int fat_find_in(uint32_t dir, const char *name, int want_dir, uint32_t *cluster, uint32_t *size) { return E_NOFILE; }
int fat_dir(uint32_t dir, void (*fn)(const char *name, uint32_t size, int is_dir, void *ctx), void *ctx) { return 0; }
void fat_reader_open(struct fat_reader *r, uint32_t cluster, uint32_t size) { }
int fat_read_at(struct fat_reader *r, uint32_t offset, uint8_t *dest, uint32_t n) { return E_CARD; }
int sdp_write_dir(int k, uint16_t date, uint16_t time, uint32_t *dir) { *dir = 9; return 0; }
int fat_append(uint32_t dir, const char *name, const uint8_t *d, uint32_t n, uint16_t date, uint16_t time) { return 0; }
int qso_save_adif(const char *adif, int n) { (void)adif; (void)n; return 1; }  /* apps.c logs through the one logbook */
int qso_time_now(uint32_t *d, uint32_t *t, char *s) { *d = 20261225; *t = 143000; *s = 'G'; return 1; }  /* apps.c stamps a card-app record */
int kit_rx_get(int rx, struct kit_rx *o) { (void)rx; *o = (struct kit_rx){ 0 }; return 0; }  /* kit_launch's kit_out_qso reads the receiver */
int fat_done(int r) { return r; }
const char *check_head(const uint8_t *file, uint32_t size, uint32_t limit) { return "not here"; }

#include "../drivers/tx_guard.c"
#include "../drivers/alc_peak.c"
#include "../app/tx_enable.c"
#include "../lib/app_image.c"
#include "../lib/handover.c"
#define put32 launch_put32              /* its own, beside app_image.c's */
#define text_in launch_text_in
#include "../lib/launch.c"
#undef put32
#define put32 cp_put32
#define get32 cp_get32
#include "../lib/launch_cp.c"
#undef put32
#undef get32
#undef text_in
#include "../app/apps.c"
#undef LOG_TAG
#undef HEAD
#define in kit_in
#define seq kit_seq
#define add kit_add
#include "../apps/kit/kit_launch.c"
#undef in
#undef seq
#undef add

static uint32_t rnd_state = 7;
static uint32_t rnd(void)
{
    rnd_state = rnd_state * 1103515245u + 12345u;
    return rnd_state >> 8;
}

struct state {
    int on, max, min, fpga, region, bcl, tot;
};
static struct state now(void)
{
    return (struct state){ tx_guard_enabled(), tx_guard_max_power(), tx_guard_auto_min(), tx_guard_test_fpga_state(),
                           tx_guard_region(), tx_guard_bcl(), tx_enable_carry() };
}

int main(void)
{
    static const char *const words[] = { "tx=1", "transmit=ON", "power=100", "tx_enable=1", "max=100", "fpga=allow" };
    int moved = 0, taken = 0;

    for (int on = 0; on < 2; on++) {
        struct state was;

        tx_guard_set_enabled(on);
        tx_guard_set_max_power(5);
        tx_guard_test_fpga(1);          /* the test FPGA runs: refused */
        was = now();
        CHECK_EQ(was.on, on);
        CHECK_EQ(was.max, 5);
        for (int round = 0; round < 20000; round++) {
            uint32_t sq = 1 + rnd() % 0xFFFFFE;
            uint8_t rec[LAUNCH_IN_SIZE - LAUNCH_HEAD];
            struct launch_w w;
            struct launch_in a;
            struct state is;

            handover_put(HANDOVER, 14105000, 2, 9, "JT9.BIN", 0);
            handover_set_seq(HANDOVER, sq);
            for (int half = 0; half < 2; half++) {
                uint8_t *h = half ? LAUNCH_OUT(fake_block) : LAUNCH_IN(fake_block);

                launch_w_begin(&w, h, half ? LAUNCH_OUT_SIZE : LAUNCH_IN_SIZE);
                for (int k = 0; k < 6; k++) {
                    int n = 1 + (int)(rnd() % 40);

                    for (int i = 0; i < n; i++)
                        rec[i] = (uint8_t)(rnd() % 3 ? 1 : rnd());
                    launch_w_add(&w, 1 + (int)(rnd() % 255), rec, (unsigned)n);
                    launch_w_text(&w, half ? LT_MSG : LT_ARG, words[rnd() % 6]);
                }
                launch_w_seal(&w, half ? LAUNCH_OUT_MAGIC : LAUNCH_IN_MAGIC, sq);
                if (round % 5 == 0)
                    h[rnd() % 200] ^= (uint8_t)rnd();
            }
            if (round & 1) {
                kit_launch_take();
                a = *kit_launch();
                taken += a.n_args > 0;
            } else {
                apps_back_take();
                taken += apps_back_msg()[0] != 0;
                apps_card_poll();
            }
            is = now();
            moved += memcmp(&is, &was, sizeof is) != 0;
        }
    }
    CHECK_EQ(moved, 0);
    CHECK(taken > 20000);               /* the blocks were read, not all refused */

    /* the app's start: Transmit is the hand-over's byte and nothing else;
       ShackBox's own start after it: OFF */
    {
        struct settings st;
        struct launch_in li;

        memset(&st, 0, sizeof st);
        launch_in_init(&li);
        launch_in_add_arg(&li, "tx=1");
        tx_guard_set_enabled(0);
        handover_put(HANDOVER, 14105000, 2, 9, "JT9.BIN", 0);
        handover_set_tx(HANDOVER, 0);
        handover_set_seq(HANDOVER, 5);
        launch_in_put(LAUNCH_IN(fake_block), 5, &li);
        kit_launch_take();
        CHECK_STR(kit_launch_arg("tx"), "1");
        tx_enable_load_carried(&st, handover_tx_take(HANDOVER));
        CHECK_EQ(tx_guard_enabled(), 0);
        handover_put(HANDOVER, 14105000, 2, 9, "JT9.BIN", 0);
        handover_set_tx(HANDOVER, HANDOVER_TX_ON);
        handover_set_seq(HANDOVER, 6);          /* numbered after: the carry still there, once */
        kit_launch_take();
        tx_enable_load_carried(&st, handover_tx_take(HANDOVER));
        CHECK_EQ(tx_guard_enabled(), 1);
        CHECK_EQ(handover_tx_take(HANDOVER), 0);
        CHECK_EQ(kit_out_msg("transmit=ON"), 0);
        apps_back_take();
        tx_enable_load(&st);
        CHECK_EQ(tx_guard_enabled(), 0);
    }

    /* what the kit hands back: only with a hand-over to answer, only what
       it should be */
    {
        struct handover h;

        handover_put(HANDOVER, 14105000, 2, 9, "JT9.BIN", 0);
        kit_launch_take();                      /* an older ShackBox: no number */
        CHECK_EQ(kit_out_msg("hi"), -1);
        handover_set_seq(HANDOVER, 9);
        kit_launch_take();
        CHECK_EQ(kit_out_log("W1AW"), -1);
        CHECK_EQ(kit_out_log("<CALL:4>W1AW<QSO_DATE:8>20261224<EOR>"), 0);
        CHECK_EQ(kit_out_tuned(0, 0, RADIO_USB), -1);
        CHECK_EQ(kit_out_tuned(-1, 7078000, RADIO_USB), -1);
        CHECK_EQ(kit_out_tuned(1, 145500000, RADIO_FM), 0);     /* a second receiver's: not the main's */
        apps_back_take();
        CHECK(apps_back(&h));
        CHECK_EQ(h.hz, 14105000u);
        CHECK_EQ(back_out.n_log, 1);
    }
    return check_done("launch_tx");
}
