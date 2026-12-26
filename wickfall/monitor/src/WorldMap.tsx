import { useEffect, useState } from "react";
import type { Region, Server } from "./api.ts";
import { count } from "./format.ts";
import { Emblem, StateIcon } from "./icons.tsx";
import { LAND, NORTH, STEP } from "./land.ts";
import { HEIGHT, layLabels, onMap, placeOf, WIDTH, type Places } from "./places.ts";
import { useWidth } from "./useWidth.ts";

// All dots in one path: thousands of elements would be slow to draw.
const DOTS = LAND.map((row, r) =>
  [...row].flatMap((digit, d) =>
    [8, 4, 2, 1].flatMap((bit, b) => {
      if ((parseInt(digit, 16) & bit) === 0) return [];
      const { x, y } = onMap([NORTH - (r + 0.5) * STEP, -180 + (d * 4 + b + 0.5) * STEP]);
      return `M${x} ${y.toFixed(1)}h.01`;
    }),
  ).join(""),
).join("");

function usePlaces(): Places | null {
  const [places, setPlaces] = useState<Places | null>(null);
  useEffect(() => {
    const none: Places = { coordinator: null, regions: {} };
    fetch("/places.json").then(async (r) => (r.ok ? ((await r.json()) as Places) : none)).then(setPlaces, () => setPlaces(none));
  }, []);
  return places;
}

/** Every region with its players, and its link to the coordinator. Click one to see only that. */
export function WorldMap({ regions, servers, chosen, onChoose }: { regions: Region[]; servers: Server[]; chosen: string; onChoose: (region: string) => void }) {
  const [box, width] = useWidth<HTMLDivElement>();
  const places = usePlaces();
  const all = regions.map((r) => {
    const here = servers.filter((s) => s.region === r.region);
    const lost = here.filter((s) => s.state === "lost").length;
    return { ...r, players: here.reduce((n, s) => n + (s.state === "lost" ? 0 : s.players), 0), lost, down: lost === here.length, place: places && placeOf(r.region, places) };
  });
  const known = all.flatMap((r) => (r.place ? [{ ...r, ...onMap(r.place) }] : []));
  const unknown = places ? all.filter((r) => !r.place) : [];
  const home = places?.coordinator ? onMap(places.coordinator) : { x: WIDTH / 2, y: HEIGHT - 6 };
  const scale = width / WIDTH;
  const most = Math.max(1, ...known.map((r) => r.players));
  const text = (r: (typeof all)[number]) => (r.down ? "not connected" : `${count(r.players)} ${r.players === 1 ? "player" : "players"}`);
  const small = innerWidth <= 640; // where only the names are shown, see styles.css
  const [homeSide, ...sides] = layLabels(
    [{ x: home.x * scale, y: home.y * scale, w: 100, h: 16, gap: 22 }, ...known.map((r) => ({ x: r.x * scale, y: r.y * scale, ...(small ? { w: r.region.length * 7.5, h: 18 } : { w: Math.max(r.region.length * 8.5, text(r).length * 7) + (r.lost > 0 ? 20 : 0), h: 34 }) }))],
    { width, height: HEIGHT * scale },
  );
  const percent = (n: number, of: number) => `${(n / of) * 100}%`;

  return (
    <>
      <div ref={box} className="world" style={{ aspectRatio: `${WIDTH} / ${HEIGHT}` }}>
        <svg viewBox={`0 0 ${WIDTH} ${HEIGHT}`} aria-hidden="true">
          <defs>
            <linearGradient id="land" gradientUnits="userSpaceOnUse" x1="0" y1="0" x2={WIDTH} y2="0">
              <stop offset="0.1" stopColor="#1d62c9" />
              <stop offset="0.5" stopColor="#2f63d6" />
              <stop offset="0.9" stopColor="#7a3fd0" />
            </linearGradient>
          </defs>
          <path className="land" d={DOTS} stroke="url(#land)" />
        </svg>
        {/* On its own, so that what moves does not have the whole map drawn again. */}
        <svg className="links" viewBox={`0 0 ${WIDTH} ${HEIGHT}`} aria-hidden="true">
          {known.map((r) => {
            const lift = Math.min(60, Math.hypot(r.x - home.x, r.y - home.y) * 0.32);
            const d = `M${home.x} ${home.y}Q${(r.x + home.x) / 2} ${Math.min(r.y, home.y) + Math.abs(r.y - home.y) / 2 - lift} ${r.x} ${r.y}`;
            return (
              <g key={r.region} className={"link" + (r.down ? " down" : "") + (chosen && chosen !== r.region ? " aside" : "")}>
                <path d={d} vectorEffect="non-scaling-stroke" />
                {!r.down && r.players > 0 && <path className="flow" d={d} pathLength={100} vectorEffect="non-scaling-stroke" />}
              </g>
            );
          })}
        </svg>
        {known.map((r, i) => (
          <button
            key={r.region}
            type="button"
            className={`region ${sides[i]}` + (r.down ? " down" : "") + (chosen && chosen !== r.region ? " aside" : "")}
            style={{ left: percent(r.x, WIDTH), top: percent(r.y, HEIGHT) }}
            aria-pressed={chosen === r.region}
            onClick={() => onChoose(chosen === r.region ? "" : r.region)}
          >
            <span className="region-dot" style={{ width: 12 + 16 * Math.sqrt(r.players / most), height: 12 + 16 * Math.sqrt(r.players / most) }} />
            <span className="region-name">
              <strong>
                {r.lost > 0 && <StateIcon severity={r.down ? "critical" : "warning"} label="A server is not connected" />}
                {r.region}
              </strong>
              <small>{text(r)}</small>
            </span>
          </button>
        ))}
        <span className={"home " + homeSide} style={{ left: percent(home.x, WIDTH), top: percent(home.y, HEIGHT) }}>
          <Emblem size={36} />
          <span>Coordinator</span>
        </span>
      </div>
      {unknown.length > 0 && (
        <p className="note row">
          Not on the map, see <code>places.json</code>:
          {unknown.map((r) => (
            <button key={r.region} type="button" className="chip" aria-pressed={chosen === r.region} onClick={() => onChoose(chosen === r.region ? "" : r.region)}>
              <strong>{r.region}</strong> {text(r)}
            </button>
          ))}
        </p>
      )}
    </>
  );
}
