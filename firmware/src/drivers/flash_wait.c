/* The image flash's ID at the DSP's start, read again until it answers:
 * see flash_wait.h */
#include "flash_wait.h"

struct flash_wait_result flash_wait_last;
uint32_t flash_wait_rails_ms;
int flash_wait_rails_raised;

int flash_id_answers(const uint8_t id[3])
{
    int zero = !id[0] && !id[1] && !id[2];
    int ones = id[0] == 0xFF && id[1] == 0xFF && id[2] == 0xFF;

    return !zero && !ones;
}

uint32_t flash_settle_left(uint32_t on_ms)
{
    return on_ms >= FLASH_RAILS_SETTLE_MS ? 0 : FLASH_RAILS_SETTLE_MS - on_ms;
}

int flash_wait_id(const struct flash_wait_ops *ops, uint32_t max_ms, struct flash_wait_result *r)
{
    uint32_t t0 = ops->now_ms(ops->ctx);
    /* a bound on the reads too, whatever the clock does */
    uint32_t most = max_ms / FLASH_WAIT_STEP_MS + 2;

    r->reads = 0;
    for (;;) {
        r->error = ops->read_id(ops->ctx, r->id);
        r->reads++;
        r->waited_ms = ops->now_ms(ops->ctx) - t0;
        if (!r->error && flash_id_answers(r->id))
            return 1;
        if (r->waited_ms >= max_ms || r->reads >= most)
            return 0;
        ops->pause_ms(ops->ctx, FLASH_WAIT_STEP_MS);
    }
}
