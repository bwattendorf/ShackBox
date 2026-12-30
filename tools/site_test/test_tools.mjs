// The browser tools published as pages of the site (site/tools/): every
// tool file is byte-identical to its source in web/ (so the site-served
// and radio-served copies never drift), the landing page links each tool,
// the site links the landing page, and the tool pages keep their strict,
// nothing-uploaded CSP.
// Run: node tools/site_test/test_tools.mjs
import { readdirSync, readFileSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';

const root = join(dirname(fileURLToPath(import.meta.url)), '..', '..');
const read = (p) => readFileSync(join(root, p));
const text = (p) => readFileSync(join(root, p), 'utf8');
let pass = 0, fail = 0;
const ok = (c, what) => { if (c) pass++; else { fail++; console.log(`FAIL: ${what}`); } };

// The tool pages and every script/style they load, each a copy of web/.
const PAGES = ['codeplug.html', 'memories.html', 'mapmake.html', 'presets.html', 'theme-editor.html'];
const COPIED = [
  'codeplug.html', 'codeplug.js', 'repdir.js',
  'memories.html', 'memories.js',
  'mapmake.html', 'osmpbf.js', 'mapmake.js', 'o7map.js',
  'presets.html', 'presets.js',
  'theme-editor.html', 'theme-editor.css', 'theme.js', 'layout.js', 'pack.js',
  'theme-editor-default.js', 'theme-editor.js',
];

// Every copied file matches web/ byte for byte.
for (const f of COPIED)
  ok(read(`web/${f}`).equals(read(`site/tools/${f}`)), `site/tools/${f} is identical to web/${f}`);

// A tool page loads only files that were copied (so a new dependency in
// web/ cannot be forgotten here). Looks at every src=/href= that is not a
// full URL and not an in-page anchor.
for (const p of PAGES) {
  const html = text(`site/tools/${p}`);
  for (const m of html.matchAll(/(?:src|href)="([^"]+)"/g)) {
    const ref = m[1];
    if (/^(https?:|#|mailto:|\.\.\/)/.test(ref)) continue;
    ok(COPIED.includes(ref), `${p} loads ${ref}, which site/tools/ carries`);
  }
}

// site/tools/ holds only the index, the copies, and nothing stray.
const here = new Set(readdirSync(join(root, 'site', 'tools')));
for (const f of COPIED) ok(here.has(f), `site/tools/ has ${f}`);
ok(here.has('index.html'), 'site/tools/ has index.html');
for (const f of here)
  ok(f === 'index.html' || COPIED.includes(f), `site/tools/${f} is a known tool file`);

// The landing page links each tool and keeps the site chrome.
const index = text('site/tools/index.html');
for (const p of PAGES) ok(index.includes(`href="./${p}"`), `the landing page links ${p}`);
ok(/default-src 'self'/.test(index) && /script-src 'self'/.test(index), 'landing page strict CSP');

// The tool pages are offline: nothing fetched, no outside script or style.
// (Some pages run their own same-origin inline script; the CSP has no
// remote source, so nothing leaves the browser. The byte-identical check
// above ties each page to its reviewed web/ source.)
for (const p of PAGES) {
  const html = text(`site/tools/${p}`);
  ok(/connect-src 'none'/.test(html), `${p} fetches nothing (connect-src none)`);
  ok(!/<script[^>]+src="https?:/i.test(html), `${p} loads no outside script`);
  ok(!/<link[^>]+href="https?:/i.test(html), `${p} loads no outside style`);
}

// The site links the browser tools.
ok(/href="tools\/"/.test(text('site/index.html')), 'the home page links the tools');

console.log(`test_tools: ${pass} passed, ${fail} failed`);
process.exit(fail ? 1 : 0);
