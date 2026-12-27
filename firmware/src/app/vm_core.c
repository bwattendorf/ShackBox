/* V/M toggle, the pure part. See vm_core.h. */
#include "vm_core.h"

int vm_toggle(struct vm *v, uint32_t cur_hz, int cur_mode,
              int mem_ok, uint32_t mem_hz, int mem_mode, int mem_ch,
              struct vm_act *act)
{
    if (v->on_mem) {                    /* a memory is shown: back to the VFO */
        act->hz = v->vfo_hz;
        act->mode = v->vfo_mode;
        act->ch = -1;
        v->on_mem = 0;
        return VM_TO_VFO;
    }
    if (!mem_ok)                        /* on the VFO, nothing to recall */
        return VM_NONE;
    v->vfo_hz = cur_hz;                 /* save the VFO, go to the memory */
    v->vfo_mode = cur_mode;
    v->ch = mem_ch;
    v->on_mem = 1;
    act->hz = mem_hz;
    act->mode = mem_mode;
    act->ch = mem_ch;
    return VM_TO_MEM;
}
