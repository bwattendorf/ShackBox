"""A stand-in for the radio's web server, to look at its main page (src/wifi/web_page.html) without a
radio: python3 tools/fake_radio_web.py src/wifi/web_page.html 8791, then http://127.0.0.1:8791/. Made-up
signals; what the page asked is at /posts."""
import sys, math, random, struct, time, json, threading
from http.server import ThreadingHTTPServer, BaseHTTPRequestHandler
from urllib.parse import urlparse, parse_qs
page, port = open(sys.argv[1], 'rb').read(), int(sys.argv[2])
st = dict(af=120, rf=255, sql=40, mode=1, fil=1, fils=5, agc=1, agc_ok=1, pre=0, pre_ok=1, att_ok=1, nb=1, nb_ok=1, nr=1, nr_ok=1,
          notch=0, notch_ok=1, rit_on=0, rit=0, ovf=0, open=1)
R = dict(hz=14205000, span=100); posts = []; sent = [0]
def tiles():
    out = bytearray()
    for r in range(17):
        for c in range(15):
            v = 0x0841 + (c * 2 << 5) + r
            px = b''.join(bytes([128 + 126]) + struct.pack('<H', v) for _ in range(4))
            out += bytes([c, r]) + struct.pack('<H', len(px)) + px
    return bytes(out)
class H(BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.0'
    def log_message(self, *a): pass
    def a(self, code, body=b'', t='text/plain'):
        self.send_response(code); self.send_header('Content-Type', t); self.end_headers(); self.wfile.write(body)
    def do_POST(self):
        u = urlparse(self.path); q = {k: v[0] for k, v in parse_qs(u.query).items()}
        n = int(self.headers.get('Content-Length') or 0); body = self.rfile.read(n).decode()
        posts.append((u.path, q if u.path != '/ui' else body))
        if u.path == '/station/tune':
            if 'hz' in q: R['hz'] = int(q['hz'])
            if 'khz' in q: R['span'] = int(q['khz'])
        if u.path == '/panel/set': st[q['k']] = int(q['v'])
        if u.path == '/ptt/hello': return self.a(200, b'{"on":0,"lk":1}', 'application/json')
        self.a(204)
    def do_GET(self):
        p = urlparse(self.path).path
        if p == '/': return self.a(200, page, 'text/html; charset=utf-8')
        if p == '/posts': return self.a(200, json.dumps(posts).encode())
        if p == '/panel.json': return self.a(200, json.dumps(st).encode())
        if p == '/panel/pages': return self.a(200, '\n'.join('SET,FUNCTION,DISPLAY,CONNECTORS,WIFI,SD CARD,TIME,DV SET,DV GW,NET VOICE,FT8,WSPR,APRS,HAMCLOCK,SAT,POTA,SCANNER,MEMORY,METER,GPS,KEYER,VOICE TX,RECORD,THEME,BATTERY,SPEECH,CALL HISTORY,WINLINK,BBS,PSK,RTTY,MENU DV,MENU DIGITAL,MENU FIELD'.split(',')).encode())
        try:
            if p == '/screen':
                if 's=0&t=0' in self.path or sent[0]: time.sleep(1); return self.a(204)
                sent[0] = 1; return self.a(200, tiles())
            if p == '/stream':
                self.a(200, b'event: hello\ndata: 1 ab12\n\nevent: led\ndata: 1 0 1 0\n\ndata: ShackBox%20ready%0Aic705> \n\n', 'text/event-stream')
                while 1: self.wfile.write(b': ping\n\n'); self.wfile.flush(); time.sleep(1)
            if p == '/station/live':
                self.a(200, b'', 'application/octet-stream'); k = 0; r = random.Random(3)
                sig = [(r.random(), r.random() * 150 + 40, r.random() * .004 + .002) for _ in range(14)]
                while 1:
                    k += 1; sp = R['span'] * 1000; lo = R['hz'] - sp // 2
                    b = bytes(int(max(0, min(255, 28 + r.random() * 16 + sum(a * math.exp(-((i / 475 - x) / w) ** 2) * (.6 + .4 * math.sin(k / 5 + x * 40)) for x, a, w in sig)))) for i in range(475))
                    self.wfile.write(struct.pack('<4sIIIHBBbBHHBBHHHBBBBH', b'SBX\2', R['hz'], lo, lo + sp, k & 65535, st['mode'], 2 | 4 | 8, int(-3 + 9 * math.sin(k / 9)), 87, 475, 0, 0, 1, 13780, 0, 0, 50, 100, 0, 1, 0) + b); self.wfile.flush(); time.sleep(.12)
        except OSError: return
        self.a(404)
ThreadingHTTPServer(('127.0.0.1', port), H).serve_forever()
