'use strict';
// HTTP request handling: security headers, static files, auth, JSON API, SSE, admin proxy.

const fs = require('fs');
const path = require('path');
const { hasRole, safeEqual } = require('./auth');
const { ACTIONS, validateAction } = require('./admin-actions');
const { QUEUES, VARIANTS, PhotoUrlCache, sanitizePhoto, resolveSignedUrl, validateModeration, parsePhotoId } = require('./moderation');
const { historyKey: mediaHistoryKey } = require('./media-poller');

const PUBLIC_DIR = path.resolve(__dirname, '..', 'public');
const STATIC = {
  '/': ['index.html', 'text/html; charset=utf-8'],
  '/index.html': ['index.html', 'text/html; charset=utf-8'],
  '/app.js': ['app.js', 'text/javascript; charset=utf-8'],
  '/chart.js': ['chart.js', 'text/javascript; charset=utf-8'],
  '/util.js': ['util.js', 'text/javascript; charset=utf-8'],
  '/style.css': ['style.css', 'text/css; charset=utf-8'],
  '/favicon.svg': ['favicon.svg', 'image/svg+xml']
};

const CSP = [
  "default-src 'none'", "script-src 'self'", "style-src 'self'", "img-src 'self' data:", "connect-src 'self'",
  "font-src 'self'", "base-uri 'none'", "form-action 'self'", "frame-ancestors 'none'", "object-src 'none'"
].join('; ');

const COOKIE_SECURE = '__Host-vcmon_sid';
const COOKIE_PLAIN = 'vcmon_sid';

function createApp(ctx) {
  const { cfg, auth, poller, mediaPoller, alerts, history, audit, log, secure } = ctx;
  const photoUrls = new PhotoUrlCache(cfg.moderation.urlCacheMax);
  const refreshing = new Map(); // serverId|photoId -> Promise (dedupe signed-URL refreshes)
  const cookieName = secure ? COOKIE_SECURE : COOKIE_PLAIN;
  const sseClients = new Set();

  // ---------- helpers ----------
  function baseHeaders(res) {
    res.setHeader('Content-Security-Policy', CSP);
    res.setHeader('X-Frame-Options', 'DENY');
    res.setHeader('X-Content-Type-Options', 'nosniff');
    res.setHeader('Referrer-Policy', 'no-referrer');
    res.setHeader('Cross-Origin-Opener-Policy', 'same-origin');
    res.setHeader('Cross-Origin-Resource-Policy', 'same-origin');
    res.setHeader('Permissions-Policy', 'camera=(), microphone=(), geolocation=(), payment=()');
    if (secure) res.setHeader('Strict-Transport-Security', 'max-age=31536000; includeSubDomains');
  }

  function sendJson(res, status, obj, extra = {}) {
    const body = Buffer.from(JSON.stringify(obj));
    res.writeHead(status, { 'Content-Type': 'application/json; charset=utf-8', 'Cache-Control': 'no-store', 'Content-Length': body.length, ...extra });
    res.end(body);
  }

  function parseCookies(req) {
    const out = {};
    for (const part of String(req.headers.cookie || '').split(';')) {
      const i = part.indexOf('=');
      if (i > 0) out[part.slice(0, i).trim()] = part.slice(i + 1).trim();
    }
    return out;
  }

  function sessionCookie(value, maxAgeSec) {
    return `${cookieName}=${value}; Path=/; HttpOnly; SameSite=Strict${secure ? '; Secure' : ''}${maxAgeSec !== undefined ? `; Max-Age=${maxAgeSec}` : ''}`;
  }

  function clientIp(req) { return req.socket.remoteAddress || 'unknown'; }

  function readJson(req, limit = 64 * 1024) {
    return new Promise((resolve, reject) => {
      const ct = String(req.headers['content-type'] || '');
      if (!ct.toLowerCase().startsWith('application/json')) { const e = new Error('Content-Type must be application/json'); e.status = 415; return reject(e); }
      const chunks = []; let size = 0;
      req.on('data', (c) => {
        size += c.length;
        if (size > limit) { const e = new Error('request body too large'); e.status = 413; reject(e); req.destroy(); return; }
        chunks.push(c);
      });
      req.on('end', () => {
        try { resolve(chunks.length ? JSON.parse(Buffer.concat(chunks).toString('utf8')) : {}); }
        catch { const e = new Error('invalid JSON'); e.status = 400; reject(e); }
      });
      req.on('error', reject);
    });
  }

  /** Same-origin check for state-changing requests (defence in depth on top of SameSite=Strict + CSRF token). */
  function originOk(req) {
    const origin = req.headers.origin;
    if (!origin) return true; // non-browser clients; CSRF token still required
    try { return new URL(origin).host === req.headers.host; } catch { return false; }
  }

  function getSession(req, touch = true) {
    const sid = parseCookies(req)[cookieName];
    return auth.sessions.get(sid, { touch });
  }

  function serverOr404(res, id) {
    const st = poller.get(id);
    if (!st) sendJson(res, 404, { error: 'unknown server' });
    return st;
  }

  function stateSnapshot() {
    const counts = alerts.countsByServer();
    return { serverTimeMs: Date.now(), pollIntervalMs: cfg.pollIntervalMs,
      servers: poller.summaries().map((s) => ({ ...s, alerts: counts[s.id] || { critical: 0, warning: 0 } })),
      media: mediaPoller.summaries().map((m) => ({ ...m, alerts: counts[m.id] || { critical: 0, warning: 0 } })) };
  }

  // ---------- SSE ----------
  function sseSend(client, event, data) {
    if (!auth.sessions.get(client.sid, { touch: false })) {
      client.res.write('event: logout\ndata: {}\n\n'); client.res.end(); sseClients.delete(client); return;
    }
    client.res.write(`event: ${event}\ndata: ${JSON.stringify(data)}\n\n`);
  }
  function broadcast(event, dataFn) {
    if (!sseClients.size) return;
    const data = dataFn();
    for (const c of [...sseClients]) { try { sseSend(c, event, data); } catch { sseClients.delete(c); } }
  }
  let pending = null;
  const scheduleState = () => { if (!pending) pending = setTimeout(() => { pending = null; broadcast('state', stateSnapshot); }, 150); };
  poller.on('polled', scheduleState);
  mediaPoller.on('polled', scheduleState);
  let lastSig = '';
  poller.on('tick', () => {
    const sig = poller.summaries().map((s) => s.id + s.status).join() + mediaPoller.summaries().map((s) => s.id + s.status).join();
    if (sig !== lastSig) { lastSig = sig; scheduleState(); }
  });
  alerts.on('change', () => { broadcast('alerts', () => alerts.list()); scheduleState(); });
  const keepAlive = setInterval(() => {
    for (const c of [...sseClients]) {
      if (!auth.sessions.get(c.sid, { touch: false })) { sseSend(c, 'logout', {}); continue; }
      c.res.write(': keep-alive\n\n');
    }
  }, 15000);
  keepAlive.unref();

  function handleStream(req, res, session) {
    const mine = [...sseClients].filter((c) => c.sid === session.id);
    if (mine.length >= 4) mine[0].res.end(); // cap per session (e.g. many open tabs)
    res.writeHead(200, { 'Content-Type': 'text/event-stream; charset=utf-8', 'Cache-Control': 'no-store', Connection: 'keep-alive', 'X-Accel-Buffering': 'no' });
    res.write('retry: 3000\n\n');
    const client = { res, sid: session.id };
    sseClients.add(client);
    sseSend(client, 'state', stateSnapshot());
    sseSend(client, 'alerts', alerts.list());
    req.on('close', () => sseClients.delete(client));
  }

  // ---------- routes ----------
  // [method, pattern, minRole|null (public), csrf?, handler]
  const routes = [];
  const route = (method, pattern, minRole, handler) => routes.push({ method, pattern, minRole, handler });

  route('POST', /^\/api\/login$/, null, async (req, res) => {
    // CSRF for login: custom header (not settable cross-origin without CORS preflight) + same Origin.
    if (req.headers['x-requested-with'] !== 'XMLHttpRequest') return sendJson(res, 403, { error: 'missing X-Requested-With header' });
    const body = await readJson(req, 4096);
    const ip = clientIp(req);
    const r = await auth.login({ username: body.username, password: body.password, totp: body.totp }, ip);
    if (!r.ok) {
      if (r.error !== 'totp_required') audit.record({ kind: 'login_failed', user: String(body.username || '').slice(0, 64), ip, reason: r.error });
      return sendJson(res, r.status, { error: r.error, mfaRequired: !!r.mfaRequired, retryAfterSec: r.retryAfterSec },
        r.retryAfterSec ? { 'Retry-After': String(r.retryAfterSec) } : {});
    }
    // Rotate: drop any previous session presented by this browser.
    const old = parseCookies(req)[cookieName]; if (old) auth.sessions.destroy(old);
    audit.record({ kind: 'login', user: r.session.username, role: r.session.role, ip });
    sendJson(res, 200, { username: r.session.username, role: r.session.role, csrfToken: r.session.csrf },
      { 'Set-Cookie': sessionCookie(r.session.id) });
  });

  route('POST', /^\/api\/logout$/, 'viewer', async (req, res, s) => {
    auth.sessions.destroy(s.id);
    audit.record({ kind: 'logout', user: s.username, ip: clientIp(req) });
    sendJson(res, 200, { ok: true }, { 'Set-Cookie': sessionCookie('', 0) });
  });

  route('GET', /^\/api\/me$/, 'viewer', async (req, res, s) => sendJson(res, 200, {
    username: s.username, role: s.role, csrfToken: s.csrf, pollIntervalMs: cfg.pollIntervalMs,
    historyMinutes: cfg.historyMinutes, sessionIdleMinutes: cfg.sessionIdleMinutes, serverTimeMs: Date.now(),
    thresholds: {
      cpuPercent: cfg.alerts.cpu.percent, ramPercent: cfg.alerts.ram.percent, diskPercent: cfg.alerts.disk.percent,
      rttP95Ms: cfg.alerts.rttP95.ms, cityCapacityPercent: cfg.alerts.cityCapacity.percent,
      moderationQueue: cfg.alerts.moderationQueue.count, mediaFailedUploadsPerMin: cfg.alerts.mediaFailedUploads.perMin
    },
    actions: Object.fromEntries(Object.entries(ACTIONS).map(([k, v]) => [k, v.label]))
  }));

  route('GET', /^\/api\/stream$/, 'viewer', async (req, res, s) => handleStream(req, res, s));

  route('GET', /^\/api\/servers$/, 'viewer', async (req, res) => sendJson(res, 200, stateSnapshot()));

  route('GET', /^\/api\/servers\/([^/]+)$/, 'viewer', async (req, res, s, m) => {
    const st = serverOr404(res, m[1]); if (!st) return;
    const counts = alerts.countsByServer();
    sendJson(res, 200, { summary: { ...poller.summary(st), alerts: counts[st.id] || { critical: 0, warning: 0 } },
      telemetry: st.telemetry, cert: st.cert, serverTimeMs: Date.now() });
  });

  route('GET', /^\/api\/servers\/([^/]+)\/history$/, 'viewer', async (req, res, s, m, url) => {
    const st = serverOr404(res, m[1]); if (!st) return;
    const minutes = Math.min(Math.max(Number(url.searchParams.get('minutes')) || cfg.historyMinutes, 1), cfg.historyMinutes);
    sendJson(res, 200, { serverId: st.id, minutes, pollIntervalMs: cfg.pollIntervalMs, samples: history.get(st.id, minutes) });
  });

  route('GET', /^\/api\/alerts$/, 'viewer', async (req, res) => sendJson(res, 200, alerts.list()));

  // ----- media services (viewer) -----
  function mediaOr404(res, id) {
    const st = mediaPoller.get(id);
    if (!st) sendJson(res, 404, { error: 'unknown media service' });
    return st;
  }

  route('GET', /^\/api\/media$/, 'viewer', async (req, res) => sendJson(res, 200, { media: stateSnapshot().media }));

  route('GET', /^\/api\/media\/([^/]+)$/, 'viewer', async (req, res, s, m) => {
    const st = mediaOr404(res, m[1]); if (!st) return;
    const counts = alerts.countsByServer();
    sendJson(res, 200, { summary: { ...mediaPoller.summary(st), alerts: counts[st.id] || { critical: 0, warning: 0 } },
      metrics: st.metrics, health: st.health, serverTimeMs: Date.now() });
  });

  route('GET', /^\/api\/media\/([^/]+)\/history$/, 'viewer', async (req, res, s, m, url) => {
    const st = mediaOr404(res, m[1]); if (!st) return;
    const minutes = Math.min(Math.max(Number(url.searchParams.get('minutes')) || cfg.historyMinutes, 1), cfg.historyMinutes);
    sendJson(res, 200, { mediaId: st.id, minutes, pollIntervalMs: cfg.pollIntervalMs, samples: history.get(mediaHistoryKey(st.id), minutes) });
  });

  // ----- photo moderation (moderator or admin) -----
  route('GET', /^\/api\/servers\/([^/]+)\/photos$/, 'moderator', async (req, res, s, m, url) => {
    const st = serverOr404(res, m[1]); if (!st) return;
    const queue = url.searchParams.get('queue') || 'moderation';
    if (!QUEUES.includes(queue)) return sendJson(res, 400, { error: `queue must be one of ${QUEUES.join(', ')}` });
    const limit = Math.min(Math.max(Number(url.searchParams.get('limit')) || 50, 1), 100);
    const beforeRaw = url.searchParams.get('before');
    const before = beforeRaw ? parsePhotoId(beforeRaw) : null;
    if (beforeRaw && !before) return sendJson(res, 400, { error: 'before must be a positive photo id' });
    let r;
    try {
      r = await st.client.getJson(`/api/v1/photos?queue=${queue}&limit=${limit}${before ? `&before=${before}` : ''}`, { token: st.server.readToken, timeoutMs: 8000 });
    } catch (e) { return sendJson(res, 502, { error: `game server: ${e.message}` }); }
    const j = r.json || {};
    const list = Array.isArray(j.photos) ? j.photos.filter((p) => p && parsePhotoId(p.photoId)) : [];
    const now = Date.now();
    for (const p of list) photoUrls.set(st.id, p, now);
    const photos = list.map(sanitizePhoto);
    sendJson(res, 200, { serverId: st.id, queue, limit, before, photos, counts: j.counts || null,
      nextBefore: photos.length >= limit ? photos[photos.length - 1].photoId : null, mediaConfigured: mediaPoller.states.size > 0 });
  });

  /** Re-read one photo's signed URLs from the game server (cache miss or expired URL). */
  async function refreshPhotoUrls(st, photoId) {
    const k = `${st.id}|${photoId}`;
    if (refreshing.has(k)) return refreshing.get(k);
    const p = (async () => {
      const r = await st.client.getJson(`/api/v1/photos?queue=all&limit=10&before=${photoId + 1}`, { token: st.server.readToken, timeoutMs: 8000 });
      const ph = ((r.json && r.json.photos) || []).find((x) => x && Number(x.photoId) === photoId);
      if (ph) photoUrls.set(st.id, ph); else photoUrls.drop(st.id, photoId);
      return !!ph;
    })().finally(() => refreshing.delete(k));
    refreshing.set(k, p);
    return p;
  }

  route('GET', /^\/api\/servers\/([^/]+)\/photos\/([0-9]{1,16})\/(thumb|display)$/, 'moderator', async (req, res, s, m) => {
    const st = serverOr404(res, m[1]); if (!st) return;
    const photoId = parsePhotoId(m[2]);
    if (!photoId) return sendJson(res, 400, { error: 'bad photo id' });
    const variant = m[3];
    const fetchOnce = async () => {
      const signed = photoUrls.get(st.id, photoId, variant);
      if (!signed) return { miss: true };
      const v = resolveSignedUrl(signed, photoId, variant, mediaPoller);
      if (!v.ok) return { rejected: v.error };
      const r = await v.mediaState.client.getBinary(v.url, { maxBytes: cfg.moderation.imageMaxBytes, timeoutMs: cfg.moderation.imageTimeoutMs });
      return { r };
    };
    let out;
    try {
      out = await fetchOnce();
      // Unknown / expired signed URL, or the media service refused the signature: refresh once from the game server.
      if (out.miss || (out.r && (out.r.status === 401 || out.r.status === 403))) {
        photoUrls.drop(st.id, photoId);
        const found = await refreshPhotoUrls(st, photoId);
        if (!found) return sendJson(res, 404, { error: 'photo not found on game server' });
        out = await fetchOnce();
        if (out.miss) return sendJson(res, 404, { error: 'no image available for this photo' });
      }
    } catch (e) {
      const status = e.kind === 'too_large' ? 502 : e.kind === 'timeout' ? 504 : 502;
      log.warn(`photo proxy ${st.id}/${photoId}/${variant}: ${e.message}`);
      return sendJson(res, status, { error: `media service: ${e.message}` });
    }
    if (out.rejected) {
      log.warn(`photo proxy ${st.id}/${photoId}/${variant}: refused signed URL: ${out.rejected}`);
      audit.record({ kind: 'proxy_refused', user: s.username, ip: clientIp(req), serverId: st.id, photoId, variant, reason: out.rejected });
      return sendJson(res, 502, { error: `refused: ${out.rejected}` });
    }
    const r = out.r;
    if (r.status !== 200) return sendJson(res, r.status === 404 ? 404 : 502, { error: `media service: HTTP ${r.status}` });
    if (!/^image\/jpeg(\s*;|$)/i.test(r.contentType)) return sendJson(res, 502, { error: 'media service returned a non-JPEG response' });
    if (!(r.body.length >= 4 && r.body[0] === 0xff && r.body[1] === 0xd8)) return sendJson(res, 502, { error: 'media service returned an invalid JPEG' });
    res.writeHead(200, { 'Content-Type': 'image/jpeg', 'Content-Length': r.body.length, 'Cache-Control': 'private, max-age=60',
      'Content-Disposition': 'inline' });
    res.end(r.body);
  });

  route('POST', /^\/api\/servers\/([^/]+)\/photos\/([0-9]{1,16})\/moderate$/, 'moderator', async (req, res, s, m) => {
    const st = serverOr404(res, m[1]); if (!st) return;
    const photoId = parsePhotoId(m[2]);
    if (!photoId) return sendJson(res, 400, { ok: false, error: 'bad photo id' });
    const body = await readJson(req, 8192);
    const v = validateModeration(body, photoId);
    const base = { kind: 'admin_action', user: s.username, role: s.role, ip: clientIp(req), serverId: st.id, action: 'photoModerate' };
    if (!v.ok) { audit.record({ ...base, params: { photoId }, result: { ok: false, error: v.error, rejectedBy: 'monitor' } }); return sendJson(res, 400, { ok: false, error: v.error }); }
    if (v.destructive && String(body.confirm) !== String(photoId)) {
      audit.record({ ...base, params: v.params, result: { ok: false, error: 'confirmation missing', rejectedBy: 'monitor' } });
      return sendJson(res, 428, { ok: false, error: `delete: set "confirm" to the photo id ${photoId}`, confirmRequired: true });
    }
    if (!st.server.adminToken) {
      audit.record({ ...base, params: v.params, result: { ok: false, error: 'no adminToken configured', rejectedBy: 'monitor' } });
      return sendJson(res, 503, { ok: false, error: 'moderation not configured for this server (no adminToken)' });
    }
    let result;
    try {
      const r = await st.client.request('POST', '/api/v1/admin/photoModerate', {
        token: st.server.adminToken, body: v.params, headers: { 'X-Admin-User': s.username }, timeoutMs: 10000 });
      const j = r.json || {};
      result = { ok: r.status === 200 && j.ok !== false, httpStatus: r.status, error: j.error || (r.status !== 200 ? `HTTP ${r.status}` : undefined) };
    } catch (e) {
      result = { ok: false, error: `game server unreachable: ${e.message}`, errorKind: e.kind };
    }
    if (result.ok && v.params.decision === 'delete') photoUrls.drop(st.id, photoId);
    audit.record({ ...base, params: v.params, destructive: v.destructive, result });
    log.info(`moderation ${s.username} -> ${st.id} photo ${photoId} ${v.params.decision} => ${result.ok ? 'ok' : result.error}`);
    sendJson(res, result.ok ? 200 : (result.httpStatus === 404 ? 404 : 502), result);
  });

  // ----- admin-only -----
  route('GET', /^\/api\/servers\/([^/]+)\/sessions$/, 'admin', async (req, res, s, m, url) => {
    const st = serverOr404(res, m[1]); if (!st) return;
    const q = String(url.searchParams.get('q') || '').slice(0, 64);
    try {
      const r = await st.client.getJson(`/api/v1/sessions?q=${encodeURIComponent(q)}`, { token: st.server.readToken, timeoutMs: 8000 });
      sendJson(res, 200, r.json || { sessions: [] });
    } catch (e) { sendJson(res, 502, { error: `game server: ${e.message}` }); }
  });

  route('GET', /^\/api\/servers\/([^/]+)\/audit$/, 'admin', async (req, res, s, m, url) => {
    const st = serverOr404(res, m[1]); if (!st) return;
    const limit = Math.min(Math.max(Number(url.searchParams.get('limit')) || 100, 1), 1000);
    try {
      const r = await st.client.getJson(`/api/v1/audit?limit=${limit}`, { token: st.server.readToken, timeoutMs: 8000 });
      sendJson(res, 200, r.json || { entries: [] });
    } catch (e) { sendJson(res, 502, { error: `game server: ${e.message}` }); }
  });

  route('GET', /^\/api\/audit$/, 'admin', async (req, res, s, m, url) => {
    const limit = Math.min(Math.max(Number(url.searchParams.get('limit')) || 200, 1), 2000);
    const kind = url.searchParams.get('kind');
    sendJson(res, 200, { entries: audit.tail(limit, kind ? (e) => e.kind === kind : null) });
  });

  route('POST', /^\/api\/servers\/([^/]+)\/admin\/([a-z]+)$/, 'admin', async (req, res, s, m) => {
    const st = serverOr404(res, m[1]); if (!st) return;
    const action = m[2];
    const body = await readJson(req);
    const v = validateAction(action, body);
    const base = { kind: 'admin_action', user: s.username, ip: clientIp(req), serverId: st.id, action };
    if (!v.ok) { audit.record({ ...base, params: null, result: { ok: false, error: v.error, rejectedBy: 'monitor' } }); return sendJson(res, 400, { ok: false, error: v.error }); }
    if (v.destructive && body.confirm !== st.id) {
      audit.record({ ...base, params: v.params, result: { ok: false, error: 'confirmation missing', rejectedBy: 'monitor' } });
      return sendJson(res, 428, { ok: false, error: `destructive action: set "confirm" to the server id "${st.id}"`, confirmRequired: true });
    }
    if (!st.server.adminToken) {
      audit.record({ ...base, params: v.params, result: { ok: false, error: 'no adminToken configured', rejectedBy: 'monitor' } });
      return sendJson(res, 503, { ok: false, error: 'admin actions not configured for this server (no adminToken)' });
    }
    let result;
    try {
      const r = await st.client.request('POST', `/api/v1/admin/${action}`, {
        token: st.server.adminToken, body: v.params, headers: { 'X-Admin-User': s.username }, timeoutMs: 10000 });
      const j = r.json || {};
      result = { ok: r.status === 200 && j.ok !== false, httpStatus: r.status, error: j.error || (r.status !== 200 ? `HTTP ${r.status}` : undefined) };
    } catch (e) {
      result = { ok: false, error: `game server unreachable: ${e.message}`, errorKind: e.kind };
    }
    audit.record({ ...base, params: v.params, destructive: v.destructive, result });
    log.info(`admin ${s.username} -> ${st.id} ${action} ${JSON.stringify(v.params)} => ${result.ok ? 'ok' : result.error}`);
    sendJson(res, result.ok ? 200 : 502, result);
  });

  // ---------- dispatcher ----------
  return async function handler(req, res) {
    baseHeaders(res);
    let url;
    try { url = new URL(req.url, 'https://monitor.invalid'); } catch { return sendJson(res, 400, { error: 'bad url' }); }
    const p = url.pathname;
    try {
      if ((req.method === 'GET' || req.method === 'HEAD') && Object.prototype.hasOwnProperty.call(STATIC, p)) {
        const [file, type] = STATIC[p];
        const data = await fs.promises.readFile(path.join(PUBLIC_DIR, file));
        res.writeHead(200, { 'Content-Type': type, 'Cache-Control': 'no-cache', 'Content-Length': data.length });
        return res.end(req.method === 'HEAD' ? undefined : data);
      }
      if (!p.startsWith('/api/')) return sendJson(res, 404, { error: 'not found' });

      let methodMismatch = false;
      for (const r of routes) {
        const m = r.pattern.exec(p);
        if (!m) continue;
        if (r.method !== req.method) { methodMismatch = true; continue; }
        if (r.method !== 'GET' && !originOk(req)) return sendJson(res, 403, { error: 'cross-origin request rejected' });
        let session = null;
        if (r.minRole) {
          session = getSession(req, p !== '/api/stream');
          if (!session) return sendJson(res, 401, { error: 'authentication required' });
          if (!hasRole(session, r.minRole)) {
            if (r.method !== 'GET') audit.record({ kind: 'access_denied', user: session.username, role: session.role, ip: clientIp(req), path: p });
            return sendJson(res, 403, { error: 'forbidden: insufficient role' });
          }
          if (r.method !== 'GET' && !safeEqual(req.headers['x-csrf-token'], session.csrf)) {
            return sendJson(res, 403, { error: 'invalid or missing CSRF token' });
          }
        }
        return await r.handler(req, res, session, m, url);
      }
      return sendJson(res, methodMismatch ? 405 : 404, { error: methodMismatch ? 'method not allowed' : 'not found' });
    } catch (e) {
      if (e.status) return sendJson(res, e.status, { error: e.message });
      log.error(`request ${req.method} ${p} failed: ${e.stack || e}`);
      if (!res.headersSent) sendJson(res, 500, { error: 'internal error' }); else res.end();
    }
  };
}

module.exports = { createApp };
