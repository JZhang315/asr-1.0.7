// Shared DOM + formatting helpers. All untrusted strings are inserted via textContent.

export function h(tag, attrs, ...children) {
  const el = document.createElement(tag);
  if (attrs) {
    for (const [k, v] of Object.entries(attrs)) {
      if (v === null || v === undefined || v === false) continue;
      if (k === 'class') el.className = v;
      else if (k === 'dataset') Object.assign(el.dataset, v);
      else if (k.startsWith('on') && typeof v === 'function') el.addEventListener(k.slice(2), v);
      else if (k === 'style' && typeof v === 'object') Object.assign(el.style, v);
      else if (k === 'value') el.value = v;
      else if (k === 'checked' || k === 'disabled' || k === 'selected') el[k] = !!v;
      else el.setAttribute(k, v === true ? '' : String(v));
    }
  }
  append(el, children);
  return el;
}

function append(el, children) {
  for (const c of children) {
    if (c === null || c === undefined || c === false) continue;
    if (Array.isArray(c)) append(el, c);
    else if (c instanceof Node) el.appendChild(c);
    else el.appendChild(document.createTextNode(String(c)));
  }
}

export function clear(el) { while (el.firstChild) el.removeChild(el.firstChild); return el; }
export function replace(el, ...children) { clear(el); append(el, children); return el; }

export const NA = 'n/a';
export const isNum = (v) => typeof v === 'number' && Number.isFinite(v);

export function fmtNum(v, digits = 0) {
  if (!isNum(v)) return NA;
  return v.toLocaleString(undefined, { maximumFractionDigits: digits, minimumFractionDigits: digits });
}
export function fmtCompact(v) {
  if (!isNum(v)) return NA;
  const a = Math.abs(v);
  if (a >= 1e9) return (v / 1e9).toFixed(1) + 'B';
  if (a >= 1e6) return (v / 1e6).toFixed(1) + 'M';
  if (a >= 1e4) return (v / 1e3).toFixed(1) + 'K';
  return fmtNum(v, a < 10 && !Number.isInteger(v) ? 1 : 0);
}
export const fmtPct = (v, d = 1) => (isNum(v) ? `${fmtNum(v, d)}%` : NA);
export const fmtMs = (v, d = 0) => (isNum(v) ? `${fmtNum(v, d)} ms` : NA);

export function fmtBytes(v, d = 1) {
  if (!isNum(v)) return NA;
  const u = ['B', 'KB', 'MB', 'GB', 'TB'];
  let i = 0, x = v;
  while (Math.abs(x) >= 1024 && i < u.length - 1) { x /= 1024; i++; }
  return `${x.toFixed(i === 0 ? 0 : d)} ${u[i]}`;
}
export const fmtRate = (v) => (isNum(v) ? `${fmtBytes(v)}/s` : NA);

export function fmtDuration(sec) {
  if (!isNum(sec)) return NA;
  sec = Math.max(0, Math.floor(sec));
  const d = Math.floor(sec / 86400), hh = Math.floor((sec % 86400) / 3600), m = Math.floor((sec % 3600) / 60), s = sec % 60;
  if (d) return `${d}d ${hh}h`;
  if (hh) return `${hh}h ${m}m`;
  if (m) return `${m}m ${s}s`;
  return `${s}s`;
}

export function fmtAge(ms) {
  if (!isNum(ms)) return 'never';
  const s = Math.max(0, Math.round(ms / 1000));
  if (s < 60) return `${s} s ago`;
  if (s < 3600) return `${Math.floor(s / 60)} min ${s % 60} s ago`;
  return `${fmtDuration(s)} ago`;
}

export function fmtTime(ms, withDate = false) {
  if (!isNum(ms)) return NA;
  const d = new Date(ms);
  const t = d.toLocaleTimeString(undefined, { hour12: false });
  return withDate ? `${d.toLocaleDateString()} ${t}` : t;
}

export function fmtIso(iso) { const t = Date.parse(iso); return isNum(t) ? fmtTime(t, true) : String(iso ?? NA); }

/** Status metadata: icon + label are always shown with the color. */
export const STATUS = {
  online: { icon: '\u25CF', label: 'Online', cls: 'st-good' },
  maintenance: { icon: '\u25B2', label: 'Maintenance', cls: 'st-warning' },
  stale: { icon: '\u25D4', label: 'Stale', cls: 'st-serious' },
  offline: { icon: '\u2716', label: 'Offline', cls: 'st-critical' },
  unknown: { icon: '\u25CB', label: 'Waiting', cls: 'st-neutral' },
  closed: { icon: '\u2716', label: 'Closed', cls: 'st-critical' },
  available: { icon: '\u25CF', label: 'Available', cls: 'st-good' },
  full: { icon: '\u25B2', label: 'Full', cls: 'st-warning' },
  critical: { icon: '\u2716', label: 'Critical', cls: 'st-critical' },
  warning: { icon: '\u25B2', label: 'Warning', cls: 'st-warning' },
  resolved: { icon: '\u2713', label: 'Resolved', cls: 'st-good' },
  good: { icon: '\u25CF', label: 'Good', cls: 'st-good' },
  fair: { icon: '\u25D1', label: 'Fair', cls: 'st-warning' },
  poor: { icon: '\u25B2', label: 'Poor', cls: 'st-serious' },
  bad: { icon: '\u2716', label: 'Bad', cls: 'st-critical' },
  // photo moderation (PROTOCOL.md §5.9)
  pending: { icon: '\u25B2', label: 'Pending', cls: 'st-warning' },
  approved: { icon: '\u2713', label: 'Approved', cls: 'st-good' },
  rejected: { icon: '\u2716', label: 'Rejected', cls: 'st-critical' },
  deleted: { icon: '\u2716', label: 'Deleted', cls: 'st-neutral' },
  reported: { icon: '\u2691', label: 'Reported', cls: 'st-serious' },
  unreviewed: { icon: '\u25CB', label: 'Unreviewed', cls: 'st-neutral' },
  uploading: { icon: '\u25D4', label: 'Uploading', cls: 'st-neutral' },
  processing: { icon: '\u25D4', label: 'Processing', cls: 'st-neutral' },
  failed: { icon: '\u2716', label: 'Failed', cls: 'st-critical' }
};

export function badge(status, labelOverride) {
  const m = STATUS[status] || { icon: '\u25CB', label: String(status ?? NA), cls: 'st-neutral' };
  return h('span', { class: `badge ${m.cls}` }, h('span', { class: 'badge-icon', 'aria-hidden': 'true' }, m.icon), labelOverride || m.label);
}

/** Meter: fill colour carries severity; the track is a lighter step of the same ramp. */
export function meter(percent, { warn = 80, crit = 90, label } = {}) {
  const ok = isNum(percent);
  const p = ok ? Math.max(0, Math.min(100, percent)) : 0;
  const sev = !ok ? 'na' : percent >= crit ? 'crit' : percent >= warn ? 'warn' : 'ok';
  const fill = h('div', { class: `meter-fill meter-${sev}` });
  fill.style.width = `${p}%`;
  return h('div', { class: `meter meter-track-${sev}`, role: 'meter', 'aria-valuemin': 0, 'aria-valuemax': 100,
    'aria-valuenow': ok ? Math.round(p) : null, 'aria-label': label || 'usage' }, fill);
}

/**
 * Sortable table. columns: [{key, label, num?, get?(row) -> sort value, render?(row) -> Node|string, cls?}]
 * sortState: {key, dir} object owned by caller (persisted across re-renders).
 */
export function table(columns, rows, sortState, onSort, { empty = 'No data', maxRows = 1000, caption } = {}) {
  const get = (c, r) => (c.get ? c.get(r) : r[c.key]);
  let data = rows.slice();
  if (sortState && sortState.key) {
    const c = columns.find((x) => x.key === sortState.key);
    if (c) {
      const dir = sortState.dir === 'desc' ? -1 : 1;
      data.sort((a, b) => {
        const va = get(c, a), vb = get(c, b);
        if (va === vb) return 0;
        if (va === null || va === undefined) return 1;
        if (vb === null || vb === undefined) return -1;
        return (typeof va === 'number' && typeof vb === 'number' ? va - vb : String(va).localeCompare(String(vb))) * dir;
      });
    }
  }
  const truncated = data.length > maxRows;
  if (truncated) data = data.slice(0, maxRows);
  const thead = h('thead', null, h('tr', null, columns.map((c) => {
    const active = sortState && sortState.key === c.key;
    const sortable = !!onSort && c.sortable !== false;
    return h('th', { class: `${c.num ? 'num' : ''} ${sortable ? 'sortable' : ''}`, scope: 'col',
      'aria-sort': active ? (sortState.dir === 'desc' ? 'descending' : 'ascending') : null },
    sortable ? h('button', { type: 'button', class: 'th-btn', onclick: () => {
      const dir = active && sortState.dir === 'asc' ? 'desc' : active && sortState.dir === 'desc' ? 'asc' : (c.num ? 'desc' : 'asc');
      onSort({ key: c.key, dir });
    } }, c.label, h('span', { class: 'sort-ind', 'aria-hidden': 'true' }, active ? (sortState.dir === 'desc' ? ' \u25BC' : ' \u25B2') : '')) : c.label);
  })));
  const tbody = h('tbody', null, data.length ? data.map((r) => h('tr', null, columns.map((c) => {
    const v = c.render ? c.render(r) : get(c, r);
    return h('td', { class: `${c.num ? 'num' : ''} ${c.cls || ''}` }, v === null || v === undefined ? NA : v);
  }))) : h('tr', null, h('td', { colspan: columns.length, class: 'empty' }, empty)));
  return h('div', { class: 'table-wrap' },
    h('table', { class: 'data' }, caption ? h('caption', null, caption) : null, thead, tbody),
    truncated ? h('div', { class: 'muted small' }, `Showing first ${maxRows} of ${rows.length} rows`) : null);
}

export function kv(pairs) {
  return h('dl', { class: 'kv' }, pairs.filter(Boolean).map(([k, v]) => [h('dt', null, k), h('dd', null, v === null || v === undefined ? NA : v)]));
}

export function tile(label, value, sub) {
  return h('div', { class: 'tile' }, h('div', { class: 'tile-label' }, label), h('div', { class: 'tile-value' }, value ?? NA), sub ? h('div', { class: 'tile-sub' }, sub) : null);
}
