import { useEffect, useState, type FormEvent, type ReactNode } from "react";
import { get, WrongKey, type History, type Problem, type Server, type Status } from "./api.ts";
import { Chart } from "./Chart.tsx";
import { Confirm } from "./Confirm.tsx";
import { DeskSections, useOperator, type Operator } from "./Desk.tsx";
import { clock, count, date, day, duration, memory, ms, msTick, percent } from "./format.ts";
import { Emblem, Icon, StateIcon, type Sign } from "./icons.tsx";
import { Overview } from "./Overview.tsx";
import { Panel } from "./Panel.tsx";
import { Sparkline } from "./Sparkline.tsx";
import { EventList, MatchTable, ServerTable } from "./Tables.tsx";
import { useHistory, useStatus, type Range } from "./useMonitor.ts";

const KEY = "wickfall-monitor-key";

export type View = "dashboard" | "servers" | "matches" | "events" | "operators";
const VIEWS: { view: View; name: string; sign: Sign }[] = [
  { view: "dashboard", name: "Dashboard", sign: "dashboard" },
  { view: "servers", name: "Servers", sign: "servers" },
  { view: "matches", name: "Matches", sign: "matches" },
  { view: "events", name: "Events", sign: "events" },
  { view: "operators", name: "Operators", sign: "operators" },
];

export function App() {
  // For this tab only: closing it forgets the key.
  const [key, setKey] = useState(() => sessionStorage.getItem(KEY));
  const [refused, setRefused] = useState(false);
  const signOut = (wasRefused: boolean) => {
    sessionStorage.removeItem(KEY);
    setRefused(wasRefused);
    setKey(null);
  };
  if (key === null)
    return (
      <KeyForm
        refused={refused}
        onKey={(k) => {
          sessionStorage.setItem(KEY, k);
          setKey(k);
        }}
      />
    );
  return <Monitor accessKey={key} onSignOut={() => signOut(false)} onWrongKey={() => signOut(true)} />;
}

function KeyForm({ refused, onKey }: { refused: boolean; onKey: (key: string) => void }) {
  const [typed, setTyped] = useState("");
  const [problem, setProblem] = useState(refused ? "The key is no longer accepted." : "");
  const [checking, setChecking] = useState(false);
  const submit = async (e: FormEvent) => {
    e.preventDefault();
    setChecking(true);
    setProblem("");
    try {
      await get<Status>("/api/status", typed.trim());
      onKey(typed.trim());
    } catch (error) {
      setProblem(error instanceof WrongKey ? "That is not the key." : "The coordinator does not answer. Is it running?");
      setChecking(false);
    }
  };
  return (
    <main className="key-form">
      <Panel tone="both">
        <form onSubmit={submit}>
          <Emblem size={72} />
          <h1>Wickfall monitor</h1>
          <label htmlFor="key">Monitor key</label>
          <input id="key" type="password" autoComplete="current-password" autoFocus value={typed} onChange={(e) => setTyped(e.target.value)} aria-describedby="key-help" />
          <p id="key-help" className="note">
            It is what the coordinator was started with as <code>WICKFALL_MONITOR_KEY</code>, or <code>WICKFALL_ADMIN_KEY</code> to
            change something, too.
          </p>
          <p role="alert" className="problem">
            {problem}
          </p>
          <button type="submit" disabled={checking || typed.trim() === ""}>
            {checking ? "Checking…" : "Open"}
          </button>
        </form>
      </Panel>
    </main>
  );
}

/** The view is part of the address, so that the browser's back button and reloading work. */
function useView(): [View, (view: View) => void] {
  const read = () => VIEWS.find((v) => "#" + v.view === location.hash)?.view ?? "dashboard";
  const [view, setView] = useState<View>(read);
  useEffect(() => {
    const onChange = () => setView(read());
    addEventListener("hashchange", onChange);
    return () => removeEventListener("hashchange", onChange);
  }, []);
  return [
    view,
    (next) => {
      location.hash = next;
      scrollTo({ top: 0 });
    },
  ];
}

function Monitor({ accessKey, onSignOut, onWrongKey }: { accessKey: string; onSignOut: () => void; onWrongKey: () => void }) {
  const [wanted, setView] = useView();
  const [region, setRegion] = useState("");
  const [range, setRange] = useState<Range>(900);
  const [chosen, setChosen] = useState<string | null>(null);
  const status = useStatus(accessKey, onWrongKey);
  const history = useHistory(accessKey, range, { region }, onWrongKey);
  const operator = useOperator(accessKey, onWrongKey);
  const s = status.data;

  if (!s) return <main className="waiting">{status.error ? "The coordinator does not answer. Trying again…" : "Loading…"}</main>;
  const views = VIEWS.filter((v) => v.view !== "operators" || s.desk);
  const view = views.some((v) => v.view === wanted) ? wanted : "dashboard";
  const servers = s.servers.filter((x) => !region || x.region === region);
  const matches = s.matches.filter((x) => !region || x.region === region);
  const problems = s.problems.filter((p) => !region || !p.region || p.region === region);
  const chosenServer = servers.find((x) => x.server === chosen);
  const go = (next: View, server?: string) => {
    if (server) setChosen(server);
    setView(next);
  };

  const regionChoice = (
    <select aria-label="Region" value={region} onChange={(e) => setRegion(e.target.value)}>
      <option value="">All regions</option>
      {s.regions.map((r) => (
        <option key={r.region}>{r.region}</option>
      ))}
    </select>
  );
  const rangeChoice = (
    <select aria-label="Charts show" value={range} onChange={(e) => setRange(Number(e.target.value) as Range)}>
      <option value={900}>15 minutes</option>
      <option value={3600}>1 hour</option>
      <option value={86400}>24 hours</option>
    </select>
  );

  return (
    <div className="shell">
      <header>
        <div className="brand">
          <Emblem size={46} />
          <h1>
            Wickfall <small>Monitor</small>
          </h1>
        </div>
        <nav aria-label="Views">
          {views.map((v) => (
            <a key={v.view} href={"#" + v.view} aria-current={view === v.view ? "page" : undefined}>
              <Icon sign={v.sign} />
              {v.name}
            </a>
          ))}
        </nav>
        <LiveSign failing={status.error !== null} at={status.at} />
        <button type="button" className="quiet" onClick={onSignOut}>
          <Icon sign="leave" /> Sign out
        </button>
      </header>
      {/* The same places once more, for the mouse: they stay in reach while the page scrolls. */}
      <div className="rail" aria-hidden="true">
        {views.map((v) => (
          <a key={v.view} href={"#" + v.view} tabIndex={-1} title={v.name} className={view === v.view ? "here" : ""}>
            <Icon sign={v.sign} size={24} />
          </a>
        ))}
      </div>
      <main className={status.error ? "outdated" : ""}>
        {problems.length > 0 && <Attention problems={problems} onServer={(server) => go("servers", server)} />}
        {view === "dashboard" && (
          <Overview status={s} servers={servers} region={region} onRegion={setRegion} history={history} regionChoice={regionChoice} rangeChoice={rangeChoice} onView={go} />
        )}
        {view === "servers" && (
          <>
            <Panel title="Match servers" about="Click a name for its own charts" actions={regionChoice}>
              <ServerTable servers={servers} chosen={chosen} onChoose={setChosen} />
            </Panel>
            {chosenServer && (
              <ServerDetails key={chosenServer.server} server={chosenServer} accessKey={accessKey} range={range} onWrongKey={onWrongKey} onClose={() => setChosen(null)} operator={s.desk && operator} />
            )}
            {history.data && <Load history={history.data} dimmed={history.stale} rangeChoice={rangeChoice} />}
          </>
        )}
        {view === "matches" && (
          <Panel title="Matches" about={`${count(region ? matches.length : s.matches_running)} are running`} actions={regionChoice}>
            <MatchTable matches={matches} total={region ? matches.length : s.matches_running} onStop={s.desk && operator.ready ? (match) => void operator.order({ do: "cancel_match", match }) : undefined} />
            {s.desk && !operator.ready && <p className="note">To stop a match, first say who you are under Operators.</p>}
          </Panel>
        )}
        {view === "events" && (
          <div className="two">
            <Panel title="Events" about="What has happened, latest first">
              <EventList events={s.events} />
            </Panel>
            <CoordinatorPanel status={s} />
          </div>
        )}
        {view === "operators" && s.desk && <DeskSections desk={s.desk} operator={operator} />}
      </main>
      <StatusBar status={s} history={history.data} region={region} servers={servers} />
    </div>
  );
}

/** Counts up by itself, so that a page that has stopped updating cannot look fine. */
function LiveSign({ failing, at }: { failing: boolean; at: number }) {
  const [now, setNow] = useState(Date.now());
  useEffect(() => {
    const timer = setInterval(() => setNow(Date.now()), 1000);
    return () => clearInterval(timer);
  }, []);
  const age = Math.max(0, Math.round((now - at) / 1000));
  const live = !failing && age < 10;
  return (
    <p className={"live" + (live ? "" : " dead")} role="status">
      <StateIcon severity={live ? "good" : "critical"} />
      {live ? "Live" : `The coordinator does not answer. This is from ${duration(age)} ago; matches that are running go on.`}
    </p>
  );
}

function Attention({ problems, onServer }: { problems: Problem[]; onServer: (server: string) => void }) {
  return (
    <Panel tone="alarm" className="attention">
      <h2>{problems.length === 1 ? "1 thing needs" : `${problems.length} things need`} attention</h2>
      <ul>
        {problems.map((p) => (
          <li key={p.text}>
            <StateIcon severity={p.level} label={p.level === "critical" ? "Critical" : "Warning"} />
            <span>{p.text}.</span>
            {p.server && (
              <button type="button" className="quiet" onClick={() => onServer(p.server!)}>
                Show {p.server}
              </button>
            )}
          </li>
        ))}
      </ul>
    </Panel>
  );
}

function Load({ history, dimmed, rangeChoice }: { history: History; dimmed: boolean; rangeChoice: ReactNode }) {
  const most = Math.max(0, ...history.matches.map((v) => v ?? 0));
  const room = history.capacity.findLast((v) => v !== null) ?? 0;
  return (
    <Panel title="Load" about="Of all servers together, and of the busiest one" tone="both" actions={rangeChoice}>
      <div className="three">
        <Chart
          title="Matches"
          note={most * 2 < room ? `There is room for ${count(room)}.` : undefined}
          history={history}
          dimmed={dimmed}
          format={count}
          whole
          series={[{ name: "Matches", slot: 1, values: history.matches }]}
          limit={most * 2 >= room && room > 0 ? { name: "Room for", value: room } : undefined}
        />
        <LoadChart title="Load of the busiest server" history={history} dimmed={dimmed} />
        <Chart
          title="Waiting for a worker"
          note="99% of requests waited less than this, on the slowest server."
          history={history}
          dimmed={dimmed}
          format={ms}
          tick={msTick}
          series={[{ name: "Waiting", slot: 1, values: history.wait_ms }]}
        />
      </div>
    </Panel>
  );
}

function LoadChart({ title, history, dimmed }: { title: string; history: History; dimmed: boolean }) {
  return (
    <Chart
      title={title}
      history={history}
      dimmed={dimmed}
      format={percent}
      top={1}
      series={[
        { name: "Network thread", slot: 1, values: history.network },
        { name: "Workers", slot: 2, values: history.workers },
      ]}
      limit={{ name: "Start another server at", value: 0.7 }}
    />
  );
}

function ServerDetails({ server, accessKey, range, onWrongKey, onClose, operator }: { server: Server; accessKey: string; range: Range; onWrongKey: () => void; onClose: () => void; operator?: Operator }) {
  const history = useHistory(accessKey, range, { server: server.server }, onWrongKey);
  return (
    <Panel
      title={server.server}
      tone="violet"
      actions={
        <>
          {operator?.ready && server.state === "up" && (
            <Confirm label="Let it finish and stop" question="It takes no new matches from now on, and ends after the last one. Go on?" onConfirm={() => void operator.order({ do: "drain", server: server.server })} />
          )}
          <button type="button" className="quiet" onClick={onClose}>
            Close
          </button>
        </>
      }
    >
      <dl className="facts">
        <Fact name="Address for players" value={server.address} />
        <Fact name="Sends" value={`${count(server.sent_kb)} KB/s`} />
        <Fact name="Spectators" value={count(server.spectators)} />
        <Fact name="Worker threads" value={count(server.threads)} />
        <Fact name="Hung up on, since it started" value={count(server.dropped)} />
        <Fact name="Last heard from" value={`${duration(server.heard_s)} ago`} />
      </dl>
      {history.data && (
        <div className="two">
          <LoadChart title={`Load of ${server.server}`} history={history.data} dimmed={history.stale} />
          <Chart title={`Players on ${server.server}`} history={history.data} dimmed={history.stale} format={count} whole series={[{ name: "Players", slot: 2, values: history.data.players }]} />
        </div>
      )}
    </Panel>
  );
}

function Fact({ name, value }: { name: string; value: string }) {
  return (
    <div>
      <dt>{name}</dt>
      <dd>{value}</dd>
    </div>
  );
}

function CoordinatorPanel({ status }: { status: Status }) {
  const c = status.coordinator;
  const t = status.totals;
  const cancelled = Object.values(t.matches_cancelled).reduce((a, b) => a + b, 0);
  const reasons = Object.entries(t.matches_cancelled).map(([reason, n]) => `${n} ${reason.replaceAll("_", " ")}`);
  return (
    <Panel title="Coordinator" about="The server that players log in to" tone="violet">
      <dl className="facts">
        <Fact name="Up for" value={duration(c.uptime_s)} />
        <Fact name="Processor" value={`${percent(c.cpu)} of one core`} />
        <Fact name="Memory" value={memory(c.memory_mb)} />
        <Fact name="Connections" value={count(c.connections)} />
        <Fact name="Expected back shortly" value={count(c.away)} />
        <Fact name="Accounts" value={count(c.accounts)} />
        <Fact name="Parties, lobbies" value={`${count(c.parties)}, ${count(c.lobbies)}`} />
        <Fact name="Encryption" value={c.encryption === "off" ? "Off" : `${c.encryption === "required" ? "Required" : "Optional"}, certificate until ${day(c.certificate_until ?? 0)}`} />
        <Fact name="Last backup" value={c.backup_at === 0 ? "None" : day(c.backup_at)} />
        <Fact name="Recorded matches" value={c.replays === 0 ? "0" : `${count(c.replays)} (${memory(c.replays_mb)})`} />
      </dl>
      <h3>Since it started</h3>
      <dl className="facts">
        <Fact name="Logins" value={count(t.logins)} />
        <Fact name="Failed logins" value={count(t.failed_logins)} />
        <Fact name="Matches started" value={count(t.matches_started)} />
        <Fact name="Matches finished" value={count(t.matches_finished)} />
        <Fact name="Matches cancelled" value={cancelled === 0 ? "0" : `${count(cancelled)} (${reasons.join(", ")})`} />
      </dl>
    </Panel>
  );
}

function StatusBar({ status, history, region, servers }: { status: Status; history: History | null; region: string; servers: Server[] }) {
  const c = status.coordinator;
  const up = servers.filter((s) => s.state !== "lost");
  const slowest = Math.max(0, ...up.map((s) => s.wait_ms));
  return (
    <footer>
      <Panel className="strip">
        <dl>
          <Part name="Time" value={clock(status.now, true)} note={date(status.now)} />
          <Part name="Up for" value={duration(c.uptime_s)} note="the coordinator" />
          <Part name="Its load" value={percent(c.cpu)} note="of one core" />
        </dl>
      </Panel>
      <Emblem size={104} />
      <Panel tone="violet" className="strip">
        <dl>
          <Part name="Requests" value={`${count(up.reduce((n, s) => n + s.requests, 0))}/s`}>
            {history && <Sparkline values={history.requests} tone="series-1" />}
          </Part>
          <Part name="Data sent" value={`${memory(up.reduce((n, s) => n + s.sent_kb, 0) / 1024, true)}/s`} note={region || "All regions"} />
          <Part name="Waiting, 99%" value={up.length > 0 ? ms(slowest) : "–"}>
            {history && <Sparkline values={history.wait_ms} tone="series-3" />}
          </Part>
        </dl>
      </Panel>
    </footer>
  );
}

function Part({ name, value, note, children }: { name: string; value: string; note?: string; children?: ReactNode }) {
  return (
    <div>
      <dt>{name}</dt>
      <dd>
        <span className="value">{value}</span>
        {note && <span className="note">{note}</span>}
        {children}
      </dd>
    </div>
  );
}
