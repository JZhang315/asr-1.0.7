'use strict';
// Sessions (cookie-based, idle + absolute expiry), CSRF tokens, login throttling / lockout.

const crypto = require('crypto');
const { verifyPassword } = require('./passwords');
const { verifyTotp } = require('./totp');

// Linear hierarchy: each role can do everything the roles below it can.
//   viewer < moderator (photo moderation) < admin (admin console, audit log, sessions)
const ROLE_RANK = { viewer: 1, moderator: 2, admin: 3 };

class SessionStore {
  constructor({ idleMinutes = 30, maxHours = 12 } = {}) {
    this.idleMs = idleMinutes * 60000;
    this.maxMs = maxHours * 3600000;
    this.sessions = new Map();
    this.timer = setInterval(() => this.sweep(), 60000);
    this.timer.unref();
  }

  create(user, ip) {
    const id = crypto.randomBytes(32).toString('base64url');
    const now = Date.now();
    const s = { id, username: user.username, role: user.role, csrf: crypto.randomBytes(32).toString('base64url'),
      createdMs: now, lastSeenMs: now, ip };
    this.sessions.set(id, s);
    return s;
  }

  /** Look up a session; `touch` extends the idle timer (SSE pushes do not). */
  get(id, { touch = true } = {}) {
    if (!id || typeof id !== 'string') return null;
    const s = this.sessions.get(id);
    if (!s) return null;
    const now = Date.now();
    if (now - s.lastSeenMs > this.idleMs || now - s.createdMs > this.maxMs) { this.sessions.delete(id); return null; }
    if (touch) s.lastSeenMs = now;
    return s;
  }

  destroy(id) { this.sessions.delete(id); }

  destroyUser(username) { for (const [id, s] of this.sessions) if (s.username === username) this.sessions.delete(id); }

  sweep() { for (const id of [...this.sessions.keys()]) this.get(id, { touch: false }); }
}

class LoginThrottle {
  constructor({ maxFailuresPerIp = 10, ipWindowMinutes = 15, maxFailuresPerUser = 5, lockoutMinutes = 15 } = {}) {
    Object.assign(this, { maxFailuresPerIp, maxFailuresPerUser });
    this.windowMs = ipWindowMinutes * 60000;
    this.lockMs = lockoutMinutes * 60000;
    this.ip = new Map();   // ip -> [timestamps]
    this.user = new Map(); // username -> {fails, lockedUntil}
  }

  _ipFails(ip, now) {
    const arr = (this.ip.get(ip) || []).filter((t) => now - t < this.windowMs);
    this.ip.set(ip, arr);
    return arr;
  }

  /** Returns null if allowed, else {retryAfterSec, reason}. */
  check(ip, username) {
    const now = Date.now();
    const fails = this._ipFails(ip, now);
    if (fails.length >= this.maxFailuresPerIp) {
      return { reason: 'too_many_attempts', retryAfterSec: Math.ceil((fails[0] + this.windowMs - now) / 1000) };
    }
    const u = this.user.get(username);
    if (u && u.lockedUntil > now) return { reason: 'account_locked', retryAfterSec: Math.ceil((u.lockedUntil - now) / 1000) };
    return null;
  }

  fail(ip, username) {
    const now = Date.now();
    this._ipFails(ip, now).push(now);
    const u = this.user.get(username) || { fails: 0, lockedUntil: 0 };
    u.fails += 1;
    if (u.fails >= this.maxFailuresPerUser) { u.lockedUntil = now + this.lockMs; u.fails = 0; }
    this.user.set(username, u);
    if (this.user.size > 10000) this.user.clear(); // bound memory against username spraying
    if (this.ip.size > 10000) this.ip.clear();
  }

  success(username) { this.user.delete(username); }
}

class Authenticator {
  constructor(cfg) {
    this.cfg = cfg;
    this.sessions = new SessionStore({ idleMinutes: cfg.sessionIdleMinutes, maxHours: cfg.sessionMaxHours });
    this.throttle = new LoginThrottle(cfg.login);
    this.totpLastCounter = new Map();
  }

  findUser(username) { return this.cfg.users.find((u) => u.username === username) || null; }

  /**
   * Returns {ok:true, session} | {ok:false, status, error, mfaRequired?, retryAfterSec?}
   */
  async login({ username, password, totp }, ip) {
    if (typeof username !== 'string' || typeof password !== 'string' || username.length > 64) {
      return { ok: false, status: 400, error: 'username and password required' };
    }
    const blocked = this.throttle.check(ip, username);
    if (blocked) return { ok: false, status: 429, error: blocked.reason, retryAfterSec: blocked.retryAfterSec };

    const user = this.findUser(username);
    const pwOk = await verifyPassword(password, user ? user.passwordHash : null);
    if (!user || !pwOk) { this.throttle.fail(ip, username); return { ok: false, status: 401, error: 'invalid_credentials' }; }

    if (user.totpSecret) {
      if (!totp) return { ok: false, status: 401, error: 'totp_required', mfaRequired: true };
      const counter = verifyTotp(user.totpSecret, String(totp).trim());
      const last = this.totpLastCounter.get(username) ?? -1;
      if (counter < 0 || counter <= last) {
        this.throttle.fail(ip, username);
        return { ok: false, status: 401, error: 'invalid_totp', mfaRequired: true };
      }
      this.totpLastCounter.set(username, counter); // replay protection
    }
    this.throttle.success(username);
    return { ok: true, session: this.sessions.create(user, ip) };
  }
}

function hasRole(session, minRole) { return !!session && (ROLE_RANK[session.role] || 0) >= (ROLE_RANK[minRole] || 99); }

function safeEqual(a, b) {
  const ba = Buffer.from(String(a || '')); const bb = Buffer.from(String(b || ''));
  return ba.length === bb.length && ba.length > 0 && crypto.timingSafeEqual(ba, bb);
}

module.exports = { Authenticator, SessionStore, LoginThrottle, hasRole, safeEqual, ROLE_RANK };
