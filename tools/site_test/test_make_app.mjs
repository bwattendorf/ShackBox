// The site's "Make an app" page (site/make-an-app/), the guide it comes from
// (docs/MAKE_AN_APP.md, for the SDK) and the one for an app inside the source
// tree (docs/APP_SPEC.md): the same prompt word for word, the page linked
// from the other pages, every file the guide names in the repository, and
// the site's strict CSP.
// Run: node tools/site_test/test_make_app.mjs
import { existsSync, readFileSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';

const root = join(dirname(fileURLToPath(import.meta.url)), '..', '..');
const read = (p) => readFileSync(join(root, p), 'utf8').replace(/\r\n/g, '\n');
let pass = 0, fail = 0;
const ok = (c, what) => { if (c) pass++; else { fail++; console.log(`FAIL: ${what}`); } };

const doc = read('docs/MAKE_AN_APP.md');
const spec = read('docs/APP_SPEC.md');
const page = read('site/make-an-app/index.html');
const text = (h) => h.replace(/&lt;/g, '<').replace(/&gt;/g, '>').replace(/&amp;/g, '&');

const inDoc = doc.match(/```text\n([\s\S]*?)```/)?.[1];
const inPage = page.match(/<pre id="claude-prompt"[^>]*>([\s\S]*?)<\/pre>/)?.[1];
ok(inDoc && inDoc.length > 500, 'the guide has the prompt');
ok(inPage && inDoc && text(inPage) === inDoc, 'the page and the guide have the same prompt');

// Each prompt keeps its safety limits: the SDK's is receive only, the source
// tree's says how to transmit safely.
const inSpec = spec.match(/```text\n([\s\S]*?)```/)?.[1];
ok(inSpec && inSpec.length > 500, 'the spec has its prompt');
for (const rule of ['gen_tx', 'bench lock at 0', 'Transmit OFF', 'Max TX Power', 'GPL', 'weaken a test'])
  ok(inSpec?.replace(/\s+/g, ' ').includes(rule), `the spec's prompt says: ${rule}`);
for (const rule of ['Receive only', 'no transmit code', 'stop and tell me', 'Transmit OFF', 'GPL', 'weaken a test', 'unless I ask'])
  ok(inDoc?.replace(/\s+/g, ' ').includes(rule), `the prompt says: ${rule}`);
for (const h of ['## Steps', '## Integration spec', '## Prompt for Claude', '### Transmit'])
  ok(spec.includes(`\n${h}\n`), `the spec has: ${h}`);
ok(doc.includes('\n## Prompt for Claude\n'), 'the guide has: ## Prompt for Claude');
ok(doc.includes('](APP_SPEC.md)') && spec.includes('](MAKE_AN_APP.md)'), 'the guide and the spec name each other');
ok(/no sandbox/i.test(doc) && /no sandbox/i.test(spec) && /no sandbox/i.test(page), 'all say there is no sandbox');
ok(/not a lock/i.test(doc) && /not a lock/i.test(page), 'both say that receive only is not a lock');

// Files and folders the guide names exist.
const named = new Set([...(doc + spec).matchAll(/(?:firmware|docs)\/[A-Za-z0-9_./-]*[A-Za-z0-9_]/g)].map((m) => m[0]));
for (const p of named)
  if (!/yourapp|^firmware\/build\//.test(p)) ok(existsSync(join(root, p)), `named in the guide, not in the repository: ${p}`);

// Linked from the home page and the pages beside it.
ok(/href="make-an-app\/"/.test(read('site/index.html')), 'linked from the home page');
for (const p of ['services', 'contact'])
  ok(/href="\.\.\/make-an-app\/"/.test(read(`site/${p}/index.html`)), `linked from ${p}`);
ok(read('README.md').includes('docs/MAKE_AN_APP.md'), 'linked from the README');

ok(/script-src 'self'/.test(page) && /default-src 'self'/.test(page), 'strict CSP');
ok(!/<script[^>]+src="https?:/i.test(page) && !/<link[^>]+href="https?:/i.test(page), 'no outside scripts or styles');
ok(!/<script>(?!\s*<\/script>)/.test(page), 'no inline script');

console.log(`test_make_app: ${pass} passed, ${fail} failed`);
process.exit(fail ? 1 : 0);
