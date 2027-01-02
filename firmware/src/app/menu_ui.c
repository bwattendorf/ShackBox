/* The MENU and QUICK MENU pages: see menu_ui.h.
 *
 * MENU is a page of 2 x 5 tiles, a folder each and SET; a folder is a page
 * of tiles as MENU's (two for a folder of more than ten, the page numbers
 * under them), each with a return key; the lists have four rows and the
 * up / down / return column at the right, as the stock screens. All drawn
 * in this firmware's own look (theme.h). The tiles' pictures are ours: a
 * few lines each. */
#include <string.h>
#include "FreeRTOS.h"
#include "stn_guard.h"
#include "heap_room.h"
#include "menu_card.h"
#include "menu_lay.h"
#include "web_kbd_lv.h"
#include "task.h"
#include "apo.h"
#include "capture.h"
#include "errors.h"
#include "sleep.h"
#include "needed.h"
#include "needed_card.h"
#include "call_alert.h"
#include "call_alert_ui.h"
#include "beep.h"
#include "call_ui.h"
#include "dials.h"
#include "gps.h"
#include "gps_ui.h"
#include "passband.h"
#include "radio.h"
#include "refcal_ui.h"
#include "wifi_ui.h"
#include "battery_ui.h"
#include "bt_ui.h"
#include "cw_ui.h"
#include "aprs_ui.h"
#include "wspr_ui.h"
#include "bbs_ui.h"
#include "dmm_ui.h"
#include "home_ui.h"
#include "others_ui.h"
#include "display_ui.h"
#include "sdcard_ui.h"
#include "sys_check_ui.h"
#include "memory_ui.h"
#include "mpad_ui.h"
#include "pic_ui.h"
#include "scan_ui.h"
#include "ft8_ui.h"
#include "meter_ui.h"
#include "swr_ui.h"
#include "log_ui.h"
#include "station_ui.h"
#include "setup_ui.h"
#include "upd_ui.h"
#include "conn_ui.h"
#include "tone_ui.h"
#include "txeq_ui.h"
#include "xvert_ui.h"
#include "hsp_ui.h"
#include "filter_ui.h"
#include "voice_ui.h"
#include "audio_ui.h"
#include "rec_ui.h"
#include "dvmode_ui.h"
#include "cs_ui.h"
#include "dvmem_ui.h"
#include "dv_set_ui.h"
#include "dv_rpt_ui.h"
#include "dv_reply_ui.h"
#include "dtmf_ui.h"
#include "hotspot_ui.h"
#include "net_voice_ui.h"
#include "world_ui.h"
#include "pota_ui.h"
#include "qso_entry.h"
#include "scout_run.h"
#include "scout_ui.h"
#include "app_go.h"
#include "apps.h"
#include "contest_ui.h"
#include "emg.h"
#include "emg_ui.h"
#include "rptdir_ui.h"
#include "cp_ui.h"
#include "preset_ui.h"
#include "vmem_ui.h"
#include "usb_tx_ui.h"
#include "apps_ui.h"
#include "dr_ui.h"
#include "kmem_ui.h"
#include "tuner_ui.h"
#include "fd_ui.h"
#include "keys.h"
#include "menu_nav.h"
#include "multi_popup.h"
#include "radio_ui.h"
#include "menu_ui.h"
#include "entry.h"
#include "popup.h"
#include "settings.h"
#include "dstar.h"
#include "dprs_tx.h"
#include "theme.h"
#include "timeset.h"
#include "tz_clock.h"
#include "utc_clock.h"
#include "tx_guard.h"
#include "txfreq.h"
#include "vox.h"
#include "tx_enable.h"
#include "dsp_files.h"
#include "fpga_choice.h"
#include "replay.h"
#include "track_log.h"
#include "civ.h"
#include "civ_usb.h"
#include "usb_audio.h"
#include "web_ptt.h"
#include "lookup_net.h"
#include "pskrep.h"
#include "rx800.h"
#include "heard.h"
#include "remote_task.h"
#define LOG_TAG "menu"
#include "log.h"
#include "dsp.h"
#include "mod_in.h"
#include "ssb_rx.h"
#include "lang.h"
#include "duplex.h"
#include "dup_ui.h"
#include "lookup_ui.h"
#include "ntp_ui.h"

#define TOP      23                     /* under the status bar */
#define BAR_H    22                     /* the title bar */
#define NOTE_MS  1500
#define NOTE_LONG_MS 7000               /* one of more than a line: time to read it */
#define NOTE_W   280
#define NOTE_WIDE 440

/* ------------------------------------------------------------ the tiles' pictures */

enum icon {
    I_SCOPE, I_AUDIO, I_VOICE, I_METER, I_SWR, I_MEMORY, I_SCAN, I_MPAD, I_RECORD, I_SET,
    I_DVMEM, I_CS, I_CD, I_REPLY, I_GW, I_PICTURE, I_GPS, I_DTMF, I_PRESET, I_KEYER,
    /* the modes' and apps' (the folders' tiles) */
    I_FT8, I_CW, I_RTTY, I_PSK, I_OLIVIA, I_WSPR, I_HELL, I_NAVTEX, I_PLANE, I_PIN, I_SHIP, I_PAGER, I_DPMR,
    I_SERVER, I_ARQ, I_PC, I_ROUTE, I_HOUSE, I_MAIL, I_CLOCK, I_SAT, I_TREE, I_LENS, I_COMPASS, I_TOWER,
    I_CUP, I_TENT, I_WARN, I_DMM, I_APPS, I_MORSE, I_CLOUD,
    I_CWMEM,                            /* KEYER's CW memories (KEY SET has the paddle) */
    I_SSTV,                             /* SSTV: a TV (PICTURE has the frame and hill) */
    I_WLGW,                             /* WL GW: a mast and a letter (DV GW has the cloud) */
    I_DIGITAL,                          /* bits: a mode with no picture of its own (none: test_menu_tiles.py) */
    I_JS8,                              /* JS8: a chat bubble */
    I_CODEPLUG,                         /* CODE PLUG: a plug and its channels (RPT DIR has the mast) */
    /* the card apps' (app_tiles.c); the APPS list draws the same ones */
    I_CWSKIM,                           /* CWSKIM: rows of Morse under a magnifier */
    I_WEFAX,                            /* WEFAX: a chart page, isobars and the scan line */
    I_JT9,                              /* JT9: nine slow tones under a minute's arc */
    I_NWRSAME,                          /* NWRSAME: a warning triangle with a bang, broadcast waves beside it */
    I_XARA,                             /* XARA: packets on a line, one asked for again (ARDOP has the arrows) */
    I_HAMCLOCK,                         /* HAMCLOCK: a world map, its night side, the sun (CLOCK has the clock face) */
    I_FREEDV,                           /* FREEDV: a voice going into bits (VOICE has the voice alone) */
    I_MAP,                              /* MAP: a folded street map with a route (CLOCK/HAMCLOCK are the globe) */
    I_PROP,                             /* PROP: a sky-wave hop off the ionosphere (a layer, a dome, two masts) */
    I_TRACK,                            /* ROUTE: a winding road with repeater masts along it */
    I_DXC,                              /* DX CLUSTER: a hub with spots radiating out */
    I_CUBESAT,                          /* CUBESAT: a small satellite with telemetry coming down (SAT has the up arc) */
    I_P25TRUNK,                         /* P25 TRUNK: a mast with stacked channels, the followed one filled */
    I_PACKET,                           /* PACKET: a frame between two HDLC flags */
    I_AWARD,                            /* AWARDS: a medal, a ribbon and a star */
    I_MESSAGES,                         /* MESSAGES: a form page with ruled lines (MAIL has the envelope) */

    I_NETS,                             /* NETS: a schedule page with a clock (net calendar) */
    I_WWV,                              /* WWV: a broadcast tower sending a clock's time (receive the time signal) */
    I_BEACONS,                          /* BEACONS: a source with waves radiating each side */
    I_SELCAL,                           /* SELCAL: two tone pulses of two tones, an alert ring between them */
    I_ALE,                              /* ALE: a tower hailing another, a handshake arrow between them */
    I_DSC,                              /* DSC: a life-buoy (a ring with four lashings): marine distress */
    I_NETVOICE,                         /* NET VOICE: a globe with sound waves and a small mic (voice over a network) */
    I_LOG,                              /* LOG: a bound ledger, ruled entry rows, a tick column (the one logbook) */
    I_LOGSEND,                          /* LOG SEND: a certificate page with a wax seal and its ribbon */
    I_TUNER,                            /* TUNER: an aerial over a coil and a variable capacitor (SWR has the dip) */
    I_MESH,                             /* MESHCORE: five nodes and the ways between them */
    /* MENU's folders: a folder each, and in it what it holds */
    I_F_RADIO,                          /* RADIO: a radio's front, its knob and display */
    I_F_DV,                             /* DV: "DV" */
    I_F_DIGITAL,                        /* DIGITAL: bits, a pulse train */
    I_F_CW,                             /* CW: a dot, a dash, a dot */
    I_F_PACKET,                         /* PACKET: a letter */
    I_F_LISTEN,                         /* LISTEN: headphones */
    I_F_FIELD,                          /* FIELD: a tent */
    I_F_MAPS,                           /* MAPS: a place marker */
    I_F_TOOLS,                          /* TOOLS: a spanner */
    I_DVSETS,                           /* DV's SETTINGS: a small cog and "DV" (SET has the cog alone) */
};

static lv_layer_t *ilayer;
static int ix, iy;                      /* the picture's top left (it is 40 x 30) */
static lv_color_t icol;

static void ln(int x1, int y1, int x2, int y2, int w)
{
    lv_draw_line_dsc_t d;

    lv_draw_line_dsc_init(&d);
    d.color = icol;
    d.width = w;
    d.round_start = d.round_end = 1;
    d.p1.x = ix + x1;
    d.p1.y = iy + y1;
    d.p2.x = ix + x2;
    d.p2.y = iy + y2;
    lv_draw_line(ilayer, &d);
}

/* a rectangle's outline (@fill: filled), corners @r */
static void rect(int x, int y, int w, int h, int r, int fill)
{
    lv_draw_rect_dsc_t d;
    lv_area_t a = { ix + x, iy + y, ix + x + w - 1, iy + y + h - 1 };

    lv_draw_rect_dsc_init(&d);
    d.radius = r;
    d.bg_opa = fill ? LV_OPA_COVER : LV_OPA_TRANSP;
    d.bg_color = icol;
    d.border_width = fill ? 0 : 2;
    d.border_color = icol;
    lv_draw_rect(ilayer, &d, &a);
}

static void arc(int cx, int cy, int r, int a0, int a1, int w)
{
    lv_draw_arc_dsc_t d;

    lv_draw_arc_dsc_init(&d);
    d.color = icol;
    d.width = w;
    d.center.x = ix + cx;
    d.center.y = iy + cy;
    d.radius = r;
    d.start_angle = a0;                 /* degrees, clockwise from 3 o'clock */
    d.end_angle = a1;
    d.rounded = 1;
    lv_draw_arc(ilayer, &d);
}

static void text(int x, int y, const char *t)
{
    lv_draw_label_dsc_t d;
    lv_area_t a = { ix + x, iy + y, ix + 40, iy + y + 18 };

    lv_draw_label_dsc_init(&d);
    d.color = icol;
    d.font = &ui_font_bold_16;
    d.text = t;
    lv_draw_label(ilayer, &d, &a);
}

/* a line through @n points @p (x, y pairs), @w wide: a picture's outline from a table */
static void poly(const int8_t *p, int n, int w)
{
    for (int i = 1; i < n; i++)
        ln(p[2 * i - 2], p[2 * i - 1], p[2 * i], p[2 * i + 1], w);
}

/* the modes' and apps' pictures: ours, a few lines each, in the 40 x 30 box */
static void draw_digi_icon(enum icon ic)
{
    switch (ic) {
    case I_FT8:                         /* tones stepping: 8-FSK */
        for (int i = 0; i < 8; i++) {
            static const int tone[] = { 1, 4, 2, 6, 3, 7, 0, 5 };

            ln(1 + i * 5, 27 - tone[i] * 3, 4 + i * 5, 27 - tone[i] * 3, 3);
        }
        break;
    case I_CW:                          /* dots and dashes */
        rect(2, 5, 6, 6, 3, 1);
        rect(11, 5, 16, 6, 2, 1);
        rect(30, 5, 6, 6, 3, 1);
        rect(2, 19, 16, 6, 2, 1);
        rect(21, 19, 16, 6, 2, 1);
        break;
    case I_RTTY:                        /* mark and space: a square wave */
        ln(0, 22, 8, 22, 2);
        ln(8, 22, 8, 6, 2);
        ln(8, 6, 16, 6, 2);
        ln(16, 6, 16, 22, 2);
        ln(16, 22, 28, 22, 2);
        ln(28, 22, 28, 6, 2);
        ln(28, 6, 39, 6, 2);
        break;
    case I_PSK:                         /* a carrier whose phase turns over */
        arc(7, 15, 6, 180, 360, 2);
        arc(19, 15, 6, 0, 180, 2);
        arc(32, 15, 6, 0, 180, 2);
        ln(26, 4, 26, 26, 1);
        break;
    case I_CODEPLUG:                    /* a plug on its cord, the channels it brings */
        ln(2, 10, 8, 10, 2);
        ln(2, 18, 8, 18, 2);
        rect(8, 6, 9, 17, 3, 1);
        ln(17, 14, 23, 14, 2);
        for (int i = 0; i < 3; i++)
            ln(26, 6 + i * 8, 38, 6 + i * 8, 2);
        break;
    case I_JS8:                         /* a chat bubble, three tones stepping inside */
        rect(2, 2, 36, 20, 4, 0);
        ln(9, 21, 6, 29, 2);
        ln(6, 29, 16, 21, 2);
        ln(8, 16, 16, 16, 2);
        ln(16, 12, 24, 12, 2);
        ln(24, 8, 32, 8, 2);
        break;
    case I_OLIVIA:                      /* tones scattered in time */
        for (int i = 0; i < 8; i++)
            rect(1 + i * 5, (i * 11) % 26, 4, 4, 1, 1);
        break;
    case I_WSPR:                        /* the globe and a spot on it */
        arc(20, 15, 13, 0, 360, 2);
        ln(7, 15, 33, 15, 1);
        ln(20, 2, 20, 28, 1);
        rect(25, 5, 6, 6, 3, 1);
        break;
    case I_HELL:                        /* "HE" in pixels */
        for (int r = 0; r < 5; r++) {
            rect(2, 3 + r * 5, 4, 4, 0, 1);
            rect(12, 3 + r * 5, 4, 4, 0, 1);
            rect(22, 3 + r * 5, 4, 4, 0, 1);
        }
        rect(7, 13, 4, 4, 0, 1);
        for (int c = 1; c < 3; c++) {
            rect(22 + c * 5, 3, 4, 4, 0, 1);
            rect(22 + c * 5, 23, 4, 4, 0, 1);
        }
        rect(27, 13, 4, 4, 0, 1);
        break;
    case I_NAVTEX:                      /* a lighthouse */
        ln(15, 29, 17, 8, 2);
        ln(25, 29, 23, 8, 2);
        ln(10, 29, 30, 29, 2);
        rect(16, 2, 8, 6, 1, 1);
        ln(4, 3, 12, 5, 2);
        ln(28, 5, 36, 3, 2);
        break;
    case I_PLANE:                       /* an aircraft from above */
        ln(4, 15, 36, 15, 3);
        ln(24, 15, 16, 2, 3);
        ln(24, 15, 16, 28, 3);
        ln(8, 15, 4, 8, 2);
        ln(8, 15, 4, 22, 2);
        break;
    case I_PIN:                         /* a map pin */
        arc(20, 10, 8, 0, 360, 3);
        ln(14, 16, 20, 29, 3);
        ln(26, 16, 20, 29, 3);
        break;
    case I_SHIP:                        /* a ship */
        ln(2, 19, 38, 19, 2);
        ln(2, 19, 8, 28, 2);
        ln(38, 19, 32, 28, 2);
        ln(8, 28, 32, 28, 2);
        rect(14, 9, 12, 10, 1, 0);
        ln(20, 1, 20, 9, 2);
        break;
    case I_PAGER:                       /* a pager */
        rect(4, 5, 32, 21, 3, 0);
        rect(8, 9, 24, 7, 1, 1);
        rect(10, 19, 5, 3, 1, 1);
        rect(25, 19, 5, 3, 1, 1);
        break;
    case I_DPMR:                        /* a handheld radio, and what it says as bits */
        ln(9, 1, 9, 9, 2);
        rect(7, 9, 12, 20, 2, 0);
        rect(10, 13, 6, 5, 1, 1);
        rect(23, 9, 4, 4, 1, 1);
        rect(30, 9, 8, 4, 1, 1);
        rect(23, 17, 8, 4, 1, 1);
        rect(34, 17, 4, 4, 1, 1);
        rect(23, 25, 4, 4, 1, 1);
        rect(30, 25, 4, 4, 1, 1);
        break;
    case I_SERVER:                      /* a mailbox's machine: stacked boxes */
        for (int i = 0; i < 3; i++) {
            rect(6, 1 + i * 10, 28, 8, 1, 0);
            rect(10, 4 + i * 10, 3, 3, 1, 1);
        }
        break;
    case I_ARQ:                         /* there and back: ARQ */
        ln(4, 9, 34, 9, 2);
        ln(34, 9, 28, 4, 2);
        ln(34, 9, 28, 14, 2);
        ln(36, 22, 6, 22, 2);
        ln(6, 22, 12, 17, 2);
        ln(6, 22, 12, 27, 2);
        break;
    case I_PC:                          /* a computer's screen */
        rect(4, 2, 32, 20, 2, 0);
        ln(20, 22, 20, 27, 2);
        ln(12, 28, 28, 28, 2);
        break;
    case I_ROUTE:                       /* from one to the other */
        rect(2, 22, 7, 7, 3, 1);
        rect(31, 1, 7, 7, 3, 1);
        ln(6, 25, 20, 25, 2);
        ln(20, 25, 20, 5, 2);
        ln(20, 5, 34, 5, 2);
        break;
    case I_HOUSE:                       /* a house */
        ln(4, 15, 20, 2, 2);
        ln(20, 2, 36, 15, 2);
        rect(9, 14, 22, 16, 1, 0);
        rect(17, 21, 6, 9, 0, 1);
        break;
    case I_MAIL:                        /* an envelope */
        rect(3, 5, 34, 22, 2, 0);
        ln(4, 6, 20, 18, 2);
        ln(36, 6, 20, 18, 2);
        break;
    case I_MESSAGES:                    /* a message form: a page with ruled lines */
        rect(8, 2, 24, 27, 2, 0);
        ln(12, 9, 28, 9, 2);
        ln(12, 14, 28, 14, 2);
        ln(12, 19, 28, 19, 2);
        ln(12, 24, 23, 24, 2);
        break;
    case I_CLOCK:                       /* a clock face */
        arc(20, 15, 13, 0, 360, 2);
        ln(20, 15, 20, 6, 2);
        ln(20, 15, 27, 18, 2);
        break;
    case I_SAT:                         /* a satellite and its panels */
        rect(15, 9, 10, 10, 1, 1);
        rect(2, 11, 11, 6, 0, 0);
        rect(27, 11, 11, 6, 0, 0);
        ln(13, 14, 15, 14, 2);
        ln(25, 14, 27, 14, 2);
        ln(20, 19, 20, 25, 2);
        arc(20, 30, 5, 200, 340, 2);
        break;
    case I_CWMEM:                       /* a memory slot: "M1" over a dot and a dash */
        rect(2, 0, 36, 30, 3, 0);
        text(7, 1, "M1");
        rect(8, 21, 5, 5, 1, 1);
        rect(17, 21, 15, 5, 1, 1);
        break;
    case I_SSTV: {                      /* a television: rabbit ears, a screen of scan lines */
        static const int8_t ears[] = { 13, 1, 20, 8, 27, 1 };

        poly(ears, 3, 2);
        rect(3, 8, 34, 22, 4, 0);
        for (int y = 13; y <= 25; y += 4)
            ln(8, y, 32, y, 1);
        break;
    }
    case I_WLGW: {                      /* a gateway: a mast sending, a letter beside it */
        static const int8_t flap[] = { 20, 13, 29, 20, 38, 13 };

        ln(9, 9, 9, 29, 2);
        ln(4, 29, 14, 29, 2);
        arc(9, 9, 6, 300, 60, 2);
        arc(9, 9, 6, 120, 240, 2);
        rect(19, 12, 20, 15, 1, 0);
        poly(flap, 3, 2);
        break;
    }
    case I_DIGITAL: {                   /* data: bits over a keyed pulse train */
        static const int8_t pulse[] = { 2, 27, 8, 27, 8, 20, 16, 20, 16, 27, 22, 27, 22, 20, 30, 20, 30, 27, 38, 27 };

        text(2, -2, "0101");
        poly(pulse, 10, 2);
        break;
    }
    case I_CLOUD:                       /* weather: a cloud and rain */
        arc(13, 17, 7, 90, 270, 2);
        arc(21, 13, 9, 180, 360, 2);
        arc(29, 18, 6, 270, 90, 2);
        ln(13, 24, 29, 24, 2);
        ln(16, 27, 14, 31, 2);
        ln(22, 27, 20, 31, 2);
        ln(28, 27, 26, 31, 2);
        break;
    case I_AWARD:                       /* a medal: a ribbon and a star */
        ln(15, 1, 18, 12, 2);
        ln(25, 1, 22, 12, 2);
        arc(20, 20, 10, 0, 360, 2);
        ln(20, 14, 24, 25, 2);
        ln(24, 25, 14, 18, 2);
        ln(14, 18, 26, 18, 2);
        ln(26, 18, 16, 25, 2);
        ln(16, 25, 20, 14, 2);
        break;
    case I_TREE:                        /* a park's tree */
        ln(20, 1, 8, 22, 2);
        ln(20, 1, 32, 22, 2);
        ln(8, 22, 32, 22, 2);
        ln(20, 22, 20, 30, 3);
        break;
    case I_LENS:                        /* a magnifier */
        arc(16, 12, 10, 0, 360, 3);
        ln(23, 19, 34, 29, 4);
        break;
    case I_COMPASS:                     /* a bearing */
        arc(20, 15, 13, 0, 360, 2);
        ln(13, 22, 27, 8, 3);
        ln(27, 8, 20, 9, 3);
        ln(27, 8, 26, 15, 3);
        break;
    case I_TOWER:                       /* a repeater's mast */
        ln(20, 8, 13, 30, 2);
        ln(20, 8, 27, 30, 2);
        ln(15, 22, 25, 22, 2);
        arc(20, 8, 7, 200, 340, 2);
        arc(20, 8, 13, 210, 330, 2);
        break;
    case I_CUP:                         /* a contest's cup, its handles */
        ln(11, 3, 29, 3, 3);
        arc(20, 4, 9, 0, 180, 3);
        arc(10, 8, 4, 90, 270, 2);
        arc(30, 8, 4, 270, 90, 2);
        ln(20, 13, 20, 22, 3);
        ln(14, 22, 26, 22, 2);
        ln(12, 28, 28, 28, 3);
        break;
    case I_TENT:                        /* a field day's tent */
        ln(4, 28, 20, 3, 2);
        ln(20, 3, 36, 28, 2);
        ln(2, 28, 38, 28, 2);
        ln(20, 12, 15, 28, 2);
        ln(20, 12, 25, 28, 2);
        break;
    case I_WARN:                        /* a warning triangle */
        ln(20, 2, 4, 28, 3);
        ln(20, 2, 36, 28, 3);
        ln(4, 28, 36, 28, 3);
        ln(20, 11, 20, 19, 3);
        rect(18, 22, 4, 3, 1, 1);
        break;
    case I_DMM:                         /* a multimeter */
        rect(8, 0, 24, 30, 3, 0);
        rect(12, 4, 16, 8, 1, 1);
        arc(20, 21, 4, 0, 360, 2);
        break;
    case I_MORSE:                       /* a lesson: a mortarboard over a dot and a dash */
        ln(6, 7, 20, 1, 2);
        ln(20, 1, 34, 7, 2);
        ln(34, 7, 20, 13, 2);
        ln(20, 13, 6, 7, 2);
        ln(30, 9, 30, 15, 2);
        rect(6, 21, 7, 7, 3, 1);
        rect(17, 21, 18, 7, 2, 1);
        break;
    case I_APPS:                        /* programs: four squares */
        rect(8, 1, 11, 11, 2, 1);
        rect(21, 1, 11, 11, 2, 1);
        rect(8, 16, 11, 11, 2, 1);
        rect(21, 16, 11, 11, 2, 0);
        break;
    case I_CWSKIM:                      /* many CW signals read at once: rows of Morse, a magnifier on them */
        rect(1, 3, 4, 4, 2, 1);
        rect(7, 3, 10, 4, 2, 1);
        rect(1, 12, 10, 4, 2, 1);
        rect(13, 12, 4, 4, 2, 1);
        rect(1, 21, 4, 4, 2, 1);
        rect(7, 21, 4, 4, 2, 1);
        arc(27, 13, 8, 0, 360, 2);
        ln(33, 19, 39, 27, 3);
        break;
    case I_WEFAX: {                     /* a weather chart: the page, two isobars, the line being drawn */
        static const int8_t bar1[] = { 6, 9, 14, 6, 22, 9, 30, 7 };
        static const int8_t bar2[] = { 6, 17, 13, 14, 21, 18, 30, 15 };

        rect(2, 1, 32, 28, 2, 0);
        poly(bar1, 4, 1);
        poly(bar2, 4, 1);
        ln(5, 24, 31, 24, 3);
        ln(35, 24, 39, 24, 2);
        break;
    }
    case I_NWRSAME: {                   /* a weather alert: a warning triangle with a bang, broadcast waves beside it */
        static const int8_t tri[] = { 12, 2, 2, 24, 22, 24, 12, 2 };

        poly(tri, 4, 2);
        ln(12, 9, 12, 17, 2);           /* the bang */
        rect(11, 20, 2, 2, 1, 1);
        arc(28, 13, 6, 300, 60, 2);     /* two broadcast arcs */
        arc(28, 13, 11, 310, 50, 2);
        break;
    }
    case I_JT9:                         /* nine slow tones, a minute's arc over them */
        for (int i = 0; i < 9; i++) {
            static const int tone[] = { 3, 0, 5, 2, 8, 1, 6, 4, 7 };

            ln(2 + i * 4, 28 - tone[i] * 2, 4 + i * 4, 28 - tone[i] * 2, 2);
        }
        arc(20, 11, 9, 180, 360, 2);
        ln(20, 11, 20, 4, 2);
        break;
    case I_XARA:                        /* packets sent on, the second one asked for again */
        rect(1, 3, 9, 9, 1, 1);
        rect(14, 3, 9, 9, 1, 0);
        rect(27, 3, 9, 9, 1, 1);
        ln(18, 15, 18, 25, 2);
        ln(18, 25, 6, 25, 2);
        ln(6, 25, 11, 20, 2);
        ln(6, 25, 11, 30, 2);
        break;
    case I_HAMCLOCK: {                  /* the world map: its frame, the gray line, the sun, the night's half */
        static const int8_t gray[] = { 6, 25, 12, 24, 17, 18, 21, 11, 27, 6, 34, 5 };

        rect(1, 2, 38, 27, 2, 0);
        poly(gray, 6, 2);
        rect(7, 7, 7, 7, 3, 1);
        rect(27, 13, 4, 4, 1, 1);
        rect(32, 18, 4, 4, 1, 1);
        rect(24, 21, 4, 4, 1, 1);
        break;
    }
    case I_FREEDV:                      /* a voice's wave going into bits */
        ln(2, 12, 2, 18, 2);
        ln(7, 7, 7, 23, 2);
        ln(12, 2, 12, 28, 2);
        ln(17, 8, 17, 22, 2);
        rect(23, 3, 6, 6, 0, 1);
        rect(32, 3, 6, 6, 0, 0);
        rect(23, 12, 6, 6, 0, 0);
        rect(32, 12, 6, 6, 0, 1);
        rect(23, 21, 6, 6, 0, 1);
        rect(32, 21, 6, 6, 0, 1);
        break;
    case I_MAP:                         /* a folded street map with a route and a stop */
        rect(2, 5, 36, 20, 2, 0);
        ln(14, 5, 14, 25, 2);           /* the folds */
        ln(26, 5, 26, 25, 2);
        ln(6, 21, 12, 12, 2);           /* the route, a zigzag */
        ln(12, 12, 20, 16, 2);
        ln(20, 16, 31, 9, 2);
        arc(31, 9, 2, 0, 360, 2);       /* the destination */
        break;
    case I_PROP:                        /* a sky-wave hop: the ionosphere, the arc, the ground and two masts */
        ln(9, 6, 31, 6, 2);             /* the reflecting layer */
        arc(20, 29, 17, 210, 330, 2);   /* the signal's dome up to it and back */
        ln(2, 27, 38, 27, 2);           /* the ground */
        ln(7, 27, 7, 21, 2);            /* the near mast */
        ln(33, 27, 33, 21, 2);          /* the far mast */
        break;
    case I_TRACK: {                     /* a winding road with two repeater masts on it */
        static const int8_t road[] = { 2, 28, 11, 22, 20, 20, 29, 12, 38, 5 };

        poly(road, 5, 3);
        ln(11, 22, 11, 15, 2);
        arc(11, 14, 3, 200, 340, 1);
        ln(29, 12, 29, 5, 2);
        arc(29, 4, 3, 200, 340, 1);
        break;
    }
    case I_DXC:                         /* a DX cluster: a hub with spots radiating out */
        arc(20, 15, 4, 0, 360, 2);
        ln(20, 15, 6, 5, 2);
        rect(2, 1, 5, 5, 1, 1);
        ln(20, 15, 34, 5, 2);
        rect(33, 1, 5, 5, 1, 1);
        ln(20, 15, 6, 25, 2);
        rect(2, 24, 5, 5, 1, 1);
        ln(20, 15, 34, 25, 2);
        rect(33, 24, 5, 5, 1, 1);
        break;
    case I_MESH: {                      /* a mesh: five nodes, each reached by more than one way */
        static const int8_t at[5][2] = { { 5, 7 }, { 20, 3 }, { 35, 8 }, { 12, 24 }, { 29, 25 } };
        static const int8_t way[7][2] = { { 0, 1 }, { 1, 2 }, { 0, 3 }, { 1, 3 }, { 1, 4 }, { 2, 4 }, { 3, 4 } };

        for (int i = 0; i < 7; i++)
            ln(at[way[i][0]][0], at[way[i][0]][1], at[way[i][1]][0], at[way[i][1]][1], 1);
        for (int i = 0; i < 5; i++)
            rect(at[i][0] - 3, at[i][1] - 3, 7, 7, 3, 1);
        break;
    }
    case I_CUBESAT:                     /* a small satellite with telemetry coming down */
        rect(13, 6, 12, 12, 1, 1);      /* the cube */
        ln(19, 6, 19, 1, 2);            /* the whip antenna */
        rect(27, 8, 10, 8, 0, 0);       /* a solar panel */
        ln(25, 12, 27, 12, 2);
        arc(19, 20, 5, 20, 160, 2);     /* the downlink, waves falling */
        arc(19, 20, 9, 20, 160, 2);
        break;
    case I_P25TRUNK:                    /* a trunked system: a mast, its channels, the one being followed filled */
        ln(8, 4, 8, 28, 2);             /* the mast */
        ln(3, 28, 13, 28, 2);           /* the base */
        ln(8, 9, 20, 9, 2);             /* the channels */
        ln(8, 15, 26, 15, 2);
        ln(8, 21, 20, 21, 2);
        rect(28, 12, 7, 7, 1, 1);       /* the channel being followed */
        arc(8, 6, 6, 300, 360, 2);      /* waves from the top */
        arc(8, 6, 11, 300, 350, 2);
        break;
    case I_PACKET:                      /* a frame between two HDLC flags */
        ln(3, 6, 3, 26, 2);             /* left flag staff */
        ln(3, 6, 8, 11, 2);
        ln(3, 16, 8, 11, 2);
        rect(12, 8, 16, 16, 2, 0);      /* the frame */
        ln(16, 14, 24, 14, 2);          /* data in it */
        ln(16, 19, 22, 19, 2);
        ln(37, 6, 37, 26, 2);           /* right flag staff */
        ln(37, 6, 32, 11, 2);
        ln(37, 16, 32, 11, 2);
        break;

    case I_NETS:                        /* a schedule page with a clock: a net calendar */
        rect(4, 2, 26, 26, 2, 0);
        ln(8, 10, 26, 10, 2);
        ln(8, 16, 26, 16, 2);
        ln(8, 22, 20, 22, 2);
        arc(31, 9, 6, 0, 360, 2);
        ln(31, 9, 31, 5, 2);
        ln(31, 9, 34, 11, 2);
        break;
    case I_WWV:                         /* a clock on the left, its time going out on radio waves */
        arc(12, 15, 8, 0, 360, 2);      /* the clock face */
        ln(12, 15, 12, 9, 2);           /* the hour hand */
        ln(12, 15, 16, 17, 2);          /* the minute hand */
        arc(24, 15, 5, 305, 55, 2);     /* waves to the right */
        arc(24, 15, 10, 305, 55, 2);
        arc(24, 15, 15, 305, 55, 2);
        break;
    case I_TUNER:                       /* the aerial, the coil's turns, the capacitor with its arrow */
        ln(4, 1, 10, 8, 2);
        ln(16, 1, 10, 8, 2);
        ln(10, 1, 10, 17, 2);
        for (int i = 0; i < 4; i++)
            arc(14 + i * 6, 17, 3, 180, 360, 2);
        ln(35, 17, 39, 17, 2);
        ln(35, 17, 35, 21, 2);
        ln(29, 21, 40, 21, 2);
        ln(29, 25, 40, 25, 2);
        ln(35, 25, 35, 30, 2);
        ln(28, 30, 38, 15, 1);
        break;
    case I_BEACONS:                     /* a beacon broadcasting: a dot with waves each side */
        rect(18, 14, 4, 4, 2, 1);
        arc(20, 16, 6, 300, 60, 2);
        arc(20, 16, 11, 305, 55, 2);
        arc(20, 16, 16, 310, 50, 2);
        arc(20, 16, 6, 120, 240, 2);
        arc(20, 16, 11, 125, 235, 2);
        arc(20, 16, 16, 130, 230, 2);
        break;
    case I_SELCAL:                      /* two tone pulses of two tones, an alert ring in the gap */
        rect(3, 9, 5, 18, 2, 1);
        rect(10, 9, 5, 18, 2, 1);
        rect(25, 9, 5, 18, 2, 1);
        rect(32, 9, 5, 18, 2, 1);
        arc(20, 7, 5, 0, 360, 2);
        break;
    case I_ALE:                         /* two stations hailing: masts, a link, a two-way arrow */
        ln(7, 11, 3, 28, 2);            /* left mast */
        ln(7, 11, 11, 28, 2);
        ln(5, 20, 9, 20, 2);
        ln(33, 11, 29, 28, 2);          /* right mast */
        ln(33, 11, 37, 28, 2);
        ln(31, 20, 35, 20, 2);
        arc(7, 11, 5, 200, 340, 2);     /* each one calling */
        arc(33, 11, 5, 200, 340, 2);
        ln(11, 14, 29, 14, 2);          /* the link set up, both ways */
        ln(11, 14, 15, 11, 2);
        ln(11, 14, 15, 17, 2);
        ln(29, 14, 25, 11, 2);
        ln(29, 14, 25, 17, 2);
        break;
    case I_DSC:                         /* a life-buoy: a ring with four lashings (marine distress) */
        arc(20, 15, 12, 0, 360, 3);
        arc(20, 15, 6, 0, 360, 2);
        ln(20, 3, 20, 9, 2);
        ln(20, 21, 20, 27, 2);
        ln(8, 15, 14, 15, 2);
        ln(26, 15, 32, 15, 2);
        break;
    case I_NETVOICE:                    /* a globe, sound waves radiating from it (voice over a network) */
        arc(12, 15, 9, 0, 360, 2);      /* the globe */
        ln(3, 15, 21, 15, 1);           /* its equator */
        ln(12, 6, 12, 24, 1);           /* its meridian */
        arc(30, 15, 4, 120, 240, 2);    /* the voice: waves toward the globe */
        arc(30, 15, 8, 120, 240, 2);
        arc(30, 15, 12, 120, 240, 2);
        break;
    case I_LOG:                         /* a bound ledger: a spine, ruled rows, a tick column */
        rect(5, 2, 5, 27, 0, 1);        /* the bound spine */
        rect(10, 2, 26, 27, 2, 0);      /* the pages */
        ln(14, 9, 28, 9, 1);            /* entry rows */
        ln(14, 15, 28, 15, 1);
        ln(14, 21, 28, 21, 1);
        rect(30, 7, 3, 3, 0, 1);        /* the confirmation ticks */
        rect(30, 13, 3, 3, 0, 1);
        rect(30, 19, 3, 3, 0, 1);
        break;
    case I_LOGSEND:                     /* a certificate: a page, a wax seal and its ribbon */
        rect(6, 2, 24, 23, 2, 0);       /* the certificate page */
        ln(10, 8, 26, 8, 1);            /* lines of text */
        ln(10, 12, 26, 12, 1);
        ln(10, 16, 20, 16, 1);
        arc(13, 24, 5, 0, 360, 2);      /* the wax seal */
        ln(10, 28, 9, 33, 2);           /* the ribbon tails */
        ln(16, 28, 17, 33, 2);
        break;
    default:                            /* stacked cards */
        rect(10, 0, 26, 18, 2, 0);
        rect(6, 6, 26, 18, 2, 0);
        rect(2, 12, 26, 18, 2, 1);
        break;
    }
}

/* a folder: its tab and its body; what it holds is drawn in it (x 5 .. 34, y 11 .. 24) */
static void folder(void)
{
    rect(1, 7, 38, 21, 3, 0);
    ln(2, 8, 2, 4, 2);
    ln(2, 4, 13, 4, 2);
    ln(13, 4, 17, 7, 2);
}

static void draw_icon(enum icon ic)
{
    switch (ic) {
    case I_SCOPE:                       /* a spectrum's bars */
        for (int i = 0; i < 8; i++) {
            static const int hh[] = { 6, 10, 8, 22, 28, 14, 9, 5 };

            rect(2 + i * 5, 30 - hh[i], 3, hh[i], 0, 1);
        }
        ln(0, 30, 40, 30, 1);
        break;
    case I_AUDIO:                       /* a waveform */
        for (int i = 0; i < 8; i++) {
            static const int a[] = { 4, 10, 6, 13, 9, 12, 5, 3 };

            ln(2 + i * 5, 15 - a[i], 2 + i * 5, 15 + a[i], 2);
        }
        break;
    case I_VOICE:                       /* a microphone */
        rect(14, 0, 12, 20, 6, 0);
        arc(20, 14, 11, 0, 180, 2);
        ln(20, 25, 20, 30, 2);
        ln(13, 30, 27, 30, 2);
        break;
    case I_METER:                       /* three bars */
        for (int i = 0; i < 3; i++) {
            rect(2, 3 + i * 10, 36, 6, 1, 0);
            rect(2, 3 + i * 10, 10 + i * 8, 6, 1, 1);
        }
        break;
    case I_SWR:                         /* a dip */
        ln(2, 2, 2, 30, 1);
        ln(2, 30, 38, 30, 1);
        ln(4, 4, 14, 14, 2);
        ln(14, 14, 20, 26, 2);
        ln(20, 26, 26, 14, 2);
        ln(26, 14, 37, 4, 2);
        break;
    case I_MEMORY:                      /* a book */
        rect(8, 0, 24, 30, 2, 0);
        for (int y = 7; y < 28; y += 6)
            ln(13, y, 27, y, 2);
        break;
    case I_SCAN:                        /* round arrows */
        arc(20, 15, 12, 200, 340, 3);
        arc(20, 15, 12, 20, 160, 3);
        ln(31, 9, 33, 2, 3);
        ln(9, 21, 7, 28, 3);
        break;
    case I_MPAD:                        /* a note */
        rect(8, 0, 24, 30, 2, 0);
        ln(13, 8, 27, 8, 2);
        ln(13, 15, 27, 15, 2);
        ln(13, 22, 21, 22, 2);
        break;
    case I_RECORD:                      /* a cassette */
        rect(2, 4, 36, 24, 3, 0);
        arc(13, 15, 5, 0, 360, 2);
        arc(27, 15, 5, 0, 360, 2);
        break;
    case I_F_RADIO:                     /* a radio's front: the knob, two lines of its display */
        folder();
        arc(12, 18, 4, 0, 360, 2);
        ln(12, 18, 14, 16, 2);
        ln(21, 15, 32, 15, 2);
        ln(21, 21, 28, 21, 2);
        break;
    case I_F_DV:
        folder();
        text(10, 8, tr(STR_MENU_DV));
        break;
    case I_F_DIGITAL: {                 /* bits */
        static const int8_t pulse[] = { 6, 22, 11, 22, 11, 14, 17, 14, 17, 22, 23, 22, 23, 14, 29, 14, 29, 22, 33, 22 };

        folder();
        poly(pulse, 10, 2);
        break;
    }
    case I_F_CW:                        /* a dot, a dash, a dot */
        folder();
        rect(7, 16, 5, 5, 2, 1);
        rect(15, 16, 11, 5, 2, 1);
        rect(29, 16, 5, 5, 2, 1);
        break;
    case I_F_PACKET:                    /* a letter */
        folder();
        rect(10, 12, 20, 12, 1, 0);
        ln(11, 13, 20, 19, 2);
        ln(20, 19, 29, 13, 2);
        break;
    case I_F_LISTEN:                    /* headphones */
        folder();
        arc(20, 20, 8, 180, 360, 2);
        rect(10, 19, 4, 6, 1, 1);
        rect(26, 19, 4, 6, 1, 1);
        break;
    case I_F_FIELD:                     /* a tent */
        folder();
        ln(9, 24, 20, 12, 2);
        ln(20, 12, 31, 24, 2);
        ln(20, 18, 17, 24, 2);
        ln(20, 18, 23, 24, 2);
        break;
    case I_F_MAPS:                      /* a place marker */
        folder();
        arc(20, 15, 4, 150, 390, 2);
        ln(16, 17, 20, 24, 2);
        ln(24, 17, 20, 24, 2);
        break;
    case I_F_TOOLS:                     /* a spanner */
        folder();
        ln(12, 23, 23, 15, 3);
        arc(27, 13, 4, 20, 250, 2);
        break;
    case I_DVSETS:                      /* a small cog, "DV" beside it */
        arc(9, 15, 5, 0, 360, 3);
        for (int i = 0; i < 4; i++) {
            static const int dx[] = { 0, 8, 6, -6 }, dy[] = { -8, 0, 6, 6 };

            ln(9 + dx[i] * 6 / 8, 15 + dy[i] * 6 / 8, 9 + dx[i], 15 + dy[i], 3);
            ln(9 - dx[i] * 6 / 8, 15 - dy[i] * 6 / 8, 9 - dx[i], 15 - dy[i], 3);
        }
        text(19, 6, tr(STR_MENU_DV));
        break;
    case I_SET:                         /* a cog */
        arc(20, 15, 9, 0, 360, 4);
        for (int i = 0; i < 4; i++) {
            static const int dx[] = { 0, 13, 9, -9 }, dy[] = { -13, 0, 9, 9 };

            ln(20 + dx[i] * 10 / 13, 15 + dy[i] * 10 / 13, 20 + dx[i], 15 + dy[i], 4);
            ln(20 - dx[i] * 10 / 13, 15 - dy[i] * 10 / 13, 20 - dx[i], 15 - dy[i], 4);
        }
        break;
    case I_DVMEM:
        rect(6, 0, 28, 30, 2, 0);
        text(10, 6, tr(STR_MENU_DV));
        break;
    case I_CS:
        text(9, 6, tr(STR_MENU_CS));
        rect(4, 2, 32, 26, 4, 0);
        break;
    case I_CD:                          /* a list of calls */
        for (int i = 0; i < 4; i++) {
            rect(2, 2 + i * 7, 4, 4, 1, 1);
            ln(10, 4 + i * 7, 38, 4 + i * 7, 2);
        }
        break;
    case I_REPLY:                       /* a reply arrow */
        arc(22, 18, 10, 180, 360, 3);
        ln(32, 18, 32, 28, 3);
        ln(12, 18, 6, 12, 3);
        ln(12, 18, 18, 12, 3);
        break;
    case I_GW:                          /* a cloud */
        arc(14, 20, 8, 90, 270, 3);
        arc(22, 13, 9, 180, 360, 3);
        arc(28, 20, 8, 270, 90, 3);
        ln(14, 28, 28, 28, 3);
        break;
    case I_PICTURE:                     /* a frame and a hill */
        rect(2, 2, 36, 26, 2, 0);
        ln(6, 24, 16, 12, 2);
        ln(16, 12, 24, 20, 2);
        ln(24, 20, 28, 16, 2);
        ln(28, 16, 34, 24, 2);
        break;
    case I_GPS:                         /* a target */
        arc(20, 15, 11, 0, 360, 2);
        arc(20, 15, 4, 0, 360, 4);
        ln(20, 0, 20, 6, 2);
        ln(20, 24, 20, 30, 2);
        ln(5, 15, 11, 15, 2);
        ln(29, 15, 35, 15, 2);
        break;
    case I_DTMF:                        /* a keypad */
        for (int r = 0; r < 4; r++)
            for (int c = 0; c < 3; c++)
                rect(9 + c * 8, 1 + r * 7, 6, 5, 1, 1);
        break;
    case I_PRESET:                      /* stacked cards */
        rect(10, 0, 26, 18, 2, 0);
        rect(6, 6, 26, 18, 2, 0);
        rect(2, 12, 26, 18, 2, 1);
        break;
    case I_KEYER:                       /* a paddle from above: two levers, a base */
        rect(4, 20, 32, 10, 2, 1);
        ln(17, 20, 13, 2, 3);
        ln(23, 20, 27, 2, 3);
        break;
    default:
        draw_digi_icon(ic);
        break;
    }
}

static void on_icon_draw(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_target(e);
    lv_area_t a;
    int ic = (int)(intptr_t)lv_event_get_user_data(e);

    lv_obj_get_coords(o, &a);
    ilayer = lv_event_get_layer(e);
    ix = a.x1 + (lv_area_get_width(&a) - 40) / 2;
    iy = a.y1 + 10;
    icol = ui_c(lv_obj_has_flag(o, LV_OBJ_FLAG_USER_1) ? UI_FAINT : UI_CYAN);
    draw_icon((enum icon)ic);
}

/* The tiles that are not a mode's (menu_nav.c menu_modes has those, their
 * pictures digi_icon's): stock's of MENU, the folders, the folders'
 * settings. What sits where is menu_nav.c's menu_tiles, or the operator's
 * own menu. */
struct tile_def {
    uint8_t item;                       /* menu_nav.h: a page, MI_SCOPE, MI_CD */
    uint16_t name;                      /* lang.h */
    enum icon icon;
};

static const struct tile_def tile_defs[] = {
    { MI_SCOPE, STR_MENU_TILE_SCOPE, I_SCOPE }, { P_AUDIO, STR_MENU_TILE_AUDIO, I_AUDIO },
    { P_VMEM, STR_NAV_DIGI_VMEM, I_VOICE },     /* VOICE MEM: the voice memories (stock's VOICE) */
    { P_METER, STR_MENU_TILE_METER, I_METER }, { P_SWR, STR_MENU_TILE_SWR, I_SWR },
    { P_MEM, STR_MENU_TILE_MEMORY, I_MEMORY }, { P_SCAN, STR_MENU_TILE_SCAN, I_SCAN },
    { P_MPAD, STR_MENU_TILE_MPAD, I_MPAD }, { P_REC, STR_MENU_TILE_RECORD, I_RECORD },
    { P_SET, STR_MENU_TILE_SET, I_SET },
    { P_DVMEM, STR_MENU_TILE_DV_MEMORY, I_DVMEM }, { P_CS, STR_MENU_TILE_CS, I_CS }, { MI_CD, STR_MENU_TILE_CD, I_CD },
    { P_REPLY, STR_MENU_TILE_DV_A_RPLY, I_REPLY }, { P_HOTSPOT, STR_MENU_TILE_DV_GW, I_GW },
    { P_PIC, STR_MENU_TILE_PICTURE, I_PICTURE }, { P_GPS, STR_MENU_TILE_GPS, I_GPS },
    { P_DTMF, STR_MENU_TILE_DTMF, I_DTMF },
    /* the folders' settings: CW's keyer (SET > Keyer Set), DV's (its list of SET's DV pages) */
    { P_KEYSET, STR_MENU_TILE_KEYER, I_KEYER }, { P_DVSETS, STR_NAV_TILE_DVSETS, I_DVSETS },
    /* MENU's folders: their names are menu_nav.c's */
    { P_F_RADIO, 0, I_F_RADIO }, { P_F_DV, 0, I_F_DV }, { P_F_DIGITAL, 0, I_F_DIGITAL }, { P_F_CW, 0, I_F_CW },
    { P_F_PACKET, 0, I_F_PACKET }, { P_F_LISTEN, 0, I_F_LISTEN }, { P_F_FIELD, 0, I_F_FIELD },
    { P_F_MAPS, 0, I_F_MAPS }, { P_F_TOOLS, 0, I_F_TOOLS },
};

/* the operator's own menu (menu_lay.h, a heap block), 0: the built-in one.
 * A slot is menu_lay.h's: MENU's page, then the folders' */
static struct menu_lay *lay;

static int slot_item(int slot)
{
    return lay && slot >= 0 && slot < ML_SLOTS ? lay->at[slot] : ml_default_at(slot);
}

/* @item's line of tile_defs, 0 if it has none (a mode's tile, a SET page as a tile) */
static const struct tile_def *item_def(int item)
{
    for (unsigned i = 0; i < sizeof tile_defs / sizeof tile_defs[0]; i++)
        if (item != ML_NONE && tile_defs[i].item == item)
            return &tile_defs[i];
    return 0;
}

/* FUNCTION's rows */
enum { F_REF, F_AUTO_TS, F_APO, F_BEEP, F_CAPTURE, F_TRANSMIT, F_TX_MAX, F_TX_BATT, F_PTT_LOCK, F_BCL, F_XSPLIT, F_TOT,
       F_TX_DELAY, F_TX_DELAY_LAST = F_TX_DELAY + TXG_DLY_N - 1,    /* a row a band group (tx_guard.h) */
       F_VOX_GAIN, F_VOX_ANTI, F_VOX_DELAY,     /* VOX's (vox.h, #118); VOX itself: the VOX key */
       F_TXPROT, F_REGION, F_CLASS, F_RDS, F_FT8_BG, F_FT8_LOGASK, F_SCOPE_ID,
       F_SSB_SHAPE, F_CW_SHAPE, F_REPLAY, F_CIV_USB, F_CIV_ADDR, F_USB_AUDIO, F_WEB_PTT, F_PSKREP, F_HEARD,
       F_NEEDED, F_NEEDED_SND, F_NEEDED_AWARDS,   /* "is this station needed?" flags, alert, which awards (needed.h) */
#ifdef SBX_RX800
       F_RX800,                         /* 851..868 MHz receive-only build option (RX800=1, rx800.h) */
#endif
       F_FPGA, F_FPGA_RUN, F_FPGA_TX, F_EMG_KEY,
       F_TRACK, F_TRACK_IV, F_TRACK_FMT,
       F_DUP_AUTO, F_DUP_OFFSET,        /* FM/DV duplex (drivers/duplex.h) */
       /* Power Save (sleep.h, sleep_run.h, #127): last, so the rows above stay put */
       F_SLEEP, F_DIM, F_NAP_WIFI, F_NAP_BT, F_NAP_GPS,
       F_PIC_ALERT,                     /* a D-STAR picture comes in (pic_alert_ui.h) */
       F_CALL_ALERT,                    /* somebody calls us in a digital voice mode (call_alert_ui.h) */
       F_LOOKUP,                        /* the station page's LOOK UP online (lookup_net.h) */
       F_630M,                          /* 630 m Transmit (tx_guard.h): off, and a warning first */
       F_4M,                            /* 4 m Transmit (tx_guard.h): off, and a warning first */
       F_XVERT,                         /* the transverter in use: opens its page (xvert_ui.h) */
       F_LOGINS,                        /* its logins, typed here (lookup_ui.h) */
       F_MOD_IN,                        /* whose sound the PTT sends: MIC or USB (drivers/mod_in.h) */
       F_N };
/* stock's rows this firmware has nothing behind yet: greyed */
static const uint16_t func_not_yet[F_N] = {
#if !PSKREP_BUILD
    [F_PSKREP] = STR_MENU_PSKREPORTER,         /* not linked until there is RAM for it (pskrep.h) */
#endif
#if !HEARD_FETCH_WIRED
    [F_HEARD] = STR_MENU_HEARD_MAP,            /* the fetch is a stub: nothing would show (heard.h) */
#endif
};

/* TIME SET's rows: where the offset comes from (Manual, or Auto from the
 * GPS position: tz_clock.h), the offset, the zone Auto picked, then what
 * the clock is now and what it comes from (utc_clock.h) */
enum { T_MODE, T_OFFSET, T_ZONE, T_LOCAL, T_DATE, T_UTC, T_SYNC, T_NTP, T_N };

/* the QUICK MENU's items: in the digital voice modes these; in LSB and
 * USB ssb_rx.h's rows, SSB RX (SSB, DSB, ISB) and ISB Listen */
enum { Q_DASH, Q_HISTORY, Q_CALL, Q_TO_YOU, Q_N };

/* ------------------------------------------------------------ the pages */

/* the pages that are lists */
#define IS_LIST(p) ((p) == P_SET || (p) == P_QUICK || (p) == P_TIME || (p) == P_FUNC \
                    || (p) == P_DVM || (p) == P_MYST || (p) == P_KEYSET || (p) == P_AWARDSEL || (p) == P_DVSETS \
                    || (p) == P_APPSET)
/* MENU's own page and the folders': tiles (menu_nav.h's tile pages) */
#define IS_TILES(p) (menu_nav_tp(p) >= 0)
/* the lists whose rows' values the MAIN dial changes (a second touch: on,
 * again: off; TIME SET's UTC Offset alone, its own way: list_open) */
#define IS_EDIT(p) ((p) == P_TIME || (p) == P_KEYSET)

#define ROWS 4

static struct {
    enum page at, want;                 /* the page open; the one asked for (P_NONE + close) */
    enum page before;                   /* the last page for a bug report (menu_ui_page_before) */
    int close;                          /* asked to close */
    lv_obj_t *root, *page_no;
    int sel, top;                       /* a list's choice and first row shown */
    int dv;                             /* the radio in a digital voice mode */
    int n;                              /* a list's items */
    lv_obj_t *row[ROWS], *row_text[ROWS], *row_value[ROWS], *thumb;
    int list_x;                         /* a list's left edge */
    int edit;                           /* TIME SET: the value being changed by the MAIN dial */
    int dv_mode;                        /* DV MODES: the mode whose page is open (DVMODE_*) */
    int sub;                            /* a folder: its tile page shown, or asked for (0 ..) */
    int held;                           /* a tile held (what it is shown), not opened */
    /* how the page asked for (want) is come to, and where the pages open
     * were opened from: EXIT's way back (menu_nav.h) */
    int nav;
    struct menu_hist hist;
    struct menu_at back;                /* NAV_BACK: the page gone back to, as it is to be shown */
    int back_known;                     /* ... from pg.hist (taken out of it as the step is taken); 0: menu_nav.c's table */
    /* a page opened on its settings (menu_nav.h MENU_VIEW_SETUP, a row of
     * SET > App Settings): asked with the page (ask_view of ask_page), then
     * the page's while it is open (view) */
    int ask_view, view;
    enum page ask_page;
    int view_seen;                      /* ... and they were seen open: the page is left when they close */
    int top_row;                        /* the page asked (open_asked) is a list: the row to pick; below 1 the first */
    enum page wiz_to;                   /* the page the setup wizard handed over to (its way back: the wizard) */
    int wiz_back;                       /* the wizard opened again from that page: on the screen it left */
    int ed;                             /* MENU's and the folders' pages: being edited (EDIT) */
    int pick;                           /* ... the slot touched, waiting for its place; -1 none */
    int mark;                           /* MULTI's tile, a slot; -1 none */
    lv_obj_t *tile_obj[MENU_TILES];     /* the page's tiles, 0 an empty place */
} pg = { .pick = -1, .mark = -1 };

/* MULTI pressed over a page: let go within 1 s it opens the choice, held
 * it is EXIT */
static struct {
    int on;
    enum page at;                       /* the page it went down on */
    TickType_t down;
} multi;

static lv_obj_t *note;
static TickType_t note_at, note_for;

void menu_ui_note(const char *t)
{
    menu_ui_note_in(t, UI_CYAN);
}

static char note_last[96];
static unsigned note_seq;

const char *menu_ui_note_last(unsigned *seq)
{
    *seq = note_seq;
    return note_last;
}

void menu_ui_note_in(const char *t, uint32_t colour)
{
    lv_snprintf(note_last, sizeof note_last, "%s", t);
    note_seq++;
    if (note)
        lv_obj_delete(note);
    note = ui_box(lv_layer_top(), 0, 0, NOTE_W, 44);
    ui_panel_style(note, 8, UI_PANEL, UI_PANEL_HI, colour);
    lv_obj_t *l = ui_text(note, &ui_font_bold_16, UI_FG, t);
    note_for = pdMS_TO_TICKS(NOTE_MS);
    lv_obj_update_layout(note);
    if (lv_obj_get_width(l) > NOTE_W - 16) {    /* too long for a line of it: a wider box, as many as it takes */
        lv_obj_set_width(l, NOTE_WIDE - 20);
        lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_update_layout(note);
        lv_obj_set_size(note, NOTE_WIDE, lv_obj_get_height(l) + 20 > 44 ? lv_obj_get_height(l) + 20 : 44);
        note_for = pdMS_TO_TICKS(NOTE_LONG_MS);
    }
    lv_obj_center(l);
    lv_obj_align(note, LV_ALIGN_CENTER, 0, 0);
    note_at = xTaskGetTickCount();
}

/* how a page asked for is come to */
enum {
    NAV_OPEN,                           /* opened from the page shown (the radio's screen if none): EXIT comes back to it */
    NAV_KEEP,                           /* the same page built again; a folder's other page; the wizard again */
    NAV_TOP,                            /* the MENU and QUICK keys, the console's "ui open": nothing to come back to */
    NAV_BACK,                           /* EXIT's step: where the page open was opened from (pg.back) */
};

/* page @p opened from the one shown */
static void want(enum page p)
{
    pg.want = p;
    pg.nav = NAV_OPEN;
}

/* ... shown, without a step remembered */
static void want_keep(enum page p)
{
    pg.want = p;
    pg.nav = NAV_KEEP;
}

/* ... from nowhere: EXIT on it goes where menu_nav.c's table says */
static void want_top(enum page p)
{
    pg.want = p;
    pg.nav = NAV_TOP;
}

static void close_all(void)
{
    pg.close = 1;
}

void menu_ui_close(void)
{
    close_all();
}

/* a tile touched: what @item opens */
static void open_item(int item)
{
    if (item == ML_NONE)
        return;
    if (item == ML_SCOPE) {             /* the scope is on the main screen */
        close_all();
        return;
    }
    if (item == ML_CD) {
        close_all();
        call_ui_history_open();
        return;
    }
    want((enum page)item);              /* a folder on its first page, a list on its first row (nav_step) */
}

/* the first slot of the tile page shown, or asked for; -1 not a tile page */
static int tile_page(void)
{
    enum page p = pg.want != P_NONE ? pg.want : pg.at;

    if (pg.ed || !IS_TILES(p))
        return -1;
    return (menu_nav_tp(p) + (pg.sub > 0 && pg.sub < menu_nav_tp_n(p) ? pg.sub : 0)) * MENU_TILES;
}

static void on_tile(lv_event_t *e)
{
    int page = tile_page();

    if (pg.held) {                      /* held for what it is: let go, not opened */
        pg.held = 0;
        return;
    }
    pg.mark = -1;                       /* a finger: MULTI's mark goes */
    if (page >= 0)
        open_item(slot_item(page + (int)(intptr_t)lv_event_get_user_data(e)));
}

/* a page number under the tiles touched: the folder's page @p */
static void on_page_no(lv_event_t *e)
{
    pg.sub = (int)(intptr_t)lv_event_get_user_data(e);
    want_keep(pg.at);
}

/* the page @p's tile is on in the menu in use (the operator's own, else the
 * built-in one), *@sub the folder's tile page with it: where EXIT on @p
 * goes when it is not known where @p was opened from. A page with no tile:
 * as menu_nav.c's table says. */
static enum page home_of(enum page p, int *sub)
{
    enum page to = menu_nav_back(p);

    *sub = 0;
    if (!IS_TILES(to))
        return to;                      /* the radio's screen, SET's list, a SET page */
    for (int slot = 0; slot < ML_SLOTS; slot++)
        if (slot_item(slot) == (int)p) {
            to = menu_nav_tp_page(slot / MENU_TILES);
            *sub = slot / MENU_TILES - menu_nav_tp(to);
            return to;
        }
    if (menu_nav_item_tp(p) >= 0)       /* taken off its page: where it was */
        *sub = menu_nav_item_tp(p) - menu_nav_tp(to);
    return to;
}

/* EXIT, and every page's return key: back to the page this one was opened
 * from, on the tile page or the row it was left on; when that is not known
 * (the console's "ui open", back from a card app), where menu_nav.c says.
 * Only asked for here: the step is taken, and remembered as taken, when
 * the page changes (nav_step), so an EXIT that another page's opening
 * overtakes loses nothing. */
static void go_back(void)
{
    const struct menu_at *from = menu_hist_top(&pg.hist);
    enum page home;
    int row, sub;

    if (pg.wiz_to != P_NONE && pg.at == pg.wiz_to) {
        pg.wiz_to = P_NONE;             /* My Station or WLAN Set from the setup wizard: back to it */
        pg.wiz_back = 1;
        want_keep(P_SETUP);
        return;
    }
    if (menu_nav_closes(pg.at)) {       /* CLOCK: the radio's screen, wherever it was opened from */
        close_all();
        return;
    }
    if (from) {
        if (from->page == P_NONE) {     /* opened from the radio's screen (the SCAN key, FUNCTION's FILTERS) */
            close_all();
            return;
        }
        pg.back = *from;
        pg.back_known = 1;
        pg.want = (enum page)from->page;
        pg.nav = NAV_BACK;
        return;
    }
    home = home_of(pg.at, &sub);
    if (home == P_NONE) {
        close_all();
        return;
    }
    row = pg.at == P_DVMODE ? pg.dv_mode : menu_nav_back_row(pg.at);
    pg.back = (struct menu_at){ .page = (uint8_t)home, .sub = (uint8_t)sub,        /* back on the page with its tile */
                                .sel = (int16_t)(row >= 0 ? row : -1), .top = (int16_t)(row >= 0 ? row / ROWS * ROWS : 0) };
    pg.back_known = 0;
    pg.want = home;
    pg.nav = NAV_BACK;
}

static void on_return(lv_event_t *e)
{
    (void)e;
    go_back();
}

/* everything under the status bar, with a title bar */
static lv_obj_t *frame(int x, const char *title)
{
    lv_obj_t *root = ui_box(lv_layer_top(), x, TOP, LV_HOR_RES - x, LV_VER_RES - TOP), *bar, *l;

    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(root, ui_c(UI_BG0), 0);
    lv_obj_add_flag(root, LV_OBJ_FLAG_CLICKABLE);       /* touches stop here */
    if (x)
        lv_obj_set_style_border_side(root, LV_BORDER_SIDE_LEFT, 0);
    lv_obj_set_style_border_width(root, x ? 1 : 0, 0);
    lv_obj_set_style_border_color(root, ui_c(UI_CYAN), 0);
    bar = ui_box(root, 0, 0, LV_HOR_RES - x, BAR_H);
    ui_panel_style(bar, 0, UI_PANEL, UI_PANEL_HI, UI_EDGE);
    l = ui_text(bar, &ui_font_bold_16, UI_FG, title);
    lv_obj_align(l, LV_ALIGN_CENTER, 0, 0);
    pg.page_no = ui_text(bar, &ui_font_semi_14, UI_FG, "");
    lv_obj_align(pg.page_no, LV_ALIGN_RIGHT_MID, -10, 0);
    return root;
}

/* a key with the popups' look, @cb on a touch */
static lv_obj_t *key(lv_obj_t *parent, int x, int y, int w, int h, lv_event_cb_t cb, void *arg)
{
    lv_obj_t *k = ui_box(parent, x, y, w, h);

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, arg);
    return k;
}

/* A question over the page (SET > Function > FPGA's restart, TX on Test
 * FPGA's confirm): @text, a key @yes that runs @on_yes, and Cancel; with
 * @yes 0 only OK. A key closes it, and so does the page closing (EXIT).
 * Nothing under it can be touched while it is up. */
static lv_obj_t *ask_box;
static void (*ask_yes)(void);

static void ask_close(void)
{
    if (ask_box)
        lv_obj_delete_async(ask_box);   /* from its own key's event too */
    ask_box = 0;
    ask_yes = 0;
}

static void on_ask(lv_event_t *e)
{
    void (*yes)(void) = lv_event_get_user_data(e) ? ask_yes : 0;

    ask_close();
    if (yes)
        yes();
}

static void ask_tall(const char *text, const char *yes, void (*on_yes)(void), int h)
{
    lv_obj_t *box, *l, *k;

    ask_close();
    ask_box = ui_box(lv_layer_top(), 0, 0, LV_HOR_RES, LV_VER_RES);
    lv_obj_add_flag(ask_box, LV_OBJ_FLAG_CLICKABLE);    /* touches stop here */
    lv_obj_set_style_bg_opa(ask_box, LV_OPA_60, 0);
    lv_obj_set_style_bg_color(ask_box, ui_c(0x000000), 0);
    box = ui_box(ask_box, 0, 0, h > 156 ? 440 : 360, h);
    ui_panel_style(box, 8, UI_PANEL, UI_PANEL_HI, UI_AMBER);
    lv_obj_align(box, LV_ALIGN_CENTER, 0, 0);
    l = ui_text(box, &ui_font_bold_16, UI_FG, text);
    lv_obj_set_width(l, h > 156 ? 420 : 340);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 10);
    if (yes) {
        k = key(box, h > 156 ? 64 : 24, h - 48, 148, 38, on_ask, (void *)1);
        lv_obj_center(ui_text(k, &ui_font_bold_16, UI_FG, yes));
        k = key(box, h > 156 ? 228 : 188, h - 48, 148, 38, on_ask, 0);
        lv_obj_center(ui_text(k, &ui_font_bold_16, UI_FG, tr(STR_MENU_CANCEL)));
    } else {
        k = key(box, h > 156 ? 146 : 106, h - 48, 148, 38, on_ask, 0);
        lv_obj_center(ui_text(k, &ui_font_bold_16, UI_FG, tr(STR_MENU_OK)));
    }
    ask_yes = on_yes;
}

static void ask(const char *text, const char *yes, void (*on_yes)(void))
{
    ask_tall(text, yes, on_yes, 156);
}

static void open_update(void)
{
    menu_ui_ask(P_UPDATE, 0);
}

int menu_ui_update_said(const char *text, const char *open)
{
    if (ask_box)
        return -1;
    ask(text, open, open_update);
    return 0;
}

int menu_ui_yes(const char *text, const char *yes, void (*on_yes)(void))
{
    if (ask_box)
        return -1;
    ask(text, yes, on_yes);
    return 0;
}

static void build_gps(void)
{
    pg.root = frame(0, tr(STR_MENU_GPS));
    gps_ui_build(pg.root, BAR_H, go_back);
}

static void build_ref(void)
{
    pg.root = frame(0, tr(STR_MENU_REF_ADJUST));
    refcal_ui_build(pg.root, BAR_H, go_back);
}

static void build_wlan(void)
{
    pg.root = frame(0, tr(STR_MENU_WLAN_SET));
    wifi_ui_build(pg.root, BAR_H, go_back);
}

static void build_mem(void)
{
    pg.root = frame(0, tr(STR_MENU_MEMORY));
    memory_ui_build(pg.root, BAR_H, go_back, close_all);
}

static void build_scan(void)
{
    pg.root = frame(0, tr(STR_MENU_SCAN));
    scan_ui_build(pg.root, BAR_H, go_back, close_all);        /* back to MENU, as MEMORY */
}

static void build_mpad(void)
{
    pg.root = frame(0, tr(STR_MENU_MPAD));
    mpad_ui_build(pg.root, BAR_H, go_back, close_all);        /* back to MENU, as MEMORY */
}

static void build_meter(void)
{
    pg.root = frame(0, tr(STR_MENU_METER));
    meter_ui_build(pg.root, BAR_H, go_back);           /* back to MENU, as MEMORY */
}

static void build_swr(void)
{
    pg.root = frame(0, tr(STR_MENU_SWR));
    swr_ui_build(pg.root, BAR_H, go_back);             /* back to MENU, as MEMORY */
}

static void build_cw(void)
{
    pg.root = frame(0, tr(STR_MENU_CW));
    cw_ui_build(pg.root, BAR_H, go_back);
}

static void build_aprs(void)
{
    pg.root = frame(0, tr(STR_MENU_APRS));
    aprs_ui_build(pg.root, BAR_H, go_back);
}

static void stop_scout(void);

static void build_wspr(void)
{
    stop_scout();
    pg.root = frame(0, tr(STR_MENU_WSPR));
    wspr_ui_build(pg.root, BAR_H, go_back);   /* back where it was opened from */
}

static void build_bbs(void)
{
    pg.root = frame(0, tr(STR_MENU_BBS));
    bbs_ui_build(pg.root, BAR_H, go_back);
}

static void build_home(void)
{
    pg.root = frame(0, tr(STR_MENU_HOME));
    home_ui_build(pg.root, BAR_H, go_back);
}

/* MENU > TOOLS > DMM: a Bluetooth multimeter through a Wi-Fi bridge */
static void build_dmm(void)
{
    pg.root = frame(0, tr(STR_MENU_DMM));
    dmm_ui_build(pg.root, BAR_H, go_back);    /* back where it was opened from */
}

static void build_pota(void);
/* MENU > DV > RPT DIR: the nearest repeaters from your list (receive only) */
static void build_rptdir(void)
{
    pg.root = frame(0, tr(STR_MENU_RPTDIR));
    rptdir_ui_build(pg.root, BAR_H, go_back);   /* back where it was opened from */
}

/* MENU > DV > CODE PLUG: CODEPLUG.BIN's lists, a channel picked */
static void build_codeplug(void)
{
    pg.root = frame(0, tr(STR_MENU_CODEPLUG));
    cp_ui_build(pg.root, BAR_H, go_back);       /* back where it was opened from */
}

/* MENU > DV > NET VOICE: pick a voice network/room, listen (no TX key) */
static void build_net_voice(void)
{
    pg.root = frame(0, tr(STR_NAV_DIGI_NETVOICE));
    net_voice_ui_build(pg.root, BAR_H, go_back);        /* back where it was opened from */
}

/* MENU > RADIO > PRESETS: one-tap presets (tune and open a page; never transmit) */
static void build_presets(void)
{
    pg.root = frame(0, tr(STR_MENU_PRESETS));
    preset_ui_build(pg.root, BAR_H, go_back);   /* back where it was opened from */
}

/* MENU > RADIO > VOICE MEM: clips of the receive audio on the card (nothing transmits) */
static void build_vmem(void)
{
    pg.root = frame(0, tr(STR_MENU_VMEM));
    vmem_ui_build(pg.root, BAR_H, go_back);     /* back where it was opened from */
}

/* MENU > PACKET > PC TX: the PC's USB sound on the air (keys only
 * through usb_tx.c: the operator's touch, locked until its bench check) */
static void build_pctx(void)
{
    pg.root = frame(0, tr(STR_MENU_PCTX));
    usb_tx_ui_build(pg.root, BAR_H, go_back);   /* back where it was opened from */
}

/* MENU > TOOLS > APPS: the programs in \IC-705\APPS, START hands over */
static void build_apps(void)
{
    pg.root = frame(0, tr(STR_MENU_APPS));
    apps_ui_build(pg.root, BAR_H, go_back);     /* back where it was opened from */
}

/* MENU > FIELD > FIELD DAY: the log shared over Wi-Fi (never keys or tunes) */
static void build_fd(void)
{
    pg.root = frame(0, tr(STR_MENU_FIELD_DAY));
    fd_ui_build(pg.root, BAR_H, go_back);     /* back where it was opened from */
}

/* a page that is a card app (app_tiles.h: JS8, NAVTEX ..): started from here */
static void build_app(const struct app_tile *t)
{
    pg.root = frame(0, tr_id(t->title));
    /* where it was opened from, and on its settings if a row of App Settings asked */
    app_go_build(pg.root, BAR_H, go_back, t, menu_hist_from(&pg.hist), pg.view);
}

/* MENU > FIELD > CONTEST: Field Day and contest logging (never keys) */
static void build_contest(void)
{
    pg.root = frame(0, tr(STR_MENU_CONTEST));
    contest_ui_build(pg.root, BAR_H, go_back);    /* back where it was opened from */
}

/* MENU > FIELD > EMERGENCY: the go-kit page (receive and logging
 * only); its confirm screen first. Opened by the quick presses
 * (menu_ui_emergency), its CANCEL closes the menu instead of going back to
 * where it was opened from. */
static int emg_by_key;

static void build_emg(void)
{
    pg.root = frame(0, tr(STR_MENU_EMERGENCY));
    emg_ui_build(pg.root, BAR_H, go_back, close_all, emg_by_key);
    emg_by_key = 0;
}

void menu_ui_emergency(void)
{
    if (pg.at == P_EMG || pg.want == P_EMG)
        return;
    emg_by_key = 1;
    want(P_EMG);
}

/* MENU > DV > DR: D-STAR DR mode, FROM and TO (the PTT transmits) */
static void build_dr(void)
{
    pg.root = frame(0, tr(STR_MENU_DR));
    dr_ui_build(pg.root, BAR_H, go_back);
}

/* MENU > CW > CW MEM: the CW keyer's memories (SEND locked: no CW keying path yet) */
static void build_kmem(void)
{
    pg.root = frame(0, tr(STR_MENU_KEYER));
    kmem_ui_build(pg.root, BAR_H, go_back);
}

/* MENU > TOOLS > TUNER: the antenna tuner's carrier (TUNE locked: app/tuner.h) */
static void build_tuner(void)
{
    pg.root = frame(0, tr(STR_MENU_TUNER));
    tuner_ui_build(pg.root, BAR_H, go_back);
}

/* MENU > FIELD > POTA: POTA/SOTA activator and hunter (receive and logging only) */
static void build_pota(void)
{
    pg.root = frame(0, tr(STR_MENU_POTA));
    pota_ui_build(pg.root, BAR_H, go_back);   /* back where it was opened from */
}

/* SCOUT's MAP key: the CLOCK page (its return: the radio's screen, as from its tile) */
static void scout_map(void)
{
    want(P_WORLD);
}

/* MENU > MAPS > SCOUT: the FT8 band watch (receive only) */
static void build_scout(void)
{
    pg.root = frame(0, tr(STR_MENU_SCOUT));
    scout_ui_build(pg.root, BAR_H, go_back, scout_map);    /* back where it was opened from */
}

/* The FT8 and WSPR pages take the receiver: Scout stopped first, the
 * frequency and mode given back (scout_run.h) */
static void stop_scout(void)
{
    if (scout_run_running()) {
        scout_run_stop(SCOUT_END_FT8);
        menu_ui_note(tr(STR_MENU_SCOUT_STOPPED));
    }
}

/* MENU > MAPS > CLOCK: the world map; its return (and EXIT): the radio's screen */
static void build_world(void)
{
    pg.root = frame(0, tr(STR_MENU_CLOCK));
    world_ui_build(pg.root, BAR_H, go_back);
}

static void build_audio(void)
{
    pg.root = frame(0, tr(STR_MENU_AUDIO));
    audio_ui_build(pg.root, BAR_H, go_back);           /* back to MENU, as MEMORY */
}

static void build_rec(void)
{
    pg.root = frame(0, tr(STR_MENU_RECORD));
    rec_ui_build(pg.root, BAR_H, go_back);             /* back to MENU, as MEMORY */
}

static void build_cs(void)
{
    pg.root = frame(0, tr(STR_MENU_CS));
    cs_ui_build(pg.root, BAR_H, go_back);              /* back to MENU page 2, as GPS */
}

static void build_dvmem(void)
{
    pg.root = frame(0, tr(STR_MENU_DV_MEMORY));
    dvmem_ui_build(pg.root, BAR_H, go_back, close_all);       /* back to MENU page 2; used: closed */
}

static void build_pic(void)
{
    pg.root = frame(0, tr(STR_MENU_PICTURE));
    pic_ui_build(pg.root, BAR_H, go_back);              /* back to MENU page 2, as GPS */
}

/* MENU > DV > DV GW: the hotspot; its return: back where it was opened from */
static void build_hotspot(void)
{
    pg.root = frame(0, tr(STR_MENU_HOTSPOT));
    hotspot_ui_build(pg.root, BAR_H, go_back);
}

static void build_ft8(void)
{
    stop_scout();
    pg.root = frame(0, tr(STR_MENU_FT8));
    ft8_ui_build(pg.root, BAR_H, go_back);    /* back where it was opened from */
}

static void build_bt(void)
{
    pg.root = frame(0, tr(STR_MENU_BLUETOOTH_SET));
    bt_ui_build(pg.root, BAR_H, go_back);             /* its return: back to SET */
}

static void build_others(void)
{
    pg.root = frame(0, tr(STR_MENU_OTHERS));
    others_ui_build(pg.root, BAR_H, go_back);         /* its return: back to SET */
}

static void build_disp(void)
{
    pg.root = frame(0, tr(STR_MENU_DISPLAY));
    display_ui_build(pg.root, BAR_H, go_back);        /* its return: back to SET */
}

static void build_sd(void)
{
    pg.root = frame(0, tr(STR_MENU_SD_CARD));
    sdcard_ui_build(pg.root, BAR_H, go_back);         /* its return: back to SET */
}

/* QSO/RX Log's VIEW: the RX HISTORY, the menu closed (as the CD tile) */
static void log_view(void)
{
    close_all();
    call_ui_history_open();
}

static void build_log(void)
{
    pg.root = frame(0, tr(STR_MENU_QSO_RX_LOG));
    log_ui_build(pg.root, BAR_H, go_back, log_view);  /* its return: back to SET */
}

static void build_station(void)
{
    pg.root = frame(0, tr(STR_MENU_MY_STATION));
    station_ui_build(pg.root, BAR_H, go_back);        /* its return: back to SET */
}

/* the setup wizard's hand-over: My Station or WLAN Set, whose way back is
 * the wizard (go_back) */
static void wiz_open(enum page p)
{
    pg.wiz_to = p;
    want(p);
}

static void build_update(void)
{
    pg.root = frame(0, tr(STR_MENU_ONLINE_UPDATE));
    upd_ui_build(pg.root, BAR_H, go_back);            /* its return: back to SET */
}

/* a page a bug report can be about: not MENU or a folder, nor the pages it is asked from */
static int page_of_its_own(enum page p)
{
    return p != P_NONE && p != P_SET && p != P_SD && p != P_SYSCHK && !IS_TILES(p);
}

static void build_syschk(void)
{
    pg.root = frame(0, tr(STR_MENU_SYSTEM_CHECK));
    sys_check_ui_build(pg.root, BAR_H, go_back);      /* its return: back to SET */
}

static void build_setup(void)
{
    pg.root = frame(0, tr(STR_MENU_SETUP_WIZARD));
    setup_ui_build(pg.root, BAR_H, close_all, wiz_open, pg.wiz_back);     /* FINISH, SKIP: to the radio */
    pg.wiz_back = 0;
}

static void build_tone(void)
{
    pg.root = frame(0, tr(STR_MENU_TONE_CONTROL_TBW));
    tone_ui_build(pg.root, BAR_H, go_back);           /* its return: back to SET */
}

static void build_txeq(void)
{
    pg.root = frame(0, tr(STR_TXEQ_TITLE));
    txeq_ui_build(pg.root, BAR_H, go_back);           /* its return: back to TONE CONTROL/TBW */
}

static void build_xvert(void)
{
    pg.root = frame(0, tr(STR_XVERT_TITLE));
    xvert_ui_build(pg.root, BAR_H, go_back);          /* its return: back to FUNCTION */
}

static void to_net_voice(void)
{
    want(P_NETVOICE);
}

static void build_hspass(void)
{
    pg.root = frame(0, tr(STR_MENU_HOTSPOT_PASS));
    hsp_ui_build(pg.root, BAR_H, go_back, to_net_voice);
}

static void build_filters(void)
{
    pg.root = frame(0, tr(STR_FILTER_TITLE));
    filter_ui_build(pg.root, BAR_H, go_back);         /* its return: to the radio */
}

static void build_voice(void)
{
    pg.root = frame(0, tr(STR_MENU_VOICE_MODES));
    voice_ui_build(pg.root, BAR_H, go_back);          /* its return: back to SET */
}

static void build_conn(void)
{
    pg.root = frame(0, tr(STR_MENU_CONNECTORS));
    conn_ui_build(pg.root, BAR_H, go_back);           /* its return: back to SET */
}

static void build_dvmode(void)
{
    pg.root = frame(0, dvmode_ui_name(pg.dv_mode));
    dvmode_ui_build(pg.root, BAR_H, pg.dv_mode, go_back);
}

static void build_dvset(void)
{
    pg.root = frame(0, tr(STR_MENU_DV_SET));
    dv_set_ui_build(pg.root, BAR_H, go_back);         /* its return: back to SET */
}

static void build_dvrpt(void)
{
    pg.root = frame(0, tr(STR_MENU_DV_REPEATER_MONITOR));
    dv_rpt_ui_build(pg.root, BAR_H, go_back);         /* its return: back to SET */
}

static void build_reply(void)
{
    pg.root = frame(0, tr(STR_MENU_DV_AUTO_REPLY));
    dv_reply_ui_build(pg.root, BAR_H, go_back);        /* back to MENU page 2, as GPS */
}

static void build_dtmf(void)
{
    pg.root = frame(0, tr(STR_MENU_DTMF));
    dtmf_ui_build(pg.root, BAR_H, go_back);            /* back to MENU page 2, as GPS */
}

static void build_batt(void)
{
    pg.root = frame(0, tr(STR_MENU_BATTERY));
    battery_ui_build(pg.root, BAR_H, go_back);       /* its return: back to SET too */
}

/* a page that is a card app whose file is not on the card (apps.h) */
static int not_installed(enum page p)
{
    const struct app_tile *t = app_tile(p);

    return t && apps_there(app_tile_of(t->file)) == 0;
}

/* the page shows tiles that may be card apps: their files looked for, and
 * the page built again if the answer is not the one it was built with */
static unsigned tiles_seq;

static void look_for_apps(void)
{
    tiles_seq = apps_there_seq();
    apps_look();
}

enum { TILE_ON, TILE_OFF, TILE_NO_FILE };

/* tile @i of a page of 5 x 2 (MENU's, a folder's): @name under @icon; @off
 * TILE_OFF dimmed, TILE_NO_FILE too and "not installed" on it (its page
 * says what to copy); @cb on a touch */
static lv_obj_t *page_tile(int i, const char *name, enum icon icon, int off, lv_event_cb_t cb)
{
    lv_obj_t *t = key(pg.root, 6 + (i % 5) * 94, BAR_H + 6 + (i / 5) * 88, 88, 82, cb, (void *)(intptr_t)i), *l;

    if (off) {                          /* not there: dim, as stock's DTMF without a mic */
        ui_tile_style(t, UI_TILE_OFF);
        lv_obj_add_flag(t, LV_OBJ_FLAG_USER_1);
    }
    lv_obj_add_event_cb(t, on_icon_draw, LV_EVENT_DRAW_MAIN_END, (void *)(intptr_t)icon);
    l = ui_text(t, lv_strlen(name) > 7 ? &ui_font_semi_14 : &ui_font_bold_16, off ? UI_FAINT : UI_FG,
                name);                  /* "DV A-RPLY" fits */
    lv_obj_update_layout(l);
    if (lv_obj_get_width(l) > 86) {     /* a SET page's title: as much as fits */
        lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
        lv_obj_set_size(l, 84, 18);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    }
    lv_obj_align(l, LV_ALIGN_BOTTOM_MID, 0, off == TILE_NO_FILE ? -18 : -6);
    if (off == TILE_NO_FILE)
        lv_obj_align(ui_text(t, &ui_font_semi_14, UI_AMBER, tr(STR_APPS_NOT_INSTALLED_TILE)),
                     LV_ALIGN_BOTTOM_MID, 0, -2);
    return t;
}

static const char *item_name(int item);          /* below, with the modes' */
static enum icon item_icon(int item);
static void build_edit(int page);
static void on_edit(lv_event_t *e);

static int item_missing(int item)
{
    return item < P_N && not_installed((enum page)item);
}

/* the page numbers under the tiles, @n of them (a folder of one page:
 * none), @at the one shown, a touch each, 75 px apart, the last by the
 * return key; and the return key */
static void page_dots(int n, int at)
{
    int gap = n > 5 ? 60 : 75;

    if (n > 1 && (n - 1) * gap > 333 - 8)       /* the first one stays on the screen */
        gap = (333 - 8) / (n - 1);

    for (int p = 0; p < n && n > 1; p++) {
        int x = 333 - (n - 1 - p) * gap;
        lv_obj_t *c = ui_box(pg.root, x, 210, 34, 34), *l;
        char t[4];

        lv_obj_set_style_radius(c, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(c, ui_c(p == at ? UI_FG : UI_FAINT), 0);
        lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_ext_click_area(c, gap < 58 ? (gap - 34) / 2 : 12);
        lv_obj_add_event_cb(c, on_page_no, LV_EVENT_CLICKED, (void *)(intptr_t)p);
        lv_snprintf(t, sizeof t, "%d", p + 1);
        l = ui_text(c, &ui_font_bold_18, p == at ? UI_BG0 : UI_DIM, t);
        lv_obj_center(l);
    }
    ui_return_icon(key(pg.root, LV_HOR_RES - 10 - UI_POPUP_RETURN_W, 210, UI_POPUP_RETURN_W,
                       UI_POPUP_RETURN_H, on_return, 0));
}

/* EDIT, in the title bar's left */
static void edit_key(void)
{
    lv_obj_t *k = key(pg.root, 2, 1, 64, BAR_H - 2, on_edit, 0);

    lv_obj_set_ext_click_area(k, 5);
    lv_obj_center(ui_text(k, &ui_font_semi_14, UI_FG, tr(STR_MENU_ED_KEY)));
}

static int slot_there(int slot)
{
    return slot_item(slot) != ML_NONE;
}

/* MULTI's tile on the page, a slot; -1 none (it was left on another page) */
static int tile_picked(void)
{
    int page = tile_page(), slot = page < 0 ? -1 : pg.mark;

    return slot >= page && slot < page + MENU_TILES && slot >= 0 && slot_there(slot) ? slot : -1;
}

/* the tiles of the page shown: MULTI's in the current choice's look */
static void tiles_show(void)
{
    int slot = tile_picked();

    for (int i = 0; i < MENU_TILES; i++)
        if (pg.tile_obj[i])
            ui_tile_style(pg.tile_obj[i], slot >= 0 && slot % MENU_TILES == i ? UI_TILE_CYAN
                                          : lv_obj_has_flag(pg.tile_obj[i], LV_OBJ_FLAG_USER_1) ? UI_TILE_OFF : UI_TILE_NORMAL);
}

/* MULTI turned: the tile @by further, on the folder's next page after a page's last */
static void tiles_turn(int by)
{
    enum page p = pg.want != P_NONE ? pg.want : pg.at;
    int page = tile_page(), slot = tile_picked(), first = menu_nav_tp(p) * MENU_TILES;

    if (page < 0)
        return;
    if (slot < 0) {                     /* the first turn marks the page's first tile */
        slot = page - 1;
        by = by > 0 ? by : 1;
    }
    slot = menu_nav_tile_step(slot, by, first, menu_nav_tp_n(p) * MENU_TILES, slot_there);
    pg.mark = slot;
    if (slot >= page && slot < page + MENU_TILES) {
        if (pg.want == P_NONE)
            tiles_show();
    } else if (slot >= first) {
        pg.sub = (slot - first) / MENU_TILES;
        want_keep(p);
    }
}

/* MULTI pressed: the tile opens, as a touch on it */
static void tiles_push(void)
{
    int slot = tile_picked();

    if (pg.want != P_NONE)              /* its page is not drawn yet */
        return;
    if (slot < 0)
        tiles_turn(1);
    else
        open_item(slot_item(slot));
}

/* ---- the tiles' names and pictures: tile_defs', else a mode's (menu_nav.c) */

static enum icon digi_icon(enum page p)
{
    switch (p) {
    case P_FT8: return I_FT8;
    case P_CW: return I_CW;
    case P_RTTY: return I_RTTY;
    case P_PSK: return I_PSK;
    case P_OLIVIA: return I_OLIVIA;
    case P_JS8: return I_JS8;
    case P_JT9: return I_JT9;
    case P_P25TRUNK: return I_P25TRUNK;
    case P_CWSKIM: return I_CWSKIM;
    case P_NWRSAME: return I_NWRSAME;
    case P_WEFAX: return I_WEFAX;
    case P_XARA: return I_XARA;
    case P_HAMCLOCK: return I_HAMCLOCK;
    case P_FREEDV: return I_FREEDV;
    case P_MAP: return I_MAP;
    case P_PROP: return I_PROP;
    case P_DXC: return I_DXC;
    case P_MESH: return I_MESH;
    case P_CUBESAT: return I_CUBESAT;
    case P_PACKET: return I_PACKET;
    case P_MESSAGES: return I_MESSAGES;

    case P_NETVOICE: return I_NETVOICE;
    case P_NETS: return I_NETS;
    case P_WWV: return I_WWV;
    case P_BEACONS: return I_BEACONS;
    case P_SELCAL: return I_SELCAL;
    case P_ALE: return I_ALE;
    case P_DSC: return I_DSC;
    case P_WSPR: return I_WSPR;
    case P_HELL: return I_HELL;
    case P_SSTV: return I_SSTV;
    case P_NAVTEX: return I_NAVTEX;
    case P_ACARS: return I_PLANE;
    case P_APRS: return I_PIN;
    case P_AIS: return I_SHIP;
    case P_DPMR: return I_DPMR;
    case P_POCSAG: return I_PAGER;
    case P_BBS: return I_SERVER;
    case P_ARDOP: return I_ARQ;
    case P_WINLINK: return I_MAIL;
    case P_WLGW: return I_WLGW;
    case P_PCTX: return I_PC;
    case P_DR: return I_ROUTE;
    case P_HOME: return I_HOUSE;
    case P_WORLD: return I_CLOCK;
    case P_SAT: return I_SAT;
    case P_POTA: return I_TREE;
    case P_AWARDS: return I_AWARD;
    case P_LOGBOOK: return I_LOG;
    case P_LOGSEND: return I_LOGSEND;
    case P_SCOUT: return I_LENS;
    case P_FOX: return I_COMPASS;
    case P_RPTDIR: return I_TOWER;
    case P_ROUTE: return I_TRACK;
    case P_CODEPLUG: return I_CODEPLUG;
    case P_PRESETS: return I_PRESET;
    case P_WEATHER: return I_CLOUD;
    case P_CONTEST: return I_CUP;
    case P_FD: return I_TENT;
    case P_EMG: return I_WARN;
    case P_KEYER: return I_CWMEM;
    case P_TUNER: return I_TUNER;
    case P_MORSE: return I_MORSE;
    case P_DMM: return I_DMM;
    case P_APPS: return I_APPS;
    default: return I_DIGITAL;          /* a mode with no picture of its own: bits (none: test_menu_tiles.py) */
    }
}

/* the APPS list's rows (apps_ui.c): an app's picture at the row's left */
static void on_app_icon_draw(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_target(e);
    lv_area_t a;

    lv_obj_get_coords(o, &a);
    ilayer = lv_event_get_layer(e);
    ix = a.x1 + 4;
    iy = a.y1 + (lv_area_get_height(&a) - 30) / 2;
    icol = ui_c(UI_CYAN);
    draw_icon((enum icon)(uintptr_t)lv_event_get_user_data(e));
}

void menu_ui_app_icon(lv_obj_t *o, const char *file)
{
    const struct app_tile *t = app_tile_at(app_tile_of(file));

    lv_obj_remove_event_cb(o, on_app_icon_draw);        /* the row's app before, if any */
    lv_obj_add_event_cb(o, on_app_icon_draw, LV_EVENT_DRAW_MAIN_END,
                        (void *)(uintptr_t)(t ? digi_icon((enum page)t->page) : I_APPS));
}

/* the name on a mode's tile, row @r of menu_modes: its own; shorter where
 * it would not fit, and not its folder's over again (CW's CW page is the
 * DECODER, PACKET's PACKET page the MONITOR: two tiles of one name open
 * one page, tools/test_menu_tiles.py) */
static const char *mode_tile_name(int r)
{
    enum page p = menu_modes[r].page;

    return p == P_WLGW ? tr(STR_NAV_DIGI_TILE_WLGW) : p == P_KEYER ? tr(STR_NAV_DIGI_TILE_KEYER)
           : p == P_CW ? tr(STR_NAV_DIGI_TILE_CW) : p == P_PACKET ? tr(STR_NAV_DIGI_TILE_PACKET)
           : tr_id(menu_modes[r].name);
}

static int mode_row(int item)
{
    for (int r = 0; r < MENU_MODES_N && item != ML_NONE; r++)
        if ((int)menu_modes[r].page == item)
            return r;
    return -1;
}

/* the name on @item's tile: the one given (EDIT, RENAME), else its own: a
 * folder's, tile_defs', a mode's; a SET page's: its title */
static const char *item_name(int item)
{
    const struct menu_folder *f = item < P_N ? menu_nav_folder((enum page)item) : 0;
    const struct tile_def *d = item_def(item);
    const char *own = lay ? ml_name(lay, item) : 0;
    int r = mode_row(item);

    if (own)
        return own;
    if (f)
        return tr_id(f->name);
    if (d)
        return tr_id(d->name);
    return r >= 0 ? mode_tile_name(r) : menu_nav_name((enum page)item);
}

static enum icon item_icon(int item)
{
    const struct tile_def *d = item_def(item);

    return d ? d->icon : mode_row(item) >= 0 ? digi_icon((enum page)item) : I_SET;
}

/* what @item is, for its tile held: a folder's, a mode's (menu_nav.c), DV's
 * SETTINGS; 0 for a tile that says it all (SCOPE, SET) */
static const char *item_what(int item)
{
    const struct menu_folder *f = item < P_N ? menu_nav_folder((enum page)item) : 0;
    int r = mode_row(item);

    return f ? tr_id(f->what) : r >= 0 ? tr_id(menu_modes[r].what) : item == P_DVSETS ? tr(STR_NAV_DVSETS_WHAT) : 0;
}

/* a tile held: what it is, over the page; let go, it is not opened */
static void on_tile_hold(lv_event_t *e)
{
    int page = tile_page(), item = page < 0 ? ML_NONE : slot_item(page + (int)(intptr_t)lv_event_get_user_data(e));
    int r = mode_row(item);
    const char *what = item_what(item);
    char t[128];

    if (!what)
        return;
    pg.held = 1;
    lv_snprintf(t, sizeof t, "%s: %s", r >= 0 ? tr_id(menu_modes[r].name) : item_name(item), what);
    menu_ui_note(t);
    lv_obj_set_size(note, 440, 64);
    lv_obj_align(note, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_width(lv_obj_get_child(note, 0), 420);
    lv_label_set_long_mode(lv_obj_get_child(note, 0), LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(lv_obj_get_child(note, 0), LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(lv_obj_get_child(note, 0));
}

static void on_tile_press(lv_event_t *e)
{
    (void)e;
    pg.held = 0;
}

/* ---- MENU's own page and a folder's: the tiles of the page shown
 * (menu_nav.c's, or the operator's own menu), the folder's page numbers
 * under them when it has two */
static void build_tiles(void)
{
    const struct menu_folder *f = menu_nav_folder(pg.at);
    int n = menu_nav_tp_n(pg.at), page;
    char t[16];

    if (pg.sub < 0 || pg.sub >= n)
        pg.sub = 0;
    page = (menu_nav_tp(pg.at) + pg.sub) * MENU_TILES;
    memset(pg.tile_obj, 0, sizeof pg.tile_obj);
    pg.held = 0;
    if (pg.ed) {
        build_edit(page / MENU_TILES);
        return;
    }
    pg.root = frame(0, f ? item_name(pg.at) : tr(STR_MENU_MENU));
    if (n > 1) {
        lv_snprintf(t, sizeof t, "%d/%d", pg.sub + 1, n);
        lv_label_set_text(pg.page_no, t);
    }
    for (int i = 0; i < MENU_TILES; i++) {
        int item = slot_item(page + i);
        lv_obj_t *k;

        if (item == ML_NONE)
            continue;                   /* the page's empty places: no tile */
        k = page_tile(i, item_name(item), item_icon(item), item_missing(item) ? TILE_NO_FILE : TILE_ON, on_tile);
        pg.tile_obj[i] = k;
        lv_obj_add_event_cb(k, on_tile_press, LV_EVENT_PRESSED, 0);
        lv_obj_add_event_cb(k, on_tile_hold, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)i);
    }
    tiles_show();
    page_dots(n, pg.sub);
    look_for_apps();
    edit_key();
}

/* ---- EDIT: MENU's and the folders' icons moved, renamed, taken off, put
 * on (menu_lay.h). The pages as one row, MENU's then each folder's: an
 * icon touched is picked, the next place touched changes places with it,
 * on any page. Written to the card when the edit ends (menu_card.h). */

static int lay_changed;                 /* since EDIT: to be saved */
static int lay_save;                    /* the save waits for the card's last one */
static lv_obj_t *ed_over;               /* the keyboard, or the list of what can go here */
static lv_obj_t *ed_ta;                 /* ... the keyboard's text */
static int add_page;                    /* ... the list's page */

/* the tile page shown, of menu_nav.h's row of them */
static int ed_page(void)
{
    enum page p = pg.want != P_NONE && IS_TILES(pg.want) ? pg.want : pg.at;

    return menu_nav_tp(p) + (pg.sub > 0 && pg.sub < menu_nav_tp_n(p) ? pg.sub : 0);
}

/* tile page @p shown, after the last the first: MENU's, or a folder's */
static void ed_go(int p)
{
    enum page to;

    p = p < 0 ? ML_PAGES - 1 : p >= ML_PAGES ? 0 : p;
    to = menu_nav_tp_page(p);
    pg.sub = p - menu_nav_tp(to);
    want_keep(to);
}

static void ed_again(void)
{
    ed_go(ed_page());
}

static void on_edit(lv_event_t *e)
{
    (void)e;
    if (!lay) {
        if (!heap_room(sizeof *lay) || !(lay = pvPortMalloc(sizeof *lay))) {
            lay = 0;
            menu_ui_note(tr(STR_MENU_ED_NO_ROOM));
            return;
        }
        ml_default(lay);
    }
    pg.ed = 1;
    pg.pick = -1;
    ed_again();
}

/* DONE, EXIT, or another page opened */
static void ed_end(void)
{
    pg.ed = 0;
    pg.pick = -1;
    if (lay_changed)
        lay_save = 1;
    lay_changed = 0;
    if (lay && ml_is_default(lay)) {
        vPortFree(lay);
        lay = 0;
    }
}

static void ed_over_close(void)
{
    if (ed_over)
        lv_obj_delete_async(ed_over);   /* from its own key's event too */
    ed_over = ed_ta = 0;
}

/* what a change came to: shown, or why not */
static void ed_did(int r)
{
    if (r) {
        menu_ui_note(r == ML_E_SET ? tr(STR_MENU_ED_SET) : r == ML_E_FOLDER ? tr(STR_MENU_ED_FOLDER)
                     : r == ML_E_FULL ? tr(STR_MENU_ED_FULL) : tr(STR_MENU_ED_NAME));
        return;
    }
    lay_changed = 1;
    pg.pick = -1;
    ed_again();
}

static lv_obj_t *ed_key(lv_obj_t *o, int x, int w, const char *t, lv_event_cb_t cb, int arg)
{
    lv_obj_t *k = key(o, x, 210, w, 34, cb, (void *)(intptr_t)arg);

    lv_obj_center(ui_text(k, lv_strlen(t) > 7 ? &ui_font_semi_14 : &ui_font_bold_16, UI_FG, t));
    return k;
}

/* over the page, from the title bar down; touches stop here */
static lv_obj_t *ed_panel(const char *title)
{
    ed_over_close();
    ed_over = ui_box(pg.root, 0, BAR_H, LV_HOR_RES, LV_VER_RES - TOP - BAR_H);
    ui_panel_style(ed_over, 0, UI_PANEL, UI_PANEL_HI, UI_EDGE);
    lv_obj_add_flag(ed_over, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(ui_text(ed_over, &ui_font_semi_14, UI_DIM, title), 10, 4);
    return ed_over;
}

/* ---- an empty place touched: everything that can go there, those on no
 * page first */
#define ADD_COLS 4
#define ADD_N    16                     /* a page of the list */

static void open_add(void);

static void on_add(lv_event_t *e)
{
    int r = ml_put(lay, pg.pick, (int)(intptr_t)lv_event_get_user_data(e));

    ed_over_close();
    ed_did(r);
}

static void on_add_page(lv_event_t *e)
{
    int by = (int)(intptr_t)lv_event_get_user_data(e);

    if (by) {
        add_page += by;
        open_add();
        return;
    }
    ed_over_close();
    pg.pick = -1;
}

static void open_add(void)
{
    uint8_t list[ML_ITEMS_MAX];
    int n = ml_list(lay, list), pages = (n + ADD_N - 1) / ADD_N;
    lv_obj_t *o = ed_panel(tr(STR_MENU_ED_ADD));
    char t[12];

    add_page = add_page < 0 ? pages - 1 : add_page >= pages ? 0 : add_page;
    for (int i = 0; i < ADD_N && add_page * ADD_N + i < n; i++) {
        int item = list[add_page * ADD_N + i];
        lv_obj_t *k = key(o, 6 + i % ADD_COLS * 118, 24 + i / ADD_COLS * 40, 114, 36, on_add,
                          (void *)(intptr_t)item), *l;

        l = ui_text(k, &ui_font_semi_14, ml_placed(lay, item) ? UI_DIM : UI_FG, item_name(item));
        lv_obj_set_width(l, 108);
        lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
        lv_obj_set_height(l, 18);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_center(l);
    }
    lv_snprintf(t, sizeof t, "%d/%d", add_page + 1, pages);
    lv_obj_align(ui_text(o, &ui_font_semi_14, UI_FG, t), LV_ALIGN_TOP_RIGHT, -10, 4);
    lv_obj_set_y(ed_key(o, 6, 60, "<", on_add_page, -1), 188);
    lv_obj_set_y(ed_key(o, 72, 60, ">", on_add_page, 1), 188);
    lv_obj_set_y(ed_key(o, 360, 114, tr(STR_MENU_CANCEL), on_add_page, 0), 188);
}

/* ---- RENAME's keyboard; a PC's keys on the web page type small letters too */
static const char *const ed_map[] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", LV_SYMBOL_BACKSPACE, "\n",
    "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "/", "\n",
    "A", "S", "D", "F", "G", "H", "J", "K", "L", "-", "\n",
    "Z", "X", "C", "V", "B", "N", "M", "+", ".", "\n",
    LV_SYMBOL_CLOSE, LV_SYMBOL_LEFT, " ", LV_SYMBOL_RIGHT, LV_SYMBOL_OK, "",
};

static const lv_buttonmatrix_ctrl_t ed_ctrl[] = {
    4, 4, 4, 4, 4, 4, 4, 4, 4, 4, LV_BUTTONMATRIX_CTRL_CHECKED | 6,
    4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4,
    4, 4, 4, 4, 4, 4, 4, 4, 4, 4,
    4, 4, 4, 4, 4, 4, 4, 4, 4,
    LV_KEYBOARD_CTRL_BUTTON_FLAGS | 3, LV_BUTTONMATRIX_CTRL_CHECKED | 2, 4,
    LV_BUTTONMATRIX_CTRL_CHECKED | 2, LV_KEYBOARD_CTRL_BUTTON_FLAGS | 3,
};

static void on_ed_kbd(lv_event_t *e)
{
    int r;

    if (!ed_ta || pg.pick < 0)
        return;
    if (lv_event_get_code(e) == LV_EVENT_CANCEL) {
        ed_over_close();
        return;
    }
    r = ml_rename(lay, slot_item(pg.pick), lv_textarea_get_text(ed_ta));
    if (!r)
        ed_over_close();
    ed_did(r);
}

static void on_ed_rename(lv_event_t *e)
{
    const char *was;
    lv_obj_t *o, *kb;
    int ascii = 1;

    (void)e;
    if (pg.pick < 0) {
        menu_ui_note(tr(STR_MENU_ED_PICK));
        return;
    }
    was = item_name(slot_item(pg.pick));
    for (const char *c = was; *c; c++)
        ascii &= *c >= 0x20 && *c <= 0x7E;
    o = ed_panel(tr(STR_MENU_ED_NAME));
    ed_ta = lv_textarea_create(o);
    lv_textarea_set_one_line(ed_ta, true);
    lv_textarea_set_max_length(ed_ta, ML_NAME_MAX);
    lv_textarea_set_text(ed_ta, ascii ? was : "");
    lv_obj_set_style_text_font(ed_ta, &ui_font_bold_16, 0);
    lv_obj_set_size(ed_ta, LV_HOR_RES - 20, 36);
    lv_obj_set_pos(ed_ta, 10, 24);
    kb = lv_keyboard_create(o);
    ui_keyboard_look(kb);
    lv_keyboard_set_map(kb, LV_KEYBOARD_MODE_USER_1, ed_map, ed_ctrl);
    lv_keyboard_set_mode(kb, LV_KEYBOARD_MODE_USER_1);
    lv_obj_set_size(kb, LV_HOR_RES, LV_VER_RES - TOP - BAR_H - 66);
    lv_obj_align(kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_keyboard_set_textarea(kb, ed_ta);
    web_kbd_enter_ok(kb);               /* its OK sends nothing (web_kbd_lv.h) */
    lv_obj_add_event_cb(kb, on_ed_kbd, LV_EVENT_READY, 0);
    lv_obj_add_event_cb(kb, on_ed_kbd, LV_EVENT_CANCEL, 0);
}

/* ---- the page being edited */
static void on_ed_tile(lv_event_t *e)
{
    int slot = ed_page() * MENU_TILES + (int)(intptr_t)lv_event_get_user_data(e);

    if (pg.pick == slot) {
        pg.pick = -1;                   /* touched again: let go */
        ed_again();
    } else if (pg.pick >= 0) {
        ed_did(ml_swap(lay, pg.pick, slot));
    } else {
        pg.pick = slot;
        if (slot_item(slot) == ML_NONE) {
            add_page = 0;
            open_add();
        } else {
            ed_again();
        }
    }
}

static void on_ed_remove(lv_event_t *e)
{
    (void)e;
    if (pg.pick < 0)
        menu_ui_note(tr(STR_MENU_ED_PICK));
    else
        ed_did(ml_put(lay, pg.pick, ML_NONE));
}

static void ed_reset(void)
{
    if (!pg.ed || !lay)
        return;
    ml_default(lay);
    ed_did(0);
}

static void on_ed_reset(lv_event_t *e)
{
    (void)e;
    ask(tr(STR_MENU_ED_RESET_ASK), tr(STR_MENU_ED_RESET), ed_reset);
}

static void on_ed_step(lv_event_t *e)
{
    ed_go(ed_page() + (int)(intptr_t)lv_event_get_user_data(e));
}

static void ed_done(void)
{
    int p = ed_page();

    ed_end();
    ed_go(p);
}

static void on_ed_done(lv_event_t *e)
{
    (void)e;
    ed_done();
}

/* the name of tile page @page in EDIT: "MENU", a folder's, its page number
 * after it when it has two */
static void ed_page_name(char *t, int size, int page)
{
    enum page p = menu_nav_tp_page(page);

    if (menu_nav_tp_n(p) > 1)
        lv_snprintf(t, size, "%s %d", menu_nav_folder(p) ? item_name(p) : tr(STR_MENU_MENU), page - menu_nav_tp(p) + 1);
    else
        lv_snprintf(t, size, "%s", menu_nav_folder(p) ? item_name(p) : tr(STR_MENU_MENU));
}

static void build_edit(int page)
{
    char t[48];

    pg.root = frame(0, pg.pick >= 0 ? tr(STR_MENU_ED_PLACE) : tr(STR_MENU_ED_HOW));
    ed_page_name(t, sizeof t, page);
    lv_label_set_text(pg.page_no, t);
    for (int i = 0; i < MENU_TILES; i++) {
        int slot = page * MENU_TILES + i, item = slot_item(slot);
        lv_obj_t *k;

        if (item == ML_NONE) {
            k = key(pg.root, 6 + (i % 5) * 94, BAR_H + 6 + (i / 5) * 88, 88, 82, on_ed_tile, (void *)(intptr_t)i);
            ui_tile_style(k, UI_TILE_OFF);
            lv_obj_center(ui_text(k, &ui_font_bold_18, UI_DIM, "+"));
        } else {
            k = page_tile(i, item_name(item), item_icon(item), TILE_ON, on_ed_tile);
        }
        if (slot == pg.pick)
            ui_tile_style(k, UI_TILE_AMBER);
    }
    ed_key(pg.root, 4, 42, "<", on_ed_step, -1);
    ed_key(pg.root, 50, 42, ">", on_ed_step, 1);
    ed_key(pg.root, 98, 94, tr(STR_MENU_ED_RENAME), on_ed_rename, 0);
    ed_key(pg.root, 196, 94, tr(STR_MENU_ED_REMOVE), on_ed_remove, 0);
    ed_key(pg.root, 294, 84, tr(STR_MENU_ED_RESET), on_ed_reset, 0);
    ed_key(pg.root, 382, 94, tr(STR_MENU_ED_DONE), on_ed_done, 0);
}

/* EXIT while editing: what is open first, then the icon picked, then done */
static void ed_back(void)
{
    if (ed_over) {
        if (!ed_ta)
            pg.pick = -1;               /* (the list was for an empty place) */
        ed_over_close();
    } else if (pg.pick >= 0) {
        pg.pick = -1;
        ed_again();
    } else {
        ed_done();
    }
}

/* often: the menu read at start taken, an edit's menu to the card */
static void lay_poll(void)
{
    struct menu_lay *l = menu_card_take();
    int r;

    if (l && lay)
        vPortFree(l);                   /* edited already: that one stays */
    else if (l) {
        lay = l;
        if (pg.want == P_NONE && !pg.close && IS_TILES(pg.at))
            want_keep(pg.at);           /* the tiles again, as the card's menu has them */
    }
    if (lay_save && (r = menu_card_save(lay))) {
        lay_save = 0;
        if (r < 0)
            menu_ui_note(tr(STR_MENU_ED_NOT_SAVED));
    }
    if ((r = menu_card_said()))
        menu_ui_note(r > 0 ? tr(STR_MENU_ED_SAVED) : tr(STR_MENU_ED_NOT_SAVED));
}

/* the MAIN dial on a folder of two pages: @steps pages on, or back, the
 * first and the last staying */
static void sub_turn(int steps)
{
    int n = menu_nav_tp_n(pg.at), to = pg.sub + steps;

    to = to < 0 ? 0 : to >= n ? n - 1 : to;
    if (to != pg.sub) {
        pg.sub = to;
        want_keep(pg.at);
    }
}

/* ---- the lists (SET, QUICK MENU): four rows, the up / down / return column */

/* the band plans the screen may choose now (menu_nav_region's @may) */
static unsigned region_may(void)
{
    unsigned m = 0;

    for (int r = 0; r < TXG_REGION_N; r++)
        if (!tx_guard_region_may(r, 0))
            m |= MENU_REGION_MAY(r);
    return m;
}

static void list_move(int by)
{
    pg.edit = 0;                        /* TIME SET: off the offset, it stops */
    pg.sel += by;
    if (pg.sel >= pg.n)
        pg.sel = pg.n - 1;
    if (pg.sel < 0)
        pg.sel = 0;
    /* a page of four at a time, as stock */
    pg.top = pg.sel / ROWS * ROWS;
}

static const char *quick_name(int i)
{
    return i == Q_DASH ? tr(STR_CALL_DASH) : i == Q_HISTORY ? tr(STR_MENU_RX_HISTORY) : i == Q_CALL ? tr(STR_MENU_CALL_DISPLAY) : tr(STR_CALLTO_QUICK);
}

/* the QUICK MENU in LSB and USB: DSB and ISB (ssb_rx.h, docs/DSB_ISB.md) */
static int quick_ssb(void)
{
    return radio.rx && (radio.mode == RADIO_LSB || radio.mode == RADIO_USB);
}

/* its row @i: the name, the value into @t; 1 when greyed (stock's DSP
 * program; ISB Listen outside ISB) */
static int quick_ssb_row(int i, const char **name, char *t, int size)
{
    static const char *const how[SSBRX_N] = { "SSB", "DSB", "ISB" };
    int l = ssb_rx_listen();

    if (i == SSBRX_ROW_RX) {
        *name = tr(STR_MENU_SSB_RX);
        lv_snprintf(t, size, "%s", how[ssb_rx_how()]);
        return !dsp_from_sd;
    }
    if (i == SSBRX_ROW_OTHER) {
        *name = tr(STR_MENU_ISB_OTHER);
        lv_snprintf(t, size, "%s", ssb_rx_other() ? "PC" : tr(STR_BT_OFF_2));
        return !dsp_from_sd || ssb_rx_how() != SSBRX_ISB;
    }
    *name = tr(STR_MENU_ISB_LISTEN);
    lv_snprintf(t, size, "%s", l == SSBRX_UPPER ? "USB" : l == SSBRX_LOWER ? "LSB" : tr(STR_MENU_ISB_BOTH));
    return !dsp_from_sd || ssb_rx_how() != SSBRX_ISB;
}

/* a row touched: the next value; the words sent again (radio_poll) */
static void quick_ssb_open(int i)
{
    if (!quick_ssb()) {
        menu_ui_note(tr(STR_MENU_SSB_RX_ONLY_SSB));
        return;
    }
    if (!dsp_from_sd) {
        menu_ui_note(tr(STR_MENU_SSB_RX_NEEDS_DSP));
        return;
    }
    if (ssb_rx_touch(i, dsp_from_sd)) {
        menu_ui_note(tr(STR_MENU_SSB_RX_NOT_KEYED));
        return;
    }
    radio_want_passband = 1;            /* radio_poll(): the filter's words, with DSB's or ISB's */
    LOGI("SSB RX %d, ISB listen %d, other side %d (QUICK)", ssb_rx_how(), ssb_rx_listen(), ssb_rx_other());
    if (i != SSBRX_ROW_LISTEN && tx_guard_rx_only())    /* ISB while locked; DSB transmits */
        menu_ui_note(tr(STR_MENU_SSB_RX_RX_ONLY));
}

/* a hand on the radio chose this row, not the console's "ui touch" */
int menu_ui_by_hand(void)
{
    return tx_guard_touched_within(TX_ENABLE_HAND_MS);
}

/* SET > Function > FPGA (fpga_choice.h): what runs now */
static int fpga_running(void)
{
    return radio_fpga_ours ? FPGA_OURS : FPGA_STOCK;
}

/* ... and is it the release's design (tx_guard.h TXG_FPGA_RELEASE)? */
static int fpga_run_release(void)
{
    return tx_guard_test_fpga_state() == TXG_FPGA_RELEASE;
}

/* is FPGATEST.BIN on the card, the next start's, the release's: as last
 * looked at, else as what runs from it now */
static int fpga_next_release(void)
{
    int r = dsp_files_ours_release();

    return r >= 0 ? r : fpga_run_release();
}

/* the prompt's Restart: as the console's "restart" (the setting saved) */
static void fpga_restart(void)
{
    LOGW("restart asked (SET > Function > FPGA)");
    menu_ui_note(tr(STR_MENU_RESTARTING));
    remote_task_restart();
}

/* SET > Function > FPGA and FPGA Running picked: what they say waits for
 * a look at the card (dsp_files_look), as FPGATEST.BIN may have been put
 * there since the start (found 2026-12-19, int16.3: "not on the card"
 * until a restart); FPGA_LOOK_MS at most, then what is known is said */
#define FPGA_LOOK_MS 1000
static struct {
    int on, item;                       /* F_FPGA or F_FPGA_RUN */
    unsigned ask;                       /* dsp_files_look's number */
    TickType_t at;
    enum page page;                     /* said only if still open */
} fpga_look;

static void fpga_say(int item);

static void fpga_look_for(int item)
{
    fpga_look.item = item;
    fpga_look.page = pg.at;
    fpga_look.at = xTaskGetTickCount();
    fpga_look.ask = dsp_files_look();
    fpga_look.on = 1;
}

/* menu_ui_update: the answer once the remote task has looked */
static void fpga_look_poll(void)
{
    if (!fpga_look.on || ((int)(dsp_files_looked() - fpga_look.ask) < 0 &&
                          xTaskGetTickCount() - fpga_look.at < pdMS_TO_TICKS(FPGA_LOOK_MS)))
        return;
    fpga_look.on = 0;
    if (pg.at == fpga_look.page && pg.want == P_NONE && !pg.close)
        fpga_say(fpga_look.item);
}

/* 630 m Transmit, saved */
static void m630_set(int on)
{
    struct settings s;

    tx_guard_set_630m(on);
    settings_get(&s);
    s.m630_on = on ? TXG_630M_SAVED_ON : 0;
    settings_set(&s);
    LOGW("630 m Transmit %s (SET > Function)", on ? "ON: the operator read the warning, an external filter" : "OFF");
}

static void m630_yes(void)
{
    if (menu_ui_by_hand())              /* this touch too: the radio's own panel */
        m630_set(1);
    else
        menu_ui_note(tr(STR_MENU_M630_BY_HAND));
}

/* 4 m Transmit, saved: @code what ON is in the plan in force, 0 OFF */
static void m4_set(int code)
{
    struct settings s;

    tx_guard_set_4m(code);
    settings_get(&s);
    s.m4_on = (uint8_t)code;
    settings_set(&s);
    LOGW("4 m Transmit %s (SET > Function)", code ? "ON: the operator read the warning" : "OFF");
}

static void m4_yes(void)
{
    if (menu_ui_by_hand())              /* this touch too: the radio's own panel */
        m4_set(tx_guard_4m_code());
    else
        menu_ui_note(tr(STR_MENU_M4_BY_HAND));
}

/* TX Band Plan on a radio whose own code is not known: the owner picks the
 * country of the licence, and is asked once more (tx_guard_choose_region
 * has the rules; both touches a hand's on the radio) */
static int plan_to;

static const char *plan_name(int r)
{
    const char *v, *note;
    int to;

    menu_nav_region(r, 0, 0, &v, &to, &note);
    return v;
}

static void plan_yes(void)
{
    struct settings s;
    char t[64];

    if (!menu_ui_by_hand() || tx_guard_choose_region(plan_to)) {
        menu_ui_note(tr(STR_MENU_TX_BAND_PLAN_NOT));
        return;
    }
    settings_get(&s);
    s.tx_region = (uint8_t)tx_guard_region_saved(plan_to);     /* kept for the next start */
    settings_set(&s);
    LOGW("TX Band Plan %s: the owner's licence (SET > Function)", tx_guard_region_name(plan_to));
    lv_snprintf(t, sizeof t, "%s: %s", tr(STR_MENU_TX_BAND_PLAN), plan_name(plan_to));
    menu_ui_note(t);
}

static void on_plan(lv_event_t *e)
{
    char t[320];

    plan_to = (int)(intptr_t)lv_event_get_user_data(e);
    ui_popup_close();
    lv_snprintf(t, sizeof t, tr(STR_MENU_PLAN_ASK), plan_name(plan_to));
    ask_tall(t, tr(STR_MENU_PLAN_YES), plan_yes, 232);
}

/* the US licence class (tx_guard.h): it only narrows, NONE as it was */
static const char *class_name(int c)
{
    static const char *const n[TXG_CLASS_N] = { "", "Technician", "General", "Advanced", "Extra" };

    return c > TXG_CLASS_NONE && c < TXG_CLASS_N ? n[c] : tr(STR_MENU_OFF);
}

static void on_class(lv_event_t *e)
{
    int c = (int)(intptr_t)lv_event_get_user_data(e);
    struct settings s;
    char t[64];

    ui_popup_close();
    if (!menu_ui_by_hand())
        return;
    tx_guard_set_class(c);
    settings_get(&s);
    s.us_class = (uint8_t)c;
    settings_set(&s);
    LOGW("US License Class %s (SET > Function)", c ? class_name(c) : "off");
    lv_snprintf(t, sizeof t, "%s: %s", tr(STR_MENU_US_CLASS), class_name(c));
    menu_ui_note(t);
}

static void class_pick(void)
{
    lv_obj_t *card = ui_popup_open(70, 48, 340, 212, tr(STR_MENU_US_CLASS), 0), *k;

    for (int c = 0; c < TXG_CLASS_N; c++) {     /* the four, then OFF */
        int at = c ? c - 1 : 4;

        k = key(card, 14 + at % 2 * 160, 40 + at / 2 * 48, 150, 40, on_class, (void *)(intptr_t)c);
        lv_obj_center(ui_text(k, &ui_font_bold_16, UI_FG, class_name(c)));
    }
}

static void plan_pick(void)
{
    static const uint8_t r[] = { TXG_REGION_US, TXG_REGION_CA, TXG_REGION_UK, TXG_REGION_EU };
    lv_obj_t *card = ui_popup_open(70, 60, 340, 184, tr(STR_MENU_PLAN_PICK), 0), *k;

    for (int i = 0, at = 0; i < (int)sizeof r; i++) {
        if (tx_guard_region_offer(r[i]))
            continue;                   /* past what this radio's own code allows */
        k = key(card, 14 + at % 2 * 160, 40 + at / 2 * 48, 150, 40, on_plan, (void *)(intptr_t)r[i]);
        at++;
        lv_obj_center(ui_text(k, &ui_font_bold_16, UI_FG, plan_name(r[i])));
    }
}

/* TX on Test FPGA's confirm: allowed until the next start */
static void fpga_allow(void)
{
    if (tx_guard_test_fpga_allow(1)) {
        menu_ui_note(tr(STR_MENU_TX_ON_TEST_FPGA));
        return;
    }
    LOGW("transmit allowed on ShackBox's test FPGA by the operator (SET > Function)");
    menu_ui_note(tr(STR_MENU_TX_ON_TEST_FPGA_2));
}

/* the UI's language now (0 English, 1 Japanese): the needed engine's award
 * names come in one or the other, so the page asks for the right one */
static int menu_is_ja(void)
{
    return (unsigned char)tr(STR_MENU_NEEDED_MARKS)[0] >= 0xE3;
}

/* P_AWARDSEL (SET > Function > Awards to Flag: which awards the needed marks
 * count) row @i (award i): its name, ON/OFF into @t */
static int awardsel_row(int i, const char **name, char *t, int size)
{
    const char *nm = needed_award_name((uint32_t)i, menu_is_ja());
    *name = nm ? nm : "?";
    lv_snprintf(t, size, "%s", (needed_card_awards() & (1u << i)) ? tr(STR_MENU_ON) : tr(STR_MENU_OFF));
    return 0;
}

/* FUNCTION's row @i: its name, its value into @t; 1 when it is greyed */
static int func_row(int i, const char **name, char *t, int size)
{
    struct settings s;

    settings_get(&s);
    if (i >= F_TX_DELAY && i <= F_TX_DELAY_LAST) {
        static char row[TXG_DLY_N][32];
        int g = i - F_TX_DELAY;

        lv_snprintf(row[g], sizeof row[g], tr(STR_MENU_TX_DELAY), tx_guard_delay_name(g));
        *name = row[g];
        tx_enable_delay_text(g, t, size);
        return 0;
    }
    switch (i) {
    case F_REF:
        *name = tr(STR_MENU_REF_ADJUST_2);           /* the reference's trim */
        lv_snprintf(t, size, "%03X", radio_ref);
        return 0;
    case F_AUTO_TS:                     /* TS off: ten times faster turned fast (radio_ui.c) */
        *name = tr(STR_MENU_MAIN_DIAL_AUTO_TS);
        lv_snprintf(t, size, "%s", s.dial_fast_off ? tr(STR_MENU_OFF) : tr(STR_MENU_ON));
        return 0;
    case F_APO:                         /* no input that long: off, as the POWER key (apo.h) */
        *name = tr(STR_MENU_AUTO_POWER_OFF);
        if (apo_min)
            lv_snprintf(t, size, "%d min", apo_min);
        else
            lv_snprintf(t, size, tr(STR_MENU_OFF));
        return 0;
    case F_CAPTURE: {                   /* save the screen to the card (capture.h) */
        char nm[CAP_NAME_LEN + 1];
        int r, st = capture_state(&r, nm, sizeof nm);

        *name = tr(STR_MENU_SCREEN_CAPTURE);
        if (st == CAP_BUSY)
            lv_snprintf(t, size, "%s", tr(STR_MENU_CAP_SAVING));
        else if (st == CAP_DONE && nm[0])
            lv_snprintf(t, size, "%s", nm);
        else if (st == CAP_FAILED)
            lv_snprintf(t, size, "%s", error_name(r));
        else
            lv_snprintf(t, size, "%s", tr(STR_MENU_CAP_SAVE));
        return 0;
    }
    case F_TRANSMIT:                    /* the master switch: OFF unless turned on here (tx_enable.h) */
        *name = tr(STR_MENU_TRANSMIT);
        tx_enable_text(t, size);
        return 0;
    case F_TX_MAX:                      /* the power ceiling, percent (tx_enable.h) */
        *name = tr(STR_MENU_MAX_TX_POWER);
        tx_enable_max_text(t, size);
        return 0;
    case F_630M:                        /* off unless turned on by hand past the warning */
        *name = tr(STR_MENU_M630);
        lv_snprintf(t, size, "%s", tx_guard_630m() ? tr(STR_MENU_ON) : tr(STR_MENU_OFF));
        return 0;
    case F_4M:                          /* off unless turned on by hand past the warning */
        *name = tr(STR_MENU_M4);
        lv_snprintf(t, size, "%s", tx_guard_4m() ? tr(STR_MENU_ON) : tr(STR_MENU_OFF));
        return 0;
    case F_TX_BATT:                     /* ... and off external DC: 50 % (5 W) at most */
        *name = tr(STR_MENU_MAX_TX_POWER_BATT);
        tx_enable_batt_text(t, size);
        return 0;
    case F_PTT_LOCK:                    /* the mic and BT PTT: off at every start, this session's only (tx_guard.h; Bruce 2026-12-19) */
        *name = tr(STR_MENU_PTT_LOCK);
        lv_snprintf(t, size, "%s", tx_guard_ptt_lock() ? tr(STR_MENU_ON) : tr(STR_MENU_OFF));
        return 0;
    case F_BCL:                         /* Busy Lockout: FM/DV key-ups refused while the channel is busy (tx_guard.h) */
        *name = tr(STR_MENU_BUSY_LOCKOUT);
        lv_snprintf(t, size, "%s", tx_guard_bcl() ? tr(STR_MENU_ON) : tr(STR_MENU_OFF));
        return 0;
    case F_XSPLIT:                      /* SPLIT between 2 m and 70 cm (txfreq.h) */
        *name = tr(STR_MENU_XSPLIT);
        lv_snprintf(t, size, "%s", txfreq_xband() == TXF_XB_TRACK ? tr(STR_MENU_XSPLIT_TRACK)
                    : txfreq_xband() ? tr(STR_MENU_ON) : tr(STR_MENU_OFF));
        return 0;
    case F_BEEP:                        /* a key or a touch heard (beep.h) */
        *name = tr(STR_MENU_BEEP_LEVEL);
        if (beep_level_ok(s.beep_level))
            lv_snprintf(t, size, "%d%%", 100 / BEEP_LEVELS * beep_level_ok(s.beep_level));
        else
            lv_snprintf(t, size, "%s", tr(STR_DISP_OFF));
        return 0;
    case F_TOT:                         /* the time-out timer, minutes (tx_guard.h) */
        *name = tr(STR_MENU_TIME_OUT_TIMER);
        lv_snprintf(t, size, "%d min", tx_guard_tot_min());
        return 0;
    case F_VOX_GAIN:                    /* VOX's threshold (vox.h): more, quieter speech keys */
        *name = tr(STR_MENU_VOX_GAIN);
        lv_snprintf(t, size, "%d%%", vox_gain());
        return 0;
    case F_VOX_ANTI:                    /* how much louder than the speaker the mic must be (vox.h) */
        *name = tr(STR_MENU_ANTI_VOX);
        lv_snprintf(t, size, "%d%%", vox_anti());
        return 0;
    case F_VOX_DELAY:                   /* quiet this long, and a VOX transmission ends (vox.h) */
        *name = tr(STR_MENU_VOX_DELAY);
        lv_snprintf(t, size, "%d.%d s", vox_delay() / 10, vox_delay() % 10);
        return 0;
    case F_TXPROT:                      /* a safeguard's latch (tx_guard.h): a touch clears it */
        *name = tr(STR_MENU_TX_PROTECTION);
        lv_snprintf(t, size, "%s", tx_guard_latched() == TXG_OK ? tr(STR_MENU_OK) : tx_guard_why_text(tx_guard_latched()));
        return 0;
    case F_REGION: {                    /* whose band plan transmit keeps to (tx_guard.h) */
        const char *v, *note;
        int to;
        int grey = menu_nav_region(tx_guard_region(), tx_guard_radio_jp(), region_may(), &v, &to, &note);

        *name = tr(STR_MENU_TX_BAND_PLAN);
        lv_snprintf(t, size, "%s", v);
        return grey;
    }
    case F_CLASS:                       /* the US plan's licence class (tx_guard.h) */
        *name = tr(STR_MENU_US_CLASS);
        lv_snprintf(t, size, "%s", class_name(tx_guard_class()));
        return tx_guard_region() != TXG_REGION_US;
    case F_RDS:                         /* WFM's station name and text, top line */
        *name = tr(STR_MENU_RDS);
        lv_snprintf(t, size, "%s", s.rds_off ? tr(STR_MENU_OFF) : tr(STR_MENU_ON));
        return 0;
    case F_FT8_BG:                      /* FT8 / FT4 decoded with the FT8 page closed (ft8_bg.h) */
        *name = tr(STR_MENU_FT8_IN_BACKGROUND);
        lv_snprintf(t, size, "%s", s.ft8_bg ? tr(STR_MENU_ON) : tr(STR_MENU_OFF));
        return 0;
    case F_FT8_LOGASK:                  /* a finished FT8/FT4 contact: saved at once, or the card asks (ft8_ui.c) */
        *name = tr(STR_MENU_LOG_FT8_NO_ASK);
        lv_snprintf(t, size, "%s", s.ft8_log_ask ? tr(STR_MENU_ON) : tr(STR_MENU_OFF));
        return 0;
    case F_SCOPE_ID:                    /* the mode detector's guesses on the band scope (autoid.h) */
        *name = tr(STR_MENU_MODE_LABELS_ON_SCOPE);
        lv_snprintf(t, size, "%s", s.scope_labels ? tr(STR_MENU_ON) : tr(STR_MENU_OFF));
        return 0;
    case F_SSB_SHAPE:                   /* the receive filter's shape (passband.h) */
    case F_CW_SHAPE:
        *name = i == F_SSB_SHAPE ? tr(STR_MENU_SSB_FILTER_SHAPE) : tr(STR_MENU_CW_FILTER_SHAPE);
        lv_snprintf(t, size, "%s", s.rx_soft & (i == F_SSB_SHAPE ? PASSBAND_SOFT_SSB : PASSBAND_SOFT_CW)
                                   ? tr(STR_MENU_SOFT) : tr(STR_MENU_SHARP));
        return 0;
    case F_REPLAY:                      /* the last seconds of receive audio kept (replay.h) */
        *name = tr(STR_MENU_INSTANT_REPLAY);
        replay_setting_text(s.replay_len, t, size);
        return 0;
    case F_CIV_USB:                     /* the CI-V port next to the console (civ_usb.h) */
        *name = tr(STR_MENU_CI_V_USB);
        lv_snprintf(t, size, "%s", civ_usb_on_of(s.civ_usb) ? tr(STR_MENU_ON) : tr(STR_MENU_OFF));
        return 0;
    case F_CIV_ADDR:                    /* the address it answers to (civ.h) */
        *name = tr(STR_MENU_CI_V_ADDRESS);
        lv_snprintf(t, size, "%02Xh", civ_addr_of(s.civ_addr));
        return 0;
    case F_USB_AUDIO:                   /* the receive audio to the PC (usb_audio.h) */
        *name = tr(STR_MENU_USB_AUDIO);
        lv_snprintf(t, size, "%s", usb_audio_on_of(s.usb_audio) ? tr(STR_MENU_ON) : tr(STR_MENU_OFF));
        return 0;
    case F_EMG_KEY:                     /* CALL pressed quickly: EMERGENCY's confirm screen (emg.h) */
        *name = tr(STR_MENU_EMERGENCY_KEY);
        if (emg_presses_of(s.emg_key))
            lv_snprintf(t, size, tr(STR_MENU_EMERGENCY_CALL_X), emg_presses_of(s.emg_key));
        else
            lv_snprintf(t, size, "%s", tr(STR_MENU_OFF));
        return 0;
    case F_WEB_PTT:                     /* the web page's PTT may ask for transmit (web_ptt.h) */
        *name = tr(STR_MENU_WEB_PTT);
        lv_snprintf(t, size, "%s", web_ptt_on(s.web_ptt) ? tr(STR_MENU_ON) : tr(STR_MENU_OFF));  /* OFF at every start */
        return 0;
    case F_PSKREP:                      /* PSKReporter's spots over Wi-Fi (pskrep.h) */
        *name = tr(STR_MENU_PSKREPORTER);
        lv_snprintf(t, size, "%s", pskrep_on_of(s.pskrep) ? tr(STR_MENU_ON) : tr(STR_MENU_OFF));
        return 0;
#ifdef SBX_RX800
    case F_RX800:                       /* 851..868 MHz receive only, the harmonic method (rx800.h) */
        *name = "800 MHz RX";           /* a build option (RX800=1): English only, not in the lang files */
        lv_snprintf(t, size, "%s", rx800_on_of(s.rx800_on) ? tr(STR_MENU_ON) : tr(STR_MENU_OFF));
        return 0;
#endif
#if HEARD_FETCH_WIRED
    case F_HEARD:                       /* who heard our call, on the CLOCK map over Wi-Fi (heard.h) */
        *name = tr(STR_MENU_HEARD_MAP);
        lv_snprintf(t, size, "%s", heard_on_of(s.heard) ? tr(STR_MENU_ON) : tr(STR_MENU_OFF));
        return 0;
#endif
    case F_LOOKUP:                      /* the station page's LOOK UP online (lookup_net.h) */
        *name = tr(STR_MENU_CALL_LOOKUP);
        lv_snprintf(t, size, "%s", lookup_on_of(s.lookup_on) ? tr(STR_MENU_ON) : tr(STR_MENU_OFF));
        return 0;
    case F_MOD_IN:                      /* whose sound the PTT sends (mod_in.h) */
        *name = tr(STR_MENU_MOD_IN);
        lv_snprintf(t, size, "%s", mod_in_usb() ? "USB" : "MIC");
        return 0;
    case F_LOGINS:                      /* a touch: lookup_ui.h */
        *name = tr(STR_LOGIN_TITLE);
        lv_snprintf(t, size, "QRZ, HamQTH");
        return 0;
    case F_XVERT:
        *name = tr(STR_XVERT_ROW);
        xvert_ui_value(t, size);
        return 0;
    case F_NEEDED:                      /* "is this station needed?" marks on every list (needed.h) */
        *name = tr(STR_MENU_NEEDED_MARKS);
        lv_snprintf(t, size, "%s", s.needed_marks == NEEDED_SAVED_ON ? tr(STR_MENU_ON) : tr(STR_MENU_OFF));
        return 0;
    case F_NEEDED_SND:                  /* the short alert for a needed one (speaker only) */
        *name = tr(STR_MENU_NEEDED_SOUND);
        lv_snprintf(t, size, "%s", s.needed_sound == NEEDED_SAVED_ON ? tr(STR_MENU_ON) : tr(STR_MENU_OFF));
        return 0;
    case F_PIC_ALERT:                   /* a D-STAR picture coming in: shown, heard */
        *name = tr(STR_MENU_PICTURE_ALERT);
        lv_snprintf(t, size, "%s", call_alert_set_name(s.pic_alert));
        return 0;
    case F_CALL_ALERT:                  /* a call to us in a digital voice mode: shown, heard */
        *name = tr(STR_MENU_CALL_ALERT);
        lv_snprintf(t, size, "%s", call_alert_set_name(s.call_alert));
        return 0;
    case F_NEEDED_AWARDS: {             /* which awards the marks count: opens the list */
        uint32_t m = needed_card_awards();
        int on = 0;
        for (int a = 0; a < SBX_NA_COUNT; a++)
            if (m & (1u << a))
                on++;
        *name = tr(STR_MENU_NEEDED_AWARDS_ROW);
        lv_snprintf(t, size, "%d/%d", on, SBX_NA_COUNT);
        return 0;
    }
    case F_FPGA:                        /* which FPGA at the next start (fpga_choice.h) */
        *name = tr(STR_MENU_FPGA);
        lv_snprintf(t, size, "%s", fpga_choice_name(fpga_choice_decode(s.fpga_choice), fpga_next_release()));
        return 0;
    case F_FPGA_RUN:                    /* which one runs now (radio_fpga_ours) */
        *name = tr(STR_MENU_FPGA_RUNNING);
        lv_snprintf(t, size, "%s", fpga_choice_running_text(fpga_running(),
                    fpga_choice_decode(s.fpga_choice), dsp_files_ours_present(), fpga_run_release()));
        return 0;
    case F_FPGA_TX:                     /* transmit on Open705's FPGA (tx_guard.h TXG_TEST_FPGA) */
        *name = tr(STR_MENU_TX_ON_TEST_FPGA_3);
        switch (tx_guard_test_fpga_state()) {
        case TXG_FPGA_ALLOWED: lv_snprintf(t, size, tr(STR_MENU_ALLOWED)); return 0;
        case TXG_FPGA_REFUSED: lv_snprintf(t, size, tr(STR_MENU_REFUSED)); return 0;
        default:               lv_snprintf(t, size, "-"); return 1;     /* stock's or the release's runs: nothing to ask */
        }
    case F_TRACK:                       /* the GPS track to the card (track_card.h) */
        *name = tr(STR_MENU_GPS_LOGGER);
        lv_snprintf(t, size, "%s", track_on_of(s.track_on) ? tr(STR_MENU_ON) : tr(STR_MENU_OFF));
        return 0;
    case F_TRACK_IV:                    /* Auto, or every 1 .. 60 s (track_log.h) */
        *name = tr(STR_MENU_GPS_LOG_INTERVAL);
        if (track_interval_of(s.track_iv))
            lv_snprintf(t, size, tr(STR_MENU_GPS_LOG_EVERY), track_interval_of(s.track_iv));
        else
            lv_snprintf(t, size, "%s", tr(STR_MENU_GPS_LOG_AUTO));
        return 0;
    case F_TRACK_FMT:                   /* GPX or CSV */
        *name = tr(STR_MENU_GPS_LOG_FORMAT);
        lv_snprintf(t, size, "%s", track_gpx_of(s.track_fmt) ? "GPX" : "CSV");
        return 0;
    case F_DUP_AUTO:                    /* FM: DUP- / DUP+ from the US band plan's table */
        *name = tr(STR_MENU_AUTO_REPEATER);
        lv_snprintf(t, size, "%s", duplex_auto_on() ? tr(STR_MENU_ON) : tr(STR_MENU_OFF));
        return 0;
    case F_DUP_OFFSET: {                /* the band tuned's (a touch: dup_ui.h's keypad) */
        int b = duplex_band(radio_want_hz ? radio_want_hz : radio.hz);

        *name = tr(STR_MENU_DUPLEX_OFFSET);
        if (b < 0)
            lv_snprintf(t, size, "-");
        else
            lv_snprintf(t, size, "%s %lu kHz", duplex_band_name(b),
                        (unsigned long)(duplex_offset_at(radio_want_hz ? radio_want_hz : radio.hz) / 1000));
        return 0;
    }
    case F_SLEEP:                       /* no input that long: the backlight off (sleep.h) */
    case F_DIM: {                       /* ... the backlight at its darkest */
        struct sleep_cfg c;

        sleep_cfg_load(&c, s.sleep_code, s.dim_code, 0, 0, 0);
        *name = i == F_SLEEP ? tr(STR_MENU_SLEEP) : tr(STR_MENU_BACKLIGHT_DIM);
        if (i == F_SLEEP ? c.min : c.dim_s)
            lv_snprintf(t, size, i == F_SLEEP ? "%d min" : "%d s", i == F_SLEEP ? c.min : c.dim_s);
        else
            lv_snprintf(t, size, "%s", tr(STR_MENU_OFF));
        return 0;
    }
    case F_NAP_WIFI:                    /* off while asleep on the battery, nothing using it */
    case F_NAP_BT:
    case F_NAP_GPS: {
        static const uint16_t names[3] = { STR_MENU_WIFI_OFF_ASLEEP, STR_MENU_BT_OFF_ASLEEP,
                                           STR_MENU_GPS_OFF_ASLEEP };
        const uint8_t *b = i == F_NAP_WIFI ? &s.nap_wifi : i == F_NAP_BT ? &s.nap_bt : &s.nap_gps;

        *name = tr_id(names[i - F_NAP_WIFI]);
        lv_snprintf(t, size, "%s", *b == SLEEP_SAVED_ON ? tr(STR_MENU_ON) : tr(STR_MENU_OFF));
        return 0;
    }
    default:
        *name = i >= 0 && i < F_N ? tr_id(func_not_yet[i]) : "";
        lv_snprintf(t, size, tr(STR_MENU_NOT_YET_2));
        return 1;
    }
}

/* FUNCTION's row @i chosen: its page, the next value, or "not yet" */
static void func_open(int i)
{
    struct settings s;

    settings_get(&s);
    if (i >= F_TX_DELAY && i <= F_TX_DELAY_LAST) {      /* the value only: radio.c tx_on waits it */
        int g = i - F_TX_DELAY, was = tx_guard_delay_step(g);

        tx_enable_next_delay(&s, g);
        settings_set(&s);
        LOGW("TX Delay %s: %d ms (SET > Function)", tx_guard_delay_name(g), tx_guard_delay_ms_of(tx_guard_delay_step(g)));
        if (!was)
            menu_ui_note(tr(STR_MENU_TX_DELAY_NOTE));
        return;
    }
    switch (i) {
    case F_REF:
        want(P_REF);
        break;
    case F_AUTO_TS:
        s.dial_fast_off = !s.dial_fast_off;
        settings_set(&s);
        break;
    case F_APO:
        apo_min = apo_next(apo_min);
        s.apo_min = (uint8_t)apo_min;
        settings_set(&s);
        break;
    case F_CAPTURE:                     /* the remote task saves it; the row shows the result */
        capture_ask();
        menu_ui_note(tr(STR_MENU_CAP_SAVING));
        break;
    case F_TRANSMIT:                    /* the value only: tx_guard and radio.c do the checking */
        tx_enable_toggle(&s);
        settings_set(&s);
        LOGW("Transmit %s (SET > Function)", tx_guard_enabled() ? "ON" : "OFF");
        break;
    case F_TX_MAX:
        tx_enable_next_max(&s);
        settings_set(&s);
        LOGW("Max TX Power %d%%, %d%% in force (SET > Function)", tx_guard_max_power(), tx_guard_ceiling());
        break;
    case F_TX_BATT:
        tx_enable_next_batt(&s);
        settings_set(&s);
        LOGW("Max TX Power on the battery %d%%, %d%% in force (SET > Function)", tx_guard_max_power_batt(),
             tx_guard_ceiling());
        break;
    case F_630M:                        /* OFF at once; ON only by a hand on the radio, the warning read */
        if (tx_guard_630m())
            m630_set(0);
        else if (menu_ui_by_hand())
            ask_tall(tr(STR_MENU_M630_WARN), tr(STR_MENU_M630_YES), m630_yes, 232);
        else
            menu_ui_note(tr(STR_MENU_M630_BY_HAND));
        break;
    case F_4M:                          /* the same, where the plan has 4 m, once it is bench-checked */
        if (tx_guard_4m())
            m4_set(0);
        else if (!tx_guard_4m_code())
            menu_ui_note(tr(STR_MENU_M4_NOT_HERE));
        else if (!TX_GUARD_4M_CHECKED)
            menu_ui_note(tx_guard_why_text(TXG_BENCH_4M));
        else if (menu_ui_by_hand())
            ask_tall(tr(STR_MENU_M4_WARN), tr(STR_MENU_M4_YES), m4_yes, 232);
        else
            menu_ui_note(tr(STR_MENU_M4_BY_HAND));
        break;
    case F_PTT_LOCK:
        tx_guard_set_ptt_lock(!tx_guard_ptt_lock());
        LOGW("PTT Lock %s (SET > Function)", tx_guard_ptt_lock() ? "on" : "off");
        break;
    case F_BCL:                         /* the value only: tx_guard refuses, it never keys */
        tx_guard_set_bcl(!tx_guard_bcl());
        s.bcl_on = tx_guard_bcl() ? TXG_BCL_SAVED_ON : 0;
        settings_set(&s);
        LOGW("Busy Lockout %s (SET > Function)", tx_guard_bcl() ? "on" : "off");
        break;
    case F_XSPLIT:                      /* OFF, ON, TRACK, round; it never keys */
        txfreq_set_xband((txfreq_xband() + 1) % TXF_XB_N);
        txfreq_store(&s);
        settings_set(&s);
        LOGW("Cross-band split %d (SET > Function)", txfreq_xband());
        break;
    case F_TOT: {                       /* the next of 1 2 3 5 10 15 20 30, round */
        static const uint8_t steps[] = { 1, 2, 3, 5, 10, 15, 20, 30 };
        int k = 0;

        while (k < (int)sizeof steps && steps[k] <= tx_guard_tot_min())
            k++;
        tx_guard_set_tot(k < (int)sizeof steps ? steps[k] : steps[0]);
        s.tx_tot_min = (uint8_t)tx_guard_tot_min();
        settings_set(&s);
        break;
    }
    case F_VOX_GAIN:                    /* the next ten, round: 0 10 .. 100 (vox.h) */
        vox_set_gain(vox_next_pct(vox_gain()));
        s.vox_gain = (uint8_t)vox_saved(vox_gain());
        settings_set(&s);
        LOGI("VOX Gain %d%% (SET > Function)", vox_gain());
        break;
    case F_VOX_ANTI:
        vox_set_anti(vox_next_pct(vox_anti()));
        s.vox_anti = (uint8_t)vox_saved(vox_anti());
        settings_set(&s);
        LOGI("Anti VOX %d%% (SET > Function)", vox_anti());
        break;
    case F_VOX_DELAY:                   /* the next of 0.0 0.1 0.2 0.3 0.5 0.7 1.0 1.5 2.0 s, round */
        vox_set_delay(vox_next_delay(vox_delay()));
        s.vox_delay = (uint8_t)vox_saved(vox_delay());
        settings_set(&s);
        LOGI("VOX Delay %d.%d s (SET > Function)", vox_delay() / 10, vox_delay() % 10);
        break;
    case F_TXPROT: {
        int was = tx_guard_latched();

        if (tx_guard_clear()) {
            menu_ui_note(tr(STR_MENU_TX_PROTECTION_LET_GO));
        } else if (tx_guard_latched() != TXG_OK) {      /* heat, the supply: not a latch, it ends by itself */
            menu_ui_note(tx_guard_why_text(tx_guard_latched()));
        } else if (was != TXG_OK) {
            LOGI("TX Protection: %s cleared (SET > Function)", tx_guard_why_text(was));
            menu_ui_note(tr(STR_MENU_TX_PROTECTION_CLEARED));
        } else {
            menu_ui_note(tr(STR_MENU_TX_PROTECTION_NOTHING_LATC));
        }
        break;
    }
    case F_REGION: {                    /* as the console's "tx region", from the screen */
        const char *v, *note;
        int to, first = menu_nav_region_first(tx_guard_radio_jp(), tx_guard_held() != TXG_HOLD_NONE,
                                              tx_guard_enabled(), menu_ui_by_hand());

        if (first == MNR_PICK) {        /* the owner's country, asked once more */
            plan_pick();
            break;
        }
        if (first == MNR_TX_FIRST) {    /* no step to a narrower plan by a chance touch */
            menu_ui_note(tr(STR_MENU_PLAN_TX_OFF));
            break;
        }
        menu_nav_region(tx_guard_region(), tx_guard_radio_jp(), region_may(), &v, &to, &note);
        if (to < 0) {
            menu_ui_note(note);
            break;
        }
        if (tx_guard_set_region(to, 0)) {       /* not now after all: the rule is tx_guard's */
            menu_ui_note(tr(STR_MENU_TX_BAND_PLAN_NOT));
            break;
        }
        s.tx_region = (uint8_t)tx_guard_region_saved(to);  /* kept for the next start, as "tx region" */
        settings_set(&s);
        LOGW("TX Band Plan %s (SET > Function)", tx_guard_region_name(to));
        break;
    }
    case F_CLASS:
        if (tx_guard_region() == TXG_REGION_US)
            class_pick();
        break;
    case F_RDS:
        s.rds_off = !s.rds_off;
        settings_set(&s);
        break;
    case F_FT8_BG:
        s.ft8_bg = !s.ft8_bg;
        settings_set(&s);
        LOGI("FT8 in Background %s (SET > Function)", s.ft8_bg ? "on" : "off");
        break;
    case F_FT8_LOGASK:
        s.ft8_log_ask = !s.ft8_log_ask;
        settings_set(&s);
        LOGI("Log FT8 without asking %s (SET > Function)", s.ft8_log_ask ? "on" : "off");
        break;
    case F_SCOPE_ID:
        s.scope_labels = !s.scope_labels;
        settings_set(&s);
        LOGI("Mode Labels on Scope %s (SET > Function)", s.scope_labels ? "on" : "off");
        break;
    case F_SSB_SHAPE:
    case F_CW_SHAPE:
        /* our SHARC program's filters only: stock's has the one shape */
        s.rx_soft = (s.rx_soft & (PASSBAND_SOFT_SSB | PASSBAND_SOFT_CW)) ^
                    (i == F_SSB_SHAPE ? PASSBAND_SOFT_SSB : PASSBAND_SOFT_CW);
        settings_set(&s);
        radio_rx_soft = s.rx_soft;
        radio_want_passband = 1;        /* radio_poll(): the passband again, with the shape */
        LOGI("%s %s (SET > Function)", i == F_SSB_SHAPE ? "SSB Filter Shape" : "CW Filter Shape",
             s.rx_soft & (i == F_SSB_SHAPE ? PASSBAND_SOFT_SSB : PASSBAND_SOFT_CW) ? "SOFT" : "SHARP");
        break;
    case F_REPLAY:                      /* OFF, 10, 20, 30, 60 s; the radio task takes the store */
        s.replay_len = (uint8_t)replay_next_setting(s.replay_len);
        settings_set(&s);
        LOGI("Instant Replay %d s (0: OFF) (SET > Function)", replay_seconds_of(s.replay_len));
        break;
    case F_CIV_USB:                     /* the value; the remote task attaches USB again */
        s.civ_usb = civ_usb_on_of(s.civ_usb) ? 0 : CIV_USB_ON;
        settings_set(&s);
        civ_usb_ask(s.civ_usb == CIV_USB_ON);
        LOGI("CI-V USB %s (SET > Function)", s.civ_usb == CIV_USB_ON ? "ON" : "OFF");
        break;
    case F_CIV_ADDR:                    /* A4, then a few other Icom radios' */
        s.civ_addr = civ_addr_next(civ_addr_of(s.civ_addr));
        settings_set(&s);
        civ_usb_addr(s.civ_addr);
        LOGI("CI-V Address %02Xh (SET > Function)", s.civ_addr);
        break;
    case F_USB_AUDIO:                   /* the value; the remote task attaches USB again */
        s.usb_audio = usb_audio_on_of(s.usb_audio) ? 0 : USB_AUDIO_ON;
        settings_set(&s);
        usb_audio_ask(s.usb_audio == USB_AUDIO_ON);
        LOGI("USB Audio %s (SET > Function)", s.usb_audio == USB_AUDIO_ON ? "ON" : "OFF");
        break;
    case F_EMG_KEY:                     /* OFF, CALL x5, CALL x4 */
        s.emg_key = emg_key_next(s.emg_key);
        settings_set(&s);
        LOGI("Emergency Key: CALL x%d (0: OFF) (SET > Function)", emg_presses_of(s.emg_key));
        break;
    case F_WEB_PTT:                     /* the value only: the Wi-Fi task reads it (web_ptt_config) */
        s.web_ptt = web_ptt_on(s.web_ptt) ? 0 : WEB_PTT_ON;
        settings_set(&s);
        /* for this start: by a hand on the radio, here only (not "ui touch") */
        web_ptt_start(s.web_ptt == WEB_PTT_ON && menu_ui_by_hand());
        LOGW("Web PTT %s (SET > Function)", s.web_ptt == WEB_PTT_ON ? "ON" : "OFF");
        if (s.web_ptt == WEB_PTT_ON)
            menu_ui_note(tr(STR_MENU_WEB_PTT_NOTE));
        break;
    case F_PSKREP:                      /* the value only: pskrep_poll reads it */
        s.pskrep = pskrep_on_of(s.pskrep) ? 0 : PSKREP_SAVED_ON;
        settings_set(&s);
        LOGI("PSKReporter %s (SET > Function)", pskrep_on_of(s.pskrep) ? "ON" : "OFF");
        if (pskrep_on_of(s.pskrep))
            menu_ui_note(tr(STR_MENU_PSKREPORTER_NOTE));
        break;
#ifdef SBX_RX800
    case F_RX800:                       /* the value only: radio_can_tune (rx800.h) reads it */
        s.rx800_on = rx800_on_of(s.rx800_on) ? 0 : RX800_ON;
        settings_set(&s);
        /* at once, not only at the next start; OFF while above 470 MHz:
         * radio_poll's watch tunes back to the last frequency below */
        rx800_set_enabled(rx800_on_of(s.rx800_on));
        LOGI("800 MHz RX %s (SET > Function)", rx800_on_of(s.rx800_on) ? "ON" : "OFF");
        if (rx800_on_of(s.rx800_on))
            menu_ui_note("800 MHz RX: receive only, 851 MHz up to where an image would reach cellular");
        break;
#endif
#if HEARD_FETCH_WIRED
    case F_HEARD:                       /* the value only: heard_run_poll reads it */
        s.heard = heard_on_of(s.heard) ? 0 : HEARD_SAVED_ON;
        settings_set(&s);
        LOGI("Heard Map %s (SET > Function)", heard_on_of(s.heard) ? "ON" : "OFF");
        if (heard_on_of(s.heard))
            menu_ui_note(tr(STR_MENU_HEARD_MAP_NOTE));
        break;
#endif
    case F_LOOKUP:                      /* the value only: lookup_net_poll reads it */
        s.lookup_on = lookup_on_of(s.lookup_on) ? 0 : LOOKUP_SAVED_ON;
        settings_set(&s);
        LOGI("Call Lookup %s (SET > Function)", lookup_on_of(s.lookup_on) ? "ON" : "OFF");
        if (lookup_on_of(s.lookup_on))
            menu_ui_note(tr(STR_MENU_CALL_LOOKUP_NOTE));
        break;
    case F_MOD_IN:                      /* MIC, USB; it never keys: the next PTT takes it */
        mod_in_set(!mod_in_usb());
        s.mod_in = mod_in_saved();
        settings_set(&s);
        if (mod_in_usb())
            menu_ui_note(tr_id(mod_in_locked() ? STR_MENU_MOD_IN_LOCKED : STR_MENU_MOD_IN_NOTE));
        LOGI("MOD Input %s (SET > Function)", mod_in_usb() ? "USB" : "MIC");
        break;
    case F_LOGINS:
        lookup_ui_open(pg.root, BAR_H);
        break;
    case F_NEEDED:                      /* the card owner (needed_card.c) turns the engine on/off */
        s.needed_marks = s.needed_marks == NEEDED_SAVED_ON ? 0 : NEEDED_SAVED_ON;
        settings_set(&s);
        needed_card_recheck();          /* the remote task re-evaluates next turn */
        LOGI("Needed marks %s (SET > Function)", s.needed_marks == NEEDED_SAVED_ON ? "ON" : "OFF");
        break;
    case F_NEEDED_SND:                  /* the value only: the decoders read it (needed_sound) */
        s.needed_sound = s.needed_sound == NEEDED_SAVED_ON ? 0 : NEEDED_SAVED_ON;
        settings_set(&s);
        LOGI("Needed sound %s (SET > Function)", s.needed_sound == NEEDED_SAVED_ON ? "ON" : "OFF");
        break;
    case F_BEEP:                        /* the value only: beep.c reads it at each key */
        s.beep_level = (uint8_t)beep_level_next(s.beep_level);
        settings_set(&s);
        break;
    case F_PIC_ALERT:                   /* the value only: pic_alert_ui.c reads it */
        s.pic_alert = ca_set_next(s.pic_alert);
        settings_set(&s);
        break;
    case F_CALL_ALERT:                  /* the value only: call_alert_ui.c reads it at each call */
        s.call_alert = ca_set_next(s.call_alert);
        settings_set(&s);
        break;
    case F_XVERT:
        want(P_XVERT);
        break;
    case F_NEEDED_AWARDS:               /* open the "Awards I flag" checklist */
        want(P_AWARDSEL);
        break;
    case F_FPGA: {                      /* the setting only: used at the next start (main.c) */
        int to = fpga_choice_toggle(&s.fpga_choice);

        settings_set(&s);
        LOGW("FPGA %s at the next start (SET > Function)", fpga_choice_name(to, fpga_next_release()));
        fpga_look_for(F_FPGA);          /* then fpga_say: FPGATEST.BIN as on the card now */
        break;
    }
    case F_FPGA_RUN:                    /* a restart, if it would change what runs */
        fpga_look_for(F_FPGA_RUN);
        break;
    case F_FPGA_TX:                     /* the operator's confirm, on the radio only */
        switch (tx_guard_test_fpga_state()) {
        case TXG_FPGA_REFUSED:
            ask(tr(STR_MENU_ALLOW_TRANSMIT_ON_OPEN705), tr(STR_MENU_ALLOW_TX), fpga_allow);
            break;
        case TXG_FPGA_ALLOWED:
            tx_guard_test_fpga_allow(0);
            LOGW("transmit refused again on ShackBox's test FPGA (SET > Function)");
            menu_ui_note(tr(STR_MENU_TX_ON_TEST_FPGA_4));
            break;
        default:
            menu_ui_note(fpga_run_release() ? tr(STR_MENU_TX_ON_TEST_FPGA_6) : tr(STR_MENU_TX_ON_TEST_FPGA_5));
            break;
        }
        break;
    case F_TRACK:                       /* the value; the remote task starts or ends the file */
        s.track_on = track_on_of(s.track_on) ? 0 : 1;
        settings_set(&s);
        LOGI("GPS Logger %s (SET > Function)", s.track_on ? "ON" : "OFF");
        break;
    case F_TRACK_IV:                    /* a change while ON starts a new file */
        s.track_iv = (uint8_t)track_next_interval(s.track_iv);
        settings_set(&s);
        LOGI("GPS Log Interval %d s (0: Auto) (SET > Function)", track_interval_of(s.track_iv));
        break;
    case F_TRACK_FMT:
        s.track_fmt = track_gpx_of(s.track_fmt) ? 1 : 0;
        settings_set(&s);
        LOGI("GPS Log Format %s (SET > Function)", s.track_fmt ? "CSV" : "GPX");
        break;
    case F_DUP_AUTO:                    /* ON <-> OFF, saved (the default left for good) */
        duplex_set_auto(duplex_auto_on() ? DUP_AUTO_OFF : DUP_AUTO_ON);
        duplex_store(&s);
        settings_set(&s);
        LOGI("Auto Repeater %s (SET > Function)", duplex_auto_on() ? "ON" : "OFF");
        break;
    case F_DUP_OFFSET:
        dup_ui_open(pg.root, BAR_H, radio_want_hz ? radio_want_hz : radio.hz);
        break;
    case F_SLEEP:                       /* OFF, 1, 2, 5, 10, 30 min, OFF; sleep_run reads it within 1 s */
    case F_DIM: {                       /* OFF, 15, 30, 60 s, OFF */
        struct sleep_cfg c;

        sleep_cfg_load(&c, s.sleep_code, s.dim_code, 0, 0, 0);
        if (i == F_SLEEP)
            s.sleep_code = sleep_code_of(sleep_next_min(c.min));
        else
            s.dim_code = sleep_dim_code_of(sleep_next_dim(c.dim_s));
        settings_set(&s);
        break;
    }
    case F_NAP_WIFI:
    case F_NAP_BT:
    case F_NAP_GPS: {
        uint8_t *b = i == F_NAP_WIFI ? &s.nap_wifi : i == F_NAP_BT ? &s.nap_bt : &s.nap_gps;

        *b = sleep_nap_code_of(*b != SLEEP_SAVED_ON);
        settings_set(&s);
        break;
    }
    default:
        if (i >= 0 && i < F_N) {
            char t[40];

            lv_snprintf(t, sizeof t, tr(STR_MENU_NOT_YET), tr_id(func_not_yet[i]));
            menu_ui_note(t);
        }
        break;
    }
}

/* ------------------------------------------------------------ My Station */

/* SET > DV My Station (upstream's My Station): who we are on the air, kept
 * in the settings. The call sign (and D-STAR's note to it) goes out in
 * D-STAR, M17 and YSF; the IDs in DMR, NXDN and P25. Not set (empty, 0): those modes do not transmit
 * (menu_ui_tx_missing). */
enum { MY_CALL, MY_NOTE, MY_MSG, MY_POS, MY_DMR, MY_NXDN, MY_P25, MY_N };
static const uint16_t my_names[MY_N] = {
    STR_MENU_MY_CALL_SIGN, STR_MENU_MY_CALL_NOTE_D, STR_MENU_DV_TX_MESSAGE, STR_MENU_DV_TX_POSITION, STR_MENU_DMR_ID, STR_MENU_NXDN_ID,
    STR_MENU_P25_UNIT_ID,
};
static const uint32_t my_max[MY_N] = { 0, 0, 0, 0, 16776415, 65519, 16777215 };
static int my_editing;                  /* the row whose entry is open */

static uint32_t my_id(const struct settings *s, int i)
{
    return i == MY_DMR ? s->dmr_id : i == MY_NXDN ? s->nxdn_id : s->p25_id;
}

/* the row's value as shown: "VA3BPF", "3027527"; "-" not set */
static void my_value(char *t, int size, int i)
{
    struct settings s;

    settings_get(&s);
    if (i == MY_CALL) {
        /* one call for everything: my_call follows SET > My Station's call
         * (settings.h dv_call_own) until the operator sets a DV call of
         * their own, so the row says which one the DV modes use */
        const char *which = s.dv_call_own ? tr(STR_MENU_MY_CALL_OWN) : tr(STR_MENU_MY_CALL_FROM_STATION);

        if (s.my_call[0])
            lv_snprintf(t, size, "%s (%s)", s.my_call, which);
        else
            lv_snprintf(t, size, "%s", "-");
    } else if (i == MY_NOTE)
        lv_snprintf(t, size, "%s", s.my_note[0] ? s.my_note : "-");
    else if (i == MY_MSG) {             /* D-STAR's slow-data text (dstar.h), as it is sent */
        char m[DSTAR_TX_MSG_MAX + 1];

        dstar_tx_msg_of(s.dstar_tx_msg, m);
        lv_snprintf(t, size, "%s", m[0] ? m : "-");
    } else if (i == MY_POS) {
        int32_t la, lo;

        lv_snprintf(t, size, "%s", !dprs_tx_on(&s) ? tr(STR_MENU_OFF) : gps_place_held(&la, &lo) ?
                    tr(STR_MENU_DV_TX_POSITION_NO_FIX) : tr(STR_MENU_ON));
    } else if (my_id(&s, i))
        lv_snprintf(t, size, "%lu", (unsigned long)my_id(&s, i));
    else
        lv_snprintf(t, size, "-");
}

/* the entry's ENT: the value kept, if it may be */
static void my_done(const char *text)
{
    struct settings s;
    int i = my_editing, n = 0;
    char t[48];

    settings_get(&s);
    if (i == MY_CALL || i == MY_NOTE) {
        char *to = i == MY_CALL ? s.my_call : s.my_note;
        int size = i == MY_CALL ? (int)sizeof s.my_call : (int)sizeof s.my_note;

        while (text[n] && n < size - 1) {
            to[n] = text[n];
            n++;
        }
        while (n > 0 && to[n - 1] == ' ')       /* no spaces at the end */
            n--;
        while (n < size)
            to[n++] = 0;
        if (i == MY_CALL)
            /* a DV call entered is the operator's own (kept even if it
             * matches My Station); cleared, it follows again (settings.c
             * settings_dv_call_follow puts My Station's call back) */
            s.dv_call_own = to[0] ? 1 : 0;
    } else {
        uint32_t v = 0;

        for (; text[n]; n++)
            v = v * 10 + (uint32_t)(text[n] - '0');
        if (n && (v < 1 || v > my_max[i] || n > 8)) {
            lv_snprintf(t, sizeof t, "%s: 1 .. %lu", tr_id(my_names[i]), (unsigned long)my_max[i]);
            menu_ui_note(t);
            return;
        }
        if (i == MY_DMR)
            s.dmr_id = v;
        else if (i == MY_NXDN)
            s.nxdn_id = (uint16_t)v;
        else
            s.p25_id = v;
    }
    settings_set(&s);
}

/* TX Message's ENT (its own: what it keeps goes on the air with the next
 * D-STAR key-up, so the web keyboard's ENT is not taken for it): kept as
 * dstar.c sends it (dstar_tx_msg_of); empty, none (all 0) */
static void msg_done(const char *text)
{
    struct settings s;
    char in[DSTAR_TX_MSG_MAX], m[DSTAR_TX_MSG_MAX + 1];
    int n = 0;

    settings_get(&s);
    for (int k = 0; k < DSTAR_TX_MSG_MAX; k++)
        in[k] = text[n] ? text[n++] : 0;
    dstar_tx_msg_of(in, m);
    for (int k = 0, end = 0; k < DSTAR_TX_MSG_MAX; k++) {
        end |= !m[k];
        s.dstar_tx_msg[k] = end ? 0 : m[k];
    }
    settings_set(&s);
}

static void my_open(int i)
{
    struct settings s;
    char t[12];

    settings_get(&s);
    if (i == MY_POS) {                  /* our position in D-STAR's slow data (dprs_tx.h) */
        if (dprs_tx_toggle(&s))
            menu_ui_note(tr(STR_MENU_DV_TX_POSITION_LOCKED));
        settings_set(&s);
        return;
    }
    my_editing = i;
    if (i == MY_CALL || i == MY_NOTE) {
        /* while the DV call follows My Station (!dv_call_own), the editor
         * starts empty so a typed call becomes the operator's own and an
         * empty entry keeps following (my_done) */
        const char *pre = i == MY_NOTE ? s.my_note : s.dv_call_own ? s.my_call : "";

        ui_entry_open(i == MY_CALL ? tr(STR_MENU_MY_CALL_SIGN_2) : tr(STR_MENU_MY_CALL_NOTE), UI_ENTRY_CALL,
                      pre, i == MY_CALL ? 8 : 4, my_done);
        ui_entry_web_enter_ok();        /* its ENT sends nothing (entry.h) */
    } else if (i == MY_MSG) {           /* the call keys: capitals, digits, / - and space */
        char m[DSTAR_TX_MSG_MAX + 1];

        dstar_tx_msg_of(s.dstar_tx_msg, m);
        ui_entry_open(tr(STR_MENU_DV_TX_MESSAGE_2), UI_ENTRY_CALL, m, DSTAR_TX_MSG_MAX, msg_done);
    } else {
        if (my_id(&s, i))
            lv_snprintf(t, sizeof t, "%lu", (unsigned long)my_id(&s, i));
        else
            t[0] = 0;
        ui_entry_open(tr_id(my_names[i]), UI_ENTRY_DIGITS, t, i == MY_NXDN ? 5 : 8, my_done);
        ui_entry_web_enter_ok();        /* its ENT sends nothing (entry.h) */
    }
}

const char *menu_ui_tx_missing(int mode, int src)
{
    struct settings s;

    settings_get(&s);
    switch (mode) {
    case RADIO_DV:                      /* and a repeater route only as DR chose it (dr.h) */
        return s.my_call[0] ? dr_ui_tx_missing(radio.hz, src) : tr(STR_MENU_MY_CALL);
    case RADIO_M17: case RADIO_YSF:
        return s.my_call[0] ? 0 : tr(STR_MENU_MY_CALL);
    case RADIO_DMR:
        return s.dmr_id ? 0 : tr(STR_MENU_DMR_ID);
    case RADIO_NXDN48: case RADIO_NXDN96:
        return s.nxdn_id ? 0 : tr(STR_MENU_NXDN_ID);
    case RADIO_P25:
        return s.p25_id ? 0 : tr(STR_MENU_P25_ID);
    default:
        return 0;
    }
}

/* ------------------------------------------------------------ KEYER SET */

/* SET > Keyer Set, MENU > CW > KEY SET (P_KEYSET; MENU > CW > CW MEM, the
 * memories, is P_KEYER): the keyer's settings (drivers/radio.c radio_key, our
 * DSP's dsp/keyer.c), as stock's KEYER SET; the MAIN dial changes the
 * chosen one, saved at once. KEY SPEED and CW PITCH are MULTI's, BK-IN
 * FUNCTION's, its delay MULTI's. */
enum { K_TYPE, K_POLARITY, K_MODE, K_RATIO, K_RISE, K_SIDE, K_N };
static const uint16_t key_names[K_N] = {
    STR_MENU_KEY_TYPE, STR_MENU_PADDLE_POLARITY, STR_MENU_KEYER_TYPE, STR_MENU_DOT_DASH_RATIO, STR_MENU_RISE_TIME,
    STR_MENU_SIDE_TONE_LEVEL,
};

static void key_value(char *t, int size, int i)
{
    static const uint16_t types[] = { STR_MENU_KEY_ELEC, STR_MENU_KEY_BUG, STR_MENU_KEY_STRAIGHT };
    const struct radio_keyer *k = &radio_key;

    switch (i) {
    case K_TYPE: lv_snprintf(t, size, "%s", tr_id(types[k->type])); break;
    case K_POLARITY: lv_snprintf(t, size, "%s", k->reverse ? tr(STR_MENU_PADDLE_REVERSE) : tr(STR_MENU_PADDLE_NORMAL)); break;
    case K_MODE: lv_snprintf(t, size, "%s", k->iambic_a ? tr(STR_MENU_IAMBIC_A) : tr(STR_MENU_IAMBIC_B)); break;
    case K_RATIO: lv_snprintf(t, size, "1:1:%d.%d", k->ratio10 / 10, k->ratio10 % 10); break;
    case K_RISE: lv_snprintf(t, size, "%dms", k->rise_ms); break;
    default: lv_snprintf(t, size, "%d%%", k->side); break;
    }
}

static int keep(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

/* the MAIN dial on row @i: @steps */
static void key_move(int i, int steps)
{
    struct radio_keyer *k = &radio_key;

    switch (i) {
    case K_TYPE: k->type = keep(k->type + steps, 0, 2); break;
    case K_POLARITY: k->reverse = steps > 0; break;
    case K_MODE: k->iambic_a = steps < 0; break;
    case K_RATIO: k->ratio10 = keep(k->ratio10 + steps, 28, 45); break;
    case K_RISE: k->rise_ms = keep(k->rise_ms + 2 * steps, 2, 8); break;
    default: k->side = keep(k->side + steps, 0, 100); break;
    }
    radio_ui_keyer_save();
}

/* a link list's row: its own name, or its page's as on its tile (DV GW) */
static const char *link_name(enum page list, int row)
{
    uint16_t id = menu_nav_link_name(list, row);
    const char *own = menu_nav_link_text(list, row);

    return id ? tr_id(id) : own ? own : item_name(menu_nav_link(list, row));
}

static void list_open(int i)
{
    char t[48];

    if (pg.at == P_AWARDSEL) {          /* a tap flips an award; the remote task keeps it in AWARDS.TXT */
        if (i >= 0 && i < SBX_NA_COUNT)
            needed_card_set_awards(needed_card_awards() ^ (1u << i));
        return;
    }
    if (pg.at == P_KEYSET) {            /* KEYER SET (upstream's): the MAIN dial changes the value, or stops */
        pg.edit = !pg.edit;
        return;
    }
    if (pg.at == P_TIME) {
        if (ntp_ui_is_open())
            return;                     /* over the list: the dial's push is not for a row under it */
        if (i == T_MODE) {              /* UTC Offset Mode: Manual <-> Auto (GPS), in place */
            tz_clock_set_auto(!tz_clock_auto());
            pg.edit = 0;
        } else if (i == T_OFFSET && tz_clock_auto()) {
            menu_ui_note(tr(STR_MENU_AUTO_GPS_FROM_THE));
        } else if (i == T_OFFSET) {     /* UTC Offset: the MAIN dial changes it, or stops */
            pg.edit = !pg.edit;
        } else if (i == T_ZONE) {
            menu_ui_note(tz_clock_auto() ? tr(STR_MENU_FROM_THE_GPS_POSITION)
                                         : tr(STR_MENU_TIME_ZONE_WITH_AUTO));
        } else if (i == T_NTP) {        /* its panel over the list (ntp_ui.h) */
            pg.edit = 0;
            ntp_ui_open(pg.root, BAR_H);
        } else                          /* the clock's rows: read only */
            menu_ui_note(tr(STR_MENU_FROM_THE_GPS_NOTHING));
        return;
    }
    if (pg.at == P_FUNC) {
        func_open(i);
        return;
    }
    if (pg.at == P_DVM) {
        if (i == DVMODE_N) {            /* the last row: dPMR, receive only (its EXIT: this list again) */
            want(P_DPMR);
            return;
        }
        pg.dv_mode = i;
        want(P_DVMODE);
        return;
    }
    if (pg.at == P_MYST) {
        my_open(i);
        return;
    }
    if (menu_nav_links(pg.at)) {        /* SET, DV's SETTINGS, App Settings: the row's page */
        enum page to = menu_nav_link(pg.at, i);

        if (to != P_NONE) {
            pg.ask_view = menu_nav_link_view(pg.at, i);        /* ... on its settings (DV GW's SETUP) */
            pg.ask_page = to;
            want(to);
            return;
        }
        lv_snprintf(t, sizeof t, tr(STR_MENU_NOT_YET), link_name(pg.at, i));
        menu_ui_note(t);
        return;
    }
    if (!pg.dv) {                       /* LSB, USB */
        quick_ssb_open(i);
        return;
    }
    if (i == Q_DASH) {
        close_all();
        call_ui_dash_open();
    } else if (i == Q_HISTORY) {
        close_all();
        call_ui_history_open();
    } else if (i == Q_CALL) {           /* OFF -> LINE -> CARD, in place */
        call_ui_set_show((call_ui_show() + 1) % CALL_SHOW_N);
    } else if (i == Q_TO_YOU) {
        close_all();
        call_alert_open();
    }
}

static void on_row(lv_event_t *e)
{
    int i = pg.top + (int)(intptr_t)lv_event_get_user_data(e);

    if (i >= pg.n) {
        if (pg.at == P_QUICK && !pg.n)  /* its one row: "Nothing for this mode yet" */
            menu_ui_note(tr(STR_MENU_QUICK_NOT_YET_IN));
        return;
    }
    if (i == pg.sel) {
        list_open(i);                   /* a second touch opens it */
    } else {
        pg.sel = i;
        pg.edit = 0;
    }
}

static void on_up(lv_event_t *e)
{
    (void)e;
    list_move(-1);
}

static void on_down(lv_event_t *e)
{
    (void)e;
    list_move(1);
}

static void build_list(enum page p)
{
    int x = p == P_QUICK ? 52 : 0, w = LV_HOR_RES - x - 66, rh = (LV_VER_RES - TOP - BAR_H) / ROWS;
    lv_obj_t *k;

    pg.list_x = x;
    pg.root = frame(x, p == P_QUICK ? tr(STR_MENU_QUICK_MENU) : p == P_TIME ? tr(STR_MENU_TIME_SET)
                       : p == P_FUNC ? tr(STR_MENU_FUNCTION)
                       : p == P_DVM ? tr(STR_MENU_DV_MODES) : p == P_MYST ? tr(STR_MENU_DV_MY_STATION)
                       : p == P_AWARDSEL ? tr(STR_MENU_NEEDED_AWARDS)
                       : p == P_DVSETS ? tr(STR_MENU_DV_SETTINGS)
                       : p == P_APPSET ? tr(STR_MENU_APP_SETTINGS)
                       : p == P_KEYSET ? tr(STR_MENU_KEYER_SET) : tr(STR_MENU_SET));
    pg.n = p == P_QUICK ? (pg.dv ? Q_N : quick_ssb() ? SSBRX_ROWS : 0) : p == P_TIME ? T_N : p == P_FUNC ? F_N
           : p == P_DVM ? DVMODE_N + 1 : p == P_MYST ? MY_N
           : p == P_AWARDSEL ? SBX_NA_COUNT
           : p == P_KEYSET ? K_N : menu_nav_links(p);
    if (p == P_APPSET)
        look_for_apps();                /* its rows that are card apps say if their file is missing */
    for (int r = 0; r < ROWS; r++) {
        lv_obj_t *b;

        if (ui_th_list == UI_LIST_TILES) {      /* the theme's list_style: each row a tile, a gap between */
            b = ui_box(pg.root, 4, BAR_H + r * rh + 2, w - 8, rh - 4);
            lv_obj_set_style_radius(b, UI_TILE_RADIUS, 0);
            lv_obj_set_style_border_width(b, 1, 0);
            lv_obj_set_style_border_color(b, ui_c(UI_EDGE), 0);
            lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
            lv_obj_set_style_bg_color(b, ui_c(UI_KEY), 0);
            lv_obj_set_style_bg_color(b, ui_c(UI_PRESSED), LV_STATE_PRESSED);
        } else {                                /* Classic: rows ruled off */
            b = ui_box(pg.root, 0, BAR_H + r * rh, w, rh);
            lv_obj_set_style_border_side(b, LV_BORDER_SIDE_BOTTOM, 0);
            lv_obj_set_style_border_width(b, 1, 0);
            lv_obj_set_style_border_color(b, ui_c(UI_EDGE), 0);
            lv_obj_set_style_bg_color(b, ui_c(UI_SELECT), 0);
        }
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b, on_row, LV_EVENT_CLICKED, (void *)(intptr_t)r);
        pg.row[r] = b;
        pg.row_text[r] = ui_text(b, &ui_font_bold_18, UI_FG, "");
        lv_obj_align(pg.row_text[r], LV_ALIGN_LEFT_MID, 14, 0);
        pg.row_value[r] = ui_text(b, &ui_font_bold_16, UI_CYAN, "");
        lv_obj_align(pg.row_value[r], LV_ALIGN_RIGHT_MID, -14, 0);
    }
    pg.thumb = ui_box(pg.root, w - 4, BAR_H, 3, 10);    /* where the page is in the list */
    lv_obj_set_style_bg_opa(pg.thumb, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(pg.thumb, ui_c(UI_DIM), 0);
    k = key(pg.root, w + 6, BAR_H + 4, 56, 84, on_up, 0);
    lv_obj_center(ui_text(k, &ui_font_bold_28, UI_FG, "\xE2\x96\xB2"));
    k = key(pg.root, w + 6, BAR_H + 94, 56, 84, on_down, 0);
    lv_obj_center(ui_text(k, &ui_font_bold_28, UI_FG, "\xE2\x96\xBC"));
    ui_return_icon(key(pg.root, w + 6, LV_VER_RES - TOP - 42, 56, 38, on_return, 0));
}

/* the UTC offset, quarter hours, as "UTC-05:00" */
static void offset_text(char *t, int size, int q)
{
    int m = q < 0 ? -q * 15 : q * 15;

    lv_snprintf(t, size, "UTC%c%02d:%02d", q < 0 ? '-' : '+', m / 60, m % 60);
}

/* the MAIN dial while TIME SET's value is being changed: @steps quarter
 * hours (Manual's offset; in Auto it is not changed) */
static void offset_move(int steps)
{
    struct settings s;
    int q;

    if (tz_clock_auto())
        return;
    settings_get(&s);
    q = s.utc_offset_q + steps;
    s.utc_offset_q = (int8_t)(q < -56 ? -56 : q > 56 ? 56 : q);    /* UTC-14:00 .. UTC+14:00 */
    settings_set(&s);
}

/* TIME SET's row @i: its name, its value into @t; 1 when it is greyed */
static int time_row(int i, const char **name, char *t, int size)
{
    static const uint16_t names[T_N] = {
        STR_MENU_UTC_OFFSET_MODE, STR_MENU_UTC_OFFSET, STR_MENU_TIME_ZONE, STR_MENU_LOCAL_TIME, STR_MENU_DATE_UTC, STR_MENU_TIME_UTC,
        STR_MENU_GPS_TIME_SYNC, STR_MENU_NTP_FUNCTION,
    };

    *name = i >= 0 && i < T_N ? tr_id(names[i]) : "";
    switch (i) {
    case T_MODE:   lv_snprintf(t, size, "%s", tz_clock_auto() ? tr(STR_MENU_AUTO_GPS) : tr(STR_MENU_MANUAL)); return 0;
    case T_OFFSET:
        offset_text(t, size, tz_clock_offset_q());
        if (tz_clock_auto())
            lv_snprintf(t + lv_strlen(t), size - (int)lv_strlen(t), tr(STR_MENU_AUTO));
        return 0;
    case T_ZONE:   tz_clock_zone(t, size); return !tz_clock_auto();
    case T_DATE:   utc_clock_date(t, size); return 0;
    case T_UTC:    utc_clock_utc(t, size); return 0;
    case T_LOCAL:  utc_clock_local(t, size); return 0;
    case T_SYNC:   utc_clock_sync(t, size); return 0;
    default:       ntp_ui_value(t, size); return 0;
    }
}

static void list_update(void)
{
    char t[48];
    int pages = (pg.n + ROWS - 1) / ROWS, h = LV_VER_RES - TOP - BAR_H;

    for (int r = 0; r < ROWS; r++) {
        int i = pg.top + r;
        const char *name = "", *value = "";
        int grey = 0, editing;

        if (i < pg.n) {
            if (pg.at == P_TIME) {
                grey = time_row(i, &name, t, sizeof t);
                value = t;
            } else if (pg.at == P_FUNC) {
                grey = func_row(i, &name, t, sizeof t);
                value = t;
            } else if (pg.at == P_AWARDSEL) {
                grey = awardsel_row(i, &name, t, sizeof t);
                value = t;
            } else if (pg.at == P_KEYSET) {
                name = tr_id(key_names[i]);
                key_value(t, sizeof t, i);
                value = t;
            } else if (pg.at == P_MYST) {
                name = tr_id(my_names[i]);
                my_value(t, sizeof t, i);
                value = t;
            } else if (menu_nav_links(pg.at)) {
                name = link_name(pg.at, i);
                if (not_installed(menu_nav_link(pg.at, i))) {   /* a card app not on the card: as its tile */
                    grey = 1;
                    value = tr(STR_APPS_NOT_INSTALLED_TILE);    /* (its page says what to copy) */
                }
            } else if (pg.at == P_DVM && i == DVMODE_N) {
                name = tr(STR_DVM_DPMR);
                value = tr(STR_DVM_DPMR_WHAT);
            } else if (pg.at == P_DVM) {
                name = dvmode_ui_name(i);
                dvmode_ui_summary(i, t, sizeof t);
                value = t;
            } else if (!pg.dv) {        /* QUICK in LSB, USB */
                grey = quick_ssb_row(i, &name, t, sizeof t);
                value = t;
            } else {
                name = quick_name(i);
                if (i == Q_CALL)
                    value = call_ui_show_name(call_ui_show());
            }
        } else if (pg.at == P_QUICK && !pg.n && r == 0) {
            name = tr(STR_MENU_NOTHING_FOR_THIS_MODE);
        }
        lv_label_set_text(pg.row_text[r], name);
        lv_obj_set_style_text_color(pg.row_text[r], ui_c(grey ? UI_FAINT : i < pg.n ? UI_FG : UI_DIM), 0);
        lv_label_set_text(pg.row_value[r], value);
        editing = (pg.at == P_TIME && pg.edit && i == T_OFFSET) || (pg.at == P_KEYSET && pg.edit && i == pg.sel);
        lv_obj_set_style_text_color(pg.row_value[r], ui_c(grey ? UI_FAINT : editing ? UI_AMBER : UI_CYAN), 0);
        if (ui_th_list == UI_LIST_TILES) {      /* a tile a row: the picked one in the select colour */
            lv_obj_set_style_bg_color(pg.row[r], ui_c(i == pg.sel && i < pg.n ? UI_SELECT : UI_KEY), 0);
            if (i < pg.n || *name)              /* rows past the list's end: no empty tiles */
                lv_obj_remove_flag(pg.row[r], LV_OBJ_FLAG_HIDDEN);
            else
                lv_obj_add_flag(pg.row[r], LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_set_style_bg_opa(pg.row[r], i == pg.sel && i < pg.n ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        }
    }
    if (pages < 1)
        pages = 1;
    lv_snprintf(t, sizeof t, "%d/%d", pg.top / ROWS + 1, pages);
    lv_label_set_text(pg.page_no, t);
    lv_obj_set_height(pg.thumb, h / pages);
    lv_obj_set_y(pg.thumb, BAR_H + (pg.top / ROWS) * h / pages);
}

/* ------------------------------------------------------------ the outside */

void menu_ui_open(void)
{
    /* the MENU key: MENU, from the radio's screen and from any page; on
     * MENU itself, closed again. EXIT is the step back. */
    if (pg.at == P_MENU && pg.want == P_NONE && !pg.ed) {
        close_all();
        return;
    }
    pg.sub = 0;
    pg.mark = -1;
    want_top(P_MENU);
}

void menu_ui_open_multi(void)
{
    menu_ui_open();
    tiles_turn(1);
}

void menu_ui_quick(void)
{
    if (pg.at == P_QUICK)
        close_all();
    else
        want_top(P_QUICK);              /* on its first row; EXIT: the radio's screen */
}

void menu_ui_show(enum page p)
{
    if (p > P_NONE && p < P_N)
        want(p);
}

int menu_ui_is_open(void)
{
    return pg.at != P_NONE;
}

const char *menu_ui_page(void)
{
    return menu_nav_name_at(pg.at, pg.sub);     /* a folder's second page: "MENU DV 2" */
}

const char *menu_ui_page_before(void)
{
    return pg.before == P_NONE ? "" : menu_nav_name(pg.before);
}

/* the page's list, choice or value moved by @steps: the MAIN dial's
 * detents, and MULTI's clicks on a page without a use of its own for it */
static void dial_steps(int steps)
{
    if (pg.ed && ed_over) {
        if (!ed_ta) {
            add_page += steps > 0 ? 1 : -1;
            open_add();
        }
    } else if (pg.ed)
        ed_go(ed_page() + (steps > 0 ? 1 : -1));
    else if (IS_TILES(pg.at))
        sub_turn(steps);   /* a folder of two pages: a page a detent */
    else if (pg.at == P_TIME && pg.edit)
        offset_move(steps);
    else if (pg.at == P_KEYSET && pg.edit)
        key_move(pg.sel, steps);
    else if (pg.at == P_REF)
        refcal_ui_dial(steps);
    else if (pg.at == P_MEM)
        memory_ui_dial(steps);
    else if (pg.at == P_DVMEM)
        dvmem_ui_dial(steps);
    else if (pg.at == P_REC)
        rec_ui_dial(steps);
    else if (pg.at == P_DVMODE)
        dvmode_ui_dial(steps);
    else if (pg.at == P_PIC)
        pic_ui_dial(steps);
    else if (pg.at == P_BT)
        bt_ui_dial(steps);         /* the paired list, past three */
    else if (pg.at == P_DMM)
        dmm_ui_dial(steps);        /* the alarm limit picked */
    else if (pg.at == P_DISP)
        display_ui_dial(steps);    /* the theme editor: a colour */
    else if (pg.at == P_HOTSPOT)
        hotspot_ui_dial(steps);    /* SETUP's LIST: the entry picked */
    else if (IS_LIST(pg.at))
        list_move(steps);
}

/* MULTI pressed and let go: the choice opens, as a second touch. It never
 * says yes to a question over a page */
static void multi_push(void)
{
    if (ask_box || pg.ed)
        return;
    if (tile_page() >= 0)
        tiles_push();
    else if (IS_LIST(pg.at) && pg.sel < pg.n)
        list_open(pg.sel);
    else if (pg.at == P_MEM)
        memory_ui_push();
    else if (pg.at == P_DVMEM)
        dvmem_ui_push();                /* USE */
    else if (pg.at == P_BBS)
        bbs_ui_push();                  /* the message picked opened */
    else if (pg.at == P_EMG)
        emg_ui_push();                  /* the net picked tuned */
    else if (pg.at == P_PIC)
        pic_ui_push();                  /* HISTORY, the picture picked, its zoom */
}

/* MULTI held 1 s over a page: EXIT, the page left or what is over it closed */
static void multi_poll(void)
{
    static const struct input_event back = { .type = INPUT_KEY, .id = KEY_EXIT, .value = 1 };

    if (!multi.on)
        return;
    if (pg.at != multi.at) {            /* the page went meanwhile */
        multi.on = 0;
    } else if (xTaskGetTickCount() - multi.down >= pdMS_TO_TICKS(1000)) {
        multi.on = 0;
        menu_ui_input(&back);
    }
}

int menu_ui_input(const struct input_event *e)
{
    if (stn_ui_input(e))                /* the station page, over any page and the main screen */
        return 1;
    if (pg.at == P_NONE || menu_nav_radios(e->type, e->id))
        return 0;                       /* the AF knob: the radio's, on every page */
    /* a popup over the page (the FUNCTION key's, My Station's entry):
     * EXIT closes it first, the page stays */
    if (ui_popup_is_open() && e->type == INPUT_KEY && e->id == KEY_EXIT) {
        if (e->value)
            ui_popup_close();
        return 1;
    }
    if (ui_popup_is_open() && pg.at == P_MYST)          /* the entry: the rest is its */
        return 1;
    if (e->type == INPUT_DIAL && e->id == DIAL_MAIN) {
        static int counts;              /* a step a detent (4 counts) */

        counts += e->value;
        if (counts / 4) {
            dial_steps(counts / 4);
        }
        counts %= 4;
        return 1;
    }
    if (e->type == INPUT_DIAL && e->id == DIAL_MULTI && pg.at == P_DISP && display_ui_multi(e->value))
        return 1;                       /* the theme editor: the role */
    if (e->id == DIAL_MULTI && e->type == INPUT_DIAL && ui_multi_popup_is_open()) {
        ui_multi_popup_turn(e->value);  /* the FT8 page's PWR: over the page */
        return 1;
    }
    if (e->type == INPUT_DIAL && e->id == DIAL_MULTI && pg.at == P_FT8) {
        ft8_ui_dial(e->value);          /* MULTI: picks a decode */
        return 1;
    }
    if (e->type == INPUT_DIAL && e->id == DIAL_MULTI && pg.at == P_CW) {
        cw_ui_dial(e->value);           /* MULTI: the pitch, 10 Hz a step */
        return 1;
    }
    if (e->type == INPUT_DIAL && e->id == DIAL_MULTI && pg.at == P_DVMEM) {
        dvmem_ui_dial(e->value);        /* MULTI: picks a repeater */
        return 1;
    }
    if (e->type == INPUT_DIAL && e->id == DIAL_MULTI && pg.at == P_APRS) {
        aprs_ui_dial(e->value);         /* MULTI: the list, or the radar's range */
        return 1;
    }
    if (e->type == INPUT_DIAL && e->id == DIAL_MULTI && pg.at == P_WSPR) {
        wspr_ui_dial(e->value);         /* MULTI: picks a spot */
        return 1;
    }
    if (e->type == INPUT_DIAL && e->id == DIAL_MULTI && pg.at == P_BBS) {
        bbs_ui_dial(e->value);          /* MULTI: the pick, or scrolling */
        return 1;
    }
    if (e->type == INPUT_DIAL && e->id == DIAL_MULTI && pg.at == P_RPTDIR) {
        rptdir_ui_dial(e->value);       /* MULTI: the repeater picked */
        return 1;
    }
    if (e->type == INPUT_DIAL && e->id == DIAL_MULTI && pg.at == P_CODEPLUG) {
        cp_ui_dial(e->value);           /* MULTI: the row picked */
        return 1;
    }
    if (e->type == INPUT_DIAL && e->id == DIAL_MULTI && pg.at == P_PRESETS) {
        preset_ui_dial(e->value);       /* MULTI: the preset picked */
        return 1;
    }
    if (e->type == INPUT_DIAL && e->id == DIAL_MULTI && pg.at == P_APPS) {
        apps_ui_dial(e->value);         /* MULTI: the app picked */
        return 1;
    }
    if (e->type == INPUT_DIAL && e->id == DIAL_MULTI && pg.at == P_VMEM) {
        vmem_ui_dial(e->value);         /* MULTI: the memory picked */
        return 1;
    }
    if (e->type == INPUT_DIAL && e->id == DIAL_MULTI && pg.at == P_DR) {
        dr_ui_dial(e->value);
        return 1;
    }
    if (e->type == INPUT_DIAL && e->id == DIAL_MULTI && pg.at == P_KEYER) {
        kmem_ui_dial(e->value);
        return 1;
    }
    if (e->type == INPUT_DIAL && e->id == DIAL_MULTI && pg.at == P_EMG) {
        emg_ui_dial(e->value);          /* MULTI: the net picked */
        return 1;
    }
    if (e->type == INPUT_DIAL && e->id == DIAL_MULTI && !ask_box && !pg.ed) {
        if (tile_page() >= 0)
            tiles_turn(e->value);       /* MENU, a folder: a tile a click */
        else if (pg.at != P_REF)        /* the reference: MAIN alone moves it */
            dial_steps(e->value);       /* no use of its own: as MAIN, a step a click */
        return 1;
    }
    if (e->type == INPUT_DIAL)
        return 1;                       /* PBT: nothing under a page */
    if (e->type != INPUT_KEY)
        return 0;
    if (e->id == KEY_MULTI_PUSH && pg.at != P_FT8 && !ui_multi_popup_is_open()) {    /* let go: opens; held 1 s: back (multi_poll) */
        if (e->value) {
            multi.on = 1;
            multi.at = pg.at;
            multi.down = xTaskGetTickCount();
        } else if (multi.on) {
            multi.on = 0;
            if (pg.at == multi.at)
                multi_push();
        }
        return 1;
    }
    if (!e->value)
        return 1;                       /* acts on the key going down */
    switch (e->id) {
    case KEY_EXIT:
        if (IS_EDIT(pg.at) && pg.edit)
            pg.edit = 0;
        else if (pg.at == P_TIME && ntp_ui_back())
            ;                           /* NTP Function's panel first */
        else if (pg.ed)
            ed_back();                  /* MENU's EDIT: a step back, then done */
        else if (pg.at == P_FUNC && (dup_ui_back() || lookup_ui_back()))
            ;                           /* the repeater shift's keypad, the logins first */
        else if (pg.at == P_DISP && display_ui_back())
            ;                           /* Start-up Morse's keyboard closed first */
        else if (pg.at == P_STATION && station_ui_back())
            ;                           /* the keyboard closed first */
        else if (pg.at == P_CS && cs_ui_back())
            ;                           /* the keyboard or the RX>CS list closed first */
        else if (pg.at == P_DTMF && dtmf_ui_back())
            ;                           /* the keypad closed first */
        else if (pg.at == P_DMM && dmm_ui_back())
            ;                           /* the alarm limit let go first */
        else if (pg.at == P_WLAN && wifi_ui_back())
            ;                           /* the list or the keyboard first */
        else if (pg.at == P_EMG && emg_ui_back())
            ;                           /* the confirm screen: CANCEL */
        else if (pg.at == P_APRS && aprs_ui_back())
            ;                           /* from a card or the map */
        else if (pg.at == P_NETVOICE && net_voice_ui_back())
            ;
        else if (pg.at == P_HOTSPOT && hotspot_ui_back())
            ;                           /* the keyboard first */
        else if (pg.at == P_PIC && pic_ui_back())
            ;                           /* the viewer first */
        else
            go_back();                  /* menu_nav.c */
        return 1;
    case KEY_MENU:
        menu_ui_open();
        return 1;
    case KEY_QUICK:
        menu_ui_quick();
        return 1;
    case KEY_MULTI_PUSH:                /* on FT8 alone, as it goes down */
        if (ui_multi_popup_is_open())
            ui_multi_popup_push();      /* its PWR popup: closed */
        else
            ft8_ui_push();              /* answer the decode picked */
        return 1;
    default:
        return 0;                       /* the others go on to the main screen */
    }
}

/* `ui open` (menu_ui_ask): asked from the remote task, taken by the gui
 * task's next update: (page | a folder's tile page << 8) + 1, 0 none */
static volatile int asked;

void menu_ui_ask(enum page p, int sub)
{
    if (p > P_NONE && p < P_N && sub >= 0 && sub < MENU_TP_N)
        asked = ((int)p | sub << 8) + 1;
}

/* back from a card app: the row to pick on the list asked for with it,
 * (that list | (row + 1) << 8) + 1, 0 none. The gui task's own: noted as
 * it starts (main.c), taken when the page asked opens. */
static int back_row;

void menu_ui_back_from_app(int page, const char *file)
{
    int sub, to = app_tile_back(page, &sub), row;

    if (to == P_NONE)
        return;                         /* the radio's screen */
    row = app_tile_back_row(to, file);
    back_row = row >= 0 && row < 255 ? (to | (row + 1) << 8) + 1 : 0;
    menu_ui_ask((enum page)to, sub);
}

/* the page asked opened as a touch on its tile would: a list on its first
 * row (nav_step), or on the row that started the app it is come back from
 * (back_row), a folder on the tile page asked, EMERGENCY on its confirm
 * screen. It was opened from nowhere: EXIT on it goes where menu_nav.c's
 * table says. */
static void open_asked(enum page p, int sub)
{
    const int b = back_row - 1;

    back_row = 0;
    ui_popup_close_all();
    ask_close();
    pg.sub = sub;
    pg.mark = -1;
    pg.top_row = b >= 0 && (b & 0xFF) == (int)p ? (b >> 8) - 1 : -1;
    emg_by_key = 0;
    want_top(p);
}

/* what SET > Function > FPGA (@item F_FPGA) or FPGA Running (F_FPGA_RUN)
 * says once picked, FPGATEST.BIN as last looked for (fpga_look_for) */
static void fpga_say(int item)
{
    uint8_t choice;                     /* the one field, not a whole struct settings */
    int restart, chosen;

    SETTINGS_FIELD(fpga_choice, &choice);
    chosen = fpga_choice_decode(choice);
    if (item == F_FPGA) {
        const char *say = fpga_choice_prompt(chosen, fpga_running(), dsp_files_ours_present(),
                                             fpga_next_release(), &restart);

        ask(say, restart ? tr(STR_MENU_RESTART) : 0, restart ? fpga_restart : 0);
    } else if (item == F_FPGA_RUN) {
        int next = fpga_choice_try(chosen, dsp_files_ours_present()) ? FPGA_OURS : FPGA_STOCK;

        if (next != fpga_running())
            ask(next != FPGA_OURS ? tr(STR_MENU_FPGA_STOCK_IS_CHOSEN)
                : fpga_next_release() ? tr(STR_MENU_FPGA_OPEN705_IS) : tr(STR_MENU_FPGA_OPEN705_TEST_IS), tr(STR_MENU_RESTART), fpga_restart);
        else
            menu_ui_note(fpga_running() != FPGA_OURS ? tr(STR_MENU_FPGA_RUNNING_STOCK)
                         : fpga_run_release() ? tr(STR_MENU_FPGA_RUNNING_OPEN705) : tr(STR_MENU_FPGA_RUNNING_OPEN705_TEST));
    }
}

/* a note asked from another task (LVGL is the gui task's only) */
static const char *volatile note_asked;

void menu_ui_note_ask(const char *t)
{
    note_asked = t;
}

/* ---- a page on its settings (menu_nav.h MENU_VIEW_*: a row of SET > App
 * Settings, or of DV's SETTINGS) */

/* @p, just built, shown on them. A card app is told by its page
 * (build_app: app_go.c hands it "view=setup"). */
static void view_show(enum page p, int view)
{
    if (p == P_HOTSPOT)
        hotspot_ui_setup();
    else if (p == P_NETVOICE)
        net_voice_ui_setup(view == MENU_VIEW_ECHOLINK);
    else if (p == P_BBS)
        bbs_ui_setup();
}

/* 0: @p's settings, a view over the page, have closed (their own return
 * key, EXIT): the page is left with them, back to the list. Settings that
 * are one of the page's own views (BBS' SET) stay with the page, and a
 * card app sees to its own (apps/kit/kit_page.h). */
static int view_open(enum page p)
{
    return p == P_HOTSPOT ? hotspot_ui_in_setup() : p == P_NETVOICE ? net_voice_ui_in_setup() : 1;
}

/* The page asked for (pg.want) is about to be shown in place of the one
 * open (pg.at; P_NONE: the radio's screen), or the menu closed: what EXIT
 * on it will go back to, kept in pg.hist (menu_nav.h). A page opened
 * starts afresh: a folder on its first page, a list on its first row; a
 * page gone back to is as it was left. */
static void nav_step(void)
{
    /* the page open as it is left: its tile page, its row (on tiles: MULTI's tile) */
    const struct menu_at from = { .page = (uint8_t)pg.at, .sub = (uint8_t)pg.sub,
                                  .sel = (int16_t)(IS_TILES(pg.at) ? pg.mark : pg.sel), .top = (int16_t)pg.top };
    struct menu_at gone;
    const int row = pg.top_row;         /* open_asked's, for this step alone */

    pg.top_row = -1;
    if (pg.close) {
        menu_hist_clear(&pg.hist);
        return;
    }
    switch (pg.nav) {
    case NAV_OPEN:
        menu_hist_open(&pg.hist, &from, pg.want);
        break;
    case NAV_TOP:
        menu_hist_clear(&pg.hist);
        break;
    case NAV_BACK:
        if (pg.back_known)
            menu_hist_back(&pg.hist, &gone);
        menu_hist_at(&pg.hist, pg.want);
        pg.sub = pg.back.sub;
        if (IS_TILES(pg.want)) {
            pg.mark = pg.back_known ? pg.back.sel : -1;     /* MULTI's tile as it was left */
        } else if (pg.back_known || pg.back.sel >= 0) {
            pg.sel = pg.back.sel;
            pg.top = pg.back.top;
        }
        return;
    default:
        menu_hist_at(&pg.hist, pg.want);
        return;
    }
    if (pg.want == pg.at)
        return;                         /* the same page built again: as it is */
    if (pg.nav == NAV_OPEN) {
        pg.mark = -1;                   /* MULTI's mark was the page before's */
        if (IS_TILES(pg.want))
            pg.sub = 0;                 /* (NAV_TOP: the tile page and the mark asked for) */
    }
    if (IS_LIST(pg.want)) {
        pg.sel = pg.top = 0;
        if (pg.nav == NAV_TOP && row > 0 && row < menu_nav_links(pg.want)) {
            pg.sel = row;               /* back from an app: the row that started it */
            pg.top = row - row % ROWS;
        }
    }
}

void menu_ui_update(int dv)
{
    int a = asked;
    const char *n = note_asked;

    upd_ui_watch();
    pg.dv = dv;
    multi_poll();
    if (a) {
        asked = 0;
        open_asked((enum page)((a - 1) & 0xFF), (a - 1) >> 8);
    }
    if (n) {
        note_asked = 0;
        menu_ui_note(n);
    }
    qso_entry_poll();                   /* `qso offer` / `qso close` (ui_cmd.c) */
    if (note && xTaskGetTickCount() - note_at > note_for) {
        lv_obj_delete(note);
        note = 0;
    }
    fpga_look_poll();                   /* SET > Function > FPGA's answer, once looked */
    if (IS_TILES(pg.at) && tiles_seq != apps_there_seq() && !pg.held && !pg.ed && pg.want == P_NONE && !pg.close)
        want_keep(pg.at);               /* a card app's file come or gone: its tile says so */
    lay_poll();
    if (pg.close || pg.want != P_NONE) {
        if (pg.ed && (pg.close || !IS_TILES(pg.want)))
            ed_end();                   /* another page, or the radio: the edit ends, saved */
        nav_step();                     /* where EXIT on the page asked for goes back to */
        /* the view asked with a page (a row of App Settings): that page's,
         * opened, and no other's; the same page built again stays on it */
        if (pg.close || pg.nav != NAV_KEEP || pg.want != pg.at)
            pg.view = !pg.close && pg.nav == NAV_OPEN && pg.ask_page == pg.want ? pg.ask_view : MENU_VIEW_NONE;
        pg.ask_view = MENU_VIEW_NONE;
        pg.ask_page = P_NONE;
        ed_over = ed_ta = 0;            /* (they go with the page) */
        ask_close();                    /* a question over the page goes with it */
        if (pg.root)
            lv_obj_delete(pg.root);
        if (pg.at == P_GPS)
            gps_ui_closed();
        if (pg.at == P_REF)
            refcal_ui_closed();
        if (pg.at == P_WLAN)
            wifi_ui_closed();
        if (pg.at == P_BATT)
            battery_ui_closed();
        if (pg.at == P_BT)
            bt_ui_closed();
        if (pg.at == P_OTHERS)
            others_ui_closed();
        if (pg.at == P_FUNC) {
            dup_ui_closed();
            lookup_ui_closed();
        }
        if (pg.at == P_TIME)
            ntp_ui_closed();
        if (pg.at == P_DISP)
            display_ui_closed();
        if (pg.at == P_SD)
            sdcard_ui_closed();
        if (pg.at == P_SYSCHK)
            sys_check_ui_closed();
        if (pg.at == P_CONN)
            conn_ui_closed();
        if (pg.at == P_TONE)
            tone_ui_closed();
        if (pg.at == P_FILTERS)
            filter_ui_closed();
        if (pg.at == P_TXEQ)
            txeq_ui_closed();
        if (pg.at == P_XVERT)
            xvert_ui_closed();
        if (pg.at == P_HSPASS)
            hsp_ui_closed();
        if (pg.at == P_VOICE)
            voice_ui_closed();
        if (pg.at == P_MEM)
            memory_ui_closed();
        if (pg.at == P_SCAN)
            scan_ui_closed();
        if (pg.at == P_FT8)
            ft8_ui_closed();
        if (pg.at == P_CW)
            cw_ui_closed();
        if (pg.at == P_APRS)
            aprs_ui_closed();
        if (pg.at == P_WSPR)
            wspr_ui_closed();
        if (pg.at == P_BBS)
            bbs_ui_closed();
        if (pg.at == P_HOME)
            home_ui_closed();
        if (pg.at == P_METER)
            meter_ui_closed();
        if (pg.at == P_SWR)
            swr_ui_closed();
        if (pg.at == P_MPAD)
            mpad_ui_closed();
        if (pg.at == P_LOG)
            log_ui_closed();
        if (pg.at == P_STATION)
            station_ui_closed();
        if (pg.at == P_SETUP)
            setup_ui_closed();          /* seen, unless it handed over to a page */
        if (pg.at == P_UPDATE)
            upd_ui_closed();
        if (pg.at == P_AUDIO)
            audio_ui_closed();
        if (pg.at == P_REC)
            rec_ui_closed();
        if (pg.at == P_DVMODE)
            dvmode_ui_closed();
        if (pg.at == P_CS)
            cs_ui_closed();
        if (pg.at == P_DVMEM)
            dvmem_ui_closed();
        if (pg.at == P_DVSET)
            dv_set_ui_closed();
        if (pg.at == P_DVRPT)
            dv_rpt_ui_closed();         /* back to the output */
        if (pg.at == P_REPLY)
            dv_reply_ui_closed();
        if (pg.at == P_DTMF)
            dtmf_ui_closed();
        if (pg.at == P_PIC)
            pic_ui_closed();
        if (pg.at == P_HOTSPOT)
            hotspot_ui_closed();
        if (pg.at == P_WORLD)
            world_ui_closed();
        if (pg.at == P_DMM)
            dmm_ui_closed();
        if (pg.at == P_POTA)
            pota_ui_closed();
        if (pg.at == P_SCOUT)
            scout_ui_closed();
        if (pg.at == P_RPTDIR)
            rptdir_ui_closed();         /* the search stopped, its memory back */
        if (pg.at == P_CODEPLUG)
            cp_ui_closed();             /* a question under way dropped */
        if (pg.at == P_NETVOICE)
            net_voice_ui_closed();      /* its card buffer let go */
        if (pg.at == P_PRESETS)
            preset_ui_closed();         /* a read under way let go, its buffer back */
        if (pg.at == P_VMEM)
            vmem_ui_closed();           /* stopped, the memory back */
        if (pg.at == P_PCTX)
            usb_tx_ui_closed();         /* stopped */
        if (pg.at == P_APPS)
            apps_ui_closed();
        if (pg.at == P_CONTEST)
            contest_ui_closed();        /* the log back to the heap */
        if (pg.at == P_EMG)
            emg_ui_closed();            /* the screen and the radio put back */
        if (pg.at == P_DR)
            dr_ui_closed();
        if (pg.at == P_KEYER)
            kmem_ui_closed();
        if (pg.at == P_TUNER)
            tuner_ui_closed();          /* a tune stopped */
        if (pg.at == P_FD)
            fd_ui_closed();             /* the network closed, the log kept */
        if (app_tile(pg.at))
            app_go_closed();
        pg.root = 0;
        pg.at = P_NONE;
        pg.edit = 0;
        if (!pg.close) {
            if (ui_popup_is_open())
                ui_popup_close();
            pg.at = pg.want;
            if (page_of_its_own(pg.at))
                pg.before = pg.at;      /* what a bug report is about (menu_ui_page_before) */
            if (pg.at != pg.wiz_to)
                pg.wiz_to = P_NONE;     /* the wizard's way back: for the page it handed over to only */
            if (IS_TILES(pg.at))
                build_tiles();
            else if (app_tile(pg.at))
                build_app(app_tile(pg.at));
            else if (pg.at == P_GPS)
                build_gps();
            else if (pg.at == P_REF)
                build_ref();
            else if (pg.at == P_WLAN)
                build_wlan();
            else if (pg.at == P_BATT)
                build_batt();
            else if (pg.at == P_BT)
                build_bt();
            else if (pg.at == P_OTHERS)
                build_others();
            else if (pg.at == P_DISP)
                build_disp();
            else if (pg.at == P_SD)
                build_sd();
            else if (pg.at == P_SYSCHK)
                build_syschk();
            else if (pg.at == P_CONN)
                build_conn();
            else if (pg.at == P_TONE)
                build_tone();
            else if (pg.at == P_FILTERS)
                build_filters();
            else if (pg.at == P_TXEQ)
                build_txeq();
            else if (pg.at == P_XVERT)
                build_xvert();
            else if (pg.at == P_HSPASS)
                build_hspass();
            else if (pg.at == P_VOICE)
                build_voice();
            else if (pg.at == P_MEM)
                build_mem();
            else if (pg.at == P_SCAN)
                build_scan();
            else if (pg.at == P_FT8)
                build_ft8();
            else if (pg.at == P_CW)
                build_cw();
            else if (pg.at == P_APRS)
                build_aprs();
            else if (pg.at == P_WSPR)
                build_wspr();
            else if (pg.at == P_BBS)
                build_bbs();
            else if (pg.at == P_HOME)
                build_home();
            else if (pg.at == P_METER)
                build_meter();
            else if (pg.at == P_SWR)
                build_swr();
            else if (pg.at == P_MPAD)
                build_mpad();
            else if (pg.at == P_LOG)
                build_log();
            else if (pg.at == P_STATION)
                build_station();
            else if (pg.at == P_SETUP)
                build_setup();
            else if (pg.at == P_UPDATE)
                build_update();
            else if (pg.at == P_AUDIO)
                build_audio();
            else if (pg.at == P_REC)
                build_rec();
            else if (pg.at == P_DVMODE)
                build_dvmode();
            else if (pg.at == P_CS)
                build_cs();
            else if (pg.at == P_DVMEM)
                build_dvmem();
            else if (pg.at == P_DVSET)
                build_dvset();
            else if (pg.at == P_DVRPT)
                build_dvrpt();
            else if (pg.at == P_REPLY)
                build_reply();
            else if (pg.at == P_DTMF)
                build_dtmf();
            else if (pg.at == P_PIC)
                build_pic();
            else if (pg.at == P_HOTSPOT)
                build_hotspot();
            else if (pg.at == P_WORLD)
                build_world();
            else if (pg.at == P_DMM)
                build_dmm();
            else if (pg.at == P_POTA)
                build_pota();
            else if (pg.at == P_SCOUT)
                build_scout();
            else if (pg.at == P_CONTEST)
                build_contest();
            else if (pg.at == P_EMG)
                build_emg();
            else if (pg.at == P_RPTDIR)
                build_rptdir();
            else if (pg.at == P_CODEPLUG)
                build_codeplug();
            else if (pg.at == P_NETVOICE)
                build_net_voice();
            else if (pg.at == P_PRESETS)
                build_presets();
            else if (pg.at == P_VMEM)
                build_vmem();
            else if (pg.at == P_PCTX)
                build_pctx();
            else if (pg.at == P_APPS)
                build_apps();
            else if (pg.at == P_DR)
                build_dr();
            else if (pg.at == P_KEYER)
                build_kmem();
            else if (pg.at == P_TUNER)
                build_tuner();
            else if (pg.at == P_FD)
                build_fd();
            else
                build_list(pg.at);
            pg.view_seen = 0;
            if (pg.view)
                view_show(pg.at, pg.view);      /* on its settings (a row of App Settings) */
        }
        if (note)
            lv_obj_move_foreground(note);   /* a note a page left (PRESETS' tuned) over the next page */
        if (pg.close)
            pg.wiz_to = P_NONE;         /* closed: opened again, it is not the wizard's */
        pg.close = 0;
        pg.want = P_NONE;
    }
    /* a page opened on its settings is left when they close (their own
     * return key, EXIT): back to the list it was opened from. Settings
     * that never opened (no memory for the page: it says so) leave the
     * page as its tile opens it. */
    if (pg.view && pg.at != P_NONE && !view_open(pg.at)) {
        pg.view = MENU_VIEW_NONE;
        if (pg.view_seen)
            go_back();
    } else if (pg.view) {
        pg.view_seen = 1;
    }
    if (IS_LIST(pg.at))
        list_update();
    if (pg.at == P_GPS)
        gps_ui_update();
    if (pg.at == P_REF)
        refcal_ui_update();
    if (pg.at == P_WLAN)
        wifi_ui_update();
    if (pg.at == P_BATT)
        battery_ui_update();
    if (pg.at == P_BT)
        bt_ui_update();
    if (pg.at == P_OTHERS)
        others_ui_update();
    if (pg.at == P_DISP)
        display_ui_update();
    if (pg.at == P_SD)
        sdcard_ui_update();
    if (pg.at == P_SYSCHK)
        sys_check_ui_update();
    if (pg.at == P_CONN)
        conn_ui_update();
    if (pg.at == P_TONE)
        tone_ui_update();
    if (pg.at == P_FILTERS)
        filter_ui_update();
    if (pg.at == P_TXEQ)
        txeq_ui_update();
    if (pg.at == P_XVERT)
        xvert_ui_update();
    if (pg.at == P_HSPASS)
        hsp_ui_update();
    if (pg.at == P_VOICE)
        voice_ui_update();
    if (pg.at == P_MEM)
        memory_ui_update();
    if (pg.at == P_SCAN)
        scan_ui_update();
    if (pg.at == P_FT8)
        ft8_ui_update();
    if (pg.at == P_CW)
        cw_ui_update();
    if (pg.at == P_APRS)
        aprs_ui_update();
    if (pg.at == P_WSPR)
        wspr_ui_update();
    if (pg.at == P_BBS)
        bbs_ui_update();
    if (pg.at == P_HOME)
        home_ui_update();
    if (pg.at == P_METER)
        meter_ui_update();
    if (pg.at == P_SWR)
        swr_ui_update();
    if (pg.at == P_MPAD)
        mpad_ui_update();
    if (pg.at == P_LOG)
        log_ui_update();
    if (pg.at == P_STATION)
        station_ui_update();
    if (pg.at == P_SETUP)
        setup_ui_update();
    if (pg.at == P_UPDATE)
        upd_ui_update();
    if (pg.at == P_AUDIO)
        audio_ui_update();
    if (pg.at == P_REC)
        rec_ui_update();
    if (pg.at == P_DVMODE)
        dvmode_ui_update();
    if (pg.at == P_CS)
        cs_ui_update();
    if (pg.at == P_DVMEM)
        dvmem_ui_update();
    if (pg.at == P_DVSET)
        dv_set_ui_update();
    if (pg.at == P_DVRPT)
        dv_rpt_ui_update();
    if (pg.at == P_REPLY)
        dv_reply_ui_update();
    if (pg.at == P_DTMF)
        dtmf_ui_update();
    if (pg.at == P_PIC)
        pic_ui_update();
    if (pg.at == P_HOTSPOT)
        hotspot_ui_update();
    if (pg.at == P_WORLD)
        world_ui_update();
    if (pg.at == P_DMM)
        dmm_ui_update();
    if (pg.at == P_POTA)
        pota_ui_update();
    if (pg.at == P_SCOUT)
        scout_ui_update();
    if (pg.at == P_CONTEST)
        contest_ui_update();
    if (pg.at == P_EMG)
        emg_ui_update();
    if (pg.at == P_RPTDIR)
        rptdir_ui_update();
    if (pg.at == P_CODEPLUG)
        cp_ui_update();
    if (pg.at == P_NETVOICE)
        net_voice_ui_update();
    if (pg.at == P_PRESETS)
        preset_ui_update();
    if (pg.at == P_VMEM)
        vmem_ui_update();
    if (pg.at == P_PCTX)
        usb_tx_ui_update();
    if (pg.at == P_APPS)
        apps_ui_update();
    if (pg.at == P_DR)
        dr_ui_update();
    if (pg.at == P_KEYER)
        kmem_ui_update();
    if (pg.at == P_TUNER)
        tuner_ui_update();
    if (pg.at == P_FD)
        fd_ui_update();
    if (app_tile(pg.at))
        app_go_update();
    dmm_ui_tick();                      /* the DMM alarm's bubble, the page open or not */
}
