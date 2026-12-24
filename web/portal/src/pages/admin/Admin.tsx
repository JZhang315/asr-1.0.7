import { useEffect, type ReactNode } from "react";
import type { Config, Me } from "../../types";
import { Empty } from "../../ui";
import { Accounts, AccountDetail } from "./Accounts";
import { Ads, NewsAdmin } from "./Content";
import { Files, Releases } from "./Files";
import { FeedbackAdmin } from "./FeedbackAdmin";
import { Overview } from "./Overview";
import { RewardsAdmin } from "./RewardsAdmin";

const pages = [["", "Statistics"], ["accounts", "Accounts"], ["ads", "Advertisements"], ["news", "News"], ["files", "Files and images"], ["releases", "App versions"], ["rewards", "Rewards"], ["feedback", "Feedback"]] as const;

export function Admin({ me, config, path, onSignOut }: { me: Me; config: Config | null; path: string[]; onSignOut: () => void }) {
  const at = path[0] ?? "";
  useEffect(() => { window.scrollTo(0, 0); }, [at, path[1]]);
  let page: ReactNode;
  switch (at) {
    case "": page = <Overview />; break;
    case "accounts": page = path[1] ? <AccountDetail key={path[1]} id={path[1]} self={me.account.id} /> : <Accounts />; break;
    case "ads": page = <Ads config={config} />; break;
    case "news": page = <NewsAdmin config={config} />; break;
    case "files": page = <Files config={config} />; break;
    case "releases": page = <Releases config={config} />; break;
    case "rewards": page = <RewardsAdmin />; break;
    case "feedback": page = <FeedbackAdmin />; break;
    default: page = <Empty>This page does not exist.</Empty>;
  }
  return (
    <div className="admin">
      <aside>
        <a className="wordmark" href="#/admin">Arena</a>
        <nav aria-label="Administration">{pages.map(([p, name]) => <a key={p} href={`#/admin${p ? "/" + p : ""}`} aria-current={p === at ? "page" : undefined}>{name}</a>)}</nav>
        <div className="who"><span className="muted">{me.account.username}</span><a href="#/home">Player pages</a><button className="link" onClick={onSignOut}>Sign out</button></div>
      </aside>
      <main>{page}</main>
    </div>
  );
}
