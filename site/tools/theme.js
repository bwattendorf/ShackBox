// ShackBox colour themes (.THM files) in the browser: a line-for-line port of
// the firmware's reader, writer and contrast rules (firmware/src/ui/theme_set.c,
// firmware/docs/THEMES.md) and its name rule (firmware/src/app/theme_card.c,
// theme_name_ok). Same inputs give the same answers: web/test/theme.test.js
// checks this against the firmware's own C code (web/test/ref/thm_ref.c).
//
// Everything works on bytes, as the firmware does (the 4096-byte file and
// 96-byte line limits count bytes, not characters). No network, no storage.
(function (root) {
  'use strict';

  const ROLE_NAMES = [
    'background', 'background_top', 'panel', 'panel_top', 'key', 'key_top', 'edge', 'edge_off',
    'text', 'text_dim', 'text_off', 'accent', 'adjust', 'good', 'tx', 'data',
    'select', 'unselect', 'pressed', 'popup', 'popup_top',
    'tile_top', 'tile_bottom', 'tile_light', 'tile_edge', 'tile_pressed',
    'tile_on_top', 'tile_on_bottom', 'tile_on_light', 'tile_on_edge', 'tile_on_pressed',
    'tile_adj_top', 'tile_adj_bottom', 'tile_adj_light', 'tile_adj_edge', 'tile_adj_pressed',
    'tile_off_top', 'tile_off_bottom', 'tile_off_light', 'tile_off_edge', 'tile_off_pressed',
    'meter', 'meter_off',
    'scope_bg', 'scope_frame', 'scope_grid', 'scope_trace', 'scope_trace_top', 'scope_peak',
  ];
  const R = {};
  ROLE_NAMES.forEach((n, i) => { R[n] = i; });
  const ROLES = ROLE_NAMES.length;      // 49

  const WF_NAMES = ['blue', 'amber', 'green', 'grey'];
  const SHAPE_NAMES = ['raised', 'flat'];
  const LIST_NAMES = ['lines', 'tiles'];
  const RADIUS_CLASSIC = 7, RADIUS_MAX = 16;
  const THM_MAX = 4096, THM_LINE = 96;
  const MIN_TEXT = 450, MIN_TX = 450, MIN_APART = 96;
  const FIX_TEXT = 1, FIX_TX = 2;

  // the built-in themes, theme_set.c's table, colour for colour
  const mk = (c, wf) => ({ c, wf, radius: RADIUS_CLASSIC, shape: 0, list: 0 });
  const BUILT_IN = {
    classic: mk([
      0x06090E, 0x101620, 0x111721, 0x1B2230, 0x161E2A, 0x222C3C, 0x2C3A4C, 0x1E2632,
      0xECF0F5, 0x788494, 0x404A5A, 0x40CEEC, 0xFFB840, 0x60DC8C, 0xF45048, 0x9678FF,
      0x0E6A80, 0x1C2533, 0x34445C, 0x121824, 0x1E2838,
      0x4A566C, 0x161C26, 0x7C8AA2, 0x020408, 0x5C6A84,
      0x4CA8F0, 0x144C9C, 0xA8D8FF, 0x04183C, 0x70BCF8,
      0xC88A28, 0x5C3C08, 0xFFD890, 0x2C1C04, 0xDCA040,
      0x262E3A, 0x12161E, 0x343C4A, 0x020408, 0x262E3A,
      0x3C78DC, 0x283240,
      0x000000, 0x4A5058, 0x404040, 0xCDCDDE, 0xF4F4FF, 0xFF7028,
    ], 0),
    night: mk([
      0x000000, 0x070101, 0x090202, 0x120404, 0x0E0303, 0x180505, 0x3A1008, 0x220806,
      0xC87838, 0x8A4A24, 0x4A2410, 0xE08848, 0xFFA040, 0xB08830, 0xFF1010, 0xA05060,
      0x4A1408, 0x180505, 0x3C1408, 0x0A0202, 0x160404,
      0x3A1610, 0x140604, 0x5A2418, 0x000000, 0x4C1C14,
      0x7A2C10, 0x381004, 0xB05030, 0x140400, 0x8E3618,
      0x8C5410, 0x3C2004, 0xD08840, 0x140C00, 0xA06420,
      0x1C0A08, 0x0C0404, 0x2A100C, 0x000000, 0x1C0A08,
      0xB04018, 0x240A06,
      0x000000, 0x3A1610, 0x2A0C06, 0xA04820, 0xE07030, 0xFFA040,
    ], 1),
    contrast: mk([
      0x000000, 0x000000, 0x000000, 0x101010, 0x101010, 0x202020, 0xFFFFFF, 0x808080,
      0xFFFFFF, 0xE0E0E0, 0x909090, 0x00FFFF, 0xFFFF00, 0x00FF40, 0xFF2020, 0xFF80FF,
      0x0050B0, 0x202020, 0x606060, 0x000000, 0x101010,
      0x505050, 0x202020, 0xFFFFFF, 0xFFFFFF, 0x808080,
      0x0070E0, 0x003080, 0x80C0FF, 0xFFFFFF, 0x2090FF,
      0xA07000, 0x503800, 0xFFE060, 0xFFFFFF, 0xC09000,
      0x181818, 0x080808, 0x303030, 0x606060, 0x181818,
      0x00C0FF, 0x303030,
      0x000000, 0xC0C0C0, 0x606060, 0xFFFFFF, 0xFFFFFF, 0xFFFF00,
    ], 3),
    phosphor: mk([
      0x000400, 0x041008, 0x061208, 0x0C1E10, 0x081A0C, 0x102814, 0x1E5028, 0x123018,
      0x90FFA0, 0x40A050, 0x205828, 0x40FFA0, 0xE0FF60, 0x60FF60, 0xFF3030, 0x60D0C0,
      0x0E5A28, 0x0C2012, 0x1C5A2C, 0x041208, 0x0A2010,
      0x2A5A34, 0x0C1E10, 0x5AA060, 0x000400, 0x347040,
      0x30A050, 0x0C5020, 0x90F0A0, 0x001800, 0x40C060,
      0x90A020, 0x404808, 0xE0F080, 0x101800, 0xA8BC30,
      0x142A18, 0x081208, 0x1C3A20, 0x000400, 0x142A18,
      0x40D060, 0x103018,
      0x000000, 0x2A5A34, 0x183A20, 0x70E080, 0xC0FFC0, 0xE0FF60,
    ], 2),
  };
  const BUILT_IN_ORDER = ['classic', 'night', 'contrast', 'phosphor'];

  // the waterfall palettes' stops (ui_wf_stops)
  const WF_STOPS = [
    [[0, 0x0C1490], [60, 0x1A2CC8], [110, 0x2A56EC], [160, 0x40B4F8], [210, 0xB4F4FF], [255, 0xFFFFFF]],
    [[0, 0x0C0000], [60, 0x2A0400], [110, 0x601000], [160, 0xA83000], [210, 0xE87020], [255, 0xFFB050]],
    [[0, 0x000C00], [60, 0x002A08], [110, 0x006018], [160, 0x20B040], [210, 0x90F0A0], [255, 0xE0FFE0]],
    [[0, 0x080808], [60, 0x242424], [110, 0x4C4C4C], [160, 0x909090], [210, 0xD0D0D0], [255, 0xFFFFFF]],
  ];

  function copy(t) {
    return { c: t.c.slice(), wf: t.wf, radius: t.radius, shape: t.shape, list: t.list };
  }
  const classic = () => copy(BUILT_IN.classic);

  // ---------------------------------------------------------------- contrast
  // sRGB 0..255 as linear light x65535, the firmware's table (no floats there)
  const LIN = [
    0, 20, 40, 60, 80, 99, 119, 139, 159, 179, 199, 219,
    241, 264, 288, 313, 340, 367, 396, 427, 458, 491, 526, 562,
    599, 637, 677, 718, 761, 805, 851, 898, 947, 997, 1048, 1101,
    1156, 1212, 1270, 1330, 1391, 1453, 1517, 1583, 1651, 1720, 1790, 1863,
    1937, 2013, 2090, 2170, 2250, 2333, 2418, 2504, 2592, 2681, 2773, 2866,
    2961, 3058, 3157, 3258, 3360, 3464, 3570, 3678, 3788, 3900, 4014, 4129,
    4247, 4366, 4488, 4611, 4736, 4864, 4993, 5124, 5257, 5392, 5530, 5669,
    5810, 5953, 6099, 6246, 6395, 6547, 6700, 6856, 7014, 7174, 7335, 7500,
    7666, 7834, 8004, 8177, 8352, 8528, 8708, 8889, 9072, 9258, 9445, 9635,
    9828, 10022, 10219, 10417, 10619, 10822, 11028, 11235, 11446, 11658, 11873, 12090,
    12309, 12530, 12754, 12980, 13209, 13440, 13673, 13909, 14146, 14387, 14629, 14874,
    15122, 15371, 15623, 15878, 16135, 16394, 16656, 16920, 17187, 17456, 17727, 18001,
    18277, 18556, 18837, 19121, 19407, 19696, 19987, 20281, 20577, 20876, 21177, 21481,
    21787, 22096, 22407, 22721, 23038, 23357, 23678, 24002, 24329, 24658, 24990, 25325,
    25662, 26001, 26344, 26688, 27036, 27386, 27739, 28094, 28452, 28813, 29176, 29542,
    29911, 30282, 30656, 31033, 31412, 31794, 32179, 32567, 32957, 33350, 33745, 34143,
    34544, 34948, 35355, 35764, 36176, 36591, 37008, 37429, 37852, 38278, 38706, 39138,
    39572, 40009, 40449, 40891, 41337, 41785, 42236, 42690, 43147, 43606, 44069, 44534,
    45002, 45473, 45947, 46423, 46903, 47385, 47871, 48359, 48850, 49344, 49841, 50341,
    50844, 51349, 51858, 52369, 52884, 53401, 53921, 54445, 54971, 55500, 56032, 56567,
    57105, 57646, 58190, 58737, 59287, 59840, 60396, 60955, 61517, 62082, 62650, 63221,
    63795, 64372, 64952, 65535,
  ];

  function luminance(rgb) {         // 0..65535, ui_luminance
    return Math.floor((2126 * LIN[rgb >>> 16 & 0xFF] + 7152 * LIN[rgb >>> 8 & 0xFF] + 722 * LIN[rgb & 0xFF] + 5000) /
                      10000);
  }
  function contrast(a, b) {         // x100 (450 is 4.5 : 1), ui_contrast
    let la = 4 * luminance(a) + 13107, lb = 4 * luminance(b) + 13107;
    if (la < lb) { const t = la; la = lb; lb = t; }
    return Math.floor((la * 100 + Math.floor(lb / 2)) / lb);
  }
  function apart(a, b) {
    let d = 0;
    for (let sh = 0; sh <= 16; sh += 8) d += Math.abs((a >>> sh & 0xFF) - (b >>> sh & 0xFF));
    return d;
  }

  const TEXT_ON = [R.background, R.background_top, R.panel, R.panel_top, R.key, R.key_top, R.popup, R.popup_top];
  const TX_ON = [R.background, R.background_top, R.panel, R.panel_top];
  const BACKGROUNDS = TEXT_ON.concat([R.text]);

  const textOk = (t) => TEXT_ON.every((r) => contrast(t.c[R.text], t.c[r]) >= MIN_TEXT);
  const txOk = (t) => TX_ON.every((r) => contrast(t.c[R.tx], t.c[r]) >= MIN_TX) &&
                      apart(t.c[R.tx], t.c[R.text]) >= MIN_APART;
  function toClassic(t, roles) {
    roles.forEach((r) => { t.c[r] = BUILT_IN.classic.c[r]; });
  }

  // @t mended in place as the radio mends a card theme: 0, or FIX_TEXT | FIX_TX
  function themeCheck(t) {
    let fixed = 0;
    if (!(t.wf >= 0 && t.wf < WF_NAMES.length)) t.wf = 0;
    if (!(t.radius >= 0 && t.radius <= RADIUS_MAX)) t.radius = RADIUS_CLASSIC;
    if (!(t.shape >= 0 && t.shape < SHAPE_NAMES.length)) t.shape = 0;
    if (!(t.list >= 0 && t.list < LIST_NAMES.length)) t.list = 0;
    if (!textOk(t)) {
      toClassic(t, BACKGROUNDS);
      fixed |= FIX_TEXT;
    }
    if (!txOk(t)) {
      t.c[R.tx] = BUILT_IN.classic.c[R.tx];
      fixed |= FIX_TX;
      if (!txOk(t)) {
        toClassic(t, BACKGROUNDS);
        fixed |= FIX_TEXT;
      }
    }
    return fixed;
  }

  // the editor's view of the rules: every pair, its ratio, and which fail
  // (the radio's own editor will not save a theme that would need mending)
  function contrastReport(t) {
    const rows = [];
    TEXT_ON.forEach((r) => rows.push({ fg: 'text', bg: ROLE_NAMES[r], ratio: contrast(t.c[R.text], t.c[r]), min: MIN_TEXT }));
    TX_ON.forEach((r) => rows.push({ fg: 'tx', bg: ROLE_NAMES[r], ratio: contrast(t.c[R.tx], t.c[r]), min: MIN_TX }));
    rows.forEach((x) => { x.ok = x.ratio >= x.min; });
    const d = apart(t.c[R.tx], t.c[R.text]);
    const mended = themeCheck(copy(t));
    return {
      rows,
      apart: d,
      apartOk: d >= MIN_APART,
      lowestText: Math.min(...rows.filter((x) => x.fg === 'text').map((x) => x.ratio)),
      lowestTx: Math.min(...rows.filter((x) => x.fg === 'tx').map((x) => x.ratio)),
      fixed: mended,
      saveable: mended === 0,
    };
  }

  // ---------------------------------------------------------------- .THM reading
  const isSpace = (c) => c === 0x20 || c === 0x09;
  const lower = (c) => (c >= 0x41 && c <= 0x5A ? c + 32 : c);
  function hexv(c) {
    if (c >= 0x30 && c <= 0x39) return c - 0x30;
    if (c >= 0x61 && c <= 0x66) return c - 0x61 + 10;
    if (c >= 0x41 && c <= 0x46) return c - 0x41 + 10;
    return -1;
  }
  // bytes s[a..b) are @name (lower-case ASCII), any case
  function same(s, a, b, name) {
    if (b - a !== name.length) return false;
    for (let i = 0; i < name.length; i++) if (lower(s[a + i]) !== name.charCodeAt(i)) return false;
    return true;
  }
  const find = (s, a, b, names) => names.findIndex((n) => same(s, a, b, n));

  function toBytes(text) {
    if (text instanceof Uint8Array) return text;
    if (typeof Buffer !== 'undefined' && Buffer.isBuffer && Buffer.isBuffer(text)) return new Uint8Array(text);
    if (text instanceof ArrayBuffer) return new Uint8Array(text);
    return new TextEncoder().encode(String(text));
  }

  // one line s[a..n): 1 set, 0 blank or comment, 2 unknown name, -1 bad (one_line)
  function oneLine(s, a, n, t) {
    while (a < n && isSpace(s[a])) a++;
    while (n > a && isSpace(s[n - 1])) n--;
    if (a === n || s[a] === 0x23) return 0;
    if (n - a > THM_LINE) return -1;
    for (let i = a; i < n; i++) if (s[i] < 0x20 && s[i] !== 0x09) return -1;
    let eq = a;
    while (eq < n && s[eq] !== 0x3D) eq++;
    if (eq === n) return -1;
    let b = eq;
    while (b > a && isSpace(s[b - 1])) b--;
    let v0 = eq + 1;
    while (v0 < n && isSpace(s[v0])) v0++;
    let v1 = v0;
    while (v1 < n && !isSpace(s[v1])) v1++;
    let c = v1;
    while (c < n && isSpace(s[c])) c++;
    if (c < n && (s[c] !== 0x23 || c === v1)) return -1;
    if (b === a || v0 === v1) return -1;
    if (same(s, a, b, 'waterfall')) {
      const w = find(s, v0, v1, WF_NAMES);
      if (w < 0) return -1;
      t.wf = w;
      return 1;
    }
    if (same(s, a, b, 'tile_radius')) {
      let r = 0;
      if (v1 - v0 > 2) return -1;
      for (let i = v0; i < v1; i++) {
        if (s[i] < 0x30 || s[i] > 0x39) return -1;
        r = r * 10 + (s[i] - 0x30);
      }
      if (r > RADIUS_MAX) return -1;
      t.radius = r;
      return 1;
    }
    const isShape = same(s, a, b, 'tile_shape');
    if (isShape || same(s, a, b, 'list_style')) {
      const w = find(s, v0, v1, isShape ? SHAPE_NAMES : LIST_NAMES);
      if (w < 0) return -1;
      if (isShape) t.shape = w; else t.list = w;
      return 1;
    }
    if (v1 - v0 !== 7 || s[v0] !== 0x23) return find(s, a, b, ROLE_NAMES) < 0 ? 2 : -1;
    let col = 0;
    for (let i = v0 + 1; i < v1; i++) {
      const h = hexv(s[i]);
      if (h < 0) return -1;
      col = col * 16 + h;
    }
    const role = find(s, a, b, ROLE_NAMES);
    if (role < 0) return 2;
    t.c[role] = col;
    return 1;
  }

  // a .THM's bytes (or text) read as the radio reads it (ui_thm_parse):
  // { ok, theme, raw, set, unknown, bad, firstBad, fixed }: theme as the
  // radio uses it, raw as the file gave it (for the editor to mend by hand);
  // not ok: not a theme at all, theme then Classic, no raw
  function parseThm(input) {
    const s = toBytes(input), len = s.length;
    const r = { ok: false, theme: classic(), set: 0, unknown: 0, bad: 0, firstBad: 0, fixed: 0 };
    if (len <= 0 || len > THM_MAX) return r;
    for (let i = 0; i < len; i++) if (s[i] === 0) return r;   // binary
    let at = 0, line = 0, any = false;
    if (len >= 3 && s[0] === 0xEF && s[1] === 0xBB && s[2] === 0xBF) at = 3;
    while (at < len) {
      let end = at;
      while (end < len && s[end] !== 0x0A) end++;
      let n = end - at;
      if (n && s[at + n - 1] === 0x0D) n--;
      line++;
      const k = oneLine(s, at, at + n, r.theme);
      if (k === 1) { r.set++; any = true; }
      else if (k === 2) r.unknown++;
      else if (k < 0) { if (!r.bad++) r.firstBad = line; }
      at = end + 1;
    }
    if (!any) {
      r.theme = classic();            // (as the firmware: the counts stay)
      return r;
    }
    r.raw = copy(r.theme);            // the file's own colours, before the radio mends them
    r.fixed = themeCheck(r.theme);
    r.ok = true;
    return r;
  }

  // ---------------------------------------------------------------- .THM writing
  const hex6 = (v) => (v & 0xFFFFFF).toString(16).toUpperCase().padStart(6, '0');
  const wfName = (w) => WF_NAMES[w >= 0 && w < WF_NAMES.length ? w : 0];

  // @t as the radio's SAVE writes it (ui_thm_write): every role, CR LF
  function writeThm(t, title) {
    let out = '# ShackBox theme';
    if (title) out += ': ' + title;
    out += '\r\n# role=#RRGGBB, see docs/THEMES.md\r\n';
    for (let i = 0; i < ROLES; i++) out += ROLE_NAMES[i] + '=#' + hex6(t.c[i]) + '\r\n';
    out += 'waterfall=' + wfName(t.wf) + '\r\n';
    const rad = t.radius >= 0 && t.radius <= RADIUS_MAX ? t.radius : RADIUS_CLASSIC;
    out += 'tile_radius=' + rad + '\r\n';
    out += 'tile_shape=' + SHAPE_NAMES[t.shape >= 0 && t.shape < SHAPE_NAMES.length ? t.shape : 0] + '\r\n';
    out += 'list_style=' + LIST_NAMES[t.list >= 0 && t.list < LIST_NAMES.length ? t.list : 0] + '\r\n';
    return out;
  }

  // a theme's NAME (NAME.THM): 1 to 8 of A-Z 0-9 _ - (theme_name_ok)
  function nameOk(name) {
    return typeof name === 'string' && /^[A-Z0-9_-]{1,8}$/.test(name);
  }

  // a level 0..255 through a waterfall palette (for the preview)
  function wfColour(wf, level) {
    const st = WF_STOPS[wf >= 0 && wf < 4 ? wf : 0];
    for (let i = 1; i < st.length; i++) {
      if (level <= st[i][0]) {
        const [a0, c0] = st[i - 1], [a1, c1] = st[i];
        const f = (level - a0) / (a1 - a0);
        let out = 0;
        for (let sh = 16; sh >= 0; sh -= 8) {
          const x = (c0 >>> sh & 0xFF) + ((c1 >>> sh & 0xFF) - (c0 >>> sh & 0xFF)) * f;
          out = out * 256 + Math.round(x);
        }
        return out;
      }
    }
    return st[st.length - 1][1];
  }

  const api = {
    ROLE_NAMES, ROLE: R, ROLES, WF_NAMES, SHAPE_NAMES, LIST_NAMES, RADIUS_CLASSIC, RADIUS_MAX,
    THM_MAX, THM_LINE, MIN_TEXT, MIN_TX, MIN_APART, FIX_TEXT, FIX_TX,
    BUILT_IN, BUILT_IN_ORDER, WF_STOPS,
    copy, classic, luminance, contrast, apart, themeCheck, contrastReport,
    parseThm, writeThm, nameOk, wfColour, hex6,
  };
  if (typeof module !== 'undefined' && module.exports) module.exports = api; else root.sbxTheme = api;
})(typeof self !== 'undefined' ? self : this);
