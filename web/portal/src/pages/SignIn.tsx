import { useState } from "react";
import { api } from "../api";
import { ArenaMap } from "../ArenaMap";
import type { Reward } from "../types";
import { Form, TextField } from "../ui";

export function SignIn({ allowRegister, onSignedIn }: { allowRegister: boolean; onSignedIn: (rewards: Reward[]) => Promise<void> }) {
  const [creating, setCreating] = useState(false);
  const [username, setUsername] = useState("");
  const [password, setPassword] = useState("");
  const [nickname, setNickname] = useState("");
  const [email, setEmail] = useState("");
  const [birthday, setBirthday] = useState("");

  const submit = async () => {
    const res = creating
      ? await api.post<{ rewards: Reward[] }>("/api/auth/register", { username, password, nickname, email, birthday })
      : await api.post<{ rewards: Reward[] }>("/api/auth/login", { username, password });
    await onSignedIn(res.rewards);
  };

  return (
    <div className="signin">
      <div className="ground"><ArenaMap /><p className="wordmark">Arena</p></div>
      <main>
        <h1>{creating ? "Create account" : "Sign in"}</h1>
        <p className="muted">{creating ? "The same account works in the game and on this page." : "Use your game account."}</p>
        <Form key={String(creating)} label={creating ? "Create account" : "Sign in"} submit={creating ? "Create account" : "Sign in"} busyLabel={creating ? "Creating account…" : "Signing in…"} onSubmit={submit}>
          <TextField label="User name" value={username} onChange={setUsername} required maxLength={24} autoComplete="username" autoFocus
            hint={creating ? "Letters, digits, dots, dashes and underscores" : undefined} />
          <TextField label="Password" type="password" value={password} onChange={setPassword} required minLength={creating ? 6 : undefined}
            autoComplete={creating ? "new-password" : "current-password"} hint={creating ? "At least 6 characters" : undefined} />
          {creating && <>
            <TextField label="Nickname (optional)" value={nickname} onChange={setNickname} maxLength={32} autoComplete="nickname" />
            <TextField label="Email (optional)" type="email" value={email} onChange={setEmail} maxLength={120} autoComplete="email" />
            <TextField label="Birthday (optional)" type="date" value={birthday} onChange={setBirthday} autoComplete="bday"
              hint="You receive a reward when you sign in on this day. It can be set only once." />
          </>}
        </Form>
        {(allowRegister || creating) && (
          <p className="muted switch">{creating ? "You have an account?" : "New here?"} <button className="link" onClick={() => setCreating(!creating)}>{creating ? "Sign in" : "Create account"}</button></p>
        )}
      </main>
    </div>
  );
}
