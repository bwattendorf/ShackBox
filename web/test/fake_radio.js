// The radio's console for the pages' tests (memories.js's Radio talks to it).
'use strict';
const assert = require('assert');
const mm = require('../memories.js');
// The console: echo, prompt, the two files; pieces of @cut bytes; @old: before rc.3.
function fake(files, o = {}) {
  let out = [], line = '', want = null, got = [], log = o.log || '';
  const say = (s) => { for (let i = 0; i < s.length; i += o.cut || 7) out.push(mm.bytes(s.slice(i, i + (o.cut || 7)))); };
  if (log) say(log);
  function run(l) {
    const a = l.replace(/\x15/g, '').split(' ');
    say(a.join(' ') + '\r\n');
    if (a[0] === 'echo') say(a[1] + '\r\n');
    else if (a[0] === 'get') {
      const d = files[a[1]];
      if (d === undefined) say('error: ' + a[1] + ': file not found\r\n');
      else say(`get ${a[1]} ${d.length} 0 ${d.length}\r\n${d}crc ${o.bad ? '00000000' : mm.crc32(mm.bytes(d))}\r\n`);
    } else if (a[0] === 'put') {
      if (o.old) say('usage: put NAME SIZE CRC [DATE TIME]\r\n');
      else { want = { name: a[1], n: +a[2], crc: a[3] }; got = []; say('ready\r\n'); return; }
    }
    say('ic705> ');
  }
  return {
    files, puts: [],
    async write(b) {
      for (const c of b) {
        if (want) {
          got.push(c);
          if (got.length === want.n) {
            const w = want; want = null;
            assert.strictEqual(mm.crc32(Uint8Array.from(got)), w.crc);
            if (o.refuse) say(`error: ${w.name}: ${o.refuse}; not written\r\nic705> `);
            else {
              files[w.name] = mm.text(Uint8Array.from(got)); this.puts.push(w.name);
              say(`ok ${w.name} ${w.n} bytes written\r\n${o.note ? 'note: ' + o.note + '\r\n' : ''}ic705> `);
            }
          }
        } else if (c === 13) { const l = line; line = ''; run(l); } else line += String.fromCharCode(c);
      }
    },
    async read() { return out.length ? out.shift() : null; },
  };
}
module.exports = fake;
