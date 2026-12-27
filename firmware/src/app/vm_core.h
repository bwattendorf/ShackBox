/* V/M key: toggle between the VFO and a memory channel (vm_core.c, the
 * pure part; the glue is in radio_ui.c). The microphone's V/M key was
 * greyed ("not yet"); now it flips the radio between the operator's own
 * VFO and a stored memory channel, receive side only (it tunes through
 * radio_request, never keys).
 *
 * This is a quick toggle, not the MEMORY page: on the VFO, V/M saves the
 * VFO and recalls a memory (the one V/M last recalled if it still holds a
 * channel, else the lowest non-empty one); on a memory, V/M puts the
 * saved VFO back. To pick a particular channel, use the MEMORY page.
 *
 * No card, no radio, no LVGL here, so the host test (tests/test_vm.c)
 * runs it. */
#ifndef VM_CORE_H
#define VM_CORE_H

#include <stdint.h>

struct vm {
    int on_mem;                         /* 1: a memory is shown, 0: the VFO */
    int ch;                             /* the channel V/M last recalled (0-based), -1 none */
    uint32_t vfo_hz;                    /* the VFO, saved while a memory is shown */
    int vfo_mode;
};

enum { VM_NONE, VM_TO_MEM, VM_TO_VFO };

struct vm_act {
    uint32_t hz;                        /* where to tune (radio_request) */
    int mode;
    int ch;                             /* VM_TO_MEM: the channel recalled (0-based) */
};

/* Toggle @v. @cur_hz / @cur_mode are where the radio is now. When @v is on
 * the VFO the caller has chosen a memory to recall and passes it as
 * @mem_ok (1 if there is one that can be tuned) with @mem_hz / @mem_mode /
 * @mem_ch. Returns:
 *   VM_TO_VFO  go back to the VFO; *@act is the saved VFO;
 *   VM_TO_MEM  go to the memory; *@act is @mem_* and @v remembers it;
 *   VM_NONE    nothing to recall (@mem_ok 0 on the VFO): nothing changes.
 * The start state (on_mem 0) is the VFO. */
int vm_toggle(struct vm *v, uint32_t cur_hz, int cur_mode,
              int mem_ok, uint32_t mem_hz, int mem_mode, int mem_ch,
              struct vm_act *act);

#endif
