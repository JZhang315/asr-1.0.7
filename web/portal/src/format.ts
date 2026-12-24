import type { FeedbackCategory, FeedbackStatus, Platform, RewardKind } from "./types";

const number = new Intl.NumberFormat("en");
const compact = new Intl.NumberFormat("en", { notation: "compact", maximumFractionDigits: 1 });
export const n = (v: number) => number.format(v);
/** 1,284 in full, 12.9K from ten thousand on. */
export const short = (v: number) => (Math.abs(v) < 10000 ? number.format(v) : compact.format(v));

export const dateTime = (ms: number) => (ms ? new Date(ms).toLocaleString(undefined, { dateStyle: "medium", timeStyle: "short" }) : "–");
export const date = (ms: number) => (ms ? new Date(ms).toLocaleDateString(undefined, { dateStyle: "medium" }) : "–");
/** "2026-03-09" (a calendar day, no time zone) -> "Mar 9". */
export const dayLabel = (day: string) => new Date(day + "T12:00:00").toLocaleDateString(undefined, { month: "short", day: "numeric" });

export function bytes(v: number): string {
  if (v < 1024) return `${v} B`;
  const units = ["KB", "MB", "GB"];
  let i = -1;
  do { v /= 1024; i++; } while (v >= 1024 && i < units.length - 1);
  return `${v < 10 ? v.toFixed(1) : Math.round(v)} ${units[i]}`;
}

export const rewardName: Record<RewardKind, string> = { random_login: "Daily login", winner: "Victory", streak: "Days in a row", birthday: "Birthday" };
export const rewardKinds: RewardKind[] = ["random_login", "winner", "streak", "birthday"];
export const platformName: Record<Platform, string> = { windows: "Windows", android: "Android", linux: "Linux", macos: "macOS", ios: "iOS" };
export const categoryName: Record<FeedbackCategory, string> = { bug: "Bug", suggestion: "Suggestion", account: "Account", other: "Other" };
export const statusName: Record<FeedbackStatus, string> = { open: "Open", in_progress: "In progress", closed: "Closed" };

/** Value of <input type="datetime-local"> in the browser's time zone; "" for 0. */
export function toLocalInput(ms: number): string {
  if (!ms) return "";
  const d = new Date(ms);
  return new Date(ms - d.getTimezoneOffset() * 60000).toISOString().slice(0, 16);
}
export const fromLocalInput = (s: string) => (s ? new Date(s).getTime() : 0);
