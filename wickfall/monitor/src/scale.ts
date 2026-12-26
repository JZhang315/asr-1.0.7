import type { Values } from "./api.ts";

/** Round numbers from 0 up to at least `max`, about `wanted` steps of them. */
export function ticks(max: number, wanted = 4, whole = false): number[] {
  if (!(max > 0)) return whole ? [0, 1] : [0, 0.5, 1];
  const rough = max / wanted;
  const magnitude = 10 ** Math.floor(Math.log10(rough));
  let step = ([1, 2, 5, 10].find((s) => s * magnitude >= rough * 0.999) ?? 10) * magnitude;
  if (whole) step = Math.max(1, Math.round(step));
  const out: number[] = [];
  for (let i = 0; ; i++) {
    const at = Number((i * step).toPrecision(12));
    out.push(at);
    if (at >= max * 0.999) return out;
  }
}

/** Moments on the clock that make good labels: every full 5 minutes, hour and so on. */
export function timeTicks(start: number, end: number, wanted = 5): number[] {
  const minute = 60_000;
  const steps = [1, 2, 5, 10, 15, 30, 60, 120, 180, 240, 360, 720].map((m) => m * minute);
  const step = steps.find((s) => (end - start) / s <= wanted) ?? 1440 * minute;
  const offset = new Date(start).getTimezoneOffset() * minute; // so that they are full hours here
  const out: number[] = [];
  for (let at = Math.ceil((start - offset) / step) * step + offset; at <= end; at += step) out.push(at);
  return out;
}

/** Runs of known values, as [first, last]. A line has to stop where nothing is known. */
export function runs(values: Values): [number, number][] {
  const out: [number, number][] = [];
  let first = -1;
  for (let i = 0; i <= values.length; i++) {
    const known = i < values.length && values[i] !== null;
    if (known && first < 0) first = i;
    if (!known && first >= 0) {
      out.push([first, i - 1]);
      first = -1;
    }
  }
  return out;
}

export function lastKnown(values: Values): number | null {
  for (let i = values.length - 1; i >= 0; i--) if (values[i] != null) return values[i]!;
  return null;
}
