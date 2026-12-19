'use strict';
// scrypt password hashing. Format: scrypt$N$r$p$<salt b64>$<hash b64>

const crypto = require('crypto');

const PARAMS = { N: 16384, r: 8, p: 1, keylen: 64 };

function scryptAsync(password, salt, keylen, opts) {
  return new Promise((resolve, reject) => {
    crypto.scrypt(password, salt, keylen, { ...opts, maxmem: 64 * 1024 * 1024 }, (err, key) => (err ? reject(err) : resolve(key)));
  });
}

async function hashPassword(password) {
  if (typeof password !== 'string' || password.length < 8) throw new Error('password must be at least 8 characters');
  const salt = crypto.randomBytes(16);
  const { N, r, p, keylen } = PARAMS;
  const key = await scryptAsync(password.normalize('NFC'), salt, keylen, { N, r, p });
  return `scrypt$${N}$${r}$${p}$${salt.toString('base64')}$${key.toString('base64')}`;
}

function parseHash(stored) {
  const parts = String(stored || '').split('$');
  if (parts.length !== 6 || parts[0] !== 'scrypt') return null;
  const [N, r, p] = parts.slice(1, 4).map(Number);
  if (![N, r, p].every(Number.isInteger) || N < 1024 || N > 1048576 || r < 1 || r > 32 || p < 1 || p > 16) return null;
  return { N, r, p, salt: Buffer.from(parts[4], 'base64'), hash: Buffer.from(parts[5], 'base64') };
}

// A fixed dummy hash so that unknown users cost the same time as known users.
let dummy = null;
async function dummyHash() {
  if (!dummy) dummy = await hashPassword(crypto.randomBytes(16).toString('hex'));
  return dummy;
}

async function verifyPassword(password, stored) {
  const parsed = parseHash(stored || (await dummyHash()));
  if (!parsed || typeof password !== 'string' || password.length > 1024) return false;
  const key = await scryptAsync(password.normalize('NFC'), parsed.salt, parsed.hash.length, { N: parsed.N, r: parsed.r, p: parsed.p });
  return key.length === parsed.hash.length && crypto.timingSafeEqual(key, parsed.hash) && !!stored;
}

module.exports = { hashPassword, verifyPassword, parseHash, dummyHash };
