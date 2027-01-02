/* Transmit safeguards (tx_guard.c): the decisions only, no hardware, so
 * they run under the host tests (tests/test_tx_guard.c). radio.c asks
 * before it keys and while it transmits, and does what the answer says.
 * docs/TX_SAFETY.md (shackbox-modes) is the audit this follows.
 *
 * Who calls what:
 *   the radio task (radio.c tx_poll)    tx_guard_may_key, before keying;
 *                                        tx_guard_clock, every poll
 *   the watchdog's interrupt             tx_guard_watch, tx_guard_swr_fast
 *   the gui task                         tx_guard_note, for the screen;
 *                                        tx_guard_operator, at each touch
 *   a mode's task (FT8 ...)              tx_guard_auto_reply
 *   the gui task (SET > Function), and   tx_guard_set_enabled,
 *   the settings at start                tx_guard_set_max_power
 * docs/TX_WATCHDOG.md (this tree) is the automatic-transmit audit.
 *
 * The band plan is a programmer's reading of 47 CFR 97.301 and 97.303
 * (eCFR, 2026-12-01; shackbox-modes docs/PART97.md), NOT legal advice and
 * not checked by anyone licensed to give it. It keeps the whole emission
 * inside a US amateur allocation the IC-705 can transmit on; then, in the
 * US plan only, inside the operator's licence class if one is set
 * (tx_guard_set_class) and inside a segment where 97.305(c) allows what
 * is sent: voice, pictures, data (tx_guard_seg_why). Japan's, the UK's, Europe's
 * common and the narrowest plan (tx_guard_set_region, the radio's own
 * code: tx_guard_set_radio_plan) do the same with theirs (below); each is
 * also held inside the stock IC-705's own plan for that region. */
#ifndef TX_GUARD_H
#define TX_GUARD_H

#include <stdint.h>

/* why transmit was refused or stopped; TXG_OK it was not */
enum tx_guard_why {
    TXG_OK,
    TXG_OUT_OF_BAND,                    /* the emission not inside an allocation */
    TXG_NO_MODE,                        /* a mode that never transmits (WFM) */
    TXG_LOCKED,                         /* a feature that is locked until bench-checked */
    TXG_HIGH_SWR,                       /* SWR over 5:1 stopped the last one: latched */
    TXG_PTT_LOCK,                       /* PTT Lock on: the mic and BT PTT do nothing */
    TXG_FAULT,                          /* forced off (the radio task stopped beating): latched */
    TXG_TIME_OUT,                       /* the time-out timer stopped it: until the PTT is let go */
    TXG_HOT,                            /* the PA's temperature: until it cools */
    TXG_NO_OPERATOR,                    /* a mode or a session is begun by a press just now, and there was none */
    TXG_BUDGET,                         /* automatic: its key-ups for this hour used */
    TXG_TOO_SOON,                       /* automatic: nearer its last key-up than its gap */
    TXG_REGION,                         /* the radio's region (E or J) not known: tx_guard_hold */
    TXG_TX_OFF,                         /* SET > Function > Transmit is OFF: tx_guard_set_enabled */
    TXG_TEST_FPGA,                      /* on Open705's test FPGA, not allowed: tx_guard_test_fpga */
    TXG_RX_ONLY,                        /* a receive-only mode chosen (ISB): tx_guard_set_rx_only */
    TXG_RX_PAGE,                        /* a receive-only page has the receiver: tx_guard_set_rx_page */
    TXG_BATTERY,                        /* the battery empty and no DC (upstream's rule, radio.c battery_empty) */
    TXG_BENCH_4M,                       /* 4 m (70 MHz), locked until bench-checked: TX_GUARD_4M_CHECKED */
    TXG_DSB_DATA,                       /* DSB chosen: the data modes refused (voice only): tx_guard_set_dsb */
    TXG_TX_FREQ,                        /* duplex/dTX/SPLIT: no transmit frequency to be had, or the LO not there (radio.c) */
    TXG_BUSY,                           /* Busy Lockout on, and the channel busy (FM, DV): tx_guard_set_bcl */
    TXG_VOX_MODE,                       /* VOX outside the voice modes, or a data mode: tx_guard_vox_mode */
    TXG_CP_RX_ONLY,                     /* on a receive-only code plug channel: tx_guard_cp_pick */
    TXG_CP_WAIT,                        /* ... a channel being set, or left */
    TXG_CP_NOT,                         /* ... not as the channel says: its TX frequency, mode, width, tone or codes */
    TXG_CP_CC,                          /* ... its transmit rule COLOR CODE FREE: its color code in use */
    TXG_CP_TELL,                        /* ... its transmit rule: the radio cannot tell (SQL open, not listened yet) */
    TXG_HELD_START,                     /* the PTT or the key held since the start: let go, then press (tx_guard_ptt, _key) */
    TXG_CARD_WORK,                      /* an online update is changing the card (tx_guard_card_work), or the program ends (tx_guard_leave) */
    TXG_TEMP_SENSOR,                    /* the PA's temperature sensor open or shorted: until it reads again */
    TXG_TEMP_STALE,                     /* the PA's temperature not read (since the start, or for a while) */
    TXG_SUPPLY,                         /* the supply's voltage under the radio's lowest threshold */
    TXG_SUPPLY_HIGH,                    /* ... or too high: TX_GUARD_VDL_HIGH */
    TXG_SUPPLY_WAIT,                    /* ... not read since the start: the sub-CPU has no sample yet */
    TXG_630M,                           /* 630 m: SET > Function > 630 m Transmit is OFF, or not for this source */
    TXG_4M,                             /* 4 m: SET > Function > 4 m Transmit is OFF for this plan */
    TXG_DMR_RPT,                        /* DMR away from the frequency shown (a repeater's input): TX_GUARD_DMR_SHIFT */
    TXG_XVERT,                          /* a transverter on, or was on before the start, and not cleared to transmit: tx_guard_xvert */
    TXG_XVERT_OUT,                      /* outside the transverter's transmit limits */
    TXG_SAT,                            /* the SAT page open, and its uplink not on or not cleared: tx_guard_sat */
    TXG_SAT_OUT,                        /* ... outside the satellite's uplink */
    TXG_CLASS,                          /* the US plan: not one of the licence class set: tx_guard_set_class */
    TXG_SEG_VOICE,                      /* the US plan: voice where 97.305(c) has no phone: tx_guard_seg_why */
    TXG_SEG_IMAGE,                      /* ... a picture (SSTV) where it has no image */
    TXG_SEG_DATA,                       /* ... RTTY or data where it has neither */
    TXG_SEG_CW,                         /* ... anything but CW where it has CW alone (50.0-50.1, 144.0-144.1 MHz) */
    TXG_BENCH_60M,                      /* 60 m (Canada's plan), locked until bench-checked: TX_GUARD_60M_CHECKED */
    TXG_60M_MODE,                       /* 60 m: not one of the emissions Canada's rule names */
    TXG_60M_WIDE,                       /* 60 m: SSB with a TX bandwidth over the rule's 2.8 kHz */
    TXG_WHY_N
};
/* "outside the amateur band" and so on, for the log and the screen */
const char *tx_guard_why_text(int why);

/* DMR through a repeater is refused, TXG_DMR_RPT, whoever keys: our DMR
 * keeps the carrier on through the other timeslot (modes/dmr.c), which
 * between two radios harms nobody, and on a repeater's input would cover
 * the other slot's call. A key-up in DMR this far or farther from the
 * frequency shown (DUP-, DUP+, a code plug channel's shift, SPLIT) is taken
 * as one; dTX stays under it. Until DMR sends in its own slot alone. An
 * input tuned by hand, simplex, cannot be told. */
#define TX_GUARD_DMR_SHIFT 10000u
/* The radio task alone, for the one key-up it asks next: DMR through a
 * repeater with the carrier off in the other timeslot, our slot heard free
 * or the repeater silent (modes/dmr_rptx.h). Only the operator's own PTT
 * (MIC, BT) gets through with it; 0 straight after. Busy Lockout and a code
 * plug channel's rule are answered by that slot: the repeater's own signal
 * and the other slot's call are not "busy". */
void tx_guard_dmr_slot(int on);

/* -- the band plan */
struct tx_guard_band {
    uint32_t lo, hi;                    /* Hz, both inside */
    const char *name;
};
/* the US plan (TXG_REGION_US) */
extern const struct tx_guard_band tx_guard_bands[];
extern const int tx_guard_n_bands;
/* Japan's (TXG_REGION_JP): the MIC's use classification for the amateur
 * service (令和5年総務省告示第80号, last amended by 令和7年 告示第259号,
 * 2025-07-17) and the JARL band plan in force from 2025-07-17; see
 * tx_guard.c. A programmer's reading, not legal advice. */
extern const struct tx_guard_band tx_guard_bands_jp[];
extern const int tx_guard_n_bands_jp;

/* The UK's (TXG_REGION_UK, Bruce 2026-12-20): the stock IC-705's UK plan
 * (plan 2, "UK / Europe with 4 m": 1.810-2.000, 3.500-3.800, 7.000-7.200,
 * 50-52, 70.000-70.500, 144-146, 430-440 MHz; HF from 10 MHz up as every
 * plan) AND Ofcom's Full licence, Schedule 1 Table C of the Amateur Radio
 * Wireless Telegraphy Licence Conditions Booklet OFW611, published
 * 2024-02-21 (read 2026-12-20, from the Wayback Machine's copy of
 * ofcom.org.uk's PDF: Ofcom's own site refused the fetch). Where the two
 * differ, the narrower:
 *   - 1810-2000 kHz (1850-2000 kHz secondary, 32 W PEP: ShackBox's cap is
 *     far under it);
 *   - 60 m left out, as in the US plan (eleven channels with their own
 *     bandwidth and EIRP rules, Note G);
 *   - 431-432 MHz left out: "not available for use within 100 km of
 *     Charing Cross, London", and where the radio is is not known here;
 *   - 4 m, 70.0-70.5 MHz (secondary, 160 W PEP for the Full licence; 100 W
 *     Intermediate, 25 W Foundation): in the plan, but locked until the
 *     bench check (TX_GUARD_4M_CHECKED below).
 * Stock plan 3 (UK, narrower: 1.810-1.850 and 70.150-70.250 MHz) is not
 * modelled: no UK radio's code is known yet, so no radio gets this plan
 * by itself (app/radio_region.h); it is chosen from the USB console. */
extern const struct tx_guard_band tx_guard_bands_uk[];
extern const int tx_guard_n_bands_uk;
/* Europe's common plan (TXG_REGION_EU): only what every CEPT country
 * allows AND what Icom's stock plans 0 and 2 for Europe allow. The law: the European
 * Common Allocation table, ERC Report 25 (ECC/CEPT, the edition approved
 * November 2020, docdb.cept.org ERCReport025.pdf, read 2026-12-20): the
 * amateur service in 1810-1850 kHz, 3500-3800 kHz, 7000-7200 kHz,
 * 10100-10150 kHz, the HF bands 14-29.7 MHz, 50-52 MHz (secondary, with
 * RR 5.169B's field-strength limit at the borders of listed countries),
 * 144-146 MHz and 430-440 MHz; 1850-2000 kHz only in the countries of RR
 * 5.96, and 4 m (69.9-70.5 MHz) as a national application, neither
 * common. The stock plans (docs/cloud/civ-safety.md, from sq6emm's
 * FREQUENCY_RANGES.md, MIT): plan 0 Europe and plan 2 UK/Europe with 4 m;
 * their intersection with the law is 1.810-1.850, 3.500-3.800 and
 * 7.000-7.200 MHz on the low bands, 50-52 (plan 2's), 144-146, 430-440
 * MHz. Until 2026-12-31 plan 4, "restrictive (Region 1)", was in it too
 * (1.825, 3.540, 7.100 MHz), which left out most of 80 m and 40 m phone
 * (#225, datosg; Bruce's yes). A radio sold with plan 4 may have a
 * narrower national plan: its owner answers for the country. Per-country European
 * plans (wider) are a later idea. CEPT T/R 61-01 / 61-02 concern the
 * licence and HAREC, not the bands: the operator's own country's terms
 * still apply on top. */
extern const struct tx_guard_band tx_guard_bands_eu[];
extern const int tx_guard_n_bands_eu;
/* The narrowest (TXG_REGION_NARROW): where the US, UK and EU plans and
 * Icom's narrowest stock plan (4) all allow transmit (no 4 m). It also lies inside Japan's plan and inside
 * every stock plan (0..4). The plan of an E radio whose destination code
 * is not recognised (app/radio_region.c). */
extern const struct tx_guard_band tx_guard_bands_narrow[];
extern const int tx_guard_n_bands_narrow;
/* Canada's (TXG_REGION_CA, 2026-12-30, #225): ISED's RBR-4 Issue 3 (July
 * 2022), Schedule I, as read on ised-isde.canada.ca 2026-12-30 (a
 * programmer's reading, not legal advice). On every band the IC-705
 * transmits on but 60 m its edges are the US plan's own. Left out, as
 * there: 2200 m, 630 m (this radio's 630 m switch follows the US rule and
 * stays with the US plan); 1.25 m, where the radio does not transmit. 60 m,
 * items 5-9 (Bruce, 2027-01-02, #299), is in it, and locked:
 * TX_GUARD_60M_CHECKED below has the rule. */
extern const struct tx_guard_band tx_guard_bands_ca[];
extern const int tx_guard_n_bands_ca;

/* -- the region: whose plan tx_guard_band_of and tx_guard_freq hold to.
 * TXG_REGION_US and TXG_REGION_JP keep their numbers. */
enum tx_guard_region {
    TXG_REGION_US,
    TXG_REGION_JP,
    TXG_REGION_UK,
    TXG_REGION_EU,
    TXG_REGION_NARROW,
    TXG_REGION_CA,
    TXG_REGION_N
};
int tx_guard_region(void);
/* "us", "jp", "uk", "eu", "narrow", "ca"; "?" for anything else */
const char *tx_guard_region_name(int region);
/* the region of @name (as tx_guard_region_name's, any case), -1 none */
int tx_guard_region_of_name(const char *name);
/* @region's table and its length; 0 (and *n 0) for no such region */
const struct tx_guard_band *tx_guard_plan(int region, int *n);
/* 1: every allocation of @a's plan lies inside one of @b's (choosing @a
 * from @b only narrows); 0 not, or no such region. The US plan is inside no
 * other, though Canada's has all its bands: it also has the 630 m switch
 * and automatic control (97.221), which no other plan gives. Canada's is
 * inside no other either: 60 m (locked or not) */
int tx_guard_plan_within(int a, int b);
/* Choose @region's plan. 0 done, -1 refused (nothing changed):
 *   - no such region;
 *   - a J radio (tx_guard_set_radio_jp): Japan's plan only;
 *   - a plan not inside the one in force (tx_guard_plan_within: widening,
 *     or sideways as US to UK, whose 4 m the US plan lacks): only from the
 *     USB console (@local 1, as anything that unlocks transmit,
 *     tx_guard_console_ok) and only while Transmit is OFF. Narrowing: from
 *     anywhere, at any time. (tx_guard_choose_region is the owner's, below.)
 * Taken, it is the operator's choice from then on (tx_guard_region_saved
 * is what the caller keeps in the settings). Any task (one word). */
int tx_guard_set_region(int region, int local);
/* Would tx_guard_set_region(@region, @local) be taken now? 0 yes, -1 no;
 * nothing changes. For the screen (SET > Function > TX Band Plan), which
 * offers only what the rules above allow from it (@local 0). */
int tx_guard_region_may(int region, int local);
/* ... and if not, which rule refuses, for the console's answer:
 * TXG_RGN_OK (it would be taken), _NAME (no such plan), _JP (a J radio
 * keeps Japan's), _LINK (a wider plan, and @local is 0: not the USB
 * console), _TX_ON (a wider plan over USB, but Transmit is ON). _LINK
 * comes first: on another link Transmit OFF would not help. */
enum { TXG_RGN_OK, TXG_RGN_NAME, TXG_RGN_JP, TXG_RGN_LINK, TXG_RGN_TX_ON };
int tx_guard_region_why(int region, int local);
/* The owner's own country, chosen on the radio's screen (Bruce, 2026-12-31,
 * #225): the one way a plan gets wider without the USB console. 0 done (or
 * _offer: it would be), -1 refused and nothing changed. Only
 *   - US, Canada, UK or EU;
 *   - on a radio whose destination code is not known (tx_guard_radio_plan
 *     NARROW): any of them; on one whose code is known: those within the
 *     radio's own plan, so a touch that made it narrower can be taken back
 *     (VE3SCP, 2026-12-31), and Canada's on a US radio, as since then: it
 *     is wider by 60 m alone since #299. The region hold let go;
 *   - never on a J radio;
 *   - while Transmit is OFF.
 * The caller (app/menu_ui.c, SET > Function > TX Band Plan, and no other)
 * asks "the country of your licence?" first and takes only a finger on the
 * radio itself, for the question and for the answer (menu_ui_by_hand). */
int tx_guard_region_offer(int region);
int tx_guard_choose_region(int region);
/* The plan the radio's own destination code gives (app/radio_region.c, at
 * start, an E radio): TXG_REGION_US for a code recognised as a US radio's,
 * NARROW for one not recognised (anything not a region: NARROW too). The
 * plan in force unless the operator chose one (the settings, the console,
 * the screen). A J radio ignores it. Any task (one word). */
void tx_guard_set_radio_plan(int region);
int tx_guard_radio_plan(void);
/* The saved choice at start (settings byte 313, tx_region): taken as the
 * operator's choice whatever it is wider than (it was made from the USB
 * console, or narrowed to on the screen); a J radio still keeps Japan's.
 * The byte: 0 no choice (the radio's own plan: every file before plans
 * existed, a reset), 1 Japan (as before), 2 US, 3 UK, 4 EU, 5 narrowest,
 * 6 Canada (an older build takes 6 as no choice);
 * anything else no choice. NOTE: a byte 0 from before (the US plan then)
 * is now "no choice": an E radio gets its code's plan, so an old file
 * never widens anything. */
enum { TXG_SAVED_NONE, TXG_SAVED_JP, TXG_SAVED_US, TXG_SAVED_UK, TXG_SAVED_EU, TXG_SAVED_NARROW, TXG_SAVED_CA };
void tx_guard_load_region(int saved);
/* the byte for @region (TXG_SAVED_*; NONE for no such region), and the
 * region of a byte (-1: no choice) */
int tx_guard_region_saved(int region);
int tx_guard_region_of_saved(int saved);
/* The radio is a Japanese (J) model: Japan's plan from now on, and
 * tx_guard_set_region takes nothing else, until power-off. How an IC-705
 * records E or J is not known yet (Icom's Japanese firmware package is
 * 705J140.dat; where the radio keeps its version is unfound): once it is,
 * the code that reads it calls this at start. Until then a J build sets
 * TX_GUARD_RADIO_JP 1, which makes power-on (and tx_guard_init) a J radio's. */
void tx_guard_set_radio_jp(void);
int tx_guard_radio_jp(void);

/* The region hold: every keying refused (TXG_REGION), whoever keys and
 * wherever, while the radio's region is not known (app/radio_region.c).
 *   TXG_HOLD_NONE   no hold (power-on; tx_guard_init)
 *   TXG_HOLD_WAIT   until the region is known: the app sets it at start,
 *                   and TXG_HOLD_NONE releases it
 *   TXG_HOLD_STUCK  the region could not be told (no answer, or the
 *                   radio's records disagree): until power-off; nothing
 *                   releases it, tx_guard_clear included
 * Anything else asked for is taken as TXG_HOLD_STUCK. Any task (one word). */
enum { TXG_HOLD_NONE, TXG_HOLD_WAIT, TXG_HOLD_STUCK };
void tx_guard_hold(int how);
int tx_guard_held(void);                /* TXG_HOLD_* now */
#ifndef TX_GUARD_RADIO_JP
#define TX_GUARD_RADIO_JP 0
#endif

/* -- the master switch, SET > Function > Transmit (Bruce, 2026-12-16).
 * OFF at power-on (and tx_guard_init), until ShackBox's start has read the
 * settings: then as the operator left it (Bruce, 2026-12-26; it was OFF at
 * every start since 2026-12-22), app/tx_enable.h tx_enable_remember. OFF for
 * every saved byte that is not exactly TXG_SAVED_ON: a settings file from
 * before it (the byte not there reads 0, or 1: older builds wrote 1 while
 * the switch still came up OFF, so 1 is no "remembered ON"), a reset (no
 * file: the defaults, 0), a damaged one. An older build takes only exactly
 * 1 as ON, so TXG_SAVED_ON is OFF there. ON at a start, nothing keys by
 * itself: see tx_guard_operator and tx_guard_ptt.
 * While it is OFF every keying is refused, TXG_TX_OFF, whoever keys and
 * wherever (the PTTs, the console, FT8 and every automatic source),
 * before any other check, with the screen's note saying so; turned OFF
 * during a transmission, the radio task cuts it (radio.c tx_poll), and
 * the console's raw writes to the hardware are refused
 * (tx_guard_raw_ok). The menu only sets it: tx_guard_may_key and the
 * radio task check it, so no feature can go round it. ON, every other
 * safeguard here still holds (the SWR trip, the heartbeat, the band
 * plan, the region hold, the time-out timer, the automatic watchdog).
 * Any task (one word). */
#define TXG_ENABLE_ON 1
int tx_guard_enabled(void);
void tx_guard_set_enabled(int on);
/* the saved byte (settings.h tx_enable) for "left ON": never 1 (above) */
#define TXG_SAVED_ON 0xA7
/* the saved byte as the switch: 1 only for TXG_SAVED_ON, else 0 */
int tx_guard_enabled_of(int saved);
/* May the console write raw values to the transmit hardware ("mw", "dsp
 * dac", "dsp f40", "dsp f24", "dsp w", "tx sub", "tx subcmd")? Only from
 * the USB console (@local 1), and only while Transmit is ON and nothing
 * is keyed: a raw register or DAC write could key the transmitter round
 * every check here, or lift the drive over the cap while keyed. 1 = yes. */
int tx_guard_raw_ok(int local);
/* why not, for the console's answer; 0 when it may */
const char *tx_guard_raw_why(int local);
/* An online update's job changes the card's program files, and may restart
 * the radio (app/upd_run.c, app/update_cmd.c): every key-up refused
 * meanwhile, TXG_CARD_WORK, whatever Transmit says. It does not end one
 * already on: the job looks for that first. 0 at power-on. */
void tx_guard_card_work(int on);
int tx_guard_card_working(void);        /* 1 while the program ends too */
/* This program is ending (drivers/tx_leave.h, its only caller): every
 * key-up refused, TXG_CARD_WORK, one on its way sends nothing (radio.c
 * tx_on) and one that is on is ended (tx_poll). A word of its own: an
 * update's end does not take it back. 0 at power-on. TXG_LEAVE_FOR_GOOD:
 * the radio switches off; nothing takes that back (a restart that fails
 * in another task meanwhile takes back its own only). */
#define TXG_LEAVE_FOR_GOOD 2
void tx_guard_leave(int on);
int tx_guard_leaving(void);

/* 70 cm from 420 MHz: 97.303(m)(1) takes 420-430 MHz away north of Line A
 * (near the Canadian border), so the plan starts at 430 unless this is 1
 * (an operator known to be south of Line A) */
#ifndef TX_GUARD_70CM_FROM_420
#define TX_GUARD_70CM_FROM_420 0
#endif
/* The transmit IF's sideband was checked on V/UHF only (dsp/tx.c: "Not
 * checked on HF"). Until it is, an SSB or digital emission below 30 MHz
 * must fit on BOTH sides of the carrier, so a wrong sideband still stays
 * inside the band. Set 1 once the HF bench test shows USB above the
 * carrier. */
#ifndef TX_GUARD_HF_SIDEBAND_CHECKED
#define TX_GUARD_HF_SIDEBAND_CHECKED 0
#endif
/* 630 m, 472.000-479.000 kHz (Bruce, 2026-12-28; docs/TX_630M.md): SET >
 * Function > 630 m Transmit, OFF unless the operator turned it on by hand
 * past its warning. The radio's filter there is the 160 m one: measured at
 * 0.3 W, the 2nd harmonic is only 10 dB down and the 3rd and 4th 34 to 37,
 * where 47 CFR 97.307(d) asks 43. So: an EXTERNAL 630 m low-pass filter,
 * always. While it is ON:
 *   - the US plan only, not a J radio; the emission wholly inside;
 *   - the operator's own keying, or WSPR (a press each); no other source;
 *   - TX_GUARD_630M_PCT at most there, the only power measured (but for
 *     the bench check, tx_guard_bench630m);
 *   - every other rule as on the other bands (Transmit ON, the latches...).
 * The card apps are never told of it: theirs stays OFF. */
#define TX_GUARD_630M_LO 472000u
#define TX_GUARD_630M_HI 479000u
#define TX_GUARD_630M_PCT 1
#define TXG_630M_SAVED_ON 0x5A          /* settings.m630_on; anything else OFF */
void tx_guard_set_630m(int on);         /* 1 ON, anything else OFF (a transmission there is cut) */
int tx_guard_630m(void);
/* The 630 m bench check (docs/TX_630M.md): the console's "tx bench630m on
 * PCT" raises 630 m's own cap to @pct, 1..100, so that its power and
 * harmonics are measured in steps, into a dummy load. It opens nothing: 630
 * m Transmit must be ON, and every other rule stands. 0 on, -1 refused
 * (nothing changed): not the USB console, Transmit ON, a J radio, no such
 * @pct. tx_guard_bench630m(0, any): off. Never saved. */
int tx_guard_bench630m(int pct, int local);
int tx_guard_bench630m_on(void);        /* its cap, percent; 0 off */
/* tx_guard_ceiling() for a transmission of @mode at @hz: 630 m's own cap too */
int tx_guard_ceiling_at(uint32_t hz, int mode, int digital);

/* 4 m, 70.000-70.500 MHz (Bruce, 2026-12-20; docs/TX_4M.md). Not a US
 * amateur band (US 54-72 MHz is TV channels 2-4): never in the US or the
 * narrowest plan; in the UK's, and in Europe's as a national application
 * (69.9-70.5 MHz, not every country, often a part of it). The stock
 * IC-705 never transmits there on a US radio, its 70 MHz power table is
 * stock's default, not adjusted at the factory, and its transmit filters
 * were not shown to be designed for it. So 4 m transmit is LOCKED in every
 * plan, TXG_BENCH_4M ("4 m: not bench-checked yet"), until this is 1 after
 * the bench check into a dummy load.
 * Even then it is OFF until the operator turns on SET > Function > 4 m
 * Transmit by hand, past its warning (Bruce, 2026-12-28; #138), on a radio
 * whose plan is the UK's or Europe's. The switch holds for the plan it was
 * turned on in: another plan, chosen from any link, does not open 4 m. The
 * card apps are never told of it: theirs stays OFF. */
#ifndef TX_GUARD_4M_CHECKED
#define TX_GUARD_4M_CHECKED 0
#endif
#define TXG_4M_SAVED_UK 0x5A            /* settings.m4_on: ON in the UK plan */
#define TXG_4M_SAVED_EU 0xA5            /* ... in Europe's; anything else OFF */
/* 60 m in Canada's plan (Bruce, 2027-01-02, #299; docs/TX_60M.md). The
 * rule: ISED, RBR-4 Issue 3 (July 2022, the issue in force), Schedule I
 * items 5 to 9 with its footnote C21 (CAN-18), and section 4, read on
 * ised-isde.canada.ca 2027-01-02; checked against ISED's decisions of
 * January 2014 (the 5 MHz channels) and April 2018 (SMSE-007-18, the
 * segment), and RAC's page rac.ca/60metres. A programmer's reading, not
 * legal advice:
 *   - 5351.5-5366.5 kHz, tuned freely, and four channels by their CENTRE:
 *     5332, 5348, 5373, 5405 kHz;
 *   - at most 2.8 kHz wide, in the segment too, the width taken 26 dB down
 *     (section 4). So a channel is its centre +-1.4 kHz;
 *   - only telephony 2K80J3E (SSB), data 2K80J2D, RTTY 60H0J2B and CW
 *     150HA1A. So refused: AM, FM, DSB, every digital voice mode, FreeDV,
 *     pictures (SSTV), Hell, and RTTY here (170 Hz shift, some 250 Hz wide:
 *     over the 60 Hz the rule gives RTTY). Other data modes count as data;
 *   - 100 W PEP ERP: over a dipole, so the antenna counts. This radio's
 *     10 W reaches it only with 10 dB over a dipole, or an amplifier:
 *     nothing is capped here, the operator answers for both;
 *   - secondary: no interference to fixed and mobile, none to complain of.
 *     Not for a Basic certificate alone (Honours, Advanced or 5 w.p.m.), as
 *     every band under 30 MHz: not checked here, on any band.
 * What is counted (the whole of it inside the segment, or one channel):
 *   SSB by the voice path  170..2830 Hz from the dial on its side (MID's
 *           and NAR's -26 dB points are inside: tests/test_ssb_tx.c), and in
 *           the segment from the dial itself: USB 5351.5-5363.67 kHz there
 *           (RAC's page says 5363.7, MID being a little wider than that),
 *           5330.5, 5346.5, 5371.5, 5403.5 (+-70 Hz) for the channels.
 *           SET > TBW WIDE, 4K and 5K are over 2.8 kHz: TXG_60M_WIDE. PSK's
 *           tone goes this way too: app/psk_tx.c keeps it inside there
 *   the digital modes (@digital)  0..2800 Hz, WSPR 0..1700: FT8's tones end
 *           under 2.7 kHz, and the carrier rests on the dial as it stops. A
 *           channel has room for that at one dial only, 100 Hz over RAC's
 *   CW      +-1000 Hz in the segment, as on every band; on a channel the
 *           carrier on its centre, within TX_GUARD_60M_CW_OFF
 * ONE side of the carrier, though TX_GUARD_HF_SIDEBAND_CHECKED is 0: both
 * do not fit a channel. So its bench check says which side goes out, and is
 * this switch's condition.
 * LOCKED, TXG_BENCH_60M, until this is 1 after the bench check into a dummy
 * load: the radio's filter at 5 MHz is the 40 m one, and its 2nd harmonic
 * there, 10.7 MHz, was never measured. No other plan has 60 m. */
#ifndef TX_GUARD_60M_CHECKED
#define TX_GUARD_60M_CHECKED 0
#endif
#define TX_GUARD_60M_CW_OFF 10u         /* Hz */
/* 1: @hz is at 60 m, 5.25-5.45 MHz (where the world's allocations are; no
 * transmit by itself: the plan's bands, above), and the plan in force is
 * Canada's. For SPLIT, the pages' TUNE and the screen */
int tx_guard_plan_60m(uint32_t hz);
/* The 60 m bench check (docs/TX_60M.md), as 4 m's below: the ONE way 60 m
 * keys while it is locked, in any plan but on a J radio, into a dummy load.
 *   tx_guard_bench60m(@pct, @local): the console's "tx bench60m on [PCT]",
 *     1..100, the ceiling on every band while it is on: 0 on, -1 refused
 *     (nothing changed): not the USB console, Transmit ON, a J radio, no
 *     such @pct. 10 W is what 60 m would get, so its harmonics are measured
 *     there too, unlike 4 m's: start at 1.
 *   tx_guard_bench60m(0, any): off (0).
 * Never saved. Only what Canada's rule allows may key, and only from the
 * operator's own sources (an automatic one: TXG_BENCH_60M). */
int tx_guard_bench60m(int pct, int local);
int tx_guard_bench60m_on(void);         /* its ceiling, percent; 0 off */

/* The operator's US licence class (SET > Function > US License Class). It
 * only ever narrows, and only the US plan: 47 CFR 97.301(a)-(e) for ITU
 * Region 2, and 97.307(f)(9), (10) for a Technician (CW only on 80, 40 and
 * 15 m; SSB phone in 28.3-28.5 MHz; CW and data in 28.0-28.3), as read on
 * law.cornell.edu 2026-12-31 (last amended 2026-01-14). A programmer's
 * reading, not legal advice. NONE, the default, checks no class. Not
 * checked: the Technician's 200 W on HF (the radio has 10), and anything
 * with a transverter on, whose band is not known here. Novice, no longer
 * issued, is not offered. Saved as the number itself, settings.us_class. */
enum { TXG_CLASS_NONE, TXG_CLASS_TECH, TXG_CLASS_GENERAL, TXG_CLASS_ADVANCED, TXG_CLASS_EXTRA, TXG_CLASS_N };
void tx_guard_set_class(int c);         /* anything else: NONE */
int tx_guard_class(void);
void tx_guard_set_4m(int saved);        /* one of the two, anything else OFF (a transmission there is cut) */
int tx_guard_4m(void);                  /* 1: ON for the plan in force (it may still be locked: _CHECKED) */
int tx_guard_4m_code(void);             /* what ON is saved as in the plan in force, 0: 4 m is not in it */
#define TX_GUARD_4M_LO 70000000u
#define TX_GUARD_4M_HI 70500000u
/* The 4 m bench check (docs/TX_4M.md): the ONE way 4 m keys while it is
 * locked, in any plan but on a J radio, the radio into a dummy load.
 *   tx_guard_bench4m(1, @local): the console's "tx bench4m on": 0 on, -1
 *     refused (nothing changed): not the USB console (@local 0), Transmit
 *     ON (it must be OFF when the bench is started; it is then turned ON
 *     for the check), a J radio.
 *   tx_guard_bench4m(0, any): off (0), from any link.
 * Never saved: off at power-on and tx_guard_init. While on:
 *   - an emission wholly inside 70.000-70.500 MHz may key, but only from
 *     the operator's own sources (the PTTs, the KEY jack, the console's
 *     "tx on"); an automatic source there: TXG_BENCH_4M;
 *   - the ceiling (tx_guard_ceiling, tx_guard_sweep_ceiling) is at most
 *     TX_GUARD_4M_BENCH_PCT, on every band;
 *   - every other safeguard holds (Transmit, the region hold, the SWR trip
 *     and fold-back, the heartbeat, the time-out timer, PTT Lock).
 * Any task (one word). */
#define TX_GUARD_4M_BENCH_PCT 1
int tx_guard_bench4m(int on, int local);
int tx_guard_bench4m_on(void);
/* 1: @lo..@hi Hz lies wholly inside 70.000-70.500 MHz. An emission that
 * crosses a 4 m edge is outside every plan (TXG_OUT_OF_BAND). The console
 * logs the bench's on and off (remote/dsp_cmd.c); tx_guard notes it on
 * the screen. */
int tx_guard_in_4m(uint32_t lo, uint32_t hi);

/* Where the emission of @mode (radio.h RADIO_*) at @hz lies, Hz from @hz:
 * *lo <= 0 <= *hi. @digital: the digital modes' modulator in a non-DV
 * mode (radio_tx_digital: FT8 as SSB; in FM, FM's width). 0, or -1 for a
 * mode with no transmit. */
int tx_guard_emission(int mode, int digital, uint32_t hz, int32_t *lo, int32_t *hi);
/* the allocation holding all of @lo..@hi Hz in the region's plan: its
 * index there (tx_guard_bands or tx_guard_bands_jp), -1 none */
int tx_guard_band_of(uint32_t lo, uint32_t hi);
/* 1: both in one allocation of the region's plan, or both at 60 m with
 * Canada's (tx_guard_plan_60m: its segment and channels are one band, and
 * other countries' stations are heard beside them). SPLIT's rule */
int tx_guard_same_band(uint32_t a, uint32_t b);
/* TXG_OK if @mode at @hz may transmit as far as the band plan goes, else
 * TXG_OUT_OF_BAND or TXG_NO_MODE */
int tx_guard_freq(uint32_t hz, int mode, int digital);
/* the same for a transmission by @src (TXG_SRC_*): what a key-up, gen_tx's
 * checks before it and radio.c's check while keyed all ask, so the three
 * agree. It differs from tx_guard_freq in one thing (issue #281), the
 * licence class's "is this data?": PSK, Feld Hell, ARDOP and XARA send
 * their data as sound in LSB or USB, which the mode alone takes for voice.
 * So a Technician may send them in 28.0-28.3 MHz, as FT8, the whole
 * emission inside, and gets TXG_CLASS for them in 28.3-28.5, where
 * 97.307(f)(10) has CW and SSB voice only. Not in DSB. Every other source,
 * and -1 (not known): tx_guard_freq's answer. Any task. */
int tx_guard_freq_src(int src, uint32_t hz, int mode, int digital);

/* -- the US plan's segments by emission (47 CFR 97.305(c); issue #266).
 * CW may be sent wherever the operator may transmit (97.305(a)); voice
 * (phone), pictures (image) and RTTY and data only where 97.305(c) names
 * them. So with the US plan, a key-up is refused unless its whole emission
 * (tx_guard_emission: the width the band check counts, on HF both sides of
 * the carrier until TX_GUARD_HF_SIDEBAND_CHECKED) lies inside ONE segment
 * that allows what is sent:
 *   TXG_SEG_VOICE  voice in a segment for RTTY and data ("voice is not
 *                  allowed here: CW or data only"), or across its edge
 *   TXG_SEG_IMAGE  a picture there
 *   TXG_SEG_DATA   RTTY or data in a segment for phone and image, or across
 *                  its edge
 *   TXG_SEG_CW     anything but CW in 50.0-50.1 or 144.0-144.1 MHz, or
 *                  across 50.1 or 144.1
 * The segments (tx_guard.c us_segs) are a programmer's reading of
 * 97.305(c) with 97.301(a)-(e), 97.307(f) and the emission types of
 * 97.3(c), read on ecfr.gov 2027-01-01 (the eCFR's text up to date as of
 * 2026-12-30; 97.305 last amended 2026-01-14, 91 FR 1431). Not legal
 * advice. 160 m to 70 cm; 630 m and anything the table does not hold are
 * not judged (the band plan alone, as before).
 *
 * What is sent is taken from who keys (@src) and how (@mode, @digital),
 * never from the sideband (FT8 is sent in USB):
 *   CW      every keying in CW and CW-R, whoever keys: the KEY jack, the
 *           keyer's memories, the sweep, the tuner's carrier. Never refused
 *           here.
 *   voice   the hand microphone's PTT, a Bluetooth headset's, VOX, the web
 *           page's PTT (it sends the radio's microphone), voice memory
 *           SEND, DTMF (tones with speech, 97.3(c)(5)), the digital voice
 *           modes and FreeDV by those, D-STAR's DV memory and automatic
 *           reply, the hotspot
 *   image   SSTV
 *   data    FT8, FT4, JT65, JT9, WSPR, JS8, RTTY's TX line, PSK, Olivia,
 *           ARDOP, XARA, APRS (the beacons, the digipeater), the packet link and
 *           BBS; and every keying in RTTY mode (its mark)
 *   data or image, either  FSK Hell and Feld Hell (facsimile; 500 Hz or
 *           less is also data below 30 MHz, 97.3(c)(2)(iii)): allowed where
 *           either is
 *   voice and image       a D-STAR picture (voice may go with it)
 * NOT JUDGED, because what goes out cannot be known here (left to the band
 * plan and the class, as before):
 *   - the hand microphone's PTT while SET > Function > MOD Input is USB (in
 *     SSB, AM and FM it sends the PC's sound: speech, or a data program
 *     such as WSJT-X), the PC's PTT by CI-V with it;
 *   - PC TX (TXG_SRC_USBAUDIO), by its key or by CAT;
 *   - the USB console's "tx on" (TXG_SRC_ASKED: the bench's);
 *   - an operator's PTT while the digital modes' modulator has the
 *     transmitter (@digital), TXG_SRC_AUTO and any source not listed.
 * Also not judged: anything with a transverter on (the band on the air is
 * not known here), and any plan but the US one (a J radio too): 97.305 is
 * US law.
 *
 * With a licence class set, tx_guard_freq's class check comes first (a
 * General's voice at 14.200 MHz: TXG_CLASS; at 14.100: TXG_SEG_VOICE; from
 * 14.225: allowed). The Technician's J3E-only rule for 28.3-28.5 MHz
 * (97.307(f)(10)) is the class check's, as it was.
 *
 * It ONLY REFUSES: key_why asks it after tx_guard_freq_src said yes, and
 * nothing it answers lets a key-up through (tests/test_tx_seg.c sweeps it
 * against the rule as it was). Looked at only, no state: any task.
 * TXG_OK, or one of the four. */
int tx_guard_seg_why(int src, uint32_t hz, int mode, int digital);
/* ... and at 60 m, in Canada's plan (or its bench check), the same question
 * of Canada's rule: TXG_60M_MODE for a picture, Hell or RTTY. What cannot be
 * known here is not judged, as above. */
/* 40 m, 7.075-7.100 MHz: phone and image are for stations west of 130
 * degrees West or south of 20 degrees North only (97.305(c), 97.307(f)(11):
 * Alaska, Hawaii, the Pacific and Caribbean insular areas). The radio does
 * not know where it is, so voice and pictures are refused there unless
 * this is 1 (an operator known to be there); RTTY and data are allowed
 * either way. As TX_GUARD_70CM_FROM_420 for Line A. */
#ifndef TX_GUARD_40M_PHONE_7075
#define TX_GUARD_40M_PHONE_7075 0
#endif

/* -- automatic control of a digital station (47 CFR 97.221; Bruce,
 * 2026-12-18): where a station sending RTTY or data may answer by itself
 * (the packet BBS, app/pkt_link.h). 97.221(b) allows it "on the 6 m or
 * shorter wavelength bands" and on nine HF segments (28.120-28.189,
 * 24.925-24.930, 21.090-21.100, 18.105-18.110, 14.0950-14.0995,
 * 14.1005-14.112, 10.140-10.150, 7.100-7.105, 3.585-3.600 MHz); 97.221(c)
 * elsewhere only when answering a station under local or remote control
 * with 500 Hz or less. Bruce's decision: 6 m and up ONLY, the HF segments
 * refused too. On 6 m and up the segments are where 97.305(c) authorizes
 * RTTY and data at all: 6 m 50.1-54.0 MHz, 2 m 144.1-148.0 MHz, 70 cm the
 * whole band (here from 430 MHz, or 420 with TX_GUARD_70CM_FROM_420, as
 * the band plan). Read 2026-12-18 (law.cornell.edu's copy of the eCFR
 * text; amended 72 FR 3082, 77 FR 5412). A programmer's reading, not
 * legal advice.
 * ShackBox's own keep-outs inside those (band plans, not the rule; the
 * ARRL's 6 m, 2 m and 70 cm plans): 50.0-50.3 MHz (CW, SSB, beacons, the
 * DX window), 144.0-144.3 (weak signal, beacons), 144.38-144.40 (APRS,
 * 144.39), 145.8-146.0 and 435-438 (satellites), 432.0-433.0 (weak
 * signal, EME). The whole emission (FM's width, tx_guard_emission) must
 * lie inside one segment and touch no keep-out. FM only (AFSK as FM
 * deviation). Other countries' rules for unattended stations are not
 * modelled: with any plan but the US one (Japan, UK, EU, the narrowest; a
 * J radio) always refused. Attended
 * operation (the operator's own connect) is not held by this: the band
 * plan alone (tx_guard_freq). Any task (constant tables). */
struct tx_guard_seg {
    uint32_t lo, hi;                    /* Hz, both inside */
    const char *name;
};
extern const struct tx_guard_seg tx_guard_auto_segs[];
extern const int tx_guard_n_auto_segs;
extern const struct tx_guard_seg tx_guard_auto_keepout[];
extern const int tx_guard_n_auto_keepout;
enum {
    TXG_AUTO_OK,                        /* allowed */
    TXG_AUTO_BELOW_6M,                  /* under 50 MHz (or not known: 0) */
    TXG_AUTO_MODE,                      /* not FM */
    TXG_AUTO_REGION,                    /* not the US plan (97.221 is US law): Japan, UK, EU, narrowest */
    TXG_AUTO_OUTSIDE,                   /* not inside a 97.221 segment (or the band plan) */
    TXG_AUTO_KEEPOUT,                   /* in ShackBox's keep-outs */
    TXG_AUTO_N
};
/* TXG_AUTO_* for a station at @hz in @mode answering by itself */
int tx_guard_auto_digital(uint32_t hz, int mode);
/* "automatic control allowed (97.221)" and so on; "?" for anything else */
const char *tx_guard_auto_text(int why);

/* -- keying */
/* Who keys. The first five are the operator's own; from TXG_SRC_AUTO on
 * the transmitter is keyed with no one at the PTT (docs/TX_WATCHDOG.md):
 * those are held by the automatic-transmit watchdog below as well. */
enum tx_guard_src {
    TXG_SRC_MIC,                        /* the microphone's PTT */
    TXG_SRC_BT,                         /* a Bluetooth headset's PTT */
    TXG_SRC_ASKED,                      /* the console's "tx on" (radio_tx_ask) */
    TXG_SRC_KEY,                        /* the KEY jack's paddle or key, BK-IN (upstream's keyer, radio.c
                                           radio_key_poll): the operator's own, as the PTTs */
    TXG_SRC_VOX,                        /* VOX (#118): the microphone's speech keys (drivers/vox.c, radio.c
                                           tx_poll): the operator's own, as the mic PTT (below) */
    TXG_SRC_AUTO,                       /* automatic, its kind not said: the strictest */
    TXG_SRC_FT8,                        /* FT8 (app/ft8_tx.c) */
    TXG_SRC_WSPR,                       /* WSPR (app/wspr_tx.c, on gen_tx) */
    TXG_SRC_BEACON,                     /* APRS beacon, SmartBeaconing (not yet) */
    TXG_SRC_DIGI,                       /* APRS digipeater (not yet) */
    TXG_SRC_BBS,                        /* the packet link and BBS (app/pkt_link.c, on gen_tx) */
    TXG_SRC_CW,                         /* CW sent by the program: memory, beacon (not yet) */
    TXG_SRC_WEB,                        /* the web page's PTT (app/web_ptt.c): remote, so held as automatic */
    TXG_SRC_RTTY,                       /* RTTY's TX line (app/rtty_tx.c) */
    TXG_SRC_PSK,                        /* PSK31/63's TX line (app/psk_tx.c) */
    TXG_SRC_HELL,                       /* FSK Hell's TX line (app/hell_tx.c) */
    TXG_SRC_SWEEP,                      /* the antenna sweep's steps (app/sweep_tx.c): inside a sweep only */
    TXG_SRC_SWEEP_ID,                   /* ... its CW ID at the end, once a sweep */
    TXG_SRC_TBEACON,                    /* the timed APRS beacon (app/aprs_timer.h), every 5..60 min */
    TXG_SRC_FT4,                        /* FT4 (app/ft8_tx.c, the FT8 page's FT4) */
    TXG_SRC_SSTV,                       /* SSTV send, one picture a press (app/sstv_tx.c) */
    TXG_SRC_JT65,                       /* JT65 (app/ft8_tx.c, the FT8 page's JT65) */
    TXG_SRC_OLIVIA,                     /* Olivia, one typed line a press (app/olivia_tx.c) */
    TXG_SRC_DVMEM,                      /* D-STAR DV memory sent by the operator's key (app/dv_send.c) */
    TXG_SRC_DVREPLY,                    /* D-STAR automatic reply, only while the operator armed it (app/dv_send.c) */
    TXG_SRC_FELD,                       /* Feld Hell's TX line (app/feld_tx.c, on gen_tx) */
    TXG_SRC_DTMF,                       /* DTMF send (app/dtmf_tx.c, on gen_tx) */
    TXG_SRC_VMEM,                       /* voice memory SEND (app/vmem_send.c, on gen_tx) */
    TXG_SRC_ARDOP,                      /* ARDOP's ARQ frames (app/ardop_tx.c, on gen_tx) */
    TXG_SRC_USBAUDIO,                   /* the PC's sound by USB (app/usb_tx.c, on gen_tx: one touch, one) */
    TXG_SRC_XARA,                       /* XARA's ARQ frames (XARA.BIN, apps/xara/xara_tx.c, on gen_tx) */
    TXG_SRC_HOTSPOT,                    /* the hotspot: a network call relayed on the air (HS_TX_LOCKED, app/hotspot_tx.h) */
    TXG_SRC_JS8,                        /* JS8, a frame a slot of the operator's message (app/js8_tx.c, on gen_tx) */
    TXG_SRC_DVPIC,                      /* a D-STAR picture sent by the operator's key (app/dv_send.c), one a press */
    TXG_SRC_TUNE,                       /* the antenna tuner's carrier (app/tuner_run.c): inside a tune only */
    TXG_SRC_JT9,                        /* JT9, one message a press (JT9.BIN, apps/weak/jt9_tx.c, on gen_tx) */
    TXG_SRC_N
};
/* anything not the operator's own, an unknown number included */
#define TXG_SRC_AUTOMATIC(s) ((s) < TXG_SRC_MIC || (s) > TXG_SRC_VOX)
/* VOX (#118, Bruce 2026-12-23): a person talking into the microphone, so
 * held as the mic PTT: PTT Lock holds it, the automatic watchdog does not,
 * and its key-down limit is the time-out timer's alone. Only in the voice
 * modes: LSB and USB (DSB too), AM, FM, and never a data mode (@digital,
 * radio_tx_digital); elsewhere TXG_VOX_MODE, after Transmit OFF, the
 * region hold, the test FPGA, the receive-only refusals and FreeDV's lock,
 * before PTT Lock and the latches. 1: VOX may key @mode (the VOX key asks
 * before it turns VOX on). drivers/vox.h turns VOX OFF after any cut (the
 * TOT's included) and any refusal, so the room's sound cannot key it again
 * without the operator. Any task (no state). */
int tx_guard_vox_mode(int mode, int digital);
/* Each source's limits (docs/TX_WATCHDOG.md has the table and why):
 * key_s, the longest key-down of one transmission, seconds; 0: the
 * time-out timer alone. A transmission is cut at the lower of this and
 * the TOT (tx_guard_elapse), whoever keyed it; an automatic one cut so
 * may key again after the rest (TX_GUARD_TOT_REST_MS), within its hour and
 * its gap. An unknown source has TXG_SRC_AUTO's (and counts
 * with it).
 * The automatic sources also have, each counted on its own:
 *   per_hour: key-ups in an hour, the hour from the first; then
 *     TXG_BUDGET until it is over. A touch does not reset it.
 *   gap_s: key-up to key-up at least; nearer, TXG_TOO_SOON.
 * Every key-up granted counts; a refusal does not. */
struct tx_guard_rule {
    uint16_t key_s;
    uint8_t per_hour;
    uint16_t gap_s;
};
extern const struct tx_guard_rule tx_guard_rules[TXG_SRC_N];
/* The longest a request may ask (radio.c tx_poll holds radio_tx_ask()'s
 * seconds to it): TX_GUARD_ASK_MAX_S for every source, but WSPR, whose
 * 162 symbols take 110.6 s, gets its own key-down limit (its rule, 120 s),
 * and so does SSTV (a picture up to Martin M1's 115.2 s; its rule, 120 s),
 * JT65 (126 symbols, 46.8 s from 1 s into the minute; its rule), JT9 (85
 * symbols, 48.96 s from there; its rule) and
 * Olivia (a 48-character line in 8/250, about 33 s; its rule). An
 * unknown source: TX_GUARD_ASK_MAX_S. */
#define TX_GUARD_ASK_MAX_S 30
int tx_guard_ask_max(int src);
/* the seconds a request of @src for @sec is keyed for at most: @sec, cut
 * to tx_guard_ask_max (as radio.c cuts it); what to tell the asker */
int tx_guard_ask_s(int src, int sec);
/* the far station answered automatic source @src (FT8's sequencer moved
 * on, a BBS's acknowledgement): its count of key-ups with no reply starts
 * again (tx_guard_auto_used; no limit since 2026-12-29). Any task. */
void tx_guard_auto_reply(int src);
/* What @src's limits have used (read only, for a mode that wants to know
 * which key-up will be its last, as ARDOP's station ID): its key-ups with no reply and
 * its key-ups this hour. An unknown or the operator's own source: 0. */
void tx_guard_auto_used(int src, int *tries, int *hour_n);

/* THE THREE NAMED SESSION EXCEPTIONS to the automatic sources' limits
 * (Bruce, 2026-12-18; int16: these three and no others, each named, each
 * 240 an hour and only inside a session the operator started by a touch;
 * tx_guard_exceptions below, and test_tx_guard auto_limits and
 * named_exceptions check there are exactly these three). Outside its
 * session each source has its rule's 60 an hour, as every
 * automatic source.
 *
 * THE FIRST, ARDOP: ARDOP frames (TXG_SRC_ARDOP) may key up to
 * TX_GUARD_ARDOP_SESSION_PER_HOUR an hour, each still at most its rule's
 * key_s (9 s), ONLY while an ARQ session the operator started by a touch
 * is running. Every other limit (the switch,
 * gap, key-down, the band plan) holds as
 * before.
 * tx_guard_ardop_session(1): the gui task, at the operator's CONNECT:
 * TXG_OK and the session's limit on, only with Transmit ON and the panel
 * touched in the last TX_GUARD_ARDOP_TOUCH_MS (console input is no
 * touch); else why not, nothing changed. (0): the session over (any
 * task), always TXG_OK. It also ends by itself: Transmit OFF, and no
 * ARDOP key-up for TX_GUARD_ARDOP_SESSION_IDLE_MS (a session that was
 * never ended). */
#define TX_GUARD_ARDOP_SESSION_PER_HOUR 240
#define TX_GUARD_ARDOP_TOUCH_MS         3000    /* as gen_tx's GEN_TX_PRESS_MS */
#define TX_GUARD_ARDOP_SESSION_IDLE_MS  600000u /* 10 min: past ARQ's longest timeout */
int tx_guard_ardop_session(int on);
int tx_guard_ardop_in_session(void);

/* THE SECOND, PC TX VIA CAT: PC TX (TXG_SRC_USBAUDIO, app/usb_tx.c) keyed
 * a frame at a time by the PC's CAT PTT (VARA) may key up to
 * TX_GUARD_PCTX_SESSION_PER_HOUR an hour, each still at most its rule's
 * key_s (31 s), ONLY while
 * a CAT session the operator started by a touch (CAT ON on the PC TX page)
 * is running; otherwise its rule's 60 an hour. Every other
 * limit (the switch, the gap, key-down, the band
 * plan, the power cap, the SWR trip) holds as before.
 * tx_guard_pctx_session(1): the gui task, at CAT ON: TXG_OK and the
 * session on, only with Transmit ON and the panel touched in the last
 * TX_GUARD_PCTX_TOUCH_MS; else why not, nothing changed. (0): over (any
 * task: CAT OFF, the page closed, STOP, the USB link gone), always TXG_OK.
 * It also ends by itself: Transmit OFF, and no PC TX key-up for
 * TX_GUARD_PCTX_SESSION_IDLE_MS. */
#define TX_GUARD_PCTX_SESSION_PER_HOUR 240
#define TX_GUARD_PCTX_TOUCH_MS         3000     /* as gen_tx's GEN_TX_PRESS_MS */
#define TX_GUARD_PCTX_SESSION_IDLE_MS  600000u  /* 10 min, as ARDOP's */
int tx_guard_pctx_session(int on);
int tx_guard_pctx_in_session(void);
/* THE THIRD, AND LAST, XARA (XARA.BIN, apps/xara/xara.c): as ARDOP's, its
 * own session (ARDOP's is not XARA's), the same numbers */
#define TX_GUARD_XARA_SESSION_PER_HOUR TX_GUARD_ARDOP_SESSION_PER_HOUR
#define TX_GUARD_XARA_TOUCH_MS         TX_GUARD_ARDOP_TOUCH_MS
#define TX_GUARD_XARA_SESSION_IDLE_MS  TX_GUARD_ARDOP_SESSION_IDLE_MS
int tx_guard_xara_session(int on);
int tx_guard_xara_in_session(void);
/* The three, by name: the source each covers and its numbers */
enum tx_guard_exc { TXG_EXC_ARDOP, TXG_EXC_PCTX, TXG_EXC_XARA, TXG_EXC_N };
struct tx_guard_exception {
    const char *name;                   /* "ARDOP", "PC TX via CAT", "XARA" */
    int src;                            /* TXG_SRC_ARDOP, _USBAUDIO, _XARA */
    uint16_t per_hour;                  /* in its session: 240 */
    uint32_t touch_ms;                  /* its session begun only with a touch this recent */
    uint32_t idle_ms;                   /* its session over with no key-up this long */
};
extern const struct tx_guard_exception tx_guard_exceptions[TXG_EXC_N];
/* the exception @src has (TXG_EXC_*), -1 none */
int tx_guard_exception_of(int src);
/* the key-ups an hour @src may have now: its rule's, or an exception's */
int tx_guard_per_hour(int src);
/* The radio task, before it keys: TXG_OK, or why not (also made the
 * screen's note). TXG_OK also makes @src the next key-up's
 * (tx_guard_keyed), for its key-down limit. */
int tx_guard_may_key(int src, uint32_t hz, int mode, int digital);
/* what tx_guard_may_key(TXG_SRC_MIC, ...) would answer now, only looked at:
 * no note, nothing counted, nothing granted (the screen's TX mark, any
 * task: drivers/radio.c radio_tx_possible). @id: what a PTT would send now,
 * as tx_guard_cp_sends takes it. It keys nothing and allows nothing. One
 * function asks both (tx_guard.c key_why): a rule for a key-up goes there */
int tx_guard_ptt_why(uint32_t hz, int mode, int digital, uint32_t id);
/* tx_guard_may_key's refusals of @src so far (a count, wrapping), and the
 * last one's why into *@why (TXG_OK: none yet). Any task: a page that
 * asked for a transmission learns why the radio task refused it (the
 * KEYER's TX line, app/kmem.h kmem_tx_why). */
unsigned tx_guard_refusals(int src, int *why);
/* the source of the transmission keyed now (as tx_guard_may_key granted
 * it); -1 while not keyed. Any task (the voc task: whose audio a DV
 * transmission carries, app/dv_send.c) */
int tx_guard_keyed_src(void);
/* The radio task, every poll while keyed, once tx_guard_freq_src has said
 * yes: tx_guard_seg_why for the transmission on the air (#283), so the two
 * checks while keyed are the key-up's two. What could not be known at the
 * key-up (MOD Input at USB, the PC's sound) is not judged to its end: its
 * sound stays the one it began with, whatever the setting says since. So a
 * transmission the key-up allowed is never cut here while the plan, the
 * frequency and the mode stay (tests/test_tx_seg.c). TXG_OK, also while
 * nothing is keyed, or one of tx_guard_seg_why's four. */
int tx_guard_keyed_seg(uint32_t hz, int mode, int digital);
/* counts the key-ups: another number, another transmission (who keyed may
 * be the same). Any task */
uint32_t tx_guard_keyups(void);
/* The radio task: @on 1 at key-up, 0 once the transmitter is off again.
 * Each transmission starts unfolded, its counts at 0. */
void tx_guard_keyed(int on);
/* The radio task, every poll: the PTT (mic or Bluetooth) held, 1 or 0 */
void tx_guard_ptt(int held);
/* ... and the same for the KEY jack (a paddle, a straight key), whenever it
 * is read. Both: what is held when it is first told after a start was not
 * pressed since: a PTT stuck, wedged or held during the start is no touch
 * and keys nothing, TXG_HELD_START, until it was let go once. The key has
 * no debounce of its own in radio.c (one would delay the keying), so what
 * is told open must be so TXG_KEY_OPEN_POLLS times in a row to count as let
 * go: one open reading of a noisy or stuck line does not. */
#define TXG_KEY_OPEN_POLLS 5
void tx_guard_key(int held);
/* The latches (high SWR; later ones too) cleared, by a key on the screen
 * or the console: only with the transmitter off and the PTT let go.
 * 0 cleared (or nothing to clear), -1 not now. */
int tx_guard_clear(void);
/* why transmit is latched off now, TXG_OK if it is not */
int tx_guard_latched(void);

/* PTT Lock: off at every power-on (never saved; Bruce 2026-12-19: OFF by
 * default, Transmit OFF remains the master switch). Turned on (SET >
 * Function > PTT Lock, or the console), the microphone's and a Bluetooth
 * headset's PTT, and the KEY jack's paddle with BK-IN on (TXG_SRC_KEY,
 * upstream's keyer), key nothing until it is turned off on the screen. The
 * console may turn it on, not off. Console "tx on" and FT8 are not PTTs
 * and are not held by it. */
int tx_guard_ptt_lock(void);
void tx_guard_set_ptt_lock(int on);

/* Busy Channel Lockout (SET > Function > Busy Lockout, issue #121; OFF
 * by default, saved: settings byte 948, exactly TXG_BCL_SAVED_ON ON). On,
 * a key-up in FM or a digital voice mode is refused, TXG_BUSY ("busy
 * channel"), while the channel is busy: radio.c says so before each
 * key-up (tx_guard_set_busy: FM, the squelch open; DV, a call coming in),
 * on the RECEIVE frequency (for a repeater, its output). Every source,
 * after every other check: it only turns a yes into a no, never a
 * refusal into a yes, never changes another refusal's reason, keys
 * nothing and never cuts a transmission already going (only the key-up
 * asks). With SQL fully open (below its middle) the FM squelch is always
 * open, so every key-up is refused: set SQL to use it. */
#define TXG_BCL_SAVED_ON 0x5A
int tx_guard_bcl_of(uint8_t saved);     /* the saved byte as the setting: 1 only for TXG_BCL_SAVED_ON */
void tx_guard_set_bcl(int on);
int tx_guard_bcl(void);
void tx_guard_set_busy(int busy);
int tx_guard_busy(void);

/* Open705's test FPGA (app/fpga_choice.h): its transmit path is not
 * checked yet for harmonics and spurs against stock's (Open705's
 * docs/fpga/PLAN.md steps 10-13), so while the radio runs on it every
 * keying is refused, TXG_TEST_FPGA, whoever keys, until the operator
 * allows it on the radio itself (SET > Function > TX on Test FPGA, with a
 * confirm). Not saved: refused again at every start, and every time the
 * radio goes onto it. Not a latch: tx_guard_clear leaves it, and no
 * console or network command allows it. Everything else still holds when
 * allowed (the band plan, PTT Lock, the SWR trip, the power ceiling).
 *   tx_guard_test_fpga        the radio runs on it (1) or on stock's (0):
 *                             app/main.c at start, before the radio runs;
 *                             the console's "fpga sharc" / "fpga stock".
 *                             Either way, not allowed (again).
 *   tx_guard_test_fpga_allow  the operator's answer on the screen: 1
 *                             allows (0 done; -1 not on the test FPGA, or
 *                             with the transmitter keyed or the PTT held),
 *                             0 refuses again (0)
 * Any task (bytes).
 *
 * The RELEASE's design (Bruce, 2026-12-26): FPGATEST.BIN as measured on the
 * bench and shipped, known by its size and SHA-256 below, and by nothing
 * else (a name or a version in the file is not looked at). On it nothing is
 * asked: tx_guard refuses as on stock's. The pin is here only; the release
 * tool has the same (tools/release.py, tools/test_fpga_pin.py compares).
 *   tx_guard_release_fpga     the radio has just started on the test FPGA
 *                             (tx_guard_test_fpga(1) before it) from an
 *                             image of @size bytes with this SHA-256: 1 and
 *                             TXG_FPGA_RELEASE if it is the release's, else
 *                             0 and nothing changed: refused, and asked.
 *                             app/main.c and the app kit, for the image
 *                             they loaded (app/fpga_choice.h).
 *   tx_guard_is_release_fpga  only the comparison, nothing set */
/* fixed5: fixed4 with the receive mixer rounded (#229), transmit's source
 * unchanged. Pinned on Bruce's word (2026-12-31) before its transmit was
 * measured; the testers measure it. */
#define TXG_RELEASE_FPGA_SIZE   334962u
#define TXG_RELEASE_FPGA_SHA256 "30cca942ffe9130e79aa16b7bde6c0697637442d9c1a2e61fe381c67b72e20ec"
/* fixed4 (#162, #218), online update 7's: measured, and still the release's,
 * as fixed2 below */
#define TXG_U7_FPGA_SIZE        334140u
#define TXG_U7_FPGA_SHA256      "900e892532ba74b9a223672c534ee7c32782f4cba76d257f147eac1f37d26659"
/* the one before that, fixed2 (up to v1.0.0-rc.3.1): measured and shipped
 * too, and still the release's, for a card whose FPGATEST.BIN an update
 * did not replace */
#define TXG_PREV_FPGA_SIZE      333579u
#define TXG_PREV_FPGA_SHA256    "32ef302512a9a48f152bff6956151a8b2de36223ab05cf54f911d240a879a13a"
int tx_guard_release_fpga_size(uint32_t size);  /* one of the three's size: worth hashing */
int tx_guard_is_release_fpga(uint32_t size, const uint8_t sha256[32]);
int tx_guard_release_fpga(uint32_t size, const uint8_t sha256[32]);
enum { TXG_FPGA_STOCK, TXG_FPGA_REFUSED, TXG_FPGA_ALLOWED, TXG_FPGA_RELEASE };
void tx_guard_test_fpga(int running);
int tx_guard_test_fpga_allow(int yes);
int tx_guard_test_fpga_state(void);     /* TXG_FPGA_* */

/* The receive-only mode: ISB, chosen inside LSB and USB
 * (drivers/ssb_rx.h, docs/DSB_ISB.md), transmits nothing while it is
 * locked (ISB_TX_BENCHED 0); unlocked it has DSB's rules below. While
 * this is set every keying in LSB and USB is refused, TXG_RX_ONLY, whoever
 * keys (the PTTs, the console, FT8 and every automatic source), after
 * Transmit OFF, the region hold and the test FPGA; the other modes as
 * before. The radio task cuts a transmission in LSB or USB once it is set
 * (radio.c tx_poll).
 *   tx_guard_set_rx_only  ssb_rx.c only: 1 before ISB is chosen, 0 after
 *                         SSB or DSB is. 0 at power-on and tx_guard_init
 *                         (not saved: SSB at every start)
 *   tx_guard_rx_only      it is set
 *   tx_guard_rx_only_mode it refuses @mode (RADIO_*): set, LSB or USB
 * DSB, chosen the same way, transmits DSB-SC (#115; the SHARC's tx.c in
 * DSB's code: the TBW's passband both sides of a suppressed carrier, at
 * SSB's PEP). While it is chosen, LSB and USB's emission is counted both
 * sides of the carrier, -SSB_W..+SSB_W (3 kHz), on every band
 * (tx_guard_emission), so a carrier within 3 kHz of a band edge is
 * refused; and the data modes (@digital) are refused in LSB and USB,
 * TXG_DSB_DATA (voice only: FT8, WSPR and the rest go in SSB), after
 * TXG_RX_ONLY and before the latches. DSB is voice: in the US plan its
 * whole emission, both sidebands, inside a phone segment (tx_guard_seg_why).
 *   tx_guard_set_dsb      ssb_rx.c only: 1 before DSB is chosen, 0 after
 *                         SSB or ISB is. 0 at power-on and tx_guard_init
 *   tx_guard_dsb          it is set
 *   tx_guard_dsb_mode     it applies to @mode: set, LSB or USB
 * Any task (a byte). */
void tx_guard_set_rx_only(int on);
int tx_guard_rx_only(void);
int tx_guard_rx_only_mode(int mode);
void tx_guard_set_dsb(int on);
/* Wide SSB (#165): the microphone's SSB up to @hz (4000 or 5000; 0, or
 * anything else, not wide). Its emission is then counted 500 Hz past
 * that (dsp/tx.c is 60 dB down there, tests/test_ssb_tx.c), so the
 * whole of it stays in the band. DSB, FreeDV and the data modes are
 * never sent wide and count as before. radio.c's filter_words only.
 * While a transmission is on it may only grow. 0 at power-on. */
void tx_guard_set_ssb_wide(int hz);
int tx_guard_ssb_wide(void);
/* SSB's TX bandwidth in force, its edges in the audio, Hz (the TBW:
 * passband.h passband_tbw_edges); 60 m alone asks. radio.c's filter_words
 * only, as above: while a transmission is on one too wide is taken, one
 * that fits waits. Not told yet (power-on): as too wide, refused there */
void tx_guard_set_ssb_edges(int lo, int hi);
int tx_guard_dsb(void);
int tx_guard_dsb_mode(int mode);

/* Receive-only pages (MENU > LISTEN > POCSAG, AIS; SET > DV Modes >
 * dPMR): while one has the receiver, every keying is refused,
 * TXG_RX_PAGE, in every mode, whoever keys (the PTTs, the console, FT8
 * and every automatic source), after Transmit OFF, the region hold, the
 * test FPGA and DSB/ISB. The radio task cuts a transmission once it is
 * set (radio.c tx_poll).
 *   tx_guard_set_rx_page  app/voc_cmd.c voc_link_listen (in a card app
 *                         apps/kit/kit_disc.c, kit_listen.c) only: 1 before a
 *                         page's discriminator listener is set, 0 after
 *                         it is let go (the page: before it tunes the
 *                         radio, after it has put it back). 0 at
 *                         power-on and tx_guard_init (not saved)
 *   tx_guard_rx_page      it is set
 * Any task (a byte). */
void tx_guard_set_rx_page(int on);
int tx_guard_rx_page(void);

/* A code plug channel (MENU > DV > CODE PLUG, app/cp_tune.h,
 * docs/CODEPLUG.md "On a channel and off it"). The radio is on ONE channel
 * or on the operator's own VFO. On a channel, and only while the radio is
 * on its frequency as shown (radio.c set_at; RIT does not move that), a
 * key-up, whoever keys, goes out as the channel says or is refused, after
 * Transmit OFF, the region hold, the test FPGA, DSB/ISB and the
 * receive-only pages:
 *   - TXG_CP_WAIT: a channel being set (from tx_guard_cp_pick until the
 *     radio is on it; or, the request refused or overtaken by another,
 *     until what the pick had set is put back, tx_guard_cp_back), one to
 *     come back to after a start (until picked, or tx_guard_cp_drop), or
 *     one being left: the radio is on another frequency already and the
 *     operator's own settings are not back yet (tx_guard_cp_left). So no
 *     key-up ever has one's frequency with the other's settings;
 *   - TXG_CP_RX_ONLY: the channel is receive only (TX off in the file, or
 *     a part of it the radio cannot send), whatever is changed on it;
 *   - TXG_CP_NOT: it would transmit anywhere but on the channel's TX
 *     frequency (or on its RX, SIMPLEX chosen by hand: talk around), in
 *     another mode, or in FM or a DV mode send anything but what the
 *     channel says (tx_guard_cp_sends): tone or DCS code and width, DV
 *     codes and destination, D-STAR's UR, RPT1 and RPT2. What the operator
 *     changes by hand on the channel is the channel's from then on, until
 *     the next pick (tx_guard_cp_hand).
 * Then, after every other check, the channel's TRANSMIT RULE, beside Busy
 * Lockout above and with the same news of the receiver (radio.c,
 * chan_busy.h): it only turns a yes into a no, and only the key-up asks,
 * so it never cuts a transmission already going:
 *   TXG_CP_ALWAYS   nothing asked
 *   TXG_CP_FREE     refused while there is a signal (TXG_BUSY), and while
 *                   the radio cannot tell (TXG_CP_TELL)
 *   TXG_CP_CC_FREE  DMR: refused while the channel's color code is heard
 *                   (TXG_CP_CC), and while the radio cannot tell; in any
 *                   other mode (changed by hand) as TXG_CP_FREE
 * Away from a channel none of this holds, back on its frequency by the
 * dial neither: the operator's own VFO, under every other rule here.
 *   tx_guard_cp_pick    app/cp_tune.c only: every key-up refused from here,
 *                       before anything is set
 *   tx_guard_cp_channel app/cp_tune.c only: the channel it sets
 *   tx_guard_cp_asked   app/cp_tune.c only: its request made
 *                       (radio_request), with radio_want_seq, both under
 *                       one critical section
 *   tx_guard_cp_failed, tx_guard_cp_back
 *                       app/cp_tune.c only: the pick's request not carried
 *                       out; all put back: on the channel before it if the
 *                       radio is still there, else on the VFO
 *   tx_guard_cp_drop    app/cp_tune.c only: a pick not asked yet given up
 *   tx_guard_cp_fail    app/cp_tune.c only: one given up with a channel's
 *                       settings in: refused still, as a pick not carried
 *                       out, until they are put back
 *   tx_guard_cp_put     an app's start (app/cp_kit.c): on @c, once the
 *                       radio is there
 *   tx_guard_cp_leave   app/cp_tune.c only: the VFO's settings are coming
 *                       back before the request that leaves (a page that
 *                       sets a route of its own with it)
 *   tx_guard_cp_away    the radio has left the channel, its settings not:
 *                       radio.c asks radio_cp_leave for them
 *   tx_guard_cp_left    app/cp_tune.c, app/cp_kit.c, in radio_cp_leave:
 *                       they are back: on the VFO, or with a pick under way
 *                       still refused, but off that channel for good. Never
 *                       while the channel's settings are in
 *   tx_guard_cp_back_mode  the mode for a request to @hz that names none:
 *                       the VFO's own when it leaves the channel, the
 *                       channel's when it is a pick's frequency and the
 *                       pick not carried out yet, else @mode
 *   tx_guard_set_dial   drivers/radio.c set_at only: where the radio now
 *                       is, as shown
 *   tx_guard_cp_sends   drivers/radio.c only, before a key-up is asked:
 *                       what it would send (FM: drivers/tone_sql.h
 *                       tone_tx_id; DV: app/cp_tune.h cp_tune_sends; 0 not
 *                       known: refused in FM and the DV modes, a card
 *                       app's DV key-up too)
 *   tx_guard_cp_hand    drivers/radio.c only: changed by hand on the
 *                       channel: @mode, what a key-up sends now (@id), and
 *                       the color code a DMR one sends (@cc, -1 not known:
 *                       then COLOR CODE FREE refuses). Nothing where a page's
 *                       leaving was refused: the VFO's settings are in
 *   tx_guard_cp_around  drivers/duplex.c only: SIMPLEX chosen by hand
 *                       (not the VFO's, back in on a channel by
 *                       tx_guard_cp_leave and the radio not gone)
 *   tx_guard_cp_named   drivers/radio.c radio_poll only: @mode asked by
 *                       name for @hz (@done its radio_want_seq). 1: a pick
 *                       of @hz was not carried out yet: that channel, @mode
 *                       chosen by hand on it (tx_guard_cp_hand must follow)
 *   tx_guard_cp_tuned   drivers/radio.c radio_poll only: a request
 *                       carried out or refused (its radio_want_seq), the
 *                       radio in @mode: a pick is carried out only on the
 *                       channel's frequency and in its mode. One coming
 *                       back to a channel (@home) with its mode refused
 *                       there: on it, but receive only (never the VFO on a
 *                       frequency he did not tune to)
 *   tx_guard_cp_at      on a channel, and @hz is its frequency: *@c it
 *   tx_guard_cp_on      on a channel now (the screen): *@c it
 *   tx_guard_cp_vfo     on the operator's own VFO, nothing under way: what
 *                       is set is his to save
 *   tx_guard_cp_settled on either, and the settings in are that one's (not
 *                       while one is set or left, or its leaving refused)
 *   tx_guard_cp_waiting a pick under way, or a channel to come back to
 *   tx_guard_cp_why     a key-up from where the radio is, transmitting on
 *                       @tx_hz: TXG_OK or why not (radio.c tx_poll cuts on
 *                       it; not the transmit rule)
 *   tx_guard_set_air    drivers/radio.c: what the receiver knows of the
 *                       frequency, and of the channel's color code there
 * All 0 at power-on and tx_guard_init: the VFO. Any task. */
#define TXG_CP_ID_NONE 1u               /* tx_guard_cp_sends: it cannot be sent (dv_tx.h DV_TX_ID_NONE) */
#define TXG_CP_CC_NONE 0xFFu
enum { TXG_CP_ALWAYS, TXG_CP_FREE, TXG_CP_CC_FREE };    /* shackbox_codeplug.h SBX_CP_RULE_* */
struct tx_guard_cp_ch {
    uint32_t hz, tx_hz;                 /* the channel's; hz 0: none */
    uint32_t id;                        /* what it sends (tone_tx_id, dv_tx_id, dr_id); 0 SSB, CW, AM */
    uint8_t mode;                       /* its mode, RADIO_* */
    uint8_t rx_only;
    uint8_t rule;                       /* TXG_CP_ALWAYS.. */
    uint8_t cc;                         /* the color code a DMR key-up sends; TXG_CP_CC_NONE not known */
    uint8_t back;                       /* the VFO's own mode, RADIO_* + 1; 0 none */
    uint8_t home;                       /* a pick that comes back to it: the radio was brought to @hz for it */
};
void tx_guard_cp_pick(void);
void tx_guard_cp_channel(const struct tx_guard_cp_ch *c);
void tx_guard_cp_asked(unsigned seq);
int tx_guard_cp_failed(void);
void tx_guard_cp_back(void);
void tx_guard_cp_drop(void);
void tx_guard_cp_fail(void);
void tx_guard_cp_put(const struct tx_guard_cp_ch *c);
void tx_guard_cp_leave(void);
int tx_guard_cp_away(void);
void tx_guard_cp_left(void);
int tx_guard_cp_back_mode(uint32_t hz, int mode);
void tx_guard_set_dial(uint32_t shown);
void tx_guard_cp_sends(uint32_t id);
void tx_guard_cp_hand(int mode, uint32_t id, int cc);
void tx_guard_cp_around(int on);
int tx_guard_cp_named(uint32_t hz, int mode, unsigned done);
void tx_guard_cp_tuned(unsigned done, int mode);
int tx_guard_cp_at(uint32_t hz, struct tx_guard_cp_ch *c);
int tx_guard_cp_on(struct tx_guard_cp_ch *c);
int tx_guard_cp_vfo(void);
int tx_guard_cp_settled(void);
int tx_guard_cp_waiting(void);
int tx_guard_cp_why(uint32_t tx_hz, int mode, int digital);
enum { TXG_AIR_UNKNOWN, TXG_AIR_FREE, TXG_AIR_BUSY };
void tx_guard_set_air(int carrier, int cc);

/* FreeDV transmit (RADIO_FDV), bench-locked: while locked every keying in
 * FreeDV is refused, TXG_LOCKED, whoever keys (the PTTs, the console,
 * every automatic source), after Transmit OFF, the region hold, the test
 * FPGA and the receive-only refusals; the other modes as before. The
 * radio task cuts a transmission in FreeDV once it is locked (radio.c
 * tx_poll). Locked while app/gen_tx.h GEN_TX_BENCH_FDV is 0 and the
 * console has not unlocked it:
 *   tx_guard_set_fdv_open  app/gen_tx.c gen_tx_unlock(GEN_TX_FDV) only
 *                          (USB console to open, anywhere to close). 0
 *                          at power-on and tx_guard_init (not saved)
 *   tx_guard_fdv_locked    it is locked
 * Any task (a byte). */
void tx_guard_set_fdv_open(int on);
/* The hotspot's FM OUT (app/hs_fm_out.h): its transmission in plain FM is let
 * through, and stays on, only while this is on; radio.c also wants the sound
 * line to be the ARM's. Set by app/hotspot.c alone, for one call at a time,
 * and only with FM OUT's bench lock open; 0 at the start */
void tx_guard_set_hotspot_fm(int on);
int tx_guard_hotspot_fm(void);
int tx_guard_fdv_locked(void);

/* The transmit owner's heartbeat. The radio task beats at every poll
 * (radio.c tx_poll, about every 10 ms, and inside tx_on); the watchdog's
 * interrupt (rtos/watchdog.c, every 0.1 s, never masked) calls
 * tx_guard_watch(), which answers 1 when the transmitter is keyed and no
 * beat came for TX_GUARD_WATCH_TICKS calls in a row: the caller forces
 * the transmitter off (radio_tx_force_off) and TXG_FAULT is latched. */
/* The time-out timer, as stock's (TX_SAFETY.md 1.8): a transmission
 * that lasts tx_guard_tot_min() minutes is stopped, and keying stays
 * refused (TXG_TIME_OUT) until the PTT is let go (for a second, below). 1..30 minutes, 3 by
 * default; SET > Function > Time-Out Timer keeps it in the settings.
 * Console "tx on" (30 s) and FT8 (14 s) have shorter limits of their
 * own, and tx_guard_rules[] holds every source to its own limit here
 * too. */
#define TX_GUARD_TOT_DEFAULT 3
#define TX_GUARD_TOT_MAX     30
int tx_guard_tot_min(void);
/* @min 1..30 (0: the default; above 30: 30) */
void tx_guard_set_tot(int min);
/* the saved byte as the minutes: 1..30 as it is, anything else (0: every
 * older file, a reset; a damaged byte) the default. It is never off */
int tx_guard_tot_of(int saved);
/* A PTT that flaps (a worn cable, a bounce) must not start the timer again
 * and again: a PTT's key-up (mic, Bluetooth) goes on counting where the
 * PTT's last one stopped until the transmitter has been off for
 * TX_GUARD_TOT_REST_MS at a time. Another source (VOX, the key, an automatic
 * one) keyed between neither starts it again nor adds its own time; its own
 * timer starts at 0. And once the timer has stopped one, the
 * PTT must stay let go for as long before anything keys. The time is
 * tx_guard_clock's (every poll). */
#define TX_GUARD_TOT_REST_MS 1000
/* The radio task, every poll while keyed: @ms since the last call. TXG_OK,
 * or TXG_TIME_OUT once the time is up (and from then on while keyed). */
int tx_guard_elapse(uint32_t ms);
/* Voice with a picture (TXG_SRC_DVPIC, app/dv_send.h): the PTT pressed
 * while one goes out (radio.c, each poll: @on). Taken only while such a
 * one is keyed and the PTT is held, not since the start and not under PTT
 * Lock. A person holds it then, as for any voice: while it is held the
 * picture's own key_s does not end it, but TX_GUARD_PIC_TALK_S from the
 * key-up does (the TOT too, whichever is sooner); let go after key_s, it
 * has TX_GUARD_PIC_TAIL_MS to end. No other source's limits change; the
 * time counts as the PTT's own too. */
#define TX_GUARD_PIC_TALK_S  180
#define TX_GUARD_PIC_TAIL_MS 2500
void tx_guard_talk(int on);
int tx_guard_talking(void);             /* any task */
/* any task: ms the transmission under way may still last, as things are;
 * 0 none is, or its time is up */
uint32_t tx_guard_left_ms(void);

#define TX_GUARD_WATCH_TICKS 3          /* off 0.3 .. 0.4 s after the last beat */
void tx_guard_beat(void);
int tx_guard_watch(void);

/* the screen's AUTO TUNE, XFC, VOX: always TXG_LOCKED until they exist and
 * are bench-checked (the note is made); @what names it */
int tx_guard_feature(const char *what);

/* -- the automatic-transmit watchdog (docs/TX_WATCHDOG.md): the operator
 * stays the control operator by Transmit, STOP and the limits below.
 * NO TOUCH IS EVER ASKED FOR TO KEEP TRANSMITTING, nor after a start (Bruce,
 * 2026-12-29: no other radio does). Taken out then: the first touch since
 * the start, Auto TX minutes, the tries with no reply and the stop after an
 * automatic one ran past its limit. What holds an
 * automatic source: its key-down limit, its key-ups an hour, its gap,
 * Transmit, the band plan, the
 * SWR trip, heat, supply and the TOT. What a start does: every automatic
 * source is off and must be started again, and a PTT or key held since the
 * start keys nothing (TXG_HELD_START). A mode is still armed by the press
 * that starts it (tx_guard_touched_within). A touch: a key, the screen, a
 * dial (main.c, the panel's own input, not the console's) or a press of the
 * PTT (tx_guard_ptt). */
/* While the packet BBS's AUTO is ON (pkt_link.c says so each poll; off at
 * tx_guard_init, so at every start), TXG_SRC_BBS answering inside the 97.221
 * segments on 6 m and up in FM (tx_guard_auto_digital) has
 * TX_GUARD_BBS_AUTO_PER_HOUR key-ups an hour in place of its rule's 30
 * (Bruce, 2026-12-28: a game's move or a mail command is a key-up or more).
 * One count for both: past 30 under AUTO, the operator's own connection waits
 * for the hour's end. AUTO's keyed seconds an hour (app/pkt_auto.h) hold
 * the time on the air as before. */
#define TX_GUARD_BBS_AUTO_PER_HOUR 120
void tx_guard_bbs_auto(int on);
int tx_guard_bbs_auto_on(void);
/* The unattended hotspot (Bruce, 2026-12-18): while on (exactly 1; the
 * hotspot task says so each tick, only with its bench lock open and RF TX
 * on: app/hs_air.h; off at tx_guard_init, so at every start),
 * it is said on its page. It changes no check: Transmit OFF, the region hold,
 * 60 an hour, 2 min a call, the band plan and the TOT
 * hold the hotspot either way. */
void tx_guard_hotspot_unattended(int on);
int tx_guard_hotspot_unattended_on(void);
/* a touch, from any task: a hand on the radio since the start. Never for
 * the console's or the network's input, nor for a key or the screen held
 * since the start (drivers/input.h from_start) */
void tx_guard_operator(void);
/* 1 once there was a touch since the start */
int tx_guard_hand(void);
/* the touches counted so far (tx_guard_operator's, a PTT press's), from
 * any task: a change says the operator touched the radio (web_ptt.h: the
 * web PTT stopped by the radio's own PTT or any key). Wraps. */
uint32_t tx_guard_touches(void);
/* The radio task, every poll: @ms since its last call (keyed or not) */
void tx_guard_clock(uint32_t ms);
/* ms since the last touch, as last taken (for the console); 0xFFFFFFFF with
 * none since the start */
uint32_t tx_guard_idle_ms(void);
/* 1: the panel was touched in the last @ms, a touch not yet taken by the
 * radio task's clock included (gen_tx.c: a mode armed only by a hand on
 * the radio, just now). Any task. */
int tx_guard_touched_within(uint32_t ms);

/* -- power. Nothing here measures watts well enough to control them (Po
 * is a meter made from FORL with the radio's own calibration), so the
 * ceiling is a point on the radio's calibrated drive table instead: the
 * table (radio.c CAL_POWER) holds the drive DAC values for RF POWER MIN,
 * 1, 5, 10, 25, 50 and 100 % and TUNE, each set at the factory to a
 * measured Po of 0.1 W .. 10 W (service manual 5-4). The ceiling is the
 * drive at TX_GUARD_POWER_MAX_PCT % on that table: 100 % is the point
 * adjusted to 10 W, the radio's full power (Bruce, 2026-12-24: full power
 * for the v0.6.0 release, "it is 10 watts and the radio is able to handle
 * it"; the cap was the 10 % point, 1 W, until then). The drive DAC is not
 * linear in power, so a lower point (TXCAP=10, 25 or 50, src/Makefile, for
 * bench builds) is NOT that share of the 100 % DAC value. Every drive
 * asked for, from RF POWER or by hand, is held at or under it. */
#ifndef TX_GUARD_POWER_MAX_PCT
#define TX_GUARD_POWER_MAX_PCT 100
#endif
#if TX_GUARD_POWER_MAX_PCT != 10 && TX_GUARD_POWER_MAX_PCT != 25 && \
    TX_GUARD_POWER_MAX_PCT != 50 && TX_GUARD_POWER_MAX_PCT != 100
#error "TX_GUARD_POWER_MAX_PCT: a drive-table point (10, 25, 50 or 100) only"
#endif
/* The operator's own ceiling, SET > Function > Max TX Power (Bruce,
 * 2026-12-16): percent of RF POWER, 1..100, TX_GUARD_MAX_POWER_DEFAULT
 * (100 %; Bruce, 2026-12-24, 1 % until then) at power-on and for a saved
 * byte of 0 (a file from before it, a reset) or out of range; a saved
 * 1..100 is kept. The ceiling every drive is held to is the lower of it
 * and the build's TX_GUARD_POWER_MAX_PCT (tx_guard_ceiling): no knob,
 * console word or feature goes above either. Transmit itself is still
 * OFF at every power-on. */
#define TX_GUARD_MAX_POWER_DEFAULT 100
int tx_guard_max_power(void);
/* @pct 1..100: 0 done; anything else -1, nothing changed */
int tx_guard_set_max_power(int pct);
/* the saved byte as the setting: 1..100 as it is, anything else
 * TX_GUARD_MAX_POWER_DEFAULT */
int tx_guard_max_power_of(int saved);
/* the ceiling in force, percent: the lower of the two above; and, unless
 * the radio is on external DC, the battery's (tx_guard_supply_feed below) */
int tx_guard_ceiling(void);
/* A transverter in the antenna line (app/xvert_run.c; #158). HOLD: nothing
 * transmits, whoever keys. ON: only with the whole emission inside
 * @min..@max (the radio's own frequency), and no power over @pct, in every
 * ceiling (an antenna sweep's too). ON with limits or a power that make no
 * sense is HOLD. tx_guard_freq says it, so the key-up, a page's start and
 * the check while on the air all have it. @saved (settings.xvert_on): it
 * was on when the program ended (a restart, a card app): HOLD, since the
 * transverter is still connected, until the page has it again or OFF. */
enum { TXG_XV_NONE, TXG_XV_HOLD, TXG_XV_ON };
#define TXG_XV_SAVED_ON 0x5A
void tx_guard_xvert(int how, uint32_t min, uint32_t max, int pct);
void tx_guard_load_xvert(int saved);
int tx_guard_xvert_how(void);
/* The SAT page's uplink (apps/kit/kit_uplink.c; #27, docs/SAT_UPLINK.md).
 * HOLD: nothing transmits, whoever keys (the page open: a satellite's
 * downlink is on the dial). ON: only with the whole emission inside
 * @min..@max, and no power over @pct. ON lasts TX_GUARD_SAT_MS: the page's
 * task says it again four times a second, and if it stops, HOLD (a
 * transmission on is cut). ON that makes no sense is HOLD. NONE: as
 * without the page. NONE at power-on and tx_guard_init. */
enum { TXG_SAT_NONE, TXG_SAT_HOLD, TXG_SAT_ON };
#define TX_GUARD_SAT_MS 2000
void tx_guard_sat(int how, uint32_t min, uint32_t max, int pct);
int tx_guard_sat_how(void);
/* 1: @hz, a satellite's uplink, lies in the amateur-satellite segments the
 * band plans give on 2 m and 70 cm: 145.800-146.000, 435.000-438.000 MHz */
int tx_guard_sat_segment(uint32_t hz);
/* The hotspot's own ceiling, DV GW > SETUP > LINKS > TX POWER (Bruce,
 * 2026-12-26: "the hotspot should be 1% power", "we should be able to
 * adjust the level but start at 1%"): a call relayed for a network
 * (TXG_SRC_HOTSPOT) is never keyed above it, whatever Max TX Power, RF
 * POWER or a drive by hand say, and never above Max TX Power either. From
 * the key-up to the unkey: a PTT pressed meanwhile does not lift it.
 * TX_GUARD_HOTSPOT_PCT at power-on, for a saved 0 and for any bad byte. */
#define TX_GUARD_HOTSPOT_PCT 1
int tx_guard_hotspot_power(void);
/* @pct 1..100: 0 done; anything else -1, nothing changed */
int tx_guard_set_hotspot_power(int pct);
/* the saved byte as the setting: 1..100 as it is, anything else 1 */
static inline int tx_guard_hotspot_power_of(int saved)
{
    return saved >= 1 && saved <= 100 ? saved : TX_GUARD_HOTSPOT_PCT;
}
/* the ceiling of the transmission now, percent: tx_guard_ceiling(), and
 * the hotspot's while it is the one keyed. The drive is held to this one;
 * the knobs and the pages show the other, which no call changes */
int tx_guard_ceiling_now(void);
/* by hand ("tx bias", expert): at most this above the radio's own bias */
#define TX_GUARD_BIAS_MARGIN 0x10
/* RF POWER @pct held to 0..tx_guard_ceiling() */
int tx_guard_power(int pct);
/* the drive for @pct % on a group's table @t (8 points: MIN 1 5 10 25 50
 * 100 TUNE), straight lines between the points, MIN for 0 % (no ceiling) */
uint8_t tx_guard_drive_of(const uint8_t *t, int pct);
/* the drive to aim at: @by_hand (0..FF; -1 none) or @pct through @t,
 * never above the ceiling's (tx_guard_ceiling_now) drive on @t; MIN while folded back (SWR);
 * 0 with no table (@t 0) */
uint8_t tx_guard_drive_target(const uint8_t *t, int pct, int by_hand);
/* the drive DAC from @now toward @target, TX_GUARD_SLEW_UP steps a call
 * (a poll, about 10 ms: full power in 0.3 to 0.4 s; one step a poll took
 * 1.5 to 1.8 s at every key-up, measured 2026-12-25), never past it; down
 * at once (less power is never the danger) */
#define TX_GUARD_SLEW_UP 5
uint8_t tx_guard_slew(uint8_t now, uint8_t target);
/* the same, but one step a call when @slow */
uint8_t tx_guard_climb(uint8_t now, uint8_t target, int slow);
/* The SWR's |G| x 1023 (@gamma, -1 no calibration), 1023 when the
 * reflected power's reading @refl is at the end of its scale (10 bits):
 * the true one is higher and not known, so it counts as over 5:1. On
 * 70 cm (REFL 795 at 2:1 and FORL 703, Bruce's radio) a full power key-up
 * into an open would else work out as 2.3:1. A 2:1 antenna at 10 W reads
 * about 925 there (805 on HF, 942 on 70 MHz), so only the very end counts. */
#define TX_GUARD_REFL_FULL 1020
int tx_guard_gamma_refl(int gamma, int refl);
/* The PA's protection, the drive's part (radio.c tx_protect, every poll
 * while transmitting; its limits are above it there): the drive it allows
 * from @now toward @target, by the reflected power @refl_mw (-1: no Po
 * table, then |G| @gamma, 0..1023; @gamma -1: no SWR calibration, the
 * current alone), the PA's current @ma and FORL @forl. It cuts back at
 * once, and climbs TX_GUARD_SLEW_UP steps only while the transmitter puts
 * out power it can judge (FORL over TX_GUARD_FORL_MIN) and nothing has
 * lowered the drive in this transmission, else one step: with no RF yet
 * (SSB before the first word, CW's gaps) nothing has been seen of the
 * antenna. @p: zeroed at each key-up. */
#define TXG_PROTECT_REFL_MW  1000       /* reflected power: fold back over this */
#define TXG_PROTECT_HARD_MW  2000       /* ... over this, the drive halved at once */
#define TXG_PROTECT_BACK_MW  700        /* ... and back up under this */
#define TXG_PROTECT_FOLD_G   438        /* no Po table: |G| x 1023 at SWR 2.5 */
#define TXG_PROTECT_BACK_G   341        /* ... and SWR 2.0 */
#define TXG_PROTECT_FOLD_MA  2600
enum { TXG_PROTECT_OK, TXG_PROTECT_SWR, TXG_PROTECT_CURRENT };
struct tx_guard_protect {
    uint8_t lowered;                    /* the drive went down in this transmission */
    uint8_t why;                        /* this pass: TXG_PROTECT_* */
};
uint8_t tx_guard_protect(struct tx_guard_protect *p, uint8_t now, uint8_t target, int gamma, int refl_mw, int ma,
                         int forl);
/* the PA bias to use: the radio's @cal, or @by_hand (0..FF; -1 none) held
 * to cal + TX_GUARD_BIAS_MARGIN; 0 when cal is 0 (no PA on that group) */
uint8_t tx_guard_bias(uint8_t cal, int by_hand);
/* Expert mode: the console's raw "tx drive" and "tx bias" are taken only
 * while it is on. Set only from the local (USB) console, never saved, off
 * at power-on. @local: the command came from USB. 0 done, -1 refused. */
int tx_guard_set_expert(int on, int local);

/* May a console "tx" or "ft8" word run on this link? Anything that keys the
 * transmitter, unlocks a transmit mode or writes raw values to the sub-CPU
 * ("on", "unlock", "sub", "subcmd", "flash", "drive", "bias", "level",
 * "power", "ref", "bench4m", "temp") needs the USB console (local = 1): nobody on Wi-Fi or
 * Bluetooth can key the radio through the console. Stopping and reading
 * ("off", "lock", "guard", "st", "clear", ...) work from any link. 1 = yes.
 * The one way to key from Wi-Fi is the web page's PTT (app/web_ptt.h,
 * TXG_SRC_WEB), not a console word: only with Transmit ON, SET > Function >
 * Web PTT ON (OFF by default), the console password set, and the page
 * logged in to the gate with signed commands and a heartbeat; held here as
 * an automatic source. */
int tx_guard_console_ok(const char *word, int local);
int tx_guard_expert(void);

/* -- SWR, from the radio's own bridge, every meter pass while keyed
 * (radio.c tx_meters, about every 10 ms): |G| x 1023 from radio_tx_gamma()
 * (-1: no SWR calibration on the band) and the FORL reading.
 *   - FORL at or under TX_GUARD_FORL_MIN: too little to tell (stock's own
 *     floor); the counts start again.
 *   - SWR over 3:1 on TX_GUARD_FOLD_PASSES passes in a row (about 30 ms):
 *     the drive folds back to the table's MIN point for the rest of the
 *     transmission.
 *   - SWR over 5:1 on TX_GUARD_TRIP_PASSES passes in a row: the
 *     transmitter off now, latched (TXG_HIGH_SWR) until the PTT is let go
 *     and tx_guard_clear().
 *   - no calibration: folded back at once (the meter cannot be trusted).
 * The meter's limits (TX_SAFETY.md 1.4, 2): |G| comes from stock's formula
 * with the radio's 50-ohm and 2:1 calibration points, so readings far
 * above 2:1 are extrapolated, REFL's scale is not FORL's, and the
 * detector's directivity at low FORL is poor; at the MIN point FORL is
 * only a little over the floor. Check it against a wattmeter on the bench
 * before trusting it at more power. */
#define TX_GUARD_FORL_MIN    20
#define TX_GUARD_FOLD_SWR10  30         /* SWR x 10 */
#define TX_GUARD_TRIP_SWR10  50
#define TX_GUARD_FOLD_PASSES 3
#define TX_GUARD_TRIP_PASSES 2
/* |G| x 1023 for SWR x 10 (s >= 10) */
int tx_guard_gamma_of(int swr_x10);
enum { TXG_SWR_OK, TXG_SWR_FOLD, TXG_SWR_TRIP };
/* a meter pass: TXG_SWR_FOLD or TXG_SWR_TRIP when that just happened
 * (once each), else TXG_SWR_OK */
int tx_guard_swr(int gamma, int forl);
int tx_guard_folded(void);              /* the drive held at MIN for this transmission */

/* -- the SWR trip outside the tasks. tx_guard_swr() runs in the radio
 * task, which is at priority 1, under the gui task (2): a screen that
 * never yields starves it, and then only the heartbeat (0.3 .. 0.4 s)
 * would stop the transmitter. So the watchdog's interrupt (rtos/
 * watchdog.c, OSTM1, at a priority FreeRTOS never masks) also samples
 * FORL and REFL itself every TX_GUARD_FAST_MS while keyed (radio.c
 * radio_tx_swr_fast) and calls this. Over 5:1 on TX_GUARD_FAST_SAMPLES
 * samples in a row (10 ms), with FORL over the floor: 1, once, and
 * TXG_HIGH_SWR latched as tx_guard_swr's trip latches it; the caller
 * forces the transmitter off (radio_tx_force_off(1)) and the radio task,
 * when it runs, finishes the stop. Its own counts: the task's are not
 * touched. No calibration (@gamma < 0): never (the task holds the drive
 * at MIN). The interrupt only: one caller. */
#define TX_GUARD_FAST_MS      2
#define TX_GUARD_FAST_SAMPLES 5
int tx_guard_swr_fast(int gamma, int forl);
/* the same, @full: REFL at the end of its scale (tx_guard_refl_full). From
 * SWR 2.1 to 2.5 up a sudden full power reads so on HF, 50, 70 and
 * 430 MHz (Bruce's radio, EEPROM 0x3FDA5, 2026-12-25), and an SWR under
 * 5:1 is the fold back's to handle: TX_GUARD_FAST_FULL samples (20 ms)
 * instead, so a poll (10 ms) can halve the drive and the true SWR be read.
 * Over 5:1 then it is off within 20 ms (TX_GUARD_FAST_FULL); full all the while, off too. */
#define TX_GUARD_FAST_FULL    10
/* @gamma here is as measured, before tx_guard_gamma_refl: over 5:1 by
 * itself on TX_GUARD_FAST_SAMPLES samples it is off, full or not. */
int tx_guard_swr_fast_at(int gamma, int forl, int full);
int tx_guard_refl_full(int refl);
/* keyed (between tx_guard_keyed(1) and (0)): for the interrupt, before it
 * reads the ADC */
int tx_guard_keyed_now(void);

/* -- the antenna sweep (app/sweep_tx.c, docs/ANTENNA_SWEEP.md; Bruce,
 * 2026-12-18). A short carrier on each step of a band, read from the
 * bridge, then the callsign in CW. Its keying has two sources of its own,
 * TXG_SRC_SWEEP (the steps) and TXG_SRC_SWEEP_ID (the ID), both
 * automatic, both refused (TXG_LOCKED) unless a sweep is open:
 *   tx_guard_sweep_begin  opens one: TXG_OK, or why not (nothing opened):
 *                         Transmit OFF first; TXG_LOCKED one open or the
 *                         transmitter keyed; then TXG_SRC_SWEEP's rule as
 *                         for any automatic source, a SWEEP counted as
 *                         one key-up: no operator for the watchdog's
 *                         minutes (TXG_NO_OPERATOR), its sweeps an hour
 *                         (per_hour, TXG_BUDGET), the rest between
 *                         (gap_s from the last one's END, TXG_TOO_SOON)
 *   tx_guard_sweep_end    closes it (the rest starts now)
 * Inside it, each step is a key-up of TXG_SRC_SWEEP: still refused with
 * and once the sweep has been on the air
 * TX_GUARD_SWEEP_AIR_MS (TXG_BUDGET); each held to the rule's key_s (1 s)
 * by tx_guard_elapse. The steps are not counted one by one against the
 * hour or the gap: the sweep is. The ID (TXG_SRC_SWEEP_ID)
 * once a sweep, after the air time too (the ID must go out), its key_s
 * long enough for a callsign at 20 WPM.
 *
 * The sweep's power (Bruce: "the sweep alone may use up to 5 %"): while
 * the transmitter is keyed by one of the two sources inside an open sweep
 * (tx_guard_sweep_keyed), radio.c's drive is tx_guard_sweep_drive: the
 * table's point at tx_guard_sweep_ceiling() (the lower of
 * TX_GUARD_SWEEP_MAX_PCT and the build's TX_GUARD_POWER_MAX_PCT), MIN
 * while folded back (SWR) or powered down (temperature); RF POWER, Max TX
 * Power and a drive set by hand play no part. Any other keying is
 * tx_guard_drive_target's, held to Max TX Power as always: nothing here
 * raises it. Asked when it is not the sweep's: MIN.
 *
 * A step over 5:1 trips as any transmission does (latched, off at once);
 * tx_guard_sweep_clear_swr clears that latch, and only that one, when
 * the sweep's own keying set it, the transmitter is off, the PTT let go
 * and the sweep still open, so the sweep goes on to its next step
 * (Bruce's decision). 0 cleared or nothing latched, -1 not (a trip of
 * anyone else's, the watchdog's fault latched, keyed, PTT, no sweep).
 * The radio task only (as tx_guard_may_key). */
#ifndef TX_GUARD_SWEEP_MAX_PCT
#define TX_GUARD_SWEEP_MAX_PCT 5
#endif
#define TX_GUARD_SWEEP_AIR_MS 20000     /* a sweep's steps on the air at most */
int tx_guard_sweep_begin(void);
void tx_guard_sweep_end(void);
int tx_guard_sweep_open(void);
uint32_t tx_guard_sweep_air_ms(void);   /* the open (or last) sweep's so far */
int tx_guard_sweep_ceiling(void);
int tx_guard_sweep_keyed(void);
uint8_t tx_guard_sweep_drive(const uint8_t *t);
int tx_guard_sweep_clear_swr(void);

/* -- an antenna tuner's carrier (app/tuner_run.c, docs/TUNER_ATU10.md
 * section 6; Bruce, 2026-12-30: "high SWR must not cut the carrier during a
 * tune", 3 W and 20 s at most). Its source, TXG_SRC_TUNE, is automatic and
 * refused (TXG_LOCKED) unless a tune is open:
 *   tx_guard_tune_begin   opens one at @pct, 1..TX_GUARD_TUNE_MAX_PCT:
 *                         TXG_OK, or why not (nothing opened): Transmit
 *                         OFF first; TXG_LOCKED one open, a sweep open,
 *                         keyed, or the power
 *   tx_guard_tune_end     closes it; keyed, its key-up's end does
 * One key-up a tune, its rule's key_s at most, @pct at most (lower only:
 * RF POWER, Max TX Power, the battery's and the supply's limits hold as
 * ever). During that key-up SWR ALONE neither folds the power back nor
 * trips: a tuner is started on a bad SWR. Everything else holds: no SWR
 * calibration keeps MIN, REFL at full scale trips, the reflected power
 * lowers the drive (tx_guard_protect), the PA's current, the heat, the
 * supply. No other source's key-up is changed.
 * The radio task only (as tx_guard_may_key). */
#define TX_GUARD_TUNE_MAX_PCT 30        /* 3 W */
int tx_guard_tune_begin(int pct);
void tx_guard_tune_end(void);
int tx_guard_tune_keyed(void);

/* -- the PA's temperature: stock's two-step protection (TX_SAFETY.md 1.3),
 * its levels in the thermistor's 10-bit counts (higher is hotter):
 *   under 371 clear; 371..530 as it was (hysteresis); 531..597 power
 *   down; 598 and over transmit inhibited; 983 and over or 6 and under
 *   the sensor open or shorted: inhibited.
 * The reading is the sub-CPU's THML (block bytes 0x2B, 0x2C), stock's own
 * source [FW 0x201215B4 on, 0x200B4C84]. radio.c tx_poll gives it to
 * tx_guard_temp_feed at every poll, in receive and in transmit. Inhibited,
 * every keying is refused (TXG_HOT, TXG_TEMP_SENSOR) and a transmission is
 * cut by tx_poll; powered down, the drive is MIN (stock scales RF POWER by
 * a calibration byte instead; MIN is the cautious stand-in). Both end only
 * under 371, by themselves: tx_guard_clear leaves them. */
#define TX_GUARD_TEMP_CLEAR 371
#define TX_GUARD_TEMP_DOWN  531
#define TX_GUARD_TEMP_STOP  598
#define TX_GUARD_TEMP_OPEN  983
#define TX_GUARD_TEMP_SHORT 6
/* a reading: the level now, 0 clear .. 3 inhibited, -1 the sensor bad */
int tx_guard_temp(int counts);
int tx_guard_hot(void);                 /* transmit inhibited by temperature */
/* The feed. @ms since the last call; @word the reading as sublink.h gives
 * it: how many came so far (1..65535, round) << 16 | its 10 bits, 0 none
 * yet; @age how long ago this one came, ms (a radio task that was away finds
 * one that came early in the gap: it is as old as it is). The count is what says a reading is NEW: the same value again with
 * another count is fresh, the same count is not, however right its value
 * still looks. The rules (the numbers are ours; stock trusts its link):
 *   - none since the start (1023, "no sample yet", is none until a good one
 *     came): every keying refused, TXG_TEMP_STALE. The first one ends it;
 *   - none for TX_GUARD_TEMP_OLD_MS: the drive at MIN;
 *   - none for TX_GUARD_TEMP_LOST_MS: refused, and a transmission cut;
 *   - both of these end after TX_GUARD_TEMP_FRESH new readings, none of
 *     them late, so a link that comes and goes does not flap the drive.
 * radio.c asks for a reading every 100 ms in transmit and every 500 ms in
 * receive, so 4 in receive, 20 in transmit, are missed before the first
 * step.
 * One reading alone is not trusted to loosen, nor to lock the radio:
 *   - 531 and 598 act at the first reading, always; the flags end only after
 *     TX_GUARD_TEMP_COOL readings under 371 in a row;
 *   - a reading no good sensor gives: the drive at MIN at once; the sensor
 *     bad (refused, cut) at the TX_GUARD_TEMP_BADth with no run of as many
 *     good ones between, 0.3 s in transmit; the first ever: at once. As many
 *     good ones in a row end both, and the heat is then what they say (a 1023
 *     by itself sets no heat flag);
 *   - the first good one since the start at 371 or over: the drive at MIN
 *     until under it. A restart (a card app is one) forgets the flags, and
 *     the PA may have been too hot just before.
 * Until the first feed none of this holds (the host tests; tx_poll
 * feeds before it asks anything, tools/test_tx_paths.py). */
#define TX_GUARD_TEMP_OLD_MS  2000
#define TX_GUARD_TEMP_LOST_MS 5000
#define TX_GUARD_TEMP_FRESH   3
#define TX_GUARD_TEMP_COOL    3
#define TX_GUARD_TEMP_BAD     3
void tx_guard_temp_feed(uint32_t ms, uint32_t word, uint32_t age);
/* The bench check of all that, without heating the PA ("tx temp N", USB
 * console only): a reading of @counts (0..1023) taken instead of the real
 * one ONLY while it is the hotter of the two and the real one is good; so
 * it can only make transmit stricter. -1: off again. In RAM, gone at every
 * start. 0 done, -1 refused (not @local, or no such reading). */
int tx_guard_temp_force(int counts, int local);
struct tx_guard_thermal {
    int counts;                         /* the reading in force; -1 none since the start */
    int real;                           /* the sensor's own; -1 none */
    int forced;                         /* -1 none */
    int down, stop;                     /* powered down; inhibited */
    int bad;                            /* the sensor open or shorted */
    int late;                           /* 0 fresh, 1 the drive at MIN for it, 2 refused */
    uint32_t age_ms;                    /* since the last new reading */
};
void tx_guard_thermal(struct tx_guard_thermal *t);
/* "ok", "power down (MIN)", "TOO HOT", "sensor fault", "not read" ... */
const char *tx_guard_thermal_text(void);

/* -- TX Delay (TX_SAFETY.md 1.8), for an external amplifier: with it the
 * transmit lines (TRAS, SCTXS) are active at least that long before there is
 * any RF. radio.c tx_on() waits it between SCTXS and the SHARC's transmit
 * bit, on the way that keys, after tx_guard_may_key; then it asks every
 * latch again. Which line the SEND socket follows is not proven
 * (TX_SAFETY.md 1.8). By stock's band groups, off by default; the time-out
 * and a transmission's length count from before it. */
enum { TXG_DLY_HF, TXG_DLY_50, TXG_DLY_70, TXG_DLY_144, TXG_DLY_430, TXG_DLY_N };
#define TX_GUARD_DELAY_MAX_MS 30
int tx_guard_delay_ms_of(int step);     /* a saved step: 1..5 are 10 15 20 25 30 ms, anything else 0 (OFF) */
int tx_guard_delay_group(uint32_t hz);  /* TXG_DLY_*, of the transmit frequency */
const char *tx_guard_delay_name(int group);     /* "HF", "50" ... */
void tx_guard_set_delay(int group, int step);
int tx_guard_delay_step(int group);     /* 0..5 */
int tx_guard_delay_ms(uint32_t hz);     /* 0 (OFF) .. TX_GUARD_DELAY_MAX_MS */

/* -- the power source and the supply's voltage (TX_SAFETY.md 1.2): stock
 * gives 10 W on external DC and 5 W on the battery, and lowers the drive as
 * the supply sags. radio.c tx_poll gives both readings at every poll:
 *   @word   the sub-CPU's VDL, the PA's supply, as THML's above (block 0x29,
 *           0x2A): the reading stock's own limiter takes [FW 0x201215B4 on ->
 *           G+0x29E -> 0x200625A8], volts = counts * 3300 / 1023 / 170.9 + 0.4
 *   @power  charger_power() (TXG_PWR_* = CHARGER_ON_*), -1 when the charger
 *           did not answer; @polls how many good polls it has had;
 *   @age, @power_age  how long ago each came, ms.
 * External DC is believed only while ALL of these hold: the charger said DC,
 * at most TX_GUARD_PWR_OLD_MS ago; VDL is fresh and over the threshold under
 * which stock gives 5 W; the radio's thresholds were read. Anything else
 * (the battery, USB, no answer, not known) counts as the battery: at most
 * TX_GUARD_BATT_MAX_PCT, the drive table's 5 W point, and the operator's
 * own battery ceiling. DC lost in a transmission lowers its drive at once,
 * and it stays the battery's until that transmission ends: DC coming back
 * raises nothing before the next key-up. One VDL alone (of the transmission)
 * that external DC does not give lowers the drive at once as well, but only
 * until the next one; the second is a loss. So a loss acts at the first
 * reading after it, at most 0.1 s in transmit, and stays from the second.
 * The curve, in the drive's own steps, on whatever drive was asked (stock's,
 * [FW 0x200624C4]): the lower the filtered VDL, the lower the drive; at or
 * under the lowest threshold 0, and TXG_SUPPLY (a transmission: at its
 * TX_GUARD_SUPPLY_LOWth such reading, running or not: a flat battery comes
 * back each time the drive goes down). VDL follows a falling reading at
 * once, a rising one only once it is 20 counts higher.
 * Too high (ours; what stock does is not known): Icom's upper limit is
 * 15.9 V, TX_GUARD_VDL_HIGH. A reading there or over, the end of the scale
 * too, holds the drive at MIN at once; the TX_GUARD_HIGH_N-th with no run of
 * as many good ones between refuses every key-up and cuts a transmission,
 * TXG_SUPPLY_HIGH (0.3 s in transmit, 1.5 s in receive). It ends by itself
 * after TX_GUARD_HIGH_N readings running under TX_GUARD_VDL_HIGH_BACK. The
 * raw reading, not the filtered one, and without the radio's thresholds.
 * The same readings at the start, before any other came, are the sub-CPU's
 * "no sample yet" (1023): refused just the same, but as TXG_SUPPLY_WAIT,
 * "not read yet" and not "too high". */
enum { TXG_PWR_BATTERY, TXG_PWR_USB, TXG_PWR_DC };
#define TX_GUARD_BATT_MAX_PCT 50        /* 5 W on the drive table (service manual 5-4) */
#define TX_GUARD_PWR_OLD_MS   3000      /* the charger is asked once a second */
#define TX_GUARD_VDL_OLD_MS   2000
#define TX_GUARD_VDL_STEP     20        /* the filter's */
#define TX_GUARD_VDL_FULL     1020      /* the end of the scale (1023: no sample): not known */
#define TX_GUARD_SUPPLY_LOW   3
#define TX_GUARD_DC_MISS      2
#define TX_GUARD_VDL_HIGH     821       /* 15.9 V: 13.8 V + 15 % */
#define TX_GUARD_VDL_HIGH_BACK 801      /* 15.5 V */
#define TX_GUARD_HIGH_N       3
void tx_guard_supply_feed(uint32_t ms, uint32_t word, uint32_t age, int power, unsigned polls, uint32_t power_age);
/* the radio's own thresholds, 0.1 V each: @b[0] EEPROM 0x3FE33 no limit at
 * and over, [1] 0x3FE34 5 W at and under, [2] 0x3FE8D 5 W down to here, [3]
 * 0x3FE8E none at and under. 0: not read. Not read, or not in their order
 * between 5.0 and 15.0 V: 0 is not taken, and 5 W is the most. 1 taken */
int tx_guard_supply_cal(const uint8_t *b);
int tx_guard_vdl_of(int tenths);        /* 0.1 V as VDL counts (stock's conversion) */
int tx_guard_vdl_mv(int counts);        /* and back, mV */
/* the bench check of "too high" without such a supply ("tx volt", the USB
 * console): @counts taken for it where they are higher than the reading, and
 * for nothing else, so it can only make transmit stricter. -1: off again. In
 * RAM, gone at every start. 0 done, -1 refused (not @local, no such reading) */
int tx_guard_supply_force(int counts, int local);
/* the most the supply allows of a drive @d on the table @t */
uint8_t tx_guard_supply_drive(const uint8_t *t, uint8_t d);
struct tx_guard_supply {
    int power;                          /* TXG_PWR_* as last told; -1 not known */
    int dc;                             /* 1: external DC believed, over 5 W allowed */
    int kept;                           /* 1: lost in this transmission: the battery's until it ends */
    int vdl, vdl_mv;                    /* the last reading; -1 none */
    int level;                          /* the filtered one, counts; -1 none */
    int cal;                            /* 1: the thresholds are the radio's */
    int th[4];                          /* them, counts, as tx_guard_supply_cal's order */
    int none;                           /* TXG_SUPPLY now */
    int high;                           /* readings too high (the drive at MIN); TX_GUARD_HIGH_N: TXG_SUPPLY_HIGH now */
    int wait;                           /* 1: those are the start's "no sample yet": TXG_SUPPLY_WAIT */
    int forced;                         /* "tx volt"; -1 none */
};
void tx_guard_supply(struct tx_guard_supply *s);
/* Max TX Power on the battery (stock's "Max TX Power (Battery Pack)"),
 * percent of RF POWER, 1..TX_GUARD_BATT_MAX_PCT, that at power-on and for a
 * saved byte of 0 or out of range. It can only lower: the ceiling on the
 * battery is the lowest of it, Max TX Power (the DC one) and 5 W. */
int tx_guard_max_power_batt(void);
int tx_guard_set_max_power_batt(int pct);       /* 0 done; -1 out of range, nothing changed */
int tx_guard_max_power_batt_of(int saved);
/* what holds tx_guard_ceiling() where it is, in words ("Max TX Power",
 * "on the battery", "no answer from the charger: as on the battery" ...) */
const char *tx_guard_ceiling_text(void);

/* -- the screen: a new note since the last call (any task, one reader: the
 * gui task) copied into @out, 1; 0 none */
int tx_guard_note(char *out, int size);

/* the power-on state; also the tests' fresh start */
void tx_guard_init(void);

#endif
