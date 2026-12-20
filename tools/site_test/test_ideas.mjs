// Checks of the ideas list in its three places:
//
//   node tools/site_test/test_ideas.mjs
//
// 1. site/index.html, the workbench list: every item has a valid status
//    (class, data-status and tag text agree) and a valid area (data-group,
//    one of home.js IDEA_GROUPS), the filter buttons are there, and the page
//    has no inline script (the CSP allows only script-src 'self').
// 2. CLAUDE.md's Ideas list: every link to docs/IDEAS.md#anchor names a
//    heading in docs/IDEAS.md, and every idea heading there is linked.
// 3. docs/IDEAS.md: every relative link resolves (file, and heading if any).
// Prints "test_ideas: N checks, M failed".
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..');
const read = (p) => fs.readFileSync(path.join(ROOT, p), 'utf8').replace(/\r\n/g, '\n');

let checks = 0, failed = 0;
function ok(cond, what) {
  checks++;
  if (!cond) { failed++; console.log('FAIL: ' + what); }
}

// ---------------------------------------------------------------- the site
const html = read('site/index.html');
const js = read('site/assets/home.js');
const groupsSrc = /const IDEA_GROUPS = \[([\s\S]*?)\n\];/.exec(js);
ok(groupsSrc, 'home.js defines IDEA_GROUPS');
const groups = groupsSrc ? [...groupsSrc[1].matchAll(/\[\s*'([a-z]+)'\s*,\s*'[^']+'\s*\]/g)].map((m) => m[1]) : [];
const areas = groups.filter((g) => g !== 'new');
ok(groups[0] === 'new' && areas.length >= 10, `IDEA_GROUPS starts with "new" and names the areas: ${groups}`);

const noComments = html.replace(/<!--[\s\S]*?-->/g, '');
ok(/<ul class="ideas reveal" id="idea-list">/.test(noComments), 'the insertion point <ul class="ideas reveal" id="idea-list"> is there');
const lis = [...noComments.matchAll(/<li class="idea[ "][^\n]*/g)].map((m) => m[0]);
ok(lis.length >= 80, `the list has its items (${lis.length})`);
const TAG = { fix: 'Fixing', wip: 'In progress', plan: 'Planned', done: 'Added' };
const seen = new Set();
for (const li of lis) {
  const m = /^<li class="idea ([a-z]+)" data-status="([a-z]+)" data-group="([a-z]+)"><span class="tag">([^<]*)<\/span> <span class="idea-t">([^<]+)<\/span>/.exec(li);
  const name = (/<span class="idea-t">([^<]*)</.exec(li) || [])[1] || li.slice(0, 80);
  ok(m, `item in the expected form (class, data-status, data-group, tag, title): ${name}`);
  if (!m) continue;
  const [, cls, st, grp, tag, title] = m;
  ok(st in TAG, `${title}: data-status "${st}" is fix, wip, plan or done`);
  ok(cls === st, `${title}: class "idea ${cls}" matches data-status "${st}"`);
  ok(TAG[st] === tag, `${title}: tag "${tag}" matches data-status "${st}" (${TAG[st]})`);
  ok(areas.includes(grp), `${title}: data-group "${grp}" is one of ${areas}`);
  ok(!seen.has(title), `${title}: only once on the list`);
  seen.add(title);
  ok(/<\/li>\s*$/.test(li), `${title}: the item is on one line`);
}
const comment = (/<!-- The ideas list\.[\s\S]*?-->/.exec(html) || [''])[0];
ok(areas.every((g) => comment.includes(g)), 'the comment above the list names every area key');
const filters = [...noComments.matchAll(/<button type="button" data-filter="([a-z]+)" aria-pressed="(true|false)">/g)].map((m) => m[1]);
ok(JSON.stringify(filters) === JSON.stringify(['all', 'fix', 'wip', 'plan', 'done']), `filter buttons All, Fixing, In progress, Planned, Done: ${filters}`);
ok(/id="idea-filter" role="group" aria-label="[^"]+" hidden>/.test(noComments), 'the filter starts hidden (shown by home.js) and is a labelled group');
const scripts = [...noComments.matchAll(/<script\b([^>]*)>([\s\S]*?)<\/script>/g)];
ok(scripts.length > 0 && scripts.every((m) => /\bsrc=/.test(m[1]) && !m[2].trim()), 'no inline script (CSP script-src \'self\')');
ok(/script-src 'self'/.test(html), 'the CSP still allows only script-src \'self\'');
ok(!/\son[a-z]+="/i.test(noComments), 'no inline event handlers');

// ---------------------------------------------------------------- CLAUDE.md -> docs/IDEAS.md
// GitHub's heading anchors: lower case, drop punctuation, spaces to hyphens,
// "-1", "-2" ... after repeats.
function anchorsOf(md) {
  const out = new Set(), count = new Map();
  let fence = false;
  for (const line of md.split('\n')) {
    if (/^```/.test(line)) fence = !fence;
    const m = !fence && /^(#{1,6})\s+(.*?)\s*#*\s*$/.exec(line);
    if (!m) continue;
    const base = m[2].trim().toLowerCase().replace(/[^\p{L}\p{N}\s_-]/gu, '').replace(/\s/g, '-');
    const n = count.get(base) || 0;
    count.set(base, n + 1);
    out.add(n ? `${base}-${n}` : base);
  }
  return out;
}
const claude = read('CLAUDE.md');
const ideas = read('docs/IDEAS.md');
const ideaAnchors = anchorsOf(ideas);
const start = claude.indexOf('\n## Ideas list');
ok(start > 0, 'CLAUDE.md has its "## Ideas list" section');
const links = [...claude.matchAll(/\]\(docs\/IDEAS\.md#([^)\s]+)\)/g)].map((m) => m[1]);
ok(links.length >= 60, `CLAUDE.md links to the details in docs/IDEAS.md (${links.length} links)`);
for (const a of links) ok(ideaAnchors.has(a), `CLAUDE.md link docs/IDEAS.md#${a} names a heading in docs/IDEAS.md`);
const linked = new Set(links);
const h3 = ideas.split('\n').filter((l) => /^### /.test(l))
  .map((l) => l.slice(4).trim().toLowerCase().replace(/[^\p{L}\p{N}\s_-]/gu, '').replace(/\s/g, '-'));
ok(h3.length === new Set(h3).size, 'every ### heading in docs/IDEAS.md is unique');
for (const a of h3) ok(linked.has(a), `docs/IDEAS.md#${a} has its line in CLAUDE.md`);

// ---------------------------------------------------------------- docs/IDEAS.md links
const claudeAnchors = anchorsOf(claude);
for (const m of ideas.matchAll(/\]\(([^)\s]+)\)/g)) {
  const target = m[1];
  if (/^[a-z]+:/i.test(target)) continue; // http(s):, mailto: ...
  const [file, anchor] = target.split('#');
  const abs = file ? path.resolve(ROOT, 'docs', file) : path.join(ROOT, 'docs', 'IDEAS.md');
  ok(fs.existsSync(abs), `docs/IDEAS.md link ${target}: the file is there`);
  if (anchor && fs.existsSync(abs)) {
    const set = !file ? ideaAnchors : abs === path.join(ROOT, 'CLAUDE.md') ? claudeAnchors : anchorsOf(fs.readFileSync(abs, 'utf8'));
    ok(set.has(anchor), `docs/IDEAS.md link ${target}: the heading is there`);
  }
}

console.log(`test_ideas: ${checks} checks, ${failed} failed`);
process.exit(failed ? 1 : 0);
