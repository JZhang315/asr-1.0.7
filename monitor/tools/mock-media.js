#!/usr/bin/env node
'use strict';
/*
 * MOCK MEDIA SERVICE – TEST TOOL ONLY. All numbers and images produced here are SIMULATED.
 *
 * Implements the parts of `virtualcity-media` (docs/PROTOCOL.md §8) that the monitor uses:
 *   GET /v1/health                              no auth
 *   GET /v1/metrics                             Authorization: Bearer <adminToken>
 *   GET /v1/photos/{id}/{thumb|display}?exp=&sig=   HMAC-SHA256 signed (same key as mock-gameserver.js)
 * Images are generated on the fly: a valid baseline JPEG made of flat 8x8 blocks (a coloured
 * gradient derived from the photo id), 160x120 for thumb and 640x480 for display.
 *
 *   node tools/mock-media.js [--port 9444] [--bind 127.0.0.1] [--media-id media-01]
 *        [--admin-token dev-media-admin-token-change-me] [--signing-key dev-media-signing-key-change-me]
 *        [--cert ../server/certs/server.crt] [--key ../server/certs/server.key]
 *
 * Fault injection (Bearer adminToken), or the same words on stdin:
 *   POST /mock/control {"storageOk":false}        storage not OK (health + metrics)       stdin: storage off|on
 *   POST /mock/control {"failRate":12}            ~12 failed uploads per minute           stdin: fail 12
 *   POST /mock/control {"mode":"hang"|"down"|"error"|"normal","forSec":30}               stdin: hang|down|error|normal [sec]
 *   POST /mock/control {"image":"huge"|"html"|"normal"}  oversize (5 MiB) / text/html / normal image responses
 */

const https = require('https');
const fs = require('fs');
const path = require('path');
const crypto = require('crypto');
const readline = require('readline');

const ROOT = path.resolve(__dirname, '..', '..');
function arg(name, def) {
  const i = process.argv.indexOf(`--${name}`);
  if (i >= 0 && process.argv[i + 1] !== undefined) return process.argv[i + 1];
  const eq = process.argv.find((a) => a.startsWith(`--${name}=`));
  return eq ? eq.slice(name.length + 3) : def;
}
const OPT = {
  port: Number(arg('port', 9444)),
  bind: arg('bind', '127.0.0.1'),
  mediaId: arg('media-id', 'media-01'),
  adminToken: arg('admin-token', 'dev-media-admin-token-change-me'),
  signingKey: arg('signing-key', 'dev-media-signing-key-change-me'),
  cert: arg('cert', path.join(ROOT, 'server/certs/server.crt')),
  key: arg('key', path.join(ROOT, 'server/certs/server.key'))
};

// ---------------- minimal JPEG encoder (flat 8x8 blocks, DC coefficients only) ----------------
// Each block has one colour, so every AC coefficient is 0 (EOB) and the DC value is 8*(v-128)
// with an all-ones quantisation table. Standard luminance DC Huffman table, 1-symbol AC table.
const DC_BITS = [0, 1, 5, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0];
const DC_CODES = (() => { // canonical Huffman codes for categories 0..11
  const out = []; let code = 0, k = 0;
  for (let len = 1; len <= 16; len++) { for (let i = 0; i < DC_BITS[len - 1]; i++) out[k++] = { code: code++, len }; code <<= 1; }
  return out;
})();

function encodeJpeg(width, height, colorAt) {
  const bw = width / 8, bh = height / 8;
  const bytes = [];
  let acc = 0, nbits = 0;
  const put = (code, len) => {
    for (let i = len - 1; i >= 0; i--) {
      acc = (acc << 1) | ((code >> i) & 1); nbits++;
      if (nbits === 8) { bytes.push(acc); if (acc === 0xff) bytes.push(0); acc = 0; nbits = 0; }
    }
  };
  const pred = [0, 0, 0];
  for (let by = 0; by < bh; by++) {
    for (let bx = 0; bx < bw; bx++) {
      const [r, g, b] = colorAt(bx, by, bw, bh);
      const ycc = [0.299 * r + 0.587 * g + 0.114 * b, -0.1687 * r - 0.3313 * g + 0.5 * b + 128, 0.5 * r - 0.4187 * g - 0.0813 * b + 128];
      for (let c = 0; c < 3; c++) {
        const dc = Math.round(8 * (Math.max(0, Math.min(255, ycc[c])) - 128));
        const diff = dc - pred[c]; pred[c] = dc;
        const mag = Math.abs(diff);
        const cat = mag === 0 ? 0 : 32 - Math.clz32(mag);
        put(DC_CODES[cat].code, DC_CODES[cat].len);
        if (cat) put(diff >= 0 ? diff : diff + (1 << cat) - 1, cat);
        put(0, 1); // AC: EOB
      }
    }
  }
  if (nbits) put((1 << (8 - nbits)) - 1, 8 - nbits); // pad with 1-bits
  const seg = (marker, payload) => Buffer.concat([Buffer.from([0xff, marker, (payload.length + 2) >> 8, (payload.length + 2) & 0xff]), Buffer.from(payload)]);
  return Buffer.concat([
    Buffer.from([0xff, 0xd8]),
    seg(0xe0, [0x4a, 0x46, 0x49, 0x46, 0, 1, 1, 0, 0, 1, 0, 1, 0, 0]),
    seg(0xdb, [0, ...new Array(64).fill(1)]),
    seg(0xc0, [8, height >> 8, height & 0xff, width >> 8, width & 0xff, 3, 1, 0x11, 0, 2, 0x11, 0, 3, 0x11, 0]),
    seg(0xc4, [0x00, ...DC_BITS, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11]),
    seg(0xc4, [0x10, 1, ...new Array(15).fill(0), 0x00]),
    seg(0xda, [3, 1, 0x00, 2, 0x00, 3, 0x00, 0, 63, 0]),
    Buffer.from(bytes),
    Buffer.from([0xff, 0xd9])
  ]);
}

function hsl(hh, s, l) {
  const a = s * Math.min(l, 1 - l);
  const f = (n) => { const k = (n + hh / 30) % 12; return 255 * (l - a * Math.max(-1, Math.min(k - 3, 9 - k, 1))); };
  return [f(0), f(8), f(4)];
}

const imageCache = new Map();
function photoJpeg(photoId, variant) {
  const key = `${photoId}|${variant}`;
  if (imageCache.has(key)) return imageCache.get(key);
  const [w, hgt] = variant === 'thumb' ? [160, 120] : [640, 480];
  const hue = (photoId * 47) % 360;
  const img = encodeJpeg(w, hgt, (bx, by, bw, bh) => {
    const sun = Math.hypot(bx - bw * 0.7, by - bh * 0.35) < bh * 0.18;
    if (sun) return hsl((hue + 40) % 360, 0.9, 0.75);
    if (by > bh * 0.7) return hsl((hue + 180) % 360, 0.35, 0.25 + 0.1 * ((bx + by) % 2)); // "ground"
    return hsl(hue, 0.65, 0.35 + 0.4 * (by / bh));                                          // sky gradient
  });
  if (imageCache.size > 2000) imageCache.clear();
  imageCache.set(key, img);
  return img;
}

// ---------------- simulated state ----------------
const startMs = Date.now();
const state = { mode: 'normal', modeUntil: null, storageOk: true, failRate: 0.5, image: 'normal' };
const m = { ok: 0, failed: 0, rejected: 0, bytesIn: 0, downloads: 0, bytesOut: 0, storageErrors: 0, purged: 0, stalled: 0,
  lastPurgeMs: startMs - 3600000, avgMs: 120, maxMs: 300, queue: 0, events: { up: [], down: [] } };
const rnd = (a, b) => a + (b - a) * Math.random();

setInterval(() => {
  const now = Date.now();
  if (Math.random() < 0.25) { m.ok++; m.bytesIn += Math.floor(rnd(80e3, 900e3)); m.events.up.push(now); }
  if (Math.random() < state.failRate / 60) m.failed++;
  if (Math.random() < 0.01) m.rejected++;
  if (!state.storageOk) m.storageErrors += 1;
  m.avgMs = Math.round(m.avgMs * 0.9 + rnd(80, 260) * 0.1);
  m.maxMs = Math.max(Math.round(m.avgMs * rnd(1.5, 3)), 0);
  m.queue = Math.random() < 0.2 ? Math.floor(rnd(0, 4)) : 0;
  if (now - m.lastPurgeMs > 600000) { m.lastPurgeMs = now; m.purged += Math.floor(rnd(0, 5)); }
  if (Math.random() < 0.002) m.stalled++;
  for (const k of ['up', 'down']) m.events[k] = m.events[k].filter((t) => now - t < 60000);
  if (state.modeUntil && now >= state.modeUntil) setMode('normal');
}, 1000);

function metrics() {
  return {
    serverId: OPT.mediaId, timestampMs: Date.now(), mock: true,
    uploads: { ok: m.ok, failed: m.failed, rejected: m.rejected, bytesIn: m.bytesIn, perMin: m.events.up.length },
    downloads: { count: m.downloads, bytesOut: m.bytesOut, perMin: m.events.down.length },
    processing: { avgMs: m.avgMs, maxMs: m.maxMs, queue: m.queue, workers: 4 },
    storage: { type: 'seaweedfs', ok: state.storageOk, lastLatencyMs: state.storageOk ? Math.round(rnd(2, 15) * 10) / 10 : null,
      errors: m.storageErrors, objects: null },
    purge: { lastRunMs: m.lastPurgeMs, purged: m.purged, stalled: m.stalled }
  };
}

// ---------------- HTTP ----------------
function send(res, status, obj) {
  const body = JSON.stringify(obj);
  res.writeHead(status, { 'Content-Type': 'application/json', 'Content-Length': Buffer.byteLength(body), 'Cache-Control': 'no-store' });
  res.end(body);
}

function verifySig(photoId, variant, exp, sig) {
  if (!/^[0-9]{1,12}$/.test(exp || '') || !/^[0-9a-f]{64}$/.test(sig || '')) return false;
  if (Number(exp) * 1000 < Date.now()) return false;
  const want = crypto.createHmac('sha256', OPT.signingKey).update(`get|${photoId}|${variant}|${exp}`).digest();
  return crypto.timingSafeEqual(want, Buffer.from(sig, 'hex'));
}

function setMode(mode, forSec) {
  if (!['normal', 'hang', 'down', 'error'].includes(mode)) return false;
  state.mode = mode;
  state.modeUntil = forSec ? Date.now() + forSec * 1000 : (mode === 'down' ? Date.now() + 30000 : null);
  console.log(`[mock-media] mode -> ${mode}${state.modeUntil ? ` for ${Math.round((state.modeUntil - Date.now()) / 1000)} s` : ''}`);
  if (mode === 'down' && server && server.listening) { server.close(); for (const s of sockets) s.destroy(); }
  else if (mode !== 'down' && server && !server.listening) listen();
  return true;
}

function control(b) {
  if (b.mode !== undefined) {
    if (!['normal', 'hang', 'down', 'error'].includes(b.mode)) return { ok: false, error: 'bad mode' };
    setTimeout(() => setMode(b.mode, Number(b.forSec) || 0), 50);
  }
  if (b.storageOk !== undefined) state.storageOk = !!b.storageOk;
  if (b.failRate !== undefined && Number.isFinite(Number(b.failRate))) state.failRate = Math.max(0, Number(b.failRate));
  if (b.image !== undefined && ['normal', 'huge', 'html'].includes(b.image)) state.image = b.image;
  return { ok: true, mode: b.mode || state.mode, storageOk: state.storageOk, failRate: state.failRate, image: state.image };
}

function handler(req, res) {
  const url = new URL(req.url, 'https://mock');
  if (state.mode === 'hang') return;
  const auth = String(req.headers.authorization || '');
  const isAdmin = auth === `Bearer ${OPT.adminToken}`;
  if (url.pathname === '/mock/control' && req.method === 'POST') {
    if (!isAdmin) return send(res, 401, { error: 'admin token required' });
    let data = '';
    req.on('data', (c) => { data += c; if (data.length > 8192) req.destroy(); });
    req.on('end', () => { let b; try { b = data ? JSON.parse(data) : {}; } catch { return send(res, 400, { error: 'invalid JSON' }); } send(res, 200, control(b)); });
    return;
  }
  if (state.mode === 'error') return send(res, 500, { error: 'simulated internal error' });
  if (req.method === 'GET' && url.pathname === '/v1/health') {
    return send(res, state.storageOk ? 200 : 503, { ok: state.storageOk, serverId: OPT.mediaId, storage: { type: 'seaweedfs', ok: state.storageOk }, mock: true });
  }
  if (req.method === 'GET' && url.pathname === '/v1/metrics') {
    if (!auth) return send(res, 401, { error: 'missing bearer token' });
    if (!isAdmin) return send(res, 401, { error: 'invalid token' });
    return send(res, 200, metrics());
  }
  const pm = /^\/v1\/photos\/([0-9]{1,12})\/(thumb|display)$/.exec(url.pathname);
  if (req.method === 'GET' && pm) {
    if (!verifySig(pm[1], pm[2], url.searchParams.get('exp'), url.searchParams.get('sig'))) return send(res, 401, { error: 'bad or expired signature' });
    if (state.image === 'html') { res.writeHead(200, { 'Content-Type': 'text/html' }); return res.end('<script>alert(1)</script>'); }
    const img = state.image === 'huge' ? Buffer.concat([Buffer.from([0xff, 0xd8]), Buffer.alloc(5 * 1024 * 1024)]) : photoJpeg(Number(pm[1]), pm[2]);
    m.downloads++; m.bytesOut += img.length; m.events.down.push(Date.now());
    const etag = `"${crypto.createHash('sha1').update(img).digest('hex').slice(0, 16)}"`;
    res.writeHead(200, { 'Content-Type': 'image/jpeg', 'Content-Length': img.length, 'Cache-Control': 'private, max-age=300', ETag: etag });
    return res.end(img);
  }
  return send(res, 404, { error: 'not found' });
}

let server = null;
const sockets = new Set();
function listen() {
  server = https.createServer({ cert: fs.readFileSync(OPT.cert), key: fs.readFileSync(OPT.key), minVersion: 'TLSv1.2' }, handler);
  server.on('connection', (s) => { sockets.add(s); s.on('close', () => sockets.delete(s)); });
  server.on('error', (e) => { console.error(`[mock-media] ${e.message}`); process.exit(1); });
  server.listen(OPT.port, OPT.bind, () => console.log(`[mock-media] MOCK media service "${OPT.mediaId}" on https://${OPT.bind}:${OPT.port} – SIMULATED DATA`));
}
listen();

if (process.stdin.isTTY || process.env.MOCK_STDIN === '1') {
  const rl = readline.createInterface({ input: process.stdin });
  rl.on('line', (line) => {
    const [cmd, a] = line.trim().split(/\s+/);
    if (['normal', 'hang', 'down', 'error'].includes(cmd)) setMode(cmd, Number(a) || 0);
    else if (cmd === 'storage') control({ storageOk: a !== 'off' });
    else if (cmd === 'fail') control({ failRate: Number(a) || 0 });
    else if (cmd) console.log('commands: normal | hang [sec] | down [sec] | error [sec] | storage on|off | fail <per-min>');
  });
}
process.on('SIGINT', () => process.exit(0));
process.on('SIGTERM', () => process.exit(0));

