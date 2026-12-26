import { useState } from "react";
import type { LogEvent, Match, Server } from "./api.ts";
import { Confirm } from "./Confirm.tsx";
import { clock, count, duration, memory, ms, percent } from "./format.ts";
import { StateIcon, type Severity } from "./icons.tsx";

/** How full something is, with the number beside it. */
export function Meter({ share, text, warnAt = 0.7, criticalAt = 0.9, label }: { share: number; text: string; warnAt?: number; criticalAt?: number; label: string }) {
  const level = share > criticalAt ? "critical" : share > warnAt ? "warning" : "normal";
  return (
    <div className="meter-cell">
      <div className={"meter " + level} role="meter" aria-label={label} aria-valuemin={0} aria-valuemax={100} aria-valuenow={Math.round(Math.min(1, share) * 100)} aria-valuetext={text}>
        <div style={{ width: `${Math.min(100, share * 100)}%` }} />
      </div>
      <span className="figure">{text}</span>
      {level !== "normal" && <StateIcon severity={level} label={level === "critical" ? "Too high" : "High"} />}
    </div>
  );
}

const STATES: Record<Server["state"], { severity: Severity; text: string }> = {
  up: { severity: "good", text: "Running" },
  draining: { severity: "info", text: "Finishing its matches, takes no new ones" },
  lost: { severity: "critical", text: "Not connected" },
};

export function ServerTable({ servers, chosen, onChoose }: { servers: Server[]; chosen: string | null; onChoose: (server: string | null) => void }) {
  if (servers.length === 0) return <p className="empty">No match server is connected.</p>;
  return (
    <div className="scroll">
      <table>
        <thead>
          <tr>
            <th scope="col">Server</th>
            <th scope="col">Region</th>
            <th scope="col">Matches</th>
            <th scope="col" className="number">Players</th>
            <th scope="col">Network thread</th>
            <th scope="col">Workers</th>
            <th scope="col" className="number">Waiting, 99%</th>
            <th scope="col" className="number">Requests/s</th>
            <th scope="col" className="number">Memory</th>
            <th scope="col" className="number">Up for</th>
          </tr>
        </thead>
        <tbody>
          {servers.map((s) => {
            const state = STATES[s.state];
            const gone = s.state === "lost";
            return (
              <tr key={s.server} className={(chosen === s.server ? "chosen" : "") + (gone ? " gone" : "")}>
                <th scope="row">
                  <button type="button" className="row-button" aria-expanded={chosen === s.server} onClick={() => onChoose(chosen === s.server ? null : s.server)}>
                    <StateIcon severity={state.severity} label={state.text} />
                    <span>
                      {s.server}
                      {s.state !== "up" && <small>{gone ? `Not connected for ${duration(s.heard_s)}` : "Finishing"}</small>}
                    </span>
                  </button>
                </th>
                <td>{s.region}</td>
                <td>
                  <Meter share={s.matches / s.capacity} text={`${count(s.matches)} of ${count(s.capacity)}`} warnAt={0.85} criticalAt={0.99} label="Matches" />
                </td>
                {gone ? (
                  <td colSpan={7}>Nothing known since then</td>
                ) : (
                  <>
                    <td className="number">{count(s.players)}</td>
                    <td>
                      <Meter share={s.network} text={percent(s.network)} label="Network thread" />
                    </td>
                    <td>
                      <Meter share={s.workers} text={percent(s.workers)} warnAt={0.8} criticalAt={0.95} label="Workers" />
                    </td>
                    <td className="number">{ms(s.wait_ms)}</td>
                    <td className="number">{count(s.requests)}</td>
                    <td className="number">{memory(s.memory_mb)}</td>
                    <td className="number">{duration(s.uptime_s)}</td>
                  </>
                )}
              </tr>
            );
          })}
        </tbody>
      </table>
    </div>
  );
}

const PHASES: Record<string, string> = {
  placing: "Finding a server",
  waiting: "Waiting for players",
  preparation: "Preparation",
  combat_init: "Opponents drawn",
  combat: "Combat",
  settlement: "Settlement",
  finished: "Finished",
};
const FIRST_ROWS = 10;

export function MatchTable({ matches, total, onStop }: { matches: Match[]; total: number; onStop?: (match: string) => void }) {
  const [all, setAll] = useState(false);
  const [onlyMissing, setOnlyMissing] = useState(false);
  const missing = (m: Match) => m.phase !== "placing" && m.connected < m.people;
  const wanted = matches.filter((m) => !onlyMissing || missing(m)).sort((a, b) => b.age_s - a.age_s);
  const shown = all ? wanted : wanted.slice(0, FIRST_ROWS);
  return (
    <>
      <label className="check">
        <input type="checkbox" checked={onlyMissing} onChange={(e) => setOnlyMissing(e.target.checked)} />
        Only those with players missing ({matches.filter(missing).length})
      </label>
      {shown.length === 0 ? (
        <p className="empty">{onlyMissing ? "Everyone is connected." : "No match is running."}</p>
      ) : (
        <div className="scroll">
          <table>
            <thead>
              <tr>
                <th scope="col">Match</th>
                <th scope="col">Server</th>
                <th scope="col">Phase</th>
                <th scope="col" className="number">Round</th>
                <th scope="col" className="number">Players connected</th>
                <th scope="col" className="number">Still in, with bots</th>
                <th scope="col" className="number">Watching</th>
                <th scope="col" className="number">Running for</th>
                {onStop && <th scope="col"><span className="hidden">Stop</span></th>}
              </tr>
            </thead>
            <tbody>
              {shown.map((m) => (
                <tr key={m.match}>
                  <th scope="row">
                    <code>{m.match}</code>
                  </th>
                  <td>{m.server || "–"}</td>
                  <td>{PHASES[m.phase] ?? m.phase}</td>
                  <td className="number">{m.round || "–"}</td>
                  <td className="number">
                    {missing(m) && <StateIcon severity="warning" label="Someone is missing" />} {m.connected} of {m.people}
                  </td>
                  <td className="number">{m.alive || "–"}</td>
                  <td className="number">{m.spectators}</td>
                  <td className="number">{duration(m.age_s)}</td>
                  {onStop && (
                    <td>
                      <Confirm label="Stop" question="Stop it without a result?" onConfirm={() => onStop(m.match)} />
                    </td>
                  )}
                </tr>
              ))}
            </tbody>
          </table>
        </div>
      )}
      {wanted.length > FIRST_ROWS && (
        <button type="button" className="quiet" onClick={() => setAll(!all)}>
          {all ? "Show fewer" : `Show all ${wanted.length}`}
        </button>
      )}
      {total > matches.length && <p className="note">The oldest entries of {count(total)}; the list stops at {count(matches.length)}.</p>}
    </>
  );
}

const LEVELS: Record<LogEvent["level"], { severity: Severity; label: string }> = {
  info: { severity: "info", label: "Information" },
  warning: { severity: "warning", label: "Warning" },
  error: { severity: "critical", label: "Error" },
};

export function EventList({ events }: { events: LogEvent[] }) {
  const [everything, setEverything] = useState(false);
  const [all, setAll] = useState(false);
  const wanted = everything ? events : events.filter((e) => e.level !== "info");
  const shown = all ? wanted : wanted.slice(0, FIRST_ROWS);
  return (
    <>
      <label className="check">
        <input type="checkbox" checked={everything} onChange={(e) => setEverything(e.target.checked)} />
        Also everyday events ({events.length - events.filter((e) => e.level !== "info").length})
      </label>
      {shown.length === 0 ? (
        <p className="empty">No warnings.</p>
      ) : (
        <ol className="events">
          {shown.map((e, i) => (
            <li key={`${e.at}-${i}-${e.text}`}>
              <StateIcon severity={LEVELS[e.level].severity} label={LEVELS[e.level].label} />
              <time dateTime={new Date(e.at).toISOString()}>{clock(e.at, true)}</time>
              <span>
                {e.text}
                {e.times > 1 && <small> ({e.times} times)</small>}
              </span>
            </li>
          ))}
        </ol>
      )}
      {wanted.length > FIRST_ROWS && (
        <button type="button" className="quiet" onClick={() => setAll(!all)}>
          {all ? "Show fewer" : `Show all ${wanted.length}`}
        </button>
      )}
    </>
  );
}
