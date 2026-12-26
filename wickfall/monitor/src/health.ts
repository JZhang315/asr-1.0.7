// Judgements that the page makes from what the coordinator says. Everything else is shown as it comes.
import type { Problem, Server, Status, Values } from "./api.ts";
import type { Severity } from "./icons.tsx";

export interface Check {
  name: string;
  state: Severity; // good, or what is wrong with it
  text: string;
}

const DAY = 86_400;

/** What protects players and their profiles, and what is missing. */
export function protection(c: Status["coordinator"], nowSeconds: number, day: (unixSeconds: number) => string): Check[] {
  const checks: Check[] = [
    c.encryption === "required"
      ? { name: "Encryption", state: "good", text: "For everyone" }
      : { name: "Encryption", state: "warning", text: c.encryption === "optional" ? "Not for older games" : "Off: anyone on the way can listen" },
    c.login === "steam" ? { name: "Logins", state: "good", text: "Through Steam" } : { name: "Logins", state: "warning", text: "For development: anyone can create accounts" },
  ];
  if (c.certificate_until !== null) {
    const days = (c.certificate_until - nowSeconds) / DAY;
    checks.push({ name: "Certificate", state: days < 3 ? "critical" : days < 14 ? "warning" : "good", text: days < 0 ? "Expired" : `Until ${day(c.certificate_until)}` });
  }
  const age = nowSeconds - c.backup_at;
  checks.push(
    c.backup_at === 0
      ? { name: "Backup", state: "warning", text: "None yet" }
      : { name: "Backup", state: age > DAY ? "warning" : "good", text: day(c.backup_at) },
  );
  return checks;
}

export function worst(problems: Problem[]): Severity {
  return problems.some((p) => p.level === "critical") ? "critical" : problems.length > 0 ? "warning" : "good";
}

/** The one that will be full first. */
export function busiest(servers: Server[]): Server | null {
  const load = (s: Server) => Math.max(s.network, s.workers);
  return servers.filter((s) => s.state !== "lost").reduce<Server | null>((top, s) => (top === null || load(s) > load(top) ? s : top), null);
}

export function capacityUsed(servers: Server[]): number {
  const up = servers.filter((s) => s.state !== "lost");
  const room = up.reduce((n, s) => n + s.capacity, 0);
  return room === 0 ? 0 : up.reduce((n, s) => n + s.matches, 0) / room;
}

/** From the first known value to the last, and where the first one was. Null if that says nothing. */
export function change(values: Values): { by: number; from: number } | null {
  const first = values.findIndex((v) => v !== null), last = values.findLastIndex((v) => v !== null);
  return first < 0 || last - first < 3 ? null : { by: Math.round(values[last]! - values[first]!), from: first };
}
