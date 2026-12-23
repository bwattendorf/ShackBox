// The web page's PTT login (src/wifi/web_page.html, pttHello/pttDown), run
// in node against a made-up radio: #107 (2026-12-23 review) found that a
// tab logged in by the 8-hour cookie has no password, so the PTT key made
// from it is refused and the PTT key silently did nothing. Now a press
// whose login is refused asks for the password once and logs in again;
// that press never keys (the operator may have let go while asked), the
// next one does. The page's own script is run as it is (the part from the
// SHA-256/HMAC helpers to the PTT key's handlers); the fake radio checks
// the login with the page's own HMAC (crypto itself: web/test/webptt.test.js).
// Usage: node tools/test_web_ptt_login.js   (exit 1 on a failed check)
'use strict';
const fs = require('fs');
const path = require('path');
const vm = require('vm');

const html = fs.readFileSync(path.join(__dirname, '..', 'src', 'wifi', 'web_page.html'), 'utf8');
const a = html.indexOf('const W=(()=>{');
const b = html.indexOf('// ---- the stream');
if (a < 0 || b < a) {
  console.log('test_web_ptt_login: the PTT script not found, 1 checks, 1 failed');
  process.exit(1);
}
const code = html.slice(a, b);

let checks = 0, failed = 0;
function ok(c, what) {
  checks++;
  if (!c) { failed++; console.log('failed: ' + what); }
}

const SECRET = 'made-up-pw';
const SALT = '00112233445566778899aabbccddeeff';

// one page, one made-up radio; pw: the tab's stored password; answers: the prompt's
function page(pw, answers) {
  const radio = { hellos: 0, logins: 0, ok: 0, ops: [], ch: 0 };
  const store = {};
  const prompts = [];
  const key = { style: {}, classList: { add() {}, remove() {} }, addEventListener() {}, setPointerCapture() {} };
  const ctx = {
    TextEncoder, Uint8Array, Uint32Array, DataView, Math, Array, Promise, console,
    setInterval, clearInterval, setTimeout,
    $: () => key,
    addEventListener() {},
    document: { addEventListener() {}, hidden: false },
    sessionStorage: { setItem(k, v) { store[k] = v; }, getItem(k) { return store[k] || null; } },
    prompt(q) { prompts.push(q); return answers.length ? answers.shift() : null; },
    pw,
  };
  ctx.fetch = async (url) => {
    const u = new URL(url, 'http://radio');
    const json = (o) => ({ status: 200, json: async () => o });
    const W = ctx.W;
    if (u.pathname === '/ptt/hello') {
      radio.hellos++;
      radio.ch = (radio.ch + 1) & 0xff;
      radio.chHex = radio.ch.toString(16).padStart(2, '0').repeat(16);
      return json({ on: 1, lk: 0, salt: SALT, ch: radio.chHex });
    }
    if (u.pathname === '/ptt/login') {
      radio.logins++;
      const want = W.hex(W.login(W.key(W.unhex(SALT), SECRET), W.unhex(radio.chHex)));
      radio.ok = u.searchParams.get('r') === want ? 1 : 0;
      return json({ ok: radio.ok });
    }
    if (u.pathname === '/ptt/cmd') {
      const op = +u.searchParams.get('o'), n = +u.searchParams.get('c');
      const k = W.key(W.unhex(SALT), SECRET);
      const good = radio.ok && u.searchParams.get('m') === W.hex(W.mac(k, W.unhex(radio.chHex), n, op));
      radio.ops.push(good ? op : 'bad' + op);
      return json({ ok: good ? 1 : 0 });
    }
    return { status: 404, json: async () => ({}) };
  };
  vm.createContext(ctx);
  // the page's `let`/`const` stay in the script's scope: hand out what the test drives
  vm.runInContext(code + '\n;this.W=W; this.pttDown=pttDown; this.pttUp=pttUp; this.pttHello=pttHello;' +
                  'this.state=()=>ptt; this.pwNow=()=>pw;', ctx);
  return { ctx, radio, store, prompts };
}

const settle = async (p) => { for (let i = 0; i < 50; i++) await new Promise((r) => setImmediate(r)); await p.ctx.state().chain; };

(async () => {
  // a cookie login: no password in this tab. The press asks, logs in, does not key
  {
    const p = page('', [SECRET]);
    p.ctx.pttDown();
    await settle(p);
    ok(p.prompts.length === 1, 'cookie tab: the press asks for the password once');
    ok(p.radio.logins === 2 && p.radio.ok === 1, 'cookie tab: logged in after the password');
    ok(!p.radio.ops.includes(1), 'cookie tab: that press never keyed (asked meanwhile)');
    ok(p.store.pw === SECRET && p.ctx.pwNow() === SECRET, 'cookie tab: the password kept for the tab');
    ok(!p.ctx.state().held, 'cookie tab: the key let go after asking');
    p.ctx.pttUp();
    // the next press keys at once, no question
    p.ctx.pttDown();
    await settle(p);
    p.ctx.pttUp();
    await settle(p);
    ok(p.prompts.length === 1, 'cookie tab: not asked again');
    ok(p.radio.ops.includes(1) && p.radio.ops[p.radio.ops.length - 1] === 2, 'cookie tab: the next press keys and lets go');
    ok(!p.radio.ops.some((o) => typeof o === 'string'), 'cookie tab: every command signed right');
  }
  // the question cancelled: nothing keyed, asked once only
  {
    const p = page('', [null]);
    p.ctx.pttDown();
    await settle(p);
    p.ctx.pttUp();
    await settle(p);
    ok(p.prompts.length === 1, 'cancelled: asked once');
    ok(!p.radio.ops.includes(1), 'cancelled: never keyed');
    ok(p.ctx.state().key === null, 'cancelled: no key');
  }
  // a wrong password typed: asked once per press, never keyed
  {
    const p = page('', ['wrong']);
    p.ctx.pttDown();
    await settle(p);
    p.ctx.pttUp();
    await settle(p);
    ok(p.prompts.length === 1 && p.radio.logins === 2, 'wrong password: one question, one more try');
    ok(!p.radio.ops.includes(1), 'wrong password: never keyed');
  }
  // the tab has the password (typed at the page's login): keys at once, never asks
  {
    const p = page(SECRET, []);
    p.ctx.pttDown();
    await settle(p);
    p.ctx.pttUp();
    await settle(p);
    ok(p.prompts.length === 0, 'password known: never asked');
    ok(p.radio.ops[0] === 1 && p.radio.ops[p.radio.ops.length - 1] === 2, 'password known: keyed, then let go');
  }
  // the page's own hello (not a press) never asks
  {
    const p = page('', [SECRET]);
    await p.ctx.pttHello();
    ok(p.prompts.length === 0, 'the automatic hello never asks');
  }
  console.log(`test_web_ptt_login ${checks} checks, ${failed} failed`);
  process.exit(failed ? 1 : 0);
})();
