// The home page's small touches: version from card/VERSION.txt, theme
// toggle, mobile menu, active section in the nav, scroll-in effects, the
// hero slideshow, the screenshot carousel and lightbox, and the E/J tabs.
// Everything stays in the page: the only requests are for this site's own
// card/VERSION.txt and card/RELEASE.json (the Downloads section, release.js). Pages below the site root (contact/) set data-root="../"
// on <html>; each part runs only where its elements are.
import { applyRelease } from './release.js';

const $ = (s, r = document) => r.querySelector(s);
const $$ = (s, r = document) => Array.from(r.querySelectorAll(s));
const root = document.documentElement;
const reduced = matchMedia('(prefers-reduced-motion: reduce)');
const darkMq = matchMedia('(prefers-color-scheme: dark)');
const base = root.dataset.root || '';

// ---------------------------------------------------------------- version
async function showVersion() {
  try {
    const r = await fetch(base + 'card/VERSION.txt', { cache: 'no-cache' });
    if (!r.ok) return;
    const v = (await r.text()).trim();
    if (!/^[0-9A-Za-z.+-]{1,40}$/.test(v)) return;
    if ($('#version')) $('#version').textContent = `Version ${v}`;
    if ($('#foot-version')) $('#foot-version').textContent = `v${v}`;
  } catch { /* offline or no file: keep "Beta" */ }
}

// ---------------------------------------------------------------- downloads
// card/RELEASE.json, written by tools/site_card.py from the release zip: the
// version, the zip's name, size, SHA-256 and GitHub Releases links, and the
// SHA-256 of each Windows tool. Until it is there (or if anything in it looks
// wrong) the page keeps its "filled in at release" placeholders and the zip
// button goes to the Releases page. Only text is filled in; links only to
// this project's GitHub Releases.
async function showRelease() {
  if (!$('#zip-link')) return;
  try {
    const res = await fetch(base + 'card/RELEASE.json', { cache: 'no-cache' });
    if (!res.ok) return;
    applyRelease(await res.json());
  } catch { /* offline or no file: keep the placeholders */ }
}

// ---------------------------------------------------------------- theme
function effectiveTheme() {
  return root.getAttribute('data-theme') || (darkMq.matches ? 'dark' : 'light');
}
function labelTheme() {
  const set = root.getAttribute('data-theme');
  const t = effectiveTheme();
  const b = $('#theme-btn');
  b.setAttribute('aria-label', `Colour theme: ${t}${set ? '' : ' (from your system)'}. Switch to ${t === 'dark' ? 'light' : 'dark'}`);
  b.title = `Switch to ${t === 'dark' ? 'light' : 'dark'} theme`;
}
function toggleTheme() {
  const next = effectiveTheme() === 'dark' ? 'light' : 'dark';
  const system = darkMq.matches ? 'dark' : 'light';
  try {
    if (next === system) { root.removeAttribute('data-theme'); localStorage.removeItem('shackbox-theme'); }
    else { root.setAttribute('data-theme', next); localStorage.setItem('shackbox-theme', next); }
  } catch { root.setAttribute('data-theme', next); }
  labelTheme();
}

// ---------------------------------------------------------------- nav
function setupNav() {
  const btn = $('.menu-btn');
  const links = $('#nav-links');
  const close = () => { links.classList.remove('open'); btn.setAttribute('aria-expanded', 'false'); };
  btn.addEventListener('click', () => {
    const open = !links.classList.contains('open');
    links.classList.toggle('open', open);
    btn.setAttribute('aria-expanded', String(open));
  });
  links.addEventListener('click', (e) => { if (e.target.closest('a')) close(); });
  document.addEventListener('keydown', (e) => {
    if (e.key === 'Escape' && links.classList.contains('open')) { close(); btn.focus(); }
  });

  const anchors = $$('#nav-links a[href^="#"]');
  if (!anchors.length) return;
  const byId = new Map(anchors.map((a) => [a.getAttribute('href').slice(1), a]));
  const sections = [...byId.keys()].map((id) => document.getElementById(id)).filter(Boolean);
  const mark = () => {
    const y = window.scrollY + window.innerHeight * 0.35;
    let cur = null;
    for (const s of sections) if (s.offsetTop <= y) cur = s.id;
    if (window.innerHeight + window.scrollY >= document.body.scrollHeight - 4) cur = sections[sections.length - 1].id;
    for (const [id, a] of byId) {
      const on = id === cur;
      a.classList.toggle('active', on);
      if (on) a.setAttribute('aria-current', 'location'); else a.removeAttribute('aria-current');
    }
  };
  let queued = false;
  window.addEventListener('scroll', () => {
    if (queued) return;
    queued = true;
    requestAnimationFrame(() => { queued = false; mark(); });
  }, { passive: true });
  window.addEventListener('resize', mark);
  mark();
}

// ---------------------------------------------------------------- scroll-in
function setupReveal() {
  const els = $$('.reveal');
  if (reduced.matches || !('IntersectionObserver' in window)) { els.forEach((e) => e.classList.add('in')); return; }
  const io = new IntersectionObserver((entries) => {
    for (const e of entries) if (e.isIntersecting) { e.target.classList.add('in'); io.unobserve(e.target); }
  }, { rootMargin: '0px 0px -8% 0px', threshold: 0.08 });
  els.forEach((e) => io.observe(e));
}

// ---------------------------------------------------------------- hero slideshow
function setupSlides() {
  const slides = $$('#hero-slides .slide');
  if (!slides.length) return;
  const cap = $('#hero-cap');
  const pause = $('#hero-pause');
  let i = 0, timer = null, paused = reduced.matches, hover = false;
  const show = (n) => {
    slides[i].classList.remove('on');
    i = (n + slides.length) % slides.length;
    slides[i].classList.add('on');
    cap.textContent = slides[i].alt.replace(/:.*$/, '') + '.';
  };
  const run = () => {
    clearInterval(timer);
    timer = (!paused && !hover && !document.hidden) ? setInterval(() => show(i + 1), 4200) : null;
  };
  const setPaused = (p) => {
    paused = p;
    pause.textContent = p ? 'Play' : 'Pause';
    pause.setAttribute('aria-pressed', String(p));
    pause.setAttribute('aria-label', p ? 'Play the screen slideshow' : 'Pause the screen slideshow');
    run();
  };
  pause.addEventListener('click', () => setPaused(!paused));
  const fig = $('.hero-screen');
  fig.addEventListener('mouseenter', () => { hover = true; run(); });
  fig.addEventListener('mouseleave', () => { hover = false; run(); });
  document.addEventListener('visibilitychange', run);
  cap.textContent = 'Real screens from an IC-705 running ShackBox.';
  setPaused(paused);
}

// ---------------------------------------------------------------- carousel
function setupCarousel() {
  const track = $('#track');
  if (!track) return;
  const prev = $('#car-prev'), next = $('#car-next');
  const step = () => track.querySelector('li').getBoundingClientRect().width + 20;
  prev.addEventListener('click', () => track.scrollBy({ left: -step(), behavior: reduced.matches ? 'auto' : 'smooth' }));
  next.addEventListener('click', () => track.scrollBy({ left: step(), behavior: reduced.matches ? 'auto' : 'smooth' }));
  const ends = () => {
    prev.disabled = track.scrollLeft < 4;
    next.disabled = track.scrollLeft + track.clientWidth > track.scrollWidth - 4;
  };
  track.addEventListener('scroll', ends, { passive: true });
  window.addEventListener('resize', ends);
  ends();
}

// ---------------------------------------------------------------- lightbox
function setupLightbox() {
  const dlg = $('#lightbox');
  if (!dlg) return;
  const img = $('#lb-img'), cap = $('#lb-cap');
  const list = $$('#track .shot');
  let at = 0, opener = null;
  const show = (n) => {
    at = (n + list.length) % list.length;
    const b = list[at];
    const alt = b.querySelector('img').alt;
    img.src = b.dataset.full;
    img.alt = alt;
    cap.textContent = `${alt} (${at + 1} of ${list.length})`;
  };
  const open = (btn) => {
    opener = btn;
    const full = btn.dataset.full;
    const n = list.findIndex((b) => b.dataset.full === full);
    show(n < 0 ? 0 : n);
    dlg.showModal();
    $('#lb-close').focus();
  };
  $$('.shot').forEach((b) => b.addEventListener('click', () => open(b)));
  $('#lb-prev').addEventListener('click', () => show(at - 1));
  $('#lb-next').addEventListener('click', () => show(at + 1));
  $('#lb-close').addEventListener('click', () => dlg.close());
  dlg.addEventListener('click', (e) => { if (e.target === dlg) dlg.close(); });
  dlg.addEventListener('keydown', (e) => {
    if (e.key === 'ArrowLeft') { e.preventDefault(); show(at - 1); }
    else if (e.key === 'ArrowRight') { e.preventDefault(); show(at + 1); }
  });
  dlg.addEventListener('close', () => { if (opener) opener.focus(); });
  // Arrow keys in the carousel move between screenshots
  $('#track').addEventListener('keydown', (e) => {
    const i = list.indexOf(document.activeElement);
    if (i < 0 || (e.key !== 'ArrowLeft' && e.key !== 'ArrowRight')) return;
    e.preventDefault();
    const t = list[Math.max(0, Math.min(list.length - 1, i + (e.key === 'ArrowRight' ? 1 : -1)))];
    t.focus();
    t.scrollIntoView({ block: 'nearest', inline: 'nearest', behavior: reduced.matches ? 'auto' : 'smooth' });
  });
}

// ---------------------------------------------------------------- tabs (E / J)
function setupTabs() {
  const tabs = $$('#fw-tabs [role="tab"]');
  const select = (t, focus) => {
    for (const x of tabs) {
      const on = x === t;
      x.setAttribute('aria-selected', String(on));
      x.tabIndex = on ? 0 : -1;
      document.getElementById(x.getAttribute('aria-controls')).hidden = !on;
    }
    if (focus) t.focus();
  };
  tabs.forEach((t, i) => {
    t.addEventListener('click', () => select(t, false));
    t.addEventListener('keydown', (e) => {
      let n = null;
      if (e.key === 'ArrowRight') n = (i + 1) % tabs.length;
      else if (e.key === 'ArrowLeft') n = (i - 1 + tabs.length) % tabs.length;
      else if (e.key === 'Home') n = 0;
      else if (e.key === 'End') n = tabs.length - 1;
      if (n !== null) { e.preventDefault(); select(tabs[n], true); }
    });
  });
}

// ---------------------------------------------------------------- ideas: areas and filter
// The page's HTML keeps one flat <ul id="idea-list"> (new items go right after
// it; see the comment there). Here the items move under one heading per area
// (data-group), finished ones into a Done group that starts collapsed, and
// items with no or an unknown data-group under "New". The filter buttons show
// one status at a time. Without JavaScript the flat list stays as it is.
const IDEA_GROUPS = [
  ['new', 'New'],
  ['safety', 'Safety & fixes'],
  ['basics', 'Radio basics'],
  ['digital', 'Digital modes'],
  ['dv', 'Digital voice & networks'],
  ['rxonly', 'Receive-only decoders'],
  ['operating', 'Operating: POTA/SOTA, contests, Field Day, fox, emergency'],
  ['maps', 'Maps, weather and APRS'],
  ['apps', 'Apps & UI'],
  ['network', 'Network, Wi-Fi and updates'],
  ['pc', 'PC tools & this site'],
  ['hardware', 'Hardware add-ons and other radios'],
];
let ideaFilter = 'all';

function setupIdeas() {
  const list = document.getElementById('idea-list');
  if (!list) return;
  const items = $$('li.idea', list);
  const known = new Set(IDEA_GROUPS.map(([k]) => k));
  const box = document.createElement('div');
  box.className = 'idea-groups';
  box.id = 'idea-groups';
  const makeList = () => { const ul = document.createElement('ul'); ul.className = 'ideas'; return ul; };
  const groups = new Map();
  for (const [key, name] of IDEA_GROUPS) {
    const sec = document.createElement('section');
    sec.className = 'idea-group';
    sec.dataset.group = key;
    const h = document.createElement('h3');
    h.id = `ideas-${key}`;
    h.textContent = name;
    sec.setAttribute('aria-labelledby', h.id);
    const ul = makeList();
    sec.append(h, ul);
    groups.set(key, { sec, ul });
    box.append(sec);
  }
  const done = document.createElement('details');
  done.className = 'idea-group idea-done';
  done.dataset.group = 'done';
  const sum = document.createElement('summary');
  const dh = document.createElement('h3');
  dh.id = 'ideas-done';
  sum.append(dh);
  const dul = makeList();
  done.append(sum, dul);
  box.append(done);
  for (const li of items) {
    if (li.dataset.status === 'done') { dul.append(li); continue; }
    const g = known.has(li.dataset.group) ? li.dataset.group : 'new';
    groups.get(g).ul.append(li);
  }
  dh.textContent = `Done (${dul.children.length})`;
  list.after(box);
  list.hidden = true;

  const bar = document.getElementById('idea-filter');
  if (!bar) return;
  const buttons = $$('button[data-filter]', bar);
  const apply = () => {
    for (const b of buttons) b.setAttribute('aria-pressed', String(b.dataset.filter === ideaFilter));
    for (const li of $$('li.idea', box)) li.hidden = ideaFilter !== 'all' && li.dataset.status !== ideaFilter;
    for (const sec of $$('.idea-group', box)) sec.hidden = !sec.querySelector('li.idea:not([hidden])');
    if (ideaFilter === 'done') done.open = true;
    countIdeas();
  };
  buttons.forEach((b) => b.addEventListener('click', () => { ideaFilter = b.dataset.filter; apply(); }));
  bar.hidden = false;
  apply();
}

function countIdeas() {
  const sec = document.getElementById('ideas');
  const out = document.getElementById('idea-count');
  if (!sec || !out) return;
  const all = sec.querySelectorAll('li.idea[data-status]');
  const n = (st) => sec.querySelectorAll(`li.idea[data-status="${st}"]`).length;
  const fixes = n('fix') ? `, ${n('fix')} being fixed` : '';
  const shown = ideaFilter === 'all' ? '' : ` Showing ${n(ideaFilter)}.`;
  out.textContent = `${all.length} items: ${n('done')} added${fixes}, ${n('wip')} in progress, ${n('plan')} planned.${shown}`;
}

$('#theme-btn').addEventListener('click', toggleTheme);
darkMq.addEventListener('change', labelTheme);
labelTheme();
setupNav();
setupReveal();
setupSlides();
setupCarousel();
setupLightbox();
setupTabs();
showVersion();
showRelease();
setupIdeas();
countIdeas();
