// node web/test/hamclock_shots.js [out-dir] [WORLD.MAP]
// Serves web/hamclock.html with the fixture documents (as the radio would,
// docs/HAMCLOCK_ENDPOINTS.md) from a tiny local server, opens it in
// headless Chromium (Playwright, a dev tool only, never part of the page)
// at phone (380x800) and desktop (1366x768) width, and checks: no script
// errors, no request to anything but the local server, the panels filled,
// no sideways scrolling. Also a "no data" run (the radio answering with
// the no-data panel and no hotspot). Screenshots go to out-dir if given.
'use strict';
const assert = require('assert');
const fs = require('fs');
const http = require('http');
const path = require('path');
const { chromium } = require('playwright');

const web = path.join(__dirname, '..');
const out = process.argv[2];
const mapFile = process.argv[3] || path.join(web, '..', 'firmware', 'card', 'WORLD.MAP');

function serve(routes) {
  return new Promise((ok) => {
    const srv = http.createServer((req, res) => {
      const u = new URL(req.url, 'http://x');
      const r = routes[u.pathname];
      if (r === undefined) { res.writeHead(404); res.end(); return; }
      const [type, body] = r;
      res.writeHead(200, { 'Content-Type': type, 'Cache-Control': 'no-store' });
      res.end(body);
    });
    srv.listen(0, '127.0.0.1', () => ok(srv));
  });
}

const file = (f) => fs.readFileSync(path.join(web, f));
const json = (f) => ['application/json', file('test/' + f)];
const base = {
  '/hamclock': ['text/html; charset=utf-8', file('hamclock.html')],
  '/hamclock.js': ['application/javascript', file('hamclock.js')],
  '/hamclock/world.map': ['application/octet-stream', fs.existsSync(mapFile) ? fs.readFileSync(mapFile) : Buffer.alloc(0)],
};

async function run(name, routes, sizes, check) {
  const srv = await serve(Object.assign({}, base, routes));
  const origin = 'http://127.0.0.1:' + srv.address().port;
  const browser = await chromium.launch();
  try {
    for (const [w, h] of sizes) {
      const page = await browser.newPage({ viewport: { width: w, height: h } });
      const errors = [], outside = [];
      page.on('pageerror', (e) => errors.push(String(e)));
      page.on('console', (m) => { if (m.type() === 'error' && !/404/.test(m.text())) errors.push(m.text()); });
      page.on('request', (r) => { if (!r.url().startsWith(origin)) outside.push(r.url()); });
      await page.goto(origin + '/hamclock');
      await page.waitForTimeout(1500);
      assert.deepStrictEqual(errors, [], name + ' ' + w + ': script errors');
      assert.deepStrictEqual(outside, [], name + ' ' + w + ': requests outside the radio');
      const sideways = await page.evaluate(() => document.documentElement.scrollWidth - document.documentElement.clientWidth);
      assert(sideways <= 0, name + ' ' + w + ': scrolls sideways by ' + sideways);
      await check(page, w);
      if (out) {
        fs.mkdirSync(out, { recursive: true });
        await page.screenshot({ path: path.join(out, name + '-' + w + 'x' + h + '.png') });
        // The panels in full (they scroll inside the page).
        const side = await page.$('#side');
        if (side && await side.isVisible()) {
          await page.evaluate(() => {
            document.getElementById('bot').style.visibility = 'hidden';
            const s = document.getElementById('side'); s.style.height = s.scrollHeight + 'px';
          });
          await side.screenshot({ path: path.join(out, name + '-' + w + 'x' + h + '-panels.png') });
        }
      }
      await page.close();
    }
  } finally {
    await browser.close();
    srv.close();
  }
}

// As the radio's web server is: closed until POST /login (its cookie), one
// buffer (a second request meanwhile is refused), busy at times (503). The
// page must log in once, ask one thing at a time, show a station's page,
// and hand NOAA's files over only when told to.
async function asRadio() {
  const docs = { '/hamclock/feed.json': json('hamclock_feed.json'), '/hamclock/space.json': json('hamclock_space.json'),
    '/hamclock/hotspot.json': json('hamclock_hotspot.json'),
    '/hamclock/heard.json': json('hamclock_heard.json'), '/hamclock/world.map': base['/hamclock/world.map'] };
  let at = 0, most = 0, busy = 2, logins = 0;
  const posts = [], calls = [];
  const srv = http.createServer((req, res) => {
    const u = new URL(req.url, 'http://x');
    const say = (code, type, body, more) => { res.writeHead(code, Object.assign({ 'Content-Type': type || 'text/plain' }, more)); res.end(body); };
    if (u.pathname === '/hamclock' || u.pathname === '/hamclock.js') return say(200, base[u.pathname][0], base[u.pathname][1]);
    let body = '';
    most = Math.max(most, ++at);
    res.on('finish', () => at--);
    req.on('data', (d) => { body += d; });
    req.on('end', () => setTimeout(() => {
      if (u.pathname === '/login') {
        logins++;
        return body === 'made-up' ? say(204, null, undefined, { 'Set-Cookie': 'sbx=1; Path=/' }) : say(403);
      }
      if (!/sbx=1/.test(req.headers.cookie || '')) return say(403);
      if (busy > 0) { busy--; return say(503); }
      if (u.pathname === '/hamclock/solar') { posts.push([u.searchParams.get('k'), body]); return say(204); }
      if (u.pathname === '/hamclock/station.json') {
        calls.push(u.searchParams.get('c'));
        return say(200, 'application/json', JSON.stringify({ whole: calls.length > 1 ? 1 : 0, rows: [['Name', 'Made Up', 'IDS.BIN']] }));
      }
      const d = docs[u.pathname];
      return d ? say(200, d[0], d[1]) : say(404);
    }, 20));
  });
  await new Promise((ok) => srv.listen(0, '127.0.0.1', ok));
  const origin = 'http://127.0.0.1:' + srv.address().port, browser = await chromium.launch();
  try {
    const page = await browser.newPage({ viewport: { width: 1366, height: 768 } });
    const errors = [], outside = [], answers = ['wrong', 'made-up'];
    let asked = 0;
    page.on('pageerror', (e) => errors.push(String(e)));
    page.on('dialog', (d) => { asked++; d.accept(answers.shift() || ''); });
    await page.route('https://services.swpc.noaa.gov/**', (r) => {
      outside.push(r.request().url());
      const f = r.request().url();
      const rows = Array.from({ length: 720 }, (_, i) => ({ time_tag: '2026-12-18T00:00:00Z', satellite: 18, flux: 1.5e-7, n: i, energy: i % 2 ? '0.1-0.8nm' : '0.05-0.4nm' }));
      r.fulfill({ status: 200, headers: { 'Access-Control-Allow-Origin': '*' }, body: f.endsWith('.json') ? JSON.stringify(rows) : '2026 12 18 142 96\n' });
    });
    const t = (sel) => page.$eval(sel, (e) => e.textContent);
    await page.goto(origin + '/hamclock');
    await page.waitForTimeout(1500);
    assert.strictEqual(asked, 1, 'a wrong password: asked once, not at every poll');
    assert.match(await t('#status'), /password not taken/);
    await page.click('#login');
    await page.waitForTimeout(3500);
    assert.strictEqual(asked, 2);
    assert.strictEqual(logins, 2);
    assert.match(await t('#tiles'), /SFI.*142/);
    assert.match(await t('#hstate'), /on, DMR, TG 3100/);
    assert.match(await t('#list'), /N0CALL-9/);
    assert.strictEqual(await page.$eval('#login', (e) => getComputedStyle(e).display), 'none');
    assert.deepStrictEqual(outside, [], 'nothing outside the radio by itself');
    // A station from the list: the radio's own page for it, asked until whole.
    await page.click('#list tr:nth-child(2)');
    await page.waitForTimeout(1500);
    assert.match(await t('#info'), /N0CALL-9[^]*Name: Made Up/);
    assert.deepStrictEqual(calls, ['N0CALL-9', 'N0CALL-9']);
    // NOAA from here: its five files, each no longer than the radio takes.
    await page.click('#noaa');
    await page.waitForTimeout(2500);
    assert.strictEqual(outside.length, 5);
    assert.deepStrictEqual(posts.map((p) => p[0]), ['kp', 'f107', 'xray', 'dsolar', 'dgeomag']);
    posts.forEach((p) => assert(p[1].length > 0 && p[1].length <= 16000, p[0] + ': ' + p[1].length));
    assert(JSON.parse(posts[2][1]).pop().n === 719, 'the newest X-ray record kept');
    assert.strictEqual(most, 1, 'one request at a time');
    assert.deepStrictEqual(errors, []);
    if (out) await page.screenshot({ path: path.join(out, 'hamclock-radio-1366x768.png') });
  } finally {
    await browser.close();
    srv.close();
  }
}

(async () => {
  const sizes = [[380, 800], [1366, 768]];
  await run('hamclock', {
    '/hamclock/feed.json': json('hamclock_feed.json'),
    '/hamclock/space.json': json('hamclock_space.json'),
    '/hamclock/hotspot.json': json('hamclock_hotspot.json'),
    '/hamclock/heard.json': json('hamclock_heard.json'),
  }, sizes, async (page, w) => {
    const t = (sel) => page.$eval(sel, (e) => e.textContent);
    assert(await page.$eval('#side', (e) => getComputedStyle(e).display === 'block'), 'panels shown at ' + w);
    assert.match(await t('#tiles'), /SFI.*142.*Kp.*2\.3/);
    assert.match(await t('#sline'), /NOAA SWPC, fetched 20 min ago/);
    const cells = await page.$$eval('#bands td.c', (es) => es.map((e) => e.textContent + '/' + e.className));
    assert.strictEqual(cells.length, 10);
    assert(cells.every((c) => /^(Good|Fair|Poor|Heard|\?)\//.test(c)), 'every cell has words: ' + cells);
    assert.match(await t('#bnote'), /estimate/);
    assert.match(await t('#hot'), /W1BAW.*K1ABC.*N0CALL.*America-Link/);
    assert.match(await t('#hstate'), /on, DMR, TG 3100/);
    assert.match(await t('#list'), /N0CALL-9/);
    assert.match(await t('#legend'), /HOTSPOT 5/);
  });
  await run('hamclock-nodata', {
    '/hamclock/feed.json': ['application/json', '{"v":1,"now":5,"stations":[]}'],
    '/hamclock/space.json': json('hamclock_space_nodata.json'),
  }, sizes, async (page) => {
    const t = (sel) => page.$eval(sel, (e) => e.textContent);
    assert.match(await t('#sline'), /No internet through this Wi-Fi/);
    assert.strictEqual(await t('#tiles'), '');
    assert(await page.$$eval('#bands td.c', (es) => es.every((e) => e.textContent === '?')));
    assert.match(await t('#hstate'), /radio not answering/);
    assert.match(await t('#solarv'), /no data/);
  });
  await run('hamclock-badjson', {
    '/hamclock/feed.json': ['application/json', '{"v":1,"stations":['],
    '/hamclock/space.json': ['application/json', '<html>oops</html>'],
    '/hamclock/hotspot.json': ['application/json', '{"v":9}'],
  }, [[380, 800]], async (page) => {
    const t = (sel) => page.$eval(sel, (e) => e.textContent);
    assert.match(await t('#status'), /radio not answering/);
    assert.match(await t('#sline'), /not answering/);
    assert.match(await t('#list'), /No stations/);
  });
  await asRadio();
  console.log('hamclock screenshots ok' + (out ? ' -> ' + out : ''));
})().catch((e) => { console.error(e); process.exit(1); });
