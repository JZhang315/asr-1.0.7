import type { History, Server, Status } from "./api.ts";
import { Chart } from "./Chart.tsx";
import { ago, clock, count, day, duration, memory, ms, percent } from "./format.ts";
import { busiest, capacityUsed, change, protection, worst } from "./health.ts";
import { Icon, StateIcon, type Severity, type Sign } from "./icons.tsx";
import { Panel } from "./Panel.tsx";
import { CheckRing, GaugeRing } from "./Ring.tsx";
import { WorldMap } from "./WorldMap.tsx";
import type { ReactNode } from "react";
import type { View } from "./App.tsx";

const WORDS: Record<Severity, string> = { good: "All well", info: "", warning: "Needs a look", critical: "Critical" };

interface Props {
  status: Status;
  servers: Server[]; // of the region that was chosen
  region: string;
  onRegion: (region: string) => void;
  history: { data: History | null; stale: boolean };
  regionChoice: ReactNode;
  rangeChoice: ReactNode;
  onView: (view: View, server?: string) => void;
}

export function Overview(props: Props) {
  return (
    <div className="overview">
      <SystemPanel {...props} />
      <NetworkPanel {...props} />
      <SafetyPanel {...props} />
    </div>
  );
}

function SystemPanel({ status, servers, region, onView }: Props) {
  const problems = status.problems.filter((p) => !region || !p.region || p.region === region);
  const state = worst(problems);
  const top = busiest(servers);
  const used = capacityUsed(servers);
  const order = { lost: 0, up: 1, draining: 2 };
  const listed = [...servers].sort((a, b) => order[a.state] - order[b.state] || b.matches / b.capacity - a.matches / a.capacity);
  return (
    <Panel title="System overview" about="Room for matches, and the load of the servers">
      <GaugeRing
        gauges={[
          { name: "Room in use", share: used, text: percent(used), tone: "accent" },
          ...(top
            ? [
                { name: `Network thread of ${top.server}`, share: top.network, text: percent(top.network), tone: "series-1" },
                { name: `Workers of ${top.server}`, share: top.workers, text: percent(top.workers), tone: "series-2" },
              ]
            : []),
        ]}
      >
        <span className="caption">Room in use</span>
        <span className="big">{percent(used)}</span>
        <span className={"verdict " + state}>
          <StateIcon severity={state} />
          {WORDS[state]}
        </span>
      </GaugeRing>
      <p className="note centered">{top ? <>Busiest server: <strong>{top.server}</strong></> : "No server is connected"}</p>
      <dl className="minis">
        <Mini sign="network" tone="series-1" name="Network" value={top ? percent(top.network) : "–"} />
        <Mini sign="workers" tone="series-2" name="Workers" value={top ? percent(top.workers) : "–"} />
        <Mini sign="memory" name="Memory" value={top ? memory(top.memory_mb) : "–"} />
        <Mini sign="clock" name="Waiting" value={top ? ms(top.wait_ms) : "–"} />
      </dl>
      <div className="inset">
        <SubHead title="Match servers" onAll={() => onView("servers")} all={`All ${servers.length}`} />
        {listed.length === 0 && <p className="empty">No match server is connected.</p>}
        <ul className="bars">
          {listed.slice(0, 7).map((s) => (
            <li key={s.server}>
              <button type="button" onClick={() => onView("servers", s.server)}>
                <span className="bar-name">
                  <strong>{s.server}</strong>
                  <small>{s.region}</small>
                </span>
                {s.state === "lost" ? (
                  <span className="bar-state">
                    <StateIcon severity="critical" /> Not connected
                  </span>
                ) : (
                  <span className="bar" role="meter" aria-label={`Room in use on ${s.server}`} aria-valuemin={0} aria-valuemax={100} aria-valuenow={Math.round((100 * s.matches) / s.capacity)}>
                    <span style={{ width: `${Math.min(100, (100 * s.matches) / s.capacity)}%` }} />
                  </span>
                )}
                <span className="figure">{s.state === "lost" ? "" : percent(s.matches / s.capacity)}</span>
              </button>
            </li>
          ))}
        </ul>
      </div>
    </Panel>
  );
}

function NetworkPanel({ status, servers, region, onRegion, history, regionChoice, rangeChoice }: Props) {
  const up = servers.filter((s) => s.state !== "lost");
  const regions = status.regions.filter((r) => !region || r.region === region);
  const queued = regions.reduce((n, r) => n + r.queued, 0);
  const h = history.data;
  const trend = (values: History["online"] | undefined) => {
    const c = values && change(values);
    if (!c || !h) return "Counting since a moment ago";
    return `${c.by > 0 ? "+" : c.by < 0 ? "−" : "±"}${count(Math.abs(c.by))} since ${clock(h.start + c.from * h.step)}`;
  };
  return (
    <Panel title="Regions" about="Where matches run, and their links to the coordinator" tone="both" actions={regionChoice} className="wide">
      <WorldMap regions={status.regions} servers={status.servers} chosen={region} onChoose={onRegion} />
      <dl className="inset stats">
        <Stat sign="players" name="Players online" value={count(status.coordinator.online)} note={region ? "In all regions" : trend(h?.online)} />
        <Stat sign="matches" name="In a match" value={count(up.reduce((n, s) => n + s.players, 0))} note={trend(h?.players)} />
        <Stat sign="queue" name="In the queue" value={count(queued)} note={queued > 0 ? `Longest wait ${duration(Math.max(0, ...regions.map((r) => r.longest_wait_s)))}` : "Nobody is waiting"} />
        <Stat sign="servers" name="Matches" value={count(region ? up.reduce((n, s) => n + s.matches, 0) : status.matches_running)} note={`Room for ${count(regions.reduce((n, r) => n + r.free, 0))} more`} />
      </dl>
      {h ? (
        <Chart
          title="Player activity"
          height={290}
          actions={rangeChoice}
          history={h}
          dimmed={history.stale}
          format={count}
          whole
          series={[
            // Where someone is online is not known until they play, so this line is for all regions only.
            ...(region ? [] : [{ name: "Online", slot: 1 as const, values: h.online }]),
            { name: "In a match", slot: 2, values: h.players },
            { name: "In the queue", slot: 3, values: h.queued },
          ]}
        />
      ) : (
        <p className="empty">Loading…</p>
      )}
    </Panel>
  );
}

function SafetyPanel({ status, onView }: Props) {
  const checks = protection(status.coordinator, status.now / 1000, day);
  const weak = checks.filter((c) => c.state !== "good");
  const events = status.events.filter((e) => e.level !== "info");
  return (
    <Panel title="Protection" about="Of players and their profiles" tone="violet">
      <CheckRing checks={checks}>
        <svg className="shield" viewBox="0 0 64 72" aria-hidden="true">
          <path d="M32 4l26 9v19c0 18-11 30-26 36C17 62 6 50 6 32V13z" />
          <path className="shield-inner" d="M32 20l13 4.5v10c0 9-5.5 15-13 18-7.5-3-13-9-13-18v-10z" />
        </svg>
      </CheckRing>
      <p className="level">
        <span className="caption">Protection</span>
        <strong className={weak.length === 0 ? "" : "weak"}>{weak.length === 0 ? "Complete" : weak.length === 1 ? "1 weak point" : `${weak.length} weak points`}</strong>
      </p>
      <ul className="checks">
        {checks.map((c) => (
          <li key={c.name}>
            <StateIcon severity={c.state} label={c.state === "good" ? "Fine" : "Weak point"} />
            <strong>{c.name}</strong>
            <span>{c.text}</span>
          </li>
        ))}
      </ul>
      <div className="inset">
        <SubHead title="Warnings" onAll={() => onView("events")} all="All events" />
        {events.length === 0 ? (
          <p className="empty">Nothing has gone wrong lately.</p>
        ) : (
          <ul className="alerts">
            {events.slice(0, 7).map((e, i) => (
              <li key={`${e.at}-${i}`}>
                <StateIcon severity={e.level === "error" ? "critical" : "warning"} label={e.level === "error" ? "Error" : "Warning"} />
                <span title={e.text}>{e.text}</span>
                <time dateTime={new Date(e.at).toISOString()}>{ago((status.now - e.at) / 1000)}</time>
              </li>
            ))}
          </ul>
        )}
      </div>
    </Panel>
  );
}

function SubHead({ title, all, onAll }: { title: string; all: string; onAll: () => void }) {
  return (
    <div className="sub-head">
      <h3>{title}</h3>
      <button type="button" className="quiet" onClick={onAll}>
        {all}
      </button>
    </div>
  );
}

function Mini({ sign, tone = "", name, value }: { sign: Sign; tone?: string; name: string; value: string }) {
  return (
    <div className={"mini " + tone}>
      <Icon sign={sign} />
      <dt>{name}</dt>
      <dd>{value}</dd>
    </div>
  );
}

function Stat({ sign, name, value, note }: { sign: Sign; name: string; value: string; note: string }) {
  return (
    <div className="stat">
      <Icon sign={sign} size={26} />
      <dt>{name}</dt>
      <dd>
        <span className="value">{value}</span>
        <span className="note">{note}</span>
      </dd>
    </div>
  );
}
