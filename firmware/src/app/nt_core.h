/* Network Terminal mode's decisions (nt_core.c): whether a PTT may talk
 * to the network, when a talk ends, which codec each network takes, and
 * the DMR password's line in the card's HOTSPOT.TXT. No OS, no radio, no
 * network: app/nt.c (the radio task) and the host tests call it
 * (tests/test_nt_core.c). docs/NET_TERMINAL.md.
 *
 * Terminal mode never keys the transmitter: a talk goes to the network
 * over Wi-Fi only. Still, it goes out on real reflectors and talk groups,
 * so it needs, every time:
 *   - Terminal on (MENU > DV > DV GW > TERM);
 *   - its own switch, the USB console's "netterm unlock" (not saved: shut
 *     at every start);
 *   - SET > Function > Transmit ON (the operator's "nothing goes out");
 *   - the radio not transmitting on the air (the voc task's link is
 *     Terminal's while it talks);
 *   - the network linked;
 *   - who we are: the call sign; for DMR the DMR ID and a talk group;
 *   - a network whose voice format is built (P25, NXDN: none published).
 * A talk ends at the PTT's release, after NT_TALK_MAX_MS, or as soon as
 * any of those goes away. */
#ifndef NT_CORE_H
#define NT_CORE_H

#include <stdint.h>

#define NT_TALK_MAX_MS  180000u         /* 3 min, as a radio's time-out timer */
#define NT_NO_MIC_MS    1000u           /* no microphone sample that long after the press: stop */
#define NT_CALL_LEN     12

enum nt_why {
    NTW_OK,
    NTW_OFF,            /* Terminal mode is off */
    NTW_LOCKED,         /* its switch is shut ("netterm unlock") */
    NTW_TX_OFF,         /* SET > Function > Transmit is OFF */
    NTW_NO_LINK,        /* the network is not linked */
    NTW_NO_CALL,        /* no call sign (SET > My Station) */
    NTW_NO_DMR_ID,      /* DMR: no DMR ID */
    NTW_NO_TG,          /* DMR: no talk group (DV GW SETUP TG) */
    NTW_NO_FORMAT,      /* a network whose voice format is not built */
    NTW_TIMEOUT,        /* the talk reached NT_TALK_MAX_MS */
    NTW_NO_MIC,         /* no microphone audio from the DSP */
    NTW_NO_ROOM,        /* no heap for its buffers */
    NTW_RF_BUSY,        /* the radio is transmitting on the air (another source keyed it) */
    NTW_PTT_TAKEN,      /* AllStar or EchoLink has the PTT (net_audio.h) */
    NTW_N
};
const char *nt_why_text(int why);

/* what the hotspot task publishes for the PTT to decide on (a copy) */
struct nt_ctx {
    uint8_t net;                        /* hs_core.h HSN_* the hotspot runs */
    uint8_t linked;                     /* 1: that network's link is up */
    char call[NT_CALL_LEN];             /* our call sign, "" none */
    uint32_t dmr_id;                    /* our DMR ID (the source), 0 none */
    uint32_t tg;                        /* DMR talk group, 0 none */
    uint8_t rf_on;                      /* 1: the radio is transmitting (app/nt.c fills it in) */
};

struct nt_core {
    uint8_t on;                         /* Terminal mode on */
    uint8_t unlocked;                   /* "netterm unlock" */
    uint8_t talking;
    uint8_t why;                        /* the last refusal or end (NTW_*), NTW_OK none */
    uint32_t start_ms, mic_ms;          /* the talk's start; its last microphone sample */
    uint32_t talks, refused, timeouts;
};

/* the voice codec a network takes (hs_core.h HSC_*), HSC_NONE: none built */
int nt_codec_of_net(int net);
/* the voice frame's bytes for that codec: 9, Codec 2's 8; 0 none */
int nt_frame_len(int codec);

void nt_core_init(struct nt_core *c);
/* may a talk start now: NTW_OK, or why not */
int nt_may_talk(const struct nt_core *c, int tx_enabled, const struct nt_ctx *x);

enum nt_act { NTA_NONE, NTA_START, NTA_STOP };
/* the PTT pressed (@down 1) or let go (0) at @now: NTA_START (the talk
 * begins), NTA_STOP (it ends), NTA_NONE (refused: c->why says why, or
 * nothing to do) */
int nt_core_ptt(struct nt_core *c, int down, uint32_t now, int tx_enabled, const struct nt_ctx *x);
/* a microphone sample came at @now (the talk's audio is alive) */
void nt_core_mic(struct nt_core *c, uint32_t now);
/* the time passing: NTA_STOP when the talk must end (time-out, no
 * microphone, Transmit OFF, the link or Terminal gone, locked again) */
int nt_core_tick(struct nt_core *c, uint32_t now, int tx_enabled, const struct nt_ctx *x);

/* HOTSPOT.TXT's DMR passwords: "DMR_PASSWORD=secret" for the first network's
 * server (hs_pass.h: which one that is), or
 * "DMR_PASSWORD@master.example.net=secret" for that one, so each network
 * keeps its own and none is sent another's. nt_card_pass: the lines of the
 * text (@n bytes) into @out (@max): how many. The last line for a server
 * wins; other lines, comments (#) and spaces around the key and the value
 * are skipped; a value too long or holding a control character is kept as
 * "bad" with an empty password, so that server gets no login at all.
 * nt_pass_for: @host's own line, or with @host "" the one that names no
 * server; else 0: a server without its own never gets the other's. */
struct nt_pass {
    char host[40];                      /* lower case; "" the line names none */
    char pass[24];                      /* settings hsx_pass's size */
    uint8_t bad;
};
#define NT_PASS_MAX 8
int nt_card_pass(const char *text, int n, struct nt_pass *out, int max);
const char *nt_pass_for(const struct nt_pass *t, int n, const char *host);
/* HOTSPOT.TXT's text @in (@n bytes) into @out (@size with the NUL) with
 * @host's password @pass ("" takes its line out): its length, or -1, @out
 * empty, when it does not fit or @host or @pass could not be read back.
 * Every other line stays as it is, byte for byte; @host's own lines become
 * one, where the first was, or a new last line. */
int nt_card_pass_put(const char *in, int n, const char *host, const char *pass, char *out, int size);

#endif
