// node web/test/repdir_browser.js [out-dir]
// Headless Chromium (Playwright): a made-up club list is printed to PDF by
// the browser, dropped on web/codeplug.html with a KML file, picked by
// distance and by area, built, and the saved CHANNELS.CSV checked.
'use strict';
const fs = require('fs'), path = require('path'), os = require('os'), http = require('http'), assert = require('assert');
const { chromium } = require('playwright');
const WEB = path.join(__dirname, '..');
(async () => {
  const out = process.argv[2] || fs.mkdtempSync(path.join(os.tmpdir(), 'rd-'));
  fs.mkdirSync(out, { recursive: true });
  const srv = http.createServer((q, s) => {
    const f = path.join(WEB, q.url.split('?')[0]);
    if (!f.startsWith(WEB) || !fs.existsSync(f)) { s.writeHead(404); s.end(); return; }
    s.writeHead(200, { 'Content-Type': f.endsWith('.html') ? 'text/html' : 'text/javascript',
      'Content-Security-Policy': "default-src 'self'; script-src 'self'; style-src 'self' 'unsafe-inline'; connect-src 'none'" });
    s.end(fs.readFileSync(f));
  }).listen(0, '127.0.0.1');
  await new Promise((r) => srv.on('listening', r));
  const br = await chromium.launch(), errs = [];
  try {
    // 120 repeaters over some pages, in a proportional font, the cells of a table
    const towns = ['Avon', 'Waverly Falls', 'Toledo Point', 'St. Ives', "Miller's Ford", 'Yakville'], want = [];
    let html = '<style>td{padding:1px 9px;font:12px sans-serif} td:nth-child(3){font-weight:bold}</style><h1>Made-up Repeater Council</h1><table><tr><th>City<th>Output<th>Input<th>Call<th>Access<th>Notes';
    for (let i = 0; i < 120; i++) {
      const uhf = i % 2, rx = uhf ? 442000 + i * 25 : 146610 + (i % 13) * 30, tx = uhf ? rx + 5000 : rx - 600;
      const f = (k) => (k / 1000).toFixed(3), call = 'W' + i % 10 + String.fromCharCode(65 + i % 26, 65 + (i * 7) % 26, 65 + Math.floor(i / 26)), tone = ['100.0', '88.5', '127.3'][i % 3];
      html += `<tr><td>${towns[i % 6]}<td>${f(rx)}<td>${f(tx)}<td>${call}<td>${tone}<td>${i % 10 === 9 ? 'DMR CC1' : 'open, wide area AV To'}`;
      if (i % 10 !== 9) want.push([towns[i % 6], call, rx, tx, tone].join());
    }
    const p1 = await br.newPage();
    await p1.setContent(html + '</table>');
    const pdf = path.join(out, 'Club list.pdf');
    fs.writeFileSync(pdf, await p1.pdf({ format: 'Letter' }));
    const mark = (c, d, x, y) => `<Placemark><name>${c}</name><description>${d}</description><Point><coordinates>${x},${y},0</coordinates></Point></Placemark>`;
    const kml = path.join(out, 'North 2M.kml');
    fs.writeFileSync(kml, '<?xml version="1.0"?><kml>' + mark('K1BBB', 'Old Harbor &lt;br&gt; 146.76000- 77.0', -80.9, 40.4) + mark('K2CCC', 'Far Town 147.03000+', -70, 44) + '</kml>');
    const page = await br.newPage({ viewport: { width: 390, height: 900 } });
    page.on('pageerror', (e) => errs.push(String(e)));
    page.on('console', (m) => { if (m.type() === 'error') errs.push(m.text()); });
    await page.goto(`http://127.0.0.1:${srv.address().port}/codeplug.html`);
    assert.ok(await page.locator('#cp-dirs').isHidden());
    await page.setInputFiles('#cp-pick', [pdf, kml]);
    await page.waitForSelector('#cp-dirs:not(.hide)');
    const files = await page.textContent('#cp-files');
    assert.match(files, /Club list\.pdf repeater directory: 108 FM repeaters \(left out: 12 digital\)/);
    assert.match(files, /North 2M\.kml repeater directory: 2 FM/);
    assert.match(await page.textContent('#cp-picked'), /^110 repeaters go in\.$/);
    await page.fill('#cp-near', 'EN90');
    assert.match(await page.textContent('#cp-picked'), /^109 repeaters go in, 108 of them from a list without positions/);
    await page.fill('#cp-near', 'nowhere');
    assert.match(await page.textContent('#cp-picked'), /not a grid square/);
    await page.fill('#cp-near', 'EN90');
    await page.locator('#cp-dirs').scrollIntoViewIfNeeded();
    await page.screenshot({ path: path.join(out, 'repdir.png'), fullPage: true });
    await page.click('#cp-build');
    const [dl] = await Promise.all([page.waitForEvent('download'), page.click('a[download="CHANNELS.CSV"]')]);
    const csv = path.join(out, 'CHANNELS.CSV');
    await dl.saveAs(csv);
    const got = fs.readFileSync(csv, 'latin1').split('\r\n').slice(2).filter(Boolean).map((l) => l.split(','));
    const k = (s) => Math.round(parseFloat(s) * 1000);
    assert.deepStrictEqual(got.slice(0, 108).map((c) => [c[1], c[2], k(c[4]), k(c[5]), c[11]].join()), want);
    assert.deepStrictEqual(got.slice(108).map((c) => c[2]), ['K1BBB']);
    await page.uncheck('#cp-areas input[value="Club list"]');
    assert.match(await page.textContent('#cp-picked'), /^1 repeaters/);
    assert.deepStrictEqual(errs, []);
    console.log('repdir_browser: PDF ' + fs.statSync(pdf).size + ' bytes, all checks passed');
  } finally { await br.close(); srv.close(); }
})().catch((e) => { console.error(e); process.exit(1); });
