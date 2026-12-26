import { useEffect, useRef, useState } from "react";
import { get, WrongKey, type History, type Status } from "./api.ts";

export type Range = 900 | 3600 | 86400;

interface Answer<T> {
  data: T | null;
  error: string | null; // set while the latest attempt has failed; `data` is then from before
  at: number; // when `data` came, by this device's clock
}

/** Asks again and again, one request at a time, and rests while nobody is looking. */
function usePolling<T>(path: string, everyMs: number, key: string, onWrongKey: () => void): Answer<T> & { path: string } {
  const [answer, setAnswer] = useState<Answer<T> & { path: string }>({ data: null, error: null, at: 0, path });
  const wrongKey = useRef(onWrongKey);
  wrongKey.current = onWrongKey;

  useEffect(() => {
    const stop = new AbortController();
    let timer: ReturnType<typeof setTimeout> | undefined;
    const ask = async () => {
      clearTimeout(timer);
      try {
        const data = await get<T>(path, key, stop.signal);
        if (!stop.signal.aborted) setAnswer({ data, error: null, at: Date.now(), path });
      } catch (e) {
        if (stop.signal.aborted) return;
        if (e instanceof WrongKey) return wrongKey.current();
        setAnswer((before) => ({ ...before, error: e instanceof Error ? e.message : String(e) }));
      }
      if (!stop.signal.aborted && !document.hidden) timer = setTimeout(ask, everyMs);
    };
    const onVisible = () => {
      if (!document.hidden) void ask();
    };
    document.addEventListener("visibilitychange", onVisible);
    void ask();
    return () => {
      stop.abort();
      clearTimeout(timer);
      document.removeEventListener("visibilitychange", onVisible);
    };
  }, [path, everyMs, key]);

  return answer;
}

export function useStatus(key: string, onWrongKey: () => void) {
  return usePolling<Status>("/api/status", 2000, key, onWrongKey);
}

export function useHistory(key: string, range: Range, filter: { region?: string; server?: string }, onWrongKey: () => void) {
  const query = new URLSearchParams({ seconds: String(range) });
  if (filter.region) query.set("region", filter.region);
  if (filter.server) query.set("server", filter.server);
  const path = "/api/history?" + query;
  const answer = usePolling<History>(path, range === 900 ? 5000 : range === 3600 ? 20_000 : 60_000, key, onWrongKey);
  // After a change of filter the old lines stay, dimmed, until the new ones are here.
  return { ...answer, stale: answer.path !== path };
}
