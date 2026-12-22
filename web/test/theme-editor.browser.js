// node web/test/theme-editor.browser.js [SCREENSHOT.png]
// The theme editor page in a real browser (headless Chrome or Edge, driven
// over the DevTools protocol with node's own WebSocket; no packages): opened
// from file://, a widget picked and dragged with the mouse, a colour changed
// until the page refuses to save, card files opened through the file
// inputs, and the saved downloads read back by the firmware's rules
// (web/theme.js, layout.js, pack.js). Needs node 22 or later and Chrome or
// Edge (CHROME=path to pick one); without a browser it says so and stops.
'use strict';
const assert = require('assert');
const fs = require('fs');
const os = require('os');
const path = require('path');
const { spawn } = require('child_process');
const Th = require('../theme.js');
const L = require('../layout.js');
const Pk = require('../pack.js');

const WEB = path.join(__dirname, '..');
const FIX = path.join(__dirname, 'fixtures');
const browsers = [process.env.CHROME,
  'C:/Program Files/Google/Chrome/Application/chrome.exe', 'C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe',
  '/usr/bin/google-chrome', '/usr/bin/chromium', '/usr/bin/chromium-browser',
  '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome'].filter(Boolean);
const exe = browsers.find((p) => fs.existsSync(p));
if (!exe || typeof WebSocket === 'undefined') {
  console.log('theme-editor.browser: no Chrome/Edge (or node without WebSocket): not run');
  process.exit(0);
}

let checks = 0, step = 'start';
const ok = (c, m) => { assert(c, m); checks++; step = m || step; };
const watchdog = setTimeout(() => { console.error(`theme-editor.browser: stuck after "${step}"`); process.exit(1); }, 90000);
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

async function main() {
  const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'sbx-theme-'));
  const dl = path.join(tmp, 'downloads');
  fs.mkdirSync(dl);
  const port = 9300 + Math.floor(Math.random() * 500);
  const url = 'file:///' + path.join(WEB, 'theme-editor.html').replace(/\\/g, '/').replace(/^\//, '');
  const proc = spawn(exe, ['--headless=new', '--disable-gpu', `--remote-debugging-port=${port}`, `--user-data-dir=${path.join(tmp, 'profile')}`,
    '--no-first-run', '--window-size=1500,1000', url], { stdio: 'ignore' });
  try {
    let page;
    for (let i = 0; i < 100 && !page; i++) {
      try {
        const targets = await (await fetch(`http://127.0.0.1:${port}/json`)).json();
        page = targets.find((t) => t.type === 'page' && t.url.endsWith('theme-editor.html'));
      } catch (e) { /* not up yet */ }
      if (!page) await sleep(100);
    }
    assert(page, 'the browser opened the page');
    const ws = new WebSocket(page.webSocketDebuggerUrl);
    await new Promise((r) => ws.addEventListener('open', r));
    let id = 0;
    const waiting = new Map();
    const events = [];
    ws.addEventListener('message', (m) => {
      const msg = JSON.parse(m.data);
      if (msg.id && waiting.has(msg.id)) { waiting.get(msg.id)(msg); waiting.delete(msg.id); } else events.push(msg);
    });
    const send = (method, params) => new Promise((res, rej) => {
      const n = ++id;
      step = method + (params && params.expression ? ' ' + params.expression.slice(0, 60) : '');
      waiting.set(n, (msg) => (msg.error ? rej(new Error(method + ': ' + msg.error.message)) : res(msg.result)));
      ws.send(JSON.stringify({ id: n, method, params: params || {} }));
    });
    const ev = async (expr) => {
      const r = await send('Runtime.evaluate', { expression: expr, returnByValue: true, awaitPromise: true });
      if (r.exceptionDetails) throw new Error(expr + ': ' + JSON.stringify(r.exceptionDetails));
      return r.result.value;
    };
    await send('Page.enable');
    await send('Runtime.enable');
    await send('DOM.enable');
    await send('Browser.setDownloadBehavior', { behavior: 'allow', downloadPath: dl });
    const ready = "document.readyState === 'complete' && !!(document.getElementById('checks') || {}).textContent";
    for (let i = 0; i < 100 && !(await ev(ready).catch(() => false)); i++) await sleep(100);
    ok(await ev(ready), 'the page started');
    const errors = () => events.filter((e) => e.method === 'Runtime.exceptionThrown' ||
      (e.method === 'Runtime.consoleAPICalled' && e.params.type === 'error'));

    // opened with Classic and the built-in layout: both ready to save
    ok(/firmware's checks \(layout.c\): pass/.test(await ev("document.getElementById('checks').textContent")), 'built-in layout passes');
    ok(!(await ev("document.getElementById('savethm').disabled")), 'Classic can be saved');
    ok(!(await ev("document.getElementById('savelayout').disabled")), 'the layout can be saved');

    // pick the MODE chip (3,24 80x28) with the mouse and drag it 10 px right, 4 down
    const cv = await ev("(() => { const r = document.getElementById('screen').getBoundingClientRect(); return [r.left, r.top, r.width / 480]; })()");
    const at = (x, y) => ({ x: cv[0] + x * cv[2], y: cv[1] + y * cv[2] });
    const mouse = (type, p) => send('Input.dispatchMouseEvent', { type, x: p.x, y: p.y, button: 'left', buttons: type === 'mouseReleased' ? 0 : 1, clickCount: 1 });
    await mouse('mousePressed', at(20, 35));
    ok(/^chip \(key_mode\): 3, 24, 80 x 28/.test(await ev("document.getElementById('selinfo').textContent")), 'the MODE chip picked');
    await mouse('mouseMoved', at(25, 37));
    await mouse('mouseMoved', at(30, 39));
    await mouse('mouseReleased', at(30, 39));
    ok(/^chip \(key_mode\): 13, 28, 80 x 28/.test(await ev("document.getElementById('selinfo').textContent")), 'dragged by 10, 4');
    // resize it from its corner square
    await mouse('mousePressed', at(13 + 80 - 1, 28 + 28 - 1));
    await mouse('mouseMoved', at(13 + 80 + 9, 28 + 28 + 1));
    await mouse('mouseReleased', at(13 + 80 + 9, 28 + 28 + 1));
    ok(/^chip \(key_mode\): 13, 28, 90 x 30/.test(await ev("document.getElementById('selinfo').textContent")), 'resized by 10, 2');
    // undo puts it back
    await ev("document.getElementById('undo').click()");
    await ev("document.getElementById('undo').click()");
    await mouse('mousePressed', at(20, 35));
    await mouse('mouseReleased', at(20, 35));
    ok(/^chip \(key_mode\): 3, 24, 80 x 28/.test(await ev("document.getElementById('selinfo').textContent")), 'undone twice');
    // arrow keys nudge the picked widget
    await send('Input.dispatchKeyEvent', { type: 'keyDown', key: 'ArrowRight', code: 'ArrowRight', windowsVirtualKeyCode: 39, modifiers: 8 });
    ok(/^chip \(key_mode\): 11, 24/.test(await ev("document.getElementById('selinfo').textContent")), 'Shift+Right: 8 px');

    // a text colour too dark: the contrast warning, and no saving
    await ev(`(() => { const h = document.getElementById('h_text'); h.value = '#202020'; h.dispatchEvent(new Event('change')); })()`);
    ok(await ev("document.getElementById('contrast').className") === 'bad', 'contrast warning shown');
    ok(await ev("document.getElementById('savethm').disabled"), 'too little contrast: not saved');
    ok(await ev("document.querySelector('.role[data-role=text]').classList.contains('failing')"), 'the role marked');

    // open SUNSET.THM: its own colours in, the radio's mending said, then mend it here and save
    const fileInput = async (sel, file) => {
      const doc = await send('DOM.getDocument');
      const { nodeId } = await send('DOM.querySelector', { nodeId: doc.root.nodeId, selector: sel });
      await send('DOM.setFileInputFiles', { nodeId, files: [file] });
      await sleep(300);
    };
    await fileInput('#loadthm', path.join(FIX, 'SUNSET.THM'));
    const note = await ev("document.getElementById('checks').textContent");
    ok(/SUNSET\.THM: \d+ settings read; 1 bad line, first: line 34/.test(note), 'bad line reported: ' + note);
    ok(/transmit red to Classic's/.test(note), 'the radio\'s mending of tx said');
    ok(await ev("document.getElementById('thmname').value") === 'SUNSET');
    ok(await ev("document.getElementById('h_tx').value") === '#FF3040', 'the file\'s own tx kept to mend');
    ok(await ev("document.getElementById('savethm').disabled"), 'not saved while it would be mended');
    await ev(`(() => { const h = document.getElementById('h_tx'); h.value = '#FF5060'; h.dispatchEvent(new Event('change')); })()`);
    ok(!(await ev("document.getElementById('savethm').disabled")), 'mended: can be saved');
    await ev("document.getElementById('savethm').click()");

    // a bad LAYOUT.JSN: refused with the radio's own words, nothing changed
    const badLayout = path.join(tmp, 'BAD.JSN');
    fs.writeFileSync(badLayout, '{\n"main": [\n{ "type": "lable" }\n]\n}\n');
    await fileInput('#loadlayout', badLayout);
    ok((await ev("document.getElementById('checks').textContent")).includes('LAYOUT.JSN: line 3: unknown type "lable"; the layout shown stays'));
    // the built-in layout, through the file input, then saved
    await fileInput('#loadlayout', path.join(FIX, 'MAIN.JSONC'));
    ok((await ev("document.getElementById('checks').textContent")).includes('MAIN.JSONC: the radio would use it'));
    await ev("document.getElementById('savelayout').click()");
    // the pack
    await ev(`(() => { const a = document.getElementById('p_author'); a.value = 'K1ABC'; a.dispatchEvent(new Event('input')); })()`);
    ok(!(await ev("document.getElementById('savepack').disabled")));
    await ev("document.getElementById('savepack').click()");

    // the downloads, read by the firmware's rules
    let names = [];
    for (let i = 0; i < 150 && names.length < 3; i++) { await sleep(100); names = fs.readdirSync(dl).filter((f) => !f.endsWith(".crdownload") && !f.endsWith(".tmp")); }
    names.sort();
    assert.deepStrictEqual(names, ['LAYOUT.JSN', 'PACK.TXT', 'SUNSET.THM']);
    checks++;
    const thm = Th.parseThm(fs.readFileSync(path.join(dl, 'SUNSET.THM')));
    ok(thm.ok && thm.fixed === 0 && thm.bad === 0 && thm.set === Th.ROLES + 4, 'the saved theme: whole, nothing to mend');
    ok(thm.theme.c[Th.ROLE.tx] === 0xFF5060 && thm.theme.c[Th.ROLE.text] === 0xFFE8D0, 'with the edits and the file\'s colours');
    const lay = L.checkLayout(fs.readFileSync(path.join(dl, 'LAYOUT.JSN')));
    ok(lay.ok && lay.rules.every((x) => x.level !== 'error'), 'the saved layout passes');
    assert.deepStrictEqual(L.plain(lay.root), L.plain(L.checkLayout(fs.readFileSync(path.join(FIX, 'MAIN.JSONC'))).root));
    checks++;
    const pk = Pk.usePack(fs.readFileSync(path.join(dl, 'PACK.TXT')), 4);
    ok(pk.error === 0 && pk.pack.author === 'K1ABC' && pk.extra.THEME === 'SUNSET.THM', 'the saved manifest');

    // the network: none asked for
    const net = await ev("performance.getEntriesByType('resource').map((e) => e.name).filter((n) => !n.startsWith('file:'))");
    ok(net.length === 0, 'no network: ' + net.join(', '));
    ok(errors().length === 0, 'no script errors: ' + JSON.stringify(errors().slice(0, 2)));

    if (process.argv[2]) {
      await ev("document.getElementById('pv_tx').click()");
      const shot = await send('Page.captureScreenshot', { format: 'png' });
      fs.writeFileSync(process.argv[2], Buffer.from(shot.data, 'base64'));
    }
    ws.close();
    console.log(`theme-editor.browser: ${checks} checks ok (${path.basename(exe)})`);
  } finally {
    clearTimeout(watchdog);
    proc.kill();
    await sleep(300);
    try { fs.rmSync(tmp, { recursive: true, force: true }); } catch (e) { /* the browser may still hold it */ }
  }
}

main().then(() => process.exit(0), (e) => { console.error(e); process.exit(1); });
