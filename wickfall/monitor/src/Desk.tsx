import { useState, type FormEvent, type ReactNode } from "react";
import { act, WrongKey, type Desk, type Player } from "./api.ts";
import { Confirm } from "./Confirm.tsx";
import { day, duration } from "./format.ts";
import { Panel } from "./Panel.tsx";

const NAME = "wickfall-operator";

export interface Operator {
  name: string;
  setName: (name: string) => void;
  ready: boolean; // they have said who they are
  result: { good: boolean; text: string } | null;
  order: (order: Record<string, unknown>) => Promise<boolean>;
  find: (text: string) => Promise<Player[]>;
}

/** Sends orders, with the name of whoever gives them, and keeps what became of the last one. */
export function useOperator(accessKey: string, onWrongKey: () => void): Operator {
  const [name, setName] = useState(() => sessionStorage.getItem(NAME) ?? "");
  const [result, setResult] = useState<Operator["result"]>(null);
  const send = async <T,>(order: Record<string, unknown>): Promise<T | null> => {
    try {
      return await act<T>(accessKey, { ...order, by: name.trim() });
    } catch (e) {
      if (e instanceof WrongKey) onWrongKey();
      else setResult({ good: false, text: e instanceof Error ? e.message : String(e) });
      return null;
    }
  };
  return {
    name,
    setName: (next) => {
      sessionStorage.setItem(NAME, next);
      setName(next);
    },
    ready: name.trim() !== "",
    result,
    order: async (order) => {
      const done = (await send(order)) !== null;
      if (done) setResult({ good: true, text: "Done." });
      return done;
    },
    find: async (text) => (await send<{ players: Player[] }>({ do: "find", text }))?.players ?? [],
  };
}

export function DeskSections({ desk, operator }: { desk: Desk; operator: Operator }) {
  return (
    <Panel
      title="Operators"
      about="Everything done here is written down with your name"
      tone="both"
      actions={
        <label className="inline">
          Your name
          <input type="text" maxLength={20} value={operator.name} onChange={(e) => operator.setName(e.target.value)} placeholder="For the log" />
        </label>
      }
    >
      {!operator.ready && <p className="note">Say who you are first.</p>}
      <p role="status" className={operator.result?.good === false ? "problem" : "note"}>
        {operator.result?.text}
      </p>
      <fieldset disabled={!operator.ready} className="desk">
        <Service desk={desk} operator={operator} />
        <Players desk={desk} operator={operator} />
      </fieldset>
      <Actions desk={desk} />
    </Panel>
  );
}

function Service({ desk, operator }: { desk: Desk; operator: Operator }) {
  const [notice, setNotice] = useState(desk.notice);
  const [minutes, setMinutes] = useState("15");
  const [build, setBuild] = useState(String(desk.min_build));
  const left = desk.maintenance_at === null ? null : desk.maintenance_at - Date.now() / 1000;
  return (
    <div className="column">
      <h3>Notice to all players</h3>
      <form
        onSubmit={(e) => {
          e.preventDefault();
          void operator.order({ do: "notice", text: notice.trim() });
        }}
      >
        <textarea aria-label="Notice" rows={2} maxLength={250} value={notice} onChange={(e) => setNotice(e.target.value)} />
        <div className="row">
          <button type="submit" disabled={notice.trim() === desk.notice}>
            {notice.trim() === "" ? "Take it down" : "Show it"}
          </button>
          <span className="note">{desk.notice === "" ? "Nothing is shown now." : `Players see: “${desk.notice}”`}</span>
        </div>
      </form>

      <h3>Maintenance</h3>
      {left === null ? (
        <div className="row">
          <label className="inline">
            Begins in
            <select value={minutes} onChange={(e) => setMinutes(e.target.value)}>
              {["0", "5", "15", "30", "60"].map((m) => (
                <option key={m} value={m}>
                  {m === "0" ? "this moment" : `${m} minutes`}
                </option>
              ))}
            </select>
          </label>
          <Confirm label="Announce it" question="No new matches from then on; running ones go on. Go on?" onConfirm={() => void operator.order({ do: "maintenance", on: true, in_minutes: Number(minutes) })} />
        </div>
      ) : (
        <div className="row">
          <strong>{left > 0 ? `Begins in ${duration(left)}.` : "No new matches can start."}</strong>
          <button type="button" onClick={() => void operator.order({ do: "maintenance", on: false })}>
            {left > 0 ? "Call it off" : "End it"}
          </button>
        </div>
      )}

      <h3>Oldest game that may log in</h3>
      <form
        className="row"
        onSubmit={(e) => {
          e.preventDefault();
          void operator.order({ do: "min_build", build: Number(build) });
        }}
      >
        <label className="inline">
          Build
          <input type="number" min={0} max={2000000000} required value={build} onChange={(e) => setBuild(e.target.value)} />
        </label>
        <button type="submit" disabled={Number(build) === desk.min_build}>
          Change
        </button>
        <span className="note">{desk.min_build === 0 ? "All may at the moment." : `Now ${desk.min_build}.`}</span>
      </form>
    </div>
  );
}

function Players({ desk, operator }: { desk: Desk; operator: Operator }) {
  const [text, setText] = useState("");
  const [found, setFound] = useState<Player[] | null>(null);
  const [searched, setSearched] = useState("");
  const search = async (what: string) => {
    setFound(await operator.find(what));
    setSearched(what);
  };
  const submit = (e: FormEvent) => {
    e.preventDefault();
    void search(text.trim());
  };
  // Afterwards look again, so that the list shows what has become of them.
  const orderAndLook = async (order: Record<string, unknown>) => {
    if ((await operator.order(order)) && found) await search(searched);
  };
  return (
    <div className="column">
      <h3>Find a player</h3>
      <form className="row" onSubmit={submit}>
        <input type="search" aria-label="Name, account number or Steam ID" placeholder="Name, account number or Steam ID" value={text} onChange={(e) => setText(e.target.value)} />
        <button type="submit" disabled={text.trim() === ""}>
          Find
        </button>
      </form>
      {found && (found.length === 0 ? <p className="note">Nobody is called “{searched}”.</p> : <PlayerList players={found} onOrder={orderAndLook} />)}

      <h3>Reported by other players ({desk.suspects.length})</h3>
      {desk.suspects.length === 0 ? (
        <p className="note">Nobody, in the last 30 days.</p>
      ) : (
        <PlayerList
          players={desk.suspects}
          onOrder={orderAndLook}
          more={(p) => {
            const suspect = desk.suspects.find((s) => s.account === p.account)!;
            return (
              <>
                <ul className="reports">
                  {suspect.list.slice(0, 5).map((r) => (
                    <li key={`${r.by}-${r.match}`}>
                      <strong>{r.reason}</strong> in match <code>{r.match}</code>, by player {r.by}, {day(r.at)}
                      {r.text && <q>{r.text}</q>}
                    </li>
                  ))}
                </ul>
                {suspect.list.length > 5 && <p className="note">And {suspect.list.length - 5} more.</p>}
                <Confirm label="Nothing wrong" question="Forget these reports?" onConfirm={() => void operator.order({ do: "settle", account: p.account })} />
              </>
            );
          }}
          note={(p) => {
            const people = desk.suspects.find((s) => s.account === p.account)!.reporters;
            return people === 1 ? "by 1 person" : `by ${people} people`;
          }}
        />
      )}

      <h3>Banned ({desk.banned.length})</h3>
      {desk.banned.length === 0 ? <p className="note">Nobody.</p> : <PlayerList players={desk.banned} onOrder={orderAndLook} />}
    </div>
  );
}

function PlayerList({ players, onOrder, note, more }: { players: Player[]; onOrder: (order: Record<string, unknown>) => Promise<void>; note?: (p: Player) => string; more?: (p: Player) => ReactNode }) {
  return (
    <ul className="players">
      {players.map((p) => (
        <li key={p.account}>
          <details>
            <summary>
              <strong>{p.name}</strong> {note && <span>{note(p)}</span>} {p.ban && <span className="tag">{p.ban.until === null ? "Banned for good" : `Banned until ${day(p.ban.until)}`}</span>}
              {p.online && <span className="note">{p.match ? "In a match" : "Online"}</span>}
            </summary>
            <p className="note">
              Player {p.account}, {p.steam ? `Steam ID ${p.steam}, ` : ""}rating {p.rating}, {p.games} games
              {p.match && (
                <>
                  , in match <code>{p.match}</code>
                </>
              )}
            </p>
            {more?.(p)}
            {p.ban ? (
              <div className="row">
                <span>Reason: “{p.ban.reason}”</span>
                <Confirm label="Lift the ban" question="Let them play again?" onConfirm={() => void onOrder({ do: "unban", account: p.account })} />
              </div>
            ) : (
              <BanForm onBan={(hours, reason) => void onOrder({ do: "ban", account: p.account, hours, reason })} />
            )}
            <RenameForm name={p.name} onRename={(name) => void onOrder({ do: "rename", account: p.account, name })} />
          </details>
        </li>
      ))}
    </ul>
  );
}

function BanForm({ onBan }: { onBan: (hours: number, reason: string) => void }) {
  const [hours, setHours] = useState("24");
  const [reason, setReason] = useState("");
  return (
    <div className="row">
      <input type="text" maxLength={100} aria-label="Reason for a ban" placeholder="Reason, which they will read" value={reason} onChange={(e) => setReason(e.target.value)} />
      <select aria-label="How long" value={hours} onChange={(e) => setHours(e.target.value)}>
        <option value="24">1 day</option>
        <option value="72">3 days</option>
        <option value="168">1 week</option>
        <option value="720">30 days</option>
        <option value="0">For good</option>
      </select>
      <Confirm label="Ban" question="They have to leave at once, also a running match. Go on?" disabled={reason.trim() === ""} onConfirm={() => onBan(Number(hours), reason.trim())} />
    </div>
  );
}

function RenameForm({ name, onRename }: { name: string; onRename: (name: string) => void }) {
  const [next, setNext] = useState(name);
  return (
    <form
      className="row"
      onSubmit={(e) => {
        e.preventDefault();
        onRename(next.trim());
      }}
    >
      <input type="text" maxLength={20} aria-label="New name" value={next} onChange={(e) => setNext(e.target.value)} />
      <button type="submit" disabled={next.trim() === "" || next.trim() === name}>
        Rename
      </button>
    </form>
  );
}

function Actions({ desk }: { desk: Desk }) {
  const [all, setAll] = useState(false);
  const shown = all ? desk.actions : desk.actions.slice(0, 5);
  return (
    <>
      <h3>What operators did</h3>
      {shown.length === 0 && <p className="note">Nothing yet.</p>}
      <ol className="events actions">
        {shown.map((a, i) => (
          <li key={`${a.at}-${desk.actions.length - i}`}>
            <time dateTime={new Date(a.at * 1000).toISOString()}>{day(a.at)}</time>
            <span>
              <strong>{a.by}</strong> {a.what}
            </span>
          </li>
        ))}
      </ol>
      {desk.actions.length > 5 && (
        <button type="button" className="quiet" onClick={() => setAll(!all)}>
          {all ? "Show fewer" : `Show ${desk.actions.length === 100 ? "the last 100" : `all ${desk.actions.length}`}`}
        </button>
      )}
    </>
  );
}
