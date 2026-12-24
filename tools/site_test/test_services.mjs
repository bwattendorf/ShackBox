// Every row of docs/SERVICES.md's two tables appears on site/services/
// with the same status text, and the page is linked from the home page's
// Credits and the Contact page. Run: node tools/site_test/test_services.mjs
import { readFileSync, existsSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { dirname, join } from 'node:path';

const root = join(dirname(fileURLToPath(import.meta.url)), '..', '..');
let pass = 0, fail = 0;
const ok = (c, m) => { if (c) pass++; else { fail++; console.log('FAIL: ' + m); } };

const md = readFileSync(join(root, 'docs', 'SERVICES.md'), 'utf8');
const pagePath = join(root, 'site', 'services', 'index.html');
ok(existsSync(pagePath), 'site/services/index.html exists');
const page = existsSync(pagePath) ? readFileSync(pagePath, 'utf8') : '';

// Plain text of the page, entities decoded, tags dropped.
const text = page.replace(/<[^>]+>/g, ' ')
  .replace(/&amp;/g, '&').replace(/&lt;/g, '<').replace(/&gt;/g, '>')
  .replace(/&quot;/g, '"').replace(/&#39;/g, "'").replace(/\s+/g, ' ');
const plain = s => s.replace(/\*\*(.+?)\*\*/g, '$1')
  .replace(/\[([^\]]+)\]\([^)]+\)/g, '$1').replace(/\s+/g, ' ').trim();

let rows = 0;
for (const sec of ['## Services the radio or the site connects to',
                   '## Code, data and names from others']) {
  ok(md.includes(sec), 'SERVICES.md has the section ' + sec);
  const part = (md.split(sec)[1] || '').split('\n## ')[0];
  const lines = part.split('\n').filter(l => l.startsWith('|')).slice(2);
  ok(lines.length > 0, sec + ' has rows');
  for (const l of lines) {
    const cells = l.replace(/^\||\|$/g, '').split('|').map(plain);
    rows++;
    ok(cells.length >= 4, 'row has its columns: ' + cells[0]);
    ok(text.includes(cells[0]), 'page names ' + cells[0]);
    const status = cells[cells.length - 1];
    ok(text.includes(status), 'page has the status of ' + cells[0] + ': ' + status);
  }
}
ok(rows >= 20, 'at least 20 rows (' + rows + ')');

// Every Ask-first row must say what was asked; none may claim Granted
// without a date.
let granted = 0;
for (const l of md.split('\n').filter(l => l.startsWith('|') && /\bGranted\b/.test(l.split('|').slice(-2)[0] || ''))) {
  granted++;
  ok(/\bGranted \(?\d{4}-\d{2}-\d{2}/.test(l), 'a Granted status carries its date: ' + l.slice(0, 60));
}
// Every Asked status carries its date too.
for (const l of md.split('\n').filter(l => l.startsWith('|') && /\bAsked\b/.test(l.split('|').slice(-2)[0] || '')))
  ok(/\bAsked \(?\d{4}-\d{2}-\d{2}/.test(l), 'an Asked status carries its date: ' + l.slice(0, 60));

// Linked from the home page's credits and the contact page.
const home = readFileSync(join(root, 'site', 'index.html'), 'utf8');
const credits = (home.split('id="credits"')[1] || '').split('</section>')[0];
ok(credits.includes('href="services/"'), 'home Credits links services/');
const contact = readFileSync(join(root, 'site', 'contact', 'index.html'), 'utf8');
ok(contact.includes('href="../services/"'), 'Contact page links ../services/');

// Same strict CSP as the other pages; nothing from other sites loaded.
ok(/script-src 'self'/.test(page) && /default-src 'self'/.test(page), 'strict CSP');
ok(!/<script[^>]+src="https?:/i.test(page) && !/<link[^>]+href="https?:/i.test(page), 'no outside scripts or styles');
ok(!/<script>(?!\s*<\/script>)/.test(page), 'no inline script');

console.log(`test_services: ${pass} passed, ${fail} failed`);
process.exit(fail ? 1 : 0);
