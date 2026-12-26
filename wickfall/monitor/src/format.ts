export function count(n: number): string {
  if (n < 10_000) return Math.round(n).toLocaleString("en-US");
  if (n < 1_000_000) return trim(n / 1000) + "K";
  return trim(n / 1_000_000) + "M";
}

function trim(n: number): string {
  return n >= 100 ? String(Math.round(n)) : n.toFixed(1).replace(/\.0$/, "");
}

export function percent(share: number): string {
  const p = share * 100;
  return (p > 0 && p < 1 ? "<1" : String(Math.round(p))) + "%";
}

export function ms(value: number): string {
  if (value === 0) return "0 ms";
  if (value >= 1000) return trim(value / 1000) + " s";
  if (value >= 10) return Math.round(value) + " ms";
  return value.toFixed(value >= 1 ? 1 : 2) + " ms";
}

/** For an axis, where all labels should look alike. */
export function msTick(value: number): string {
  return Number(value.toPrecision(3)) + " ms";
}

export function date(at: number): string {
  return new Date(at).toLocaleDateString([], { day: "numeric", month: "short", year: "numeric" });
}

/** `small`: also in KB, for what flows. */
export function memory(mb: number, small = false): string {
  if (small && mb < 1) return Math.round(mb * 1024) + " KB";
  return mb >= 1024 ? trim(mb / 1024) + " GB" : Math.round(mb) + " MB";
}

export function duration(seconds: number): string {
  const s = Math.max(0, Math.floor(seconds));
  if (s < 60) return s + " s";
  if (s < 600) return `${Math.floor(s / 60)} min ${s % 60} s`;
  if (s < 3600) return Math.floor(s / 60) + " min";
  if (s < 86_400) return `${Math.floor(s / 3600)} h ${Math.floor((s % 3600) / 60)} min`;
  return `${Math.floor(s / 86_400)} d ${Math.floor((s % 86_400) / 3600)} h`;
}

export function ago(seconds: number): string {
  const s = Math.max(0, seconds);
  if (s < 60) return "just now";
  if (s < 3600) return `${Math.floor(s / 60)} min ago`;
  return s < 86_400 ? `${Math.floor(s / 3600)} h ago` : `${Math.floor(s / 86_400)} d ago`;
}

export function day(unixSeconds: number): string {
  return new Date(unixSeconds * 1000).toLocaleString([], { day: "numeric", month: "short", year: "numeric", hour: "2-digit", minute: "2-digit", hour12: false });
}

export function clock(at: number, seconds = false): string {
  return new Date(at).toLocaleTimeString([], { hour: "2-digit", minute: "2-digit", ...(seconds && { second: "2-digit" }), hour12: false });
}
