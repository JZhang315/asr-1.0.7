'use strict';
// Bounded per-server history: an in-memory ring buffer of compact samples, optionally
// mirrored to data/history-<serverId>.jsonl with time-based retention.

const fs = require('fs');
const path = require('path');

class RingBuffer {
  constructor(capacity) { this.cap = Math.max(1, capacity | 0); this.buf = new Array(this.cap); this.start = 0; this.len = 0; }
  push(v) {
    if (this.len < this.cap) { this.buf[(this.start + this.len) % this.cap] = v; this.len++; }
    else { this.buf[this.start] = v; this.start = (this.start + 1) % this.cap; }
  }
  toArray() { const out = new Array(this.len); for (let i = 0; i < this.len; i++) out[i] = this.buf[(this.start + i) % this.cap]; return out; }
  last() { return this.len ? this.buf[(this.start + this.len - 1) % this.cap] : null; }
  since(t) { return this.toArray().filter((s) => s.t >= t); }
}

const r1 = (v) => (typeof v === 'number' && Number.isFinite(v) ? Math.round(v * 10) / 10 : null);
const num = (v) => (typeof v === 'number' && Number.isFinite(v) ? v : null);

/** Reduce a full telemetry document into a compact chart sample. Missing values stay null. */
function compactSample(t, tel) {
  const h = tel.host || {}, s = tel.service || {}, n = tel.network || {}, rtt = n.rttMs || {};
  const cities = {};
  for (const c of Array.isArray(tel.cities) ? tel.cities : []) if (c && c.id) cities[c.id] = num(c.users);
  return {
    t,
    cpu: r1(h.cpu && h.cpu.usagePercent),
    mem: r1(h.memory && h.memory.usagePercent),
    conn: num(s.connections), maxConn: num(s.maxConnections), sess: num(s.authenticatedSessions),
    p50: r1(rtt.p50), p95: r1(rtt.p95), p99: r1(rtt.p99),
    rx: num(n.rxBytesPerSec), tx: num(n.txBytesPerSec),
    tickMs: num(s.tick && s.tick.avgMs), tickMax: num(s.tick && s.tick.maxMs), tickHz: num(s.tick && s.tick.actualHz),
    dpm: num(s.disconnectsPerMin), epm: num(s.errors && s.errors.perMin),
    cities
  };
}

class HistoryStore {
  constructor({ pollIntervalMs, historyMinutes, persist, dir, retentionHours }, log) {
    this.capacity = Math.ceil((historyMinutes * 60000) / pollIntervalMs) + 32;
    this.windowMs = historyMinutes * 60000;
    this.persist = !!persist; this.dir = dir; this.retentionMs = (retentionHours || 24) * 3600000;
    this.log = log;
    this.rings = new Map();
    if (this.persist) {
      fs.mkdirSync(dir, { recursive: true });
      this.compactTimer = setInterval(() => this.compactAll(), 3600000); this.compactTimer.unref();
    }
  }

  file(id) { return path.join(this.dir, `history-${id}.jsonl`); }

  ring(id) {
    let r = this.rings.get(id);
    if (!r) { r = new RingBuffer(this.capacity); this.rings.set(id, r); this.load(id, r); }
    return r;
  }

  load(id, ring) {
    if (!this.persist) return;
    this.compact(id);
    let text;
    try { text = fs.readFileSync(this.file(id), 'utf8'); } catch { return; }
    const cutoff = Date.now() - this.windowMs;
    for (const line of text.split('\n')) {
      if (!line) continue;
      try { const s = JSON.parse(line); if (s.t >= cutoff) ring.push(s); } catch { /* ignore */ }
    }
    // Marker so the restart period is shown as a gap rather than interpolated.
    if (ring.len) ring.push({ t: Date.now() - 1, gap: 1 });
  }

  add(id, sample) {
    this.ring(id).push(sample);
    if (this.persist) {
      fs.appendFile(this.file(id), JSON.stringify(sample) + '\n', (e) => { if (e) this.log.warn(`history write failed: ${e.message}`); });
    }
  }

  get(id, minutes) { return this.ring(id).since(Date.now() - Math.min(minutes * 60000, this.windowMs)); }

  compact(id) {
    const f = this.file(id);
    let text;
    try { text = fs.readFileSync(f, 'utf8'); } catch { return; }
    const cutoff = Date.now() - this.retentionMs;
    const keep = text.split('\n').filter((l) => { if (!l) return false; try { return JSON.parse(l).t >= cutoff; } catch { return false; } });
    fs.writeFileSync(f + '.tmp', keep.length ? keep.join('\n') + '\n' : '');
    fs.renameSync(f + '.tmp', f);
  }

  compactAll() { for (const id of this.rings.keys()) { try { this.compact(id); } catch (e) { this.log.warn(`history compact: ${e.message}`); } } }
}

module.exports = { RingBuffer, HistoryStore, compactSample };
