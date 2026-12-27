/* The V/M toggle (app/vm_core.c): VFO -> memory -> VFO, the saved VFO
 * restored, the recalled channel remembered, and nothing done when there
 * is no memory to recall. */
#include "host.h"
#include "../app/vm_core.c"

int main(void)
{
    struct vm v = { 0, -1, 0, 0 };
    struct vm_act a;

    /* on the VFO, no memory: nothing happens */
    CHECK_EQ(vm_toggle(&v, 14074000, 1, 0, 0, 0, -1, &a), VM_NONE);
    CHECK_EQ(v.on_mem, 0);

    /* on the VFO (14.074 USB), recall memory 11 (146.520 FM): saved, gone to memory */
    CHECK_EQ(vm_toggle(&v, 14074000, 1 /*USB*/, 1, 146520000, 5 /*FM*/, 11, &a), VM_TO_MEM);
    CHECK_EQ(a.hz, 146520000u);
    CHECK_EQ(a.mode, 5);
    CHECK_EQ(a.ch, 11);
    CHECK_EQ(v.on_mem, 1);
    CHECK_EQ(v.ch, 11);
    CHECK_EQ(v.vfo_hz, 14074000u);
    CHECK_EQ(v.vfo_mode, 1);

    /* on the memory: back to the saved VFO (the mem_* are ignored) */
    CHECK_EQ(vm_toggle(&v, 146520000, 5, 1, 7000000, 2, 3, &a), VM_TO_VFO);
    CHECK_EQ(a.hz, 14074000u);
    CHECK_EQ(a.mode, 1);
    CHECK_EQ(v.on_mem, 0);
    CHECK_EQ(v.ch, 11);                  /* still remembered for the next recall */

    /* toggle again with a different memory offered (channel 2): taken */
    CHECK_EQ(vm_toggle(&v, 14074000, 1, 1, 7074000, 1, 2, &a), VM_TO_MEM);
    CHECK_EQ(a.ch, 2);
    CHECK_EQ(v.ch, 2);
    CHECK_EQ(v.on_mem, 1);

    /* and back */
    CHECK_EQ(vm_toggle(&v, 7074000, 1, 0, 0, 0, -1, &a), VM_TO_VFO);
    CHECK_EQ(a.hz, 14074000u);
    CHECK_EQ(v.on_mem, 0);

    return check_done("test_vm");
}
