#!/usr/bin/env node
'use strict';
// Virtual City – centralized monitoring dashboard & admin console (SRS §22 TECH-007, §24).
//
// Usage:
//   node server.js [serve] [--config <file>] [--insecure-http]
//   node server.js hash-password
//   node server.js add-user <username> <viewer|moderator|admin>
//   node server.js remove-user <username>
//   node server.js totp-setup <username>
//   node server.js totp-disable <username>
//   node server.js check-config

const fs = require('fs');
const https = require('https');
const http = require('http');
const { loadConfig, readRaw, writeRaw, defaultConfigPath, ID_RE, ROLES } = require('./lib/config');
const { hashPassword } = require('./lib/passwords');
const { generateSecret, otpauthUri } = require('./lib/totp');
const { promptNewPassword } = require('./lib/prompt');

const log = {
  ts: () => new Date().toISOString(),
  info: (m) => console.log(`${log.ts()} INFO  ${m}`),
  warn: (m) => console.warn(`${log.ts()} WARN  ${m}`),
  error: (m) => console.error(`${log.ts()} ERROR ${m}`)
};

function parseArgs(argv) {
  const args = { _: [], flags: {} };
  for (let i = 0; i < argv.length; i++) {
    const a = argv[i];
    if (a.startsWith('--')) {
      const [k, v] = a.slice(2).split('=');
      if (v !== undefined) args.flags[k] = v;
      else if (argv[i + 1] && !argv[i + 1].startsWith('--') && k === 'config') args.flags[k] = argv[++i];
      else args.flags[k] = true;
    } else args._.push(a);
  }
  return args;
}

function configFile(args) { return args.flags.config ? require('path').resolve(args.flags.config) : defaultConfigPath(); }

async function cmdHashPassword() {
  const pw = await promptNewPassword();
  console.log(await hashPassword(pw));
}

async function cmdAddUser(args) {
  const [, username, role] = args._;
  if (!username || !ID_RE.test(username)) throw new Error(`usage: add-user <username> <${ROLES.join('|')}>  (username: [A-Za-z0-9_.-])`);
  if (!ROLES.includes(role)) throw new Error(`role must be one of: ${ROLES.join(', ')}`);
  const file = configFile(args);
  const raw = readRaw(file);
  raw.users = raw.users || [];
  const pw = await promptNewPassword();
  const passwordHash = await hashPassword(pw);
  const existing = raw.users.find((u) => u.username === username);
  if (existing) { Object.assign(existing, { passwordHash, role }); console.error(`Updated password/role of existing user "${username}".`); }
  else { raw.users.push({ username, role, passwordHash }); console.error(`Added user "${username}" (${role}).`); }
  writeRaw(file, raw);
  console.error(`Saved ${file}. Restart the monitor to apply.`);
}

function cmdRemoveUser(args) {
  const username = args._[1];
  const file = configFile(args);
  const raw = readRaw(file);
  const before = (raw.users || []).length;
  raw.users = (raw.users || []).filter((u) => u.username !== username);
  if (raw.users.length === before) throw new Error(`no such user: ${username}`);
  writeRaw(file, raw);
  console.error(`Removed "${username}". Restart the monitor to apply.`);
}

function cmdTotp(args, enable) {
  const username = args._[1];
  const file = configFile(args);
  const raw = readRaw(file);
  const user = (raw.users || []).find((u) => u.username === username);
  if (!user) throw new Error(`no such user: ${username}`);
  if (!enable) { delete user.totpSecret; writeRaw(file, raw); console.error(`TOTP disabled for "${username}".`); return; }
  const secret = generateSecret();
  user.totpSecret = secret;
  writeRaw(file, raw);
  console.log(`TOTP secret for ${username}: ${secret}`);
  console.log(otpauthUri(secret, username));
  console.error('Add the otpauth URI to an authenticator app (most apps accept it pasted or as a QR code generated');
  console.error('offline, e.g. `qrencode -t ansiutf8 "<uri>"`). Restart the monitor to apply.');
}

async function serve(args) {
  const { cfg, file } = loadConfig(configFile(args));
  const insecure = !!args.flags['insecure-http'];
  let server;
  if (insecure) {
    log.warn('*** --insecure-http: serving over PLAIN HTTP. Development only – never expose this. ***');
  } else {
    if (!cfg.tls.certFile || !cfg.tls.keyFile) throw new Error('tls.certFile/tls.keyFile are required (or pass --insecure-http for local development)');
  }

  const { Authenticator } = require('./lib/auth');
  const { AuditLog } = require('./lib/audit');
  const { HistoryStore } = require('./lib/history');
  const { Poller } = require('./lib/poller');
  const { MediaPoller } = require('./lib/media-poller');
  const { AlertEngine } = require('./lib/alerts');
  const { createApp } = require('./lib/app');

  if (!cfg.users.length) log.warn('no users configured – nobody can log in (use: node server.js add-user <name> <role>)');
  for (const u of cfg.users) if (u.role !== 'viewer' && !u.totpSecret) log.warn(`${u.role} "${u.username}" has no TOTP MFA (recommended: node server.js totp-setup ${u.username})`);
  if (cfg.servers.some((s) => /change-me/.test(s.readToken + (s.adminToken || '')))) log.warn('game server tokens are development defaults (change-me)');
  if (cfg.media.some((m) => /change-me/.test(m.adminToken))) log.warn('media service tokens are development defaults (change-me)');

  const audit = new AuditLog(cfg.auditFile);
  const history = new HistoryStore({ pollIntervalMs: cfg.pollIntervalMs, historyMinutes: cfg.historyMinutes, ...cfg.history }, log);
  const poller = new Poller(cfg, history, log);
  const mediaPoller = new MediaPoller(cfg, history, log);
  const alerts = new AlertEngine(cfg, poller, history, log, mediaPoller);
  const auth = new Authenticator(cfg);
  const handler = createApp({ cfg, auth, poller, mediaPoller, alerts, history, audit, log, secure: !insecure });

  if (insecure) server = http.createServer(handler);
  else {
    server = https.createServer({
      cert: fs.readFileSync(cfg.tls.certFile), key: fs.readFileSync(cfg.tls.keyFile), minVersion: cfg.tls.minVersion || 'TLSv1.2'
    }, handler);
  }
  server.headersTimeout = 20000;
  server.requestTimeout = 30000;
  server.keepAliveTimeout = 5000;

  server.on('error', (e) => { log.error(`listen failed: ${e.message}`); process.exit(1); });
  server.listen(cfg.listen.port, cfg.listen.host, () => {
    log.info(`Virtual City monitor listening on ${insecure ? 'http' : 'https'}://${cfg.listen.host}:${cfg.listen.port}  (config ${file})`);
    log.info(`polling ${cfg.servers.length} game server(s) every ${cfg.pollIntervalMs} ms: ${cfg.servers.map((s) => `${s.id}=${s.baseUrl}`).join(', ')}`);
    if (cfg.media.length) log.info(`polling ${cfg.media.length} media service(s): ${cfg.media.map((m) => `${m.id}=${m.baseUrl}`).join(', ')}`);
  });
  poller.start();
  mediaPoller.start();
  alerts.start();

  const shutdown = (sig) => {
    log.info(`${sig} received, shutting down`);
    poller.stop(); mediaPoller.stop(); alerts.stop();
    server.close(() => process.exit(0));
    server.closeAllConnections && server.closeAllConnections();
    setTimeout(() => process.exit(0), 2000).unref();
  };
  process.on('SIGINT', () => shutdown('SIGINT'));
  process.on('SIGTERM', () => shutdown('SIGTERM'));
}

async function main() {
  const args = parseArgs(process.argv.slice(2));
  const cmd = args._[0] || 'serve';
  switch (cmd) {
    case 'serve': return serve(args);
    case 'hash-password': return cmdHashPassword(args);
    case 'add-user': return cmdAddUser(args);
    case 'remove-user': return cmdRemoveUser(args);
    case 'totp-setup': return cmdTotp(args, true);
    case 'totp-disable': return cmdTotp(args, false);
    case 'check-config': loadConfig(configFile(args)); console.log('config OK'); return;
    default:
      console.error('usage: node server.js [serve [--config f] [--insecure-http] | hash-password | add-user <name> <viewer|moderator|admin> | remove-user <name> | totp-setup <name> | totp-disable <name> | check-config]');
      process.exit(2);
  }
}

main().catch((e) => { console.error(`error: ${e.message}`); process.exit(1); });
