import { useCallback, useEffect, useState } from "react";
import { ApiError, api, setSignedOutHandler } from "./api";
import { go, useRoute } from "./router";
import type { Config, Me, Reward } from "./types";
import { Problem, messageOf } from "./ui";
import { SignIn } from "./pages/SignIn";
import { Launch } from "./pages/Launch";
import { Player } from "./pages/Player";
import { Admin } from "./pages/admin/Admin";

// The start sequence runs once per visit: after signing in, or when a signed-in player opens the page.
const LAUNCHED = "arena-launched";

export function App() {
  const route = useRoute();
  const [config, setConfig] = useState<Config | null>(null);
  const [me, setMe] = useState<Me | null | undefined>(undefined);        // undefined = not known yet, null = signed out
  const [rewards, setRewards] = useState<Reward[]>([]);
  const [launched, setLaunched] = useState(() => sessionStorage.getItem(LAUNCHED) === "1");
  const [error, setError] = useState("");

  const refresh = useCallback(async () => {
    try {
      const next = await api.get<Me>("/api/me");
      setMe(next);
      if (next.newRewards.length) setRewards((r) => [...r, ...next.newRewards]);
    } catch (e) {
      if (e instanceof ApiError && e.status === 401) setMe(null);
      else setError(messageOf(e));
    }
  }, []);

  useEffect(() => {
    setSignedOutHandler(() => { sessionStorage.removeItem(LAUNCHED); setLaunched(false); setRewards([]); setMe(null); });
    void refresh();
    api.get<Config>("/api/config").then(setConfig, () => { /* the sign-in page works without it */ });
  }, [refresh]);

  const signedIn = async (granted: Reward[]) => {
    setRewards(granted);
    window.location.hash = "";
    await refresh();
  };
  const signOut = async () => {
    try { await api.post("/api/auth/logout"); } catch { /* the session is dropped here either way */ }
    sessionStorage.removeItem(LAUNCHED);
    setLaunched(false);
    setRewards([]);
    window.location.hash = "";
    setMe(null);
  };
  const finishLaunch = () => {
    sessionStorage.setItem(LAUNCHED, "1");
    setLaunched(true);
    if (route[0] === "launch") go("");
  };

  if (me === undefined) {
    if (error) return <main className="center"><Problem text={error} retry={() => { setError(""); void refresh(); }} /></main>;
    return <main className="center"><p className="muted" role="status">Loading…</p></main>;
  }
  if (me === null) return <SignIn allowRegister={config?.allowRegister ?? false} onSignedIn={signedIn} />;

  // Administrators land in the administration; they can open the player pages and replay the sequence from there.
  const admin = me.account.admin;
  if (route[0] === "launch" || (!launched && !admin)) return <Launch onDone={finishLaunch} />;
  if (admin && (route[0] === "admin" || route.length === 0)) return <Admin me={me} config={config} path={route.slice(1)} onSignOut={signOut} />;
  return <Player me={me} path={route} rewards={rewards} onRewardsSeen={() => setRewards([])} onChanged={setMe} refresh={refresh} onSignOut={signOut} />;
}
