// node web/test/theme-editor.test.js [--write-default]
// The theme editor page's own parts (web/theme-editor.js), without a browser:
//  - its copy of the built-in layout is the firmware's main.jsonc;
//  - every id the script looks up is in the page, and the page loads only
//    files that are here (no network);
//  - colour names resolve as layout.c resolves them;
//  - picking, moving, resizing, adding and deleting widgets change the file
//    as expected, and the result still passes the firmware's checks;
//  - the preview draws every built-in theme, transmitting or not, scope
//    enlarged or not, on a stand-in canvas, inside the 480x272 screen.
// --write-default makes web/theme-editor-default.js again from the firmware.
'use strict';
const assert = require('assert');
const fs = require('fs');
const path = require('path');
const Th = require('../theme.js');
const L = require('../layout.js');
const E = require('../theme-editor.js');

const ROOT = path.join(__dirname, '..', '..');
const FW_MAIN = path.join(ROOT, 'firmware', 'src', 'ui', 'layout', 'main.jsonc');
let checks = 0;
const ok = (c, m) => { assert(c, m); checks++; };
const eq = (a, b, m) => { assert.deepStrictEqual(a, b, m); checks++; };
const lf = (s) => s.replace(/\r\n/g, '\n');

if (process.argv.includes('--write-default')) {
  const t = lf(fs.readFileSync(FW_MAIN, 'utf8'));
  const head = fs.readFileSync(path.join(ROOT, 'web', 'theme-editor-default.js'), 'utf8').split('  const text = ')[0];
  fs.writeFileSync(path.join(ROOT, 'web', 'theme-editor-default.js'), head + '  const text = ' + JSON.stringify(t) +
    ";\n  if (typeof module !== 'undefined' && module.exports) module.exports = text; else root.SBX_DEFAULT_LAYOUT = text;\n" +
    "})(typeof self !== 'undefined' ? self : this);\n");
  console.log('web/theme-editor-default.js written');
  process.exit(0);
}

// ---------------------------------------------------------------- the page's files
function pageFiles() {
  eq(E.DEFAULT_LAYOUT, lf(fs.readFileSync(FW_MAIN, 'utf8')),
     'web/theme-editor-default.js is the firmware main.jsonc (node web/test/theme-editor.test.js --write-default)');
  // what "bind" and "tap" may name: the radio's own lists (a name missing here: the page refuses the radio's screen)
  const ui = fs.readFileSync(path.join(ROOT, 'firmware', 'src', 'app', 'radio_ui.c'), 'utf8');
  const names = (re) => [...re.exec(ui)[1].matchAll(/"([^"]+)"/g)].map((m) => m[1]).sort();
  eq([...L.BINDS].sort(), names(/binds\[B_COUNT\] = \{([^}]*)\}/), 'web/layout.js BINDS is radio_ui.c\'s');
  eq([...L.ACTIONS].sort(), names(/actions\[A_COUNT\] = \{([^}]*)\}/), 'web/layout.js ACTIONS is radio_ui.c\'s');
  for (const b of L.BINDS) ok(Object.prototype.hasOwnProperty.call(L.SAMPLE, b), `a made-up value for ${b}`);
  eq(E.DEFAULT_LAYOUT, fs.readFileSync(path.join(__dirname, 'fixtures', 'MAIN.JSONC'), 'utf8'), 'the test fixture too');
  const html = fs.readFileSync(path.join(ROOT, 'web', 'theme-editor.html'), 'utf8');
  const js = fs.readFileSync(path.join(ROOT, 'web', 'theme-editor.js'), 'utf8');
  const ids = new Set([...html.matchAll(/\bid="([^"]+)"/g)].map((m) => m[1]));
  const used = new Set([...js.matchAll(/\$\('([a-z_]+)'\)/g)].map((m) => m[1]));
  for (const id of used) ok(ids.has(id), `#${id} used by the script, missing in the page`);
  for (const role of ['tx', 'text']) ok(js.includes(`'c_' + role`) && role, 'role inputs made by the script');
  ok(used.size > 30, `ids checked: ${used.size}`);
  // only local files, no addresses
  const srcs = [...html.matchAll(/(?:src|href)="([^"]+)"/g)].map((m) => m[1]);
  for (const s of srcs) ok(!/^[a-z]+:|^\/\//i.test(s) && fs.existsSync(path.join(ROOT, 'web', s)), `local file: ${s}`);
  ok(/connect-src 'none'/.test(html), 'the page may not connect anywhere');
  for (const f of ['theme.js', 'layout.js', 'pack.js', 'theme-editor-default.js', 'theme-editor.js']) {
    const t = fs.readFileSync(path.join(ROOT, 'web', f), 'utf8');
    ok(!/\bfetch\(|XMLHttpRequest|WebSocket|sendBeacon|localStorage|indexedDB|document\.cookie/.test(t), `${f}: no network or storage`);
  }
}

// ---------------------------------------------------------------- colours, picking, editing
function editing() {
  const t = Th.classic();
  const r = L.checkLayout('{ "colors": { "a": "b", "b": "#102030", "loop": "loop" }, "main": [ { "type": "freq" } ] }');
  ok(r.ok);
  eq(E.resolveColour(r.root, t, 'a', -1), 0x102030);
  eq(E.resolveColour(r.root, t, 'red', -1), t.c[Th.ROLE.tx], 'the theme names follow the theme');
  eq(E.resolveColour(r.root, t, 'fg', -1), t.c[Th.ROLE.text]);
  eq(E.resolveColour(r.root, t, '#A0b0C0', -1), 0xA0B0C0);
  eq(E.resolveColour(r.root, t, 'loop', -1), -1, 'a name naming itself gives up');
  eq(E.resolveColour(r.root, t, null, 7), 7);
  // every theme colour name layout.c knows is a .THM role
  for (const [k, role] of Object.entries(L.THEME_COLOURS)) ok(Th.ROLE[role] != null, k);

  const res = L.checkLayout(E.DEFAULT_LAYOUT);
  const chipAt = res.widgets.findIndex((w) => w.type === 'chip');
  eq(E.hitTest(res.widgets, 10, 30), chipAt, 'the MODE chip at its place');
  const sb = res.widgets.findIndex((w) => w.type === 'status_bar');
  eq(E.hitTest(res.widgets, 240, 5), sb, 'the status bar');
  eq(E.hitTest(res.widgets, -5, 5), -1, 'off the screen');
  const sk = res.widgets.findIndex((w) => w.type === 'softkeys');
  eq(E.hitTest(res.widgets, 470, 250), sk);
  // inside a panel: the smaller, deeper widget wins
  const meter = res.widgets.findIndex((w) => w.type === 'meter' && w.visible);
  eq(E.hitTest(res.widgets, 100, 120), meter);
  // a hidden panel is never picked (tx_row while receiving)
  ok(!res.widgets[E.hitTest(res.widgets, 400, 120)] || res.widgets[E.hitTest(res.widgets, 400, 120)].visible);

  // move the chip, resize it, read back through the firmware's checks
  let w = res.widgets[chipAt];
  const st = E.grab(w);
  E.moveTo(w, st, 17, -3);
  E.resizeTo(w, st, 10, 4);
  let back = L.checkLayout(L.writeJsonc(res.root));
  ok(back.ok, back.error);
  eq(back.widgets[chipAt].box, { x: 20, y: 21, w: 90, h: 32 });
  // the scope moves up and down only; its height resizes
  const sc = back.widgets.findIndex((x) => x.type === 'scope');
  w = back.widgets[sc];
  const s2 = E.grab(w);
  E.moveTo(w, s2, 50, -4);
  E.resizeTo(w, s2, 30, -10);
  back = L.checkLayout(L.writeJsonc(back.root));
  eq(back.widgets[sc].box, { x: 0, y: 140, w: 480, h: 85 });
  eq(E.movable({ type: 'softkeys' }), { x: false, y: true });
  eq(E.resizable({ type: 'freq' }), { w: false, h: false });
  // a widget dragged off the screen breaks the editor's rule
  w = back.widgets[chipAt];
  E.moveTo(w, E.grab(w), 450, 0);
  back = L.checkLayout(L.writeJsonc(back.root));
  ok(back.ok && back.rules.some((x) => x.level === 'error' && /off the screen/.test(x.msg)));

  // add each new widget: the firmware takes it, the editor's rules hold
  const base = L.checkLayout(E.DEFAULT_LAYOUT);
  for (const type of Object.keys(E.NEW_WIDGET)) {
    const n = E.addWidget(base.root, type);
    ok(n && L.str(L.get(n, 'type'), '') === type);
  }
  back = L.checkLayout(L.writeJsonc(base.root));
  ok(back.ok, back.error);
  eq(back.rules.filter((x) => x.level === 'error'), [], 'new widgets land on the screen');
  eq(back.widgets.length, res.widgets.length + 5);
  // delete one inside a panel, and one at the top
  const inner = back.widgets.find((x) => x.type === 'meter' && x.depth === 1);
  ok(E.removeWidget(back.root, inner.node));
  ok(E.removeWidget(back.root, back.widgets.find((x) => x.type === 'status_bar').node));
  ok(!E.removeWidget(back.root, { type: 5 }), 'not in the layout');
  const after = L.checkLayout(L.writeJsonc(back.root));
  ok(after.ok);
  eq(after.widgets.length, back.widgets.length - 2);
  // removing the mode chip breaks the "a way to change the mode" rule
  const noMode = L.checkLayout(E.DEFAULT_LAYOUT);
  E.removeWidget(noMode.root, noMode.widgets.find((x) => L.str(L.get(x.node, 'tap'), '') === 'mode').node);
  ok(L.checkLayout(L.writeJsonc(noMode.root)).rules.some((x) => x.level === 'error' && /mode/.test(x.msg)));
  // strings set and removed
  const one = L.checkLayout('{ "main": [ { "type": "label", "text": "a" } ] }');
  const lab = one.widgets[0].node;
  E.setStr(lab, 'text', 'b\u00b7c');
  E.setStr(lab, 'color', 'amber');
  E.setStr(lab, 'bind', 'nope');
  let two = L.checkLayout(L.writeJsonc(one.root));
  ok(/^line \d+: unknown bind "nope"$/.test(two.error), 'a bad value is still caught: ' + two.error);
  E.setStr(lab, 'bind', null);
  two = L.checkLayout(L.writeJsonc(one.root));
  ok(two.ok);
  eq(L.str(L.get(two.widgets[0].node, 'text'), ''), 'b\u00b7c');
  // names from files
  eq(E.nameFromFile('C:\\x\\sunset.thm'), 'SUNSET');
  eq(E.nameFromFile('my theme.THM'), '');
  eq(E.nameFromFile('TOOLONGNAME.THM'), '');
}

// ---------------------------------------------------------------- drawing
function fakeCtx() {
  const calls = { fillRect: [], fillText: [], other: 0 };
  const grad = { addColorStop() {} };
  const ctx = new Proxy({}, {
    get(o, k) {
      if (k in o) return o[k];
      if (k === 'fillRect') return (x, y, w, h) => calls.fillRect.push([x, y, w, h, o.fillStyle]);
      if (k === 'fillText') return (s, x, y) => calls.fillText.push([s, x, y]);
      if (k === 'measureText') return (s) => ({ width: String(s).length * 7 });
      if (k === 'createLinearGradient') return () => grad;
      return () => { calls.other++; };
    },
    set(o, k, v) { o[k] = v; return true; },
  });
  return { ctx, calls };
}

function drawing() {
  for (const name of Th.BUILT_IN_ORDER) {
    for (const pv of [{}, { tx: true }, { expd: true }, { tx: true, expd: true, outlines: true }]) {
      const res = L.checkLayout(E.DEFAULT_LAYOUT);
      const { ctx, calls } = fakeCtx();
      E.render(ctx, { theme: Th.BUILT_IN[name], res, preview: pv, selected: 3, icons: 'solid' });
      ok(calls.fillRect.length > 1000, `${name}: drawn (${calls.fillRect.length} rectangles)`);
      for (const [x, y, w, h] of calls.fillRect) {   // (one check for the lot)
        assert(x >= 0 && y >= 0 && x + w <= 480 && y + h <= 272, `${name} ${JSON.stringify(pv)}: inside the screen: ${x},${y} ${w}x${h}`);
      }
      checks++;
      const texts = calls.fillText.map((c) => c[0]);
      ok(texts.includes('VFO A') && texts.includes('AGC') && texts.includes('14:05'), 'labels, soft keys, status bar');
      eq(texts.includes('TX'), !!pv.tx, 'the TX tag only while transmitting');
      // the scope's waterfall in the theme's palette
      const wf = Th.wfColour(Th.BUILT_IN[name].wf, 255);
      ok(calls.fillRect.some((c) => c[4] === '#' + Th.hex6(Th.wfColour(Th.BUILT_IN[name].wf, 60))) || wf < 0,
         'the waterfall in the theme\'s palette');
    }
  }
  // a refused layout: the message drawn, nothing else
  const bad = L.checkLayout('{ "main": [ { "type": "lable" } ] }');
  const { ctx, calls } = fakeCtx();
  E.render(ctx, { theme: Th.classic(), res: bad, preview: {} });
  ok(calls.fillText.some((c) => /unknown type "lable"/.test(c[0])));
  // the made-up signals stay put (a steady preview)
  eq(E.level(60, -1), E.level(60, -1));
  ok(E.level(60, -1) > 0.7 && E.level(100, -1) < 0.3);
}

pageFiles();
editing();
drawing();
console.log(`theme-editor.test: ${checks} checks ok`);
