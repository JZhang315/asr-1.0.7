import type { ReactNode } from "react";

const SIZE = 260;
const MIDDLE = SIZE / 2;

function arc(radius: number, from: number, to: number): string {
  const at = (share: number) => {
    const angle = share * 2 * Math.PI - Math.PI / 2;
    return `${(MIDDLE + radius * Math.cos(angle)).toFixed(2)} ${(MIDDLE + radius * Math.sin(angle)).toFixed(2)}`;
  };
  // A full circle has no beginning and end, so it is drawn in two halves.
  if (to - from >= 0.9999) return `M${at(from)}A${radius} ${radius} 0 1 1 ${at(from + 0.5)}A${radius} ${radius} 0 1 1 ${at(from)}`;
  return `M${at(from)}A${radius} ${radius} 0 ${to - from > 0.5 ? 1 : 0} 1 ${at(to)}`;
}

function Dial({ children }: { children: ReactNode }) {
  return (
    <>
      <circle className="dial-line" cx={MIDDLE} cy={MIDDLE} r={126} />
      <circle className="dial-ticks" cx={MIDDLE} cy={MIDDLE} r={117} pathLength={120} />
      {children}
    </>
  );
}

/** Turns as a picture of its own, which costs next to nothing. */
function Marks() {
  return (
    <svg className="turning" viewBox={`0 0 ${SIZE} ${SIZE}`} aria-hidden="true">
      <path className="dial-mark" d={arc(126, 0.02, 0.14)} />
      <path className="dial-mark" d={arc(126, 0.52, 0.6)} />
    </svg>
  );
}

export interface Gauge {
  name: string;
  share: number;
  text: string;
  tone: string; // class with the colour
}

/** Up to three shares, one inside the other. The outer one is what the number in the middle says. */
export function GaugeRing({ gauges, children }: { gauges: Gauge[]; children: ReactNode }) {
  return (
    <div className="ring">
      <svg viewBox={`0 0 ${SIZE} ${SIZE}`} role="img" aria-label={gauges.map((g) => `${g.name}: ${g.text}`).join(", ")}>
        <Dial>
          {gauges.map((g, i) => {
            const radius = i === 0 ? 103 : 103 - 9 - i * 11;
            const share = Math.max(0, Math.min(1, g.share));
            return (
              <g key={g.name} className={"gauge " + g.tone + (i === 0 ? " main" : "")}>
                <circle className="gauge-track" cx={MIDDLE} cy={MIDDLE} r={radius} />
                {share > 0.001 && <path className="gauge-fill" d={arc(radius, 0, share)} />}
                <title>{`${g.name}: ${g.text}`}</title>
              </g>
            );
          })}
        </Dial>
      </svg>
      <Marks />
      <div className="ring-middle">{children}</div>
    </div>
  );
}

/** One piece of the circle for each check: lit if it is fine. */
export function CheckRing({ checks, children }: { checks: { name: string; state: string }[]; children: ReactNode }) {
  const gap = 0.012;
  return (
    <div className="ring">
      <svg viewBox={`0 0 ${SIZE} ${SIZE}`} aria-hidden="true">
        <Dial>
          {checks.map((c, i) => (
            <path key={c.name} className={"check-arc " + c.state} d={arc(100, i / checks.length + gap, (i + 1) / checks.length - gap)} />
          ))}
        </Dial>
      </svg>
      <Marks />
      <div className="ring-middle">{children}</div>
    </div>
  );
}
