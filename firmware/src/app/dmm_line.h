/* MENU > TOOLS > DMM: the bridge's answer line and DMM.TXT (dmm_line.c),
 * apart from the network and LVGL so the host tests check them
 * (tests/test_dmm_line.c).
 *
 * A Bluetooth multimeter is read by a bridge (an ESP32-C3) that serves
 * its readings on TCP port 7060: the radio sends "R\n", the bridge
 * answers one line (at most DMM_LINE_MAX bytes, ASCII, '\n' at its end):
 *
 *   DMM1 seq=<u32> ok=1 meter=<name> fn=<FN> val=<decimal or OL> unit=<UNIT> flags=<AUTO,HOLD,..|->
 *   DMM1 seq=<u32> ok=0 why=<no-meter|stale|error>
 *
 * The keys come in any order, apart by spaces; a key not known is skipped
 * (later bridges may add some), and so are a fn, a why or a flag not
 * known (taken as OTHER, error, nothing). A line without the "DMM1"
 * word, without its '\n', too long, with a byte not printable ASCII, or
 * missing seq, ok (and for ok=1 fn, val, unit) is refused whole.
 *
 * A value is kept as the text sent (for the readout) and as a whole
 * number of nano-units of its quantity's base unit (dmm_family): V, A,
 * ohm, uF, Hz, %, degrees; so 999.9 mV and 1.000 V compare. */
#ifndef DMM_LINE_H
#define DMM_LINE_H

#include <stdint.h>
#include "sd_paths.h"

#define DMM_LINE_MAX  120               /* bytes before the '\n' */
#define DMM_PORT      7060
#define DMM_HOST      "192.168.4.1"     /* the bridge's own access point */
#define DMM_FILE_MAX  1024
#define DMM_HOST_MAX  63
#define DMM_METER_MAX 23
#define DMM_VAL_MAX   15
#define DMM_NANO      1000000000LL      /* nano-units in a base unit */
#define DMM_GAP       INT64_MIN         /* a trend point with no reading */

enum dmm_fn {
    DMM_FN_VDC, DMM_FN_VAC, DMM_FN_ADC, DMM_FN_AAC, DMM_FN_OHM, DMM_FN_CAP, DMM_FN_HZ, DMM_FN_DUTY,
    DMM_FN_TEMPC, DMM_FN_TEMPF, DMM_FN_DIODE, DMM_FN_CONT, DMM_FN_NCV, DMM_FN_OTHER, DMM_FN_N
};

enum dmm_unit {
    DMM_U_V, DMM_U_MV, DMM_U_A, DMM_U_MA, DMM_U_UA, DMM_U_OHM, DMM_U_KOHM, DMM_U_MOHM,
    DMM_U_NF, DMM_U_UF, DMM_U_MF, DMM_U_HZ, DMM_U_KHZ, DMM_U_MHZ, DMM_U_PCT, DMM_U_C, DMM_U_F,
    DMM_U_N
};

/* what a value measures: the base unit its nano-units count */
enum dmm_family {
    DMM_FAM_NONE, DMM_FAM_V, DMM_FAM_A, DMM_FAM_OHM, DMM_FAM_CAP, DMM_FAM_HZ, DMM_FAM_PCT,
    DMM_FAM_C, DMM_FAM_F, DMM_FAM_N
};

enum dmm_why { DMM_WHY_ERROR, DMM_WHY_NO_METER, DMM_WHY_STALE };

#define DMM_FL_AUTO   0x01
#define DMM_FL_HOLD   0x02
#define DMM_FL_REL    0x04
#define DMM_FL_MIN    0x08
#define DMM_FL_MAX    0x10
#define DMM_FL_LOWBAT 0x20
#define DMM_FL_N      6

/* why a line was refused */
enum dmm_err {
    DMM_OK = 0,
    DMM_E_EMPTY = -1,                   /* nothing came */
    DMM_E_TRUNC = -2,                   /* no '\n': cut short */
    DMM_E_LONG = -3,                    /* over DMM_LINE_MAX */
    DMM_E_PREFIX = -4,                  /* not "DMM1 ..." */
    DMM_E_BYTE = -5,                    /* a byte not printable ASCII */
    DMM_E_MISSING = -6,                 /* seq, ok, fn, val or unit missing */
    DMM_E_VALUE = -7,                   /* a number not readable, or out of range */
};

struct dmm_reading {
    uint32_t seq;
    uint8_t ok;                         /* a meter reading (else @why) */
    uint8_t why;                        /* enum dmm_why */
    uint8_t fn;                         /* enum dmm_fn */
    uint8_t unit;                       /* enum dmm_unit */
    uint8_t ol;                         /* overload ("OL"): @nano not a value */
    uint8_t flags;                      /* DMM_FL_* */
    int64_t nano;                       /* the value in nano-units of its family's base */
    char val[DMM_VAL_MAX + 1];          /* as sent: "12.345", "-0.002", "OL" */
    char meter[DMM_METER_MAX + 1];
};

/* @s, @n bytes as they came (the '\n' among them): 0 and *@r, or a
 * DMM_E_ code (*@r then not to be used) */
int dmm_parse(const char *s, int n, struct dmm_reading *r);
const char *dmm_err_name(int err);

const char *dmm_fn_name(int fn);        /* "VDC" */
const char *dmm_unit_name(int unit);    /* "mV" */
const char *dmm_why_name(int why);      /* "no-meter" */
int dmm_family(int unit);               /* enum dmm_family */
const char *dmm_fam_unit(int fam);      /* the base unit's name: "V", "ohm", "uF" */
/* the flags as "AUTO HOLD", apart by @sep; "" for none */
void dmm_flags_text(char *out, int size, int flags, char sep);

/* @nano of family @fam as readable text with the unit fitting it:
 * "12.35 V", "4.70 kohm", "-120.0 mV", 4 figures; "--" for DMM_GAP */
void dmm_show(char *out, int size, int64_t nano, int fam);

/* DMM.TXT: "HOST=192.168.4.1" and "PORT=7060" lines (any case; '#' and
 * ';' lines notes); what is missing or wrong stays the default. The
 * lines skipped counted into *@bad. */
struct dmm_cfg {
    char host[DMM_HOST_MAX + 1];
    uint32_t ip;                        /* @host as an address, 0 if a name */
    uint16_t port;
};
void dmm_cfg_default(struct dmm_cfg *c);
void dmm_cfg_parse(const char *text, struct dmm_cfg *c, int *bad);

#endif
