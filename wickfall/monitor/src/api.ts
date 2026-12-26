// What the coordinator says, see docs/modules/coordinator/monitor.md.

export type ServerState = "up" | "draining" | "lost";

export interface Problem {
  level: "critical" | "warning";
  text: string;
  server?: string;
  region?: string;
}

export interface Server {
  server: string;
  region: string;
  address: string;
  state: ServerState;
  heard_s: number;
  uptime_s: number;
  matches: number;
  capacity: number;
  players: number;
  spectators: number;
  network: number; // share of its one thread
  workers: number; // share of all of them
  threads: number;
  memory_mb: number;
  requests: number; // per second
  sent_kb: number; // per second
  dropped: number;
  wait_ms: number;
}

export interface Region {
  region: string;
  free: number;
  queued: number;
  longest_wait_s: number;
}

export interface Match {
  match: string;
  server: string;
  region: string;
  phase: string;
  round: number;
  people: number;
  connected: number;
  alive: number;
  spectators: number;
  age_s: number;
}

export interface LogEvent {
  at: number;
  level: "info" | "warning" | "error";
  text: string;
  times: number; // how often, `at` being the last time
}

export interface Status {
  now: number;
  problems: Problem[];
  coordinator: {
    uptime_s: number;
    login: "steam" | "dev";
    cpu: number;
    memory_mb: number;
    connections: number;
    online: number;
    away: number;
    accounts: number;
    parties: number;
    lobbies: number;
    encryption: "off" | "optional" | "required";
    certificate_until: number | null; // unix seconds
    backup_at: number; // likewise; 0: never
    replays: number;
    replays_mb: number;
  };
  totals: {
    logins: number;
    failed_logins: number;
    matches_started: number;
    matches_finished: number;
    matches_cancelled: Record<string, number>;
  };
  regions: Region[];
  servers: Server[];
  matches: Match[]; // the first 500
  matches_running: number;
  events: LogEvent[]; // newest first
  desk?: Desk; // only with the key for operators
}

export interface Ban {
  until: number | null; // unix seconds; null: for good
  reason: string;
  at: number;
}

export interface Player {
  account: number;
  name: string;
  steam: string | null;
  rating: number;
  games: number;
  online: boolean;
  match: string | null;
  reports: number;
  ban: Ban | null;
}

export interface Report {
  by: number;
  match: string;
  reason: string;
  text: string;
  at: number;
}

export interface Desk {
  notice: string;
  maintenance_at: number | null;
  min_build: number;
  suspects: (Player & { reporters: number; list: Report[] })[];
  banned: Player[];
  actions: { at: number; by: string; what: string }[]; // newest first
}

export type Values = (number | null)[];

export interface History {
  start: number; // unix milliseconds
  step: number;
  online: Values;
  queued: Values;
  players: Values;
  matches: Values;
  capacity: Values;
  memory_mb: Values;
  requests: Values;
  network: Values;
  workers: Values;
  wait_ms: Values;
}

/** The server does not accept the key. */
export class WrongKey extends Error {}

export async function get<T>(path: string, key: string, signal?: AbortSignal): Promise<T> {
  const patience = AbortSignal.timeout(8000);
  const response = await fetch(path, {
    headers: { Authorization: "Bearer " + key },
    signal: signal ? AbortSignal.any([signal, patience]) : patience,
  });
  if (response.status === 401) throw new WrongKey();
  if (!response.ok) throw new Error("The coordinator answered with " + response.status);
  return (await response.json()) as T;
}

/** Throws with a sentence that can be shown if it was not done. */
export async function act<T>(key: string, order: Record<string, unknown>): Promise<T> {
  const response = await fetch("/api/act", {
    method: "POST",
    headers: { Authorization: "Bearer " + key, "Content-Type": "application/json" },
    body: JSON.stringify(order),
    signal: AbortSignal.timeout(8000),
  });
  if (response.status === 401) throw new WrongKey();
  const answer = (await response.json()) as T & { error?: string };
  if (!response.ok) throw new Error(answer.error ?? "The coordinator answered with " + response.status);
  return answer;
}
