import { useId, useState, type KeyboardEvent, type PointerEvent, type ReactNode } from "react";
import type { History, Values } from "./api.ts";
import { clock } from "./format.ts";
import { lastKnown, runs, ticks, timeTicks } from "./scale.ts";
import { useWidth } from "./useWidth.ts";

export interface Series {
  name: string;
  slot: 1 | 2 | 3; // colour; belongs to what is shown, never to its rank
  values: Values;
}

interface Props {
  title: string;
  note?: ReactNode;
  actions?: ReactNode;
  history: History;
  series: Series[];
  format: (v: number) => string;
  tick?: (v: number) => string; // for the axis, if different
  whole?: boolean; // only whole numbers on the axis
  top?: number; // the axis reaches at least this far
  limit?: { name: string; value: number };
  dimmed?: boolean;
  height?: number;
}

const PLOT = { top: 12, bottom: 24, left: 56, right: 12 };

export function Chart({ title, note, actions, history, series, format, tick = format, whole, top = 0, limit, dimmed, height: HEIGHT = 190 }: Props) {
  const [box, width] = useWidth<HTMLDivElement>();
  const [pointed, setPointed] = useState<number | null>(null);
  const [asTable, setAsTable] = useState(false);
  const titleId = useId();

  const length = series[0]?.values.length ?? 0;
  const known = series.flatMap((s) => s.values).filter((v) => v !== null);
  const yTicks = ticks(Math.max(top, limit?.value ?? 0, ...known), 4, whole);
  const yMax = yTicks.at(-1)!;
  const plotWidth = Math.max(1, width - PLOT.left - PLOT.right);
  const plotHeight = HEIGHT - PLOT.top - PLOT.bottom;
  // A value belongs to the whole step it was measured in; it is drawn in the middle of it.
  const x = (i: number) => PLOT.left + ((i + 0.5) / length) * plotWidth;
  const y = (v: number) => PLOT.top + plotHeight * (1 - v / yMax);
  const at = (i: number) => history.start + i * history.step;
  const end = at(length);
  const xOfTime = (t: number) => PLOT.left + ((t - history.start) / (end - history.start)) * plotWidth;

  const isKnown = (i: number) => series.some((s) => s.values[i] != null);
  const point = (i: number | null) => setPointed(i === null ? null : Math.max(0, Math.min(length - 1, i)));
  const onPointerMove = (e: PointerEvent<SVGSVGElement>) =>
    point(Math.floor(((e.clientX - e.currentTarget.getBoundingClientRect().left - PLOT.left) / plotWidth) * length));
  const onKeyDown = (e: KeyboardEvent) => {
    const step = { ArrowLeft: -1, ArrowRight: 1, PageUp: -10, PageDown: 10 }[e.key];
    if (e.key === "Escape") return point(null);
    if (step === undefined) return;
    e.preventDefault();
    const from = pointed ?? series[0]!.values.findLastIndex((v) => v !== null);
    point(from + (pointed === null ? 0 : step));
  };

  const path = (values: Values, first: number, last: number) => {
    let d = "";
    for (let i = first; i <= last; i++) d += `${i === first ? "M" : "L"}${x(i).toFixed(1)} ${y(values[i]!).toFixed(1)}`;
    return d;
  };

  const tooltipLeft = pointed === null ? 0 : x(pointed);
  return (
    <figure className={"chart" + (dimmed ? " dimmed" : "")} aria-labelledby={titleId}>
      <figcaption>
        <h3 id={titleId}>{title}</h3>
        <div className="row">
          <button type="button" className="quiet" aria-pressed={asTable} onClick={() => setAsTable(!asTable)}>
            {asTable ? "Show chart" : "Show table"}
          </button>
          {actions}
        </div>
      </figcaption>
      {note && <p className="note">{note}</p>}
      {series.length > 1 && (
        <ul className="legend">
          {series.map((s) => (
            <li key={s.name}>
              <span className={"line-key series-" + s.slot} />
              {s.name}
            </li>
          ))}
        </ul>
      )}
      <div ref={box} className="plot">
        {asTable ? (
          <ChartTable height={HEIGHT} at={at} step={history.step} series={series} format={format} limit={limit} />
        ) : known.length === 0 ? (
          <p className="empty" style={{ height: HEIGHT }}>
            Nothing recorded yet in this time.
          </p>
        ) : (
          width > 0 && (
            <>
              <svg
                width={width}
                height={HEIGHT}
                role="img"
                aria-label={`${title}. ${series.map((s) => `${s.name}: now ${format(lastKnown(s.values) ?? 0)}`).join(", ")}. Use the arrow keys to read values.`}
                tabIndex={0}
                onPointerMove={onPointerMove}
                onPointerLeave={() => point(null)}
                onKeyDown={onKeyDown}
                onBlur={() => point(null)}
              >
                {yTicks.map((v) => (
                  <g key={v}>
                    <line className={v === 0 ? "baseline" : "grid"} x1={PLOT.left} x2={width - PLOT.right} y1={y(v)} y2={y(v)} />
                    <text className="tick" x={PLOT.left - 8} y={y(v)} dy="0.32em" textAnchor="end">
                      {tick(v)}
                    </text>
                  </g>
                ))}
                {timeTicks(history.start, end, plotWidth < 420 ? 3 : 5).map((t) => (
                  <text key={t} className="tick" x={xOfTime(t)} y={HEIGHT - 6} textAnchor={xOfTime(t) > width - 20 ? "end" : "middle"}>
                    {clock(t)}
                  </text>
                ))}
                {limit && (
                  <g>
                    <line className="limit" x1={PLOT.left} x2={width - PLOT.right} y1={y(limit.value)} y2={y(limit.value)} />
                    <text className="tick" x={width - PLOT.right} y={y(limit.value) + (y(limit.value) < PLOT.top + 14 ? 15 : -5)} textAnchor="end">
                      {limit.name} {format(limit.value)}
                    </text>
                  </g>
                )}
                {pointed !== null && <line className="crosshair" x1={x(pointed)} x2={x(pointed)} y1={PLOT.top} y2={PLOT.top + plotHeight} />}
                {series.map((s) => (
                  <g key={s.name} className={"series-" + s.slot}>
                    {runs(s.values).map(([first, last]) => (
                      <g key={first}>
                        {series.length === 1 && <path className="area" d={`${path(s.values, first, last)}L${x(last)} ${y(0)}L${x(first)} ${y(0)}Z`} />}
                        {first === last ? <circle className="dot" cx={x(first)} cy={y(s.values[first]!)} r="2" /> : <path className="line" d={path(s.values, first, last)} />}
                      </g>
                    ))}
                    {pointed !== null && s.values[pointed] != null && <circle className="marker" cx={x(pointed)} cy={y(s.values[pointed]!)} r="5" />}
                  </g>
                ))}
              </svg>
              {pointed !== null && (
                <div className={"tooltip" + (tooltipLeft > width / 2 ? " left" : "")} style={{ left: tooltipLeft, top: PLOT.top }} role="status">
                  <div className="when">{clock(at(pointed), history.step < 60_000)}</div>
                  {isKnown(pointed) ? (
                    series.map((s) => (
                      <div key={s.name} className="row">
                        <span className={"line-key series-" + s.slot} />
                        <strong>{s.values[pointed] == null ? "–" : format(s.values[pointed]!)}</strong>
                        <span>{s.name}</span>
                      </div>
                    ))
                  ) : (
                    <div className="row">Nothing recorded</div>
                  )}
                  {limit && (
                    <div className="row">
                      <span className="line-key limit-key" />
                      <strong>{format(limit.value)}</strong>
                      <span>{limit.name}</span>
                    </div>
                  )}
                </div>
              )}
            </>
          )
        )}
      </div>
    </figure>
  );
}

function ChartTable({ height, at, step, series, format, limit }: { height: number; at: (i: number) => number; step: number } & Pick<Props, "series" | "format" | "limit">) {
  const rows = series[0]!.values.map((_, i) => i).filter((i) => series.some((s) => s.values[i] != null));
  return (
    <div className="scroll" style={{ height }} tabIndex={0}>
      <table>
        <thead>
          <tr>
            <th scope="col">Time</th>
            {series.map((s) => (
              <th scope="col" key={s.name} className="number">
                {s.name}
              </th>
            ))}
            {limit && <th scope="col" className="number">{limit.name}</th>}
          </tr>
        </thead>
        <tbody>
          {rows.reverse().map((i) => (
            <tr key={i}>
              <td>{clock(at(i), step < 60_000)}</td>
              {series.map((s) => (
                <td key={s.name} className="number">
                  {s.values[i] == null ? "–" : format(s.values[i]!)}
                </td>
              ))}
              {limit && <td className="number">{format(limit.value)}</td>}
            </tr>
          ))}
        </tbody>
      </table>
    </div>
  );
}
