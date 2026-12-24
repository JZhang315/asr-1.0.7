import { useState, type ReactNode } from "react";
import { api, query } from "../../api";
import { rewardKinds, rewardName } from "../../format";
import type { Paged, Reward, RewardKind, RewardSettings } from "../../types";
import { Check, Empty, Form, PageHead, Pager, Section, Show, TextField, useLoad } from "../../ui";
import { RewardTable } from "../Player";

export function RewardsAdmin() {
  const settings = useLoad("settings", () => api.get<RewardSettings>("/api/admin/reward-settings"));
  const [kind, setKind] = useState<RewardKind | "">("");
  const [page, setPage] = useState(1);
  const list = useLoad(`rewards|${kind}|${page}`, () => api.get<Paged<Reward>>("/api/admin/rewards" + query({ kind, page, limit: 20 })));
  return (
    <>
      <PageHead title="Rewards" intro="New amounts apply from the next reward on. Coins already paid stay as they are." />
      <Show of={settings}>{(s) => <Settings initial={s} />}</Show>
      <Section title="Paid rewards">
        <div className="filters"><select aria-label="Kind" value={kind} onChange={(e) => { setKind(e.target.value as RewardKind | ""); setPage(1); }}><option value="">All kinds</option>{rewardKinds.map((k) => <option key={k} value={k}>{rewardName[k]}</option>)}</select></div>
        <Show of={list}>{(d) => d.items.length ? <><RewardTable rows={d.items} withAccount /><Pager page={page} limit={20} total={d.total} onPage={setPage} /></> : <Empty>No rewards have been paid yet.</Empty>}</Show>
      </Section>
    </>
  );
}

type Numbers = "randomLoginMin" | "randomLoginMax" | "birthdayAmount" | "winnerAmount" | "streakAmount" | "streakDays";
type Switches = "randomLoginEnabled" | "birthdayEnabled" | "winnerEnabled" | "winnerBotsCount" | "streakEnabled";

function Settings({ initial }: { initial: RewardSettings }) {
  const [on, setOn] = useState<Pick<RewardSettings, Switches>>(initial);
  const [text, setText] = useState<Record<Numbers, string>>({
    randomLoginMin: String(initial.randomLoginMin), randomLoginMax: String(initial.randomLoginMax), birthdayAmount: String(initial.birthdayAmount),
    winnerAmount: String(initial.winnerAmount), streakAmount: String(initial.streakAmount), streakDays: String(initial.streakDays),
  });
  const [saved, setSaved] = useState(false);
  const amount = (key: Numbers, label: string, min = 1, max = 1000000000) => <TextField label={label} type="number" min={min} max={max} required value={text[key]} onChange={(v) => { setText({ ...text, [key]: v }); setSaved(false); }} />;
  const toggle = (key: Switches) => (v: boolean) => { setOn({ ...on, [key]: v }); setSaved(false); };
  const group = (key: Switches, title: string, hint: string, fields: ReactNode) => (
    <div className={on[key] ? "rule" : "rule off"}><Check label={title} hint={hint} checked={on[key]} onChange={toggle(key)} />{on[key] && <div className="cols">{fields}</div>}</div>
  );
  return (
    <Form label="Reward amounts" submit="Save amounts" extra={saved && <span className="done" role="status">The new amounts are active.</span>} onSubmit={async () => {
      const numbers = Object.fromEntries(Object.entries(text).map(([k, v]) => [k, Number(v)]));
      const { randomLoginEnabled, birthdayEnabled, winnerEnabled, winnerBotsCount, streakEnabled } = on;
      await api.put("/api/admin/reward-settings", { ...numbers, randomLoginEnabled, birthdayEnabled, winnerEnabled, winnerBotsCount, streakEnabled });
      setSaved(true);
    }}>
      <div className="rules">
        {group("randomLoginEnabled", "Daily login", "A random amount for the first sign-in of the day", <>{amount("randomLoginMin", "From")}{amount("randomLoginMax", "To")}</>)}
        {group("winnerEnabled", "Victory", "For every battle won", <>{amount("winnerAmount", "Coins")}<Check label="Also against bots only" checked={on.winnerBotsCount} onChange={toggle("winnerBotsCount")} /></>)}
        {group("streakEnabled", "Days in a row", "Each time the player reaches this many days without a gap", <>{amount("streakDays", "Days", 2, 365)}{amount("streakAmount", "Coins")}</>)}
        {group("birthdayEnabled", "Birthday", "Once a year, when the player signs in on the day", amount("birthdayAmount", "Coins"))}
      </div>
    </Form>
  );
}
