// node web/test/webptt.test.js : checks web/webptt.js against the FIPS
// 180-4 and RFC 4231 vectors and against the values the Rust gate
// (crates/webptt) gives (web/test/webptt.vectors).
'use strict';
const fs = require('fs');
const path = require('path');
const w = require('../webptt.js');
const hex = (b) => Buffer.from(b).toString('hex');
const enc = (s) => new TextEncoder().encode(s);
let fails = 0;
function eq(a, b, what) {
  if (a !== b) { console.log(`FAIL ${what}: ${a} != ${b}`); fails++; }
}
eq(hex(w.sha256(enc('abc'))), 'ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad', 'sha256 abc');
eq(hex(w.sha256(enc(''))), 'e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855', 'sha256 empty');
eq(hex(w.sha256(enc('abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq'))),
  '248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1', 'sha256 448 bits');
eq(hex(w.sha256(new Uint8Array(1000000).fill(97))),
  'cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0', 'sha256 a million a');
eq(hex(w.hmac(new Uint8Array(20).fill(0x0b), [enc('Hi There')])),
  'b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7', 'hmac rfc4231 1');
eq(hex(w.hmac(enc('Jefe'), [enc('what do ya want for nothing?')])),
  '5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843', 'hmac rfc4231 2');
const v = fs.readFileSync(path.join(__dirname, 'webptt.vectors'), 'utf8').trim().split('\n');
const key = w.keyFromPassword(enc('0123456789abcdef'), 'correct horse');
const ch = enc('CHALLENGE-16BYTE');
eq(hex(key), v[0], 'key');
eq(hex(w.loginResponse(key, ch)), v[1], 'login response');
eq(hex(w.commandMac(key, ch, 7, w.OPS.pttOn)), v[2], 'command mac');
if (fails) process.exit(1);
console.log('PASS webptt.js: SHA-256, HMAC and the gate vectors');
