'use strict';
// Polls every configured game server's /api/v1/telemetry and derives a status:
//   online | maintenance   fresh sample (age <= 3 x poll interval)
//   stale                  last good sample older than 3 x poll interval (values shown with age)
//   offline                unreachable (connection refused / DNS / reset) or no sample for offlineAfterMs
//   unknown                no poll completed yet

const { EventEmitter } = require('events');
const { GameServerClient } = require('./gameapi');
const { compactSample } = require('./history');

const num = (v) => (typeof v === 'number' && Number.isFinite(v) ? v : null);

class Poller extends EventEmitter {
  constructor(cfg, history, log) {
    super();
    this.cfg = cfg; this.history = history; this.log = log;
    this.staleMs = 3 * cfg.pollIntervalMs;
    this.states = new Map();
    for (const s of cfg.servers) {
      this.states.set(s.id, {
        id: s.id, name: s.name || s.id, baseUrl: s.baseUrl, osHint: s.osFamily || null,
        client: new GameServerClient(s), server: s,
        inFlight: false, lastAttemptMs: 0, lastSuccessMs: 0, lastError: null, lastErrorKind: null,
        lastErrorMs: 0, consecutiveFailures: 0, telemetry: null, latencyMs: null, cert: null, warnings: []
      });
    }
  }

  start() {
    for (const st of this.states.values()) this.pollOne(st);
    this.timer = setInterval(() => { for (const st of this.states.values()) this.pollOne(st); }, this.cfg.pollIntervalMs);
    // Status can change purely through the passage of time (online -> stale -> offline).
    this.tick = setInterval(() => this.emit('tick'), 1000);
  }

  stop() { clearInterval(this.timer); clearInterval(this.tick); for (const st of this.states.values()) st.client.close(); }

  async pollOne(st) {
    if (st.inFlight) return; // a hung request counts against freshness; do not pile up
    st.inFlight = true;
    const t = Date.now();
    st.lastAttemptMs = t;
    try {
      const r = await st.client.getJson('/api/v1/telemetry', { token: st.server.readToken, timeoutMs: this.cfg.pollTimeoutMs });
      if (r.cert) st.cert = r.cert;
      const tel = r.json;
      if (!tel || typeof tel !== 'object' || typeof tel.serverId !== 'string') {
        throw Object.assign(new Error('telemetry document malformed (no serverId)'), { kind: 'invalid' });
      }
      if (tel.serverId !== st.id) {
        throw Object.assign(new Error(`serverId mismatch: configured "${st.id}", server reports "${tel.serverId}"`), { kind: 'invalid' });
      }
      const prevTs = st.telemetry && st.telemetry.timestampMs;
      if (prevTs && num(tel.timestampMs) !== null && tel.timestampMs <= prevTs) {
        throw Object.assign(new Error('telemetry timestamp is not advancing (frozen data)'), { kind: 'frozen' });
      }
      st.telemetry = tel;
      st.latencyMs = Math.round(r.latencyMs * 10) / 10;
      st.lastSuccessMs = Date.now();
      st.consecutiveFailures = 0;
      st.lastError = null; st.lastErrorKind = null;
      st.warnings = [];
      if (num(tel.timestampMs) !== null && Math.abs(tel.timestampMs - st.lastSuccessMs) > 30000) {
        st.warnings.push(`clock skew ${Math.round((tel.timestampMs - st.lastSuccessMs) / 1000)} s between monitor and server`);
      }
      this.history.add(st.id, compactSample(st.lastSuccessMs, tel));
    } catch (e) {
      st.consecutiveFailures++;
      st.lastError = e.message; st.lastErrorKind = e.kind || 'error'; st.lastErrorMs = Date.now();
      this.history.add(st.id, { t, gap: 1 });
      if (st.consecutiveFailures === 1 || st.consecutiveFailures % 30 === 0) {
        this.log.warn(`poll ${st.id} failed (${st.lastErrorKind}): ${e.message} [x${st.consecutiveFailures}]`);
      }
    } finally {
      st.inFlight = false;
      this.emit('polled', st.id);
    }
  }

  status(st, now = Date.now()) {
    if (!st.lastSuccessMs) return st.consecutiveFailures > 0 ? 'offline' : 'unknown';
    const age = now - st.lastSuccessMs;
    if (age <= this.staleMs) {
      const tel = st.telemetry || {};
      const svc = tel.service || {};
      if (svc.online === false) return 'offline';
      if (tel.status === 'maintenance' || tel.status === 'shutting_down' || svc.maintenance === true) return 'maintenance';
      return 'online';
    }
    if (st.lastErrorKind === 'unreachable' || age > this.cfg.offlineAfterMs) return 'offline';
    return 'stale';
  }

  /** Small per-server summary for the overview / SSE. */
  summary(st, now = Date.now()) {
    const tel = st.telemetry || null;
    const h = (tel && tel.host) || {}, s = (tel && tel.service) || {}, n = (tel && tel.network) || {};
    const cities = (tel && Array.isArray(tel.cities)) ? tel.cities : [];
    return {
      id: st.id, name: st.name, baseUrl: st.baseUrl,
      status: this.status(st, now),
      serverStatus: tel ? tel.status || null : null,
      ageMs: st.lastSuccessMs ? now - st.lastSuccessMs : null,
      lastSuccessMs: st.lastSuccessMs || null, lastAttemptMs: st.lastAttemptMs || null,
      lastError: st.lastError, lastErrorKind: st.lastErrorKind, consecutiveFailures: st.consecutiveFailures,
      latencyMs: st.latencyMs, warnings: st.warnings,
      cert: st.cert ? { validTo: st.cert.validTo, daysLeft: Math.floor((st.cert.validToMs - now) / 86400000), subject: st.cert.subject } : null,
      telemetryTimestampMs: tel ? num(tel.timestampMs) : null,
      version: tel ? (tel.version ?? s.version ?? null) : null,
      osFamily: h.osFamily || st.osHint || null, os: h.os ?? null, hostname: h.hostname ?? null,
      uptimeSec: num(h.uptimeSec), processUptimeSec: num(h.processUptimeSec),
      cpuPercent: num(h.cpu && h.cpu.usagePercent), memPercent: num(h.memory && h.memory.usagePercent),
      connections: num(s.connections), maxConnections: num(s.maxConnections),
      authenticatedSessions: num(s.authenticatedSessions),
      rttP95: num(n.rttMs && n.rttMs.p95), tickHz: num(s.tick && s.tick.actualHz), tickTargetHz: num(s.tick && s.tick.targetHz),
      dbOk: s.database ? s.database.ok ?? null : null,
      cityCount: cities.length,
      photos: tel && tel.photos && typeof tel.photos === 'object'
        ? { pending: num(tel.photos.pending), reported: num(tel.photos.reported), unreviewed: num(tel.photos.unreviewed),
          approved: num(tel.photos.approved), total: num(tel.photos.total) } : null,
      lastPoint: this.history.ring(st.id).last()
    };
  }

  summaries(now = Date.now()) { return [...this.states.values()].map((st) => this.summary(st, now)); }

  get(id) { return this.states.get(id) || null; }
}

module.exports = { Poller };
