// Small canvas time-series chart.
//  - 2px lines, ~10% area wash for single-series charts, hairline solid grid, dashed reference lines
//  - missing samples / gaps larger than `gapMs` break the line and are shaded "no data" (never interpolated)
//  - crosshair + tooltip listing every series at the hovered time; keyboard arrows move the crosshair
//  - legend for >= 2 series, table view (<details>) for every chart
import { h, replace, fmtTime, isNum, NA } from './util.js';

function niceStep(range, ticks) {
  const raw = range / Math.max(1, ticks);
  const p = 10 ** Math.floor(Math.log10(raw));
  const m = raw / p;
  return (m <= 1 ? 1 : m <= 2 ? 2 : m <= 2.5 ? 2.5 : m <= 5 ? 5 : 10) * p;
}

function cssVar(el, name) { return getComputedStyle(el).getPropertyValue(name).trim(); }

export class TimeChart {
  /**
   * @param {object} o {title, series:[{key,label,color:'--series-1'}], format(v)->string, axisFormat(v),
   *                    yMin, yMax, refLines:[{value,label}], gapMs, height, area}
   */
  constructor(o) {
    this.o = { height: 180, yMin: 0, area: o.series.length === 1, refLines: [], ...o };
    this.points = []; this.from = 0; this.to = 0; this.hoverIdx = -1;
    this.canvas = h('canvas', { class: 'chart-canvas', tabindex: '0', role: 'img', 'aria-label': `${o.title} chart` });
    this.tip = h('div', { class: 'chart-tip', role: 'status', 'aria-live': 'off' });
    this.tip.hidden = true;
    this.tableBody = h('div');
    this.details = h('details', { class: 'chart-table' }, h('summary', null, 'Table view'), this.tableBody);
    this.details.addEventListener('toggle', () => this.renderTable());
    this.legend = this.o.series.length >= 2
      ? h('div', { class: 'legend' }, this.o.series.map((s) => {
        const key = h('span', { class: 'legend-line' }); key.dataset.color = s.color;
        return h('span', { class: 'legend-item' }, key, s.label);
      })) : null;
    this.titleEl = h('div', { class: 'chart-title' }, this.o.title);
    this.subEl = h('div', { class: 'chart-sub' }, this.o.subtitle || '');
    this.wrap = h('div', { class: 'chart-plot' }, this.canvas, this.tip);
    this.wrap.style.height = `${this.o.height}px`;
    this.el = h('div', { class: 'chart card' }, h('div', { class: 'chart-head' }, h('div', null, this.titleEl, this.subEl), this.legend), this.wrap, this.details);
    this.canvas.addEventListener('pointermove', (e) => this.onMove(e));
    this.canvas.addEventListener('pointerleave', () => { this.hoverIdx = -1; this.tip.hidden = true; this.draw(); });
    this.canvas.addEventListener('keydown', (e) => this.onKey(e));
    this.canvas.addEventListener('blur', () => { this.hoverIdx = -1; this.tip.hidden = true; this.draw(); });
    this.ro = new ResizeObserver(() => this.draw());
    this.ro.observe(this.wrap);
  }

  setSeries(series) { this.o.series = series; }

  setData(points, from, to) {
    this.points = points; this.from = from; this.to = to;
    this.draw();
    if (this.details.open) this.renderTable();
  }

  setSubtitle(t) { this.subEl.textContent = t; }

  destroy() { this.ro.disconnect(); }

  fmt(v) { return isNum(v) ? (this.o.format ? this.o.format(v) : String(Math.round(v * 10) / 10)) : NA; }

  layout() {
    const w = this.wrap.clientWidth, hgt = this.wrap.clientHeight;
    return { w, h: hgt, l: 52, r: 12, t: 8, b: 24 };
  }

  yDomain() {
    let lo = this.o.yMin ?? Infinity, hi = this.o.yMax ?? -Infinity;
    const fixedHi = this.o.yMax !== undefined && this.o.yMax !== null;
    if (!fixedHi) {
      for (const p of this.points) for (const s of this.o.series) { const v = this.val(p, s); if (isNum(v)) { hi = Math.max(hi, v); lo = Math.min(lo, v); } }
      for (const r of this.o.refLines) if (isNum(r.value) && r.value <= hi * 1.6) hi = Math.max(hi, r.value);
      if (!isNum(hi) || hi === -Infinity) hi = 1;
      if (!isNum(lo) || lo === Infinity) lo = 0;
      if (hi <= lo) hi = lo + 1;
      const step = niceStep(hi - lo, 4);
      hi = Math.ceil((hi * 1.05) / step) * step;
    }
    return [lo, hi];
  }

  val(p, s) { if (p.gap) return null; const v = s.get ? s.get(p) : p[s.key]; return isNum(v) ? v : null; }

  draw() {
    const c = this.canvas, L = this.layout();
    if (!L.w || !L.h) return;
    const dpr = window.devicePixelRatio || 1;
    c.width = Math.round(L.w * dpr); c.height = Math.round(L.h * dpr);
    c.style.width = `${L.w}px`; c.style.height = `${L.h}px`;
    const g = c.getContext('2d');
    g.setTransform(dpr, 0, 0, dpr, 0, 0);
    g.clearRect(0, 0, L.w, L.h);
    const ink2 = cssVar(this.el, '--text-secondary'), grid = cssVar(this.el, '--grid'), axis = cssVar(this.el, '--axis');
    const gapFill = cssVar(this.el, '--gap-fill');
    const font = `11px ${cssVar(document.body, '--font') || 'system-ui, sans-serif'}`;
    const [y0, y1] = this.yDomain();
    const pw = L.w - L.l - L.r, ph = L.h - L.t - L.b;
    const from = this.from, to = Math.max(this.to, from + 1);
    const X = (t) => L.l + ((t - from) / (to - from)) * pw;
    const Y = (v) => L.t + ph - ((v - y0) / (y1 - y0)) * ph;
    this.geom = { L, X, Y, pw, ph, from, to };

    // gridlines + y ticks
    g.font = font; g.textBaseline = 'middle'; g.textAlign = 'right'; g.fillStyle = ink2; g.lineWidth = 1;
    const step = niceStep(y1 - y0, 4);
    for (let v = Math.ceil(y0 / step) * step; v <= y1 + 1e-9; v += step) {
      const y = Math.round(Y(v)) + 0.5;
      g.strokeStyle = v === y0 ? axis : grid;
      g.beginPath(); g.moveTo(L.l, y); g.lineTo(L.l + pw, y); g.stroke();
      g.fillText(this.o.axisFormat ? this.o.axisFormat(v) : this.fmt(v), L.l - 6, y);
    }
    // x ticks
    g.textAlign = 'center'; g.textBaseline = 'top';
    const span = to - from;
    const xStep = [60e3, 120e3, 300e3, 600e3, 900e3, 1800e3, 3600e3].find((s) => span / s <= Math.max(2, pw / 90)) || 3600e3;
    for (let t = Math.ceil(from / xStep) * xStep; t <= to; t += xStep) {
      const x = X(t);
      if (x < L.l + 16 || x > L.l + pw - 16) continue;
      g.fillText(new Date(t).toLocaleTimeString(undefined, { hour: '2-digit', minute: '2-digit', hour12: false }), x, L.t + ph + 6);
    }

    // gaps: shade spans with no data (between consecutive good samples further apart than gapMs,
    // from window start to first sample, and from the last sample to now when stale)
    const gapMs = this.o.gapMs || 6000;
    const good = this.points.filter((p) => !p.gap);
    const shade = (a, b) => { if (b - a > gapMs) { g.fillStyle = gapFill; g.fillRect(X(Math.max(a, from)), L.t, X(Math.min(b, to)) - X(Math.max(a, from)), ph); } };
    if (good.length) {
      for (let i = 1; i < good.length; i++) shade(good[i - 1].t, good[i].t);
      shade(good[good.length - 1].t, to);
    } else shade(from, to);

    // reference lines (dashed, secondary ink, labelled with name + number)
    for (const r of this.o.refLines) {
      if (!isNum(r.value) || r.value > y1 || r.value < y0) continue;
      const y = Math.round(Y(r.value)) + 0.5;
      g.save(); g.setLineDash([6, 4]); g.strokeStyle = ink2; g.lineWidth = 1.5;
      g.beginPath(); g.moveTo(L.l, y); g.lineTo(L.l + pw, y); g.stroke(); g.restore();
      g.fillStyle = ink2; g.textAlign = 'right'; g.textBaseline = 'bottom';
      g.fillText(`${r.label} ${this.fmt(r.value)}`, L.l + pw - 2, y - 2);
    }

    // series
    g.save();
    g.beginPath(); g.rect(L.l, L.t - 2, pw, ph + 4); g.clip();
    for (const s of this.o.series) {
      const color = cssVar(this.el, s.color);
      const segs = []; let cur = [];
      let prevT = null;
      for (const p of this.points) {
        const v = this.val(p, s);
        if (v === null || (prevT !== null && p.t - prevT > gapMs)) { if (cur.length) segs.push(cur); cur = []; }
        if (v !== null) cur.push([X(p.t), Y(Math.min(Math.max(v, y0), y1))]);
        if (!p.gap) prevT = p.t;
      }
      if (cur.length) segs.push(cur);
      for (const seg of segs) {
        if (this.o.area) {
          g.globalAlpha = 0.1; g.fillStyle = color;
          g.beginPath(); g.moveTo(seg[0][0], Y(y0));
          for (const [x, y] of seg) g.lineTo(x, y);
          g.lineTo(seg[seg.length - 1][0], Y(y0)); g.closePath(); g.fill();
          g.globalAlpha = 1;
        }
        g.strokeStyle = color; g.lineWidth = 2; g.lineJoin = 'round'; g.lineCap = 'round';
        g.beginPath(); seg.forEach(([x, y], i) => (i ? g.lineTo(x, y) : g.moveTo(x, y)));
        if (seg.length === 1) { g.arc(seg[0][0], seg[0][1], 1.5, 0, Math.PI * 2); }
        g.stroke();
      }
    }
    g.restore();

    // crosshair + markers
    if (this.hoverIdx >= 0 && this.points[this.hoverIdx]) {
      const p = this.points[this.hoverIdx];
      const x = Math.round(X(p.t)) + 0.5;
      g.strokeStyle = axis; g.lineWidth = 1;
      g.beginPath(); g.moveTo(x, L.t); g.lineTo(x, L.t + ph); g.stroke();
      const surface = cssVar(this.el, '--surface-1');
      for (const s of this.o.series) {
        const v = this.val(p, s); if (v === null) continue;
        g.beginPath(); g.arc(X(p.t), Y(v), 4, 0, Math.PI * 2);
        g.fillStyle = cssVar(this.el, s.color); g.strokeStyle = surface; g.lineWidth = 2; g.fill(); g.stroke();
      }
    }
    // legend keys take the series colour (text stays in text ink)
    if (this.legend) for (const k of this.legend.querySelectorAll('.legend-line')) k.style.background = cssVar(this.el, k.dataset.color);
  }

  nearest(t) {
    let best = -1, bd = Infinity;
    this.points.forEach((p, i) => { const d = Math.abs(p.t - t); if (d < bd) { bd = d; best = i; } });
    return best;
  }

  onMove(e) {
    if (!this.geom || !this.points.length) return;
    const rect = this.canvas.getBoundingClientRect();
    const x = e.clientX - rect.left;
    const { L, pw, from, to } = this.geom;
    const t = from + ((x - L.l) / pw) * (to - from);
    this.hoverIdx = this.nearest(t);
    this.showTip();
  }

  onKey(e) {
    if (!this.points.length) return;
    if (e.key === 'ArrowLeft' || e.key === 'ArrowRight') {
      e.preventDefault();
      if (this.hoverIdx < 0) this.hoverIdx = this.points.length - 1;
      else this.hoverIdx = Math.max(0, Math.min(this.points.length - 1, this.hoverIdx + (e.key === 'ArrowLeft' ? -1 : 1)));
      this.showTip();
    } else if (e.key === 'Escape') { this.hoverIdx = -1; this.tip.hidden = true; this.draw(); }
  }

  showTip() {
    const p = this.points[this.hoverIdx];
    if (!p) return;
    this.draw();
    const rows = p.gap
      ? [h('div', { class: 'tip-row muted' }, 'No data (poll failed)')]
      : this.o.series.map((s) => {
        const key = h('span', { class: 'tip-key' }); key.style.background = cssVar(this.el, s.color);
        return h('div', { class: 'tip-row' }, key, h('strong', null, this.fmt(this.val(p, s))), h('span', { class: 'muted' }, s.label));
      });
    replace(this.tip, h('div', { class: 'tip-time' }, fmtTime(p.t, false)), rows);
    this.tip.hidden = false;
    const { X, L } = this.geom;
    const x = X(p.t);
    const tw = this.tip.offsetWidth;
    let left = x + 12;
    if (left + tw > L.w - 4) left = Math.max(0, x - tw - 12);
    this.tip.style.left = `${left}px`;
    this.tip.style.top = `${L.t + 4}px`;
  }

  renderTable() {
    if (!this.details.open) return;
    const rows = this.points.slice(-60).reverse();
    replace(this.tableBody, h('div', { class: 'table-wrap tall' }, h('table', { class: 'data compact' },
      h('thead', null, h('tr', null, h('th', null, 'Time'), this.o.series.map((s) => h('th', { class: 'num' }, s.label)))),
      h('tbody', null, rows.map((p) => h('tr', null, h('td', null, fmtTime(p.t)),
        this.o.series.map((s) => h('td', { class: 'num' }, p.gap ? 'no data' : this.fmt(this.val(p, s))))))))),
    h('div', { class: 'muted small' }, `Latest ${rows.length} samples, newest first.`));
  }
}
