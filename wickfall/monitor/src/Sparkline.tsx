import type { Values } from "./api.ts";
import { runs } from "./scale.ts";

/** How a number has been moving, without an axis: the number itself stands beside it. */
export function Sparkline({ values: all, tone }: { values: Values; tone: string }) {
  const values = all.slice(Math.max(0, all.findIndex((v) => v !== null)));
  const top = Math.max(1e-9, ...values.map((v) => v ?? 0));
  const x = (i: number) => (i / Math.max(1, values.length - 1)) * 120;
  const y = (v: number) => 29 - (v / top) * 26;
  return (
    <svg className={"sparkline " + tone} viewBox="0 0 120 32" preserveAspectRatio="none" aria-hidden="true">
      {runs(values).map(([first, last]) => {
        const points = values.slice(first, last + 1).map((v, i) => `${x(first + i).toFixed(1)} ${y(v!).toFixed(1)}`);
        return (
          <g key={first}>
            <path className="area" d={`M${points.join("L")}L${x(last).toFixed(1)} 32L${x(first).toFixed(1)} 32Z`} />
            <path className="line" d={"M" + points.join("L")} vectorEffect="non-scaling-stroke" />
          </g>
        );
      })}
    </svg>
  );
}
