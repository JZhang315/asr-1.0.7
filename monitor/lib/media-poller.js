'use strict';
// Polls every configured media service (PROTOCOL.md §8): GET /v1/metrics (Bearer adminToken) and
// GET /v1/health (no auth). Status semantics match the game-server poller:
//   online   fresh metrics (age <= 3 x poll interval)
//   stale    last good metrics older than that (timeouts, HTTP errors, frozen/invalid documents)
//   offline  unreachable, or nothing fresh for offlineAfterMs
//   unknown  no poll completed yet
// Cumulative upload counters are turned into per-minute rates from counter deltas (≈ last 60 s).

const { EventEmitter } = require('events');
const { GameServerClient } = require('./gameapi');

const num = (v) => (typeof v === 'number' && Number.isFinite(v) ? v : null);
const r1 = (v) => (v === null ? null : Math.round(v * 10) / 10);
const RATE_WINDOW_MS = 60000;

function historyKey(id) { return `media.${id}`; }

class MediaPoller extends EventEmitter {
  constructor(cfg, history, log) {
    super();
    this.cfg = cfg; this.history = history; this.log = log;
    this.staleMs = 3 * cfg.pollIntervalMs;
    this.states = new Map();
    for (const m of cfg.media) {
      this.states.set(m.id, {
        id: m.id, name: m.name || m.id, baseUrl: m.baseUrl, media: m, client: new GameServerClient(m),
        inFlight: false, lastAttemptMs: 0, lastSuccessMs: 0, lastError: null, lastErrorKind: null, lastErrorMs: 0,
        consecutiveFailures: 0, metrics: null, health: null, healthMs: 0, healthError: null,
        latencyMs: null, cert: null, warnings: [], counterLog: [], rates: null
      });
    }
  }

  start() {
    if (!this.states.size) return;
    for (const st of this.states.values()) this.pollOne(st);
    this.timer = setInterval(() => { for (const st of this.states.values()) this.pollOne(st); }, this.cfg.pollIntervalMs);
    this.tick = setInterval(() => this.emit('tick'), 1000);
  }

  stop() { clearInterval(this.timer); clearInterval(this.tick); for (const st of this.states.values()) st.client.close(); }

  async pollHealth(st) {
    try {
      const r = await st.client.request('GET', '/v1/health', { timeoutMs: this.cfg.pollTimeoutMs });
      if (r.cert) st.cert = r.cert;
      if (!r.json || typeof r.json !== 'object') throw new Error(`health: HTTP ${r.status}, no JSON`);
      // A 503 with a JSON body is still a valid "not ok" answer.
      st.health = r.json; st.healthMs = Date.now(); st.healthError = r.status === 200 ? null : `HTTP ${r.status}`;
    } catch (e) {
      st.healthError = e.message;
    }
  }

  async pollOne(st) {
    if (st.inFlight) return;
    st.inFlight = true;
    const t = Date.now();
    st.lastAttemptMs = t;
    const health = this.pollHealth(st);
    try {
      const r = await st.client.getJson('/v1/metrics', { token: st.media.adminToken, timeoutMs: this.cfg.pollTimeoutMs });
      if (r.cert) st.cert = r.cert;
      const m = r.json;
      if (!m || typeof m !== 'object' || !m.uploads || typeof m.uploads !== 'object') {
        throw Object.assign(new Error('metrics document malformed (no uploads section)'), { kind: 'invalid' });
      }
      const prevTs = st.metrics && num(st.metrics.timestampMs);
      if (prevTs && num(m.timestampMs) !== null && m.timestampMs <= prevTs) {
        throw Object.assign(new Error('metrics timestamp is not advancing (frozen data)'), { kind: 'frozen' });
      }
      st.metrics = m;
      st.latencyMs = Math.round(r.latencyMs * 10) / 10;
      st.lastSuccessMs = Date.now();
      st.consecutiveFailures = 0; st.lastError = null; st.lastErrorKind = null;
      st.warnings = [];
      if (typeof m.serverId === 'string' && m.serverId !== st.id) {
        // Not fatal (unlike game servers, media ids are not used to attribute player data) – just visible.
        st.warnings.push(`media service reports serverId "${m.serverId}", configured id is "${st.id}"`);
      }
      if (num(m.timestampMs) !== null && Math.abs(m.timestampMs - st.lastSuccessMs) > 30000) {
        st.warnings.push(`clock skew ${Math.round((m.timestampMs - st.lastSuccessMs) / 1000)} s between monitor and media service`);
      }
      this.updateRates(st, st.lastSuccessMs, m);
      this.history.add(historyKey(st.id), this.sample(st, st.lastSuccessMs));
    } catch (e) {
      st.consecutiveFailures++;
      st.lastError = e.message; st.lastErrorKind = e.kind || 'error'; st.lastErrorMs = Date.now();
      this.history.add(historyKey(st.id), { t, gap: 1 });
      if (st.consecutiveFailures === 1 || st.consecutiveFailures % 30 === 0) {
        this.log.warn(`poll media ${st.id} failed (${st.lastErrorKind}): ${e.message} [x${st.consecutiveFailures}]`);
      }
    } finally {
      await health;
      st.inFlight = false;
      this.emit('polled', st.id);
    }
  }

  updateRates(st, now, m) {
    const u = m.uploads || {}, d = m.downloads || {};
    const entry = { t: now, ok: num(u.ok), failed: num(u.failed), rejected: num(u.rejected), downloads: num(d.count) };
    const last = st.counterLog[st.counterLog.length - 1];
    // Counter went backwards => the media service restarted; start a new window.
    if (last && ['ok', 'failed', 'rejected', 'downloads'].some((k) => entry[k] !== null && last[k] !== null && entry[k] < last[k])) st.counterLog = [];
    st.counterLog.push(entry);
    while (st.counterLog.length > 2 && now - st.counterLog[1].t >= RATE_WINDOW_MS) st.counterLog.shift();
    const first = st.counterLog[0];
    const dt = now - first.t;
    if (dt < 10000) { st.rates = null; return; } // not enough span yet
    const rate = (k) => (entry[k] === null || first[k] === null ? null : r1(((entry[k] - first[k]) / dt) * 60000));
    st.rates = { okPerMin: rate('ok'), failedPerMin: rate('failed'), rejectedPerMin: rate('rejected'), downloadsPerMin: rate('downloads'), windowSec: Math.round(dt / 1000) };
  }

  sample(st, t) {
    const m = st.metrics || {}, p = m.processing || {}, s = m.storage || {}, x = st.rates || {};
    return {
      t,
      upOk: x.okPerMin ?? null, upFail: x.failedPerMin ?? null, upRej: x.rejectedPerMin ?? null,
      dlPm: num(m.downloads && m.downloads.perMin) ?? x.downloadsPerMin ?? null,
      procAvg: num(p.avgMs), procMax: num(p.maxMs), queue: num(p.queue),
      storLat: num(s.lastLatencyMs), storOk: typeof s.ok === 'boolean' ? (s.ok ? 1 : 0) : null
    };
  }

  status(st, now = Date.now()) {
    if (!st.lastSuccessMs) return st.consecutiveFailures > 0 ? 'offline' : 'unknown';
    const age = now - st.lastSuccessMs;
    if (age <= this.staleMs) return 'online';
    if (st.lastErrorKind === 'unreachable' || age > this.cfg.offlineAfterMs) return 'offline';
    return 'stale';
  }

  /** storage ok: false if either metrics or a fresh health answer says so. */
  storageOk(st) {
    const ms = st.metrics && st.metrics.storage, hs = st.health && st.health.storage;
    const vals = [ms && ms.ok, hs && st.healthMs >= st.lastSuccessMs - this.staleMs ? hs.ok : undefined].filter((v) => typeof v === 'boolean');
    if (!vals.length) return null;
    return vals.every(Boolean);
  }

  summary(st, now = Date.now()) {
    const m = st.metrics || {};
    const u = m.uploads || {}, p = m.processing || {}, s = m.storage || {}, d = m.downloads || {}, pu = m.purge || {};
    return {
      id: st.id, name: st.name, baseUrl: st.baseUrl, kind: 'media',
      status: this.status(st, now),
      ageMs: st.lastSuccessMs ? now - st.lastSuccessMs : null,
      lastSuccessMs: st.lastSuccessMs || null, lastAttemptMs: st.lastAttemptMs || null,
      lastError: st.lastError, lastErrorKind: st.lastErrorKind, consecutiveFailures: st.consecutiveFailures,
      latencyMs: st.latencyMs, warnings: st.warnings,
      cert: st.cert ? { validTo: st.cert.validTo, daysLeft: Math.floor((st.cert.validToMs - now) / 86400000), subject: st.cert.subject } : null,
      reportedId: typeof m.serverId === 'string' ? m.serverId : null,
      metricsTimestampMs: num(m.timestampMs),
      health: st.health ? { ok: st.health.ok ?? null, storage: st.health.storage || null, ageMs: now - st.healthMs } : null,
      healthError: st.healthError,
      storageOk: this.storageOk(st), storageType: s.type || (st.health && st.health.storage && st.health.storage.type) || null,
      storageLatencyMs: num(s.lastLatencyMs), storageErrors: num(s.errors), storageObjects: num(s.objects),
      uploads: { ok: num(u.ok), failed: num(u.failed), rejected: num(u.rejected), bytesIn: num(u.bytesIn), perMin: num(u.perMin) },
      downloads: { count: num(d.count), bytesOut: num(d.bytesOut), perMin: num(d.perMin) },
      rates: st.rates,
      processing: { avgMs: num(p.avgMs), maxMs: num(p.maxMs), queue: num(p.queue), workers: num(p.workers) },
      purge: { lastRunMs: num(pu.lastRunMs), purged: num(pu.purged), stalled: num(pu.stalled) },
      lastPoint: this.history.ring(historyKey(st.id)).last()
    };
  }

  summaries(now = Date.now()) { return [...this.states.values()].map((st) => this.summary(st, now)); }

  get(id) { return this.states.get(id) || null; }

  /** Media state whose accepted origins include the origin of `url`, or null. */
  forOrigin(origin) {
    for (const st of this.states.values()) if (st.media.acceptedOrigins.includes(origin)) return st;
    return null;
  }
}

module.exports = { MediaPoller, historyKey };
