'use strict';
// HTTPS client for the game server telemetry/admin API (PROTOCOL.md §7).
// TLS is always verified against the configured CA; hostname/IP is checked against the certificate SAN.

const https = require('https');
const fs = require('fs');

const MAX_BODY = 16 * 1024 * 1024;
const UNREACHABLE = new Set(['ECONNREFUSED', 'EHOSTUNREACH', 'ENETUNREACH', 'ENOTFOUND', 'EAI_AGAIN', 'ECONNRESET', 'EPIPE', 'EADDRNOTAVAIL']);

function classifyError(err) {
  if (err.kind) return err.kind;
  if (err.code === 'ETIMEDOUT_MONITOR') return 'timeout';
  if (UNREACHABLE.has(err.code)) return 'unreachable';
  if (/CERT|SELF_SIGNED|UNABLE_TO_VERIFY|ERR_TLS|DEPTH_ZERO|ALTNAME|SSL/i.test(String(err.code) + err.message)) return 'tls';
  return 'error';
}

class GameServerClient {
  constructor(server) {
    this.server = server;
    this.base = new URL(server.baseUrl);
    let ca;
    if (server.caFile) ca = fs.readFileSync(server.caFile);
    // Default (system) trust store is used when caFile is not configured.
    this.agent = new https.Agent({ ca, keepAlive: true, maxSockets: 4, minVersion: 'TLSv1.2', rejectUnauthorized: true });
  }

  /**
   * @returns Promise<{status, json, cert, latencyMs}>; rejects with err.kind in
   *   unreachable|timeout|tls|http|invalid|error
   */
  request(method, pathAndQuery, { token, body, headers = {}, timeoutMs = 5000 } = {}) {
    const started = process.hrtime.bigint();
    const payload = body === undefined ? null : Buffer.from(JSON.stringify(body));
    const url = new URL(pathAndQuery, this.base);
    return new Promise((resolve, reject) => {
      let done = false;
      const finish = (fn, v) => { if (!done) { done = true; clearTimeout(timer); fn(v); } };
      const req = https.request(url, {
        method, agent: this.agent,
        headers: {
          Accept: 'application/json',
          ...(token ? { Authorization: `Bearer ${token}` } : {}),
          ...(payload ? { 'Content-Type': 'application/json', 'Content-Length': payload.length } : {}),
          ...headers
        }
      }, (res) => {
        let cert = null;
        try {
          const pc = res.socket && res.socket.getPeerCertificate && res.socket.getPeerCertificate();
          if (pc && pc.valid_to) {
            cert = { subject: pc.subject && pc.subject.CN, issuer: pc.issuer && pc.issuer.CN, validFrom: pc.valid_from,
              validTo: pc.valid_to, validToMs: Date.parse(pc.valid_to), fingerprint256: pc.fingerprint256 };
          }
        } catch { /* ignore */ }
        const chunks = []; let size = 0;
        res.on('data', (c) => {
          size += c.length;
          if (size > MAX_BODY) { req.destroy(); const e = new Error('response too large'); e.kind = 'invalid'; finish(reject, e); return; }
          chunks.push(c);
        });
        res.on('error', (e) => finish(reject, e));
        res.on('end', () => {
          const latencyMs = Number(process.hrtime.bigint() - started) / 1e6;
          const text = Buffer.concat(chunks).toString('utf8');
          let json = null;
          try { json = text ? JSON.parse(text) : null; } catch {
            if (res.statusCode < 400) { const e = new Error('invalid JSON from game server'); e.kind = 'invalid'; e.status = res.statusCode; return finish(reject, e); }
          }
          finish(resolve, { status: res.statusCode, json, cert, latencyMs });
        });
      });
      const timer = setTimeout(() => {
        const e = new Error(`timeout after ${timeoutMs} ms`); e.code = 'ETIMEDOUT_MONITOR'; e.kind = 'timeout';
        finish(reject, e); req.destroy(e);
      }, timeoutMs);
      req.on('error', (e) => { e.kind = e.kind || classifyError(e); finish(reject, e); });
      if (payload) req.write(payload);
      req.end();
    });
  }

  async getJson(pathAndQuery, opts) {
    const r = await this.request('GET', pathAndQuery, opts);
    if (r.status !== 200) {
      const e = new Error(`HTTP ${r.status}${r.json && r.json.error ? `: ${r.json.error}` : ''}`);
      e.kind = 'http'; e.status = r.status; throw e;
    }
    return r;
  }

  /**
   * Binary GET of an absolute URL on THIS client's origin (used by the photo proxy). Redirects are
   * not followed. Resolves {status, contentType, body:Buffer, etag}; rejects with err.kind in
   * unreachable|timeout|tls|too_large|forbidden_origin|error.
   */
  getBinary(absUrl, { maxBytes = 4 * 1024 * 1024, timeoutMs = 8000, accept = 'image/jpeg' } = {}) {
    let url;
    try { url = new URL(absUrl); } catch { return Promise.reject(Object.assign(new Error('invalid URL'), { kind: 'forbidden_origin' })); }
    if (url.origin !== this.base.origin || url.username || url.password) {
      return Promise.reject(Object.assign(new Error('URL origin not allowed'), { kind: 'forbidden_origin' }));
    }
    return new Promise((resolve, reject) => {
      let done = false;
      const finish = (fn, v) => { if (!done) { done = true; clearTimeout(timer); fn(v); } };
      const req = https.request(url, { method: 'GET', agent: this.agent, headers: { Accept: accept } }, (res) => {
        const len = Number(res.headers['content-length']);
        if (Number.isFinite(len) && len > maxBytes) {
          req.destroy(); return finish(reject, Object.assign(new Error(`image larger than ${maxBytes} bytes`), { kind: 'too_large' }));
        }
        const chunks = []; let size = 0;
        res.on('data', (c) => {
          size += c.length;
          if (size > maxBytes) { req.destroy(); finish(reject, Object.assign(new Error(`image larger than ${maxBytes} bytes`), { kind: 'too_large' })); return; }
          chunks.push(c);
        });
        res.on('error', (e) => finish(reject, e));
        res.on('end', () => finish(resolve, { status: res.statusCode, contentType: String(res.headers['content-type'] || ''),
          etag: res.headers.etag || null, body: Buffer.concat(chunks) }));
      });
      const timer = setTimeout(() => {
        const e = new Error(`timeout after ${timeoutMs} ms`); e.kind = 'timeout'; finish(reject, e); req.destroy(e);
      }, timeoutMs);
      req.on('error', (e) => { e.kind = e.kind || classifyError(e); finish(reject, e); });
      req.end();
    });
  }

  close() { this.agent.destroy(); }
}

module.exports = { GameServerClient, classifyError };
