#!/usr/bin/env node
'use strict';
/*
 * MOCK GAME SERVER – TEST TOOL ONLY. All numbers produced here are SIMULATED.
 *
 * Implements the game server's HTTPS telemetry/admin API (docs/PROTOCOL.md §7) with
 * plausible, changing fake data so the monitor can be developed and tested without the
 * C++ server. Never point a production monitor at this.
 *
 *   node tools/mock-gameserver.js [--port 8443] [--server-id gs-linux-01] [--os linux|windows]
 *        [--bind 127.0.0.1] [--cert f] [--key f] [--read-token t] [--admin-token t]
 *        [--world ../server/config/world.json] [--users 120] [--max-connections 2000]
 *        [--mode normal|hang|down|frozen|error] [--scenario normal|stress] [--seed n]
 *        [--media-url https://localhost:9444] [--signing-key k] [--photos 80] [--url-ttl 600]
 *
 * Photo moderation (§7.4b GET /api/v1/photos, §7.5 photoModerate) works on a fake photo store. Signed
 * thumb/display URLs point to --media-url and are HMAC-signed with --signing-key exactly like §8, so
 * tools/mock-media.js (same default key) serves generated JPEGs for them. New pending photos and
 * reports arrive every few seconds; {"photoBurst":60} on /mock/control adds many at once.
 *
 * Fault injection at runtime (to test stale / offline handling and alerts):
 *   curl --cacert ../server/certs/ca.crt -H "Authorization: Bearer <adminToken>" \
 *        -H "Content-Type: application/json" -d '{"mode":"hang","forSec":30}' https://127.0.0.1:8443/mock/control
 *   modes:  normal | hang (accept, never answer) | down (close listener -> connection refused)
 *           frozen (telemetry timestamp stops advancing) | error (HTTP 500)
 *   other fields: {"scenario":"stress"|"normal"}  {"dbOk":false}
 * or type the same words on stdin: "hang 30", "down 20", "frozen", "error", "normal",
 *   "stress", "calm", "db off", "db on".
 * Default tokens/cert are read from ../server/config/server.json and ../server/certs.
 */

const https = require('https');
const crypto = require('crypto');
const fs = require('fs');
const path = require('path');
const readline = require('readline');

const ROOT = path.resolve(__dirname, '..', '..');

// ---------------- arguments ----------------
function arg(name, def) {
  const i = process.argv.indexOf(`--${name}`);
  if (i >= 0 && process.argv[i + 1] !== undefined) return process.argv[i + 1];
  const eq = process.argv.find((a) => a.startsWith(`--${name}=`));
  return eq ? eq.slice(name.length + 3) : def;
}
let serverJson = {};
try { serverJson = JSON.parse(fs.readFileSync(path.join(ROOT, 'server/config/server.json'), 'utf8')); } catch { /* optional */ }
const adminCfg = serverJson.admin || {};

const OPT = {
  port: Number(arg('port', adminCfg.port || 8443)),
  bind: arg('bind', '127.0.0.1'),
  serverId: arg('server-id', serverJson.serverId || 'gs-linux-01'),
  os: arg('os', process.platform === 'win32' ? 'windows' : 'linux'),
  cert: arg('cert', path.join(ROOT, 'server/certs/server.crt')),
  key: arg('key', path.join(ROOT, 'server/certs/server.key')),
  readToken: arg('read-token', adminCfg.readToken || 'dev-read-token-change-me'),
  adminToken: arg('admin-token', adminCfg.adminToken || 'dev-admin-token-change-me'),
  world: arg('world', path.join(ROOT, 'server/config/world.json')),
  users: Number(arg('users', 120)),
  maxConnections: Number(arg('max-connections', (serverJson.game && serverJson.game.maxConnections) || 2000)),
  mode: arg('mode', 'normal'),
  scenario: arg('scenario', 'normal'),
  seed: Number(arg('seed', Date.now() % 100000)),
  mediaUrl: String(arg('media-url', 'https://localhost:9444')).replace(/\/+$/, ''),
  signingKey: arg('signing-key', 'dev-media-signing-key-change-me'),
  photos: Number(arg('photos', 80)),
  urlTtlSec: Number(arg('url-ttl', 600))
};
if (!['linux', 'windows'].includes(OPT.os)) { console.error('--os must be linux or windows'); process.exit(2); }

// ---------------- deterministic-ish RNG ----------------
let seed = OPT.seed >>> 0 || 1;
const rand = () => { seed ^= seed << 13; seed >>>= 0; seed ^= seed >>> 17; seed ^= seed << 5; seed >>>= 0; return seed / 4294967296; };
const between = (a, b) => a + (b - a) * rand();
const clamp = (v, a, b) => Math.max(a, Math.min(b, v));
const r1 = (v) => Math.round(v * 10) / 10;
const r2 = (v) => Math.round(v * 100) / 100;
const pick = (arr) => arr[Math.floor(rand() * arr.length)];

// ---------------- world ----------------
let world = null;
try { world = JSON.parse(fs.readFileSync(OPT.world, 'utf8')); } catch { /* fall back */ }
const cities = (world && world.cities ? world.cities : [
  { id: 'city_b', name: 'City B', capacity: 500, minLevel: 0, status: 'online', vehicles: new Array(10), facilities: [] },
  { id: 'city_a', name: 'City A', capacity: 300, minLevel: 3, status: 'online', vehicles: new Array(6), facilities: [] }
]).map((c) => ({
  id: c.id, name: c.name, capacity: c.capacity, minLevel: c.minLevel || 0, status: c.status || 'online',
  vehiclesTotal: Array.isArray(c.vehicles) ? c.vehicles.length : 8, chatPerMin: 0, blockedPerMin: 0,
  admissionFailures: { LEVEL_TOO_LOW: 0, CITY_FULL: 0, CITY_CLOSED: 0, NO_CHARACTER: 0 },
  weight: c.id === 'city_t' ? 0.02 : c.capacity
}));
const facilities = [];
for (const c of (world && world.cities) || []) {
  for (const f of c.facilities || []) {
    facilities.push({ id: f.id, cityId: c.id, name: f.name, type: f.type, sport: f.sport || null,
      open: true, capacity: f.capacity, minLevel: f.minLevel || 0, purchases: 0, photos: Math.floor(between(0, 40)),
      photoUploads: 0, exhibitions: Math.floor(between(0, 4)), ordersTotal: 0 });
  }
}
if (!facilities.length) {
  facilities.push({ id: 'b_shop1', cityId: 'city_b', name: 'Clothes Shop', type: 'shop', sport: null, open: true, capacity: 40, minLevel: 0, purchases: 0, photos: 0, photoUploads: 0, exhibitions: 0, ordersTotal: 0 });
}

// ---------------- simulated sessions ----------------
const NAMES = ['Alice', 'Bob', 'Chen', 'Dana', 'Eli', 'Fatima', 'Goro', 'Hana', 'Ivan', 'Jun', 'Kira', 'Liam', 'Mina', 'Noah', 'Olga',
  'Pablo', 'Quinn', 'Rin', 'Sami', 'Tara', 'Umar', 'Vera', 'Wen', 'Xia', 'Yuki', 'Zoe', 'Minho', 'Seojin', 'Jiwoo', 'Haneul'];
let nextSession = 1, nextUser = 1000;
const sessions = [];
const suspended = new Map(); // userId -> untilMs
const events = { connects: [], disconnects: [], errors: [], timeouts: [], reconnectsOk: [], reconnectsFail: [] };
const counters = { tlsHandshakeFailures: 0, protocolErrors: 0, errorsTotal: 0, dbErrors: 0, timeouts: 0, failedRecoveries: 0,
  reconnectAttempts: 0, reconnectSucceeded: 0, reconnectRestored: 0, reconnectDurations: [] };
const audit = [];
const state = { maintenance: false, status: 'online', shutdownAt: null, mode: 'normal', modeUntil: null,
  scenario: OPT.scenario, dbOk: true, frozenTel: null };

function weightedCity() {
  const open = cities.filter((c) => c.status === 'online');
  const total = open.reduce((s, c) => s + c.weight, 0);
  let x = rand() * total;
  for (const c of open) { x -= c.weight; if (x <= 0) return c; }
  return open[0] || null;
}

function newSession() {
  const city = weightedCity();
  const profile = rand() < 0.82 ? 'normal' : rand() < 0.85 ? 'poor' : 'severe';
  const base = { normal: [40, 180], poor: [250, 450], severe: [600, 1100] }[profile];
  const fs_ = city ? facilities.filter((f) => f.cityId === city.id && f.open) : [];
  const s = {
    sessionId: nextSession++, userId: nextUser++, nickname: `${pick(NAMES)}${Math.floor(between(1, 999))}`,
    level: Math.floor(between(0, 15)), cityId: city ? city.id : null,
    facilityId: fs_.length && rand() < 0.55 ? pick(fs_).id : null,
    connectedAt: Date.now() - Math.floor(between(0, 3600000) * (sessions.length < 5 ? 1 : 0.02)),
    baseRtt: between(base[0], base[1]), profile, linkdead: false,
    remote: `10.${Math.floor(between(0, 255))}.${Math.floor(between(0, 255))}.${Math.floor(between(1, 254))}`,
    rtt: 0, jitter: 0, loss: 0, rx: 0, tx: 0, pending: 0
  };
  return s;
}

for (let i = 0; i < OPT.users; i++) sessions.push(newSession());
for (const s of sessions) s.connectedAt = Date.now() - Math.floor(between(10000, 3600000));

// ---------------- simulated photos (§5.9 / §7.4b) ----------------
const PHOTO_TITLES = ['Sunset', 'My new jacket', 'Ice rink', 'Friends', 'City lights', 'Lunch', 'Skate pair', 'Goal!', 'Rainy day',
  'Portrait', 'Shop window', 'Tennis final', 'Selfie', 'Night drive', 'Fountain', 'Team photo'];
const PHOTO_CATS = ['general', 'portrait', 'fashion', 'sports', 'food', 'landscape'];
const REPORT_REASONS = ['inappropriate', 'not my photo – posted without permission', 'spam', 'offensive title', 'shows personal information'];
let nextPhotoId = 1;
const photos = [];
function newPhoto(status, tsMs) {
  const w = rand() < 0.5 ? 1280 : 960, hgt = w === 1280 ? 960 : 1280;
  const p = { photoId: nextPhotoId++, userId: 1000 + Math.floor(between(0, 400)), nickname: `${pick(NAMES)}${Math.floor(between(1, 999))}`,
    title: pick(PHOTO_TITLES), category: pick(PHOTO_CATS), status, exhibited: rand() < 0.7, reviewed: status !== 'pending' && rand() < 0.85,
    reports: [], width: w, height: hgt, bytes: Math.floor(between(60e3, 400e3)), ts: tsMs, moderatedBy: null, rejectReason: null };
  if (status === 'pending') p.reviewed = false;
  if (status === 'rejected') { p.reviewed = true; p.rejectReason = 'inappropriate content'; p.moderatedBy = 'seed-admin'; }
  if (status === 'deleted') { p.reviewed = true; p.moderatedBy = 'seed-admin'; }
  return p;
}
function addReport(p, now) {
  p.reports.push({ reporterId: 1000 + Math.floor(between(0, 400)), reason: pick(REPORT_REASONS), ts: now });
}
{
  const now = Date.now();
  for (let i = 0; i < OPT.photos; i++) {
    const x = rand();
    const st = x < 0.15 ? 'pending' : x < 0.85 ? 'approved' : x < 0.95 ? 'rejected' : 'deleted';
    const p = newPhoto(st, now - (OPT.photos - i) * 90000);
    if (st === 'approved' && rand() < 0.12) { addReport(p, now - Math.floor(between(0, 3600000))); if (rand() < 0.4) addReport(p, now); }
    photos.push(p);
  }
  // A couple of photos the monitor's integration tests may moderate freely.
  for (let i = 1; i <= 2; i++) { const p = newPhoto('pending', now - i * 1000); p.title = `monitor-test ${i}`; photos.push(p); }
}
function signUrl(photoId, variant) {
  const exp = Math.floor(Date.now() / 1000) + OPT.urlTtlSec;
  const sig = crypto.createHmac('sha256', OPT.signingKey).update(`get|${photoId}|${variant}|${exp}`).digest('hex');
  return `${OPT.mediaUrl}/v1/photos/${photoId}/${variant}?exp=${exp}&sig=${sig}`;
}
const isReported = (p) => p.reports.length > 0 && (p.status === 'pending' || p.status === 'approved');
const isUnreviewed = (p) => p.status === 'approved' && !p.reviewed;
const QUEUE_FILTERS = {
  moderation: (p) => p.status === 'pending' || isReported(p) || isUnreviewed(p),
  pending: (p) => p.status === 'pending',
  reported: isReported,
  approved: (p) => p.status === 'approved',
  rejected: (p) => p.status === 'rejected',
  all: () => true
};
function photoCounts() {
  return { pending: photos.filter((p) => p.status === 'pending').length, reported: photos.filter(isReported).length,
    unreviewed: photos.filter(isUnreviewed).length };
}
function photoView(p) {
  const visible = !['deleted', 'uploading', 'processing', 'failed'].includes(p.status);
  return { photoId: p.photoId, userId: p.userId, nickname: p.nickname, title: p.title, category: p.category, status: p.status,
    exhibited: p.exhibited, reviewed: p.reviewed, reportCount: p.reports.length, reports: p.reports.slice(),
    width: p.width, height: p.height, bytes: p.bytes, ts: p.ts,
    thumbUrl: visible ? signUrl(p.photoId, 'thumb') : null, imageUrl: visible ? signUrl(p.photoId, 'display') : null,
    moderatedBy: p.moderatedBy, rejectReason: p.rejectReason };
}
function listPhotos(q) {
  const queue = q.get('queue') || 'moderation';
  const f = QUEUE_FILTERS[queue];
  if (!f) return { status: 400, body: { error: 'bad queue' } };
  const limit = Math.min(100, Math.max(1, Number(q.get('limit')) || 50));
  const before = Number(q.get('before')) || Infinity;
  const list = photos.filter((p) => p.photoId < before && f(p)).sort((a, b) => b.photoId - a.photoId).slice(0, limit);
  return { status: 200, body: { photos: list.map(photoView), counts: photoCounts() } };
}
function photoModerate(b, actor) {
  if (!Number.isSafeInteger(b.photoId)) return { ok: false, error: 'photoId required', httpStatus: 400 };
  if (!['approve', 'reject', 'delete'].includes(b.decision)) return { ok: false, error: 'bad decision', httpStatus: 400 };
  const p = photos.find((x) => x.photoId === b.photoId);
  if (!p || p.status === 'deleted') return { ok: false, error: 'PHOTO_NOT_FOUND', httpStatus: 404 };
  p.status = { approve: 'approved', reject: 'rejected', delete: 'deleted' }[b.decision];
  p.reviewed = true; p.reports = []; p.moderatedBy = actor;
  p.rejectReason = b.decision === 'reject' ? (typeof b.reason === 'string' ? b.reason.slice(0, 300) : null) : null;
  return { ok: true };
}
function photoTelemetry() {
  const c = photoCounts();
  return { pending: c.pending, reported: c.reported, unreviewed: c.unreviewed,
    approved: photos.filter((p) => p.status === 'approved').length, total: photos.filter((p) => p.status !== 'deleted').length };
}

function pruneEvents(now) { for (const k of Object.keys(events)) events[k] = events[k].filter((t) => now - t < 60000); }

function quality(s) {
  if (s.rtt < 150 && s.loss < 2) return 'good';
  if (s.rtt < 400 && s.loss < 5) return 'fair';
  if (s.rtt < 1000 && s.loss < 10) return 'poor';
  return 'bad';
}

// ---------------- simulation loop (1 Hz) ----------------
const startMs = Date.now();
const hostUptimeBase = Math.floor(between(86400 * 3, 86400 * 40));
let cpuSmooth = 25, memSmooth = 45;
const cores = OPT.os === 'windows' ? 8 : 16;
const perCore = new Array(cores).fill(0).map(() => between(5, 30));
const memTotal = (OPT.os === 'windows' ? 32 : 64) * 1024 ** 3;
const disks = OPT.os === 'windows'
  ? [{ mount: 'C:\\', totalBytes: 256 * 1024 ** 3, used: 0.62 }, { mount: 'D:\\', totalBytes: 1024 * 1024 ** 3, used: 0.41 }]
  : [{ mount: '/', totalBytes: 512 * 1024 ** 3, used: 0.48 }, { mount: '/var/lib/virtualcity', totalBytes: 1024 * 1024 ** 3, used: 0.33 }];
const ifaces = OPT.os === 'windows'
  ? [{ name: 'Ethernet0', up: true }, { name: 'vEthernet (Default Switch)', up: false }]
  : [{ name: 'eth0', up: true }, { name: 'eth1', up: true }, { name: 'docker0', up: false }];
let tickAvg = 0.4, tickMax = 2.0, logicUtil = 0.05, procRss = 180e6;

function simulate() {
  const now = Date.now();
  const stress = state.scenario === 'stress';
  // population follows a slow sine wave around the target
  const tSec = (now - startMs) / 1000;
  const target = Math.max(0, Math.round(OPT.users * (1 + 0.25 * Math.sin(tSec / 90)) * (stress ? 2.2 : 1)));
  const accepting = !state.maintenance && state.status === 'online';
  // churn
  const churn = stress ? 0.05 : 0.0015;
  for (let i = sessions.length - 1; i >= 0; i--) {
    const s = sessions[i];
    if (rand() < churn * (s.profile === 'severe' ? 3 : 1)) {
      if (rand() < 0.5 && !s.linkdead) { s.linkdead = true; s.linkdeadAt = now; continue; }
      sessions.splice(i, 1); events.disconnects.push(now);
      if (s.profile !== 'normal') { events.timeouts.push(now); counters.timeouts++; }
    } else if (s.linkdead && now - s.linkdeadAt > 3000) {
      counters.reconnectAttempts++;
      if (rand() < 0.85) {
        s.linkdead = false; counters.reconnectSucceeded++; counters.reconnectRestored += rand() < 0.9 ? 1 : 0;
        counters.reconnectDurations.push(now - s.linkdeadAt); if (counters.reconnectDurations.length > 200) counters.reconnectDurations.shift();
      } else { sessions.splice(i, 1); counters.failedRecoveries++; events.disconnects.push(now); }
    }
  }
  if (accepting) {
    const want = target - sessions.length;
    const n = want > 0 ? Math.min(want, Math.ceil(between(0, 4) * (stress ? 4 : 1))) : 0;
    for (let i = 0; i < n && sessions.length < OPT.maxConnections; i++) { const s = newSession(); if (s.cityId) { sessions.push(s); events.connects.push(now); } }
  }
  // movement between facilities / cities
  for (const s of sessions) {
    if (rand() < 0.02) {
      const fs_ = facilities.filter((f) => f.cityId === s.cityId && f.open);
      s.facilityId = fs_.length && rand() < 0.55 ? pick(fs_).id : null;
    }
    const spike = stress ? between(1.5, 2.5) : 1;
    s.rtt = r1(Math.max(5, s.baseRtt * spike + between(-0.2, 0.3) * s.baseRtt));
    s.jitter = r1(s.baseRtt * between(0.05, 0.3));
    s.loss = r1(clamp({ normal: between(0, 1.5), poor: between(2, 6), severe: between(6, 12) }[s.profile] * (stress ? 1.5 : 1), 0, 100));
    s.rx = Math.round(between(300, 1500));
    s.tx = Math.round(between(1500, 9000) * (s.facilityId ? 1.4 : 1));
    s.pending = s.profile === 'normal' ? Math.round(between(0, 400)) : Math.round(between(200, 20000));
  }
  // facility closures kick occupants
  for (const s of sessions) { const f = facilities.find((x) => x.id === s.facilityId); if (f && !f.open) s.facilityId = null; }
  // errors
  if (rand() < (stress ? 0.9 : 0.05)) { const k = stress ? Math.ceil(between(0, 3)) : 1; for (let i = 0; i < k; i++) events.errors.push(now); counters.errorsTotal += k; }
  if (rand() < 0.01) counters.tlsHandshakeFailures++;
  if (rand() < 0.005) counters.protocolErrors++;
  if (!state.dbOk) counters.dbErrors++;
  // per-facility counters
  for (const f of facilities) {
    if (f.type === 'shop' || f.type === 'department_store') if (rand() < 0.08) f.purchases++;
    if (f.type === 'restaurant' && rand() < 0.05) f.ordersTotal++;
    if (f.type === 'photo_studio' && rand() < 0.03) { f.photos++; f.photoUploads++; }
  }
  if (rand() < 0.04) photos.push(newPhoto(rand() < 0.8 ? 'pending' : 'approved', now)); // approved+unreviewed = post-moderation
  if (rand() < 0.03) { const ap = photos.filter((p) => p.status === 'approved'); if (ap.length) addReport(pick(ap), now); }
  for (const c of cities) {
    c.chatPerMin = Math.round(sessions.filter((s) => s.cityId === c.id).length * between(0.1, 0.4));
    c.blockedPerMin = rand() < 0.1 ? 1 : 0;
    if (rand() < 0.02) c.admissionFailures.LEVEL_TOO_LOW += c.minLevel > 0 ? 1 : 0;
    if (c.status !== 'online' && rand() < 0.05) c.admissionFailures.CITY_CLOSED++;
  }
  // host
  const loadFactor = sessions.length / Math.max(1, OPT.users);
  cpuSmooth += ((stress ? 95 : 12 + 18 * loadFactor) + between(-6, 6) - cpuSmooth) * 0.3;
  cpuSmooth = clamp(cpuSmooth, 1, 100);
  for (let i = 0; i < cores; i++) perCore[i] = clamp(cpuSmooth + between(-15, 15), 0, 100);
  memSmooth += ((stress ? 89 : 42 + 6 * loadFactor) + between(-1, 1) - memSmooth) * 0.2;
  for (const d of disks) d.used = clamp(d.used + between(-0.0005, 0.0008) + (stress ? 0.004 : 0), 0.05, stress ? 0.95 : 0.85);
  tickAvg = clamp(tickAvg + (0.3 + 0.004 * sessions.length * (stress ? 3 : 1) - tickAvg) * 0.3 + between(-0.05, 0.05), 0.05, 49);
  tickMax = r2(tickAvg * between(2, 6));
  logicUtil = clamp(tickAvg / 50 + between(0, 0.02), 0, 1);
  procRss = clamp(procRss + between(-1e6, 1.5e6) + sessions.length * 1000, 120e6, 2e9);
  pruneEvents(now);
  if (state.shutdownAt && now >= state.shutdownAt) {
    console.log('[mock] graceful shutdown complete – exiting');
    process.exit(0);
  }
  if (state.modeUntil && now >= state.modeUntil) setMode('normal');
}

// ---------------- telemetry document ----------------
function percentile(sorted, p) { if (!sorted.length) return null; const i = Math.min(sorted.length - 1, Math.ceil((p / 100) * sorted.length) - 1); return sorted[Math.max(0, i)]; }

function telemetry() {
  const now = Date.now();
  const live = sessions.filter((s) => !s.linkdead);
  const rtts = live.map((s) => s.rtt).sort((a, b) => a - b);
  const quality_ = { good: 0, fair: 0, poor: 0, bad: 0 };
  for (const s of live) quality_[quality(s)]++;
  const rx = live.reduce((a, s) => a + s.rx, 0), tx = live.reduce((a, s) => a + s.tx, 0);
  const win = OPT.os === 'windows';
  const recDur = counters.reconnectDurations;
  return {
    serverId: OPT.serverId, version: '1.0.0-mock', timestampMs: now,
    status: state.status,
    mock: true,
    host: {
      hostname: win ? 'WIN-GAME02' : 'game01',
      os: win ? 'Windows Server 2022 Datacenter (build 20348) [MOCK]' : 'Ubuntu 24.04.5 LTS [MOCK]',
      osFamily: OPT.os, kernel: win ? '10.0.20348' : '6.8.0-149-generic',
      uptimeSec: hostUptimeBase + Math.floor((now - startMs) / 1000), processUptimeSec: Math.floor((now - startMs) / 1000),
      cpu: { cores, threads: cores * 2, usagePercent: r1(cpuSmooth), perCorePercent: perCore.map(r1), processPercent: r1(cpuSmooth * 0.35) },
      memory: { totalBytes: memTotal, usedBytes: Math.round(memTotal * memSmooth / 100), usagePercent: r1(memSmooth), processRssBytes: Math.round(procRss) },
      disks: disks.map((d) => ({ mount: d.mount, totalBytes: d.totalBytes, usedBytes: Math.round(d.totalBytes * d.used), usagePercent: r1(d.used * 100),
        readBytesPerSec: Math.round(between(0, 4e6)), writeBytesPerSec: win && d.mount === 'D:\\' ? null : Math.round(between(1e5, 8e6)) })),
      network: ifaces.map((i, idx) => ({ name: i.name, up: i.up, rxBytesPerSec: i.up ? Math.round(idx === 0 ? rx * 1.1 : between(0, 5000)) : 0, txBytesPerSec: i.up ? Math.round(idx === 0 ? tx * 1.05 : between(0, 5000)) : 0 })),
      process: { threads: 12 + Math.floor(between(0, 4)), handles: win ? 900 + sessions.length * 3 : null, sockets: win ? null : sessions.length + 6 },
      gpu: null,
      temperatureC: win ? null : r1(between(44, 52) + (state.scenario === 'stress' ? 25 : 0))
    },
    service: {
      online: true, version: '1.0.0-mock', maintenance: state.maintenance,
      connections: sessions.length, maxConnections: OPT.maxConnections,
      authenticatedSessions: live.length, linkdeadSessions: sessions.length - live.length,
      connectsPerMin: events.connects.length, disconnectsPerMin: events.disconnects.length,
      reconnects: { attempts: counters.reconnectAttempts, succeeded: counters.reconnectSucceeded, restored: counters.reconnectRestored,
        successRate: counters.reconnectAttempts ? r2(counters.reconnectSucceeded / counters.reconnectAttempts) : null,
        avgDurationMs: recDur.length ? Math.round(recDur.reduce((a, b) => a + b, 0) / recDur.length) : null },
      tick: { targetHz: 20, actualHz: r1(clamp(20 - Math.max(0, tickAvg - 45) * 0.5 - between(0, 0.2), 1, 20)), avgMs: r2(tickAvg), maxMs: tickMax },
      workers: { ioThreads: 4, logicThreads: 1, logicUtilization: r2(logicUtil), logicQueueLength: Math.floor(between(0, state.scenario === 'stress' ? 400 : 5)) },
      database: { ok: state.dbOk, lastLatencyMs: state.dbOk ? r2(between(0.1, 1.5)) : null, errors: counters.dbErrors },
      errors: { total: counters.errorsTotal, perMin: events.errors.length },
      tlsHandshakeFailures: counters.tlsHandshakeFailures, protocolErrors: counters.protocolErrors,
      processMemoryBytes: Math.round(procRss),
      messages: { inPerSec: Math.round(live.length * between(4, 8)), outPerSec: Math.round(live.length * between(10, 25)) }
    },
    photos: photoTelemetry(),
    network: {
      rttMs: rtts.length ? { samples: rtts.length, min: rtts[0], mean: r1(rtts.reduce((a, b) => a + b, 0) / rtts.length), max: rtts[rtts.length - 1],
        p50: percentile(rtts, 50), p95: percentile(rtts, 95), p99: percentile(rtts, 99) } : null,
      jitterMs: live.length ? r1(live.reduce((a, s) => a + s.jitter, 0) / live.length) : null,
      estimatedLossPercent: live.length ? r2(live.reduce((a, s) => a + s.loss, 0) / live.length) : null,
      tcpRetransmissions: win ? null : Math.floor(counters.timeouts * 7 + (now - startMs) / 900),
      rxBytesPerSec: rx, txBytesPerSec: tx, pendingOutgoingBytes: live.reduce((a, s) => a + s.pending, 0),
      timeouts: counters.timeouts, disconnectsPerMin: events.disconnects.length, failedRecoveries: counters.failedRecoveries,
      quality: quality_,
      clients: live.slice(0, 500).map((s) => ({ sessionId: s.sessionId, userId: s.userId, nickname: s.nickname, cityId: s.cityId,
        rttMs: s.rtt, jitterMs: s.jitter, lossPercent: s.loss, rxBytesPerSec: s.rx, txBytesPerSec: s.tx, pendingBytes: s.pending,
        quality: quality(s), connectedSec: Math.floor((now - s.connectedAt) / 1000) }))
    },
    cities: cities.map((c) => {
      const inCity = sessions.filter((s) => s.cityId === c.id);
      return {
        id: c.id, name: c.name, status: c.status, users: inCity.length, capacity: c.capacity, minLevel: c.minLevel,
        vehicles: { total: c.vehiclesTotal, inUse: Math.min(c.vehiclesTotal, Math.floor(inCity.length * 0.05)) },
        activeActivities: Math.floor(inCity.filter((s) => s.facilityId).length / 4), activeCompetitions: Math.floor(inCity.length / 40),
        waitingRooms: Math.floor(inCity.length / 60),
        chat: { messagesPerMin: c.chatPerMin, blockedPerMin: c.blockedPerMin },
        admissionFailures: { ...c.admissionFailures },
        simTimeMsAvg: r2(0.02 + inCity.length * 0.0015)
      };
    }),
    facilities: facilities.map((f) => {
      const occ = sessions.filter((s) => s.facilityId === f.id).length;
      const sport = f.type === 'sport';
      const inst = sport ? Math.max(1, Math.round(f.capacity / 10)) : 0;
      return {
        id: f.id, cityId: f.cityId, name: f.name, type: f.type, sport: f.sport,
        status: !f.open ? 'closed' : occ >= f.capacity ? 'full' : 'available', occupancy: occ, capacity: f.capacity, minLevel: f.minLevel,
        stats: {
          purchases: f.purchases, reservationsActive: f.type === 'restaurant' ? Math.floor(occ / 3) : 0,
          ordersPending: f.type === 'restaurant' ? Math.floor(between(0, occ / 2 + 1)) : 0, ordersTotal: f.ordersTotal,
          photos: f.type === 'photo_studio' ? f.photos : 0, photoUploads: f.type === 'photo_studio' ? f.photoUploads : 0,
          exhibitions: f.type === 'photo_studio' ? f.exhibitions : 0,
          pairsActive: f.sport === 'ice_skating' ? Math.floor(occ / 4) : 0,
          matchesRunning: sport ? Math.min(inst, Math.floor(occ / 4)) : 0, matchesWaiting: sport ? Math.floor(between(0, 3)) : 0,
          waitingRooms: sport ? Math.floor(occ / 8) : 0, queueLength: sport ? Math.floor(between(0, 6)) : 0,
          instancesOccupied: sport ? Math.min(inst, Math.ceil(occ / 4)) : 0, instancesTotal: inst,
          trainingsPerMin: sport ? Math.floor(occ * between(0.2, 0.6)) : 0
        }
      };
    })
  };
}

// ---------------- admin actions ----------------
function addAudit(actor, action, params) {
  audit.push({ ts: new Date().toISOString(), actor, action, params });
  if (audit.length > 1000) audit.shift();
}

function admin(action, body) {
  const b = body || {};
  switch (action) {
    case 'announce':
      if (typeof b.text !== 'string' || !b.text.trim()) return { ok: false, error: 'text required' };
      console.log(`[mock] ANNOUNCEMENT: ${b.text}`); return { ok: true };
    case 'city': {
      const c = cities.find((x) => x.id === b.cityId); if (!c) return { ok: false, error: 'unknown cityId' };
      if (b.status !== undefined) { if (!['online', 'maintenance', 'closed'].includes(b.status)) return { ok: false, error: 'bad status' }; c.status = b.status; }
      if (b.capacity !== undefined) c.capacity = b.capacity;
      if (b.minLevel !== undefined) c.minLevel = b.minLevel;
      if (c.status !== 'online') { for (let i = sessions.length - 1; i >= 0; i--) if (sessions[i].cityId === c.id && rand() < 0.5) { sessions.splice(i, 1); events.disconnects.push(Date.now()); } }
      return { ok: true };
    }
    case 'facility': {
      const f = facilities.find((x) => x.id === b.facilityId); if (!f) return { ok: false, error: 'unknown facilityId' };
      if (b.open !== undefined) f.open = !!b.open;
      if (b.capacity !== undefined) f.capacity = b.capacity;
      if (b.minLevel !== undefined) f.minLevel = b.minLevel;
      return { ok: true };
    }
    case 'disconnect': {
      const i = sessions.findIndex((s) => s.userId === b.userId); if (i < 0) return { ok: false, error: 'user not connected' };
      sessions.splice(i, 1); events.disconnects.push(Date.now()); return { ok: true };
    }
    case 'suspend': {
      if (!Number.isInteger(b.userId) || !Number.isInteger(b.minutes)) return { ok: false, error: 'userId and minutes required' };
      suspended.set(b.userId, Date.now() + b.minutes * 60000);
      const i = sessions.findIndex((s) => s.userId === b.userId); if (i >= 0) sessions.splice(i, 1);
      return { ok: true };
    }
    case 'unsuspend':
      if (!suspended.has(b.userId)) return { ok: false, error: 'user not suspended' };
      suspended.delete(b.userId); return { ok: true };
    case 'maintenance':
      if (typeof b.on !== 'boolean') return { ok: false, error: 'on must be boolean' };
      state.maintenance = b.on; if (state.status !== 'shutting_down') state.status = b.on ? 'maintenance' : 'online'; return { ok: true };
    case 'shutdown': {
      const g = Number.isInteger(b.graceSec) ? b.graceSec : 30;
      state.status = 'shutting_down'; state.shutdownAt = Date.now() + g * 1000;
      console.log(`[mock] graceful shutdown requested, exiting in ${g} s`); return { ok: true };
    }
    default: return null;
  }
}

// ---------------- fault injection ----------------
let server = null;
const sockets = new Set();
function setMode(mode, forSec) {
  if (!['normal', 'hang', 'down', 'frozen', 'error'].includes(mode)) return false;
  state.mode = mode;
  state.modeUntil = forSec ? Date.now() + forSec * 1000 : (mode === 'down' ? Date.now() + 30000 : null);
  state.frozenTel = mode === 'frozen' ? telemetry() : null;
  console.log(`[mock] mode -> ${mode}${state.modeUntil ? ` for ${Math.round((state.modeUntil - Date.now()) / 1000)} s` : ''}`);
  if (mode === 'down' && server && server.listening) {
    server.close(); for (const s of sockets) s.destroy();
  } else if (mode !== 'down' && server && !server.listening) listen();
  return true;
}

function control(b) {
  const out = {};
  if (b.mode !== undefined) {
    if (!['normal', 'hang', 'down', 'frozen', 'error'].includes(b.mode)) return { ok: false, error: 'bad mode' };
    setTimeout(() => setMode(b.mode, Number(b.forSec) || 0), 50); // after this response is sent
  }
  if (b.scenario !== undefined) { state.scenario = b.scenario === 'stress' ? 'stress' : 'normal'; out.scenario = state.scenario; }
  if (b.dbOk !== undefined) state.dbOk = !!b.dbOk;
  if (Number.isInteger(b.photoBurst) && b.photoBurst > 0) {
    const now = Date.now();
    for (let i = 0; i < Math.min(b.photoBurst, 1000); i++) photos.push(newPhoto('pending', now));
    out.photos = photoTelemetry();
  }
  return { ok: true, mode: b.mode || state.mode, scenario: state.scenario, dbOk: state.dbOk, ...out };
}

// ---------------- HTTP ----------------
function send(res, status, obj) {
  const body = JSON.stringify(obj);
  res.writeHead(status, { 'Content-Type': 'application/json', 'Content-Length': Buffer.byteLength(body), 'Cache-Control': 'no-store' });
  res.end(body);
}

function handler(req, res) {
  const url = new URL(req.url, 'https://mock');
  const auth = String(req.headers.authorization || '');
  const token = auth.startsWith('Bearer ') ? auth.slice(7) : null;
  const isAdmin = token === OPT.adminToken, isRead = isAdmin || token === OPT.readToken;

  if (state.mode === 'hang') return; // never answer (socket left open until client gives up)
  if (url.pathname === '/api/v1/health') return send(res, 200, { ok: true, serverId: OPT.serverId, timestampMs: Date.now() });
  if (!token) return send(res, 401, { error: 'missing bearer token' });
  if (!isRead) return send(res, 401, { error: 'invalid token' });
  if (state.mode === 'error' && url.pathname !== '/mock/control') return send(res, 500, { error: 'simulated internal error' });

  if (req.method === 'GET' && url.pathname === '/api/v1/telemetry') return send(res, 200, state.frozenTel || telemetry());
  if (req.method === 'GET' && url.pathname === '/api/v1/sessions') {
    const q = String(url.searchParams.get('q') || '').toLowerCase();
    return send(res, 200, { sessions: sessions.filter((s) => s.nickname.toLowerCase().startsWith(q)).slice(0, 100).map((s) => ({
      sessionId: s.sessionId, userId: s.userId, nickname: s.nickname, level: s.level, cityId: s.cityId, facilityId: s.facilityId,
      connected: !s.linkdead, remote: s.remote, connectedSec: Math.floor((Date.now() - s.connectedAt) / 1000) })) });
  }
  if (req.method === 'GET' && url.pathname === '/api/v1/photos') {
    const r = listPhotos(url.searchParams);
    return send(res, r.status, r.body);
  }
  if (req.method === 'GET' && url.pathname === '/api/v1/audit') {
    const limit = Math.min(1000, Number(url.searchParams.get('limit')) || 100);
    return send(res, 200, { entries: audit.slice(-limit).reverse() });
  }
  if (req.method === 'POST' && (url.pathname.startsWith('/api/v1/admin/') || url.pathname === '/mock/control')) {
    if (!isAdmin) return send(res, 403, { error: 'admin token required' });
    let data = '';
    req.on('data', (c) => { data += c; if (data.length > 65536) req.destroy(); });
    req.on('end', () => {
      let body;
      try { body = data ? JSON.parse(data) : {}; } catch { return send(res, 400, { error: 'invalid JSON' }); }
      if (url.pathname === '/mock/control') return send(res, 200, control(body));
      const action = url.pathname.slice('/api/v1/admin/'.length);
      const actor = String(req.headers['x-admin-user'] || 'unknown').slice(0, 64);
      let r = action === 'photoModerate' ? photoModerate(body, actor) : admin(action, body);
      if (r === null) return send(res, 404, { error: 'unknown action' });
      const httpStatus = r.httpStatus || 200; r = { ...r }; delete r.httpStatus;
      addAudit(actor, action, body);
      console.log(`[mock] admin ${actor}: ${action} ${JSON.stringify(body)} -> ${JSON.stringify(r)}`);
      return send(res, httpStatus, r);
    });
    return;
  }
  return send(res, 404, { error: 'not found' });
}

function listen() {
  server = https.createServer({ cert: fs.readFileSync(OPT.cert), key: fs.readFileSync(OPT.key), minVersion: 'TLSv1.2' }, handler);
  server.on('connection', (s) => { sockets.add(s); s.on('close', () => sockets.delete(s)); });
  server.on('tlsClientError', () => { counters.tlsHandshakeFailures++; });
  server.on('error', (e) => { console.error(`[mock] ${e.message}`); process.exit(1); });
  server.listen(OPT.port, OPT.bind, () => console.log(`[mock] MOCK game server "${OPT.serverId}" (${OPT.os}) on https://${OPT.bind}:${OPT.port} – SIMULATED DATA`));
}

setInterval(simulate, 1000);
simulate();
listen();
if (OPT.mode !== 'normal') setTimeout(() => setMode(OPT.mode), 100);

// stdin commands (handy on Windows where signals are limited)
if (process.stdin.isTTY || process.env.MOCK_STDIN === '1') {
  const rl = readline.createInterface({ input: process.stdin });
  rl.on('line', (line) => {
    const [cmd, a] = line.trim().split(/\s+/);
    if (['normal', 'hang', 'down', 'frozen', 'error'].includes(cmd)) setMode(cmd, Number(a) || 0);
    else if (cmd === 'stress' || cmd === 'calm') control({ scenario: cmd === 'stress' ? 'stress' : 'normal' });
    else if (cmd === 'db') control({ dbOk: a !== 'off' });
    else if (cmd) console.log('commands: normal | hang [sec] | down [sec] | frozen [sec] | error [sec] | stress | calm | db on|off');
  });
}
process.on('SIGINT', () => process.exit(0));
process.on('SIGTERM', () => process.exit(0));
