// Virtual City Monitor – single-page dashboard (no frameworks).
import { h, replace, clear, fmtNum, fmtCompact, fmtPct, fmtMs, fmtBytes, fmtRate, fmtDuration, fmtAge, fmtTime, fmtIso,
  badge, meter, table, kv, tile, isNum, NA, STATUS } from './util.js';
import { TimeChart } from './chart.js';

const $ = (sel) => document.querySelector(sel);
const main = $('#main');

const S = {
  me: null, servers: new Map(), media: new Map(), alerts: { active: [], resolved: [] }, offset: 0, es: null,
  filters: { os: '', status: '', q: '' }, view: null, sorts: {}, adminServer: null, auditServer: null,
  results: [], modServer: null, modTab: 'moderation'
};
const serverNow = () => Date.now() + S.offset;

// Role hierarchy (mirrors lib/auth.js; the server enforces it on every route).
const ROLE_RANK = { viewer: 1, moderator: 2, admin: 3 };
const can = (minRole) => !!S.me && (ROLE_RANK[S.me.role] || 0) >= (ROLE_RANK[minRole] || 99);

// ------------------------------------------------------------------ API
class ApiError extends Error { constructor(status, body) { super((body && body.error) || `HTTP ${status}`); this.status = status; this.body = body; } }

async function api(path, { method = 'GET', body } = {}) {
  const headers = { Accept: 'application/json' };
  if (method !== 'GET') {
    headers['Content-Type'] = 'application/json';
    headers['X-Requested-With'] = 'XMLHttpRequest';
    if (S.me) headers['X-CSRF-Token'] = S.me.csrfToken;
  }
  const res = await fetch(path, { method, headers, body: body === undefined ? undefined : JSON.stringify(body), credentials: 'same-origin', cache: 'no-store' });
  let json = null;
  try { json = await res.json(); } catch { /* empty */ }
  if (res.status === 401 && path !== '/api/login' && S.me) { sessionExpired(); }
  if (!res.ok) throw new ApiError(res.status, json);
  return json;
}

// ------------------------------------------------------------------ theme
const THEMES = ['auto', 'light', 'dark'];
function applyTheme(t) {
  if (t === 'auto') delete document.documentElement.dataset.theme; else document.documentElement.dataset.theme = t;
  $('#theme-btn').textContent = `Theme: ${t}`;
  window.dispatchEvent(new Event('themechange'));
}
let theme = localStorage.getItem('vcmon-theme') || 'auto';
if (!THEMES.includes(theme)) theme = 'auto';
applyTheme(theme);
$('#theme-btn').addEventListener('click', () => { theme = THEMES[(THEMES.indexOf(theme) + 1) % 3]; localStorage.setItem('vcmon-theme', theme); applyTheme(theme); });
matchMedia('(prefers-color-scheme: dark)').addEventListener('change', () => window.dispatchEvent(new Event('themechange')));

// ------------------------------------------------------------------ auth flow
function showLogin(message) {
  if (S.es) { S.es.close(); S.es = null; }
  if (S.view && S.view.unmount) S.view.unmount();
  S.view = null; S.me = null;
  $('#topbar').hidden = true;
  let mfa = false;
  const err = h('div', { class: 'error', role: 'alert' }, message || '');
  const user = h('input', { id: 'login-user', name: 'username', autocomplete: 'username', required: true, autofocus: true });
  const pass = h('input', { id: 'login-pass', name: 'password', type: 'password', autocomplete: 'current-password', required: true });
  const totp = h('input', { id: 'login-totp', name: 'totp', inputmode: 'numeric', autocomplete: 'one-time-code', pattern: '[0-9]{6}', maxlength: '6' });
  const totpField = h('label', { class: 'field', hidden: true }, 'Authenticator code (6 digits)', totp);
  const btn = h('button', { type: 'submit', class: 'primary' }, 'Sign in');
  const form = h('form', { class: 'login card', novalidate: true },
    h('h1', null, h('span', { class: 'brand-mark', 'aria-hidden': 'true' }), 'Virtual City Monitor'),
    h('div', { class: 'muted small' }, 'Authorized operators only. All sign-ins and actions are audited.'),
    h('label', { class: 'field' }, 'Username', user),
    h('label', { class: 'field' }, 'Password', pass),
    totpField, err, btn);
  form.addEventListener('submit', async (e) => {
    e.preventDefault();
    err.textContent = ''; btn.disabled = true;
    try {
      await api('/api/login', { method: 'POST', body: { username: user.value.trim(), password: pass.value, totp: mfa ? totp.value.trim() : undefined } });
      pass.value = ''; totp.value = '';
      await boot();
    } catch (ex) {
      const b = ex.body || {};
      if (b.mfaRequired) {
        mfa = true; totpField.hidden = false; totp.focus();
        err.textContent = b.error === 'invalid_totp' ? 'Invalid or reused authenticator code.' : 'Enter the code from your authenticator app.';
      } else if (ex.status === 429) {
        err.textContent = `Too many failed attempts. Try again in ${Math.ceil((b.retryAfterSec || 60) / 60)} min.`;
      } else if (ex.status === 401) err.textContent = 'Invalid username or password.';
      else err.textContent = `Sign-in failed: ${ex.message}`;
    } finally { btn.disabled = false; }
  });
  replace(main, h('div', { class: 'login-wrap' }, form));
  user.focus();
}

function sessionExpired() { if (S.me) showLogin('Your session expired. Please sign in again.'); }

$('#logout-btn').addEventListener('click', async () => {
  try { await api('/api/logout', { method: 'POST', body: {} }); } catch { /* ignore */ }
  showLogin('Signed out.');
});

async function boot() {
  try { S.me = await api('/api/me'); } catch (e) {
    if (e.status === 401) return showLogin();
    replace(main, h('div', { class: 'empty-state' }, `Cannot reach monitor: ${e.message}`)); return;
  }
  S.offset = S.me.serverTimeMs - Date.now();
  $('#topbar').hidden = false;
  replace($('#user-chip'), S.me.username, h('span', { class: 'role' }, S.me.role));
  for (const a of document.querySelectorAll('[data-role]')) a.hidden = !can(a.dataset.role);
  connectStream();
  if (!location.hash) location.hash = '#/overview'; else route();
}

// ------------------------------------------------------------------ live stream (SSE)
function setLive(state, text) {
  const el = $('#live');
  el.classList.toggle('ok', state === 'ok'); el.classList.toggle('bad', state === 'bad');
  $('#live-text').textContent = text;
}

function connectStream() {
  if (S.es) S.es.close();
  const es = new EventSource('/api/stream');
  S.es = es;
  setLive('', 'connecting');
  es.addEventListener('state', (e) => {
    const d = JSON.parse(e.data);
    S.offset = d.serverTimeMs - Date.now();
    for (const s of d.servers) S.servers.set(s.id, s);
    for (const id of [...S.servers.keys()]) if (!d.servers.find((s) => s.id === id)) S.servers.delete(id);
    S.media = new Map((d.media || []).map((m) => [m.id, m]));
    updateModCount();
    setLive('ok', 'live');
    if (S.view && S.view.onState) S.view.onState();
  });
  es.addEventListener('alerts', (e) => {
    S.alerts = JSON.parse(e.data);
    const n = S.alerts.active.length;
    const c = $('#nav-alert-count'); c.hidden = !n; c.textContent = String(n);
    if (S.view && S.view.onAlerts) S.view.onAlerts();
  });
  es.addEventListener('logout', () => { es.close(); sessionExpired(); });
  es.onerror = () => {
    setLive('bad', 'reconnecting');
    if (es.readyState === EventSource.CLOSED) {
      setTimeout(async () => {
        if (S.es !== es) return;
        try { await api('/api/me'); connectStream(); } catch (err) { if (err.status !== 401) setTimeout(() => S.es === es && connectStream(), 5000); }
      }, 2000);
    }
  };
}

/** Nav badge: photos waiting for moderation (pending + reported) across fresh servers. */
function updateModCount() {
  const c = $('#nav-mod-count');
  if (!can('moderator')) { c.hidden = true; return; }
  let n = 0;
  for (const s of S.servers.values()) if (s.photos) n += (s.photos.pending || 0) + (s.photos.reported || 0);
  c.hidden = !n; c.textContent = String(n);
}

// "N s ago" labels tick every second without re-rendering.
setInterval(() => {
  const now = serverNow();
  for (const el of document.querySelectorAll('[data-since]')) {
    const since = Number(el.dataset.since);
    const age = now - since;
    el.textContent = since ? fmtAge(age) : 'never';
    el.classList.toggle('old', age > 3 * ((S.me && S.me.pollIntervalMs) || 2000));
  }
}, 1000);

function ageEl(sinceMs, prefix) {
  const span = h('span', { class: 'age', dataset: { since: String(sinceMs || 0) } }, sinceMs ? fmtAge(serverNow() - sinceMs) : 'never');
  return prefix ? h('span', null, prefix, span) : span;
}

// ------------------------------------------------------------------ router
const VIEWS = { overview: OverviewView, server: ServerView, media: MediaView, alerts: AlertsView, moderation: ModerationView, admin: AdminView, audit: AuditView };

function route() {
  if (!S.me) return;
  const [, name = 'overview', arg] = (location.hash || '#/overview').split('/');
  const View = VIEWS[name] || OverviewView;
  const need = { admin: 'admin', audit: 'admin', moderation: 'moderator' }[name];
  if (need && !can(need)) {
    if (S.view && S.view.unmount) S.view.unmount();
    S.view = null;
    replace(main, h('div', { class: 'empty-state' }, `This area requires the ${need} role.`));
    return;
  }
  if (S.view && S.view.unmount) S.view.unmount();
  for (const a of document.querySelectorAll('#nav a')) a.classList.toggle('active', a.dataset.view === (name === 'server' || name === 'media' ? 'overview' : name));
  clear(main);
  window.scrollTo(0, 0);
  S.view = new View(arg ? decodeURIComponent(arg) : undefined);
}
window.addEventListener('hashchange', route);

// ------------------------------------------------------------------ shared bits
function statusBanner(s) {
  if (!s) return null;
  if (s.status === 'stale') {
    return h('div', { class: 'banner st-serious', role: 'status' }, h('span', { 'aria-hidden': 'true' }, STATUS.stale.icon),
      h('span', null, 'Telemetry is stale – values below are from ', ageEl(s.lastSuccessMs), s.lastError ? ` (last error: ${s.lastError})` : '', '.'));
  }
  if (s.status === 'offline') {
    return h('div', { class: 'banner st-critical', role: 'status' }, h('span', { 'aria-hidden': 'true' }, STATUS.offline.icon),
      h('span', null, `Unreachable${s.lastError ? `: ${s.lastError}` : ''}. `, s.lastSuccessMs ? h('span', null, 'Last data ', ageEl(s.lastSuccessMs), ' – values shown are not current.') : 'No telemetry received yet.'));
  }
  if (s.status === 'maintenance') {
    return h('div', { class: 'banner st-warning', role: 'status' }, h('span', { 'aria-hidden': 'true' }, STATUS.maintenance.icon),
      h('span', null, s.serverStatus === 'shutting_down' ? 'Server is shutting down.' : 'Server is in maintenance mode – new logins and city entries are refused.'));
  }
  if (s.status === 'unknown') return h('div', { class: 'banner st-neutral' }, 'Waiting for first telemetry poll…');
  return null;
}

function osLabel(f) { return f === 'windows' ? 'Windows' : f === 'linux' ? 'Linux' : 'Unknown OS'; }

function alertBadges(a) {
  if (!a || (!a.critical && !a.warning)) return h('span', { class: 'muted' }, 'none');
  return h('span', null, a.critical ? badge('critical', `${a.critical} critical`) : null, ' ', a.warning ? badge('warning', `${a.warning} warning`) : null);
}

function sortState(name, def) { if (!S.sorts[name]) S.sorts[name] = def; return S.sorts[name]; }

function thr() { return (S.me && S.me.thresholds) || {}; }

// ================================================================== OVERVIEW
function OverviewView() {
  const grid = h('div', { class: 'server-grid' });
  const tiles = h('div', { class: 'tiles section' });
  const count = h('span', { class: 'muted small' });
  const osSel = h('select', { 'aria-label': 'OS family' }, h('option', { value: '' }, 'All OS'), h('option', { value: 'linux' }, 'Linux'), h('option', { value: 'windows' }, 'Windows'));
  const stSel = h('select', { 'aria-label': 'Status' }, h('option', { value: '' }, 'All statuses'),
    ['online', 'maintenance', 'stale', 'offline'].map((s) => h('option', { value: s }, STATUS[s].label)));
  const q = h('input', { type: 'search', placeholder: 'Search id, name, host…', 'aria-label': 'Search servers' });
  osSel.value = S.filters.os; stSel.value = S.filters.status; q.value = S.filters.q;
  const onF = () => { S.filters = { os: osSel.value, status: stSel.value, q: q.value.trim().toLowerCase() }; render(); };
  osSel.addEventListener('change', onF); stSel.addEventListener('change', onF); q.addEventListener('input', onF);

  const mediaSec = h('section', { class: 'section' });
  main.append(
    h('div', { class: 'page-head' }, h('h1', null, 'Game servers'), h('span', { class: 'muted' }, 'Live telemetry from every configured Windows and Ubuntu server')),
    h('div', { class: 'filters' }, osSel, stSel, q, count),
    tiles, grid, mediaSec);

  function card(s) {
    const st = s.status;
    const conPct = isNum(s.connections) && s.maxConnections ? (s.connections / s.maxConnections) * 100 : null;
    const t = thr();
    const metric = (label, pct, text, warn, crit) => h('div', { class: 'metric-row' }, h('span', { class: 'lbl' }, label), meter(pct, { warn, crit, label }), h('span', { class: 'val' }, text));
    return h('article', { class: `server-card card ${st === 'stale' || st === 'offline' ? 'is-stale' : ''}`, 'aria-label': `${s.name} ${st}` },
      h('div', { class: 'sc-head' },
        h('div', null,
          h('div', { class: 'sc-title' }, h('a', { href: `#/server/${encodeURIComponent(s.id)}` }, s.name)),
          h('div', { class: 'sc-sub' }, h('span', { class: 'chip' }, osLabel(s.osFamily)), ' ', s.os || 'OS n/a', ' · ', h('span', { class: 'mono' }, s.id),
            s.version ? ` · v${s.version}` : '')),
        badge(st)),
      statusBanner(s),
      h('div', { class: 'sc-body' },
        metric('CPU', s.cpuPercent, fmtPct(s.cpuPercent), t.cpuPercent - 10, t.cpuPercent),
        metric('RAM', s.memPercent, fmtPct(s.memPercent), t.ramPercent - 10, t.ramPercent),
        metric('Connections', conPct, isNum(s.connections) ? `${fmtNum(s.connections)} / ${fmtCompact(s.maxConnections)}` : NA, 80, 95)),
      h('div', { class: 'sc-stats' },
        stat('Sessions', fmtNum(s.authenticatedSessions)),
        stat('RTT p95', fmtMs(s.rttP95)),
        stat('Tick', isNum(s.tickHz) ? `${fmtNum(s.tickHz, 1)} Hz` : NA),
        stat('Uptime', fmtDuration(s.uptimeSec)),
        stat('Database', s.dbOk === null ? NA : s.dbOk ? 'OK' : 'DOWN'),
        stat('Cities', fmtNum(s.cityCount)),
        stat('Poll latency', fmtMs(s.latencyMs, 0)),
        stat('Cert', s.cert ? `${s.cert.daysLeft} days` : NA)),
      h('div', { class: 'sc-foot' }, h('span', null, 'Alerts: ', alertBadges(s.alerts)), h('span', null, 'Updated ', ageEl(s.lastSuccessMs))));
  }
  function stat(k, v) { return h('div', { class: 'sc-stat' }, h('div', { class: 'k' }, k), h('div', { class: 'v' }, v)); }

  function render() {
    const all = [...S.servers.values()];
    const f = S.filters;
    const list = all.filter((s) => (!f.os || s.osFamily === f.os) && (!f.status || s.status === f.status) &&
      (!f.q || [s.id, s.name, s.hostname, s.os].some((x) => x && String(x).toLowerCase().includes(f.q))));
    count.textContent = `${list.length} of ${all.length} servers`;
    const online = all.filter((s) => s.status === 'online' || s.status === 'maintenance').length;
    const conns = all.reduce((a, s) => a + (isNum(s.connections) && (s.status === 'online' || s.status === 'maintenance') ? s.connections : 0), 0);
    const sess = all.reduce((a, s) => a + (isNum(s.authenticatedSessions) && (s.status === 'online' || s.status === 'maintenance') ? s.authenticatedSessions : 0), 0);
    const crit = S.alerts.active.filter((a) => a.severity === 'critical').length;
    replace(tiles,
      h('div', { class: 'tile hero' }, h('div', { class: 'tile-label' }, 'Servers reporting'), h('div', { class: 'tile-value' }, `${online} / ${all.length}`),
        h('div', { class: 'tile-sub' }, `${all.filter((s) => s.status === 'stale').length} stale · ${all.filter((s) => s.status === 'offline').length} offline`)),
      tile('Connections (fresh servers)', fmtNum(conns)),
      tile('Authenticated sessions', fmtNum(sess)),
      tile('Active alerts', String(S.alerts.active.length), `${crit} critical`));
    replace(grid, list.length ? list.map(card) : h('div', { class: 'empty-state card' }, all.length ? 'No servers match the filters.' : 'No game servers configured.'));
    const media = [...S.media.values()];
    replace(mediaSec, media.length ? [
      h('div', { class: 'section-head' }, h('h2', null, 'Media services'), h('span', { class: 'muted small' }, 'Photo upload, processing and storage (virtualcity-media)')),
      h('div', { class: 'server-grid' }, media.map(mediaCard))] : null);
  }
  render();
  this.onState = render;
  this.onAlerts = render;
}

// ================================================================== SERVER DRILL-DOWN
function ServerView(id) {
  const self = this;
  let range = Math.min(15, (S.me && S.me.historyMinutes) || 60);
  let history = [];
  let tel = null, summary = null, lastFetchedSuccess = -1, fetching = false;
  const facFilter = { city: '', type: '', q: '' };
  const gapMs = 2.5 * ((S.me && S.me.pollIntervalMs) || 2000);

  const head = h('div');
  const banner = h('div', { class: 'section' });
  const charts = h('div', { class: 'grid-2' });
  const host = h('div'), service = h('div'), network = h('div'), citiesEl = h('div'), facEl = h('div'), photosEl = h('div');

  const t = thr();
  const pctAxis = (v) => `${Math.round(v)}%`;
  const C = {
    cpu: new TimeChart({ title: 'CPU usage', series: [{ key: 'cpu', label: 'CPU', color: '--series-1' }], yMax: 100, format: (v) => `${v.toFixed(1)}%`, axisFormat: pctAxis, gapMs, refLines: [{ value: t.cpuPercent, label: 'Alert' }] }),
    mem: new TimeChart({ title: 'Memory usage', series: [{ key: 'mem', label: 'RAM', color: '--series-1' }], yMax: 100, format: (v) => `${v.toFixed(1)}%`, axisFormat: pctAxis, gapMs, refLines: [{ value: t.ramPercent, label: 'Alert' }] }),
    conn: new TimeChart({ title: 'Connections', series: [{ key: 'conn', label: 'Connections', color: '--series-1' }, { key: 'sess', label: 'Authenticated', color: '--series-2' }], format: (v) => fmtNum(v), axisFormat: (v) => fmtCompact(v), gapMs, area: false }),
    rtt: new TimeChart({ title: 'Network RTT', subtitle: 'Percentiles across connected clients', series: [{ key: 'p50', label: 'P50', color: '--series-1' }, { key: 'p95', label: 'P95', color: '--series-2' }, { key: 'p99', label: 'P99', color: '--series-3' }], format: (v) => `${Math.round(v)} ms`, axisFormat: (v) => `${Math.round(v)}`, gapMs, refLines: [{ value: t.rttP95Ms, label: 'P95 alert' }] }),
    bw: new TimeChart({ title: 'Game traffic bandwidth', series: [{ key: 'rx', label: 'Received', color: '--series-1' }, { key: 'tx', label: 'Sent', color: '--series-2' }], format: (v) => fmtRate(v), axisFormat: (v) => fmtBytes(v, 0), gapMs }),
    tick: new TimeChart({ title: 'Tick processing time', series: [{ key: 'tickMs', label: 'Average', color: '--series-1' }, { key: 'tickMax', label: 'Max', color: '--series-2' }], format: (v) => `${v.toFixed(2)} ms`, axisFormat: (v) => `${v}`, gapMs }),
    city: new TimeChart({ title: 'Users per city', series: [], format: (v) => fmtNum(v), axisFormat: (v) => fmtCompact(v), gapMs, area: false })
  };
  const order = ['cpu', 'mem', 'conn', 'rtt', 'bw', 'tick', 'city'];
  for (const k of order) charts.append(C[k].el);
  let citySeriesSig = '';

  const rangeSeg = h('div', { class: 'seg', role: 'group', 'aria-label': 'History range' },
    [5, 15, 30, 60].filter((m) => m <= ((S.me && S.me.historyMinutes) || 60)).map((m) => h('button', { type: 'button', 'aria-pressed': String(m === range), onclick: async (e) => {
      range = m; for (const b of rangeSeg.children) b.setAttribute('aria-pressed', String(b === e.currentTarget));
      await loadHistory();
    } }, `${m} min`)));

  const sec = (anchor, title, body, extra) => h('section', { class: 'section', id: `sec-${anchor}` }, h('div', { class: 'section-head' }, h('h2', null, title), extra), body);
  main.append(
    head, banner,
    h('nav', { class: 'subnav', 'aria-label': 'Sections' }, [['history', 'History'], ['host', 'Host'], ['service', 'Game service'], ['network', 'Network'], ['photos', 'Photos'], ['cities', 'Cities'], ['facilities', 'Facilities']]
      .map(([a, l]) => h('a', { href: `#sec-${a}`, onclick: (e) => { e.preventDefault(); document.getElementById(`sec-${a}`).scrollIntoView({ behavior: 'smooth' }); } }, l))),
    sec('history', 'History', h('div', null, h('div', { class: 'filters' }, rangeSeg, h('span', { class: 'muted small' }, 'Shaded spans = no telemetry (poll failed or stale); lines are never interpolated across them.')), charts)),
    sec('host', 'Host', host), sec('service', 'Game service', service), sec('network', 'Network', network),
    sec('photos', 'Photos', photosEl, can('moderator') ? h('a', { href: `#/moderation/${encodeURIComponent(id)}`, class: 'small' }, 'Open moderation \u2192') : null),
    sec('cities', 'Cities', citiesEl), sec('facilities', 'Facilities', facEl));

  async function loadHistory() {
    try {
      const r = await api(`/api/servers/${encodeURIComponent(id)}/history?minutes=${range}`);
      history = r.samples;
      drawCharts();
    } catch (e) { if (e.status === 404) notFound(); }
  }

  async function fetchDetail() {
    if (fetching) return;
    fetching = true;
    try {
      const r = await api(`/api/servers/${encodeURIComponent(id)}`);
      summary = r.summary; tel = r.telemetry;
      lastFetchedSuccess = summary.lastSuccessMs;
      renderAll();
    } catch (e) { if (e.status === 404) notFound(); } finally { fetching = false; }
  }

  function notFound() { replace(main, h('div', { class: 'empty-state' }, `Unknown server "${id}". `, h('a', { href: '#/overview' }, 'Back to overview'))); self.dead = true; }

  function drawCharts() {
    const now = serverNow();
    const from = now - range * 60000;
    const pts = history.filter((p) => p.t >= from);
    // city series follow the entity (city id), in telemetry order; max 8 categorical slots
    const cityIds = tel && Array.isArray(tel.cities) ? tel.cities.slice(0, 8).map((c) => [c.id, c.name || c.id]) : [];
    const sig = cityIds.map((c) => c[0]).join();
    if (sig !== citySeriesSig) {
      citySeriesSig = sig;
      const old = C.city.el;
      C.city.destroy();
      C.city = new TimeChart({ title: 'Users per city', series: cityIds.map(([cid, name], i) => ({ key: cid, label: name, color: `--series-${i + 1}`, get: (p) => (p.cities ? p.cities[cid] : null) })),
        format: (v) => fmtNum(v), axisFormat: (v) => fmtCompact(v), gapMs, area: false });
      old.replaceWith(C.city.el);
    }
    for (const k of order) C[k].setData(pts, from, now);
  }

  function renderHead() {
    const s = summary || S.servers.get(id);
    if (!s) { replace(head, h('div', { class: 'page-head' }, h('h1', null, id))); return; }
    replace(head, h('div', { class: 'page-head' },
      h('a', { href: '#/overview', class: 'muted' }, '\u2190 Overview'),
      h('h1', null, s.name), badge(s.status), h('span', { class: 'chip' }, osLabel(s.osFamily)),
      h('span', { class: 'muted' }, `${s.os || 'OS n/a'} · ${s.hostname || 'host n/a'} · `, h('span', { class: 'mono' }, s.id), s.version ? ` · v${s.version}` : ''),
      h('span', { class: 'muted small', style: { marginLeft: 'auto' } }, 'Updated ', ageEl(s.lastSuccessMs), isNum(s.telemetryTimestampMs) ? ` · server time ${fmtTime(s.telemetryTimestampMs)}` : '')));
    replace(banner, statusBanner(s),
      (s.warnings || []).map((w) => h('div', { class: 'banner st-warning' }, w)),
      tel && tel.mock ? h('div', { class: 'banner st-warning' }, 'This server reports mock: true – data is SIMULATED by the test tool.') : null);
  }

  function renderHost() {
    const x = (tel && tel.host) || {};
    const cpu = x.cpu || {}, mem = x.memory || {}, proc = x.process || {};
    const cores = Array.isArray(cpu.perCorePercent) ? cpu.perCorePercent : [];
    replace(host,
      h('div', { class: 'tiles' },
        tile('CPU total', fmtPct(cpu.usagePercent), `${fmtNum(cpu.cores)} cores · ${fmtNum(cpu.threads)} threads`),
        tile('Game process CPU', fmtPct(cpu.processPercent)),
        tile('Memory', fmtPct(mem.usagePercent), `${fmtBytes(mem.usedBytes)} of ${fmtBytes(mem.totalBytes)}`),
        tile('Process RSS', fmtBytes(mem.processRssBytes)),
        tile('Host uptime', fmtDuration(x.uptimeSec)),
        tile('Process uptime', fmtDuration(x.processUptimeSec)),
        tile('Threads / handles / sockets', `${fmtNum(proc.threads)} / ${fmtNum(proc.handles)} / ${fmtNum(proc.sockets)}`),
        tile('Temperature', isNum(x.temperatureC) ? `${fmtNum(x.temperatureC, 1)} \u00B0C` : 'unavailable'),
        tile('GPU', x.gpu === null || x.gpu === undefined ? 'unavailable' : typeof x.gpu === 'object' ? (x.gpu.name || 'present') : String(x.gpu),
          x.gpu && isNum(x.gpu.usagePercent) ? `${fmtPct(x.gpu.usagePercent)} used` : null),
        tile('Kernel', x.kernel || NA)),
      h('div', { class: 'grid-3', style: { marginTop: '14px' } },
        h('div', { class: 'card panel' }, h('h3', null, `Per-core utilization (${cores.length || 'n/a'})`),
          cores.length ? h('div', { class: 'cores', role: 'list' }, cores.map((v, i) => {
            const f = h('div', { class: 'core-fill' }); f.style.height = `${Math.max(1, Math.min(100, v || 0))}%`;
            return h('div', { class: 'core', role: 'listitem', tabindex: '0', title: `Core ${i}: ${fmtPct(v)}`, 'aria-label': `Core ${i} ${fmtPct(v)}` }, f);
          })) : h('div', { class: 'muted' }, 'unavailable'),
          cores.length ? h('div', { class: 'muted small' }, `min ${fmtPct(Math.min(...cores))} · max ${fmtPct(Math.max(...cores))} · hover a bar for its value`) : null),
        h('div', { class: 'card panel' }, h('h3', null, 'Disks'),
          table([
            { key: 'mount', label: 'Mount', render: (d) => h('span', { class: 'mono' }, d.mount) },
            { key: 'usagePercent', label: 'Used', num: true, render: (d) => h('div', { class: 'cap-cell' }, meter(d.usagePercent, { warn: t.diskPercent - 10, crit: t.diskPercent }), fmtPct(d.usagePercent)) },
            { key: 'totalBytes', label: 'Size', num: true, render: (d) => `${fmtBytes(d.usedBytes, 0)} / ${fmtBytes(d.totalBytes, 0)}` },
            { key: 'readBytesPerSec', label: 'Read', num: true, render: (d) => fmtRate(d.readBytesPerSec) },
            { key: 'writeBytesPerSec', label: 'Write', num: true, render: (d) => fmtRate(d.writeBytesPerSec) }
          ], Array.isArray(x.disks) ? x.disks : [], null, null, { empty: 'unavailable' })),
        h('div', { class: 'card panel' }, h('h3', null, 'Network interfaces'),
          table([
            { key: 'name', label: 'Interface' },
            { key: 'up', label: 'Status', render: (n) => (n.up === true ? badge('online', 'Up') : n.up === false ? badge('offline', 'Down') : NA) },
            { key: 'rxBytesPerSec', label: 'Rx', num: true, render: (n) => fmtRate(n.rxBytesPerSec) },
            { key: 'txBytesPerSec', label: 'Tx', num: true, render: (n) => fmtRate(n.txBytesPerSec) }
          ], Array.isArray(x.network) ? x.network : [], null, null, { empty: 'unavailable' }))));
  }

  function renderService() {
    const s = (tel && tel.service) || {};
    const rc = s.reconnects || {}, tk = s.tick || {}, w = s.workers || {}, db = s.database || {}, er = s.errors || {}, m = s.messages || {};
    const conPct = isNum(s.connections) && s.maxConnections ? (s.connections / s.maxConnections) * 100 : null;
    replace(service, h('div', { class: 'tiles' },
      h('div', { class: 'tile' }, h('div', { class: 'tile-label' }, 'Connections'), h('div', { class: 'tile-value' }, `${fmtNum(s.connections)} / ${fmtNum(s.maxConnections)}`), meter(conPct, { warn: 80, crit: 95, label: 'connections' })),
      tile('Service', s.online === true ? 'Online' : s.online === false ? 'Offline' : NA, `version ${s.version || NA}${s.maintenance ? ' · maintenance' : ''}`),
      tile('Authenticated sessions', fmtNum(s.authenticatedSessions), `${fmtNum(s.linkdeadSessions)} link-dead (grace)`),
      tile('Connects / disconnects', `${fmtNum(s.connectsPerMin)} / ${fmtNum(s.disconnectsPerMin)}`, 'per minute'),
      tile('Reconnect success', isNum(rc.successRate) ? fmtPct(rc.successRate * 100, 0) : NA, `${fmtNum(rc.succeeded)} of ${fmtNum(rc.attempts)} · ${fmtNum(rc.restored)} restored · avg ${fmtMs(rc.avgDurationMs)}`),
      tile('Tick rate', isNum(tk.actualHz) ? `${fmtNum(tk.actualHz, 1)} Hz` : NA, `target ${fmtNum(tk.targetHz)} Hz`),
      tile('Tick time', fmtMs(tk.avgMs, 2), `max ${fmtMs(tk.maxMs, 2)}`),
      tile('Logic utilization', isNum(w.logicUtilization) ? fmtPct(w.logicUtilization * 100, 0) : NA, `queue ${fmtNum(w.logicQueueLength)} · ${fmtNum(w.ioThreads)} IO / ${fmtNum(w.logicThreads)} logic threads`),
      h('div', { class: 'tile' }, h('div', { class: 'tile-label' }, 'Database'), h('div', { class: 'tile-value' }, db.ok === true ? badge('online', 'OK') : db.ok === false ? badge('offline', 'Unavailable') : NA),
        h('div', { class: 'tile-sub' }, `latency ${fmtMs(db.lastLatencyMs, 2)} · ${fmtNum(db.errors)} errors`)),
      tile('Errors', fmtNum(er.perMin), `per minute · ${fmtNum(er.total)} total`),
      tile('TLS handshake failures', fmtNum(s.tlsHandshakeFailures), `protocol errors ${fmtNum(s.protocolErrors)}`),
      tile('Process memory', fmtBytes(s.processMemoryBytes)),
      tile('Messages in / out', `${fmtCompact(m.inPerSec)} / ${fmtCompact(m.outPerSec)}`, 'per second')));
  }

  function renderNetwork() {
    const n = (tel && tel.network) || {};
    const r = n.rttMs || null;
    const q = n.quality || {};
    const qTotal = ['good', 'fair', 'poor', 'bad'].reduce((a, k) => a + (isNum(q[k]) ? q[k] : 0), 0);
    const segs = ['good', 'fair', 'poor', 'bad'].map((k) => {
      const v = isNum(q[k]) ? q[k] : 0;
      if (!v || !qTotal) return null;
      const share = Math.round((v / qTotal) * 100);
      const el = h('div', { class: `seg-part seg-${k}`, tabindex: '0', title: `${STATUS[k].label}: ${v} clients (${share}%)`, 'aria-label': `${STATUS[k].label} ${v} clients ${share}%` }, share >= 8 ? `${share}%` : '');
      el.style.flex = `${v} 1 0`;
      return el;
    });
    const clients = Array.isArray(n.clients) ? n.clients : [];
    const ss = sortState('clients', { key: 'rttMs', dir: 'desc' });
    const cityName = (cid) => { const c = tel && (tel.cities || []).find((x) => x.id === cid); return c ? c.name : cid; };
    replace(network,
      h('div', { class: 'tiles' },
        tile('RTT P50 / P95 / P99', r ? `${fmtNum(r.p50)} / ${fmtNum(r.p95)} / ${fmtNum(r.p99)}` : 'unavailable', r ? `ms · ${fmtNum(r.samples)} samples` : null),
        tile('RTT min / mean / max', r ? `${fmtNum(r.min)} / ${fmtNum(r.mean)} / ${fmtNum(r.max)}` : 'unavailable', r ? 'ms' : null),
        tile('Jitter', fmtMs(n.jitterMs, 1)),
        tile('Estimated loss', fmtPct(n.estimatedLossPercent, 2)),
        tile('TCP retransmissions', fmtNum(n.tcpRetransmissions)),
        tile('Bandwidth rx / tx', `${fmtRate(n.rxBytesPerSec)}`, `tx ${fmtRate(n.txBytesPerSec)}`),
        tile('Pending outgoing', fmtBytes(n.pendingOutgoingBytes)),
        tile('Timeouts', fmtNum(n.timeouts), `disconnects ${fmtNum(n.disconnectsPerMin)}/min`),
        tile('Failed recoveries', fmtNum(n.failedRecoveries))),
      h('div', { class: 'card panel', style: { marginTop: '14px' } },
        h('h3', null, `Connection quality distribution (${fmtNum(qTotal)} clients)`),
        qTotal ? h('div', { class: 'segbar', role: 'img', 'aria-label': ['good', 'fair', 'poor', 'bad'].map((k) => `${STATUS[k].label} ${q[k] ?? 0}`).join(', ') }, segs) : h('div', { class: 'muted' }, 'no clients / unavailable'),
        h('div', { class: 'legend', style: { justifyContent: 'flex-start' } }, ['good', 'fair', 'poor', 'bad'].map((k) => {
          const sw = h('span', { class: `legend-swatch seg-${k}` });
          return h('span', { class: 'legend-item' }, sw, `${STATUS[k].label} ${fmtNum(q[k])}`);
        }), h('span', { class: 'muted small' }, 'good: RTT<150 ms & loss<2% · fair: <400 ms & <5% · poor: <1000 ms & <10% · bad: worse'))),
      h('div', { class: 'card panel', style: { marginTop: '14px' } },
        h('h3', null, `Per-client network (${clients.length})`),
        h('div', { class: 'table-wrap scroll' }, table([
          { key: 'nickname', label: 'Nickname' },
          { key: 'sessionId', label: 'Session', num: true },
          { key: 'userId', label: 'User', num: true },
          { key: 'cityId', label: 'City', render: (c) => cityName(c.cityId) || NA },
          { key: 'rttMs', label: 'RTT', num: true, render: (c) => fmtMs(c.rttMs) },
          { key: 'jitterMs', label: 'Jitter', num: true, render: (c) => fmtMs(c.jitterMs) },
          { key: 'lossPercent', label: 'Loss', num: true, render: (c) => fmtPct(c.lossPercent) },
          { key: 'rxBytesPerSec', label: 'Rx', num: true, render: (c) => fmtRate(c.rxBytesPerSec) },
          { key: 'txBytesPerSec', label: 'Tx', num: true, render: (c) => fmtRate(c.txBytesPerSec) },
          { key: 'pendingBytes', label: 'Pending', num: true, render: (c) => fmtBytes(c.pendingBytes) },
          { key: 'quality', label: 'Quality', get: (c) => ['good', 'fair', 'poor', 'bad'].indexOf(c.quality), render: (c) => badge(c.quality) },
          { key: 'connectedSec', label: 'Connected', num: true, render: (c) => fmtDuration(c.connectedSec) }
        ], clients, ss, (st) => { S.sorts.clients = st; renderNetwork(); }, { empty: 'No connected clients', maxRows: 300 }))));
  }

  function renderPhotos() {
    const p = tel && tel.photos;
    if (!p || typeof p !== 'object') { replace(photosEl, h('div', { class: 'muted card panel' }, 'This server does not report photo statistics.')); return; }
    const queue = (isNum(p.pending) ? p.pending : 0) + (isNum(p.reported) ? p.reported : 0);
    const lim = thr().moderationQueue;
    replace(photosEl, h('div', { class: 'tiles' },
      h('div', { class: 'tile' }, h('div', { class: 'tile-label' }, 'Moderation queue'), h('div', { class: 'tile-value' }, fmtNum(queue)),
        h('div', { class: 'tile-sub' }, isNum(lim) ? (queue > lim ? badge('warning', `over alert limit ${lim}`) : `alert above ${lim}`) : 'pending + reported')),
      tile('Pending review', fmtNum(p.pending), 'awaiting pre-moderation'),
      tile('Reported', fmtNum(p.reported), 'reported by players'),
      tile('Unreviewed', fmtNum(p.unreviewed), 'approved, not yet reviewed (post-moderation)'),
      tile('Approved', fmtNum(p.approved)),
      tile('Total photos', fmtNum(p.total))));
  }

  function renderCities() {
    const cities = (tel && Array.isArray(tel.cities)) ? tel.cities : [];
    const ss = sortState('cities', { key: 'name', dir: 'asc' });
    replace(citiesEl, h('div', { class: 'card panel' }, table([
      { key: 'name', label: 'City', render: (c) => h('span', null, c.name || c.id, ' ', h('span', { class: 'muted mono' }, c.id)) },
      { key: 'status', label: 'Status', render: (c) => badge(c.status) },
      { key: 'users', label: 'Users / capacity', num: true, get: (c) => (c.capacity ? c.users / c.capacity : null),
        render: (c) => h('div', { class: 'cap-cell' }, meter(c.capacity ? (c.users / c.capacity) * 100 : null, { warn: 80, crit: t.cityCapacityPercent }), `${fmtNum(c.users)} / ${fmtNum(c.capacity)}`) },
      { key: 'minLevel', label: 'Min level', num: true },
      { key: 'vehicles', label: 'Vehicles in use', num: true, get: (c) => c.vehicles && c.vehicles.inUse, render: (c) => (c.vehicles ? `${fmtNum(c.vehicles.inUse)} / ${fmtNum(c.vehicles.total)}` : NA) },
      { key: 'activeActivities', label: 'Activities', num: true },
      { key: 'activeCompetitions', label: 'Competitions', num: true },
      { key: 'waitingRooms', label: 'Waiting rooms', num: true },
      { key: 'chat', label: 'Chat / min', num: true, get: (c) => c.chat && c.chat.messagesPerMin, render: (c) => (c.chat ? `${fmtNum(c.chat.messagesPerMin)} (${fmtNum(c.chat.blockedPerMin)} blocked)` : NA) },
      { key: 'admissionFailures', label: 'Admission failures', num: true,
        get: (c) => (c.admissionFailures ? Object.values(c.admissionFailures).reduce((a, b) => a + (b || 0), 0) : null),
        render: (c) => { if (!c.admissionFailures) return NA; const e = Object.entries(c.admissionFailures); const sum = e.reduce((a, [, b]) => a + (b || 0), 0);
          return h('span', { title: e.map(([k, v]) => `${k}: ${v}`).join('\n') }, `${fmtNum(sum)}`, sum ? h('span', { class: 'muted small' }, ` (${e.filter(([, v]) => v).map(([k, v]) => `${k} ${v}`).join(', ')})`) : null); } },
      { key: 'simTimeMsAvg', label: 'Sim time', num: true, render: (c) => fmtMs(c.simTimeMsAvg, 2) }
    ], cities, ss, (st) => { S.sorts.cities = st; renderCities(); }, { empty: 'No cities reported' })));
  }

  const facCitySel = h('select', { 'aria-label': 'Filter by city' });
  const facTypeSel = h('select', { 'aria-label': 'Filter by type' });
  const facQ = h('input', { type: 'search', placeholder: 'Search facility…', 'aria-label': 'Search facilities' });
  const facTable = h('div');
  const facCount = h('span', { class: 'muted small' });
  facCitySel.addEventListener('change', () => { facFilter.city = facCitySel.value; renderFacilities(); });
  facTypeSel.addEventListener('change', () => { facFilter.type = facTypeSel.value; renderFacilities(); });
  facQ.addEventListener('input', () => { facFilter.q = facQ.value.trim().toLowerCase(); renderFacilities(); });
  facEl.append(h('div', { class: 'filters' }, facCitySel, facTypeSel, facQ, facCount), h('div', { class: 'card panel' }, facTable));

  function facStats(f) {
    const s = f.stats || {};
    const parts = [];
    const add = (label, v) => { if (isNum(v)) parts.push(`${label} ${fmtNum(v)}`); };
    if (f.type === 'shop' || f.type === 'department_store') add('purchases', s.purchases);
    else if (f.type === 'restaurant') { add('reservations', s.reservationsActive); add('orders pending', s.ordersPending); add('orders total', s.ordersTotal); }
    else if (f.type === 'photo_studio') { add('photos', s.photos); add('uploads', s.photoUploads); add('exhibitions', s.exhibitions); }
    else if (f.type === 'sport' || f.type === 'sports_center') {
      if (f.sport === 'ice_skating') add('pairs', s.pairsActive);
      add('matches running', s.matchesRunning); add('waiting', s.matchesWaiting);
      if (isNum(s.instancesTotal) && s.instancesTotal) parts.push(`courts/lanes ${fmtNum(s.instancesOccupied)}/${fmtNum(s.instancesTotal)}`);
      add('queue', s.queueLength); add('waiting rooms', s.waitingRooms); add('trainings/min', s.trainingsPerMin);
    } else for (const [k, v] of Object.entries(s)) if (isNum(v) && v) parts.push(`${k} ${fmtNum(v)}`);
    return parts.join(' · ') || '—';
  }

  function renderFacilities() {
    const fac = (tel && Array.isArray(tel.facilities)) ? tel.facilities : [];
    const cities = (tel && Array.isArray(tel.cities)) ? tel.cities : [];
    const types = [...new Set(fac.map((f) => (f.sport ? `${f.type}:${f.sport}` : f.type)))].sort();
    const opt = (sel, items, all) => {
      const cur = sel.value;
      replace(sel, h('option', { value: '' }, all), items.map(([v, l]) => h('option', { value: v }, l)));
      sel.value = items.some(([v]) => v === cur) ? cur : '';
    };
    opt(facCitySel, cities.map((c) => [c.id, c.name || c.id]), 'All cities');
    opt(facTypeSel, types.map((x) => [x, x.replace(':', ' / ').replace(/_/g, ' ')]), 'All types');
    const list = fac.filter((f) => (!facFilter.city || f.cityId === facFilter.city) &&
      (!facFilter.type || (f.sport ? `${f.type}:${f.sport}` : f.type) === facFilter.type) &&
      (!facFilter.q || `${f.name} ${f.id}`.toLowerCase().includes(facFilter.q)));
    facCount.textContent = `${list.length} of ${fac.length} facilities`;
    const cityName = (cid) => { const c = cities.find((x) => x.id === cid); return c ? c.name : cid; };
    const ss = sortState('fac', { key: 'name', dir: 'asc' });
    replace(facTable, table([
      { key: 'name', label: 'Facility', render: (f) => h('span', null, f.name || f.id, ' ', h('span', { class: 'muted mono' }, f.id)) },
      { key: 'cityId', label: 'City', render: (f) => cityName(f.cityId) },
      { key: 'type', label: 'Type', render: (f) => (f.sport ? `${f.type.replace(/_/g, ' ')} / ${f.sport.replace(/_/g, ' ')}` : String(f.type || NA).replace(/_/g, ' ')) },
      { key: 'status', label: 'Status', render: (f) => badge(f.status) },
      { key: 'occupancy', label: 'Occupancy', num: true, get: (f) => (f.capacity ? f.occupancy / f.capacity : null),
        render: (f) => h('div', { class: 'cap-cell' }, meter(f.capacity ? (f.occupancy / f.capacity) * 100 : null, { warn: 80, crit: 95 }), `${fmtNum(f.occupancy)} / ${fmtNum(f.capacity)}`) },
      { key: 'minLevel', label: 'Min level', num: true },
      { key: 'stats', label: 'Activity', sortable: false, cls: 'wrap', render: facStats }
    ], list, ss, (st) => { S.sorts.fac = st; renderFacilities(); }, { empty: 'No facilities match' }));
  }

  function renderAll() {
    if (self.dead) return;
    renderHead();
    if (tel) { renderHost(); renderService(); renderNetwork(); renderPhotos(); renderCities(); renderFacilities(); }
    else for (const el of [host, service, network, photosEl, citiesEl]) replace(el, h('div', { class: 'muted card panel' }, 'No telemetry received yet – all values unavailable.'));
    drawCharts();
  }

  this.onState = () => {
    if (self.dead) return;
    const s = S.servers.get(id);
    if (!s) return;
    summary = { ...(summary || {}), ...s };
    const lp = s.lastPoint;
    if (lp && (!history.length || lp.t > history[history.length - 1].t)) history.push(lp);
    const cutoff = serverNow() - 60 * 60000;
    while (history.length && history[0].t < cutoff) history.shift();
    if (s.lastSuccessMs !== lastFetchedSuccess) fetchDetail();
    else { renderHead(); drawCharts(); }
  };
  const onTheme = () => drawCharts();
  window.addEventListener('themechange', onTheme);
  this.unmount = () => { window.removeEventListener('themechange', onTheme); for (const k of order) C[k].destroy(); };

  renderHead();
  loadHistory().then(fetchDetail);
}

// ================================================================== ALERTS
function AlertsView() {
  const f = { server: '', sev: '' };
  const serverSel = h('select', { 'aria-label': 'Server' });
  const sevSel = h('select', { 'aria-label': 'Severity' }, h('option', { value: '' }, 'All severities'), h('option', { value: 'critical' }, 'Critical'), h('option', { value: 'warning' }, 'Warning'));
  serverSel.addEventListener('change', () => { f.server = serverSel.value; render(); });
  sevSel.addEventListener('change', () => { f.sev = sevSel.value; render(); });
  const activeEl = h('div'), resolvedEl = h('div');
  main.append(
    h('div', { class: 'page-head' }, h('h1', null, 'Alerts'), h('span', { class: 'muted' }, 'Threshold violations (SRS 24.3). Repeats within the suppression window re-open the same alert.')),
    h('div', { class: 'filters' }, serverSel, sevSel),
    h('section', { class: 'section' }, h('div', { class: 'section-head' }, h('h2', null, 'Active')), h('div', { class: 'card panel' }, activeEl)),
    h('section', { class: 'section' }, h('div', { class: 'section-head' }, h('h2', null, 'Resolved (recent)')), h('div', { class: 'card panel' }, resolvedEl)));

  const sname = (sid) => (S.servers.get(sid) || S.media.get(sid) || {}).name || sid;
  const cols = (resolved) => [
    { key: 'severity', label: 'Severity', get: (a) => (a.severity === 'critical' ? 0 : 1), render: (a) => (resolved ? h('span', null, badge('resolved'), ' ', h('span', { class: 'muted small' }, a.severity)) : badge(a.severity)) },
    { key: 'serverId', label: 'Server', render: (a) => h('a', { href: `#/${a.source === 'media' || S.media.has(a.serverId) ? 'media' : 'server'}/${encodeURIComponent(a.serverId)}` }, sname(a.serverId)) },
    { key: 'rule', label: 'Rule', render: (a) => `${a.rule}${a.subject ? ` [${a.subject}]` : ''}` },
    { key: 'message', label: 'Message', cls: 'wrap' },
    { key: 'firstFiredMs', label: 'First fired', num: true, render: (a) => fmtTime(a.firstFiredMs, true) },
    resolved
      ? { key: 'resolvedMs', label: 'Resolved', num: true, render: (a) => fmtTime(a.resolvedMs, true) }
      : { key: 'lastSeenMs', label: 'Duration', num: true, get: (a) => a.firstFiredMs, render: (a) => fmtDuration((serverNow() - a.firstFiredMs) / 1000) },
    { key: 'count', label: 'Occurrences', num: true }
  ];
  function render() {
    const ids = [...S.servers.keys(), ...S.media.keys()];
    if (serverSel.options.length !== ids.length + 1) {
      replace(serverSel, h('option', { value: '' }, 'All servers'), ids.map((x) => h('option', { value: x }, sname(x))));
      serverSel.value = f.server;
    }
    const filt = (a) => (!f.server || a.serverId === f.server) && (!f.sev || a.severity === f.sev);
    replace(activeEl, table(cols(false), S.alerts.active.filter(filt), sortState('alertsA', { key: 'severity', dir: 'asc' }), (st) => { S.sorts.alertsA = st; render(); }, { empty: 'No active alerts' }));
    replace(resolvedEl, table(cols(true), S.alerts.resolved.filter(filt), sortState('alertsR', { key: 'resolvedMs', dir: 'desc' }), (st) => { S.sorts.alertsR = st; render(); }, { empty: 'No resolved alerts yet' }));
  }
  render();
  this.onAlerts = render;
  this.onState = () => { if (serverSel.options.length !== S.servers.size + S.media.size + 1) render(); };
}

// ================================================================== ADMIN
function confirmDialog({ title, summary, serverId, destructive }) {
  const dlg = $('#confirm-dialog');
  return new Promise((resolve) => {
    const input = h('input', { type: 'text', autocomplete: 'off', spellcheck: 'false', 'aria-label': 'Type the server id to confirm' });
    const ok = h('button', { type: 'button', class: destructive ? 'danger' : 'primary', disabled: destructive }, destructive ? 'Execute' : 'Send');
    const cancel = h('button', { type: 'button' }, 'Cancel');
    input.addEventListener('input', () => { ok.disabled = input.value !== serverId; });
    const done = (v) => { dlg.close(); resolve(v); };
    ok.addEventListener('click', () => done(destructive ? input.value : true));
    cancel.addEventListener('click', () => done(null));
    dlg.onclose = () => resolve(null);
    replace(dlg,
      h('h2', { id: 'confirm-title' }, title),
      h('p', { class: 'muted' }, destructive ? 'This is a destructive action that affects live players.' : 'Please confirm.'),
      h('pre', null, summary),
      destructive ? h('label', { class: 'field' }, h('span', null, 'Type ', h('strong', { class: 'mono' }, serverId), ' to confirm'), input) : null,
      h('div', { class: 'dialog-actions' }, cancel, ok));
    dlg.showModal();
    (destructive ? input : ok).focus();
  });
}

function AdminView() {
  const self = this;
  const ids = [...S.servers.keys()];
  if (!S.adminServer || !S.servers.has(S.adminServer)) S.adminServer = ids[0] || null;
  const serverSel = h('select', { 'aria-label': 'Target server' }, ids.map((x) => h('option', { value: x }, `${S.servers.get(x).name} (${x})`)));
  serverSel.value = S.adminServer || '';
  const statusEl = h('span');
  const log = h('div', { class: 'result-log' });
  const body = h('div', { class: 'admin-grid' });
  let tel = null;

  serverSel.addEventListener('change', () => { S.adminServer = serverSel.value; load(); });
  main.append(
    h('div', { class: 'page-head' }, h('h1', null, 'Administration'), h('span', { class: 'muted' }, 'Every action is recorded in the monitor audit log and the game server audit log.')),
    h('div', { class: 'filters' }, h('label', { class: 'field' }, 'Target server', serverSel), statusEl),
    body,
    h('section', { class: 'section' }, h('div', { class: 'section-head' }, h('h2', null, 'Results (this browser session)')), h('div', { class: 'card panel' }, log)));

  function renderLog() {
    replace(log, S.results.length ? S.results.map((r) => h('div', null, h('span', { class: 'muted' }, fmtTime(r.ts)), ' ', h('span', { class: 'mono' }, `${r.serverId} ${r.action}`), ' ',
      h('span', { class: 'muted mono' }, JSON.stringify(r.params)), ' \u2192 ', r.ok ? h('span', { class: 'ok-text' }, 'OK') : h('span', { class: 'error' }, r.error || 'failed'))) : h('div', { class: 'muted' }, 'No actions yet.'));
  }

  async function run(action, params, { destructive = false, label } = {}) {
    const sid = S.adminServer;
    if (!sid) return;
    const summary = `Server: ${sid}\nAction: ${action}\nParameters: ${JSON.stringify(params, null, 2)}`;
    const c = await confirmDialog({ title: label || action, summary, serverId: sid, destructive });
    if (c === null) return;
    const bodyObj = destructive ? { ...params, confirm: c } : params;
    let r;
    try { r = await api(`/api/servers/${encodeURIComponent(sid)}/admin/${action}`, { method: 'POST', body: bodyObj }); r = { ok: true, ...r }; }
    catch (e) { r = { ok: false, error: e.message }; }
    S.results.unshift({ ts: Date.now(), serverId: sid, action, params, ok: r.ok, error: r.error });
    S.results.length = Math.min(S.results.length, 50);
    renderLog();
    return r;
  }

  const num = (el) => (el.value.trim() === '' ? undefined : Number(el.value));
  const panel = (title, ...kids) => h('div', { class: 'card panel' }, h('h2', { style: { marginBottom: '10px' } }, title), ...kids);

  function render() {
    const s = S.servers.get(S.adminServer);
    replace(statusEl, s ? h('span', null, badge(s.status), ' ', h('span', { class: 'muted small' }, 'updated ', ageEl(s.lastSuccessMs))) : null);
    if (!s) { replace(body, h('div', { class: 'empty-state card' }, 'No servers configured.')); return; }
    const cities = (tel && tel.cities) || [];
    const facs = (tel && tel.facilities) || [];

    // server control
    const grace = h('input', { type: 'number', min: '0', max: '3600', value: '30', 'aria-label': 'Grace seconds' });
    const serverPanel = panel('Server control',
      h('p', { class: 'muted small' }, 'Maintenance refuses new logins and city entries. Shutdown notifies players, stops accepting, persists and exits.'),
      h('div', { class: 'form-row' },
        h('button', { type: 'button', onclick: () => run('maintenance', { on: true }, { destructive: true, label: 'Enable maintenance mode' }) }, 'Maintenance ON'),
        h('button', { type: 'button', onclick: () => run('maintenance', { on: false }, { label: 'Disable maintenance mode' }) }, 'Maintenance OFF')),
      h('div', { class: 'form-row' }, h('label', { class: 'field' }, 'Shutdown grace (s)', grace),
        h('button', { type: 'button', class: 'danger', onclick: () => run('shutdown', { graceSec: Number(grace.value) }, { destructive: true, label: 'Graceful shutdown' }) }, 'Graceful shutdown')));

    // announcement
    const text = h('textarea', { maxlength: '500', placeholder: 'Message broadcast to all players…', 'aria-label': 'Announcement text' });
    const annPanel = panel('Announcement', text, h('div', { class: 'form-row', style: { marginTop: '8px' } },
      h('button', { type: 'button', class: 'primary', onclick: async () => { if (!text.value.trim()) return; const r = await run('announce', { text: text.value.trim() }, { label: 'Broadcast announcement' }); if (r && r.ok) text.value = ''; } }, 'Broadcast')));

    // city
    const citySel = h('select', { 'aria-label': 'City' }, cities.map((c) => h('option', { value: c.id }, `${c.name} (${c.id})`)));
    const cStatus = h('select', { 'aria-label': 'City status' }, h('option', { value: '' }, '(unchanged)'), ['online', 'maintenance', 'closed'].map((x) => h('option', { value: x }, x)));
    const cCap = h('input', { type: 'number', min: '0', 'aria-label': 'Capacity' });
    const cLvl = h('input', { type: 'number', min: '0', 'aria-label': 'Minimum level' });
    const cityInfo = h('div', { class: 'muted small' });
    const showCity = () => { const c = cities.find((x) => x.id === citySel.value); cityInfo.textContent = c ? `Now: ${c.status}, ${c.users}/${c.capacity} users, min level ${c.minLevel}` : ''; cCap.placeholder = c ? String(c.capacity) : ''; cLvl.placeholder = c ? String(c.minLevel) : ''; };
    citySel.addEventListener('change', showCity);
    const cityPanel = panel('City',
      cities.length ? h('div', null,
        h('div', { class: 'form-row' }, h('label', { class: 'field' }, 'City', citySel)), cityInfo,
        h('div', { class: 'form-row', style: { marginTop: '8px' } }, h('label', { class: 'field' }, 'Status', cStatus), h('label', { class: 'field' }, 'Capacity', cCap), h('label', { class: 'field' }, 'Min level', cLvl),
          h('button', { type: 'button', class: 'primary', onclick: () => {
            const p = { cityId: citySel.value, status: cStatus.value || undefined, capacity: num(cCap), minLevel: num(cLvl) };
            Object.keys(p).forEach((k) => p[k] === undefined && delete p[k]);
            run('city', p, { destructive: p.status === 'maintenance' || p.status === 'closed', label: 'Update city' });
          } }, 'Apply'))) : h('div', { class: 'muted' }, 'No city data (server has not reported telemetry).'));

    // facility
    const facSel = h('select', { 'aria-label': 'Facility' }, cities.map((c) => h('optgroup', { label: c.name }, facs.filter((f) => f.cityId === c.id).map((f) => h('option', { value: f.id }, `${f.name} (${f.id})`)))));
    const fOpen = h('select', { 'aria-label': 'Open' }, h('option', { value: '' }, '(unchanged)'), h('option', { value: 'true' }, 'open'), h('option', { value: 'false' }, 'closed'));
    const fCap = h('input', { type: 'number', min: '0', 'aria-label': 'Facility capacity' });
    const fLvl = h('input', { type: 'number', min: '0', 'aria-label': 'Facility minimum level' });
    const facInfo = h('div', { class: 'muted small' });
    const showFac = () => { const f = facs.find((x) => x.id === facSel.value); facInfo.textContent = f ? `Now: ${f.status}, ${f.occupancy}/${f.capacity}, min level ${f.minLevel}` : ''; fCap.placeholder = f ? String(f.capacity) : ''; fLvl.placeholder = f ? String(f.minLevel) : ''; };
    facSel.addEventListener('change', showFac);
    const facPanel = panel('Facility',
      facs.length ? h('div', null,
        h('div', { class: 'form-row' }, h('label', { class: 'field' }, 'Facility', facSel)), facInfo,
        h('div', { class: 'form-row', style: { marginTop: '8px' } }, h('label', { class: 'field' }, 'Open', fOpen), h('label', { class: 'field' }, 'Capacity', fCap), h('label', { class: 'field' }, 'Min level', fLvl),
          h('button', { type: 'button', class: 'primary', onclick: () => {
            const p = { facilityId: facSel.value, open: fOpen.value === '' ? undefined : fOpen.value === 'true', capacity: num(fCap), minLevel: num(fLvl) };
            Object.keys(p).forEach((k) => p[k] === undefined && delete p[k]);
            run('facility', p, { destructive: p.open === false, label: 'Update facility' });
          } }, 'Apply'))) : h('div', { class: 'muted' }, 'No facility data.'));

    // users & sessions
    const q = h('input', { type: 'search', placeholder: 'Nickname prefix (empty = all, max 100)', 'aria-label': 'Nickname prefix' });
    const results = h('div', { class: 'table-wrap tall' });
    const mins = h('input', { type: 'number', min: '1', max: '525600', value: '60', 'aria-label': 'Suspend minutes' });
    const reason = h('input', { type: 'text', maxlength: '200', placeholder: 'Reason (optional, recorded)', 'aria-label': 'Reason' });
    const unsId = h('input', { type: 'number', min: '1', placeholder: 'User id', 'aria-label': 'User id to unsuspend' });
    const search = async () => {
      replace(results, h('div', { class: 'muted' }, 'Searching…'));
      try {
        const r = await api(`/api/servers/${encodeURIComponent(S.adminServer)}/sessions?q=${encodeURIComponent(q.value.trim())}`);
        const list = (r && r.sessions) || [];
        replace(results, table([
          { key: 'nickname', label: 'Nickname' }, { key: 'userId', label: 'User', num: true }, { key: 'level', label: 'Lvl', num: true },
          { key: 'cityId', label: 'City' }, { key: 'facilityId', label: 'Facility' },
          { key: 'connected', label: 'State', render: (x) => (x.connected ? badge('online', 'Connected') : badge('stale', 'Link-dead')) },
          { key: 'remote', label: 'Remote', render: (x) => h('span', { class: 'mono' }, x.remote || NA) },
          { key: 'connectedSec', label: 'For', num: true, render: (x) => fmtDuration(x.connectedSec) },
          { key: 'act', label: '', sortable: false, render: (x) => h('span', null,
            h('button', { type: 'button', onclick: () => run('disconnect', { userId: x.userId, reason: reason.value.trim() || undefined }, { destructive: true, label: `Disconnect ${x.nickname}` }).then(search) }, 'Disconnect'), ' ',
            h('button', { type: 'button', class: 'danger', onclick: () => run('suspend', { userId: x.userId, minutes: Number(mins.value), reason: reason.value.trim() || undefined }, { destructive: true, label: `Suspend ${x.nickname} for ${mins.value} min` }).then(search) }, 'Suspend')) }
        ], list, sortState('sessions', { key: 'nickname', dir: 'asc' }), (st) => { S.sorts.sessions = st; search(); }, { empty: 'No matching sessions' }));
      } catch (e) { replace(results, h('div', { class: 'error' }, e.message)); }
    };
    q.addEventListener('keydown', (e) => { if (e.key === 'Enter') search(); });
    const userPanel = h('div', { class: 'card panel', style: { gridColumn: '1 / -1' } }, h('h2', { style: { marginBottom: '10px' } }, 'Users & sessions'),
      h('div', { class: 'form-row' }, h('label', { class: 'field' }, 'Search', q), h('button', { type: 'button', class: 'primary', onclick: search }, 'Search'),
        h('label', { class: 'field' }, 'Suspend minutes', mins), h('label', { class: 'field' }, 'Reason', reason)),
      results,
      h('div', { class: 'form-row', style: { marginTop: '12px' } }, h('label', { class: 'field' }, 'Lift suspension – user id', unsId),
        h('button', { type: 'button', onclick: () => { if (unsId.value) run('unsuspend', { userId: Number(unsId.value) }, { label: 'Lift suspension' }); } }, 'Unsuspend')));

    replace(body, serverPanel, annPanel, cityPanel, facPanel, userPanel);
    showCity(); showFac();
  }

  async function load() {
    tel = null;
    if (S.adminServer) { try { tel = (await api(`/api/servers/${encodeURIComponent(S.adminServer)}`)).telemetry; } catch { tel = null; } }
    render();
  }
  this.onState = () => {
    const s = S.servers.get(S.adminServer);
    if (s) replace(statusEl, h('span', null, badge(s.status), ' ', h('span', { class: 'muted small' }, 'updated ', ageEl(s.lastSuccessMs))));
  };
  renderLog();
  load();
  void self;
}

// ================================================================== AUDIT
function AuditView() {
  const kindSel = h('select', { 'aria-label': 'Entry kind' }, h('option', { value: '' }, 'All entries'),
    ['admin_action', 'login', 'login_failed', 'logout', 'access_denied', 'proxy_refused'].map((k) => h('option', { value: k }, k.replace('_', ' '))));
  const monEl = h('div'), gsEl = h('div');
  const ids = [...S.servers.keys()];
  if (!S.auditServer || !S.servers.has(S.auditServer)) S.auditServer = ids[0] || null;
  const gsSel = h('select', { 'aria-label': 'Game server' }, ids.map((x) => h('option', { value: x }, `${S.servers.get(x).name} (${x})`)));
  gsSel.value = S.auditServer || '';
  kindSel.addEventListener('change', loadMon);
  gsSel.addEventListener('change', () => { S.auditServer = gsSel.value; loadGs(); });
  main.append(
    h('div', { class: 'page-head' }, h('h1', null, 'Audit log'), h('span', { class: 'muted' }, 'Append-only records: monitor (data/audit.jsonl) and each game server.')),
    h('section', { class: 'section' }, h('div', { class: 'section-head' }, h('h2', null, 'Monitor audit log'), kindSel, h('button', { type: 'button', class: 'ghost', onclick: loadMon }, 'Refresh')), h('div', { class: 'card panel' }, monEl)),
    h('section', { class: 'section' }, h('div', { class: 'section-head' }, h('h2', null, 'Game server audit log'), gsSel, h('button', { type: 'button', class: 'ghost', onclick: () => loadGs() }, 'Refresh')), h('div', { class: 'card panel' }, gsEl)));

  async function loadMon() {
    try {
      const r = await api(`/api/audit?limit=500${kindSel.value ? `&kind=${encodeURIComponent(kindSel.value)}` : ''}`);
      replace(monEl, h('div', { class: 'table-wrap scroll' }, table([
        { key: 'ts', label: 'Time', render: (e) => fmtIso(e.ts) },
        { key: 'kind', label: 'Kind' },
        { key: 'user', label: 'User' },
        { key: 'ip', label: 'IP', render: (e) => h('span', { class: 'mono' }, e.ip || NA) },
        { key: 'serverId', label: 'Server', render: (e) => e.serverId || '' },
        { key: 'action', label: 'Action', render: (e) => e.action || e.path || e.reason || '' },
        { key: 'params', label: 'Parameters', cls: 'wrap', sortable: false, render: (e) => (e.params ? h('span', { class: 'mono' }, JSON.stringify(e.params)) : '') },
        { key: 'result', label: 'Result', get: (e) => (e.result ? (e.result.ok ? 1 : 0) : null), render: (e) => (!e.result ? '' : e.result.ok ? badge('online', 'OK') : h('span', { class: 'error' }, e.result.error || 'failed')) }
      ], r.entries, sortState('audit', { key: 'ts', dir: 'desc' }), (st) => { S.sorts.audit = st; loadMon(); }, { empty: 'No entries' })));
    } catch (e) { replace(monEl, h('div', { class: 'error' }, e.message)); }
  }
  async function loadGs() {
    if (!S.auditServer) { replace(gsEl, h('div', { class: 'muted' }, 'No servers')); return; }
    replace(gsEl, h('div', { class: 'muted' }, 'Loading…'));
    try {
      const r = await api(`/api/servers/${encodeURIComponent(S.auditServer)}/audit?limit=200`);
      replace(gsEl, h('div', { class: 'table-wrap scroll' }, table([
        { key: 'ts', label: 'Time', render: (e) => (isNum(e.ts) ? fmtTime(e.ts, true) : fmtIso(e.ts)) },
        { key: 'actor', label: 'Actor' }, { key: 'action', label: 'Action' },
        { key: 'params', label: 'Parameters', cls: 'wrap', sortable: false, render: (e) => h('span', { class: 'mono' }, typeof e.params === 'string' ? e.params : JSON.stringify(e.params)) }
      ], (r && r.entries) || [], null, null, { empty: 'No entries' })));
    } catch (e) { replace(gsEl, h('div', { class: 'error' }, `Unavailable: ${e.message}`)); }
  }
  loadMon(); loadGs();
}

// ================================================================== MEDIA SERVICES
function storageBadge(ok) { return ok === true ? badge('online', 'OK') : ok === false ? badge('offline', 'NOT OK') : h('span', { class: 'muted' }, NA); }
const perMin = (v) => (isNum(v) ? `${fmtNum(v, v < 10 && !Number.isInteger(v) ? 1 : 0)}/min` : NA);

function mediaCard(m) {
  const st = m.status;
  const r = m.rates || {};
  const failThr = thr().mediaFailedUploadsPerMin;
  const stat = (k, v) => h('div', { class: 'sc-stat' }, h('div', { class: 'k' }, k), h('div', { class: 'v' }, v));
  return h('article', { class: `server-card card ${st === 'stale' || st === 'offline' ? 'is-stale' : ''}`, 'aria-label': `${m.name} ${st}` },
    h('div', { class: 'sc-head' },
      h('div', null,
        h('div', { class: 'sc-title' }, h('a', { href: `#/media/${encodeURIComponent(m.id)}` }, m.name)),
        h('div', { class: 'sc-sub' }, h('span', { class: 'chip' }, 'Media'), ' ', h('span', { class: 'mono' }, m.id), ' · ', m.storageType || 'storage n/a')),
      badge(st)),
    statusBanner(m),
    h('div', { class: 'sc-stats' },
      stat('Storage', storageBadge(m.storageOk)),
      stat('Uploads OK', perMin(r.okPerMin)),
      stat('Failed', isNum(r.failedPerMin) && isNum(failThr) && r.failedPerMin > failThr ? badge('warning', perMin(r.failedPerMin)) : perMin(r.failedPerMin)),
      stat('Rejected', perMin(r.rejectedPerMin)),
      stat('Processing', fmtMs(m.processing && m.processing.avgMs)),
      stat('Queue', fmtNum(m.processing && m.processing.queue)),
      stat('Storage latency', fmtMs(m.storageLatencyMs, 1)),
      stat('Cert', m.cert ? `${m.cert.daysLeft} days` : NA)),
    h('div', { class: 'sc-foot' }, h('span', null, 'Alerts: ', alertBadges(m.alerts)), h('span', null, 'Updated ', ageEl(m.lastSuccessMs))));
}

function MediaView(id) {
  const self = this;
  let range = Math.min(15, (S.me && S.me.historyMinutes) || 60);
  let history = [], detail = null;
  const gapMs = 2.5 * ((S.me && S.me.pollIntervalMs) || 2000);
  const head = h('div'), banner = h('div', { class: 'section' }), tilesEl = h('div'), charts = h('div', { class: 'grid-2' }), rawEl = h('div');
  const failThr = thr().mediaFailedUploadsPerMin;
  const C = {
    uploads: new TimeChart({ title: 'Uploads per minute', subtitle: 'From counter deltas over the last ~60 s',
      series: [{ key: 'upOk', label: 'OK', color: '--series-1' }, { key: 'upFail', label: 'Failed', color: '--series-2' }, { key: 'upRej', label: 'Rejected', color: '--series-3' }],
      format: (v) => `${v.toFixed(1)}/min`, axisFormat: (v) => fmtCompact(v), gapMs, area: false,
      refLines: isNum(failThr) ? [{ value: failThr, label: 'Failed alert' }] : [] }),
    proc: new TimeChart({ title: 'Processing time', series: [{ key: 'procAvg', label: 'Average', color: '--series-1' }, { key: 'procMax', label: 'Max', color: '--series-2' }],
      format: (v) => `${Math.round(v)} ms`, axisFormat: (v) => `${Math.round(v)}`, gapMs }),
    queue: new TimeChart({ title: 'Processing queue', series: [{ key: 'queue', label: 'Queued', color: '--series-1' }], format: (v) => fmtNum(v), axisFormat: (v) => fmtCompact(v), gapMs }),
    stor: new TimeChart({ title: 'Storage latency', series: [{ key: 'storLat', label: 'Latency', color: '--series-1' }], format: (v) => `${v.toFixed(1)} ms`, axisFormat: (v) => `${Math.round(v)}`, gapMs })
  };
  const order = ['uploads', 'proc', 'queue', 'stor'];
  for (const k of order) charts.append(C[k].el);
  const rangeSeg = h('div', { class: 'seg', role: 'group', 'aria-label': 'History range' },
    [5, 15, 30, 60].filter((x) => x <= ((S.me && S.me.historyMinutes) || 60)).map((x) => h('button', { type: 'button', 'aria-pressed': String(x === range), onclick: async (e) => {
      range = x; for (const b of rangeSeg.children) b.setAttribute('aria-pressed', String(b === e.currentTarget));
      await loadHistory();
    } }, `${x} min`)));
  main.append(head, banner,
    h('section', { class: 'section' }, h('div', { class: 'section-head' }, h('h2', null, 'Current state')), tilesEl),
    h('section', { class: 'section' }, h('div', { class: 'section-head' }, h('h2', null, 'History')),
      h('div', { class: 'filters' }, rangeSeg, h('span', { class: 'muted small' }, 'Shaded spans = no metrics (poll failed or stale).')), charts),
    h('section', { class: 'section' }, h('div', { class: 'section-head' }, h('h2', null, 'Endpoints')), rawEl));

  function notFound() { replace(main, h('div', { class: 'empty-state' }, `Unknown media service "${id}". `, h('a', { href: '#/overview' }, 'Back to overview'))); self.dead = true; }
  async function loadHistory() {
    try { history = (await api(`/api/media/${encodeURIComponent(id)}/history?minutes=${range}`)).samples; draw(); } catch (e) { if (e.status === 404) notFound(); }
  }
  let fetching = false, lastFetched = -1;
  async function fetchDetail() {
    if (fetching) return; fetching = true;
    try { detail = await api(`/api/media/${encodeURIComponent(id)}`); lastFetched = detail.summary.lastSuccessMs; render(); }
    catch (e) { if (e.status === 404) notFound(); } finally { fetching = false; }
  }
  function draw() {
    const now = serverNow(), from = now - range * 60000;
    const pts = history.filter((p) => p.t >= from);
    for (const k of order) C[k].setData(pts, from, now);
  }
  function render() {
    if (self.dead) return;
    const m = (detail && detail.summary) || S.media.get(id);
    if (!m) { replace(head, h('div', { class: 'page-head' }, h('h1', null, id))); return; }
    replace(head, h('div', { class: 'page-head' },
      h('a', { href: '#/overview', class: 'muted' }, '\u2190 Overview'),
      h('h1', null, m.name), badge(m.status), h('span', { class: 'chip' }, 'Media service'),
      h('span', { class: 'muted mono' }, m.baseUrl),
      h('span', { class: 'muted small', style: { marginLeft: 'auto' } }, 'Updated ', ageEl(m.lastSuccessMs))));
    const mockFlag = detail && detail.metrics && detail.metrics.mock;
    replace(banner, statusBanner(m), (m.warnings || []).map((w) => h('div', { class: 'banner st-warning' }, w)),
      m.storageOk === false ? h('div', { class: 'banner st-critical', role: 'status' }, h('span', { 'aria-hidden': 'true' }, STATUS.offline.icon), 'Storage is reporting NOT OK – uploads and downloads may fail.') : null,
      mockFlag ? h('div', { class: 'banner st-warning' }, 'This media service reports mock: true – data is SIMULATED by the test tool.') : null);
    const r = m.rates || {}, u = m.uploads || {}, p = m.processing || {}, d = m.downloads || {}, pu = m.purge || {};
    replace(tilesEl, h('div', { class: 'tiles' },
      tile('Uploads OK', perMin(r.okPerMin), `${fmtNum(u.ok)} total · ${fmtBytes(u.bytesIn)} in`),
      h('div', { class: 'tile' }, h('div', { class: 'tile-label' }, 'Failed uploads'), h('div', { class: 'tile-value' }, perMin(r.failedPerMin)),
        h('div', { class: 'tile-sub' }, `${fmtNum(u.failed)} total`, isNum(failThr) ? ` · alert above ${failThr}/min` : '')),
      tile('Rejected uploads', perMin(r.rejectedPerMin), `${fmtNum(u.rejected)} total (invalid / too large / undecodable)`),
      tile('Downloads', perMin(isNum(d.perMin) ? d.perMin : r.downloadsPerMin), `${fmtNum(d.count)} total · ${fmtBytes(d.bytesOut)} out`),
      tile('Processing', fmtMs(p.avgMs), `max ${fmtMs(p.maxMs)}`),
      tile('Processing queue', fmtNum(p.queue), `${fmtNum(p.workers)} workers`),
      h('div', { class: 'tile' }, h('div', { class: 'tile-label' }, 'Storage'), h('div', { class: 'tile-value' }, storageBadge(m.storageOk)),
        h('div', { class: 'tile-sub' }, `${m.storageType || 'type n/a'} · latency ${fmtMs(m.storageLatencyMs, 1)} · ${fmtNum(m.storageErrors)} errors`)),
      tile('Purge job', isNum(pu.lastRunMs) ? fmtAge(serverNow() - pu.lastRunMs) : NA, `${fmtNum(pu.purged)} purged · ${fmtNum(pu.stalled)} stalled uploads failed`),
      tile('Health endpoint', m.health ? (m.health.ok ? 'OK' : 'NOT OK') : (m.healthError ? 'error' : NA), m.healthError || (m.health ? `checked ${fmtAge(m.health.ageMs)}` : null)),
      tile('Poll latency', fmtMs(m.latencyMs, 0)),
      tile('TLS certificate', m.cert ? `${m.cert.daysLeft} days` : NA, m.cert ? m.cert.validTo : null)));
    replace(rawEl, h('div', { class: 'card panel' }, kv([
      ['Base URL', h('span', { class: 'mono' }, m.baseUrl)],
      ['Reported serverId', m.reportedId || NA],
      ['Last error', m.lastError || 'none'],
      ['Metrics timestamp', isNum(m.metricsTimestampMs) ? fmtTime(m.metricsTimestampMs, true) : NA],
      ['Rate window', r.windowSec ? `${r.windowSec} s` : 'collecting…']])));
  }
  this.onState = () => {
    if (self.dead) return;
    const m = S.media.get(id); if (!m) return;
    const lp = m.lastPoint;
    if (lp && (!history.length || lp.t > history[history.length - 1].t)) history.push(lp);
    const cutoff = serverNow() - 60 * 60000;
    while (history.length && history[0].t < cutoff) history.shift();
    if (m.lastSuccessMs !== lastFetched) fetchDetail(); else { detail = detail ? { ...detail, summary: { ...detail.summary, ...m } } : null; render(); draw(); }
  };
  const onTheme = () => draw();
  window.addEventListener('themechange', onTheme);
  this.unmount = () => { window.removeEventListener('themechange', onTheme); for (const k of order) C[k].destroy(); };
  render();
  loadHistory().then(fetchDetail);
}

// ================================================================== PHOTO MODERATION
const MOD_TABS = [['moderation', 'Queue'], ['pending', 'Pending'], ['reported', 'Reported'], ['approved', 'Approved'], ['rejected', 'Rejected']];
const REJECT_PRESETS = ['Inappropriate or adult content', 'Violence or hateful content', 'Personal information visible',
  'Not the uploader\u2019s own photo / copyright', 'Spam or advertising', 'Offensive title'];
// Which tab a photo still belongs to after a decision (otherwise it is dimmed until the next refresh).
const STILL_IN_TAB = {
  moderation: () => false, pending: () => false, reported: () => false,
  approved: (d) => d === 'approve', rejected: (d) => d === 'reject'
};

function rejectDialog(photo) {
  const dlg = $('#confirm-dialog');
  return new Promise((resolve) => {
    const preset = h('select', { 'aria-label': 'Reason' }, h('option', { value: '' }, 'Choose a reason…'), REJECT_PRESETS.map((r) => h('option', { value: r }, r)), h('option', { value: '__other' }, 'Other (write below)'));
    const text = h('textarea', { maxlength: '300', placeholder: 'Details (optional with a preset, required for “Other”). Shown to the owner.', 'aria-label': 'Reason details' });
    const ok = h('button', { type: 'button', class: 'danger', disabled: true }, 'Reject photo');
    const cancel = h('button', { type: 'button' }, 'Cancel');
    const reason = () => {
      const t = text.value.trim();
      if (preset.value === '__other') return t;
      if (!preset.value) return t;
      return t ? `${preset.value}: ${t}` : preset.value;
    };
    const upd = () => { const r = reason(); ok.disabled = !r || r.length > 300; };
    preset.addEventListener('change', upd); text.addEventListener('input', upd);
    const done = (v) => { dlg.onclose = null; dlg.close(); resolve(v); };
    ok.addEventListener('click', () => done(reason()));
    cancel.addEventListener('click', () => done(null));
    dlg.onclose = () => resolve(null);
    replace(dlg,
      h('h2', { id: 'confirm-title' }, `Reject “${photo.title || `photo ${photo.photoId}`}”`),
      h('p', { class: 'muted' }, 'The owner is notified with this reason. A reason is required.'),
      h('label', { class: 'field' }, 'Reason', preset),
      h('label', { class: 'field', style: { marginTop: '8px' } }, 'Details', text),
      h('div', { class: 'dialog-actions' }, cancel, ok));
    dlg.showModal(); preset.focus();
  });
}

function ModerationView(arg) {
  const self = this;
  const ids = [...S.servers.keys()];
  if (arg && S.servers.has(arg)) S.modServer = arg;
  if (!S.modServer || !S.servers.has(S.modServer)) S.modServer = ids[0] || null;
  let photos = [], counts = null, nextBefore = null, loading = false, gen = 0, errorMsg = null;
  const status = new Map(); // photoId -> {busy, decision, error}

  const serverSel = h('select', { 'aria-label': 'Game server' }, ids.map((x) => h('option', { value: x }, `${S.servers.get(x).name} (${x})`)));
  serverSel.value = S.modServer || '';
  serverSel.addEventListener('change', () => { S.modServer = serverSel.value; history.replaceState(null, '', `#/moderation/${encodeURIComponent(S.modServer)}`); load(true); });
  const statusEl = h('span');
  const tabs = h('div', { class: 'seg', role: 'tablist', 'aria-label': 'Moderation queue' });
  const countsEl = h('span', { class: 'muted small' });
  const gridEl = h('div', { class: 'photo-grid', 'aria-live': 'polite' });
  const moreEl = h('div', { class: 'more-row' });
  const refreshBtn = h('button', { type: 'button', class: 'ghost', onclick: () => load(true) }, 'Refresh');
  main.append(
    h('div', { class: 'page-head' }, h('h1', null, 'Photo moderation'),
      h('span', { class: 'muted' }, 'Approve, reject or delete player photos. Every decision is recorded in the monitor and game-server audit logs.')),
    h('div', { class: 'filters' }, h('label', { class: 'field' }, 'Game server', serverSel), statusEl),
    h('div', { class: 'filters' }, tabs, refreshBtn, countsEl),
    gridEl, moreEl);

  function renderTabs() {
    const c = counts || {};
    const label = (k, l) => {
      const n = k === 'pending' ? c.pending : k === 'reported' ? c.reported : null;
      return isNum(n) ? `${l} (${n})` : l;
    };
    replace(tabs, MOD_TABS.map(([k, l]) => h('button', { type: 'button', role: 'tab', 'aria-selected': String(S.modTab === k), 'aria-pressed': String(S.modTab === k),
      onclick: () => { if (S.modTab !== k) { S.modTab = k; load(true); } } }, label(k, l))));
    replace(countsEl, counts ? `Queue: ${fmtNum(c.pending)} pending · ${fmtNum(c.reported)} reported · ${fmtNum(c.unreviewed)} unreviewed (post-moderation)` : '');
  }

  function renderStatus() {
    const s = S.servers.get(S.modServer);
    replace(statusEl, s ? h('span', null, badge(s.status), ' ', h('span', { class: 'muted small' }, 'telemetry updated ', ageEl(s.lastSuccessMs))) : null);
  }

  const photoUrl = (p, variant) => `/api/servers/${encodeURIComponent(S.modServer)}/photos/${p.photoId}/${variant}`;

  function thumb(p, variant, cls) {
    if (!(variant === 'thumb' ? p.hasThumb : p.hasImage)) return h('div', { class: `${cls} img-missing` }, 'no image');
    const img = h('img', { class: cls, src: photoUrl(p, variant), alt: p.title ? `Photo: ${p.title}` : `Photo ${p.photoId}`, loading: 'lazy', decoding: 'async', referrerpolicy: 'no-referrer' });
    img.addEventListener('error', () => img.replaceWith(h('div', { class: `${cls} img-missing` }, 'image unavailable')), { once: true });
    return img;
  }

  function badges(p) {
    const out = [badge(p.status)];
    if (p.reportCount) out.push(badge('reported', `Reported \u00D7${p.reportCount}`));
    if (p.status === 'approved' && p.reviewed === false) out.push(badge('unreviewed'));
    if (p.exhibited) out.push(h('span', { class: 'chip' }, 'exhibited'));
    return h('div', { class: 'photo-badges' }, out);
  }

  function meta(p) {
    return [
      h('div', { class: 'photo-title', title: p.title || '' }, p.title || h('span', { class: 'muted' }, '(untitled)')),
      h('div', { class: 'muted small' }, p.nickname || `user ${p.userId}`, ' · ', p.category || 'general', ' · #', String(p.photoId)),
      h('div', { class: 'muted small' }, isNum(p.width) ? `${p.width}\u00D7${p.height}` : 'size n/a', ' · ', fmtBytes(p.bytes), ' · ', isNum(p.ts) ? fmtTime(p.ts, true) : NA)
    ];
  }

  function reportsList(p, max) {
    const rs = (p.reports || []);
    if (!rs.length) return null;
    return h('ul', { class: 'reports' }, rs.slice(0, max).map((r) => h('li', null, h('span', { class: 'muted' }, isNum(r.ts) ? `${fmtTime(r.ts, true)} · ` : ''), r.reason || '(no reason)')),
      rs.length > max ? h('li', { class: 'muted' }, `+${rs.length - max} more`) : null);
  }

  function actions(p, after) {
    const st = status.get(p.photoId) || {};
    const busy = !!st.busy;
    const done = st.decision && !st.error;
    const can_ = (d) => !busy && !(done) && !(d === 'approve' && p.status === 'approved' && p.reviewed !== false && !p.reportCount) && !(d === 'reject' && p.status === 'rejected');
    return h('div', { class: 'photo-actions' },
      h('button', { type: 'button', class: 'primary', disabled: !can_('approve'), onclick: () => decide(p, 'approve', after) }, 'Approve'),
      h('button', { type: 'button', disabled: !can_('reject'), onclick: () => decide(p, 'reject', after) }, 'Reject'),
      h('button', { type: 'button', class: 'danger', disabled: busy || done, onclick: () => decide(p, 'delete', after) }, 'Delete'));
  }

  function resultLine(p) {
    const st = status.get(p.photoId);
    if (!st) return null;
    if (st.busy) return h('div', { class: 'muted small' }, `${st.decision}…`);
    if (st.error) return h('div', { class: 'error small', role: 'alert' }, `${st.decision} failed: ${st.error}`);
    return h('div', { class: 'ok-text small' }, `\u2713 ${{ approve: 'Approved', reject: 'Rejected', delete: 'Deleted' }[st.decision]} by you`);
  }

  function card(p) {
    const st = status.get(p.photoId) || {};
    const gone = st.decision && !st.error && !st.busy && !STILL_IN_TAB[S.modTab](st.decision);
    const open = () => openPhoto(p);
    const imgBtn = h('button', { type: 'button', class: 'photo-thumb-btn', 'aria-label': `Open ${p.title || `photo ${p.photoId}`}`, onclick: open }, thumb(p, 'thumb', 'photo-thumb'));
    return h('article', { class: `photo-card card ${gone ? 'is-done' : ''} ${st.busy ? 'is-busy' : ''}`, dataset: { photoId: String(p.photoId) } },
      imgBtn,
      h('div', { class: 'photo-body' }, badges(p), meta(p),
        p.rejectReason ? h('div', { class: 'small' }, h('span', { class: 'muted' }, 'Reject reason: '), p.rejectReason) : null,
        p.moderatedBy ? h('div', { class: 'muted small' }, `Moderated by ${p.moderatedBy}`) : null,
        reportsList(p, 3), resultLine(p), actions(p, rerender)));
  }

  function rerender() {
    if (self.dead) return;
    renderTabs();
    if (errorMsg && !photos.length) { replace(gridEl, h('div', { class: 'empty-state card' }, h('span', { class: 'error' }, errorMsg))); replace(moreEl); return; }
    replace(gridEl, photos.length ? photos.map(card) : h('div', { class: 'empty-state card' }, loading ? 'Loading…' : 'No photos in this queue.'));
    replace(moreEl,
      errorMsg ? h('span', { class: 'error' }, errorMsg) : null,
      nextBefore ? h('button', { type: 'button', disabled: loading, onclick: () => load(false) }, loading ? 'Loading…' : 'Load more') : (photos.length ? h('span', { class: 'muted small' }, `${photos.length} shown · end of list`) : null));
  }

  async function load(reset) {
    if (!S.modServer) { replace(gridEl, h('div', { class: 'empty-state card' }, 'No game servers configured.')); return; }
    const my = ++gen;
    if (reset) { photos = []; nextBefore = null; status.clear(); }
    loading = true; errorMsg = null; rerender();
    try {
      const q = `queue=${encodeURIComponent(S.modTab)}&limit=48${!reset && nextBefore ? `&before=${nextBefore}` : ''}`;
      const r = await api(`/api/servers/${encodeURIComponent(S.modServer)}/photos?${q}`);
      if (my !== gen) return;
      const seen = new Set(photos.map((p) => p.photoId));
      photos = photos.concat((r.photos || []).filter((p) => !seen.has(p.photoId)));
      counts = r.counts || counts; nextBefore = r.nextBefore;
    } catch (e) {
      if (my !== gen) return;
      errorMsg = e.status === 403 ? 'Your role cannot moderate photos.' : `Could not load photos: ${e.message}`;
    } finally { if (my === gen) { loading = false; rerender(); } }
  }

  async function refreshCounts() {
    try { const r = await api(`/api/servers/${encodeURIComponent(S.modServer)}/photos?queue=${encodeURIComponent(S.modTab)}&limit=1`); if (r.counts) { counts = r.counts; renderTabs(); } } catch { /* keep old counts */ }
  }

  async function decide(p, decision, after) {
    const sid = S.modServer;
    const body = { decision };
    if (decision === 'reject') {
      const reason = await rejectDialog(p);
      if (!reason) return;
      body.reason = reason;
    } else if (decision === 'delete') {
      const c = await confirmDialog({ title: `Delete photo #${p.photoId}`, serverId: String(p.photoId), destructive: true,
        summary: `Server: ${sid}\nPhoto: #${p.photoId} “${p.title || ''}” by ${p.nickname || p.userId}\nThe photo is removed for everyone; the file is purged after the retention period.` });
      if (c === null) return;
      body.confirm = c;
    }
    // Optimistic: mark busy immediately, then reflect what the server actually answered.
    status.set(p.photoId, { busy: true, decision });
    after();
    try {
      await api(`/api/servers/${encodeURIComponent(sid)}/photos/${p.photoId}/moderate`, { method: 'POST', body });
      status.set(p.photoId, { decision });
      Object.assign(p, { status: { approve: 'approved', reject: 'rejected', delete: 'deleted' }[decision], reviewed: true, reportCount: 0, reports: [],
        moderatedBy: S.me.username, rejectReason: decision === 'reject' ? body.reason : null });
      if (decision === 'delete') { p.hasThumb = false; p.hasImage = false; }
    } catch (e) {
      status.set(p.photoId, { decision, error: e.status === 404 ? 'photo no longer exists' : e.message });
    }
    if (S.modServer === sid) { after(); refreshCounts(); }
  }

  function openPhoto(p) {
    const dlg = $('#photo-dialog');
    const body = h('div');
    const draw = () => replace(body,
      h('div', { class: 'photo-dialog-head' }, h('h2', { id: 'photo-dialog-title' }, p.title || `Photo #${p.photoId}`),
        h('button', { type: 'button', class: 'ghost', 'aria-label': 'Close', onclick: () => dlg.close() }, '\u2715')),
      h('div', { class: 'photo-dialog-body' },
        h('div', { class: 'photo-large-wrap' }, thumb(p, 'display', 'photo-large')),
        h('div', { class: 'photo-dialog-side' }, badges(p), meta(p),
          kv([['Owner', `${p.nickname || NA} (user ${p.userId})`], ['Status', p.status], ['Reviewed', p.reviewed === false ? 'no' : 'yes'],
            ['Exhibited', p.exhibited ? 'yes' : 'no'], ['Moderated by', p.moderatedBy || '—'], ['Reject reason', p.rejectReason || '—']]),
          h('h3', { style: { marginTop: '12px' } }, `Reports (${p.reportCount || 0})`),
          reportsList(p, 50) || h('div', { class: 'muted small' }, 'No open reports.'),
          resultLine(p), actions(p, () => { draw(); rerender(); }))));
    draw();
    replace(dlg, body);
    dlg.showModal();
  }

  this.onState = () => { renderStatus(); };
  this.unmount = () => { self.dead = true; const d = $('#photo-dialog'); if (d.open) d.close(); };
  renderStatus();
  load(true);
}

boot();
