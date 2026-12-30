// ShackBox theme editor (web/theme-editor.html): colours (.THM), the main
// screen's layout (LAYOUT.JSN) and a theme pack's manifest (PACK.TXT), with a
// 480x272 preview of the radio's screen. Runs from a file:// page with no
// network: files come in through the file picker and leave as downloads;
// nothing is uploaded or stored.
//
// The readers and the rules are the firmware's (web/theme.js, layout.js,
// pack.js). The preview is our own drawing of what the firmware's widgets
// show, in the theme's colours: close, not pixel-exact (the fonts are the
// browser's, the frequency digits and text widths are estimates). The
// simulator (firmware/sim) is the check before a card.
//
// The top half is plain functions, also run by node (web/test/theme-editor.test.js);
// the page code starts at "the page".
(function (root) {
  'use strict';

  const node = typeof module !== 'undefined' && module.exports;
  const Th = node ? require('./theme.js') : root.sbxTheme;
  const L = node ? require('./layout.js') : root.sbxLayout;
  const Pk = node ? require('./pack.js') : root.sbxPack;
  const DEFAULT_LAYOUT = node ? require('./theme-editor-default.js') : root.SBX_DEFAULT_LAYOUT;
  const W = L.SCREEN_W, H = L.SCREEN_H;
  const R = Th.ROLE;

  const css = (c) => '#' + Th.hex6(c);

  // ---------------------------------------------------------------- colours in a layout
  // layout.c colour(): "#RRGGBB", a name from the file's "colors" (names may
  // name names, 4 deep), or one of the theme's; else @dflt
  function resolveColour(layoutRoot, theme, j, dflt) {
    let s = typeof j === 'string' ? j : L.str(j, null);
    const colours = L.get(layoutRoot, 'colors');
    for (let depth = 0; s != null && depth < 4; depth++) {
      if (/^#[0-9A-Fa-f]{6}$/.test(s)) return parseInt(s.slice(1), 16);
      const named = L.get(colours, s);
      if (named) { s = L.str(named, null); continue; }
      const role = L.THEME_COLOURS[s];
      if (role) return theme.c[R[role]];
      break;
    }
    return dflt;
  }

  // a node's property, its own or its style's (layout.c prop())
  function prop(layoutRoot, n, key) {
    return L.get(n, key) || L.get(L.get(L.get(layoutRoot, 'styles'), L.str(L.get(n, 'style'), '')), key);
  }

  // ---------------------------------------------------------------- picking and moving
  // the widget under (x, y): the smallest visible one, the deepest on a tie;
  // -1 if none
  function hitTest(widgets, x, y) {
    let best = -1, area = Infinity;
    widgets.forEach((w, i) => {
      if (!w.visible || !w.box) return;
      const b = w.box;
      if (x < b.x || y < b.y || x >= b.x + Math.max(b.w, 1) || y >= b.y + Math.max(b.h, 1)) return;
      const a = Math.max(b.w, 1) * Math.max(b.h, 1);
      if (a < area || (a === area && w.depth >= widgets[best].depth)) { best = i; area = a; }
    });
    return best;
  }

  // what dragging sets: the scope and the soft keys place themselves (only y)
  function movable(w) {
    return { x: w.type !== 'scope' && w.type !== 'softkeys', y: true };
  }
  // what the resize handle sets
  function resizable(w) {
    switch (w.type) {
      case 'panel': case 'chip': return { w: true, h: true };
      case 'label': case 'meter': return { w: true, h: false };
      case 'scope': return { w: false, h: true };
      default: return { w: false, h: false };
    }
  }
  const numOf = (n, k, d) => L.int(L.get(n, k), d);

  // the widget's own numbers at the start of a drag
  function grab(w) {
    const n = w.node;
    return {
      x: numOf(n, 'x', 0), y: numOf(n, 'y', w.type === 'softkeys' ? 241 : 0),
      w: w.box.w, h: w.box.h,
    };
  }
  function moveTo(w, start, dx, dy) {
    const m = movable(w);
    if (m.x) L.set(w.node, 'x', start.x + Math.round(dx));
    if (m.y) L.set(w.node, 'y', start.y + Math.round(dy));
  }
  function resizeTo(w, start, dw, dh) {
    const r = resizable(w);
    if (r.w) L.set(w.node, 'w', Math.max(1, start.w + Math.round(dw)));
    if (r.h) L.set(w.node, 'h', Math.max(1, start.h + Math.round(dh)));
  }

  // new widgets the editor offers, placed where they are easy to see
  const NEW_WIDGET = {
    label: '{ "type": "label", "x": 200, "y": 120, "text": "Label", "font": "semi_14", "color": "fg" }',
    chip: '{ "type": "chip", "x": 200, "y": 120, "w": 70, "h": 26, "look": "key", "text": "KEY", "tap": "func" }',
    panel: '{ "type": "panel", "x": 180, "y": 110, "w": 120, "h": 50, "bg": "panel", "border": "edge", "radius": 6 }',
    smeter: '{ "type": "smeter", "x": 340, "y": 60, "bind": "smeter" }',
    meter: '{ "type": "meter", "x": 20, "y": 110, "w": 200, "bind": "meter" }',
  };
  function addWidget(layoutRoot, type) {
    const main = L.get(layoutRoot, 'main');
    const p = L.parseJsonc(NEW_WIDGET[type]);
    main.children.push(p.root);
    return p.root;
  }
  // a widget out of its list (the main list or a panel's children)
  function removeWidget(layoutRoot, target) {
    const walk = (list) => {
      if (!list || list.type !== L.T.ARRAY) return false;
      const i = list.children.indexOf(target);
      if (i >= 0) { list.children.splice(i, 1); return true; }
      return list.children.some((c) => walk(L.get(c, 'children')));
    };
    return walk(L.get(layoutRoot, 'main'));
  }
  // a member set to a string (or removed with null)
  function setStr(n, key, v) {
    const i = n.children.findIndex((m) => m.key === key);
    if (v == null) { if (i >= 0) n.children.splice(i, 1); return; }
    const sb = new TextEncoder().encode(v);
    const m = { type: L.T.STRING, line: n.line, number: 0, sb, str: v, kb: new TextEncoder().encode(key), key, children: [] };
    if (i >= 0) n.children[i] = m; else n.children.push(m);
  }

  // a theme's NAME from a file name ("sunset.thm" -> "SUNSET"), or ''
  function nameFromFile(f) {
    const base = String(f).replace(/^.*[\\/]/, '').replace(/\.[^.]*$/, '').toUpperCase();
    return Th.nameOk(base) ? base : '';
  }

  // ---------------------------------------------------------------- drawing
  // Our own drawings of each widget. ctx: a canvas 2D context (or a test's
  // stand-in with the same methods).
  const FONT_CSS = {
    semi_12: '600 12px system-ui, sans-serif', semi_14: '600 14px system-ui, sans-serif',
    bold_16: '700 16px system-ui, sans-serif', bold_18: '700 18px system-ui, sans-serif',
    bold_28: '700 28px system-ui, sans-serif', freq_36: '600 36px system-ui, sans-serif',
  };

  function rrect(ctx, x, y, w, h, r) {
    r = Math.max(0, Math.min(r, w / 2, h / 2));
    ctx.beginPath();
    ctx.moveTo(x + r, y);
    ctx.arcTo(x + w, y, x + w, y + h, r);
    ctx.arcTo(x + w, y + h, x, y + h, r);
    ctx.arcTo(x, y + h, x, y, r);
    ctx.arcTo(x, y, x + w, y, r);
    ctx.closePath();
  }
  function vgrad(ctx, y, h, top, bottom) {
    const g = ctx.createLinearGradient(0, y, 0, y + h);
    g.addColorStop(0, css(top));
    g.addColorStop(1, css(bottom));
    return g;
  }
  // a tile in one of the four looks (theme.c ui_tile_style): raised or flat
  function tile(ctx, t, look, x, y, w, h) {
    const first = { normal: R.tile_top, on: R.tile_on_top, adj: R.tile_adj_top, off: R.tile_off_top }[look];
    const c = t.c.slice(first, first + 5);  // top, bottom, light, edge, pressed
    const flat = t.shape === 1;
    rrect(ctx, x + 0.5, y + 0.5, w - 1, h - 1, t.radius);
    ctx.fillStyle = flat ? css(c[0]) : vgrad(ctx, y, h, c[0], c[1]);
    ctx.fill();
    ctx.strokeStyle = css(c[3]);
    ctx.lineWidth = 1;
    ctx.stroke();
    if (!flat) {
      ctx.strokeStyle = css(c[2]);
      ctx.beginPath();
      ctx.moveTo(x + Math.max(t.radius, 2), y + 1.5);
      ctx.lineTo(x + w - Math.max(t.radius, 2), y + 1.5);
      ctx.stroke();
    }
  }
  function text(ctx, s, x, y, font, colour, align, maxW) {
    ctx.font = FONT_CSS[font] || FONT_CSS.semi_14;
    ctx.fillStyle = css(colour);
    ctx.textBaseline = 'top';
    ctx.textAlign = align || 'left';
    if (maxW && ctx.measureText(s).width > maxW) {
      while (s.length > 1 && ctx.measureText(s + '\u2026').width > maxW) s = s.slice(0, -1);
      s += '\u2026';
    }
    ctx.fillText(s, x, y);
  }

  // the status bar's icons, in two sets of our own drawing
  function icons(ctx, set, x, y, colour) {
    const solid = set === 'solid';
    ctx.strokeStyle = ctx.fillStyle = css(colour);
    ctx.lineWidth = 1.5;
    // GPS: a pin
    ctx.beginPath();
    ctx.arc(x + 6, y + 6, 4, Math.PI, 0);
    ctx.lineTo(x + 6, y + 15);
    ctx.closePath();
    solid ? ctx.fill() : ctx.stroke();
    // Wi-Fi: three arcs over a dot
    x += 18;
    for (let i = 1; i <= 3; i++) {
      ctx.beginPath();
      ctx.arc(x + 7, y + 14, i * 4, 1.25 * Math.PI, 1.75 * Math.PI);
      ctx.stroke();
    }
    ctx.beginPath();
    ctx.arc(x + 7, y + 13, 1.5, 0, 2 * Math.PI);
    ctx.fill();
    // the card: a box with a cut corner
    x += 20;
    ctx.beginPath();
    ctx.moveTo(x + 2, y + 2);
    ctx.lineTo(x + 9, y + 2);
    ctx.lineTo(x + 12, y + 5);
    ctx.lineTo(x + 12, y + 15);
    ctx.lineTo(x + 2, y + 15);
    ctx.closePath();
    solid ? ctx.fill() : ctx.stroke();
    // the battery
    x += 18;
    ctx.strokeRect(x + 0.5, y + 4.5, 16, 8);
    ctx.fillRect(x + 17, y + 7, 2, 3);
    ctx.fillRect(x + 2, y + 6, solid ? 13 : 9, 5);
  }

  // made-up signals for the scope and waterfall (fixed, so the preview is steady)
  function noise(i) {
    let x = (i * 2654435761) >>> 0;
    x ^= x >>> 13;
    x = Math.imul(x, 1274126177) >>> 0;
    return (x >>> 8) / 16777216;
  }
  const SIGNALS = [[60, 6, 0.75], [140, 3, 0.5], [210, 2, 0.95], [300, 4, 0.6], [372, 8, 0.4], [420, 2, 0.55]];
  function level(x, row) {
    let v = 0.12 + 0.12 * noise(x * 977 + row * 31);
    for (const [c, wd, a] of SIGNALS) {
      const on = row < 0 || ((row + c) % 23) < 15;
      if (on) v = Math.max(v, a * Math.exp(-((x - c) * (x - c)) / (2 * wd * wd)));
    }
    return Math.min(1, v);
  }

  function drawScope(ctx, t, b) {
    ctx.fillStyle = css(t.c[R.scope_bg]);
    ctx.fillRect(b.x, b.y, b.w, b.h);
    const sh = Math.round(b.h * 0.45), top = b.y + 12;
    // the header line: span and mode (our own wording)
    text(ctx, '\u00b125k', b.x + 4, b.y, 'semi_12', t.c[R.text_dim]);
    text(ctx, 'CENTER', b.x + b.w - 4, b.y, 'semi_12', t.c[R.text_dim], 'right');
    ctx.strokeStyle = css(t.c[R.scope_grid]);
    ctx.lineWidth = 1;
    for (let i = 1; i < 10; i++) {
      const gx = b.x + Math.round(i * b.w / 10) + 0.5;
      ctx.beginPath(); ctx.moveTo(gx, top); ctx.lineTo(gx, top + sh); ctx.stroke();
    }
    for (let i = 1; i < 4; i++) {
      const gy = top + Math.round(i * sh / 4) + 0.5;
      ctx.beginPath(); ctx.moveTo(b.x, gy); ctx.lineTo(b.x + b.w, gy); ctx.stroke();
    }
    // the sweep, its top pixel and the peak hold
    for (let x = 0; x < b.w; x++) {
      const v = level(x, -1), hgt = Math.round(v * (sh - 2));
      ctx.fillStyle = css(t.c[R.scope_trace]);
      ctx.fillRect(b.x + x, top + sh - hgt, 1, hgt);
      ctx.fillStyle = css(t.c[R.scope_trace_top]);
      ctx.fillRect(b.x + x, top + sh - hgt, 1, 1);
      if (x % 3 === 0) {
        ctx.fillStyle = css(t.c[R.scope_peak]);
        ctx.fillRect(b.x + x, top + sh - Math.min(sh - 1, hgt + 3), 1, 1);
      }
    }
    ctx.strokeStyle = css(t.c[R.scope_frame]);
    ctx.strokeRect(b.x + 0.5, top + 0.5, b.w - 1, sh - 1);
    // the waterfall
    const wy = top + sh + 1, wh = b.y + b.h - wy;
    for (let row = 0; row < wh; row++) {
      for (let x = 0; x < b.w; x += 2) {
        ctx.fillStyle = css(Th.wfColour(t.wf, Math.round(level(x, row) * 255)));
        ctx.fillRect(b.x + x, wy + row, 2, 1);
      }
    }
    // the tuning marker (THEMES.md: tx is also the tuning marker)
    ctx.fillStyle = css(t.c[R.tx]);
    ctx.fillRect(b.x + Math.round(b.w / 2), top, 1, b.h - 12);
  }

  function drawFreq(ctx, t, b) {
    // "007.074.00": three MHz digits (leading zeros dim), kHz, 100 and 10 Hz small
    ctx.font = '600 56px system-ui, sans-serif';
    ctx.textBaseline = 'top';
    ctx.textAlign = 'left';
    const y = b.y + 8;
    let x = b.x;
    const part = (s, col, font) => {
      ctx.font = font;
      ctx.fillStyle = css(col);
      ctx.fillText(s, x, y + (font.includes('56') ? 0 : 20));
      x += ctx.measureText(s).width;
    };
    const big = '600 56px system-ui, sans-serif', small = '600 34px system-ui, sans-serif';
    part('00', t.c[R.text_off], big);
    part('7.074', t.c[R.text], big);
    part('.00', t.c[R.adjust], small);
    // the step mark over the 1 kHz digit
    ctx.fillStyle = css(t.c[R.text]);
    const mx = b.x + Math.round(b.w * 0.58);
    ctx.beginPath(); ctx.moveTo(mx, b.y); ctx.lineTo(mx + 9, b.y); ctx.lineTo(mx + 4.5, b.y + 5); ctx.closePath(); ctx.fill();
  }

  function drawMeter(ctx, t, b, compact, tx) {
    const segs = 30, lit = tx ? 8 : 19;
    const by = compact ? b.y + 8 : b.y + 14, bh = compact ? 8 : 10, bx = b.x + (compact ? 40 : 14), bw = b.w - (compact ? 44 : 18);
    text(ctx, compact ? 'S/SWR' : (tx ? 'Po' : 'S'), b.x + 1, by - 1, 'semi_12', t.c[R.text_dim]);
    if (!compact) {
      ['1', '3', '5', '7', '9', '+20', '+40'].forEach((s, i) => text(ctx, s, bx + Math.round(i * bw / 6.6), b.y, 'semi_12', i > 4 ? t.c[R.tx] : t.c[R.text_dim]));
    }
    for (let i = 0; i < segs; i++) {
      ctx.fillStyle = css(i < lit ? t.c[R.meter] : t.c[R.meter_off]);
      ctx.fillRect(bx + Math.round(i * bw / segs), by, Math.max(1, Math.round(bw / segs) - 1), bh);
    }
    if (!compact) {
      ['Po', 'SWR', 'ALC', 'COMP', 'VD', 'ID'].forEach((s, i) => text(ctx, s, bx + Math.round(i * bw / 6), by + bh + 2, 'semi_12', i === 0 ? t.c[R.accent] : t.c[R.text_dim]));
    }
  }

  function drawSmeter(ctx, t, b) {
    const cx = b.x + b.w / 2, cy = b.y + b.h - 6, r = Math.min(b.w / 2 - 6, b.h - 14);
    ctx.lineWidth = 4;
    ctx.strokeStyle = css(t.c[R.meter_off]);
    ctx.beginPath(); ctx.arc(cx, cy, r, 1.15 * Math.PI, 1.85 * Math.PI); ctx.stroke();
    ctx.strokeStyle = css(t.c[R.meter]);
    ctx.beginPath(); ctx.arc(cx, cy, r, 1.15 * Math.PI, 1.6 * Math.PI); ctx.stroke();
    ctx.strokeStyle = css(t.c[R.tx]);
    ctx.beginPath(); ctx.arc(cx, cy, r, 1.66 * Math.PI, 1.85 * Math.PI); ctx.stroke();
    ctx.lineWidth = 2;
    ctx.strokeStyle = css(t.c[R.text]);
    const a = 1.6 * Math.PI;
    ctx.beginPath(); ctx.moveTo(cx, cy); ctx.lineTo(cx + Math.cos(a) * (r + 4), cy + Math.sin(a) * (r + 4)); ctx.stroke();
    ctx.lineWidth = 1;
    text(ctx, 'S9', cx, cy - 22, 'semi_12', t.c[R.text], 'center');
  }

  function drawChip(ctx, layoutRoot, t, w) {
    const n = w.node, b = w.box;
    const look = L.str(L.get(n, 'look'), 'on');
    const font = L.str(prop(layoutRoot, n, 'font'), 'semi_12');
    const rad = prop(layoutRoot, n, 'radius') ? L.int(prop(layoutRoot, n, 'radius'), 4) : 4;
    let tc;
    if (look === 'key' || look === 'key_on') {
      tile(ctx, t, look === 'key_on' ? 'on' : 'normal', b.x, b.y, b.w, b.h);
      tc = t.c[R.text];
    } else {
      const looks = {   // chip.c: text, fill, edge
        off: [R.text_off, null, R.edge_off], on: [R.text, null, R.edge], cyan: [R.background, R.accent, null],
        green: [R.background, R.good, null], outline: [R.accent, null, R.accent], grey: [R.background, R.text_dim, null],
      }[look] || [R.text, null, R.edge];
      rrect(ctx, b.x + 0.5, b.y + 0.5, b.w - 1, b.h - 1, rad);
      if (looks[1] != null) { ctx.fillStyle = css(t.c[looks[1]]); ctx.fill(); }
      if (looks[2] != null) { ctx.strokeStyle = css(t.c[looks[2]]); ctx.lineWidth = 1; ctx.stroke(); }
      tc = t.c[looks[0]];
    }
    const fm = L.FONT_METRICS[font] || L.FONT_METRICS.semi_12;
    text(ctx, w.text || '', b.x + b.w / 2, b.y + Math.round((b.h - fm[1]) / 2) + 1, font, tc, 'center', b.w - 4);
  }

  function drawSoftkeys(ctx, t, w, tx) {
    for (const k of w.keys) {
      tile(ctx, t, tx ? 'off' : 'normal', k.x + 1, w.box.y, k.w - 2, w.box.h);
      const two = w.valuesShown && k.value;
      text(ctx, k.name, k.x + k.w / 2, w.box.y + (two ? 2 : 7), 'semi_12', tx ? t.c[R.text_off] : t.c[R.text], 'center', k.w - 4);
      if (two) text(ctx, k.value, k.x + k.w / 2, w.box.y + 15, 'semi_12', tx ? t.c[R.text_off] : t.c[R.adjust], 'center', k.w - 4);
    }
  }

  // the whole screen: @res a checkLayout result (boxes for @preview's state)
  function render(ctx, st) {
    const t = st.theme, res = st.res, pv = st.preview || {};
    const root2 = res && res.root;
    const bgTop = root2 && L.get(root2, 'background') ? resolveColour(root2, t, L.get(L.get(root2, 'background'), 'top'), t.c[R.background_top]) : t.c[R.background_top];
    const bgBot = root2 && L.get(root2, 'background') ? resolveColour(root2, t, L.get(L.get(root2, 'background'), 'bottom'), t.c[R.background]) : t.c[R.background];
    ctx.fillStyle = vgrad(ctx, 0, H, bgTop, bgBot);
    ctx.fillRect(0, 0, W, H);
    if (!res || !res.ok) {
      text(ctx, 'The radio would not use this layout:', 12, 100, 'bold_16', t.c[R.adjust]);
      text(ctx, (res && res.error) || 'no layout', 12, 126, 'semi_14', t.c[R.text], 'left', W - 24);
      return;
    }
    L.layoutBoxes(res, pv);
    for (const w of res.widgets) {
      if (!w.visible) continue;
      const n = w.node, b = w.box;
      ctx.save();
      switch (w.type) {
        case 'panel': {
          if (L.str(prop(root2, n, 'bg'), '') === 'none') break;
          const fill = resolveColour(root2, t, prop(root2, n, 'bg'), t.c[R.panel]);
          const topc = resolveColour(root2, t, prop(root2, n, 'bg_top'), fill);
          const border = prop(root2, n, 'border');
          const bw = L.int(prop(root2, n, 'border_width'), border ? 1 : 0);
          rrect(ctx, b.x, b.y, b.w, b.h, L.int(prop(root2, n, 'radius'), 0));
          ctx.fillStyle = vgrad(ctx, b.y, b.h, topc, fill);
          ctx.fill();
          if (bw > 0) {
            ctx.lineWidth = bw;
            ctx.strokeStyle = css(resolveColour(root2, t, border, fill));
            ctx.stroke();
          }
          break;
        }
        case 'label': {
          const font = L.str(prop(root2, n, 'font'), 'semi_14');
          const col = resolveColour(root2, t, prop(root2, n, 'color'), t.c[R.text]);
          // its width is an estimate: against the right edge, drawn from there
          if (!L.get(n, 'w') && /right/.test(L.str(L.get(n, 'align'), ''))) text(ctx, w.text || '', b.x + b.w, b.y, font, col, 'right', 0);
          else text(ctx, w.text || '', b.x, b.y, font, col, 'left', L.get(n, 'w') ? b.w : 0);
          break;
        }
        case 'chip': if (w.text) drawChip(ctx, root2, t, w); break;
        case 'freq': drawFreq(ctx, t, b); break;
        case 'smeter': drawSmeter(ctx, t, b); break;
        case 'meter': if (L.int(L.get(n, 'needle'), 0)) drawSmeter(ctx, t, b); else drawMeter(ctx, t, b, !!L.int(L.get(n, 'compact'), 0), pv.tx); break;
        case 'status_bar':
          text(ctx, '13.8V', b.x + 4, b.y + 3, 'semi_14', t.c[R.text]);
          icons(ctx, st.icons || 'line', b.x + 150, b.y + 3, t.c[R.text_dim]);
          if (pv.tx) {
            rrect(ctx, b.x + 260, b.y + 2, 34, 18, 3);
            ctx.fillStyle = css(t.c[R.tx]);
            ctx.fill();
            text(ctx, 'TX', b.x + 277, b.y + 3, 'bold_16', t.c[R.background], 'center');
          }
          text(ctx, '14:05', b.x + b.w - 4, b.y + 3, 'semi_14', t.c[R.text], 'right');
          break;
        case 'scope': drawScope(ctx, t, b); break;
        case 'softkeys': drawSoftkeys(ctx, t, w, pv.tx); break;
        default: break;
      }
      ctx.restore();
    }
    // the editor's marks (not the radio's): outlines and the picked widget
    if (pv.outlines) {
      ctx.lineWidth = 1;
      ctx.setLineDash([2, 2]);
      for (const w of res.widgets) {
        if (!w.visible) continue;
        ctx.strokeStyle = w.estimated ? 'rgba(255,0,255,0.45)' : 'rgba(0,255,255,0.45)';
        ctx.strokeRect(w.box.x + 0.5, w.box.y + 0.5, Math.max(w.box.w - 1, 1), Math.max(w.box.h - 1, 1));
      }
      ctx.setLineDash([]);
    }
    const sel = res.widgets[st.selected];
    if (sel) {
      const b = sel.box;
      ctx.lineWidth = 1;
      ctx.strokeStyle = '#FF00FF';
      ctx.setLineDash([4, 2]);
      ctx.strokeRect(b.x + 0.5, b.y + 0.5, Math.max(b.w - 1, 1), Math.max(b.h - 1, 1));
      ctx.setLineDash([]);
      const r = resizable(sel);
      if (r.w || r.h) {
        ctx.fillStyle = '#FF00FF';
        ctx.fillRect(b.x + b.w - 4, b.y + b.h - 4, 6, 6);
      }
    }
  }

  const api = {
    DEFAULT_LAYOUT, resolveColour, prop, hitTest, movable, resizable, grab, moveTo, resizeTo,
    NEW_WIDGET, addWidget, removeWidget, setStr, nameFromFile, render, level,
  };
  if (node) { module.exports = api; return; }
  root.sbxEditor = api;

  // ================================================================ the page
  const $ = (id) => document.getElementById(id);
  const S = {
    theme: Th.classic(), themeName: 'USER', themeTitle: '',
    layoutText: DEFAULT_LAYOUT, res: null, layoutName: 'built-in',
    preview: { tx: false, expd: false, needle: false, outlines: false },
    selected: -1, zoom: 2, icons: 'line',
    undo: [], redo: [],
    pack: { name: 'My theme', version: '1.0', author: 'N0CALL', licence: 'CC-BY-4.0', theme: true, layout: true },
    loadNote: { thm: '', layout: '' },
  };

  function snapshot() { return JSON.stringify({ t: S.theme, l: S.layoutText, n: S.themeName }); }
  function remember() {
    S.undo.push(snapshot());
    if (S.undo.length > 200) S.undo.shift();
    S.redo = [];
  }
  function restore(snap) {
    const o = JSON.parse(snap);
    S.theme = o.t; S.layoutText = o.l; S.themeName = o.n;
    relayout(S.layoutText);
    refreshAll();
  }

  // the layout text read again (as the radio would), the picked widget kept by place in the list
  function relayout(textIn) {
    S.layoutText = textIn;
    S.res = L.checkLayout(textIn, { state: S.preview });
    if (S.res.ok) L.layoutBoxes(S.res, S.preview);
    if (!S.res.ok || S.selected >= S.res.widgets.length) S.selected = -1;
  }
  // after an edit to the tree: write it out and read it back
  function commitTree() {
    relayout(L.writeJsonc(S.res.root, S.pack.name));
  }

  // ---------------------------------------------------------------- drawing the canvas
  function draw() {
    const cv = $('screen'), ctx = cv.getContext('2d');
    render(ctx, { theme: S.theme, res: S.res, preview: S.preview, selected: S.selected, icons: S.icons });
    cv.style.width = W * S.zoom + 'px';
    cv.style.height = H * S.zoom + 'px';
    const w = S.res && S.res.ok ? S.res.widgets[S.selected] : null;
    $('selinfo').textContent = w
      ? `${w.type}${L.str(L.get(w.node, 'id'), '') ? ' #' + L.str(L.get(w.node, 'id'), '') : ''}${L.str(L.get(w.node, 'bind'), '') ? ' (' + L.str(L.get(w.node, 'bind'), '') + ')' : ''}: ` +
        `${w.box.x}, ${w.box.y}, ${w.box.w} x ${w.box.h}${w.estimated ? ' (size estimated)' : ''}`
      : 'Click a widget to pick it; drag to move, the corner square to resize, arrow keys to nudge (Shift: 8 px).';
  }

  // ---------------------------------------------------------------- colours panel
  const GROUPS = [
    ['Screen', ['background', 'background_top', 'panel', 'panel_top', 'popup', 'popup_top', 'edge', 'edge_off']],
    ['Text', ['text', 'text_dim', 'text_off']],
    ['Meaning', ['tx', 'accent', 'adjust', 'good', 'data']],
    ['Keys and lists', ['key', 'key_top', 'select', 'unselect', 'pressed']],
    ['Tiles', Th.ROLE_NAMES.filter((n) => n.startsWith('tile_'))],
    ['Meters and scope', ['meter', 'meter_off', 'scope_bg', 'scope_frame', 'scope_grid', 'scope_trace', 'scope_trace_top', 'scope_peak']],
  ];
  function buildColours() {
    const box = $('roles');
    box.textContent = '';
    for (const [title, roles] of GROUPS) {
      const h = document.createElement('h4');
      h.textContent = title;
      box.appendChild(h);
      for (const role of roles) {
        const row = document.createElement('label');
        row.className = 'role';
        row.dataset.role = role;
        const pick = document.createElement('input');
        pick.type = 'color';
        pick.id = 'c_' + role;
        const hex = document.createElement('input');
        hex.type = 'text';
        hex.maxLength = 7;
        hex.id = 'h_' + role;
        hex.spellcheck = false;
        const name = document.createElement('span');
        name.textContent = role;
        row.append(pick, hex, name);
        box.appendChild(row);
        let pending = false;
        pick.addEventListener('input', () => {
          if (!pending) { remember(); pending = true; }
          S.theme.c[R[role]] = parseInt(pick.value.slice(1), 16);
          refreshTheme();
        });
        pick.addEventListener('change', () => { pending = false; });
        hex.addEventListener('change', () => {
          const m = /^#?([0-9A-Fa-f]{6})$/.exec(hex.value.trim());
          if (!m) { hex.value = '#' + Th.hex6(S.theme.c[R[role]]); return; }
          remember();
          S.theme.c[R[role]] = parseInt(m[1], 16);
          refreshTheme();
        });
      }
    }
  }
  function refreshTheme() {
    for (const role of Th.ROLE_NAMES) {
      const v = '#' + Th.hex6(S.theme.c[R[role]]);
      if ($('c_' + role)) { $('c_' + role).value = v.toLowerCase(); $('h_' + role).value = v; }
    }
    $('wf').value = String(S.theme.wf);
    $('radius').value = String(S.theme.radius);
    $('shape').value = String(S.theme.shape);
    $('liststyle').value = String(S.theme.list);
    $('thmname').value = S.themeName;
    // contrast: the radio's rules
    const rep = Th.contrastReport(S.theme);
    const fails = rep.rows.filter((x) => !x.ok);
    const ratio = (v) => (v / 100).toFixed(2) + ' : 1';
    $('contrast').className = rep.saveable ? 'ok' : 'bad';
    $('contrast').textContent = '';
    const line = (s, cls) => { const d = document.createElement('div'); d.textContent = s; if (cls) d.className = cls; $('contrast').appendChild(d); };
    line(`Text: lowest ${ratio(rep.lowestText)} (needs 4.5)  ·  Transmit: lowest ${ratio(rep.lowestTx)} (needs 4.5)  ·  ` +
         `transmit and text ${rep.apart} apart (needs 96)`);
    for (const f of fails) line(`${f.fg} on ${f.bg}: ${ratio(f.ratio)}, under 4.5 : 1`, 'warn');
    if (!rep.apartOk) line('tx is too close to text: transmit must never look like ordinary text', 'warn');
    if (!rep.saveable) {
      line(`The radio would mend this theme (${rep.fixed & Th.FIX_TEXT ? 'text and backgrounds' : ''}${rep.fixed === 3 ? ', ' : ''}` +
           `${rep.fixed & Th.FIX_TX ? 'the transmit red' : ''} back to Classic's), so the editor will not save it, as the radio's own editor will not.`, 'warn');
    }
    document.querySelectorAll('#roles .role').forEach((row) => {
      const role = row.dataset.role;
      row.classList.toggle('failing', fails.some((f) => f.fg === role || f.bg === role) || (!rep.apartOk && (role === 'tx' || role === 'text')));
    });
    draw();
    refreshFiles();
  }

  // ---------------------------------------------------------------- layout panel
  function widgetLabel(w) {
    const n = w.node;
    const bits = [w.type];
    const id = L.str(L.get(n, 'id'), ''), bind = L.str(L.get(n, 'bind'), ''), tx = L.str(L.get(n, 'text'), '');
    if (id) bits.push('#' + id);
    if (bind) bits.push('(' + bind + ')');
    else if (tx) bits.push('"' + tx + '"');
    return '\u00a0\u00a0'.repeat(w.depth) + bits.join(' ') + (w.visible ? '' : '  [hidden now]');
  }
  function refreshLayout() {
    const list = $('widgets');
    list.textContent = '';
    if (S.res && S.res.ok) {
      S.res.widgets.forEach((w, i) => {
        const o = document.createElement('option');
        o.value = String(i);
        o.textContent = `${widgetLabel(w)}  (line ${w.node.line})`;
        list.appendChild(o);
      });
      list.value = S.selected >= 0 ? String(S.selected) : '';
    }
    const w = S.res && S.res.ok ? S.res.widgets[S.selected] : null;
    $('props').hidden = !w;
    if (w) fillProps(w);
    $('layoutname').textContent = S.layoutName;
    draw();
    refreshFiles();
  }

  // the picked widget's properties, each from the firmware's lists
  const PROPS = {
    panel: ['x', 'y', 'w', 'h', 'align', 'bg', 'bg_top', 'border', 'radius', 'bind', 'tap'],
    label: ['x', 'y', 'w', 'align', 'text', 'font', 'color', 'bind', 'tap'],
    chip: ['x', 'y', 'w', 'h', 'align', 'text', 'font', 'look', 'radius', 'bind', 'tap'],
    freq: ['x', 'y', 'align'], smeter: ['x', 'y', 'align'], meter: ['x', 'y', 'w', 'align', 'compact', 'needle'],
    status_bar: ['x', 'y'], scope: ['y', 'h', 'expd_y'], softkeys: ['y', 'slots'],
  };
  const COLOUR_NAMES = Object.keys(L.THEME_COLOURS);
  function choices(key) {
    switch (key) {
      case 'align': return L.ALIGNS;
      case 'font': return L.FONTS;
      case 'look': return L.LOOKS;
      case 'bind': return L.BINDS;
      case 'tap': return L.ACTIONS;
      case 'color': case 'bg': case 'bg_top': case 'border': return COLOUR_NAMES;
      default: return null;
    }
  }
  function fillProps(w) {
    const box = $('propfields');
    box.textContent = '';
    for (const key of PROPS[w.type] || []) {
      const row = document.createElement('label');
      const name = document.createElement('span');
      name.textContent = key;
      row.appendChild(name);
      const cur = L.get(w.node, key);
      const opts = choices(key);
      let input;
      if (opts) {
        input = document.createElement('select');
        const none = document.createElement('option');
        none.value = '';
        none.textContent = key === 'bg' ? '(panel)' : '(none)';
        input.appendChild(none);
        const all = opts.slice();
        if (key === 'bg') all.unshift('none');
        const curS = L.str(cur, null);
        if (curS != null && !all.includes(curS)) all.unshift(curS);   // a file's own colour name or #hex
        for (const v of all) {
          const o = document.createElement('option');
          o.value = v;
          o.textContent = v;
          input.appendChild(o);
        }
        input.value = curS != null ? curS : '';
        input.addEventListener('change', () => {
          remember();
          setStr(w.node, key, input.value === '' ? null : input.value);
          commitTree();
          refreshLayout();
        });
      } else if (key === 'text') {
        input = document.createElement('input');
        input.type = 'text';
        input.value = L.str(cur, '');
        input.addEventListener('change', () => {
          remember();
          setStr(w.node, key, input.value === '' ? null : input.value);
          commitTree();
          refreshLayout();
        });
      } else {
        input = document.createElement('input');
        input.type = 'number';
        input.step = '1';
        input.value = cur ? String(L.int(cur, 0)) : '';
        input.placeholder = '(default)';
        input.addEventListener('change', () => {
          remember();
          if (input.value === '') {
            const i = w.node.children.findIndex((m) => m.key === key);
            if (i >= 0) w.node.children.splice(i, 1);
          } else L.set(w.node, key, parseInt(input.value, 10) || 0);
          commitTree();
          refreshLayout();
        });
      }
      row.appendChild(input);
      box.appendChild(row);
    }
  }

  // ---------------------------------------------------------------- canvas interaction
  function canvasPoint(e) {
    const r = $('screen').getBoundingClientRect();
    return { x: (e.clientX - r.left) * W / r.width, y: (e.clientY - r.top) * H / r.height };
  }
  function wireCanvas() {
    const cv = $('screen');
    let drag = null;
    cv.addEventListener('pointerdown', (e) => {
      if (!S.res || !S.res.ok) return;
      const p = canvasPoint(e);
      const sel = S.res.widgets[S.selected];
      let mode = 'move';
      if (sel) {
        const b = sel.box, r = resizable(sel);
        if ((r.w || r.h) && p.x >= b.x + b.w - 5 && p.x <= b.x + b.w + 3 && p.y >= b.y + b.h - 5 && p.y <= b.y + b.h + 3) mode = 'size';
      }
      if (mode === 'move') S.selected = hitTest(S.res.widgets, p.x, p.y);
      const w = S.res.widgets[S.selected];
      if (!w) { refreshLayout(); return; }
      remember();
      drag = { mode, p0: p, start: grab(w), idx: S.selected, moved: false };
      cv.setPointerCapture(e.pointerId);
      refreshLayout();
    });
    cv.addEventListener('pointermove', (e) => {
      if (!drag) return;
      const p = canvasPoint(e), w = S.res.widgets[drag.idx];
      if (!w) return;
      const dx = Math.round(p.x - drag.p0.x), dy = Math.round(p.y - drag.p0.y);
      if (!dx && !dy && !drag.moved) return;
      drag.moved = true;
      if (drag.mode === 'size') resizeTo(w, drag.start, dx, dy); else moveTo(w, drag.start, dx, dy);
      commitTree();
      S.selected = drag.idx;
      draw();
    });
    const end = () => {
      if (!drag) return;
      if (!drag.moved) S.undo.pop();   // a click, not an edit
      drag = null;
      refreshLayout();
    };
    cv.addEventListener('pointerup', end);
    cv.addEventListener('pointercancel', end);
    cv.addEventListener('keydown', (e) => {
      const w = S.res && S.res.ok ? S.res.widgets[S.selected] : null;
      if (!w) return;
      const step = e.shiftKey ? 8 : 1;
      const d = { ArrowLeft: [-step, 0], ArrowRight: [step, 0], ArrowUp: [0, -step], ArrowDown: [0, step] }[e.key];
      if (d) {
        e.preventDefault();
        remember();
        moveTo(w, grab(w), d[0], d[1]);
        commitTree();
        refreshLayout();
      } else if (e.key === 'Delete') {
        e.preventDefault();
        deletePicked();
      }
    });
  }
  function deletePicked() {
    const w = S.res && S.res.ok ? S.res.widgets[S.selected] : null;
    if (!w) return;
    remember();
    removeWidget(S.res.root, w.node);
    S.selected = -1;
    commitTree();
    refreshLayout();
  }

  // ---------------------------------------------------------------- files
  function download(name, text) {
    const blob = new Blob([text], { type: 'application/octet-stream' });
    const a = document.createElement('a');
    a.href = URL.createObjectURL(blob);
    a.download = name;
    document.body.appendChild(a);
    a.click();
    setTimeout(() => { URL.revokeObjectURL(a.href); a.remove(); }, 1000);
  }
  function readFile(input, cb) {
    const f = input.files && input.files[0];
    if (!f) return;
    const rd = new FileReader();
    rd.onload = () => { cb(f.name, new Uint8Array(rd.result)); input.value = ''; };
    rd.readAsArrayBuffer(f);
  }
  function loadThm(name, bytes) {
    const r = Th.parseThm(bytes);
    if (!r.ok) {
      S.loadNote.thm = `${name}: not a theme (empty, binary, over 4096 bytes or no role in it). The radio would keep Classic. Nothing loaded.`;
      refreshFiles();
      return;
    }
    remember();
    S.theme = r.raw;                    // the file's own colours, to mend here
    S.themeName = nameFromFile(name) || 'USER';
    const notes = [`${name}: ${r.set} settings read`];
    if (r.bad) notes.push(`${r.bad} bad line${r.bad > 1 ? 's' : ''}, first: line ${r.firstBad} (the radio skips them; saving here drops them)`);
    if (r.unknown) notes.push(`${r.unknown} unknown name${r.unknown > 1 ? 's' : ''} skipped`);
    if (r.fixed) notes.push(`the radio would mend its ${r.fixed & Th.FIX_TEXT ? 'text/backgrounds' : ''}${r.fixed === 3 ? ' and ' : ''}${r.fixed & Th.FIX_TX ? 'transmit red' : ''} to Classic's`);
    S.loadNote.thm = notes.join('; ') + '.';
    refreshTheme();
  }
  function loadLayout(name, bytes) {
    const res = L.checkLayout(bytes);
    if (!res.ok) {
      S.loadNote.layout = `${name}: the radio would say "LAYOUT.JSN: ${L.radioMessage(res.error)}; the layout shown stays". Nothing loaded.`;
      refreshFiles();
      return;
    }
    remember();
    S.layoutName = name;
    S.selected = -1;
    relayout(new TextDecoder().decode(bytes));
    S.loadNote.layout = `${name}: the radio would use it. (Saving writes it out again without its comments.)`;
    refreshLayout();
  }
  function loadPack(name, bytes) {
    const r = Pk.usePack(bytes, 4);
    if (r.error) {
      S.loadNote.pack = `${name}: ${Pk.WHY[r.error]}; the radio would not use this pack.`;
    } else {
      Object.assign(S.pack, { name: r.pack.name, version: r.pack.version, author: r.pack.author, licence: r.pack.licence });
      if (Pk.ICON_SETS.includes(r.extra.ICONS)) S.icons = r.extra.ICONS;
      S.loadNote.pack = `${name}: read.` + (r.extra.THEME ? ` It names ${r.extra.THEME}: load that file too.` : '');
    }
    refreshPack();
  }

  function refreshFiles() {
    if (!$('checks')) return;
    const out = $('checks');
    out.textContent = '';
    const add = (s, cls) => { const d = document.createElement('div'); d.textContent = s; if (cls) d.className = cls; out.appendChild(d); };
    const h = (s) => { const d = document.createElement('h4'); d.textContent = s; out.appendChild(d); };
    // the theme
    h(`Colours: ${S.themeName}.THM`);
    const rep = Th.contrastReport(S.theme);
    const nameOk = Th.nameOk(S.themeName);
    if (!nameOk) add('The name must be 1 to 8 of A-Z, 0-9, _ and - (the card\'s 8.3 names).', 'bad');
    if (!rep.saveable) add('Too little contrast: see Colours. Not saved until it passes.', 'bad');
    if (nameOk && rep.saveable) add(`Ready. Copy to the card as \\SHACKBOX\\THEMES\\${S.themeName}.THM; pick it in SET > Display > Theme.`, 'ok');
    $('savethm').disabled = !(nameOk && rep.saveable);
    if (S.loadNote.thm) add(S.loadNote.thm);
    // the layout
    h('Main screen: LAYOUT.JSN');
    if (!S.res || !S.res.ok) {
      add(`The radio would refuse it: ${S.res ? L.radioMessage(S.res.error) : 'no layout'}`, 'bad');
      $('savelayout').disabled = true;
    } else {
      const errs = S.res.rules.filter((x) => x.level === 'error'), warns = S.res.rules.filter((x) => x.level === 'warn');
      add(`The firmware's checks (layout.c): pass. ${S.res.widgets.length} widgets, ${S.res.bound} bound, ${new TextEncoder().encode(L.writeJsonc(S.res.root)).length} of ${L.MAX_TEXT} bytes.`, 'ok');
      for (const x of errs) add('Editor rule: ' + x.msg, 'bad');
      for (const x of warns) add('Warning: ' + x.msg, 'warn');
      $('savelayout').disabled = errs.length > 0;
      if (!errs.length) add('Copy to the card as \\SHACKBOX\\CONFIG\\LAYOUT.JSN (read at start; console: ui reload).', 'ok');
    }
    if (S.loadNote.layout) add(S.loadNote.layout);
  }

  function refreshPack() {
    $('p_name').value = S.pack.name;
    $('p_version').value = S.pack.version;
    $('p_author').value = S.pack.author;
    $('p_licence').value = S.pack.licence;
    $('p_theme').checked = S.pack.theme;
    $('p_layout').checked = S.pack.layout;
    document.querySelectorAll('input[name=icons]').forEach((r) => { r.checked = r.value === S.icons; });
    const m = { ...S.pack, theme: S.pack.theme ? S.themeName : '', layout: S.pack.layout, icons: S.icons };
    const probs = Pk.packProblems(m);
    const out = $('packcheck');
    out.textContent = '';
    if (probs.length) {
      probs.forEach((p) => { const d = document.createElement('div'); d.className = 'bad'; d.textContent = p; out.appendChild(d); });
      $('manifest').textContent = '';
      $('savepack').disabled = true;
    } else {
      $('manifest').textContent = Pk.writePack(m);
      $('savepack').disabled = false;
      const d = document.createElement('div');
      d.className = 'ok';
      d.textContent = 'The firmware\'s pack reader (fs/pack.c) takes it as a theme pack.';
      out.appendChild(d);
    }
    if (S.loadNote.pack) { const d = document.createElement('div'); d.textContent = S.loadNote.pack; out.appendChild(d); }
    // the icon sets, drawn
    for (const set of Pk.ICON_SETS) {
      const cv = $('icons_' + set);
      if (!cv) continue;
      const ctx = cv.getContext('2d');
      ctx.fillStyle = css(S.theme.c[R.background_top]);
      ctx.fillRect(0, 0, cv.width, cv.height);
      icons(ctx, set, 4, 3, S.theme.c[R.text_dim]);
    }
    draw();
  }

  function refreshAll() {
    refreshTheme();
    refreshLayout();
    refreshPack();
  }

  // ---------------------------------------------------------------- start
  function start() {
    buildColours();
    relayout(DEFAULT_LAYOUT);
    // tabs
    document.querySelectorAll('nav button').forEach((b) => b.addEventListener('click', () => {
      document.querySelectorAll('nav button').forEach((x) => x.classList.toggle('on', x === b));
      document.querySelectorAll('section.tab').forEach((s) => { s.hidden = s.id !== b.dataset.tab; });
    }));
    // preview state
    for (const k of ['tx', 'expd', 'needle', 'outlines']) {
      $('pv_' + k).addEventListener('change', () => { S.preview[k] = $('pv_' + k).checked; relayout(S.layoutText); refreshLayout(); });
    }
    $('zoom').addEventListener('change', () => { S.zoom = parseInt($('zoom').value, 10); draw(); });
    // colours
    $('start').addEventListener('change', () => {
      if (!$('start').value) return;
      remember();
      S.theme = Th.copy(Th.BUILT_IN[$('start').value]);
      $('start').value = '';
      refreshTheme();
    });
    const numSel = (id, key) => $(id).addEventListener('change', () => { remember(); S.theme[key] = parseInt($(id).value, 10); refreshTheme(); });
    numSel('wf', 'wf'); numSel('radius', 'radius'); numSel('shape', 'shape'); numSel('liststyle', 'list');
    $('thmname').addEventListener('input', () => {
      const v = $('thmname').value.toUpperCase();
      $('thmname').value = v;
      S.themeName = v;
      refreshFiles();
      refreshPack();
    });
    $('loadthm').addEventListener('change', () => readFile($('loadthm'), loadThm));
    $('savethm').addEventListener('click', () => download(`${S.themeName}.THM`, Th.writeThm(S.theme, S.themeName)));
    // layout
    $('loadlayout').addEventListener('change', () => readFile($('loadlayout'), loadLayout));
    $('builtin').addEventListener('click', () => {
      remember();
      S.layoutName = 'built-in';
      S.selected = -1;
      S.loadNote.layout = '';
      relayout(DEFAULT_LAYOUT);
      refreshLayout();
    });
    $('savelayout').addEventListener('click', () => download('LAYOUT.JSN', L.writeJsonc(S.res.root, S.pack.name)));
    $('widgets').addEventListener('change', () => { S.selected = parseInt($('widgets').value, 10); refreshLayout(); });
    $('addwidget').addEventListener('change', () => {
      const type = $('addwidget').value;
      $('addwidget').value = '';
      if (!type || !S.res || !S.res.ok) return;
      remember();
      addWidget(S.res.root, type);
      commitTree();
      S.selected = S.res.widgets.length - 1;
      refreshLayout();
    });
    $('delwidget').addEventListener('click', deletePicked);
    // pack
    for (const k of ['name', 'version', 'author', 'licence']) $('p_' + k).addEventListener('input', () => { S.pack[k] = $('p_' + k).value; refreshPack(); });
    $('p_theme').addEventListener('change', () => { S.pack.theme = $('p_theme').checked; refreshPack(); });
    $('p_layout').addEventListener('change', () => { S.pack.layout = $('p_layout').checked; refreshPack(); });
    document.querySelectorAll('input[name=icons]').forEach((r) => r.addEventListener('change', () => { S.icons = r.value; refreshPack(); }));
    $('loadpack').addEventListener('change', () => readFile($('loadpack'), loadPack));
    $('savepack').addEventListener('click', () => download('PACK.TXT', $('manifest').textContent));
    // undo
    $('undo').addEventListener('click', () => { if (S.undo.length) { S.redo.push(snapshot()); restore(S.undo.pop()); } });
    $('redo').addEventListener('click', () => { if (S.redo.length) { S.undo.push(snapshot()); restore(S.redo.pop()); } });
    document.addEventListener('keydown', (e) => {
      if ((e.ctrlKey || e.metaKey) && e.key === 'z') { e.preventDefault(); $(e.shiftKey ? 'redo' : 'undo').click(); }
    });
    wireCanvas();
    refreshAll();
  }
  if (document.readyState === 'loading') document.addEventListener('DOMContentLoaded', start); else start();
})(typeof self !== 'undefined' ? self : this);
