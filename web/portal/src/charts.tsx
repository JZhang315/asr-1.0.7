import { useEffect, useRef, useState, type KeyboardEvent, type PointerEvent, type ReactNode } from "react";
import { n, short } from "./format";

export interface Series { name: string; color: string; values: number[] }

const HEIGHT = 200, LEFT = 44, BOTTOM = 24, TOP = 10;

function useWidth() {
  const ref = useRef<HTMLDivElement>(null);
  const [width, setWidth] = useState(600);
  useEffect(() => {
    if (!ref.current) return;
    const o = new ResizeObserver(([e]) => e && setWidth(Math.max(240, Math.floor(e.contentRect.width))));
    o.observe(ref.current);
    return () => o.disconnect();
  }, []);
  return [ref, width] as const;
}

/** Four or five round steps from zero to at least `max`. */
function scale(max: number): number[] {
  if (max <= 4) return [0, 1, 2, 3, 4];
  const raw = max / 4, mag = 10 ** Math.floor(Math.log10(raw));
  const step = [1, 2, 2.5, 5, 10].map((m) => m * mag).find((s) => s >= raw && Number.isInteger(s)) ?? 10 * mag;
  return Array.from({ length: Math.ceil(max / step) + 1 }, (_, i) => i * step);
}

/** Top corners rounded, square at the baseline. */
function column(x: number, y: number, w: number, h: number, round: boolean) {
  const r = round ? Math.min(4, w / 2, h) : 0;
  return `M${x},${y + h}V${y + r}Q${x},${y} ${x + r},${y}H${x + w - r}Q${x + w},${y} ${x + w},${y + r}V${y + h}Z`;
}

/** Columns per day; several series are stacked. Hover, touch or arrow keys read a day; the table has every value. */
export function Columns({ title, note, labels, series, unit }: { title: string; note?: ReactNode; labels: string[]; series: Series[]; unit: string }) {
  const [box, width] = useWidth();
  const [at, setAt] = useState<number | null>(null);
  const [table, setTable] = useState(false);

  const totals = labels.map((_, i) => series.reduce((s, x) => s + (x.values[i] ?? 0), 0));
  const ticks = scale(Math.max(...totals, 0));
  const top = ticks[ticks.length - 1] ?? 1;
  const plotW = width - LEFT, plotH = HEIGHT - TOP - BOTTOM;
  const band = plotW / Math.max(1, labels.length);
  const bar = Math.max(2, Math.min(24, band - 2));
  const y = (v: number) => TOP + plotH * (1 - v / top);
  const every = Math.ceil(labels.length / Math.max(2, Math.floor(plotW / 64)));

  const point = (e: PointerEvent<SVGSVGElement>) => {
    const x = e.clientX - e.currentTarget.getBoundingClientRect().left - LEFT;
    setAt(x < 0 ? null : Math.min(labels.length - 1, Math.floor(x / band)));
  };
  const key = (e: KeyboardEvent) => {
    const d = e.key === "ArrowRight" ? 1 : e.key === "ArrowLeft" ? -1 : 0;
    if (!d) return;
    e.preventDefault();
    setAt((a) => Math.max(0, Math.min(labels.length - 1, a === null ? labels.length - 1 : a + d)));
  };

  return (
    <figure className="chart">
      <figcaption>
        <div><h3>{title}</h3>{note && <p className="muted">{note}</p>}</div>
        <button className="link" aria-pressed={table} onClick={() => setTable(!table)}>{table ? "Show chart" : "Show table"}</button>
      </figcaption>
      {series.length > 1 && !table && (
        <ul className="legend">{series.map((s) => <li key={s.name}><i style={{ background: s.color }} />{s.name}</li>)}</ul>
      )}
      <div ref={box} className="plot">
        {table ? (
          <div className="scroll"><table>
            <thead><tr><th>Day</th>{series.map((s) => <th key={s.name} className="num">{s.name}</th>)}</tr></thead>
            <tbody>{labels.map((l, i) => <tr key={l}><td>{l}</td>{series.map((s) => <td key={s.name} className="num">{n(s.values[i] ?? 0)}</td>)}</tr>).reverse()}</tbody>
          </table></div>
        ) : (
          <>
            <svg width={width} height={HEIGHT} role="img" tabIndex={0} onKeyDown={key} onBlur={() => setAt(null)}
              aria-label={`${title}. ${n(totals.reduce((a, b) => a + b, 0))} ${unit} in ${labels.length} days. Use the arrow keys to read single days.`}
              onPointerMove={point} onPointerDown={point} onPointerLeave={() => setAt(null)}>
              {ticks.map((t) => (
                <g key={t}>
                  <line x1={LEFT} x2={width} y1={y(t)} y2={y(t)} className={t ? "grid" : "axis"} />
                  <text x={LEFT - 8} y={y(t) + 4} textAnchor="end">{short(t)}</text>
                </g>
              ))}
              {labels.map((l, i) => {
                const x = LEFT + i * band + (band - bar) / 2;
                let base = 0;
                const shown = series.filter((s) => (s.values[i] ?? 0) > 0);
                return (
                  <g key={l} opacity={at === null || at === i ? 1 : 0.45}>
                    {shown.map((s, k) => {
                      const v = s.values[i] ?? 0, y1 = y(base + v), y0 = y(base);
                      base += v;
                      const gap = k > 0 ? 2 : 0;                       // surface gap between stacked parts
                      return <path key={s.name} d={column(x, y1, bar, Math.max(1, y0 - y1 - gap), k === shown.length - 1)} fill={s.color} />;
                    })}
                    {i % every === 0 && <text x={LEFT + (i + 0.5) * band} y={HEIGHT - 6} textAnchor="middle">{l}</text>}
                  </g>
                );
              })}
            </svg>
            {at !== null && (
              <div className="tip" role="status" style={{ left: Math.min(Math.max(LEFT + (at + 0.5) * band, 80), width - 80) }}>
                <span className="muted">{labels[at]}</span>
                {series.map((s) => <div key={s.name}><i style={{ background: s.color }} /><b>{n(s.values[at] ?? 0)}</b> <span>{series.length > 1 ? s.name : unit}</span></div>)}
              </div>
            )}
          </>
        )}
      </div>
    </figure>
  );
}
