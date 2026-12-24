import { useState } from "react";
import { api, query } from "../../api";
import { date, dateTime, n, rewardKinds, rewardName } from "../../format";
import { go } from "../../router";
import type { Account, LoginRow, Paged, Reward } from "../../types";
import { Check, Dialog, Empty, Form, PageHead, Pager, Section, Show, Tag, TextField, useLoad } from "../../ui";
import { LoginTable, RewardTable } from "../Player";

const presence: Record<string, string> = { lobby: "Online", matching: "Looking for a battle", in_room: "In a room", in_battle: "In a battle" };

function Marks({ a }: { a: Account }) {
  return <>{a.banned && <Tag tone="bad">Banned</Tag>} {a.admin && <Tag>Administrator</Tag>} {a.presence && a.presence !== "offline" && <Tag tone="good">{presence[a.presence]}</Tag>}</>;
}

export function Accounts() {
  const [typed, setTyped] = useState("");
  const [search, setSearch] = useState("");
  const [filter, setFilter] = useState("");
  const [page, setPage] = useState(1);
  const [creating, setCreating] = useState(false);
  const list = useLoad(`accounts|${search}|${filter}|${page}`, () => api.get<Paged<Account>>("/api/admin/accounts" + query({ search, filter, page, limit: 20 })));
  return (
    <>
      <PageHead title="Accounts" actions={<button className="button primary" onClick={() => setCreating(true)}>Create account</button>} />
      <form className="filters" role="search" onSubmit={(e) => { e.preventDefault(); setSearch(typed); setPage(1); }}>
        <input type="search" aria-label="User name" placeholder="User name" value={typed} maxLength={24} onChange={(e) => { setTyped(e.target.value); if (!e.target.value) { setSearch(""); setPage(1); } }} />
        <button className="button">Search</button>
        <select aria-label="Show" value={filter} onChange={(e) => { setFilter(e.target.value); setPage(1); }}><option value="">All accounts</option><option value="banned">Banned</option><option value="admins">Administrators</option></select>
      </form>
      <Show of={list}>{(d) => d.items.length ? (
        <>
          <div className="scroll"><table>
            <thead><tr><th>User name</th><th>Nickname</th><th>Last sign-in</th><th className="num">Sign-ins</th><th className="num">Battles won</th><th className="num">Coins</th><th>State</th></tr></thead>
            <tbody>{d.items.map((a) => (
              <tr key={a.id}><td><a href={`#/admin/accounts/${a.id}`}>{a.username}</a></td><td>{a.nickname}</td><td>{dateTime(a.lastLoginMs)}</td><td className="num">{n(a.logins)}</td><td className="num">{n(a.wins)} of {n(a.battles)}</td><td className="num">{n(a.coins)}</td><td><Marks a={a} /></td></tr>
            ))}</tbody>
          </table></div>
          <Pager page={page} limit={20} total={d.total} onPage={setPage} />
        </>
      ) : <Empty>No account matches.</Empty>}</Show>
      {creating && <CreateAccount onClose={() => setCreating(false)} />}
    </>
  );
}

function CreateAccount({ onClose }: { onClose: () => void }) {
  const [username, setUsername] = useState("");
  const [password, setPassword] = useState("");
  const [admin, setAdmin] = useState(false);
  return (
    <Dialog title="Create account" onClose={onClose}>
      <Form label="Create account" submit="Create account" onSubmit={async () => { const a = await api.post<Account>("/api/admin/accounts", { username, password, admin }); onClose(); go(`admin/accounts/${a.id}`); }}>
        <TextField label="User name" value={username} onChange={setUsername} required maxLength={24} autoComplete="off" hint="Letters, digits, dots, dashes and underscores" />
        <TextField label="Password" type="password" value={password} onChange={setPassword} required minLength={6} autoComplete="new-password" hint="At least 6 characters" />
        <Check label="Administrator" hint="Can manage accounts, content and rewards" checked={admin} onChange={setAdmin} />
      </Form>
    </Dialog>
  );
}

export function AccountDetail({ id, self }: { id: string; self: number }) {
  const account = useLoad(`account${id}`, () => api.get<Account>(`/api/admin/accounts/${id}`));
  const [dialog, setDialog] = useState<"" | "edit" | "ban" | "password" | "role">("");
  const [rewardPage, setRewardPage] = useState(1);
  const [loginPage, setLoginPage] = useState(1);
  const rewards = useLoad(`r${id}|${rewardPage}`, () => api.get<Paged<Reward>>("/api/admin/rewards" + query({ accountId: id, page: rewardPage, limit: 10 })));
  const logins = useLoad(`l${id}|${loginPage}`, () => api.get<Paged<LoginRow>>(`/api/admin/accounts/${id}/logins` + query({ page: loginPage, limit: 10 })));
  const close = () => setDialog("");
  const save = async (body: object) => { await api.put(`/api/admin/accounts/${id}`, body); close(); account.reload(); };
  return (
    <>
      <a className="link" href="#/admin/accounts">All accounts</a>
      <Show of={account}>{(a) => {
        const mine = a.id === self;
        const facts: [string, string][] = [["Nickname", a.nickname], ["Email", a.email], ["Birthday", a.birthday], ["Created", date(a.createdMs)], ["Last sign-in", dateTime(a.lastLoginMs)]];
        const tiles: [string, string][] = [["Sign-ins", n(a.logins)], ["Days in a row", n(a.streak)], ["Battles", n(a.battles)], ["Victories", n(a.wins)], ["Coins", n(a.coins)]];
        return (
          <>
            <PageHead title={a.username} intro={<Marks a={a} />} actions={<>
              <button className="button" onClick={() => setDialog("edit")}>Edit profile</button>
              <button className="button" onClick={() => setDialog("password")}>Set password</button>
              {!mine && <button className="button" onClick={() => setDialog("role")}>{a.admin ? "Remove administrator role" : "Make administrator"}</button>}
              {!mine && (a.banned ? <button className="button" onClick={() => setDialog("ban")}>Lift ban</button> : <button className="button danger" onClick={() => setDialog("ban")}>Ban</button>)}
            </>} />
            {a.banned && <p className="problem">Banned{a.banReason && `: ${a.banReason}`}</p>}
            <dl className="tiles">{tiles.map(([k, v]) => <div key={k}><dt>{k}</dt><dd>{v}</dd></div>)}</dl>
            <div className="split even">
              <Section title="Profile"><dl className="facts">{facts.map(([k, v]) => <div key={k}><dt>{k}</dt><dd>{v || "–"}</dd></div>)}</dl></Section>
              <Section title="Coins received"><dl className="facts">{rewardKinds.map((k) => <div key={k}><dt>{rewardName[k]}</dt><dd>{n(a.rewardsByKind?.[k] ?? 0)}</dd></div>)}</dl></Section>
            </div>
            {dialog === "edit" && <EditProfile a={a} onClose={close} onSave={save} />}
            {dialog === "password" && <SetPassword a={a} onClose={close} />}
            {dialog === "ban" && <Ban a={a} onClose={close} onSave={save} />}
            {dialog === "role" && (
              <Dialog title={a.admin ? "Remove administrator role" : "Make administrator"} onClose={close}>
                <Form label="Role" submit={a.admin ? "Remove role" : "Make administrator"} onSubmit={() => save({ admin: !a.admin })}>
                  <p>{a.admin ? `${a.username} will no longer be able to open the administration.` : `${a.username} will be able to manage accounts, content and rewards.`} They have to sign in to the web page again.</p>
                </Form>
              </Dialog>
            )}
          </>
        );
      }}</Show>
      <div className="split even">
        <Section title="Rewards"><Show of={rewards}>{(d) => d.items.length ? <><RewardTable rows={d.items} /><Pager page={rewardPage} limit={10} total={d.total} onPage={setRewardPage} /></> : <Empty>No rewards yet.</Empty>}</Show></Section>
        <Section title="Sign-ins"><Show of={logins}>{(d) => d.items.length ? <><LoginTable rows={d.items} /><Pager page={loginPage} limit={10} total={d.total} onPage={setLoginPage} /></> : <Empty>No sign-ins yet.</Empty>}</Show></Section>
      </div>
    </>
  );
}

function EditProfile({ a, onClose, onSave }: { a: Account; onClose: () => void; onSave: (b: object) => Promise<void> }) {
  const [nickname, setNickname] = useState(a.nickname);
  const [email, setEmail] = useState(a.email);
  const [birthday, setBirthday] = useState(a.birthday);
  return (
    <Dialog title="Edit profile" onClose={onClose}>
      <Form label="Edit profile" onSubmit={() => onSave({ nickname, email, birthday })}>
        <TextField label="Nickname" value={nickname} onChange={setNickname} maxLength={32} autoComplete="off" />
        <TextField label="Email" type="email" value={email} onChange={setEmail} maxLength={120} autoComplete="off" />
        <TextField label="Birthday" type="date" value={birthday} onChange={setBirthday} hint="Players can set it only once themselves." />
      </Form>
    </Dialog>
  );
}

function SetPassword({ a, onClose }: { a: Account; onClose: () => void }) {
  const [newPassword, setNew] = useState("");
  return (
    <Dialog title={`Set password for ${a.username}`} onClose={onClose}>
      <Form label="Set password" submit="Set password" onSubmit={async () => { await api.post(`/api/admin/accounts/${a.id}/password`, { newPassword }); onClose(); }}>
        <TextField label="New password" type="password" value={newPassword} onChange={setNew} required minLength={6} autoComplete="new-password" hint="Applies to the game and the web page. Signs the player out of the web page." />
      </Form>
    </Dialog>
  );
}

function Ban({ a, onClose, onSave }: { a: Account; onClose: () => void; onSave: (b: object) => Promise<void> }) {
  const [banReason, setReason] = useState("");
  return (
    <Dialog title={a.banned ? `Lift the ban on ${a.username}` : `Ban ${a.username}`} onClose={onClose}>
      <Form label="Ban" submit={a.banned ? "Lift ban" : "Ban"} onSubmit={() => onSave(a.banned ? { banned: false } : { banned: true, banReason })}>
        {a.banned ? <p>The player can sign in again right away.</p> : <>
          <p>The player is removed from the game at once and cannot sign in until the ban is lifted.</p>
          <TextField label="Reason (optional)" value={banReason} onChange={setReason} maxLength={200} hint="The player sees this text." />
        </>}
      </Form>
    </Dialog>
  );
}
