// The web installer's page: wires site/install/js/pipeline.js and card.js to the
// buttons. Everything runs in this tab; the only network requests are for
// this site's own card/ files, made when the page loads.
import { build } from './pipeline.js';
import { checkPackage, SetupError } from './ic705.js';
import { loadRelease, zipParts, planCard, writeCard, backupCard } from './card.js';

const $ = (id) => document.getElementById(id);
const state = { release: null, name: null, data: null, result: null };

const WHAT = {
  'BOOT.BIN': "ShackBox's boot stage", 'APP.BIN': 'ShackBox', 'DSPPROG.BIN': "ShackBox's DSP program",
  'WORLD.MAP': 'the world map', 'SPLASH.BMP': 'the start screen picture',
  'FPGATEST.BIN': "the FPGA the radio loads: ShackBox's own, built from VA3BPF's Open705 design with our fixes (MIT)",
  'VA3BPF.BIN': "a spare: VA3BPF's original Open705 FPGA, for comparison testing; to use it, copy it over FPGATEST.BIN",
  'SHA256SUMS.txt': 'checksums of the files above',
  '705SDB40.dat': "the hook package (Icom's + our hook; do not share)",
};

function say(el, text, cls) {
  el.textContent = text;
  el.className = 'status' + (cls ? ' ' + cls : '');
}
function showError(el, e) {
  el.hidden = !e;
  el.textContent = e ? (e instanceof SetupError ? '' : 'Unexpected error: ') + e.message : '';
}
function logTo(list) {
  return (text) => {
    const li = document.createElement('li');
    li.textContent = text.trim();
    list.appendChild(li);
  };
}
const size = (n) => (n >= 1e6 ? (n / 1e6).toFixed(1) + ' MB' : n >= 1e3 ? (n / 1e3).toFixed(1) + ' kB' : n + ' bytes');
const cardPath = (rel) => '\\' + rel.replace(/\//g, '\\');

function updateMake() {
  const untested = !$('untested').hidden;
  $('make').disabled = !(state.release && state.data && (!untested || $('untested-ok').checked));
}

// ---------------------------------------------------------------- the release's own files

async function fetchBytes(p) {
  const r = await fetch('../card/' + p, { cache: 'no-cache' });
  return r.ok ? new Uint8Array(await r.arrayBuffer()) : null;
}
async function fetchText(p) {
  const b = await fetchBytes(p);
  return b === null ? null : new TextDecoder().decode(b);
}

/** The version this page installs, at the top, before the big files are here. */
async function showVersion() {
  const v = ((await fetchText('VERSION.txt').catch(() => null)) || '').trim();
  if (/^[0-9A-Za-z.+-]{1,40}$/.test(v)) $('installs-version').textContent = v;
}

async function initRelease() {
  try {
    state.release = await loadRelease(fetchBytes, fetchText);
    say($('release-status'), `ShackBox release files: loaded and checked (ShackBox ${state.release.version}). ` +
      'You can go offline now.', 'ok');
    $('splash-release-row').hidden = !state.release.splash;
  } catch (e) {
    say($('release-status'), e.noRelease
      ? 'This site has no ShackBox release files yet, so it cannot make a card. Use the release zip and ' +
        'shackbox-setup instead (INSTALL.md).'
      : 'ShackBox release files: ' + e.message, 'bad');
  }
  updateMake();
}

// ---------------------------------------------------------------- step 1

/** The tick box for an untested package (setup's --untested), named for @info, unticked. */
function showUntested(info) {
  for (const el of document.querySelectorAll('.untested-name')) el.textContent = `${info.name} (version ${info.version})`;
  $('untested-j').hidden = info.region !== 'J';
  $('untested-e').hidden = info.region === 'J';
  $('untested-ok').checked = false;
  $('untested').hidden = false;
}

async function checkPicked() {
  state.result = null;
  $('results').hidden = true; $('results-wait').hidden = false;
  showError($('error'), null);
  const f = $('pkg').files[0];
  if (!f) { state.data = null; updateMake(); return; }
  say($('pkg-status'), `Reading ${f.name}...`);
  state.name = f.name;
  state.data = new Uint8Array(await f.arrayBuffer());
  try {
    const info = await checkPackage(f.name, state.data, { untestedOk: true });
    if (info.tested) {
      $('untested').hidden = true;
      say($('pkg-status'), `${info.name}, version ${info.version} (export): known, SHA-256 ${info.sha256}. ` +
        'Go on to step 2.', 'ok');
    } else {
      showUntested(info);
      say($('pkg-status'), `${info.name}, version ${info.version}: UNTESTED (checked on a computer, not yet ` +
        'installed on a radio with ShackBox). Read the box above.', 'bad');
    }
  } catch (e) {
    state.data = null;
    $('untested').hidden = true;
    say($('pkg-status'), e.message, 'bad');
  }
  updateMake();
}

// ---------------------------------------------------------------- step 2

async function splashChoice() {
  const v = document.querySelector('input[name=splash]:checked').value;
  if (v === 'release' && state.release.splash) return ['SPLASH.BMP', state.release.splash];
  if (v === 'own') {
    const f = $('splash-file').files[0];
    if (!f) throw new SetupError('pick your own BMP picture, or choose "None" for the start screen');
    return [f.name, new Uint8Array(await f.arrayBuffer())];
  }
  return null;
}

async function make() {
  const log = $('log');
  log.textContent = '';
  showError($('error'), null);
  $('results').hidden = true; $('results-wait').hidden = false;
  $('make').disabled = true;
  try {
    state.result = await build({
      name: state.name, data: state.data, release: state.release, splash: await splashChoice(),
      opts: { untestedOk: !$('untested').hidden && $('untested-ok').checked }, log: logTo(log),
    });
    logTo(log)('Done: the files are ready for the card (step 3).');
    showResults();
  } catch (e) {
    showError($('error'), e);
    logTo(log)('Stopped: nothing was made.');
  } finally {
    updateMake();
  }
}

function showResults() {
  const tbody = $('files').querySelector('tbody');
  tbody.textContent = '';
  for (const [rel, d] of state.result.files) {
    const leaf = rel.split('/').pop();
    const tr = document.createElement('tr');
    const what = leaf.toLowerCase().endsWith('.dat') && leaf !== state.result.datName
      ? 'your own package, to go back to stock' : WHAT[leaf] || '';
    for (const t of [cardPath(rel), size(d.length), what]) {
      const td = document.createElement('td'); td.textContent = t; tr.appendChild(td);
    }
    tbody.appendChild(tr);
  }
  $('write-log').textContent = '';
  showError($('write-error'), null);
  $('results').hidden = false; $('results-wait').hidden = true;
  $('step3-h').scrollIntoView({ behavior: 'smooth', block: 'start' });
}

// ---------------------------------------------------------------- step 3

function download() {
  const blob = new Blob(zipParts(state.result.files), { type: 'application/zip' });
  const url = URL.createObjectURL(blob);
  const a = document.createElement('a');
  a.href = url;
  a.download = 'ShackBox-card-IC-705.zip';
  document.body.appendChild(a);
  a.click();
  a.remove();
  setTimeout(() => URL.revokeObjectURL(url), 60000);
}

/** The whole card copied to a folder on this computer, before anything is written. */
async function backup() {
  const log = logTo($('backup-log'));
  $('backup-log').textContent = '';
  showError($('backup-error'), null);
  $('backup').disabled = true;
  try {
    log('First window: pick the SD card (its top folder).');
    const card = await window.showDirectoryPicker({ id: 'shackbox-card', mode: 'read' });
    $('backup-to').hidden = false;      // a second click: a browser opens one window a click
    const dest = await new Promise((done, stop) => {
      $('backup-to').onclick = () => window.showDirectoryPicker({ id: 'shackbox-backup', mode: 'readwrite' }).then(done, stop);
    });
    $('backup-to').hidden = true;
    const day = new Date();
    const two = (n) => String(n).padStart(2, '0');
    const name = `ShackBox-card-backup-${day.getFullYear()}-${two(day.getMonth() + 1)}-${two(day.getDate())}`;
    log(`Copying ${card.name || 'the card'}...`);
    const r = await backupCard(card, dest, name, log);
    log(`Done: ${r.files} files, ${size(r.bytes)}, in the folder ${r.folder}. Every file was read back and matches.`);
  } catch (e) {
    if (e.name === 'AbortError') log('Stopped: no folder picked. Nothing was copied.');
    else showError($('backup-error'), e);
  } finally {
    $('backup-to').hidden = true;
    $('backup').disabled = false;
  }
}

async function writeToCard() {
  const log = logTo($('write-log'));
  $('write-log').textContent = '';
  showError($('write-error'), null);
  let root;
  try {
    root = await window.showDirectoryPicker({ id: 'shackbox-card', mode: 'readwrite' });
  } catch (e) {
    if (e.name !== 'AbortError') showError($('write-error'), e);
    return;
  }
  $('write').disabled = true;
  try {
    log(`The folder: ${root.name || '(the drive)'}${root.name && root.name.toUpperCase() === 'IC-705' ? ' (the IC-705 folder itself)' : ''}`);
    if (root.requestPermission) {
      const p = await root.requestPermission({ mode: 'readwrite' });
      if (p !== 'granted') throw new SetupError('the browser was not allowed to write there; nothing written');
    }
    const steps = await planCard(root, state.result.files);
    for (const s of steps) log(`${s.state.padEnd(8)} ${cardPath(s.rel)} (${size(s.data.length)})`);
    const replace = steps.filter((s) => s.state === 'replace').map((s) => cardPath(s.rel));
    if (replace.length && !window.confirm(`${replace.length} file(s) on the card will be replaced:\n${replace.join('\n')}\n\nReplace them?`)) {
      throw new SetupError('not replacing files already on the card; nothing written');
    }
    log('Writing and reading back...');
    await writeCard(root, steps, log);
    log('Every file read back and matches; \\IC-705\\SHA256SUMS.txt lists them. Eject the card safely, then step 4.');
  } catch (e) {
    showError($('write-error'), e);
  } finally {
    $('write').disabled = false;
  }
}

// ---------------------------------------------------------------- start

$('pkg').addEventListener('change', checkPicked);
$('untested-ok').addEventListener('change', updateMake);
$('make').addEventListener('click', make);
$('download').addEventListener('click', download);
$('write').addEventListener('click', writeToCard);
$('backup').addEventListener('click', backup);
$('splash-file').addEventListener('change', () => { $('splash-own').checked = true; });
if (!('showDirectoryPicker' in window)) { $('fsa').hidden = true; $('backup-fsa').hidden = true; $('backup-no-fsa').hidden = false; $('no-fsa').hidden = false; }
showVersion();
initRelease();
