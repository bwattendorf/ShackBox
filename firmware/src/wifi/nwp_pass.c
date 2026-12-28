/* The module handed from program to program without a stop (nwp_note.h):
 * the host driver's side. sl_Start always resets the module, which costs
 * the network 5 to 10 s, so the driver's block is set up here as sl_Start
 * does and its count of messages put back; then the module is asked for
 * its version, under a time limit. Anything that is not right ends in the
 * reset and the start there always was (wifi.c start). */
#define LOG_TAG "nwp"
#include "FreeRTOS.h"
#include "task.h"
#include "log.h"
#include "nwp.h"
#include "nwp_note.h"
#include <ti/drivers/net/wifi/simplelink.h>
#include <ti/drivers/net/wifi/source/protocol.h>
#include <ti/drivers/net/wifi/source/driver.h>
#include <ti/drivers/net/wifi/source/flowcont.h>

#define QUIET_MS  20                    /* no message for this long: none on its way */
#define SETTLE_MS 500                   /* ... waited for at most */
#define ANSWER_MS 1000                  /* the module's answer to the next program */

/* nothing asked, nothing half read, no work of the driver's left */
static int idle(void)
{
    return SL_IS_COMMAND_ALLOWED && !g_pCB->WaitForCmdResp && !_SL_PENDING_RX_MSG(g_pCB) &&
           g_pCB->ActivePoolIdx == MAX_CONCURRENT_ACTIONS && g_pCB->PendingPoolIdx == MAX_CONCURRENT_ACTIONS;
}

int nwp_pass_on(void)
{
    struct nwp_note n = { 0 };
    uint32_t t0 = nwp_ms(), quiet = t0;

    while (nwp_ms() - quiet < QUIET_MS) {
        if (nwp_ms() - t0 > SETTLE_MS || !g_pCB || SL_IS_RESTART_REQUIRED)
            return 0;
        nwp_poll();
        if (!idle() || nwp_irq_line())
            quiet = nwp_ms();
        nwp_wait(1);
    }
    if (!idle() || g_pCB->FlowContCB.TxPoolCnt <= FLOW_CONT_MIN)
        return 0;
    /* not another message read by this program: the count is the next one's */
    nwp_irq_mask();
    nwp_irq_register(0, 0);
    n.seq = g_pCB->TxSeqNum;
    n.pool = g_pCB->FlowContCB.TxPoolCnt;
    n.min_tx = g_pCB->FlowContCB.MinTxPayloadSize;
    nwp_note_put(&n);
    return 1;
}

int nwp_take_over(void)
{
    struct nwp_note n;
    SlDeviceVersion_t v;
    _u8 opt = SL_DEVICE_GENERAL_VERSION;
    _u16 len = sizeof v;
    int r;

    if (!nwp_note_take(&n))
        return 0;
    nwp_power_kept();
    (void)_SlDrvDriverCBInit();
    g_pCB->FD = sl_IfOpen(0, 0);
    g_pCB->TxSeqNum = n.seq;
    g_pCB->FlowContCB.TxPoolCnt = n.pool;
    if (n.min_tx)
        g_pCB->FlowContCB.MinTxPayloadSize = n.min_tx;
    sl_IfRegIntHdlr((SL_P_EVENT_HANDLER)(void *)_SlDrvRxIrqHandler, 0);
    SL_SET_DEVICE_STARTED;
    nwp_irq_unmask();
    memset(&v, 0, sizeof v);
    nwp_limit(ANSWER_MS);
    r = sl_DeviceGet(SL_DEVICE_GENERAL, &opt, &len, (_u8 *)&v);
    nwp_limit(0);
    if (r >= 0 && !SL_IS_RESTART_REQUIRED && v.NwpVersion[0])
        return 1;
    LOGW("the module handed on does not answer (%d): started afresh", r);
    sl_Stop(0);                         /* the driver's state; the module is reset next */
    nwp_power_lost();
    return 0;
}
