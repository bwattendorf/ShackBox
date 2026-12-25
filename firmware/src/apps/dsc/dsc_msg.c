/* DSC's pure parts: see dsc_msg.h. The names and codes are ITU-R M.493-8
 * (Tables 3, 9-12), as crates/dsc parses them; see docs/PROVENANCE.md. */
#include "dsc_msg.h"
#include "kit_radio.h"
#include "lib.h"

/* ITU-R M.493 marine DSC calling/distress frequencies. The MF/HF entries
 * are received in USB with the carrier 1700 Hz below the assigned
 * frequency (the two tones then sit at 1615/1785 Hz); VHF channel 70 is
 * FM on 156.525 MHz. shown_hz is the assigned frequency. */
#define DSC_USB_OFFSET 1700u
const struct dsc_chan dsc_chans[DSC_CHANS] = {
    { SBX_DSC_MF, KIT_USB, 2187500u - DSC_USB_OFFSET, 2187500u },     /* MF distress and safety */
    { SBX_DSC_MF, KIT_USB, 4207500u - DSC_USB_OFFSET, 4207500u },     /* 4 MHz */
    { SBX_DSC_MF, KIT_USB, 6312000u - DSC_USB_OFFSET, 6312000u },     /* 6 MHz */
    { SBX_DSC_MF, KIT_USB, 8414500u - DSC_USB_OFFSET, 8414500u },     /* 8 MHz */
    { SBX_DSC_MF, KIT_USB, 12577000u - DSC_USB_OFFSET, 12577000u },   /* 12 MHz */
    { SBX_DSC_MF, KIT_USB, 16804500u - DSC_USB_OFFSET, 16804500u },   /* 16 MHz */
    { SBX_DSC_VHF, KIT_FM, 156525000u, 156525000u },                  /* VHF channel 70 */
};

void dsc_list_clear(struct dsc_list *l)
{
    l->n = 0;
}

static void drop_oldest(struct dsc_list *l)
{
    if (l->n <= 0)
        return;
    memmove(&l->e[0], &l->e[1], (unsigned)(l->n - 1) * sizeof l->e[0]);
    l->n--;
}

int dsc_list_add(struct dsc_list *l, const struct sbx_dsc_call *c, uint32_t hz, uint16_t date, uint16_t time)
{
    struct dsc_entry *e;

    while (l->n >= DSC_LIST)
        drop_oldest(l);
    e = &l->e[l->n];
    e->c = *c;
    e->hz = hz;
    e->date = date;
    e->time = time;
    e->id = ++l->next_id;
    return l->n++;
}

int dsc_list_find(const struct dsc_list *l, uint32_t id)
{
    for (int i = 0; i < l->n; i++)
        if (l->e[i].id == id)
            return i;
    return -1;
}

const char *dsc_format_name(uint8_t format)
{
    switch (format) {
    case 112: return "Distress";
    case 116: return "All ships";
    case 114: return "Group";
    case 102: return "Area";
    case 120: return "Individual";
    case 123: return "Individual (auto)";
    default:  return "";
    }
}

const char *dsc_category_name(uint8_t category)
{
    switch (category) {
    case 100: return "Routine";
    case 106: return "Ship's business";
    case 108: return "Safety";
    case 110: return "Urgency";
    case 112: return "Distress";
    default:  return "";
    }
}

const char *dsc_nature_name(uint8_t nature)
{
    switch (nature) {
    case 100: return "Fire, explosion";
    case 101: return "Flooding";
    case 102: return "Collision";
    case 103: return "Grounding";
    case 104: return "Listing, capsizing";
    case 105: return "Sinking";
    case 106: return "Disabled and adrift";
    case 107: return "Undesignated distress";
    case 108: return "Abandoning ship";
    case 109: return "Piracy, armed robbery";
    case 110: return "Person overboard";
    case 112: return "EPIRB emission";
    default:  return "";
    }
}

const char *dsc_telecommand_name(uint8_t t)
{
    switch (t) {
    case 100: return "F3E/G3E simplex telephony";
    case 101: return "F3E/G3E duplex telephony";
    case 103: return "Polling";
    case 104: return "Unable to comply";
    case 105: return "End of call";
    case 106: return "Data";
    case 109: return "J3E telephony";
    case 110: return "Distress acknowledgement";
    case 111: return "H3E telephony";
    case 112: return "Distress relay";
    case 113: return "F1B/J2B FEC teleprinter";
    case 115: return "F1B/J2B ARQ teleprinter";
    case 116: return "F1B/J2B teleprinter receive only";
    case 118: return "Test";
    case 119: return "F1B/J2B teleprinter";
    case 120: return "A1A Morse telegraphy";
    case 121: return "Ship position / registration";
    case 123: return "A1A Morse (narrow band)";
    case 124: return "F1C/F2C/F3C facsimile";
    case 126: return "No information";
    default:  return "";
    }
}

const char *dsc_telecommand2_name(uint8_t t)
{
    switch (t) {
    case 100: return "No reason given";
    case 101: return "Congestion at switching centre";
    case 102: return "Busy";
    case 103: return "Queue indication";
    case 104: return "Station barred";
    case 105: return "No operator available";
    case 106: return "Operator temporarily unavailable";
    case 107: return "Equipment disabled";
    case 108: return "Unable to use proposed channel";
    case 109: return "Unable to use proposed mode";
    case 110: return "Ships and aircraft (Res. 18)";
    case 111: return "Medical transport";
    case 112: return "Pay-phone / public call office";
    case 113: return "Facsimile / data per ITU-T";
    case 126: return "No information";
    default:  return "";
    }
}

const char *dsc_eos_name(uint8_t eos)
{
    switch (eos) {
    case 117: return "RQ (acknowledgement requested)";
    case 122: return "BQ (acknowledgement)";
    case 127: return "EOS";
    default:  return "";
    }
}

void dsc_mmsi_text(char *out, int cap, const uint8_t digits[9])
{
    int at = 0;

    for (int i = 0; i < 9 && at < cap - 1; i++) {
        unsigned d = digits[i];

        out[at++] = (char)('0' + (d <= 9 ? d : 0));
    }
    if (cap > 0)
        out[at] = 0;
}

const char *dsc_mmsi_kind(const uint8_t digits[9])
{
    if (digits[0] >= 2 && digits[0] <= 7)
        return "ship";
    if (digits[0] == 0 && digits[1] == 0)
        return "coast";
    if (digits[0] == 0)
        return "group";
    return "";
}

void dsc_pos_text(char *out, int cap, const struct sbx_dsc_call *c)
{
    static const char ns[4] = { 'N', 'N', 'S', 'S' };   /* quadrant 0 NE 1 NW 2 SE 3 SW */
    static const char ew[4] = { 'E', 'W', 'E', 'W' };

    if (cap <= 0)
        return;
    if (c->position == 2) {
        format(out, cap, "no position sent");
        return;
    }
    if (c->position != 1) {
        out[0] = 0;
        return;
    }
    format(out, cap, "%02d %02d'%c %03d %02d'%c", c->lat_deg, c->lat_min, ns[c->quadrant & 3], (int)c->lon_deg,
           c->lon_min, ew[c->quadrant & 3]);
}

void dsc_time_text(char *out, int cap, const struct sbx_dsc_call *c)
{
    if (cap <= 0)
        return;
    if (c->have_time == 2) {
        format(out, cap, "no time sent");
        return;
    }
    if (c->have_time != 1) {
        out[0] = 0;
        return;
    }
    format(out, cap, "%02d:%02d UTC", c->hour, c->minute);
}

void dsc_message_text(char *out, int cap, const struct sbx_dsc_call *c)
{
    int at = 0, n = c->message_len;

    if (cap <= 0)
        return;
    if (n > SBX_DSC_MESSAGE_MAX)
        n = SBX_DSC_MESSAGE_MAX;
    for (int i = 0; i < n && at < cap - 3; i++) {
        unsigned v = c->message[i];

        if (v > 99)
            v = 0;
        out[at++] = (char)('0' + v / 10);
        out[at++] = (char)('0' + v % 10);
    }
    out[at] = 0;
}

/* the EXTRA on a row: the nature for a distress, else the category, else
 * the first telecommand, else "" */
static const char *row_extra(const struct dsc_entry *e)
{
    const char *s;

    if (e->c.format == 112 || e->c.category == 112) {
        s = dsc_nature_name(e->c.nature);
        if (s[0])
            return s;
    }
    s = dsc_category_name(e->c.category);
    if (s[0])
        return s;
    return dsc_telecommand_name(e->c.telecommand1);
}

void dsc_row(char *out, int cap, const struct dsc_entry *e)
{
    char mmsi[12], fmt[6];
    const char *f = dsc_format_name(e->c.format);
    int n;

    if (e->c.has_self_id)
        dsc_mmsi_text(mmsi, sizeof mmsi, e->c.self_id);
    else
        format(mmsi, sizeof mmsi, "-");
    /* a short form tag so the columns stay narrow */
    format(fmt, sizeof fmt, "%s", e->c.format == 112 ? "DIST" : e->c.format == 116 ? "ALL"
           : e->c.format == 114 ? "GRP" : e->c.format == 102 ? "AREA" : f[0] ? "INDV" : "?");
    if (e->date)
        n = format(out, cap, "%02d:%02d ", e->time >> 11, e->time >> 5 & 63);
    else
        n = format(out, cap, "--:-- ");
    if (n < 0 || n >= cap)
        return;
    /* lib.c's %Ns pads on the right, so the columns line up */
    format(out + n, cap - n, "%4s %9s %s", fmt, mmsi, row_extra(e));
}

/* append "@label: @value\n" into @out at *@at, as far as @cap leaves room;
 * nothing if @value is empty */
static void line(char *out, int cap, int *at, const char *label, const char *value)
{
    int n;

    if (!value[0] || *at >= cap - 1)
        return;
    n = format(out + *at, cap - *at, "%s%s: %s", *at ? "\n" : "", label, value);
    if (n > 0)
        *at += n;
}

void dsc_detail(char *out, int cap, const struct dsc_entry *e)
{
    const struct sbx_dsc_call *c = &e->c;
    char v[40], v2[40];
    int at = 0;

    if (cap <= 0)
        return;
    out[0] = 0;
    format(v, sizeof v, "%s%s%s", dsc_format_name(c->format), dsc_category_name(c->category)[0] ? ", " : "",
           dsc_category_name(c->category));
    line(out, cap, &at, "Call", v);
    if (c->has_self_id) {
        char m[12];
        const char *k = dsc_mmsi_kind(c->self_id);

        dsc_mmsi_text(m, sizeof m, c->self_id);
        format(v, sizeof v, "%s%s%s", m, k[0] ? " " : "", k);
        line(out, cap, &at, "From", v);
    }
    if (c->has_address) {
        char m[12];

        dsc_mmsi_text(m, sizeof m, c->address);
        line(out, cap, &at, "To", m);
    } else if (c->format == 116) {
        line(out, cap, &at, "To", "all ships");
    } else if (c->format == 102 && c->area[0]) {
        format(v, sizeof v, "%d%d%d%d%d", c->area[0], c->area[1], c->area[2], c->area[3], c->area[4]);
        line(out, cap, &at, "Area", v);
    }
    line(out, cap, &at, "Nature", dsc_nature_name(c->nature));
    dsc_pos_text(v, sizeof v, c);
    line(out, cap, &at, "Position", v);
    dsc_time_text(v, sizeof v, c);
    line(out, cap, &at, "Time", v);
    line(out, cap, &at, "Command", dsc_telecommand_name(c->telecommand1));
    line(out, cap, &at, "Command 2", dsc_telecommand2_name(c->telecommand2));
    dsc_message_text(v2, sizeof v2, c);
    line(out, cap, &at, "Message", v2);
    line(out, cap, &at, "End", dsc_eos_name(c->eos));
    if (c->repaired || c->lost) {
        format(v, sizeof v, "%d repaired, %d lost", c->repaired, c->lost);
        line(out, cap, &at, "Copy", v);
    }
}

int dsc_file_text(char *out, int cap, const struct dsc_entry *e)
{
    const struct sbx_dsc_call *c = &e->c;
    char head[96], detail[DSC_RECORD], v[40];
    int at = 0, n, i;

    if (cap < DSC_RECORD / 2)
        return 0;
    if (e->date)
        n = format(head, sizeof head, "%04d-%02d-%02d %02d:%02d:%02d UTC", 1980 + (e->date >> 9), e->date >> 5 & 15,
                   e->date & 31, e->time >> 11, e->time >> 5 & 63, (e->time & 31) * 2);
    else
        n = format(head, sizeof head, "(no GPS time)");
    if (n > 0 && at + n < cap) {
        memcpy(out + at, head, (unsigned)n);
        at += n;
    }
    n = format(head, sizeof head, " %lu.%03lu kHz %s\r\n", (unsigned long)(e->hz / 1000),
               (unsigned long)(e->hz % 1000), dsc_format_name(c->format));
    if (n > 0 && at + n < cap) {
        memcpy(out + at, head, (unsigned)n);
        at += n;
    }
    /* the fields, one a line (dsc_detail's LF line ends made CR LF) */
    dsc_detail(detail, sizeof detail, e);
    for (i = 0; detail[i] && at + 2 < cap; i++) {
        if (detail[i] == '\n') {
            out[at++] = '\r';
            out[at++] = '\n';
        } else {
            out[at++] = detail[i];
        }
    }
    (void)v;
    if (at + 4 < cap) {
        out[at++] = '\r';
        out[at++] = '\n';
        out[at++] = '\r';
        out[at++] = '\n';
    }
    return at;
}

int dsc_rotate_due(uint32_t size, uint32_t add)
{
    return size > 0 && size + add > DSC_FILE_MAX;
}
