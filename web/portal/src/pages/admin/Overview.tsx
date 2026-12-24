import { useState } from "react";
import { api } from "../../api";
import { Columns, type Series } from "../../charts";
import { dayLabel, n, rewardKinds, rewardName, short } from "../../format";
import type { Stats } from "../../types";
import { Empty, PageHead, Section, Show, useLoad } from "../../ui";

const ranges = [[7, "7 days"], [30, "30 days"], [90, "90 days"]] as const;
const sum = (v: number[]) => v.reduce((a, b) => a + b, 0);

export function Overview() {
  const [days, setDays] = useState<number>(30);
  const stats = useLoad(`stats${days}`, () => api.get<Stats>(`/api/admin/stats?days=${days}`));
  return (
    <>
      <PageHead title="Statistics" actions={
        <div className="segmented" role="group" aria-label="Period">{ranges.map(([d, name]) => <button key={d} aria-pressed={d === days} onClick={() => setDays(d)}>{name}</button>)}</div>
      } />
      <Show of={stats}>{(s) => {
        const labels = s.daily.map((d) => dayLabel(d.day));
        const logins = s.daily.map((d) => d.logins), wins = s.daily.map((d) => d.wins);
        const coins: Series[] = rewardKinds.map((k, i) => ({ name: rewardName[k], color: `var(--series-${i + 1})`, values: s.daily.map((d) => d.rewardCoins[k]) }));
        const paid = sum(coins.map((c) => sum(c.values)));
        const today = s.daily[s.daily.length - 1];
        return (
          <>
            <dl className="tiles">
              <div><dt>Accounts</dt><dd>{short(s.totals.accounts)}</dd></div>
              <div><dt>Players today</dt><dd>{short(today?.players ?? 0)}</dd></div>
              <div><dt>Coins held by players</dt><dd>{short(s.totals.coins)}</dd></div>
              <div><dt>Unanswered feedback</dt><dd><a href="#/admin/feedback">{short(s.totals.openFeedback)}</a></dd></div>
              <div><dt>Banned accounts</dt><dd>{short(s.totals.banned)}</dd></div>
            </dl>
            <div className="charts">
              <Columns title="Sign-ins" note={`${n(sum(logins))} in the game and on the web page`} unit="sign-ins" labels={labels} series={[{ name: "Sign-ins", color: "var(--series-1)", values: logins }]} />
              <Columns title="Victories" note={`${n(sum(wins))} from ${n(sum(s.daily.map((d) => d.battles)))} battles played, counted per player`} unit="victories" labels={labels} series={[{ name: "Victories", color: "var(--series-1)", values: wins }]} />
              <Columns title="Coins paid out" note={`${n(paid)} coins`} unit="coins" labels={labels} series={coins} />
              <section className="chart">
                <h3>Most victories</h3>
                {s.leaders.length ? (
                  <div className="scroll"><table>
                    <thead><tr><th>Player</th><th className="num">Victories</th><th className="num">Battles</th><th className="num">Kills</th></tr></thead>
                    <tbody>{s.leaders.map((l) => <tr key={l.accountId}><td><a href={`#/admin/accounts/${l.accountId}`}>{l.username}</a>{l.nickname && <span className="muted"> {l.nickname}</span>}</td><td className="num">{n(l.wins)}</td><td className="num">{n(l.battles)}</td><td className="num">{n(l.kills)}</td></tr>)}</tbody>
                  </table></div>
                ) : <Empty>Nobody has won a battle in this period.</Empty>}
              </section>
            </div>
            {sum(logins) === 0 && <Section title="No activity"><Empty>Statistics start with the first sign-in after the portal was installed.</Empty></Section>}
          </>
        );
      }}</Show>
    </>
  );
}
