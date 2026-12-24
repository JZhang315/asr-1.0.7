import { useEffect, useState, type ReactNode } from "react";
import { api, query } from "../api";
import { bytes, categoryName, date, dateTime, n, platformName, rewardKinds, rewardName, statusName } from "../format";
import type { Feedback, FeedbackCategory, FeedbackStatus, Home, LoginRow, Me, Paged, Platform, PublicFile, Release, Reward } from "../types";
import { Check, Coins, Empty, Form, PageHead, Pager, Section, Select, Show, Tag, TextArea, TextField, useLoad } from "../ui";
import { NewsArticle, NewsPage, NewsRow } from "./News";

const pages = [["", "Home"], ["news", "News"], ["rewards", "Rewards"], ["stats", "Statistics"], ["downloads", "Downloads"], ["feedback", "Feedback"], ["account", "Account"]] as const;

export function Player({ me, path, rewards, onRewardsSeen, onChanged, refresh, onSignOut }: {
  me: Me; path: string[]; rewards: Reward[]; onRewardsSeen: () => void; onChanged: (me: Me) => void; refresh: () => Promise<void>; onSignOut: () => void;
}) {
  const at = path[0] ?? "";
  // Coins and battles change while playing: read them again whenever another page is opened.
  useEffect(() => { void refresh(); window.scrollTo(0, 0); }, [at, refresh]);

  let page: ReactNode;
  if (at === "" || at === "home") page = <HomePage me={me} rewards={rewards} onRewardsSeen={onRewardsSeen} />;
  else if (at === "news") page = path[1] ? <NewsArticle id={path[1]} /> : <NewsPage />;
  else if (at === "rewards") page = <RewardsPage me={me} />;
  else if (at === "stats") page = <StatsPage me={me} />;
  else if (at === "downloads") page = <DownloadsPage />;
  else if (at === "feedback") page = <FeedbackPage />;
  else if (at === "account") page = <AccountPage me={me} onChanged={onChanged} onSignOut={onSignOut} />;
  else page = <Empty>This page does not exist. <a href="#/">Go to the main page</a></Empty>;

  return (
    <div className="player">
      <header className="topbar">
        <a className="wordmark" href="#/home">Arena</a>
        <nav aria-label="Main">{pages.map(([p, name]) => <a key={p} href={`#/${p || "home"}`} aria-current={p === at || (p === "" && at === "home") ? "page" : undefined}>{name}</a>)}</nav>
        {me.account.admin && <a className="button small" href="#/admin">Administration</a>}
        <a href="#/rewards" className="purse" title="Your coins"><Coins value={me.account.coins} /></a>
      </header>
      <main>{page}</main>
    </div>
  );
}

// ---------------------------------------------------------------- home

/** The way to the next streak reward: one mark per day. */
function StreakTrack({ streak, days, amount }: { streak: number; days: number; amount: number }) {
  const done = streak % days === 0 && streak > 0 ? days : streak % days;
  const left = days - done;
  return (
    <section className="streak" aria-label={`${streak} days in a row`}>
      <div className="streakhead">
        <h2><b>{streak}</b> {streak === 1 ? "day" : "days"} in a row</h2>
        <p className="muted">{left === 0 ? "Goal reached. The next round starts tomorrow." : <>Sign in on {left === 1 ? "one more day" : `${left} more days`} without a gap for <Coins value={amount} plus /></>}</p>
      </div>
      <ol className="track" aria-hidden="true" style={{ "--days": days } as React.CSSProperties}>
        {Array.from({ length: days }, (_, i) => <li key={i} className={i < done - 1 ? "done" : i === done - 1 ? "today" : i === days - 1 ? "goal" : ""} />)}
      </ol>
    </section>
  );
}

function HomePage({ me, rewards, onRewardsSeen }: { me: Me; rewards: Reward[]; onRewardsSeen: () => void }) {
  const home = useLoad("home", () => api.get<Home>("/api/home"));
  const { account: a, offer: o } = me;
  const offers: [string, ReactNode, string][] = [];
  if (o.randomLogin) offers.push(["First sign-in of the day", o.randomLoginMin === o.randomLoginMax ? <Coins value={o.randomLoginMin} plus /> : <><Coins value={o.randomLoginMin} plus /> to {n(o.randomLoginMax)}</>, "The amount is drawn anew every day"]);
  if (o.winner) offers.push(["Battle won", <Coins value={o.winnerAmount} plus />, "In 1v1, 2v2 and 4v4"]);
  if (o.streak) offers.push([`${o.streakDays} days in a row`, <Coins value={o.streakAmount} plus />, "In the game or on this page"]);
  if (o.birthday) offers.push(["Your birthday", <Coins value={o.birthdayAmount} plus />, a.birthday ? "Sign in on the day" : "Enter it under Account"]);

  return (
    <>
      <h1 className="hello">{a.nickname || a.username}</h1>
      {rewards.length > 0 && (
        <div className="granted" role="status">
          <ul>{rewards.map((r) => <li key={r.id}><Coins value={r.amount} plus /> {rewardName[r.kind]}</li>)}</ul>
          <button className="button small" onClick={onRewardsSeen}>OK</button>
        </div>
      )}
      <Show of={home}>{(h) => h.textAds.length > 0 && <div className="notices">{h.textAds.map((t) => <p key={t.id}><b>{t.title}</b> {t.text}</p>)}</div>}</Show>
      {o.streak && <StreakTrack streak={a.streak} days={o.streakDays} amount={o.streakAmount} />}
      <div className="split">
        <Section title="Latest news" note={<a href="#/news">All news</a>}>
          <Show of={home}>{(h) => h.news.length ? <div className="rows">{h.news.map((x) => <NewsRow key={x.id} item={x} />)}</div> : <Empty>There is no news yet.</Empty>}</Show>
        </Section>
        <Section title="Ways to earn coins">
          {offers.length ? <dl className="offers">{offers.map(([name, amount, hint]) => <div key={name}><dt>{name}<small className="muted">{hint}</small></dt><dd>{amount}</dd></div>)}</dl> : <Empty>There are no rewards at the moment.</Empty>}
        </Section>
      </div>
    </>
  );
}

// ---------------------------------------------------------------- rewards and statistics

export function RewardTable({ rows, withAccount }: { rows: Reward[]; withAccount?: boolean }) {
  return (
    <div className="scroll"><table>
      <thead><tr><th>Time</th>{withAccount && <th>Account</th>}<th>Reward</th><th className="num">Coins</th><th className="num">Balance</th></tr></thead>
      <tbody>{rows.map((r) => (
        <tr key={r.id}><td>{dateTime(r.atMs)}</td>{withAccount && <td><a href={`#/admin/accounts/${r.accountId}`}>{r.username}</a></td>}<td>{rewardName[r.kind]}</td><td className="num">+{n(r.amount)}</td><td className="num">{n(r.balance)}</td></tr>
      ))}</tbody>
    </table></div>
  );
}

function RewardsPage({ me }: { me: Me }) {
  const [page, setPage] = useState(1);
  const list = useLoad(`rewards${page}`, () => api.get<Paged<Reward>>("/api/me/rewards" + query({ page, limit: 20 })));
  return (
    <>
      <PageHead title="Rewards" intro={<>You have <Coins value={me.account.coins} /></>} />
      <dl className="tiles">{rewardKinds.map((k) => <div key={k}><dt>{rewardName[k]}</dt><dd>{n(me.rewardsByKind[k])}</dd></div>)}</dl>
      <Section title="History"><Show of={list}>{(d) => d.items.length ? <><RewardTable rows={d.items} /><Pager page={page} limit={20} total={d.total} onPage={setPage} /></> : <Empty>Your rewards will be listed here.</Empty>}</Show></Section>
    </>
  );
}

export function LoginTable({ rows }: { rows: LoginRow[] }) {
  return (
    <div className="scroll"><table>
      <thead><tr><th>Time</th><th>Where</th><th>Address</th></tr></thead>
      <tbody>{rows.map((l, i) => <tr key={`${l.atMs}-${i}`}><td>{dateTime(l.atMs)}</td><td>{l.source === "web" ? "Web page" : "Game"}</td><td>{l.ip}</td></tr>)}</tbody>
    </table></div>
  );
}

function StatsPage({ me }: { me: Me }) {
  const a = me.account;
  const [page, setPage] = useState(1);
  const logins = useLoad(`logins${page}`, () => api.get<Paged<LoginRow>>("/api/me/logins" + query({ page, limit: 10 })));
  const decided = a.wins + a.losses;
  const tiles: [string, string][] = [
    ["Battles", n(a.battles)], ["Victories", n(a.wins)], ["Defeats", n(a.losses)], ["Win rate", decided ? `${Math.round((100 * a.wins) / decided)}%` : "–"],
    ["Kills", n(a.kills)], ["Deaths", n(a.deaths)], ["Sign-ins", n(a.logins)], ["Longest streak", `${n(a.bestStreak)} ${a.bestStreak === 1 ? "day" : "days"}`],
  ];
  return (
    <>
      <PageHead title="Statistics" intro={`Playing since ${date(a.createdMs)}`} />
      <dl className="tiles">{tiles.map(([k, v]) => <div key={k}><dt>{k}</dt><dd>{v}</dd></div>)}</dl>
      <Section title="Recent sign-ins" note="Change your password if you do not recognise one">
        <Show of={logins}>{(d) => <><LoginTable rows={d.items} /><Pager page={page} limit={10} total={d.total} onPage={setPage} /></>}</Show>
      </Section>
    </>
  );
}

// ---------------------------------------------------------------- downloads

function thisPlatform(): Platform | null {
  const ua = navigator.userAgent;
  if (/android/i.test(ua)) return "android";
  if (/iphone|ipad/i.test(ua)) return "ios";
  if (/windows/i.test(ua)) return "windows";
  if (/mac os/i.test(ua)) return "macos";
  return /linux/i.test(ua) ? "linux" : null;
}

function DownloadsPage() {
  const releases = useLoad("releases", () => api.get<{ items: Release[] }>("/api/app/releases"));
  const files = useLoad("files", () => api.get<{ items: PublicFile[] }>("/api/files"));
  const mine = thisPlatform();
  return (
    <>
      <PageHead title="Downloads" />
      <Section title="The game">
        <Show of={releases}>{(d) => d.items.length ? (
          <div className="releases">{[...d.items].sort((a, b) => Number(b.platform === mine) - Number(a.platform === mine)).map((r) => (
            <div key={r.id} className={r.platform === mine ? "release mine" : "release"}>
              <div><h3>{platformName[r.platform]}</h3><p className="muted">Version {r.version}, {date(r.createdMs)} {r.mandatory && <Tag tone="warn">Required update</Tag>}</p>{r.notes && <p className="notes">{r.notes}</p>}
                <details><summary>Checksum</summary><code>{r.sha256}</code></details></div>
              <a className={r.platform === mine ? "button primary" : "button"} href={r.url} download>Download {bytes(r.size)}</a>
            </div>))}</div>) : <Empty>There is no version to download yet.</Empty>}</Show>
      </Section>
      <Section title="Files">
        <Show of={files}>{(d) => d.items.length ? <ul className="filelist">{d.items.map((f) => <li key={f.id}><a href={f.url} download>{f.name}</a><span className="muted">{bytes(f.size)}, {date(f.createdMs)}</span></li>)}</ul> : <Empty>There are no files yet.</Empty>}</Show>
      </Section>
    </>
  );
}

// ---------------------------------------------------------------- feedback

export const statusTone: Record<FeedbackStatus, "warn" | "plain" | "good"> = { open: "warn", in_progress: "plain", closed: "good" };

function FeedbackPage() {
  const [page, setPage] = useState(1);
  const list = useLoad(`feedback${page}`, () => api.get<Paged<Feedback>>("/api/feedback" + query({ page, limit: 10 })));
  const [category, setCategory] = useState<FeedbackCategory>("suggestion");
  const [title, setTitle] = useState("");
  const [message, setMessage] = useState("");
  const [sent, setSent] = useState(false);
  return (
    <>
      <PageHead title="Feedback" intro="Report a problem or suggest something. Answers appear on this page." />
      <div className="split">
        <Section title="Your messages">
          <Show of={list}>{(d) => d.items.length ? <>{d.items.map((f) => (
            <article key={f.id} className="message">
              <header><h3>{f.title}</h3><Tag tone={statusTone[f.status]}>{statusName[f.status]}</Tag></header>
              <p className="muted">{categoryName[f.category]}, {dateTime(f.createdMs)}</p>
              <p className="pre">{f.message}</p>
              {f.reply && <div className="reply"><p className="muted">Answer from {date(f.repliedMs)}</p><p className="pre">{f.reply}</p></div>}
            </article>))}<Pager page={page} limit={10} total={d.total} onPage={setPage} /></> : <Empty>You have not sent anything yet.</Empty>}</Show>
        </Section>
        <Section title="New message">
          {sent && <p className="done" role="status">Your message was sent.</p>}
          <Form label="New message" submit="Send" busyLabel="Sending…" onSubmit={async () => { setSent(false); await api.post("/api/feedback", { category, title, message }); setTitle(""); setMessage(""); setSent(true); setPage(1); list.reload(); }}>
            <Select label="Category" value={category} onChange={setCategory} options={Object.entries(categoryName) as [FeedbackCategory, string][]} />
            <TextField label="Title" value={title} onChange={setTitle} required maxLength={120} />
            <TextArea label="Message" value={message} onChange={setMessage} required maxLength={4000} rows={7} />
          </Form>
        </Section>
      </div>
    </>
  );
}

// ---------------------------------------------------------------- account

function AccountPage({ me, onChanged, onSignOut }: { me: Me; onChanged: (me: Me) => void; onSignOut: () => void }) {
  const a = me.account;
  const [nickname, setNickname] = useState(a.nickname);
  const [email, setEmail] = useState(a.email);
  const [birthday, setBirthday] = useState(a.birthday);
  const [sure, setSure] = useState(false);
  const [saved, setSaved] = useState(false);
  const [currentPassword, setCurrent] = useState("");
  const [newPassword, setNew] = useState("");
  const [changed, setChanged] = useState(false);
  const settingBirthday = !a.birthday && birthday !== "";
  return (
    <>
      <PageHead title="Account" intro={a.username} actions={<button className="button" onClick={onSignOut}>Sign out</button>} />
      <div className="split even">
        <Section title="Profile">
          {saved && <p className="done" role="status">Your profile was saved.</p>}
          <Form label="Profile" onSubmit={async () => {
            setSaved(false);
            if (settingBirthday && !sure) throw new Error("Confirm your birthday first: it cannot be changed later.");
            onChanged(await api.put<Me>("/api/me", { nickname, email, ...(settingBirthday ? { birthday } : {}) }));
            setSaved(true);
          }}>
            <TextField label="Nickname" value={nickname} onChange={setNickname} maxLength={32} autoComplete="nickname" />
            <TextField label="Email" type="email" value={email} onChange={setEmail} maxLength={120} autoComplete="email" />
            <TextField label="Birthday" type="date" value={birthday} onChange={setBirthday} disabled={a.birthday !== ""} hint={a.birthday ? "Write to us under Feedback if it is wrong." : "You receive a reward when you sign in on this day."} />
            {settingBirthday && <Check label="This is my birthday. I know that it cannot be changed later." checked={sure} onChange={setSure} />}
          </Form>
        </Section>
        <Section title="Password">
          {changed && <p className="done" role="status">Your password was changed. Other devices were signed out of this page.</p>}
          <Form label="Password" submit="Change password" onSubmit={async () => { setChanged(false); await api.post("/api/me/password", { currentPassword, newPassword }); setCurrent(""); setNew(""); setChanged(true); }}>
            <TextField label="Current password" type="password" value={currentPassword} onChange={setCurrent} required autoComplete="current-password" />
            <TextField label="New password" type="password" value={newPassword} onChange={setNew} required minLength={6} autoComplete="new-password" hint="At least 6 characters. It is also your password in the game." />
          </Form>
        </Section>
      </div>
    </>
  );
}
