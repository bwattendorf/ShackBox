// APRS message parsing and conversation threads for the radio's Wi-Fi
// page, the browser twin of crates/aprs msg.rs + msgbox.rs. Pure, no
// outside request: it groups whatever message records it is handed (on
// the radio, from a small JSON feed; here, mock data). MIT. Rules in our
// own words from the APRS Protocol Reference 1.0.1 ch. 14 and WB4APR's
// reply-ack note (see docs/PROVENANCE.md). Nothing here transmits.
(function (root) {
  'use strict';

  var ADDR = 9; // the addressee field is 9 characters, space padded
  var GROUPS = ['ALL', 'QST', 'CQ'];

  function printable(s) {
    for (var i = 0; i < s.length; i++) {
      var c = s.charCodeAt(i);
      if (c < 0x20 || c > 0x7e) return false;
    }
    return true;
  }

  // A message number: 1..5 letters or digits, case kept.
  function isNumber(s) {
    return s.length >= 1 && s.length <= 5 && /^[0-9A-Za-z]+$/.test(s);
  }

  // The reply part after '}': '' (capable) or AA (acks our AA).
  function replyField(s) {
    if (s === '') return { kind: 'capable' };
    if (isNumber(s)) return { kind: 'ack', ack: s };
    return null;
  }

  // A number field after '{' (or after ack/rej): MM, MM} or MM}AA.
  function numberField(s) {
    var i = s.indexOf('}');
    if (i < 0) return isNumber(s) ? { id: s, reply: { kind: 'none' } } : null;
    var mm = s.slice(0, i);
    if (!isNumber(mm)) return null;
    var rep = replyField(s.slice(i + 1));
    return rep ? { id: mm, reply: rep } : null;
  }

  function chomp(s) {
    return s.replace(/[\r\n]+$/, '');
  }

  // Parse an APRS ':' info field. Returns null for anything that is not a
  // well-formed message field. Never throws.
  function parseInfo(info) {
    if (typeof info !== 'string') return null;
    if (info.charAt(0) !== ':' || info.charAt(1 + ADDR) !== ':') return null;
    var raw = info.slice(1, 1 + ADDR);
    if (!printable(raw) || raw.indexOf(':') >= 0) return null;
    var addressee = raw.replace(/ +$/, '');
    if (addressee === '') return null;
    var body = chomp(info.slice(2 + ADDR));

    var tele = ['PARM.', 'UNIT.', 'EQNS.', 'BITS.'];
    for (var t = 0; t < tele.length; t++) {
      if (body.indexOf(tele[t]) === 0) {
        return { addressee: addressee, kind: 'telemetry', which: tele[t].slice(0, 4), text: body.slice(5) };
      }
    }
    if (addressee.indexOf('BLN') === 0) {
      var rest = addressee.slice(3);
      if (rest.length >= 1 && rest.charAt(0) >= '0' && rest.charAt(0) <= '9' && rest.length <= 6) {
        return { addressee: addressee, kind: 'bulletin', line: rest.charAt(0), group: rest.slice(1), text: body };
      }
      if (rest.length === 1 && rest >= 'A' && rest <= 'Z') {
        return { addressee: addressee, kind: 'announcement', letter: rest, text: body };
      }
    }
    if (addressee.indexOf('NWS-') === 0) {
      return { addressee: addressee, kind: 'nws', name: addressee.slice(4), text: body };
    }
    var tags = [['ack', 'ack'], ['rej', 'rej']];
    for (var k = 0; k < tags.length; k++) {
      if (body.indexOf(tags[k][0]) === 0) {
        var nf = numberField(body.slice(3));
        if (nf) return { addressee: addressee, kind: tags[k][1], id: nf.id, reply: nf.reply };
      }
    }
    var b = body.lastIndexOf('{');
    if (b >= 0) {
      var f = numberField(body.slice(b + 1));
      if (f) return { addressee: addressee, kind: 'message', text: body.slice(0, b), id: f.id, reply: f.reply };
    }
    return { addressee: addressee, kind: 'message', text: body, id: null, reply: { kind: 'none' } };
  }

  // Upper-case callsign without a trailing -0 (SSID 0 is no SSID), as the
  // library compares them.
  function normCall(s) {
    s = (s || '').toUpperCase();
    return s.replace(/-0$/, '');
  }

  function isGroup(addressee) {
    return GROUPS.indexOf(normCall(addressee)) >= 0;
  }

  // Build conversation threads from message records. Each record:
  //   { src, info, at, outgoing, state, tries, unread }
  // src is the sender's callsign; info the ':' field; at a number (ms or
  // unix); outgoing true for our own sends. state/tries/unread are
  // optional (outgoing state 'queued'|'waiting'|'acked'|'rejected'|
  // 'gaveup'|'cancelled'|'done'; incoming unread bool).
  // `me` is our callsign. Direct messages only: bulletins, announcements
  // and ALL/QST/CQ group messages are left out. Returns threads newest
  // activity first; each thread's items oldest first (by `at`, then the
  // record's order).
  function buildThreads(records, me) {
    me = normCall(me);
    var byWho = {};
    var order = [];
    for (var i = 0; i < records.length; i++) {
      var r = records[i];
      var m = parseInfo(r.info);
      if (!m || m.kind !== 'message') continue;
      if (isGroup(m.addressee)) continue;
      var who;
      if (r.outgoing) {
        who = normCall(m.addressee);
      } else {
        if (normCall(m.addressee) !== me) continue; // not to us
        who = normCall(r.src);
      }
      if (!who) continue;
      if (!byWho[who]) { byWho[who] = []; order.push(who); }
      byWho[who].push({
        outgoing: !!r.outgoing,
        text: m.text,
        id: m.id,
        at: r.at || 0,
        seq: i,
        unread: !r.outgoing && r.unread !== false,
        state: r.outgoing ? (r.state || 'queued') : null,
        tries: r.tries || 0
      });
    }
    var threads = order.map(function (who) {
      var items = byWho[who].slice().sort(function (a, b) {
        return a.at - b.at || a.seq - b.seq;
      });
      var newest = 0, unread = 0;
      for (var j = 0; j < items.length; j++) {
        if (items[j].at > newest) newest = items[j].at;
        if (items[j].unread) unread++;
      }
      return { who: who, items: items, unread: unread, newest: newest };
    });
    threads.sort(function (a, b) { return b.newest - a.newest; });
    return threads;
  }

  var api = { parseInfo: parseInfo, buildThreads: buildThreads, normCall: normCall, isGroup: isGroup };
  if (typeof module !== 'undefined' && module.exports) module.exports = api; else root.aprsmsg = api;
})(typeof self !== 'undefined' ? self : this);
