'use strict';
// Configuration loading / saving for the monitor.
// All relative paths in the config are resolved against the monitor directory.

const fs = require('fs');
const path = require('path');

const MONITOR_DIR = path.resolve(__dirname, '..');

const DEFAULTS = {
  listen: { host: '127.0.0.1', port: 9443 },
  tls: { certFile: null, keyFile: null, minVersion: 'TLSv1.2' },
  pollIntervalMs: 2000,
  pollTimeoutMs: 4000,
  offlineAfterMs: 30000,
  historyMinutes: 60,
  history: { persist: true, dir: 'data', retentionHours: 24 },
  sessionIdleMinutes: 30,
  sessionMaxHours: 12,
  login: { maxFailuresPerIp: 10, ipWindowMinutes: 15, maxFailuresPerUser: 5, lockoutMinutes: 15 },
  auditFile: 'data/audit.jsonl',
  users: [],
  servers: [],
  media: [],
  moderation: { imageMaxBytes: 4 * 1024 * 1024, imageTimeoutMs: 8000, urlCacheMax: 20000 },
  alerts: {
    evaluateEveryMs: 2000,
    clearAfterSec: 10,
    suppressRepeatMinutes: 15,
    resolvedRetention: 500,
    logFile: 'data/alerts.jsonl',
    cpu: { enabled: true, percent: 90, forSec: 300 },
    ram: { enabled: true, percent: 85, forSec: 0 },
    disk: { enabled: true, percent: 90 },
    heartbeat: { enabled: true, timeoutSec: 10 },
    cityCapacity: { enabled: true, percent: 95 },
    rttP95: { enabled: true, ms: 500, forSec: 60 },
    disconnects: { enabled: true, baselineMinutes: 30, factor: 3, minPerMin: 20 },
    errors: { enabled: true, baselineMinutes: 30, factor: 3, minPerMin: 10 },
    database: { enabled: true },
    tlsCert: { enabled: true, days: 30, criticalDays: 7 },
    moderationQueue: { enabled: true, count: 50, forSec: 0 },
    mediaDown: { enabled: true, timeoutSec: 10 },
    mediaStorage: { enabled: true },
    mediaFailedUploads: { enabled: true, perMin: 5, forSec: 60 }
  },
  webhook: { url: null, timeoutMs: 5000, headers: {} }
};

function isPlainObject(v) { return v !== null && typeof v === 'object' && !Array.isArray(v); }

function deepMerge(base, over) {
  if (!isPlainObject(base) || !isPlainObject(over)) return over === undefined ? base : over;
  const out = { ...base };
  for (const [k, v] of Object.entries(over)) {
    if (k.startsWith('_')) continue; // "_comment" keys etc.
    out[k] = isPlainObject(v) && isPlainObject(base[k]) ? deepMerge(base[k], v) : v;
  }
  return out;
}

function resolvePath(p) {
  if (!p) return p;
  return path.isAbsolute(p) ? p : path.resolve(MONITOR_DIR, p);
}

function defaultConfigPath() {
  return process.env.MONITOR_CONFIG ? path.resolve(process.env.MONITOR_CONFIG) : path.join(MONITOR_DIR, 'config.json');
}

function readRaw(file) {
  const text = fs.readFileSync(file, 'utf8');
  try { return JSON.parse(text); } catch (e) { throw new Error(`Invalid JSON in ${file}: ${e.message}`); }
}

function writeRaw(file, raw) {
  const tmp = `${file}.tmp-${process.pid}`;
  fs.writeFileSync(tmp, JSON.stringify(raw, null, 2) + '\n', { mode: 0o600 });
  fs.renameSync(tmp, file);
}

const ID_RE = /^[A-Za-z0-9_.-]{1,64}$/;
const ROLES = ['viewer', 'moderator', 'admin'];

function loadConfig(file = defaultConfigPath()) {
  const raw = readRaw(file);
  const cfg = deepMerge(DEFAULTS, raw);
  const errors = [];

  cfg.tls.certFile = resolvePath(cfg.tls.certFile);
  cfg.tls.keyFile = resolvePath(cfg.tls.keyFile);
  cfg.auditFile = resolvePath(cfg.auditFile);
  cfg.history.dir = resolvePath(cfg.history.dir);
  cfg.alerts.logFile = resolvePath(cfg.alerts.logFile);

  if (!(cfg.pollIntervalMs >= 500)) errors.push('pollIntervalMs must be >= 500');
  if (!(cfg.historyMinutes >= 1)) errors.push('historyMinutes must be >= 1');

  const seen = new Set();
  cfg.users = (cfg.users || []).filter((u) => !(u && u.disabled));
  for (const u of cfg.users) {
    if (!u.username || !ID_RE.test(u.username)) errors.push(`invalid username: ${u.username}`);
    if (!ROLES.includes(u.role)) errors.push(`user ${u.username}: role must be ${ROLES.join('|')}`);
    if (!u.passwordHash) errors.push(`user ${u.username}: passwordHash missing`);
  }

  cfg.servers = (cfg.servers || []).filter((s) => s && s.enabled !== false).map((s) => {
    if (!s.id || !ID_RE.test(s.id)) errors.push(`invalid server id: ${s.id}`);
    if (seen.has(s.id)) errors.push(`duplicate server id: ${s.id}`);
    seen.add(s.id);
    let url;
    try { url = new URL(s.baseUrl); } catch { errors.push(`server ${s.id}: invalid baseUrl`); }
    if (url && url.protocol !== 'https:') errors.push(`server ${s.id}: baseUrl must be https://`);
    if (!s.readToken) errors.push(`server ${s.id}: readToken missing`);
    return { name: s.id, ...s, caFile: resolvePath(s.caFile) };
  });

  cfg.media = (cfg.media || []).filter((m) => m && m.enabled !== false).map((m) => {
    if (!m.id || !ID_RE.test(m.id)) errors.push(`invalid media id: ${m.id}`);
    if (seen.has(m.id)) errors.push(`duplicate id (media ids must differ from server ids and each other): ${m.id}`);
    seen.add(m.id);
    let url;
    try { url = new URL(m.baseUrl); } catch { errors.push(`media ${m.id}: invalid baseUrl`); }
    if (url && url.protocol !== 'https:') errors.push(`media ${m.id}: baseUrl must be https://`);
    if (url && (url.pathname !== '/' || url.search || url.username)) errors.push(`media ${m.id}: baseUrl must be an origin only (https://host:port)`);
    if (!m.adminToken) errors.push(`media ${m.id}: adminToken missing`);
    // Origins the game servers may use inside signed URLs for this media service (e.g. a public host name);
    // they are accepted by the image proxy and rewritten to baseUrl. baseUrl itself is always accepted.
    const aliases = [];
    for (const a of Array.isArray(m.signedUrlOrigins) ? m.signedUrlOrigins : []) {
      try { const u = new URL(a); if (u.protocol !== 'https:') throw new Error(); aliases.push(u.origin); }
      catch { errors.push(`media ${m.id}: invalid signedUrlOrigins entry ${a}`); }
    }
    return { name: m.id, ...m, origin: url ? url.origin : null, acceptedOrigins: url ? [url.origin, ...aliases] : aliases, caFile: resolvePath(m.caFile) };
  });
  const mc = cfg.moderation;
  if (!(mc.imageMaxBytes >= 1024 && mc.imageMaxBytes <= 64 * 1024 * 1024)) errors.push('moderation.imageMaxBytes must be 1 KiB..64 MiB');

  if (errors.length) throw new Error('Configuration errors:\n  - ' + errors.join('\n  - '));
  return { cfg, raw, file };
}

module.exports = { loadConfig, readRaw, writeRaw, defaultConfigPath, resolvePath, MONITOR_DIR, DEFAULTS, ID_RE, ROLES };
