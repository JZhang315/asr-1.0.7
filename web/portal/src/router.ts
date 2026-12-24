import { useSyncExternalStore } from "react";

// Routes live in the hash ("#/news/12"), so the server only ever serves one page.
const subscribe = (fn: () => void) => { window.addEventListener("hashchange", fn); return () => window.removeEventListener("hashchange", fn); };
const current = () => window.location.hash.replace(/^#\/?/, "");

export function useRoute(): string[] {
  return useSyncExternalStore(subscribe, current).split("/").filter(Boolean);
}
export function go(path: string) { window.location.hash = "/" + path; }
