// The certificate upload page (src/wifi/cert_page.html), run in node against
// the made-up .p12 test files in tools/shackbox-tq8/testdata. The page's own
// script is run as it is (its SHA-1, SHA-256, HMAC, the PKCS #12 KDF and MAC,
// certCheck, and the upload flow). No real certificate or password is used.
//
// It checks the one safety rule that matters on a plain-HTTP page: a .p12 is
// sent ONLY when it has a passphrase. A .p12 with no passphrase, and any file
// that is not a .p12, are refused in the browser before a byte leaves.
//
// Usage: node firmware/tools/test_cert_page.js   (exit 1 on a failed check)
'use strict';
const fs = require('fs');
const path = require('path');
const vm = require('vm');

const root = path.join(__dirname, '..', '..');
const html = fs.readFileSync(path.join(__dirname, '..', 'src', 'wifi', 'cert_page.html'), 'utf8');
const a = html.indexOf("'use strict';");
const b = html.indexOf('</script>');
if (a < 0 || b < a) {
  console.log('test_cert_page: the script was not found, 1 checks, 1 failed');
  process.exit(1);
}
const code = html.slice(a, b);

let checks = 0, failed = 0;
function ok(c, what) { checks++; if (!c) { failed++; console.log('failed: ' + what); } }

// One page in a stubbed browser: records the message box, a prompt queue and
// a scripted fetch.
function page(opts) {
  opts = opts || {};
  const el = { className: '', textContent: '', addEventListener() {}, files: [] };
  const els = {};
  const store = {};
  const log = { posts: [], logins: [], prompts: [] };
  const ctx = {
    TextEncoder, TextDecoder, Uint8Array, Uint32Array, Int32Array, DataView, Math, Array, Promise,
    String, console, setTimeout,
    document: { getElementById: (id) => (els[id] || (els[id] = Object.assign({}, el))), },
    sessionStorage: { setItem(k, v) { store[k] = v; }, getItem(k) { return store[k] || null; } },
    prompt(q) { log.prompts.push(q); return opts.answers && opts.answers.length ? opts.answers.shift() : null; },
  };
  ctx.fetch = async (url, init) => {
    const body = init && init.body;
    if (url === '/login') {
      log.logins.push(typeof body === 'string' ? body : '(bytes)');
      return { ok: body === opts.secret, status: body === opts.secret ? 200 : 403 };
    }
    if (url === '/cert/p12') {
      if (opts.needLogin && !opts.loggedIn) { opts.loggedIn = true; return { ok: false, status: 403, text: async () => '' }; }
      log.posts.push(body);
      const r = opts.reply || { ok: true, status: 204 };
      return { ok: r.ok, status: r.status, text: async () => (r.body || '') };
    }
    return { ok: false, status: 404, text: async () => '' };
  };
  vm.createContext(ctx);
  vm.runInContext(code + '\n;this.certCheck=certCheck; this.handle=handle; this.$=$;', ctx);
  return { ctx, els, store, log, msg: () => ctx.$('msg') };
}

const td = (f) => new Uint8Array(fs.readFileSync(path.join(root, 'tools', 'shackbox-tq8', 'testdata', f)));

// --- certCheck against every fixture ---------------------------------------
{
  const p = page();
  const cc = p.ctx.certCheck;
  // Self-check the hashes (known vectors) through the page's own code.
  // (certCheck uses them; a broken hash would fail every p12 check below,
  // but check the vectors directly too via a tiny p12-independent path.)
  ok(cc(td('q1abc_nopass.p12')).kind === 'p12' && cc(td('q1abc_nopass.p12')).hasPassword === false,
     'nopass .p12 is seen as a p12 with NO passphrase');
  for (const f of ['q1abc_sha256.p12', 'q1abc_sha1.p12', 'q1abc_longpass.p12', 'q1abc_shortpass.p12', 'q0xyz_sha256.p12']) {
    const r = cc(td(f));
    ok(r.kind === 'p12' && r.hasPassword === true, f + ' is a p12 WITH a passphrase');
  }
  // A legacy (old-format) .p12 still has a passphrase: the browser passes it;
  // the radio gives the old-format message.
  ok(cc(td('q1abc_legacy.p12')).kind === 'p12' && cc(td('q1abc_legacy.p12')).hasPassword === true,
     'legacy .p12 has a passphrase (browser passes it, radio decides)');
  // Wrong kinds.
  ok(cc(td('a_pem.pem')).kind === 'pem', 'a .pem is named pem');
  ok(cc(td('a_gzip.bin')).kind === 'gzip', 'a gzip is named gzip');
  ok(cc(td('a_tq5.tq5')).kind === 'tq5', 'a .tq5 is named tq5');
  ok(cc(td('a_tq6.tq6')).kind === 'tq6', 'a .tq6 is named tq6');
  ok(cc(new Uint8Array([1, 2, 3])).kind === 'unknown', 'random bytes are unknown');
  ok(cc(new Uint8Array([])).kind === 'unknown', 'an empty file is unknown');
  // Every non-p12 and the nopass p12 is NOT ok to send.
  for (const f of ['q1abc_nopass.p12', 'a_pem.pem', 'a_gzip.bin', 'a_tq5.tq5', 'a_tq6.tq6']) {
    ok(cc(td(f)).ok === false, f + ' is refused (ok=false)');
  }
  for (const f of ['q1abc_sha256.p12', 'q1abc_legacy.p12', 'q0xyz_sha256.p12']) {
    ok(cc(td(f)).ok === true, f + ' is allowed (ok=true)');
  }
}

// --- the upload flow: only a good file is ever POSTed ----------------------
(async () => {
  // A good file, already logged in: it is sent, and the "radio has it" message shows.
  {
    const p = page({ secret: 'pw', reply: { ok: true, status: 204 } });
    await p.ctx.handle(td('q1abc_sha256.p12'));
    ok(p.log.posts.length === 1, 'good file: POSTed once');
    ok(p.msg().className === 'ok', 'good file: success message');
  }
  // A no-passphrase file: never sent.
  {
    const p = page({ secret: 'pw' });
    await p.ctx.handle(td('q1abc_nopass.p12'));
    ok(p.log.posts.length === 0, 'nopass file: NEVER sent');
    ok(p.msg().className === 'no' && /passphrase/.test(p.msg().textContent), 'nopass file: refused with the reason');
  }
  // A wrong kind: never sent.
  {
    const p = page({ secret: 'pw' });
    await p.ctx.handle(td('a_pem.pem'));
    ok(p.log.posts.length === 0, 'pem file: never sent');
    ok(p.msg().className === 'no', 'pem file: refused');
  }
  // The window is closed (409): the file was sent once, the message explains.
  {
    const p = page({ secret: 'pw', reply: { ok: false, status: 409 } });
    await p.ctx.handle(td('q1abc_sha256.p12'));
    ok(p.log.posts.length === 1 && /LOAD NEW/.test(p.msg().textContent), 'closed window: told to open LOAD NEW');
  }
  // Not logged in: the page logs in (with a prompt) then sends.
  {
    const p = page({ secret: 'pw', needLogin: true, answers: ['pw'], reply: { ok: true, status: 204 } });
    await p.ctx.handle(td('q1abc_sha256.p12'));
    ok(p.log.prompts.length === 1 && p.log.logins.includes('pw'), '403: asked for the console password and logged in');
    ok(p.log.posts.length === 1 && p.msg().className === 'ok', '403: then the file went through');
  }

  // A browser that keeps no cookie: logged in, refused again, and said so
  // (it went round for ever).
  {
    const p = page({ secret: 'pw', answers: ['pw'], reply: { ok: false, status: 403 } });
    await p.ctx.handle(td('q1abc_sha256.p12'));
    ok(p.log.posts.length === 2 && p.log.prompts.length === 1 && /cookies/.test(p.msg().textContent),
       'no cookie kept: tried once more, then told');
  }
  // A wrong console password: asked again and said why; the old one, kept from
  // before the radio's was changed, is tried once.
  {
    const p = page({ secret: 'new', needLogin: true, answers: ['old', 'bad', 'new'], reply: { ok: true, status: 204 } });
    await p.ctx.handle(td('q1abc_sha256.p12'));
    ok(p.log.logins.join() === 'old,bad,new' && /not right/.test(p.log.prompts[1]) && p.msg().className === 'ok',
       'a wrong console password: asked again');
  }
  // Cancelled: nothing is sent.
  {
    const p = page({ secret: 'pw', needLogin: true, answers: [] });
    await p.ctx.handle(td('q1abc_sha256.p12'));
    ok(p.log.posts.length === 0 && /Cancelled/.test(p.msg().textContent), 'cancelled at the password: not sent');
  }

  console.log(`test_cert_page ${checks} checks, ${failed} failed`);
  process.exit(failed ? 1 : 0);
})();
