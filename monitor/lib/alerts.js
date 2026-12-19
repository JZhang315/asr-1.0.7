'use strict';
// Threshold alerting (SRS §24.3). Rules are evaluated per server; an alert fires once its
// condition has held for `forSec`, resolves after it has been clear for `clearAfterSec`,
// and a repeat within `suppressRepeatMinutes` of resolution re-opens the same alert
// (count++) without a new notification.

const { EventEmitter } = require('events');
const crypto = require('crypto');
const fs = require('fs');
const path = require('path');
const http = require('http');
const https = require('https');

const num = (v) => (typeof v === 'number' && Number.isFinite(v) ? v : null);
const fmt = (v, d = 1) => (v === null ? 'n/a' : Number(v).toFixed(d));

class AlertEngine extends EventEmitter {
  constructor(cfg, poller, history, log, mediaPoller = null) {
    super();
    this.cfg = cfg; this.a = cfg.alerts; this.poller = poller; this.history = history; this.log = log; this.mediaPoller = mediaPoller;
    this.active = new Map();   // key -> alert
    this.resolved = [];        // newest first
    this.pending = new Map();  // key -> since ms (condition true, waiting for forSec)
    this.clearing = new Map(); // key -> since ms (condition false, waiting for clearAfterSec)
    this.startedMs = Date.now();
    if (this.a.logFile) fs.mkdirSync(path.dirname(this.a.logFile), { recursive: true });
  }

  start() {
    this.timer = setInterval(() => this.evaluateAll(), this.a.evaluateEveryMs);
  }
  stop() { clearInterval(this.timer); }

  baseline(id, field, minutes) {
    const now = Date.now();
    const vals = this.history.get(id, minutes).filter((s) => s.t < now - 60000 && num(s[field]) !== null).map((s) => s[field]);
    if (vals.length < 10) return null;
    return vals.reduce((x, y) => x + y, 0) / vals.length;
  }

  /** Returns {observed:Set<rulePrefix>, conds:[...]} for one server. */
  conditions(st, now) {
    const A = this.a, id = st.id;
    const conds = [], observed = new Set();
    const add = (rule, subject, severity, value, threshold, message, forSec = 0) =>
      conds.push({ key: `${id}|${rule}|${subject || ''}`, serverId: id, source: 'game', rule, subject: subject || null, severity, value, threshold, message, forSec });

    const status = this.poller.status(st, now);
    if (A.heartbeat.enabled) {
      observed.add('heartbeat');
      const since = st.lastSuccessMs || this.startedMs;
      const age = (now - since) / 1000;
      if ((status === 'stale' || status === 'offline') && age >= A.heartbeat.timeoutSec) {
        add('heartbeat', null, 'critical', Math.round(age), A.heartbeat.timeoutSec,
          `Server ${status}: no fresh telemetry for ${Math.round(age)} s${st.lastError ? ` (${st.lastError})` : ''}`);
      }
    }
    if (A.tlsCert.enabled && st.cert && num(st.cert.validToMs) !== null) {
      observed.add('tls_cert');
      const days = (st.cert.validToMs - now) / 86400000;
      if (days < A.tlsCert.days) {
        add('tls_cert', null, days < A.tlsCert.criticalDays ? 'critical' : 'warning', Math.floor(days), A.tlsCert.days,
          `TLS certificate expires in ${Math.floor(days)} days (${st.cert.validTo})`);
      }
    }

    const fresh = status === 'online' || status === 'maintenance';
    const tel = st.telemetry;
    if (!fresh || !tel) return { observed, conds }; // no data: keep data-driven alerts as they are

    const h = tel.host || {}, s = tel.service || {}, n = tel.network || {};
    const cpu = num(h.cpu && h.cpu.usagePercent);
    if (A.cpu.enabled && cpu !== null) {
      observed.add('cpu');
      if (cpu > A.cpu.percent) add('cpu', null, 'warning', cpu, A.cpu.percent, `CPU ${fmt(cpu)}% > ${A.cpu.percent}% for ${A.cpu.forSec} s`, A.cpu.forSec);
    }
    const mem = num(h.memory && h.memory.usagePercent);
    if (A.ram.enabled && mem !== null) {
      observed.add('ram');
      if (mem > A.ram.percent) add('ram', null, 'warning', mem, A.ram.percent, `RAM ${fmt(mem)}% > ${A.ram.percent}%`, A.ram.forSec);
    }
    if (A.disk.enabled && Array.isArray(h.disks)) {
      observed.add('disk');
      for (const d of h.disks) {
        const p = num(d && d.usagePercent);
        if (p !== null && p > A.disk.percent) add('disk', d.mount, p > 97 ? 'critical' : 'warning', p, A.disk.percent, `Disk ${d.mount} ${fmt(p)}% used > ${A.disk.percent}%`);
      }
    }
    if (A.cityCapacity.enabled && Array.isArray(tel.cities)) {
      observed.add('city_capacity');
      for (const c of tel.cities) {
        const u = num(c && c.users), cap = num(c && c.capacity);
        if (u !== null && cap) {
          const p = (u / cap) * 100;
          if (p > A.cityCapacity.percent) add('city_capacity', c.id, 'warning', Math.round(p * 10) / 10, A.cityCapacity.percent, `City ${c.name || c.id} at ${fmt(p)}% capacity (${u}/${cap})`);
        }
      }
    }
    const p95 = num(n.rttMs && n.rttMs.p95);
    if (A.rttP95.enabled && p95 !== null) {
      observed.add('rtt_p95');
      if (p95 > A.rttP95.ms) add('rtt_p95', null, 'warning', p95, A.rttP95.ms, `Network RTT P95 ${fmt(p95, 0)} ms > ${A.rttP95.ms} ms`, A.rttP95.forSec);
    }
    const rate = (cfgKey, rule, field, value, label) => {
      const rc = A[cfgKey];
      if (!rc.enabled || value === null) return;
      observed.add(rule);
      const base = this.baseline(id, field, rc.baselineMinutes);
      const thr = Math.max(rc.minPerMin, base === null ? 0 : base * rc.factor);
      if (value > thr) add(rule, null, 'warning', value, Math.round(thr * 10) / 10,
        `${label} ${fmt(value)}/min above baseline (${base === null ? 'no baseline yet' : `avg ${fmt(base)}/min`}, threshold ${fmt(thr)}/min)`);
    };
    rate('disconnects', 'disconnects', 'dpm', num(s.disconnectsPerMin), 'Disconnects');
    rate('errors', 'errors', 'epm', num(s.errors && s.errors.perMin), 'Errors');
    if (A.database.enabled && s.database && typeof s.database.ok === 'boolean') {
      observed.add('database');
      if (!s.database.ok) add('database', null, 'critical', 0, 1, `Database unavailable${s.database.errors ? ` (${s.database.errors} errors)` : ''}`);
    }
    const ph = tel.photos;
    if (A.moderationQueue.enabled && ph && typeof ph === 'object' && (num(ph.pending) !== null || num(ph.reported) !== null)) {
      observed.add('moderation_queue');
      const q = (num(ph.pending) || 0) + (num(ph.reported) || 0);
      if (q > A.moderationQueue.count) {
        add('moderation_queue', null, 'warning', q, A.moderationQueue.count,
          `Photo moderation queue ${q} (${num(ph.pending) ?? 0} pending + ${num(ph.reported) ?? 0} reported) > ${A.moderationQueue.count}`, A.moderationQueue.forSec);
      }
    }
    return { observed, conds };
  }

  /** Conditions for one media service (PROTOCOL.md §8). */
  mediaConditions(st, now) {
    const A = this.a, id = st.id, mp = this.mediaPoller;
    const conds = [], observed = new Set();
    const add = (rule, subject, severity, value, threshold, message, forSec = 0) =>
      conds.push({ key: `${id}|${rule}|${subject || ''}`, serverId: id, source: 'media', rule, subject: subject || null, severity, value, threshold, message, forSec });
    const status = mp.status(st, now);
    if (A.mediaDown.enabled) {
      observed.add('media_down');
      const age = (now - (st.lastSuccessMs || this.startedMs)) / 1000;
      if ((status === 'stale' || status === 'offline') && age >= A.mediaDown.timeoutSec) {
        add('media_down', null, 'critical', Math.round(age), A.mediaDown.timeoutSec,
          `Media service ${status}: no fresh metrics for ${Math.round(age)} s${st.lastError ? ` (${st.lastError})` : ''}`);
      }
    }
    if (A.tlsCert.enabled && st.cert && num(st.cert.validToMs) !== null) {
      observed.add('tls_cert');
      const days = (st.cert.validToMs - now) / 86400000;
      if (days < A.tlsCert.days) {
        add('tls_cert', null, days < A.tlsCert.criticalDays ? 'critical' : 'warning', Math.floor(days), A.tlsCert.days,
          `Media TLS certificate expires in ${Math.floor(days)} days (${st.cert.validTo})`);
      }
    }
    if (status !== 'online' || !st.metrics) return { observed, conds };
    if (A.mediaStorage.enabled) {
      const ok = mp.storageOk(st);
      if (ok !== null) {
        observed.add('media_storage');
        const s = st.metrics.storage || {};
        if (!ok) add('media_storage', null, 'critical', 0, 1, `Media storage (${s.type || 'unknown'}) not OK${num(s.errors) ? ` – ${s.errors} errors` : ''}`);
      }
    }
    const fpm = st.rates ? num(st.rates.failedPerMin) : null;
    if (A.mediaFailedUploads.enabled && fpm !== null) {
      observed.add('media_failed_uploads');
      if (fpm > A.mediaFailedUploads.perMin) {
        add('media_failed_uploads', null, 'warning', fpm, A.mediaFailedUploads.perMin,
          `Failed uploads ${fmt(fpm)}/min > ${A.mediaFailedUploads.perMin}/min`, A.mediaFailedUploads.forSec);
      }
    }
    return { observed, conds };
  }

  evaluateAll(now = Date.now()) {
    let changed = false;
    const targets = [...this.poller.states.values()].map((st) => [st, () => this.conditions(st, now)]);
    if (this.mediaPoller) for (const st of this.mediaPoller.states.values()) targets.push([st, () => this.mediaConditions(st, now)]);
    for (const [st, evaluate] of targets) {
      const { observed, conds } = evaluate();
      const trueKeys = new Set();
      for (const c of conds) {
        trueKeys.add(c.key);
        this.clearing.delete(c.key);
        const existing = this.active.get(c.key);
        if (existing) {
          Object.assign(existing, { value: c.value, threshold: c.threshold, message: c.message, severity: c.severity, lastSeenMs: now });
          continue;
        }
        if (!this.pending.has(c.key)) this.pending.set(c.key, now);
        if (now - this.pending.get(c.key) < c.forSec * 1000) continue;
        this.fire(c, now); changed = true;
      }
      // Clear conditions only for rules that were actually evaluated this round.
      for (const key of [...this.pending.keys()]) {
        const [sid, rule] = key.split('|');
        if (sid === st.id && observed.has(rule) && !trueKeys.has(key)) this.pending.delete(key);
      }
      for (const [key, al] of [...this.active]) {
        if (al.serverId !== st.id || !observed.has(al.rule) || trueKeys.has(key)) continue;
        if (!this.clearing.has(key)) this.clearing.set(key, now);
        if (now - this.clearing.get(key) >= this.a.clearAfterSec * 1000) { this.resolve(al, now); changed = true; }
      }
    }
    if (changed) this.emit('change');
  }

  fire(c, now) {
    const suppressMs = this.a.suppressRepeatMinutes * 60000;
    const idx = this.resolved.findIndex((r) => r.key === c.key && now - r.resolvedMs < suppressMs);
    if (idx >= 0) {
      const al = this.resolved.splice(idx, 1)[0];
      Object.assign(al, { state: 'active', resolvedMs: null, lastFiredMs: now, lastSeenMs: now, count: al.count + 1,
        value: c.value, threshold: c.threshold, message: c.message, severity: c.severity });
      this.active.set(c.key, al);
      this.persist('reopened', al); // suppressed: no new notification
      return;
    }
    const al = { id: crypto.randomBytes(6).toString('hex'), key: c.key, serverId: c.serverId, source: c.source, rule: c.rule, subject: c.subject,
      severity: c.severity, message: c.message, value: c.value, threshold: c.threshold, state: 'active',
      firstFiredMs: now, lastFiredMs: now, lastSeenMs: now, resolvedMs: null, count: 1 };
    this.active.set(c.key, al);
    this.log.warn(`ALERT ${al.severity} ${al.serverId} ${al.rule}${al.subject ? `[${al.subject}]` : ''}: ${al.message}`);
    this.persist('fired', al);
    this.notify('fired', al);
  }

  resolve(al, now) {
    this.active.delete(al.key); this.clearing.delete(al.key); this.pending.delete(al.key);
    al.state = 'resolved'; al.resolvedMs = now;
    this.resolved.unshift(al);
    if (this.resolved.length > this.a.resolvedRetention) this.resolved.length = this.a.resolvedRetention;
    this.log.info(`RESOLVED ${al.serverId} ${al.rule}${al.subject ? `[${al.subject}]` : ''}`);
    this.persist('resolved', al);
    this.notify('resolved', al);
  }

  persist(event, al) {
    if (!this.a.logFile) return;
    fs.appendFile(this.a.logFile, JSON.stringify({ ts: new Date().toISOString(), event, alert: al }) + '\n', () => {});
  }

  notify(event, al) {
    const wh = this.cfg.webhook;
    if (!wh || !wh.url) return;
    let url;
    try { url = new URL(wh.url); } catch { this.log.warn('webhook url invalid'); return; }
    const body = Buffer.from(JSON.stringify({ source: 'virtualcity-monitor', event, alert: al }));
    const mod = url.protocol === 'https:' ? https : http;
    const req = mod.request(url, { method: 'POST', timeout: wh.timeoutMs,
      headers: { 'Content-Type': 'application/json', 'Content-Length': body.length, ...(wh.headers || {}) } }, (res) => {
      res.resume();
      if (res.statusCode >= 300) this.log.warn(`webhook HTTP ${res.statusCode}`);
    });
    req.on('timeout', () => req.destroy(new Error('timeout')));
    req.on('error', (e) => this.log.warn(`webhook failed: ${e.message}`));
    req.end(body);
  }

  list() {
    const sev = { critical: 0, warning: 1 };
    const active = [...this.active.values()].sort((x, y) => (sev[x.severity] - sev[y.severity]) || (y.firstFiredMs - x.firstFiredMs));
    return { active, resolved: this.resolved.slice(0, 200), generatedMs: Date.now() };
  }

  countsByServer() {
    const out = {};
    for (const al of this.active.values()) {
      const o = out[al.serverId] || (out[al.serverId] = { critical: 0, warning: 0 });
      o[al.severity] = (o[al.severity] || 0) + 1;
    }
    return out;
  }
}

module.exports = { AlertEngine };
