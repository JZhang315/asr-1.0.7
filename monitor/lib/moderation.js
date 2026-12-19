'use strict';
// Photo moderation support (PROTOCOL.md §5.9, §7.4b, §7.5 photoModerate, §8).
//
// The browser never sees signed media URLs. The monitor keeps the signed thumbUrl/imageUrl from the
// game server's moderation list in a bounded cache keyed by (serverId, photoId) and the browser asks
// for /api/servers/<id>/photos/<photoId>/<thumb|display>. Before anything is fetched the URL must:
//   - have an origin that is a configured media service baseUrl (or one of its signedUrlOrigins aliases),
//   - have exactly the path /v1/photos/<photoId>/<variant> for the requested photo and variant,
//   - carry only simple query parameters.
// It is then rewritten onto the media service's baseUrl and fetched with that service's CA.

const QUEUES = ['moderation', 'pending', 'reported', 'approved', 'rejected', 'all'];
const DECISIONS = ['approve', 'reject', 'delete'];
const VARIANTS = { thumb: 'thumbUrl', display: 'imageUrl' };
const DEFAULT_TTL_MS = 10 * 60000;

const PHOTO_FIELDS = ['photoId', 'userId', 'nickname', 'title', 'category', 'status', 'exhibited', 'reviewed', 'reportCount',
  'width', 'height', 'bytes', 'ts', 'moderatedBy', 'rejectReason'];

function parsePhotoId(v) {
  if (typeof v === 'number') return Number.isSafeInteger(v) && v > 0 ? v : null;
  if (typeof v !== 'string' || !/^[1-9][0-9]{0,15}$/.test(v)) return null;
  const n = Number(v);
  return Number.isSafeInteger(n) ? n : null;
}

function expiryOf(url, fetchedMs) {
  try {
    const exp = Number(new URL(url).searchParams.get('exp'));
    if (Number.isFinite(exp) && exp > 0) return exp * 1000;
  } catch { /* ignore */ }
  return fetchedMs + DEFAULT_TTL_MS;
}

class PhotoUrlCache {
  constructor(max = 20000) { this.max = max; this.map = new Map(); }
  key(serverId, photoId) { return `${serverId}|${photoId}`; }
  set(serverId, photo, now = Date.now()) {
    const k = this.key(serverId, photo.photoId);
    const e = {
      thumbUrl: typeof photo.thumbUrl === 'string' ? photo.thumbUrl : null,
      imageUrl: typeof photo.imageUrl === 'string' ? photo.imageUrl : null,
      fetchedMs: now
    };
    e.thumbExpMs = e.thumbUrl ? expiryOf(e.thumbUrl, now) : 0;
    e.imageExpMs = e.imageUrl ? expiryOf(e.imageUrl, now) : 0;
    this.map.delete(k);
    this.map.set(k, e);
    while (this.map.size > this.max) this.map.delete(this.map.keys().next().value);
  }
  /** Fresh (not expired, 5 s safety margin) signed URL or null. */
  get(serverId, photoId, variant, now = Date.now()) {
    const e = this.map.get(this.key(serverId, photoId));
    if (!e) return null;
    const url = variant === 'thumb' ? e.thumbUrl : e.imageUrl;
    const exp = variant === 'thumb' ? e.thumbExpMs : e.imageExpMs;
    return url && now < exp - 5000 ? url : null;
  }
  drop(serverId, photoId) { this.map.delete(this.key(serverId, photoId)); }
}

/** Strip signed URLs (and any unknown fields) before a photo goes to the browser. */
function sanitizePhoto(p) {
  const out = {};
  for (const f of PHOTO_FIELDS) if (p[f] !== undefined) out[f] = p[f];
  out.reports = Array.isArray(p.reports) ? p.reports.slice(0, 50).map((r) => ({
    reporterId: r && r.reporterId, reason: r && typeof r.reason === 'string' ? r.reason.slice(0, 300) : null, ts: r && r.ts
  })) : [];
  out.hasThumb = typeof p.thumbUrl === 'string' && p.thumbUrl.length > 0;
  out.hasImage = typeof p.imageUrl === 'string' && p.imageUrl.length > 0;
  return out;
}

/**
 * Validate a signed media URL for (photoId, variant) and map it onto a configured media service.
 * @returns {ok:true, mediaState, url} | {ok:false, error}
 */
function resolveSignedUrl(signedUrl, photoId, variant, mediaPoller) {
  let u;
  try { u = new URL(signedUrl); } catch { return { ok: false, error: 'invalid signed URL' }; }
  if (u.protocol !== 'https:' || u.username || u.password) return { ok: false, error: 'signed URL must be plain https' };
  const st = mediaPoller && mediaPoller.forOrigin(u.origin);
  if (!st) return { ok: false, error: `media origin ${u.origin} is not a configured media service` };
  if (u.pathname !== `/v1/photos/${photoId}/${variant}`) return { ok: false, error: 'signed URL path does not match the requested photo' };
  for (const [k, v] of u.searchParams) {
    if (!/^[A-Za-z0-9_]{1,32}$/.test(k) || !/^[A-Za-z0-9_.~-]{0,256}$/.test(v)) return { ok: false, error: 'unexpected query in signed URL' };
  }
  return { ok: true, mediaState: st, url: `${st.media.origin}${u.pathname}${u.search}` };
}

/** @returns {ok:true, params, destructive} | {ok:false, error} */
function validateModeration(body, photoId) {
  if (!body || typeof body !== 'object' || Array.isArray(body)) return { ok: false, error: 'JSON object body required' };
  const decision = body.decision;
  if (!DECISIONS.includes(decision)) return { ok: false, error: `decision must be one of ${DECISIONS.join(', ')}` };
  let reason = body.reason;
  if (reason !== undefined && reason !== null) {
    if (typeof reason !== 'string') return { ok: false, error: 'reason must be a string' };
    reason = reason.trim();
    if (reason.length > 300) return { ok: false, error: 'reason too long (max 300)' };
    if (/[\u0000-\u001f\u007f]/.test(reason)) return { ok: false, error: 'reason contains control characters' };
  }
  if (decision === 'reject' && !reason) return { ok: false, error: 'a reason is required to reject a photo' };
  const params = { photoId, decision };
  if (reason) params.reason = reason;
  return { ok: true, params, destructive: decision === 'delete' };
}

module.exports = { QUEUES, DECISIONS, VARIANTS, PhotoUrlCache, sanitizePhoto, resolveSignedUrl, validateModeration, parsePhotoId };
