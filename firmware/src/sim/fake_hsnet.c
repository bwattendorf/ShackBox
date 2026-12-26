/* Simulator stand-in for the P25/NXDN reflector sessions (shackbox_hsnet.h,
 * crates/shackbox-ffi/src/hsnet_if.rs). The simulator exercises the UI, not
 * real networking, so these never link, keep-alive or receive: every link
 * stays off and every datagram is junk. The real behaviour is covered by
 * the Rust tests (hsnet_if) and the host C tests (test_p25net/test_nxdnnet).
 */
#include "shackbox_hsnet.h"

int sbx_p25_start(const char *call) { (void)call; return 0; }
void sbx_p25_want(int on) { (void)on; }
int sbx_p25_step(uint32_t now, int net, uint8_t *out, int cap)
{
    (void)now; (void)net; (void)out; (void)cap; return 0;
}
int sbx_p25_on_packet(uint32_t now, const uint8_t *p, int n, struct sbx_hsn_event *ev)
{
    (void)now; (void)p; (void)n;
    if (ev) *ev = (struct sbx_hsn_event){ .kind = SBX_HSN_JUNK, .crypt = -1, .slot = -1 };
    return SBX_HSN_JUNK;
}
int sbx_p25_state(void) { return SBX_HSN_OFF; }
int sbx_p25_why(void) { return SBX_HSN_WHY_NONE; }
int sbx_p25_send_proven(void) { return 0; }
int sbx_p25_build(int slot, const uint8_t *voice, uint32_t source, uint32_t tg, uint8_t *out, int cap)
{
    (void)slot; (void)voice; (void)source; (void)tg; (void)out; (void)cap; return 0;
}
void sbx_p25_counters(struct sbx_hsn_counters *out)
{
    if (out) { out->connects = 0; out->keepalives = 0; out->losses = 0; }
}

int sbx_nxdn_start(const char *call, uint16_t tg) { (void)call; (void)tg; return 0; }
void sbx_nxdn_want(int on) { (void)on; }
uint32_t sbx_nxdn_talkgroup(void) { return 0; }
int sbx_nxdn_step(uint32_t now, int net, uint8_t *out, int cap)
{
    (void)now; (void)net; (void)out; (void)cap; return 0;
}
int sbx_nxdn_on_packet(uint32_t now, const uint8_t *p, int n, struct sbx_hsn_event *ev)
{
    (void)now; (void)p; (void)n;
    if (ev) *ev = (struct sbx_hsn_event){ .kind = SBX_HSN_JUNK, .crypt = -1, .slot = -1 };
    return SBX_HSN_JUNK;
}
int sbx_nxdn_state(void) { return SBX_HSN_OFF; }
int sbx_nxdn_why(void) { return SBX_HSN_WHY_NONE; }
int sbx_nxdn_voice_known(void) { return 0; }
int sbx_nxdn_set_layout(const struct sbx_nxdn_layout *l) { (void)l; return 0; }
void sbx_nxdn_counters(struct sbx_hsn_counters *out)
{
    if (out) { out->connects = 0; out->keepalives = 0; out->losses = 0; }
}
