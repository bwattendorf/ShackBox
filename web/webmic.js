// Page side of ShackBox's web microphone (crates/webmic,
// docs/WEB_MIC_DV.md): why the microphone may be off, the resampler to
// 8 kHz, the signed packets, and the browser capture glue. Needs
// web/webptt.js (the session key, HMAC). MIT licence.
//
// Packet (little-endian): "SM", version 1, flags (1: last of the over),
// sequence u32, sample index u32, n u16, n samples i16, then the first 16
// bytes of HMAC-SHA256(key, "SBX-MIC" | challenge | everything before).
(function (root) {
  'use strict';
  const W = (typeof module !== 'undefined' && module.exports) ? require('./webptt.js') : root.webptt;

  const RATE = 8000;
  const MAX_SAMPLES = 1600;
  const FLAG_END = 1;
  const enc = (s) => new TextEncoder().encode(s);

  // ---- why the microphone may be off: {ok, reason}
  // env: { isSecureContext, mediaDevices, protocol, hostname }
  function micAvailability(env) {
    if (!env.isSecureContext) {
      return {
        ok: false,
        reason: 'This page is not a secure page (https), so the browser will not give it the microphone. ' +
          'Use the radio\'s https page, a localhost relay on a computer, or (Chrome) the setting that ' +
          'treats this address as secure. See docs/WEB_MIC_DV.md.',
      };
    }
    if (!env.mediaDevices || typeof env.mediaDevices.getUserMedia !== 'function') {
      return { ok: false, reason: 'This browser has no microphone access (no mediaDevices.getUserMedia).' };
    }
    return { ok: true, reason: '' };
  }

  // The reason a getUserMedia refusal gives, in plain words.
  function refusalText(err) {
    const n = err && err.name;
    if (n === 'NotAllowedError' || n === 'SecurityError') return 'The microphone was refused (by you or the browser\'s settings for this page).';
    if (n === 'NotFoundError' || n === 'OverconstrainedError') return 'No microphone found.';
    if (n === 'NotReadableError') return 'The microphone is in use by another program or could not be opened.';
    return 'The microphone could not be opened' + (n ? ' (' + n + ')' : '') + '.';
  }

  // ---- the resampler: any input rate to 8 kHz, a Hann-windowed sinc
  // low-pass at 3.6 kHz evaluated at each output instant. Float in
  // (-1..1), Int16Array out.
  function Resampler(inRate, opts) {
    opts = opts || {};
    this.ratio = inRate / RATE;                     // input samples per output sample
    this.cut = (opts.cutHz || 3600) / inRate;       // cycles per input sample
    this.half = Math.ceil(8 * Math.max(1, this.ratio)); // kernel half width, input samples
    this.hist = new Float32Array(0);                // input kept for the kernel
    this.t = this.half;                              // next output's position in hist
  }
  Resampler.prototype.kernel = function (x) {
    if (x === 0) return 2 * this.cut;
    const w = 0.5 + 0.5 * Math.cos(Math.PI * x / (this.half + 1));
    return Math.sin(2 * Math.PI * this.cut * x) / (Math.PI * x) * w;
  };
  Resampler.prototype.push = function (input) {
    const h = new Float32Array(this.hist.length + input.length);
    h.set(this.hist); h.set(input, this.hist.length);
    const out = [];
    while (this.t + this.half < h.length) {
      const c = Math.floor(this.t), f = this.t - c;
      let acc = 0;
      for (let k = -this.half; k <= this.half; k++) {
        const i = c + k;
        if (i >= 0 && i < h.length) acc += h[i] * this.kernel(k - f);
      }
      const v = Math.max(-32768, Math.min(32767, Math.round(acc * 32767)));
      out.push(v);
      this.t += this.ratio;
    }
    // Keep what the next outputs still need.
    const drop = Math.max(0, Math.floor(this.t) - this.half);
    this.hist = h.slice(drop);
    this.t -= drop;
    return Int16Array.from(out);
  };

  // ---- packets
  function buildPacket(key, challenge, flags, seq, index, samples) {
    const n = samples.length;
    if (n < 1 || n > MAX_SAMPLES) throw new RangeError('1..1600 samples a packet');
    const body = new Uint8Array(14 + 2 * n);
    const dv = new DataView(body.buffer);
    body[0] = 0x53; body[1] = 0x4d; body[2] = 1; body[3] = flags & 0xff;
    dv.setUint32(4, seq >>> 0, true);
    dv.setUint32(8, index >>> 0, true);
    dv.setUint16(12, n, true);
    for (let i = 0; i < n; i++) dv.setInt16(14 + 2 * i, samples[i], true);
    const mac = W.hmac(key, [enc('SBX-MIC'), challenge, body]).slice(0, 16);
    const p = new Uint8Array(body.length + 16);
    p.set(body); p.set(mac, body.length);
    return p;
  }

  // ---- the talker: 8 kHz samples in, a packet out every `chunk` samples
  // (100 ms by default) while talking; press() starts an over at sample
  // index 0 (the sequence keeps rising for the whole session); release()
  // sends what is left with the end flag. Pure: no network, no timers.
  function Talker(key, challenge, chunk) {
    this.key = key; this.ch = challenge;
    this.chunk = Math.min(MAX_SAMPLES, chunk || 800);
    this.seq = 0; this.index = 0; this.talking = false; this.pend = [];
  }
  Talker.prototype.press = function () { this.talking = true; this.index = 0; this.pend = []; };
  Talker.prototype.put = function (samples) {
    const out = [];
    if (!this.talking) return out;
    for (const s of samples) {
      this.pend.push(s);
      if (this.pend.length === this.chunk) out.push(this.flush(0));
    }
    return out;
  };
  Talker.prototype.flush = function (flags) {
    const p = buildPacket(this.key, this.ch, flags, ++this.seq, this.index, this.pend);
    this.index = (this.index + this.pend.length) >>> 0;
    this.pend = [];
    return p;
  };
  Talker.prototype.release = function () {
    if (!this.talking) return [];
    this.talking = false;
    if (!this.pend.length) this.pend = [0];       // the end flag needs a packet
    return [this.flush(FLAG_END)];
  };

  // Level of a block for the bar: peak 0..1.
  function peak(samples) {
    let p = 0;
    for (const s of samples) p = Math.max(p, Math.abs(s));
    return p / 32768;
  }

  // ---- browser glue (not run under node): opens the microphone and
  // calls onSamples(Int16Array at 8 kHz) as audio comes. Returns {stop()},
  // or throws an Error whose message is the plain reason.
  async function openMic(onSamples) {
    const g = (typeof window !== 'undefined') ? window : {};
    const a = micAvailability({
      isSecureContext: g.isSecureContext,
      mediaDevices: g.navigator && g.navigator.mediaDevices,
    });
    if (!a.ok) throw new Error(a.reason);
    let stream;
    try {
      stream = await g.navigator.mediaDevices.getUserMedia({
        audio: { channelCount: 1, echoCancellation: true, noiseSuppression: true, autoGainControl: true },
      });
    } catch (e) {
      throw new Error(refusalText(e));
    }
    const ctx = new (g.AudioContext || g.webkitAudioContext)();
    const src = ctx.createMediaStreamSource(stream);
    // ScriptProcessor: deprecated but needs no extra module file; enough
    // for 8 kHz speech.
    const proc = ctx.createScriptProcessor(2048, 1, 1);
    const rs = new Resampler(ctx.sampleRate);
    proc.onaudioprocess = (ev) => onSamples(rs.push(ev.inputBuffer.getChannelData(0)));
    src.connect(proc); proc.connect(ctx.destination);
    return {
      stop() {
        proc.disconnect(); src.disconnect();
        stream.getTracks().forEach((t) => t.stop());
        ctx.close();
      },
    };
  }

  const api = { RATE, MAX_SAMPLES, FLAG_END, micAvailability, refusalText, Resampler, buildPacket, Talker, peak, openMic };
  if (typeof module !== 'undefined' && module.exports) module.exports = api;
  else root.webmic = api;
})(this);
