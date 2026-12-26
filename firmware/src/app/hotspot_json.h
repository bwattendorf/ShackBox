/* The hotspot's state as JSON for its web page (hotspot_json.c; served as
 * /hotspot.json by wifi/web.c once the hotspot has started). Pure: built
 * from a struct hs_status copy (hotspot_status), nothing else.
 *
 *   {"link":"linked","ref":"XRF012","mod":"C","on":1,"for":75,"why":"",
 *    "rf":"","cur":{CALL}|null,"heard":[{CALL},...]}
 *   CALL: {"utc":"12:34:56","call":"W1AW","sfx":"TEST","ur":"CQCQCQ",
 *          "r1":"XRF012 C","r2":"XRF012 G","src":"net","dur":12,"msg":"..."}
 *
 * "rf": why the last network call was not on the air (RF TX ON);
 * "for": seconds linked; "cur": the call on now; "heard": ended calls,
 * newest first. Strings are escaped: '"' and '\' with '\', control bytes
 * as \u00XX; bytes 0x7F and up (none in D-STAR's ASCII fields, but they
 * come from the network) as '?', so the result is always ASCII. */
#ifndef HOTSPOT_JSON_H
#define HOTSPOT_JSON_H

#include "hotspot.h"

const char *hs_link_name(enum hs_link l);

/* into @out (@size bytes): its length, or -1 (and @out "") if not even
 * the object without calls fits. Calls that do not fit are left out
 * ("heard" the newest that do); never half an object. */
int hs_json(char *out, int size, const struct hs_status *s);

#endif
