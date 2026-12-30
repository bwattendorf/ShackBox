// ShackBox main-screen layouts (LAYOUT.JSN) in the browser.
//
// parseJsonc: a port of the firmware's JSON reader (firmware/src/lib/json.c):
//   the same values, comments, trailing commas, node pool (768, as layout.c),
//   depth limit, line numbers and error messages and places. Checked against
//   the C code by web/test/theme.test.js (golden from web/test/ref/thm_ref.c).
// checkLayout: what firmware/src/ui/layout.c refuses, in the same order, with
//   the same message ("line 38: unknown type \"lable\""); the binds and taps
//   are firmware/src/app/radio_ui.c's lists. Plus the editor's own rules
//   (every widget on the screen, the controls the screen needs), which the
//   firmware does not check yet: they are reported apart (rules[]).
// boxes: where each widget lands on the 480x272 screen. Fixed-size widgets
//   use the firmware's sizes; text widths and the frequency digits are
//   estimates from the font size (the simulator is the real check).
// writeJsonc: a tree back to text (comments are not kept).
(function (root) {
  'use strict';

  const SCREEN_W = 480, SCREEN_H = 272;
  const MAX_TEXT = 32 * 1024;           // UI_LAYOUT_MAX_TEXT
  const MAX_NODES = 768, MAX_DEPTH = 32, MAX_BOUND = 96, MAX_IDS = 16;
  const SOFTKEYS_MAX = 8, SOFTKEYS_Y = 241, SOFTKEYS_H = 30;
  const ERR_SIZE = 80;                  // radio_ui_layout's err[80]

  const T = { NULL: 0, BOOL: 1, NUMBER: 2, STRING: 3, ARRAY: 4, OBJECT: 5 };

  // radio_ui.c: what "bind" and "tap"/"hold" may name
  const BINDS = [
    'status', 'smeter', 'freq', 'band_mode', 'filter', 'other_vfo', 'other', 'step', 'rit',
    'key_mode', 'key_filter', 'key_agc', 'key_nbnr', 'key_span', 'key_vfo', 'key_scope',
    'meter', 'tx_row', 'm_po', 'm_swr', 'm_id', 'm_vd', 'm_alc',
    'vfo', 'tag_pamp', 'tag_nb', 'tag_nr', 'tag_att', 'tag_agc', 'tag_split',
    'freq_text', 's_text', 'scope_normal', 'scope_expd', 'key_scope_view', 'band', 'mode_name',
    'rds_ps', 'rds_rt', 'tag_tone', 'needle', 'meter_line', 'meter_side',
  ];
  const ACTIONS = ['mode', 'filter', 'span', 'agc', 'func', 'scope_mode', 'scope_expd', 'scope_view', 'span_panel'];
  // layout.c's tables
  const FONTS = ['semi_12', 'semi_14', 'bold_16', 'bold_18', 'bold_28', 'freq_36'];
  const LOOKS = ['off', 'on', 'cyan', 'green', 'outline', 'grey', 'key', 'key_on'];
  const ALIGNS = ['top_left', 'top_mid', 'top_right', 'left_mid', 'center', 'right_mid',
                  'bottom_left', 'bottom_mid', 'bottom_right'];
  const THEME_COLOURS = {               // layout.c colour(): name -> .THM role
    bg0: 'background', bg1: 'background_top', panel: 'panel', panel_hi: 'panel_top', key: 'key',
    key_hi: 'key_top', edge: 'edge', fg: 'text', dim: 'text_dim', faint: 'text_off', cyan: 'accent',
    amber: 'adjust', green: 'good', red: 'tx', violet: 'data',
  };
  const TYPES = ['panel', 'label', 'chip', 'freq', 'smeter', 'meter', 'status_bar', 'scope', 'softkeys'];

  const enc = (s) => new TextEncoder().encode(s);
  const dec = (b) => new TextDecoder().decode(b);
  function toBytes(text) {
    if (text instanceof Uint8Array) return text;
    if (typeof Buffer !== 'undefined' && Buffer.isBuffer && Buffer.isBuffer(text)) return new Uint8Array(text);
    if (text instanceof ArrayBuffer) return new Uint8Array(text);
    return enc(String(text));
  }

  // ---------------------------------------------------------------- the reader
  // A node: { type, line, number, sb (string bytes or null), kb (key bytes or
  // null), str, key (as JS strings), children: [] }. Strings end at a decoded
  // NUL, as the C strings do.
  function cut0(arr) {
    const i = arr.indexOf(0);
    return Uint8Array.from(i < 0 ? arr : arr.slice(0, i));
  }

  function parseJsonc(input, poolMax) {
    let s = toBytes(input);
    const z = s.indexOf(0);              // the C text ends at its NUL
    if (z >= 0) s = s.subarray(0, z);
    const n = poolMax || MAX_NODES;
    const at = (i) => (i < s.length ? s[i] : 0);
    const ps = { p: 0, ls: 0, line: 1, used: 0, depth: 0, err: null };

    function fail(what) {
      if (!ps.err) ps.err = { line: ps.line, column: ps.p - ps.ls + 1, what };
      return null;
    }
    function skip() {
      for (;;) {
        const c = at(ps.p);
        if (c === 0x0A) { ps.p++; ps.line++; ps.ls = ps.p; }
        else if (c === 0x20 || c === 0x09 || c === 0x0D) ps.p++;
        else if (c === 0x2F && at(ps.p + 1) === 0x2F) { while (at(ps.p) && at(ps.p) !== 0x0A) ps.p++; }
        else if (c === 0x2F && at(ps.p + 1) === 0x2A) {
          ps.p += 2;
          while (at(ps.p) && !(at(ps.p) === 0x2A && at(ps.p + 1) === 0x2F)) {
            if (at(ps.p) === 0x0A) { ps.line++; ps.ls = ps.p + 1; }
            ps.p++;
          }
          if (at(ps.p)) ps.p += 2;
        } else return;
      }
    }
    function node(type) {
      if (ps.used >= n) return fail('too many values for the node pool');
      ps.used++;
      return { type, line: ps.line & 0xFFFF, number: 0, sb: null, kb: null, children: [] };
    }
    function hex(c) {
      if (c >= 0x30 && c <= 0x39) return c - 0x30;
      if (c >= 0x61 && c <= 0x66) return c - 0x61 + 10;
      if (c >= 0x41 && c <= 0x46) return c - 0x41 + 10;
      return -1;
    }
    function string() {
      const out = [];
      ps.p++;
      for (;;) {
        let c = at(ps.p++);
        if (!c || c === 0x0A) return fail('a string not closed on its line');
        if (c === 0x22) break;
        if (c !== 0x5C) { out.push(c); continue; }
        c = at(ps.p++);
        switch (c) {
          case 0x22: case 0x5C: case 0x2F: out.push(c); break;
          case 0x6E: out.push(0x0A); break;
          case 0x74: out.push(0x09); break;
          case 0x72: out.push(0x0D); break;
          case 0x62: out.push(0x08); break;
          case 0x66: out.push(0x0C); break;
          case 0x75: {
            let u = 0;
            for (let i = 0; i < 4; i++) {
              const h = hex(at(ps.p++));
              if (h < 0) return fail('a bad \\u escape');
              u = u << 4 | h;
            }
            if (u < 0x80) out.push(u);
            else if (u < 0x800) out.push(0xC0 | u >> 6, 0x80 | (u & 0x3F));
            else out.push(0xE0 | u >> 12, 0x80 | (u >> 6 & 0x3F), 0x80 | (u & 0x3F));
            break;
          }
          default: return fail('a bad escape in a string');
        }
      }
      return cut0(out);
    }
    function list(type, close) {
      const j = node(type);
      if (!j) return null;
      if (++ps.depth > MAX_DEPTH) return fail('nested too deep');
      ps.p++;
      for (;;) {
        let key = null;
        skip();
        if (at(ps.p) === close) { ps.p++; break; }
        if (type === T.OBJECT) {
          if (at(ps.p) !== 0x22) return fail('expected a member name in quotes');
          if (!(key = string())) return null;
          skip();
          if (at(ps.p) !== 0x3A) return fail("expected ':'");
          ps.p++;
        }
        const v = value();
        if (!v) return null;
        v.kb = key;
        j.children.push(v);
        skip();
        if (at(ps.p) === 0x2C) ps.p++;
        else if (at(ps.p) !== close) return fail(close === 0x7D ? "expected ',' or '}'" : "expected ',' or ']'");
      }
      ps.depth--;
      return j;
    }
    function word(w) {
      for (let i = 0; i < w.length; i++) if (at(ps.p + i) !== w.charCodeAt(i)) return false;
      ps.p += w.length;
      return true;
    }
    function value() {
      skip();
      const c = at(ps.p);
      if (c === 0x7B) return list(T.OBJECT, 0x7D);
      if (c === 0x5B) return list(T.ARRAY, 0x5D);
      if (c === 0x22) {
        const j = node(T.STRING);
        if (!j) return null;
        const b = string();
        if (!b) return null;
        j.sb = b;
        return j;
      }
      if (c === 0x2D || (c >= 0x30 && c <= 0x39)) {
        const neg = c === 0x2D;
        let v = 0, digits = 0;
        const j = node(T.NUMBER);
        if (!j) return null;
        if (neg) ps.p++;
        while (at(ps.p) >= 0x30 && at(ps.p) <= 0x39) { v = (Math.imul(v, 10) + (at(ps.p++) - 0x30)) | 0; digits++; }
        if (!digits) return fail('a bad number');
        if (at(ps.p) === 0x2E || at(ps.p) === 0x65 || at(ps.p) === 0x45) return fail('only whole numbers');
        j.number = neg ? (-v | 0) : v;
        return j;
      }
      if (word('true') || word('false')) {
        const j = node(T.BOOL);
        if (!j) return null;
        j.number = at(ps.p - 1) === 0x65 && at(ps.p - 2) === 0x75 ? 1 : 0;
        return j;
      }
      if (word('null')) return node(T.NULL);
      return fail(c ? 'expected a value' : 'the text ends too soon');
    }

    const rootNode = value();
    if (!rootNode) return { root: null, error: ps.err };
    skip();
    if (at(ps.p)) { fail('more after the end of the value'); return { root: null, error: ps.err }; }
    finish(rootNode);
    return { root: rootNode, error: null, nodes: ps.used };
  }

  // JS strings beside the bytes, for the editor
  function finish(j) {
    j.str = j.sb ? dec(j.sb) : null;
    j.key = j.kb ? dec(j.kb) : null;
    j.children.forEach(finish);
  }

  // ---------------------------------------------------------------- queries (json.c)
  function get(obj, key) {
    if (!obj || obj.type !== T.OBJECT) return null;
    for (const m of obj.children) if (m.key === key) return m;
    return null;
  }
  const int = (j, d) => (j && j.type === T.NUMBER ? j.number : d);
  const str = (j, d) => (j && j.type === T.STRING ? j.str : d);

  // ---------------------------------------------------------------- layout.c's checks
  function checkLayout(input, opts) {
    const o = opts || {};
    const bytes = toBytes(input);
    const z = bytes.indexOf(0);
    const text = z >= 0 ? bytes.subarray(0, z) : bytes;
    const res = { ok: false, error: null, root: null, widgets: [], rules: [], builtIn: false };
    if (!text.length) {
      res.builtIn = true;               // the radio then shows its built-in layout
      res.error = 'empty: the radio uses its built-in layout';
      return res;
    }
    if (text.length > MAX_TEXT) {
      res.error = `the file is over ${MAX_TEXT} bytes`;
      return res;
    }
    const pr = parseJsonc(text, MAX_NODES);
    if (!pr.root) {
      res.error = `line ${pr.error.line}, column ${pr.error.column}: ${pr.error.what}`;
      return res;
    }
    res.root = pr.root;
    const screen = get(pr.root, 'main');
    if (!screen || screen.type !== T.ARRAY) {
      res.error = 'no "main": [ ... ] list of widgets';
      return res;
    }
    const b = { colours: get(pr.root, 'colors'), styles: get(pr.root, 'styles'), failed: false, err: null,
                scopes: 0, bound: 0, ids: [] };

    function error(j, what, name) {
      if (!b.failed) {
        b.err = name != null ? `line ${j ? j.line : 0}: ${what} "${name}"` : `line ${j ? j.line : 0}: ${what}`;
        b.failed = true;
      }
      return -1;
    }
    function colour(j) {
      if (!j) return;
      let s = str(j, null);
      for (let depth = 0; s != null && depth < 4; depth++) {
        if (/^#[0-9A-Fa-f]{6}$/.test(s)) return;
        const named = get(b.colours, s);
        if (named) { s = str(named, null); continue; }
        if (Object.prototype.hasOwnProperty.call(THEME_COLOURS, s)) return;
        break;
      }
      error(j, 'unknown colour', s != null ? s : '?');
    }
    function font(j) {
      if (!j) return;
      const s = str(j, null);
      if (s != null && FONTS.includes(s)) return;
      error(j, 'unknown font', s != null ? s : '?');
    }
    function lookup(j, names, what) {
      if (!j) return -1;
      const s = str(j, null);
      const i = s == null ? -1 : names.indexOf(s);
      return i >= 0 ? i : error(j, what, s != null ? s : '?');
    }
    function prop(n, key) {
      const v = get(n, key);
      if (v) return v;
      return get(get(b.styles, str(get(n, 'style'), '')), key);
    }
    function bind(n) {
      const id = lookup(get(n, 'bind'), BINDS, 'unknown bind');
      if (id < 0) return;
      if (b.bound >= MAX_BOUND) { error(n, 'too many bound widgets'); return; }
      b.bound++;
    }
    const tap = (n) => lookup(get(n, 'tap'), ACTIONS, 'unknown tap');
    function align(n) {
      const j = get(n, 'align');
      const s = str(j, 'top_left');
      if (!ALIGNS.includes(s)) error(j, 'unknown align', s);
    }
    function id(n, cond) {
      if (cond && get(n, 'id') && b.ids.length < MAX_IDS) b.ids.push(str(get(n, 'id'), ''));
    }
    function children(list, parent) {
      if (!list) return;
      if (list.type !== T.ARRAY) { error(list, '"children" is not a list'); return; }
      for (const c of list.children) {
        if (b.failed) break;
        build(c, parent);
      }
    }
    function build(n, parent) {
      const type = str(get(n, 'type'), null);
      if (n.type !== T.OBJECT || type == null) { error(n, 'a widget needs "type"'); return; }
      const w = { node: n, type, parent, depth: parent ? parent.depth + 1 : 0 };
      if (type === 'panel') {
        res.widgets.push(w);
        if (str(prop(n, 'bg'), '') !== 'none') colour(prop(n, 'bg'));
        colour(prop(n, 'bg_top'));
        colour(prop(n, 'border'));
        align(n);
        tap(n);
        if (get(n, 'bind')) bind(n);
        id(n, !b.failed);
        children(get(n, 'children'), w);
        return;
      }
      if (type === 'label') {
        res.widgets.push(w);
        font(prop(n, 'font'));
        colour(prop(n, 'color'));
        align(n);
        tap(n);
        if (get(n, 'bind')) bind(n);
        id(n, !b.failed);
        return;
      }
      if (type === 'chip') {
        res.widgets.push(w);
        font(prop(n, 'font'));
        if (get(n, 'look')) lookup(get(n, 'look'), LOOKS, 'unknown look');
        align(n);
        tap(n);
        if (get(n, 'bind')) bind(n);
        id(n, true);
        return;
      }
      if (type === 'softkeys') {
        const keys = get(n, 'keys');
        const count = keys && (keys.type === T.ARRAY || keys.type === T.OBJECT) ? keys.children.length : 0;
        if (!keys || keys.type !== T.ARRAY || count < 1 || count > SOFTKEYS_MAX) {
          error(n, '"keys": a list of 1 to 8');
          return;
        }
        res.widgets.push(w);
        for (const k of keys.children) {
          if (get(k, 'tap')) lookup(get(k, 'tap'), ACTIONS, 'unknown tap');
          if (get(k, 'hold')) lookup(get(k, 'hold'), ACTIONS, 'unknown hold');
          if (get(k, 'bind')) bind(k);
        }
        return;
      }
      if (type === 'smeter' || type === 'meter' || type === 'freq' || type === 'status_bar') {
        res.widgets.push(w);
        bind(n);
        align(n);
        id(n, true);
        return;
      }
      if (type === 'scope') {
        if (b.scopes++) { error(n, 'only one scope'); return; }
        res.widgets.push(w);
        id(n, true);
        return;
      }
      error(n, 'unknown type', type);
    }

    if (get(pr.root, 'background')) {
      const bg = get(pr.root, 'background');
      colour(get(bg, 'top'));
      colour(get(bg, 'bottom'));
    }
    children(screen, null);
    if (b.failed) {
      res.error = b.err;
      res.widgets = [];
      return res;
    }
    res.ok = true;
    res.ids = b.ids;
    res.bound = b.bound;
    layoutBoxes(res, o.state || {});
    editorRules(res);
    return res;
  }

  // the firmware's own message for a refused file (cut to its 80-byte buffer)
  function radioMessage(err) {
    const b = enc(err);
    return b.length > ERR_SIZE - 1 ? dec(b.subarray(0, ERR_SIZE - 1)) : err;
  }

  // ---------------------------------------------------------------- where widgets land
  // font: [pixel size, line height, average glyph width] (estimates)
  const FONT_METRICS = {
    semi_12: [12, 15, 6.6], semi_14: [14, 17, 7.7], bold_16: [16, 20, 9.4], bold_18: [18, 22, 10.6],
    bold_28: [28, 34, 16.5], freq_36: [36, 40, 19.5],
  };
  // what a bound value looks like in the preview (made up)
  const SAMPLE = {
    status: '', smeter: '', freq: '', band_mode: 'HF · USB', filter: '2.4k', other_vfo: 'B 146.520',
    other: '14.074.00', step: 'TS 1kHz', rit: '', key_mode: 'USB', key_filter: 'FIL2', key_agc: 'MID',
    key_nbnr: 'NB NR', key_span: '±25k', key_vfo: 'A', key_scope: 'CENTER', meter: '', tx_row: '',
    m_po: '0.10 W', m_swr: '1.2', m_id: '0.60 A', m_vd: '13.8 V', m_alc: '12%', vfo: 'VFO A',
    tag_pamp: 'P.AMP1', tag_nb: 'NB', tag_nr: 'NR', tag_att: '', tag_agc: 'AGC-M', tag_split: '',
    freq_text: '7.074.00', s_text: 'S9+10', scope_normal: '', scope_expd: '', key_scope_view: 'SP+WF',
    band: '40m', mode_name: 'USB', rds_ps: '', rds_rt: '', tag_tone: '', needle: '', meter_line: '', meter_side: '',
  };
  const FREQ_W = 262, FREQ_H = 68;      // estimate: 60 px digits, the step mark over them
  const ALIGN_AT = {                    // LVGL's align points: [across, down]
    top_left: ['left', 'top'], top_mid: ['mid', 'top'], top_right: ['right', 'top'],
    left_mid: ['left', 'mid'], center: ['mid', 'mid'], right_mid: ['right', 'mid'],
    bottom_left: ['left', 'bottom'], bottom_mid: ['mid', 'bottom'], bottom_right: ['right', 'bottom'],
  };

  function shown(n, state) {            // panels with a bind show only while it is on
    const bnd = str(get(n, 'bind'), null);
    if (bnd === 'scope_normal') return !state.expd && !state.needle;    // as radio_ui.c's
    if (bnd === 'scope_expd') return !!(state.expd || state.needle);
    if (bnd === 'needle') return !!state.needle && !state.expd;
    if (bnd === 'meter_line') return !!state.expd;
    if (bnd === 'meter_side') return !state.expd;
    if (bnd === 'tx_row') return !!state.tx;
    return true;
  }
  function textOf(n) {
    const bnd = str(get(n, 'bind'), null);
    if (bnd != null && Object.prototype.hasOwnProperty.call(SAMPLE, bnd)) return SAMPLE[bnd];
    return str(get(n, 'text'), '');
  }

  function layoutBoxes(res, state) {
    const pr = (n, key, styles) => get(n, key) || get(get(styles, str(get(n, 'style'), '')), key);
    const styles = get(res.root, 'styles');
    for (const w of res.widgets) {
      const n = w.node, P = w.parent ? w.parent.box : { x: 0, y: 0, w: SCREEN_W, h: SCREEN_H };
      let wd = 0, ht = 0, estimated = false, fixedPos = null;
      const fname = str(pr(n, 'font', styles), w.type === 'chip' ? 'semi_12' : 'semi_14');
      const fm = FONT_METRICS[fname] || FONT_METRICS.semi_14;
      w.font = fname;
      switch (w.type) {
        case 'panel': wd = int(get(n, 'w'), 100); ht = int(get(n, 'h'), 40); break;
        case 'label':
          w.text = textOf(n);
          ht = fm[1];
          if (get(n, 'w')) wd = int(get(n, 'w'), 100);
          else { wd = Math.round([...w.text].length * fm[2]); estimated = true; }
          break;
        case 'chip':
          w.text = textOf(n);
          ht = int(get(n, 'h'), 18);
          wd = int(get(n, 'w'), 0);
          if (!wd) { wd = Math.round([...w.text].length * fm[2]) + 12; estimated = true; }
          break;
        case 'freq': wd = FREQ_W; ht = FREQ_H; estimated = true; break;
        case 'smeter': wd = 124; ht = 74; break;
        case 'meter': wd = get(n, 'w') ? int(get(n, 'w'), 160) : 160; ht = int(get(n, 'compact'), 0) ? 22 : int(get(n, 'needle'), 0) ? 88 : 40; break;
        case 'status_bar': wd = SCREEN_W; ht = 22; break;
        case 'scope': {
          const y = int(get(n, 'y'), 0), h = int(get(n, 'h'), 117), ey = int(get(n, 'expd_y'), 0);
          w.scope = { y, h, expdY: ey };
          fixedPos = state.expd && ey ? { x: 0, y: ey } : { x: 0, y };
          wd = SCREEN_W;
          ht = state.expd && ey ? y + h - ey : h;
          break;
        }
        case 'softkeys': {
          const keys = get(n, 'keys').children;
          const slots = int(get(n, 'slots'), keys.length) || keys.length;
          const kw = Math.floor(SCREEN_W / Math.max(slots, 1));
          wd = kw * keys.length;
          ht = SOFTKEYS_H;
          fixedPos = { x: SCREEN_W - wd, y: int(get(n, 'y'), SOFTKEYS_Y) };
          w.keys = keys.map((k, i) => ({
            name: str(get(k, 'name'), ''), value: str(get(k, 'bind'), null) != null ? SAMPLE[str(get(k, 'bind'), '')] || '' : str(get(k, 'text'), ''),
            x: SCREEN_W - wd + i * kw, w: kw,
          }));
          w.valuesShown = !(get(n, 'values') && !int(get(n, 'values'), 1));
          break;
        }
        default: break;
      }
      let x, y;
      if (fixedPos) { x = fixedPos.x; y = fixedPos.y; }
      else {
        const ox = int(get(n, 'x'), 0), oy = int(get(n, 'y'), 0);
        const [hx, vy] = ALIGN_AT[str(get(n, 'align'), 'top_left')] || ALIGN_AT.top_left;
        x = hx === 'left' ? ox : hx === 'right' ? P.w - wd + ox : Math.floor((P.w - wd) / 2) + ox;
        y = vy === 'top' ? oy : vy === 'bottom' ? P.h - ht + oy : Math.floor((P.h - ht) / 2) + oy;
        x += P.x;
        y += P.y;
      }
      w.box = { x, y, w: wd, h: ht };
      w.estimated = estimated;
      w.visible = (!w.parent || w.parent.visible) && (w.type !== 'panel' || shown(n, state));
    }
  }

  // ---------------------------------------------------------------- the editor's rules
  // Not in the firmware (yet): the editor will not save a layout that breaks
  // an "error" rule; "warn" is said and saving is allowed.
  function editorRules(res) {
    const rules = res.rules;
    const name = (w) => `line ${w.node.line}: ${w.type}`;
    // every widget on the screen, in either scope size
    for (const st of [{ expd: false }, { expd: true }]) {
      layoutBoxes(res, st);
      for (const w of res.widgets) {
        const bx = w.box;
        const out = bx.x < 0 || bx.y < 0 || bx.x + bx.w > SCREEN_W || bx.y + bx.h > SCREEN_H;
        if (!out) continue;
        const msg = `${name(w)} reaches off the screen (${bx.x},${bx.y} ${bx.w}x${bx.h}${st.expd ? ', scope enlarged' : ''})`;
        if (!rules.some((r) => r.msg === msg)) rules.push({ level: w.estimated ? 'warn' : 'error', msg, line: w.node.line });
      }
    }
    layoutBoxes(res, {});
    // the controls the main screen needs: the frequency shown, the mode reachable
    const all = res.widgets;
    const taps = [];
    for (const w of all) {
      if (str(get(w.node, 'tap'), null)) taps.push(str(get(w.node, 'tap'), ''));
      if (w.type === 'softkeys') get(w.node, 'keys').children.forEach((k) => {
        if (str(get(k, 'tap'), null)) taps.push(str(get(k, 'tap'), ''));
        if (str(get(k, 'hold'), null)) taps.push(str(get(k, 'hold'), ''));
      });
    }
    if (!all.some((w) => w.type === 'freq' || str(get(w.node, 'bind'), '') === 'freq_text'))
      rules.push({ level: 'error', msg: 'no frequency: a "freq" widget or a label bound to "freq_text"' });
    if (!taps.includes('mode'))
      rules.push({ level: 'error', msg: 'no way to change the mode: nothing has "tap": "mode" (the radio has no MODE key)' });
    if (!all.some((w) => w.type === 'scope'))
      rules.push({ level: 'warn', msg: 'no scope: the band scope and waterfall will not show' });
    // sizes and lengths the firmware cuts or drops without a word
    for (const w of all) {
      const idv = str(get(w.node, 'id'), null);
      if (idv != null && enc(idv).length > 15) rules.push({ level: 'warn', msg: `${name(w)}: id "${idv}" is cut to 15 bytes`, line: w.node.line });
      if (w.type === 'scope' && idv !== 'scope') rules.push({ level: 'error', msg: `${name(w)}: the scope's id must be "scope"`, line: w.node.line });
      if (w.type === 'softkeys') get(w.node, 'keys').children.forEach((k) => {
        const nm = str(get(k, 'name'), '');
        if (enc(nm).length > 11) rules.push({ level: 'warn', msg: `line ${k.line}: soft key name "${nm}" is cut to 11 bytes` });
      });
      if (str(get(w.node, 'tap'), null) && (w.box.w < 20 || w.box.h < 14))
        rules.push({ level: 'warn', msg: `${name(w)}: a touch target ${w.box.w}x${w.box.h} is small for a finger`, line: w.node.line });
    }
    const withId = all.filter((w) => get(w.node, 'id')).length;
    if (withId > MAX_IDS) rules.push({ level: 'warn', msg: `${withId} widgets have an id; the radio keeps the first ${MAX_IDS}` });
  }

  // ---------------------------------------------------------------- editing helpers
  function num(v, line) { return { type: T.NUMBER, line: line || 0, number: v | 0, sb: null, kb: null, children: [] }; }
  function set(obj, key, v) {           // a number member set, or added at the end
    const m = get(obj, key);
    if (m) { m.type = T.NUMBER; m.number = v | 0; m.children = []; m.sb = null; m.str = null; return; }
    const nn = num(v, obj.line);
    nn.kb = enc(key);
    nn.key = key;
    obj.children.push(nn);
  }

  // ---------------------------------------------------------------- writing
  function quote(s) {
    let out = '"';
    for (const ch of s) {
      const c = ch.codePointAt(0);
      if (ch === '"' || ch === '\\') out += '\\' + ch;
      else if (c === 0x0A) out += '\\n';
      else if (c === 0x09) out += '\\t';
      else if (c === 0x0D) out += '\\r';
      else if (c < 0x20) out += '\\u' + c.toString(16).padStart(4, '0');
      else out += ch;
    }
    return out + '"';
  }
  function scalar(j) {
    switch (j.type) {
      case T.NULL: return 'null';
      case T.BOOL: return j.number ? 'true' : 'false';
      case T.NUMBER: return String(j.number);
      case T.STRING: return quote(j.str);
      default: return null;
    }
  }
  function writeValue(j, ind) {
    const s = scalar(j);
    if (s != null) return s;
    const open = j.type === T.OBJECT ? '{' : '[', close = j.type === T.OBJECT ? '}' : ']';
    if (!j.children.length) return open + close;
    const item = (c, i2) => (j.type === T.OBJECT ? quote(c.key) + ': ' : '') + writeValue(c, i2);
    const flat = j.children.every((c) => scalar(c) != null);
    if (flat) {
      const one = open + ' ' + j.children.map((c) => item(c, ind)).join(', ') + ' ' + close;
      if (one.length + ind.length <= 110) return one;
    }
    const i2 = ind + '    ';
    return open + '\n' + j.children.map((c) => i2 + item(c, i2) + ',').join('\n') + '\n' + ind + close;
  }
  function writeJsonc(rootNode, title) {
    return '// ShackBox main screen layout' + (title ? ': ' + title : '') +
      '\n// Made with web/theme-editor.html; the format: firmware/src/ui/layout/README.md\n' +
      writeValue(rootNode, '') + '\n';
  }

  // the tree without line numbers, to compare two files' meaning
  function plain(j) {
    if (j.type === T.OBJECT) return { o: j.children.map((c) => [c.key, plain(c)]) };
    if (j.type === T.ARRAY) return { a: j.children.map(plain) };
    if (j.type === T.STRING) return { s: j.str };
    return { t: j.type, n: j.number };
  }

  const api = {
    SCREEN_W, SCREEN_H, MAX_TEXT, MAX_NODES, T, BINDS, ACTIONS, FONTS, LOOKS, ALIGNS, THEME_COLOURS, TYPES,
    FONT_METRICS, SAMPLE,
    parseJsonc, checkLayout, radioMessage, layoutBoxes, get, int, str, set, writeJsonc, plain,
  };
  if (typeof module !== 'undefined' && module.exports) module.exports = api; else root.sbxLayout = api;
})(typeof self !== 'undefined' ? self : this);
