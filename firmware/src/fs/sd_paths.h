/* Every name on the SD card in one place (docs/SD_LAYOUT.md). No other
 * source spells a card file or folder name: it uses these
 * (tools/test_sd_paths.py checks). FAT here is 8.3 only (fat.c): a name
 * is at most 8 characters, a dot and 3. Names a module makes up (a
 * picture's SSTV0001.BMP, a message's MSG00042.TXT) are made by that
 * module's name function in the folder named here. */
#ifndef SD_PATHS_H
#define SD_PATHS_H

#include <stdint.h>

#define SDP_OLD_HOME "IC-705"           /* \IC-705: the programs, the settings, what tools put there */

/* "\IC-705" and "\IC-705\NAME", for the screen and the log */
#define SDP_OLD_PATH     "\\" SDP_OLD_HOME
#define SDP_IN_OLD(name) SDP_OLD_PATH "\\" name

/* ---- in \IC-705, kept there: BOOT.BIN's hook, the stock firmware and
 * the tools (tools/ic705_update.py, release.py, shackbox_setup.py) look
 * for them there */
#define SDP_BOOT        "BOOT.BIN"      /* the boot stage, loaded by the hook */
#define SDP_APP         "APP.BIN"       /* the radio program */
#define SDP_DSPPROG     "DSPPROG.BIN"   /* the SHARC's program (dsp_files.c) */
#define SDP_FPGA        "FPGA.BIN"      /* the FPGA's design, cut from the radio's flash */
#define SDP_FPGATEST    "FPGATEST.BIN"  /* Open705's FPGA design, on trial */
#define SDP_FPGA_MAX    (512u * 1024u)  /* FPGA.BIN, FPGATEST.BIN: read at most (dsp_files.c); the flash keeps 0x80000 */
#define SDP_DSPPROG_MAX (256u * 1024u)  /* DSPPROG.BIN: read at most (dsp_files.c); the flash keeps 0x40000 */
#define SDP_APPS_DIR    "APPS"          /* the apps BOOT.BIN starts for ShackBox (lib/app_image.h, docs/APPS.md), read only */
#define SDP_APP_HAMCLOCK "HAMCLOCK.BIN" /* APPS\HAMCLOCK.BIN: the HamClock app (apps/hamclock) */
#define SDP_APP_MAP     "MAP.BIN"       /* APPS\MAP.BIN: the offline street map app (apps/map) */
#define SDP_APP_JS8     "JS8.BIN"       /* APPS\JS8.BIN: the JS8 app (apps/js8), MENU > DIGITAL > JS8 */
#define SDP_APP_NAVTEX  "NAVTEX.BIN"    /* APPS\NAVTEX.BIN: the NAVTEX page (apps/navtex) */
#define SDP_APP_ACARS   "ACARS.BIN"     /* APPS\ACARS.BIN: the ACARS page (apps/acars) */
#define SDP_APP_DSC     "DSC.BIN"       /* APPS\DSC.BIN: the marine DSC page (apps/dsc) */
#define SDP_APP_FOX     "FOX.BIN"       /* APPS\FOX.BIN: the FOX page (apps/fox) */
#define SDP_APP_SAT     "SAT.BIN"       /* APPS\SAT.BIN: the SAT page (apps/sat) */
#define SDP_APP_HELL    "HELL.BIN"      /* Hellschreiber */
#define SDP_APP_SSTV    "SSTV.BIN"      /* slow-scan TV pictures */
#define SDP_APP_MORSE   "MORSE.BIN"     /* the Morse trainer */
#define SDP_APP_POCSAG  "POCSAG.BIN"    /* pager messages (POCSAG) */
#define SDP_APP_PACKET  "PACKET.BIN"    /* the packet monitor (apps/packet) */
#define SDP_APP_AIS     "AIS.BIN"       /* ships by AIS */
#define SDP_APP_DPMR    "DPMR.BIN"      /* dPMR calls */
#define SDP_APP_RTTY    "RTTY.BIN"      /* RTTY */
#define SDP_APP_PSK     "PSK.BIN"       /* PSK31 and PSK63 */
#define SDP_APP_OLIVIA  "OLIVIA.BIN"    /* Olivia */
#define SDP_APP_WEATHER "WEATHER.BIN"   /* weather over Wi-Fi */
#define SDP_APP_DXC     "DXC.BIN"       /* DX cluster spots over Wi-Fi (receive only) */
#define SDP_APP_MESH    "MESHCORE.BIN"  /* APPS\MESHCORE.BIN: a MeshCore mesh through your own LoRa board (apps/meshcore) */
#define SDP_APP_ARDOP   "ARDOP.BIN"     /* ARDOP */
#define SDP_APP_WINLINK "WINLINK.BIN"   /* Winlink mail */
#define SDP_APP_WLGW    "WLGW.BIN"      /* the Winlink gateway list */
#define SDP_APP_XARA    "XARA.BIN"      /* APPS\XARA.BIN: the XARA ARQ modem app (apps/xara); its picture on APPS */
#define SDP_APP_FREEDV  "FREEDV.BIN"    /* APPS\FREEDV.BIN: the FreeDV app (apps/freedv); its picture on APPS */
#define SDP_APP_BEACONS "BEACONS.BIN"   /* APPS\BEACONS.BIN: the NCDXF/IARU beacon monitor (apps/beacons) */
#define SDP_APP_CWSKIM  "CWSKIM.BIN"    /* APPS\CWSKIM.BIN: the CW skimmer app (apps/cwskim); its picture on APPS */
#define SDP_APP_WEFAX   "WEFAX.BIN"     /* APPS\WEFAX.BIN: the weather fax app (apps/wefax); its picture on APPS */
#define SDP_APP_JT9     "JT9.BIN"       /* APPS\JT9.BIN: the JT9 receive app (apps/weak); its picture on APPS */
#define SDP_APP_PROP    "PROP.BIN"      /* APPS\PROP.BIN: the HF propagation estimate app (apps/prop); its picture on APPS */
#define SDP_APP_ROUTE   "ROUTE.BIN"     /* APPS\ROUTE.BIN: the route planner app (apps/route); its picture on APPS */
#define SDP_APP_CUBESAT "CUBESAT.BIN"   /* APPS\CUBESAT.BIN: the 1200 bps BPSK satellite telemetry app (apps/cubesat); its picture on APPS */
#define SDP_APP_P25TRUNK "P25TRUNK.BIN" /* APPS\P25TRUNK.BIN: the P25 Phase 1 trunk follower (apps/p25trunk), receive only */
#define SDP_APP_AWARDS  "AWARDS.BIN"    /* APPS\AWARDS.BIN: the AWARDS page (apps/awards); its picture on APPS */
#define SDP_APP_LOG     "LOG.BIN"       /* APPS\LOG.BIN: the LOG page (apps/log): the one logbook, browse/search/export */
#define SDP_APP_LOGSEND "LOGSEND.BIN"   /* APPS\LOGSEND.BIN: LOG SEND (apps/logsend): load the LoTW certificate; never transmits */
#define SDP_APP_MESSAGES "MESSAGES.BIN" /* APPS\MESSAGES.BIN: the message forms app (apps/messages); its picture on APPS */
/* MESSAGES.BIN's folder (apps/messages/msg_store.c): its own folder in
 * \SHACKBOX, made by the app if missing (not a kind: only the app reads
 * and writes it). Saved messages are MSGnnnnn.TXT (msg_form.c's name
 * pattern); the two draft files keep a half-finished form so it survives a
 * power cut */
#define SDP_D_MESSAGES  "MESSAGES"
#define SDP_MSG_RG_DRAFT  "RGDRAFT.TXT"  /* a radiogram being written */
#define SDP_MSG_ICS_DRAFT "ICSDRAFT.TXT" /* an ICS-213 being written */
/* a card app's own files (apps/kit/kit_file.c, the SDK): \SHACKBOX\APPDATA\
 * and a folder of the app's name, made by its first write */
#define SDP_D_APPDATA   "APPDATA"
#define SDP_APP_NETS    "NETS.BIN"      /* APPS\NETS.BIN: the net finder (apps/nets); its picture on APPS */
#define SDP_APP_WWV     "WWV.BIN"       /* APPS\WWV.BIN: the WWV/WWVH time-signal app (apps/wwv); its picture on APPS */
#define SDP_APP_SELCAL  "SELCAL.BIN"    /* APPS\SELCAL.BIN: the SELCAL alert page (apps/selcal); airband, RX only */
#define SDP_APP_NWRSAME "NWRSAME.BIN"   /* APPS\NWRSAME.BIN: the NOAA Weather Radio SAME alert app (apps/nwrsame); its picture on APPS */
#define SDP_APP_ALE     "ALE.BIN"       /* APPS\ALE.BIN: the 2G ALE receive app (apps/ale); its picture on APPS */
/* XARA.BIN's card queue (apps/xara/xara_q.h): its own folder in \SHACKBOX,
 * made at start with the others (sdp_start) and by the app if missing (not
 * a kind: only the app reads and writes it) */
#define SDP_D_XARA      "XARA"
#define XARA_CFG_FILE   "XARA.TXT"      /* TARGET=, MODE= */
#define XARA_SEND_FILE  "SEND.BIN"      /* to send in the next connected session */
#define XARA_SENT_FILE  "SENT.BIN"      /* ... once given to it */
#define XARA_RECV_FILE  "RECV.BIN"      /* received, appended */
#define SDP_SETTINGS    "SETTINGS.BIN"  /* settings.c: written in turn with SETTINGS.BAK */
#define SDP_SETTINGS_B  "SETTINGS.BAK"
#define SETTINGS_COPY   "SETBAK.BIN"    /* SET > SD Card's copy */
#define SDP_EEPR705     "EEPR705.BIN"   /* eebackup.c: the two EEPROMs, and their notes */
#define SDP_EEPR706     "EEPR706.BIN"
#define SDP_EEPROM_TXT  "EEPROM.TXT"
#define SDP_EECHECK     "EECHECK.TXT"
#define WIFI_FILE       "WIFI.TXT"      /* wifi.c */
#define SDP_LOG0        "LOG.TXT"       /* log_card.c: the log, LOG1..3 the older parts */
#define SDP_LOG1        "LOG1.TXT"
#define SDP_LOG2        "LOG2.TXT"
#define SDP_LOG3        "LOG3.TXT"
#define JS8_DICT_FILE   "JS8JSC.BIN"    /* js8_dict.c (JS8.BIN): JS8's JSC dictionary, JS8Core's, read only; may be missing (docs/JS8.md) */
#define JS8_INBOX_FILE  "JS8INBOX.BIN"  /* js8_inbox.c (JS8.BIN): the store-and-forward notes; made and rewritten by the app, private */
#define IDS_FILE        "IDS.BIN"       /* ids.c: the DMR ID database (SDP_CONFIG; megabytes: one in \IC-705 is used there, not moved) */
#define IDS_CSV         "USER.CSV"      /* ids_make.c (SDP_CONFIG): the list of DMR IDs you downloaded from RadioID.net, read only */
#define IDS_NEW         "IDSNEW.TMP"    /* ... IDS.BIN being made from it, renamed once whole and checked */
#define IDS_WAS         "IDSOLD.TMP"    /* ... the one before, between the two renames */
#define IDS_SORT_A      "IDSORTA.TMP"   /* ... the list being sorted, if it is not in the order of its IDs */
#define IDS_SORT_B      "IDSORTB.TMP"
#define LANG_CARD_NAME  "LANG.TXT"      /* lang_card.c: the screen's words in another language, read only */
#define LANG_FONT_NAME  "LANG.FNT"      /* lang_card.c: the letters LANG.TXT needs (ui/lang_font.h), read only */
#define SDP_SAT_DIR     "SAT"           /* sat_trk.c, read only: */
#define SDP_SAT_TLE     "TLE.TXT"
#define SDP_SAT_SATS    "SATS.TXT"
#define SDP_SAT_TLE_MAX  (48u * 1024u)  /* TLE.TXT read at most (CelesTrak's amateur set is ~20 kB) */
#define SDP_SAT_SATS_MAX (8u * 1024u)

/* ---- the files you edit: \SHACKBOX\CONFIG (enum sdp_file), moved there
 * once from \IC-705 (sdp_move); found with sdp_file_dir. SCANLOG.CSV is
 * in \SHACKBOX\LOGS, not moved. */
#define MEM_FILE        "MEMORY.CSV"    /* memory.c */
#define MEM_705_FILE    "MEMORY.705"    /* memory.c: Open705's own MEMORY.CSV, kept when ours is first written; private */
#define CHIRP_FILE      "CHIRP.CSV"     /* chirp_file.c: MENU > RADIO > MEMORY's CHIRP import and export, private */
#define MEMEXT_FILE     "MEMEXT.CSV"    /* chirp_file.c: the channels' extras beside MEMORY.CSV (tones, offset,
                                         * receive-only mark), written by a CHIRP import; private */
#define MEM_OLD_FILE    "MEMORY.OLD"    /* chirp_file.c: MEMORY.CSV as it was before an import, private */
#define MEMEXT_OLD_FILE "MEMEXT.OLD"    /* chirp_file.c: MEMEXT.CSV as it was before an import, private */
#define SCAN_FILE       "SCANNER.CSV"   /* scanner_file.c: SCAN > SCANNER's channel list, private; its ADD key adds a line */
#define SCAN_FILE_TMP   "SCANNER.TMP"   /* ... the list with the line added, renamed once whole (csv_edit.h) */
#define SCAN_FILE_OLD   "SCANNER.OLD"   /* ... the list before it */
#define TRUNK_FILE      "TRUNK.CSV"     /* P25TRUNK.BIN (apps/p25trunk): the P25 trunk follower's control channels, talk groups and names; read only, private */
#define SCAN_LISTS_EXT  "CSV"           /* \SHACKBOX\CONFIG\SCAN\NAME.CSV: the other scan lists, private; .TMP and .OLD as above */
#define SCAN_STATE      "STATE.TXT"     /* ... which are on, their groups and lockouts: ShackBox's own */
#define SCAN_STATE_TMP  "STATE.TMP"
#define SCAN_LOG        "SCANLOG.CSV"   /* scanner_log.c: what the scanner heard, private */
#define SCAN_LOG_OLD    "SCANLOG1.CSV"  /* ... its older part */
#define EMG_NETS_FILE   "EMNETS.CSV"    /* emg_card.c: MENU > FIELD > EMERGENCY's nets, the operator's; read only, private */
#define EMG_BATT_FILE   "EMBATT.CSV"    /* emg_card.c: ... the battery's voltage table, the operator's; read only */
#define EMG_LOG_FILE    "EMLOG.TXT"     /* emg_card.c: ... the net log, a line an entry, appended; private */
#define APPLOG_FILE     "APPLOG.ADI"    /* apps.c (SDP_LOGS): the contacts card apps hand back, ADIF, appended; private */
#define CTY_FILE        "CTY.CSV"       /* AWARDS.BIN (SDP_CONFIG): the operator's AD1C Country Files prefix table, read only */
#define AWARDS_EXPORT   "EXPORT.ADI"    /* AWARDS.BIN (SDP_LOGS): the ADIF export for upload on a PC, rewritten each export; private */
#define AWARDS_MARK     "AWARDS.CFG"    /* AWARDS.BIN (SDP_LOGS): MARK=<n>, the last contact number exported; private */
#define LOG_EXP_FULL    "LOGFULL.ADI"   /* LOG.BIN (SDP_LOGS): the full ADIF export of the one logbook, a date range; rewritten each export */
#define LOG_EXP_POTA    "LOGPOTA.ADI"   /* LOG.BIN (SDP_LOGS): the POTA upload file */
#define LOG_EXP_WWFF    "LOGWWFF.ADI"   /* LOG.BIN (SDP_LOGS): the WWFF upload file */
#define LOG_EXP_SOTA    "LOGSOTA.ADI"   /* LOG.BIN (SDP_LOGS): the SOTA upload file */
#define LOG_EXP_TQSL    "LOGTQSL.ADI"   /* LOG.BIN (SDP_LOGS): the ADIF for the ARRL's TQSL to sign */
#define EMG_ADIF_FILE   "EMLOG.ADI"     /* emg_card.c: ... the same entries as ADIF, appended; private */
#define MPAD_FILE       "MPAD.CSV"      /* mpad.c */
#define DTMF_FILE       "DTMF.CSV"      /* dtmf.c */
#define HOME_FILE       "HOME.CSV"      /* home.c */
#define RPT_FILE        "RPT.CSV"       /* rpt_file.c, read only */
#define REPEATER_FILE   "REPEATER.CSV"  /* rptdir_file.c: the repeater directory's list, yours; rptlist.c: MEMORY's SAVE TO REPEATERS */
#define REPEATER_TMP    "REPEATER.TMP"  /* csv_edit.h: the new list while it is written */
#define REPEATER_OLD    "REPEATER.OLD"  /* ... and the one before it */
#define ROUTE_FILE      "ROUTE.GPX"     /* route_file.c (ROUTE.BIN): your GPX track, read only */
#define ROUTEW_FILE     "ROUTE.TXT"     /* route_file.c (ROUTE.BIN): your waypoint list (lat,lon a line), read only */
#define DMM_FILE        "DMM.TXT"       /* dmm.c: HOST= and PORT=, read only */
#define CALL_LOG_FILE   "CALLLOG.BIN"   /* call_log.c: the RX HISTORY */
#define LAYOUT_FILE     "LAYOUT.JSN"    /* ui_cmd.c: the main screen's layout, read only */
#define MENU_FILE       "MENU.TXT"      /* menu_card.c: your own MENU, made by its EDIT key (docs/MENU_EDIT.md) */
#define MENU_TMP        "MENU.TMP"      /* ... one being saved, renamed MENU.TXT once written */
#define KEYER_FILE      "KEYER.TXT"     /* kmem_file.c: the CW keyer's memories */
#define SKIMCALL_FILE   "SKIMCALL.TXT"  /* CWSKIM.BIN (apps/cwskim): the calls the CW skimmer alerts on, read only */
#define SELCAL_FILE     "SELCAL.TXT"    /* SELCAL.BIN (apps/selcal): tones=16|32 and target=ABCD, read only */
#define COUNTIES_FILE   "COUNTIES.TXT"  /* NWRSAME.BIN (apps/nwrsame): the operator's SAME county codes (PSSCCC), read only */
#define BBS_INFO_FILE   "INFO.TXT"      /* bbs_cmd.c: what the BBS's I says, the operator's own words, in the BBS folder */
#define BBS_CFG_FILE    "BBS.CFG"       /* bbs_card.c (pkt_cfg.h): the packet BBS's AUTO limits, in the BBS folder */
#define WINLINK_FILE    "WINLINK.TXT"   /* wl_cfg.c: Winlink settings and the operator's own API key, private, never logged */
#define WLGW_FILE       "WLGW.BIN"      /* wlgw_run.c: the Winlink gateway list (SBXWLGW1, the library's), rewritten */
#define WLGW_TMP        "WLGW.TMP"      /* ... its records while a new list is written */
#define WLGW_IMPORT     "WLGW.JSN"      /* ... a list you copy here (the Winlink API's JSON), read only */
#define STATIONS_FILE   "STATIONS.CSV"  /* hs_pos.c: your own list of where stations are (the hotspot map), read only */
#define LOOKUP_FILE     "LOOKUP.CSV"    /* hs_pos.c: the hotspot map's cache of online lookups */
#define LOOKUPS_FILE    "LOOKUP.BIN"    /* stn_card.c: the station page's saved answers, shackbox-modes' cache of call lookups; lookup_net.c writes it after an answer */
#define LOOKUP_TXT_FILE "LOOKUP.TXT"    /* lookup_net.c: the operator's own QRZ and HamQTH logins, private, never logged, never sent by "get" */
#define WEATHER_FILE    "WEATHER.BIN"   /* wx_ui.c (cfg_file.c): MENU > MAPS > WEATHER's cached forecast, the library's record */
#define HEARD_FILE      "HEARD.BIN"     /* SET > Function > Heard Map's cached spots (SBHEARD1, app/heard.h heard_cache_*); heard_run.c writes it after an answer and reads it at its start */
#define TRANSVERT_FILE  "XVERT.CSV"     /* xvert_ui.c (cfg_file.c): SET > Function > Transverter's list, yours, read only */
#define PRESETS_FILE    "PRESETS.TXT"   /* preset_ui.c (cfg_file.c): MENU > RADIO > PRESETS' one-tap presets, yours, read only */
#define HOTSPOT_FILE    "HOTSPOT.TXT"   /* hs_card.c: DMR_PASSWORD=, the DMR network's password, private, never logged */
#define REFL_FILE       "REFLECT.CSV"   /* hs_card.c (app/refl_list.h): the hotspot's reflector host list, yours, read only */
#define DVDIR_FILE      "DVDIR.BIN"     /* dvdir_card.c: DV GW SETUP's LIST, the network directory (docs/DVDIR_FORMAT.md, tools/dvdir_fetch.py), read only */
#define DXC_FILE        "DXC.TXT"       /* dxc_ui.c (cfg_file.c): DX CLUSTER's server and filters, yours */
#define MESH_FILE       "MESH.TXT"      /* mesh_ui.c (cfg_file.c): MESHCORE's board: its address */
#define MESHMSG_FILE    "MESHMSG.TXT"   /* mesh_ui.c (cfg_file.c): MESHCORE's last messages */
#define CUBESAT_CFG     "CUBESAT.TXT"   /* cubesat_rx.c: CUBESAT's settings, in CONFIG */
#define CUBESAT_LOG     "CUBESAT.TXT"   /* cubesat_rx.c: the frames heard, in LOGS, private; CUBESAT.OLD the older part */
#define CUBESAT_LOG_OLD "CUBESAT.OLD"
#define NETS_FILE       "NETS.CSV"      /* apps/nets/nets_card.c: the NETS app's net list (docs/NETS.md), read only */
#define NETVOICE_FILE   "NETVOICE.TXT"  /* net_voice_ui.c (cfg_file.c): NET VOICE's saved rooms (FAVORITES), yours */
#define CODEPLUG_FILE   "CODEPLUG.BIN"  /* cp_card.c: the code plug (docs/CODEPLUG.md), the builder's card file, read only; \SHACKBOX\CONFIG only */
#define ALLSTAR_FILE    "ALLSTAR.TXT"   /* allstar.c: the AllStar node's config (ON, NODE, SERVER, PORT, PASSWORD), the operator's own; the node password is private, never logged */
#define ECHOLINK_FILE   "ECHOLINK.TXT"  /* echolink.c: EchoLink's config (ON, CALL, NAME, PLACE, SERVER, PORT, PASSWORD, FAV), the operator's own; the password is never logged */
#define HOTSETS_FILE    "HOTSETS.TXT"   /* hs_save.c: DV GW's saved setups, a line each; no passwords in it */

/* ---- what is seen, swapped or kept: \IC-705 has them on an older card;
 * the logs' folders (DMM, POTA, FOX, TRACK) are in \SHACKBOX\LOGS */
#define SPLASH_NAME     "SPLASH.BMP"    /* splash.c: the start screen */
#define WMAP_FILE       "WORLD.MAP"     /* world_file.c: the world map page */
#define SSTV_DIR        "SSTV"          /* sstv_rx.c: pictures received */
#define REC_DIR         "REC"           /* rec.c: recordings */
#define PIC_DIR         "PICTURE"       /* pic.c: D-STAR pictures and data */
#define NAVTEX_DIR      "NAVTEX"        /* navtex_rx.c: messages */
#define BBS_DIR         "BBS"           /* bbs_card.c: the BBS's mail */
#define DMM_DIR         "DMM"           /* dmm.c: the meter's logs, a file a day */
#define SDP_DMM_NOTIME  "NOTIME.CSV"    /* dmm_stat.c: a day's log with no clock */
#define POTA_DIR        "POTA"          /* pota_card.c: POTA/SOTA's logs, A/H<yymmdd>.ADI (pota.h), private */
#define POTA_QUEUE_FILE "SPOTQ.TXT"     /* pota_card.c: the self-spot queue */
#define POTA_PARKS_FILE "PARKS.CSV"     /* pota_card.c: your park list (names), read only */
#define SDP_SUMMITS     "SUMMITS.CSV"   /* pota_card.c: your summit list, for NEAREST (park_near.h), read only */
#define SDP_WWFFLIST    "WWFF.CSV"      /* pota_card.c: your WWFF list, the same */
#define SDP_POTASPOT    "POTASPOT.JSN"  /* pota_card.c: the spot lists, read only */
#define SDP_SOTASPOT    "SOTASPOT.JSN"
#define SDP_HC_KP       "KP.JSN"        /* hc_card.c, read only (SDP_CONFIG): SWPC noaa-planetary-k-index.json */
#define SDP_HC_F107     "F107.JSN"      /* ... SWPC f107_cm_flux.json */
#define SDP_HC_XRAY     "XRAY.JSN"      /* ... SWPC xrays-6-hour.json (or -1-day, -3-day) */
#define SDP_HC_DSOLAR   "DSOLAR.TXT"    /* ... SWPC daily-solar-indices.txt */
#define SDP_HC_DGEOMAG  "DGEOMAG.TXT"   /* ... SWPC daily-geomagnetic-indices.txt */
#define FOX_DIR         "FOX"           /* fox_card.c: fox hunts' tracks, FOXnnnn.CSV, private */
#define TRACK_DIR       "TRACK"         /* track_card.c: the GPS track log, TRKnnnn.GPX or .CSV, private */
#define ACARS_DIR       "ACARS"         /* acars_rx.c: aircraft messages heard, private (SDP_ACARS) */
#define ACARS_FILE      "ACARS.TXT"     /* acars_rx.c: the messages, appended; ACARS1.TXT the older part */
#define ACARS_FILE_OLD  "ACARS1.TXT"
#define DSC_DIR         "DSC"           /* dsc_rx.c: marine DSC calls heard, private (SDP_DSC) */
#define DSC_FILE        "DSC.TXT"       /* dsc_rx.c: the calls, appended; DSC1.TXT the older part */
#define DSC_FILE_OLD    "DSC1.TXT"
#define CONTEST_FILE    "CONTEST.TXT"   /* contest_card.c (SDP_LOGS): the contest log, appended; CONTnnnn.TXT older logs */
#define BOOK_LOG_FILE   "LOG.ADI"       /* qso_log.c (SDP_BOOK): the one whole-radio logbook, ADIF 3.1.8, appended; the only writer */
#define BOOK_STA_FILE   "LOG.STA"       /* qso_log.c (SDP_BOOK): upload and confirmation status lines, appended */
#define BOOK_AWDLOG_FILE "AWDLOG.ADI"   /* the LOG app (SDP_BOOK): "awards only" imports: contacts kept out of the browsable log but folded into the award marks */
#define BOOK_NEW_FILE   "LOG.NEW"       /* the LOG app (SDP_BOOK): a tidy's new log (winning revisions), renamed to LOG.ADI when whole */
#define BOOK_BAK_FILE   "LOG.BAK"       /* the LOG app (SDP_BOOK): LOG.ADI as it was before a tidy or a backup; never deleted by the radio */
#define BOOK_IDX_FILE   "LOG.IDX"       /* the LOG app (SDP_BOOK, beta.4): the 16-byte search index cache (read here by qso_log) */
#define BOOK_CALLS_FILE "CALLS.IDX"     /* the LOG app (SDP_BOOK, beta.4): the sorted worked-before call table cache (read here by qso_log) */
#define BOOK_NEEDED_FILE "NEEDED.BIN"   /* needed_card.c (SDP_BOOK): the award worked/confirmed store, rebuilt from the log when stale */
#define BOOK_AWARDS_FILE "AWARDS.TXT"   /* the "Awards I am working on" page (SDP_BOOK): one award name a line; needed_card.c reads it for the on-mask (all awards when missing) */
#define LOGSEND_CFG_FILE "LOGSEND.CFG"  /* logsend_sendui.c (SDP_CONFIG): LOG SEND's switches; no secret in it */
#define LOGSEND_LOGIN_FILES { "LOGINS0.SEA", "LOGINS1.SEA" }   /* logsend_login.c (CONFIG\TQ8): the log services' logins, sealed; one of the two is the newest. Never into a log or a bug report, never sent (.SEA: remote/transfer.c) */
#define BOOK_LOCS_FILE  "LOCS.TXT"      /* app/log_locs_card.c (SDP_BOOK): the places the operator transmits from (LOG SEND); never into a log or a bug report */
#define POCSAG_DIR      "POCSAG"        /* pocsag_rx.c: pages heard, private (SDP_POCSAG) */
#define POCSAG_FILE     "POCSAG.TXT"    /* pocsag_rx.c: appended; POCSAG1.TXT the older part */
#define POCSAG_FILE_OLD "POCSAG1.TXT"
#define AIS_DIR         "AIS"           /* ais_rx.c: ship messages heard as NMEA (SDP_AIS) */
#define AIS_FILE        "AIS.TXT"       /* ais_rx.c: appended; AIS1.TXT the older part */
#define AIS_FILE_OLD    "AIS1.TXT"
#define WL_DIR          "WINLINK"       /* wl_store.c: Winlink mail, I/O/Snnnnnnn.WLM (wl_msg.h), private (SDP_WINLINK) */

/* ---- \SHACKBOX: what is seen, swapped or kept, one folder a kind
 * (sd_paths.c). The folders are made at start (sdp_start); a kind is read
 * from its new folder first, then from its old place (an older card's, or
 * one written when the new folder could not be made); new files go to the
 * new folder when it is there, else to the old place as before. These
 * are not moved or renamed (only the files of enum sdp_file are, below).
 * Only the task that owns the card (the remote task) calls these, but for
 * sdp_ready and sdp_path. */
#define SDP_NEW_HOME    "SHACKBOX"
#define SDP_NEW_PATH    "\\" SDP_NEW_HOME
#define SDP_D_MAPS      "MAPS"          /* WORLD.MAP; street maps later */
#define SDP_D_SPLASH    "SPLASH"        /* SPLASH.BMP */
#define SDP_D_SSTV      "SSTV"
#define SDP_D_RECORD    "RECORD"
#define SDP_D_PICTURE   "PICTURE"
#define SDP_D_NAVTEX    "NAVTEX"
#define SDP_D_BBS       "BBS"
#define SDP_D_ACARS     "ACARS"
#define SDP_D_POCSAG    "POCSAG"
#define SDP_D_AIS       "AIS"
#define SDP_D_CONFIG    "CONFIG"        /* the files you edit on a PC (enum sdp_file) */
#define SDP_D_SCAN      "SCAN"          /* \SHACKBOX\CONFIG\SCAN: SCAN > SCANNER's other lists, NAME.CSV (scanner_file.c) */
#define SDP_D_TQ8       "TQ8"           /* \SHACKBOX\CONFIG\TQ8: LOG SEND's sealed LoTW certificates (cert_store_card.c);
                                           \SHACKBOX\LOGS\TQ8: the signed files it sent (logsend_run.c) */
#define SDP_D_LOGS      "LOGS"          /* the logs: SCANLOG.CSV, and the folders below */
#define SDP_D_DMM       "DMM"           /* in LOGS: the meter's day logs */
#define SDP_D_POTA      "POTA"          /* in LOGS: POTA/SOTA's ADIF logs, the self-spot queue, the spot lists */
#define SDP_D_FOX       "FOX"           /* in LOGS: fox hunts' tracks */
#define SDP_D_THEMES    "THEMES"        /* theme_card.c: colour themes, NAME.THM (docs/THEMES.md) */
#define SDP_THEME_EXT   "THM"           /* ... their extension */
#define SDP_THEME_TMP   "THEME.TMP"     /* ... one being saved, renamed NAME.THM once written */
#define SDP_D_FONTS     "FONTS"         /* a UI font pack: PACK.TXT (KIND=fonts) + UI.FNT (card_packs.c) */
#define SDP_FONT_FILE   "UI.FNT"        /* ... the font, SBXFONT1 (ui/lang_font.h) */
#define SDP_D_ICONS     "ICONS"         /* icon packs, each a subfolder with its PACK.TXT (KIND=icons) */
#define SDP_D_TRACK     "TRACK"         /* in LOGS: the GPS track log */
#define SDP_D_BOOK      "BOOK"          /* in LOGS: the one whole-radio logbook (qso_log.c): LOG.ADI and its caches */
#define SDP_D_IMPORT    "IMPORT"        /* in LOGS: ADIF files the operator drops in for the LOG app to import (beta.4) */
#define SDP_D_WINLINK   "WINLINK"       /* Winlink mail: inbox, outbox, sent (docs/WINLINK.md) */
/* SET > SD Card > Bug report (app/bug_card.h, docs/BUG_REPORT.md): its own
 * folder in \SHACKBOX, made by it when missing (not a kind: only it writes
 * there), the one-file report in it, replaced each time */
#define SDP_D_BUGS      "BUGS"
#define SDP_BUG_FILE    "BUGRPT.TXT"
/* SET > SD Card > Bug report (app/bug_card.h, docs/BUG_REPORT.md): its own
 * folder in \SHACKBOX, made by it when missing (not a kind: only it writes
 * there), the one-file report in it, replaced each time */
#define SDP_D_BUGS      "BUGS"
#define SDP_BUG_FILE    "BUGRPT.TXT"
#define SDP_HOME_ENTRIES 64             /* \SHACKBOX made to hold at least this many entries (fat_mkdir_n) */
/* each other folder sdp_start makes: at least this many entries, as many
 * as FAT_MKDIR_MAX_CLUSTERS hold at most (256 where a cluster is 512
 * bytes); past them fat.c grows the folder, a cluster at a time */
#define SDP_DIR_ENTRIES 256
#define SDP_D_MORSE     "MORSE"         /* morse_card.c: the Morse trainer's files (docs/MORSE.md) */
#define MORSE_DIR       "MORSE"         /* ... its old place, \IC-705\MORSE (made only if the new one cannot be) */
#define SDP_D_DSC       "DSC"           /* dsc_rx.c: marine DSC calls heard (SDP_DSC) */
#define SDP_MORSE_SET   "TRAINER.SET"   /* ... its settings, shackbox-modes' own file (not SETTINGS.BIN) */
#define SDP_MORSE_PROG  "PROGRESS.BIN"  /* ... progress and high scores */
#define SDP_MORSE_SCORE "SCORES.TXT"    /* ... the same as text, written whole */
#define SDP_MORSE_TMP   "MORSE.TMP"     /* ... a file being written, renamed once whole */
#define SDP_MORSE_EXT   "TXT"           /* ... training files, NAME.TXT, read only */
/* the online update (app/update.c, docs/UPDATE_MANIFEST.md); the
 * manifests' own names (SHACKBOX/UPDATE/PENDING.TXT ...) and the files it
 * installs come from shackbox-modes' planner */
#define SDP_UPD_BUSY    "UPDBUSY.TXT"   /* in \SHACKBOX, empty: an update is changing the card */
#define SDP_D_UPDATE    "UPDATE"        /* \SHACKBOX\UPDATE: the planner's manifests, and: */
#define SDP_UPD_DL      "DOWNLOAD.TXT"  /* ... the signed manifest of a download in progress */
#define SDP_UPD_PENDING "PENDING.TXT"   /* ... the planner's: a swap in progress (tests/test_update.c checks */
#define SDP_UPD_INSTALL "INSTALLD.TXT"  /* ... the installed release      these three against its actions) */
#define SDP_UPD_PREV    "PREVIOUS.TXT"  /* ... the release kept to go back to */
#define SDP_UPD_TRIAL   "TRIAL.TXT"     /* ... a core install on trial (H1): the new build must start well */
#define SDP_UPD_TRYCNT  "TRYCOUNT.TXT"  /* ... the trial's starts in a row that did not end well (one ASCII digit) */
#define SDP_UPD_MIXED   "MIXED.TXT"     /* ... a cut update undone, but a file of the new version may be left */
#define SDP_UPD_KEPT    "KEPT.TXT"      /* ... what the files were that the last install replaced: the way back */
#define SDP_D_LANG      "LANG"          /* \SHACKBOX\LANG: language packs an update may bring (docs/UPDATE_MANIFEST.md) */
#define SDP_D_UPD_IN    "IN"            /* ... \SHACKBOX\UPDATE\IN: a release copied in, for the console's test */
#define SDP_UPD_IN_MF   "MANIFEST.TXT"  /* ... its manifest; its files under their card paths */
#define SDP_MORSE_MARK  "BOOK.MRK"      /* ... where the book (a NAME.TXT) stopped */
#define SDP_MOVE_TMP    "MOVING.TMP"    /* sd_move.c: a file on its way into CONFIG */
#define SDP_MOVED_EXT   "OLD"           /* sd_move.c: \IC-705\MEMORY.CSV, once copied, is MEMORY.OLD */
#define SDP_PACK        "PACK.TXT"      /* a pack's manifest (pack.h) */

enum sdp_kind {                         /* each a folder in \SHACKBOX (or its LOGS); its old place */
    SDP_MAPS,                           /* old place: \IC-705 itself */
    SDP_SPLASH,                         /* old place: \IC-705 itself */
    SDP_SSTV,                           /* \IC-705\SSTV */
    SDP_RECORD,                         /* \IC-705\REC */
    SDP_PICTURE,                        /* \IC-705\PICTURE */
    SDP_NAVTEX,                         /* \IC-705\NAVTEX */
    SDP_BBS,                            /* \IC-705\BBS */
    SDP_ACARS,                          /* \IC-705\ACARS */
    SDP_POCSAG,                         /* \IC-705\POCSAG */
    SDP_AIS,                            /* \IC-705\AIS */
    SDP_CONFIG,                         /* \IC-705 itself: the files of enum sdp_file */
    SDP_LOGS,                           /* \IC-705 itself */
    SDP_DMM,                            /* \SHACKBOX\LOGS\DMM; \IC-705\DMM */
    SDP_POTA,                           /* \SHACKBOX\LOGS\POTA; \IC-705\POTA */
    SDP_FOX,                            /* \SHACKBOX\LOGS\FOX; \IC-705\FOX */
    SDP_THEMES,                         /* old place: \IC-705 itself (none before) */
    SDP_TRACK,                          /* \SHACKBOX\LOGS\TRACK; \IC-705\TRACK */
    SDP_WINLINK,                        /* \IC-705\WINLINK (none before) */
    SDP_MORSE,                          /* \SHACKBOX\MORSE; \IC-705\MORSE */
    SDP_DSC,                            /* \SHACKBOX\DSC; \IC-705\DSC */
    SDP_BOOK,                           /* \SHACKBOX\LOGS\BOOK; \IC-705\BOOK (new) */
    SDP_IMPORT,                         /* \SHACKBOX\LOGS\IMPORT; \IC-705\IMPORT (new) */
    SDP_TQ8,                            /* \SHACKBOX\CONFIG\TQ8: LOG SEND's sealed certificates (new) */
    SDP_FONTS,                          /* \SHACKBOX\FONTS: a UI font pack (new; card_packs.c) */
    SDP_ICONS,                          /* \SHACKBOX\ICONS: icon packs, each a subfolder (new) */
    SDP_SCAN,                           /* \SHACKBOX\CONFIG\SCAN: the scanner's lists after the first (new) */
    SDP_KINDS
};

/* ---- single files of a fixed name in \SHACKBOX\CONFIG or \SHACKBOX\LOGS
 * (phase 2). Those marked moved in sd_paths.c (all in CONFIG: the radio
 * rewrites some, you edit them on a PC) are copied once from \IC-705 at
 * start (sdp_move, sd_move.c) and the old one renamed *.OLD, so there is
 * one copy to edit. The others (SCANLOG.CSV, appended) are not copied:
 * new lines go to the new folder, the old file stays for you. */
enum sdp_file {
    SDF_MEMORY,                         /* MEMORY.CSV, CONFIG, moved */
    SDF_MPAD,                           /* MPAD.CSV, CONFIG, moved */
    SDF_DTMF,                           /* DTMF.CSV, CONFIG, moved */
    SDF_CALLLOG,                        /* CALLLOG.BIN, CONFIG, moved */
    SDF_CHIRP,                          /* CHIRP.CSV, CONFIG, moved */
    SDF_HOME,                           /* HOME.CSV, CONFIG, moved */
    SDF_RPT,                            /* RPT.CSV, CONFIG, moved */
    SDF_DMM_CFG,                        /* DMM.TXT, CONFIG, moved */
    SDF_SCANNER,                        /* SCANNER.CSV, CONFIG, moved */
    SDF_LAYOUT,                         /* LAYOUT.JSN, CONFIG, moved */
    SDF_KEYER,                          /* KEYER.TXT, CONFIG, new (never in \\IC-705) */
    SDF_SCANLOG,                        /* SCANLOG.CSV (and SCANLOG1.CSV with it), LOGS, not moved */
    SDF_REPEATER,                       /* REPEATER.CSV, CONFIG, moved */
    SDF_WINLINK,                        /* WINLINK.TXT, CONFIG, new */
    SDF_WLGW,                           /* WLGW.BIN (WLGW.TMP and WLGW.JSN beside it), CONFIG, new */
    SDF_PRESETS,                        /* PRESETS.TXT, CONFIG, new */
    SDF_WEATHER,                        /* WEATHER.BIN, CONFIG, new */
    SDF_LOOKUP,                         /* LOOKUP.BIN, CONFIG, new */
    SDF_MEMEXT,                         /* MEMEXT.CSV, CONFIG, new (beside MEMORY.CSV) */
    SDF_STATIONS,                       /* STATIONS.CSV, CONFIG, moved (the HamClock app reads it; hs_pos.c too) */
    SDF_HEARD,                          /* HEARD.BIN, CONFIG, new (SET > Function > Heard Map's cached spots) */
    SDF_REFL,                           /* REFLECT.CSV, CONFIG, moved (the hotspot's reflector host list) */
    SDF_DVDIR,                          /* DVDIR.BIN, CONFIG, moved (DV GW SETUP's LIST: the network directory) */
    SDF_ROUTE_GPX,                      /* ROUTE.GPX, CONFIG, moved (ROUTE.BIN: your GPX track) */
    SDF_ROUTE_WPT,                      /* ROUTE.TXT, CONFIG, moved (ROUTE.BIN: your waypoint list) */
    SDF_DXC,                            /* DXC.TXT, CONFIG, new (DX CLUSTER's server and filters) */
    SDF_NETS,                           /* NETS.CSV, CONFIG, new (the NETS app's net list) */
    SDF_NETVOICE,                       /* NETVOICE.TXT, CONFIG, new (NET VOICE's saved rooms) */
    SDF_ALLSTAR,                        /* ALLSTAR.TXT, CONFIG, new (the AllStar node's config) */
    SDF_ECHOLINK,                       /* ECHOLINK.TXT, CONFIG, new (EchoLink's config) */
    SDF_JS8INBOX,                       /* JS8INBOX.BIN, CONFIG, new (JS8.BIN's notes kept for others) */
    SDF_LOOKUP_TXT,                     /* LOOKUP.TXT, CONFIG, new (the call look-up's logins) */
    SDF_MENU,                           /* MENU.TXT, CONFIG, new (your own MENU: menu_card.c) */
    SDF_TRANSVERT,                      /* XVERT.CSV, CONFIG, new (your transverters: xvert_ui.c) */
    SDF_MESH,                           /* MESH.TXT, CONFIG, new (MESHCORE's board) */
    SDF_MESHMSG,                        /* MESHMSG.TXT, CONFIG, new (MESHCORE's last messages) */
    SDF_HOTSETS,                        /* HOTSETS.TXT, CONFIG, new (DV GW's saved setups) */
    SDF_FILES
};

enum { SDP_AT_NEW, SDP_AT_OLD, SDP_AT_WRITE };

/* At start, once the card is open (main.c card_ready): every folder
 * ShackBox uses (sdp_folder_path: \SHACKBOX, each kind's folder, \IC-705's
 * APPS and SAT, \SHACKBOX\XARA) made where missing, so a card is set up by
 * copying files only; a card that has them is not written, and nothing on
 * it is renamed or deleted. A file with a folder's name is left as it is:
 * one W line, that folder and those in it not made (their kinds stay in
 * the old places), the rest made. A card failure (full, write-protected,
 * an error, a time-out): one W line, that folder and those after it not
 * made, the rest not tried, so a failing card costs one time-out at most;
 * a folder is made whole or not at all (fat_mkdir_n). 0, the first card
 * failure's E_ code, else E_UNUSABLE if a file was in the way. */
int sdp_start(void);
/* the folders sdp_start makes, in the order made (a folder after the one
 * it is in): their count; folder @i's path ("\SHACKBOX\LOGS\DMM") into
 * @out, "?" if no such folder (any task). tools/card_folders.txt lists the
 * same, for the PC tools (src/tests/test_sd_layout.c checks it does). */
int sdp_folders(void);
int sdp_folder_path(int i, char *out, int size);
/* kind @k's new folder was there after sdp_start (any task) */
int sdp_ready(int k);
/* kind @k's new folder, its old one (\IC-705 itself for MAPS and SPLASH):
 * 0 and *@dir, E_NOFILE if not there, E_NOCARD with no card */
int sdp_new_dir(int k, uint32_t *dir);
int sdp_old_dir(int k, uint32_t *dir);
/* the folder a new file of kind @k goes to: the new one if it is there,
 * else the old one, made (@date, @time) if missing, as before \SHACKBOX */
int sdp_write_dir(int k, uint16_t date, uint16_t time, uint32_t *dir);
/* The name of a dated logbook backup (SDP_BOOK) for the UTC date @yyyymmdd:
 * "Lyymmdd.ADI" (8.3), or "LOGBKUP.ADI" if the date is 0/unknown. @out holds
 * at least 13 bytes. The LOG app makes the backup; the name literal lives
 * here so no other file spells a card name (tools/test_sd_paths.py). */
void sdp_book_backup_name(char *out, uint32_t yyyymmdd);
/* file @name of kind @k: in the new folder, else the old: its folder,
 * first cluster and size; E_NOFILE in neither */
int sdp_find(int k, const char *name, uint32_t *dir, uint32_t *cluster, uint32_t *size);
/* @fn for each entry of kind @k's new folder, then its old one: 0 if one
 * was listed, E_NOFILE if neither is there. A name in both comes twice. */
int sdp_each(int k, void (*fn)(const char *name, uint32_t size, int is_dir, void *ctx), void *ctx);
/* "\SHACKBOX\RECORD" (SDP_AT_NEW), "\IC-705\REC" (SDP_AT_OLD), or where
 * new files go as sdp_start left it (SDP_AT_WRITE), into @out; any task */
int sdp_path(int k, int at, char *out, int size);
/* the kind whose folder (in \SHACKBOX, or its LOGS) is called @name, in
 * any case ("LOGS", "pota"); -1 if none (any task) */
int sdp_kind_named(const char *name);

/* file @f's name ("MEMORY.CSV"); "?" if no such file (any task) */
const char *sdp_file_name(int f);
/* 1 if file @f is copied from \IC-705 once (sdp_move) */
int sdp_file_moved(int f);
/* the kind whose folder holds file @f (SDP_CONFIG, SDP_LOGS); -1 if none */
int sdp_file_kind(int f);
/* the folder file @f is read from and written to (the remote task): for a
 * moved file, the new folder if the file is there, else \IC-705 if it is
 * there (not moved: the card was full, or failed), else the new folder if
 * it is there, else \IC-705; for a file not moved, the new folder if it is
 * there, else \IC-705. 0 and *@dir, E_NOCARD, or the card's error. */
int sdp_file_dir(int f, uint32_t *dir);
/* "\SHACKBOX\CONFIG\MEMORY.CSV" or "\IC-705\MEMORY.CSV", where file @f
 * was last found by sdp_file_dir or sdp_move (\IC-705 before), into @out,
 * for the screen and the log; any task */
int sdp_file_path(int f, char *out, int size);

/* At start, after sdp_start (main.c card_ready; sd_move.c): each moved
 * file in \IC-705 copied to its new folder, crash-safe (docs/SD_LAYOUT.md,
 * *Moving the files*): written as MOVING.TMP, read back and checked (its
 * size and CRC), renamed to its name, and only then the old one renamed
 * *.OLD (one in the new folder already, if different, kept as *.OLD
 * there). A power cut at any write leaves the old file or the new one in
 * use, never neither: the next start finishes the move. 0, or the first
 * card failure's E_ code (one W line; the files not moved stay in \IC-705
 * and are used there; nothing more tried). A file too big for the heap
 * stays where it is, with a W line, and the rest go on. */
#define SDP_MOVE_MAX    (256u * 1024u)  /* CHIRP.CSV's limit (chirp_file.h): a bigger file stays */
int sdp_move(void);

#endif
