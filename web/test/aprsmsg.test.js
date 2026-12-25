// node web/test/aprsmsg.test.js
// The Wi-Fi page's APRS message parser and thread grouping (web/aprsmsg.js),
// the browser twin of crates/aprs. Made-up calls only.
'use strict';
const assert = require('assert');
const m = require('../aprsmsg.js');

// ---- parseInfo ----------------------------------------------------------
// A plain numbered message.
let p = m.parseInfo(':W1BAW-9  :hello there{01');
assert.strictEqual(p.kind, 'message');
assert.strictEqual(p.addressee, 'W1BAW-9');
assert.strictEqual(p.text, 'hello there');
assert.strictEqual(p.id, '01');
assert.strictEqual(p.reply.kind, 'none');

// Reply-ack forms.
assert.deepStrictEqual(m.parseInfo(':W1BAW-9  :hi{05}').reply, { kind: 'capable' });
assert.deepStrictEqual(m.parseInfo(':W1BAW-9  :hi{05}03').reply, { kind: 'ack', ack: '03' });

// ack / rej, and "acknowledged" stays a message (not an ack).
assert.strictEqual(m.parseInfo(':W1BAW-9  :ack07').kind, 'ack');
assert.strictEqual(m.parseInfo(':W1BAW-9  :ack07').id, '07');
assert.strictEqual(m.parseInfo(':W1BAW-9  :rej07').kind, 'rej');
assert.strictEqual(m.parseInfo(':W1BAW-9  :acknowledged').kind, 'message');

// Bulletins, announcements, NWS, telemetry.
assert.strictEqual(m.parseInfo(':BLN3     :net at 8').kind, 'bulletin');
assert.strictEqual(m.parseInfo(':BLN4WX   :storm').group, 'WX');
assert.strictEqual(m.parseInfo(':BLNA     :hello all').kind, 'announcement');
assert.strictEqual(m.parseInfo(':NWS-WARN :flood').kind, 'nws');
assert.strictEqual(m.parseInfo(':N0QBF-11 :PARM.Batt').kind, 'telemetry');

// Malformed fields: a short addressee field, no second colon, empty
// addressee, a non-string — all null, never a throw.
assert.strictEqual(m.parseInfo(':W1BAW-9 :too short'), null); // 8-char field
assert.strictEqual(m.parseInfo('no colon'), null);
assert.strictEqual(m.parseInfo(':         :nobody'), null);
assert.strictEqual(m.parseInfo(42), null);
// A bad number field stays part of the text.
let q = m.parseInfo(':W1BAW-9  :price is {not a number');
assert.strictEqual(q.kind, 'message');
assert.strictEqual(q.id, null);
assert.strictEqual(q.text, 'price is {not a number');

// ---- buildThreads -------------------------------------------------------
const ME = 'W1BAW-9';
const recs = [
  { src: 'N0CALL-7', info: ':W1BAW-9  :hi there{01', at: 1000, unread: true },
  { src: ME, info: ':N0CALL-7 :hello back', at: 2000, outgoing: true, state: 'waiting' },
  { src: 'K1ABC-1', info: ':W1BAW-9  :ping{01', at: 3000, unread: true },
  { src: 'N0CALL-7', info: ':W1BAW-9  :how are you{02', at: 4000, unread: true },
  // Left out of threads: a bulletin, an announcement, a group message, and
  // a message to someone else.
  { src: 'N0CALL-7', info: ':BLN1     :club net', at: 1500 },
  { src: 'N0CALL-7', info: ':BLNA     :hello all', at: 1600 },
  { src: 'N0CALL-7', info: ':ALL      :cq cq', at: 1700 },
  { src: 'N0CALL-7', info: ':K9XYZ    :not for us{09', at: 1800 }
];

const th = m.buildThreads(recs, ME);
// Two correspondents; N0CALL-7 most recent (its seq-4 message at 4000).
assert.strictEqual(th.length, 2);
assert.strictEqual(th[0].who, 'N0CALL-7');
assert.strictEqual(th[1].who, 'K1ABC-1');

// N0CALL-7's thread: three items, oldest first, both directions.
const t0 = th[0];
assert.strictEqual(t0.items.length, 3);
assert.deepStrictEqual(t0.items.map((x) => x.at), [1000, 2000, 4000]);
assert.deepStrictEqual(t0.items.map((x) => x.outgoing), [false, true, false]);
assert.strictEqual(t0.items[0].text, 'hi there');
assert.strictEqual(t0.items[1].text, 'hello back');
assert.strictEqual(t0.items[1].state, 'waiting');
// Two unread incoming (the outgoing one never counts).
assert.strictEqual(t0.unread, 2);
assert.strictEqual(th[1].unread, 1);

// A message to another station (K9XYZ) made no thread for us.
assert.strictEqual(th.some((x) => x.who === 'K9XYZ'), false);

// An empty feed yields no threads.
assert.strictEqual(m.buildThreads([], ME).length, 0);

console.log('aprsmsg ok');
