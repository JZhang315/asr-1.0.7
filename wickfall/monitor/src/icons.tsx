// A shape for each state, so that colour never has to say it alone.

export type Severity = "good" | "info" | "warning" | "critical";

export function StateIcon({ severity, label }: { severity: Severity; label?: string }) {
  const shared = { width: 16, height: 16, viewBox: "0 0 16 16", className: "icon " + severity, role: label ? "img" : undefined, "aria-label": label, "aria-hidden": label ? undefined : true };
  if (severity === "good")
    return (
      <svg {...shared}>
        <circle cx="8" cy="8" r="7" />
        <path className="glyph" d="M4.8 8.3 7 10.5l4.2-4.8" />
      </svg>
    );
  if (severity === "warning")
    return (
      <svg {...shared}>
        <path d="M8 1.2 15.3 14.2H.7z" strokeLinejoin="round" />
        <path className="glyph dark" d="M8 6v3.6M8 11.9v.1" />
      </svg>
    );
  if (severity === "critical")
    return (
      <svg {...shared}>
        <path d="M5 1h6l4 4v6l-4 4H5l-4-4V5z" />
        <path className="glyph" d="M5.6 5.6l4.8 4.8M10.4 5.6l-4.8 4.8" />
      </svg>
    );
  return (
    <svg {...shared}>
      <circle cx="8" cy="8" r="3" />
    </svg>
  );
}

const STROKES = {
  dashboard: "M4 4h6v7H4zM14 4h6v4h-6zM14 12h6v8h-6zM4 15h6v5H4z",
  servers: "M4 4h16v6H4zM4 14h16v6H4zM8 7h.01M8 17h.01M12 7h5M12 17h5",
  matches: "M5 4l14 14M19 4L5 18M4 15l4 4M20 15l-4 4",
  events: "M4 13h4l2-7 4 12 2-5h4",
  operators: "M12 3l8 3v5c0 5-3.4 8.4-8 10-4.6-1.6-8-5-8-10V6zM9 12l2 2 4-4",
  network: "M12 5v5M12 10L6 16M12 10l6 6M10 3h4v3h-4zM4 16h4v4H4zM16 16h4v4h-4z",
  workers: "M7 7h10v10H7zM10 3v4M14 3v4M10 17v4M14 17v4M3 10h4M3 14h4M17 10h4M17 14h4",
  memory: "M3 7h18v9H3zM7 10v3M11 10v3M15 10v3M5 16v3M10 16v3M14 16v3M19 16v3",
  clock: "M12 3a9 9 0 1 0 .01 0M12 7v5l3 2",
  players: "M9 11a3.5 3.5 0 1 0-.01 0M3 20c0-4 2.5-6 6-6s6 2 6 6M16 5a3 3 0 0 1 0 6M18 14c2 .8 3 3 3 6",
  queue: "M7 3h10M7 21h10M8 3c0 5 8 5 8 9s-8 4-8 9M16 3c0 5-8 5-8 9s8 4 8 9",
  leave: "M14 4H5v16h9M10 12h10M17 9l3 3-3 3",
} as const;
export type Sign = keyof typeof STROKES;

/** A line drawing beside a word, never instead of one. */
export function Icon({ sign, size = 20 }: { sign: Sign; size?: number }) {
  return (
    <svg className="sign" width={size} height={size} viewBox="0 0 24 24" aria-hidden="true">
      <path d={STROKES[sign]} />
    </svg>
  );
}

/** The lantern of Wickfall in a hexagon. */
export function Emblem({ size }: { size: number }) {
  return (
    <svg className="emblem" width={size} height={size} viewBox="0 0 64 64" aria-hidden="true">
      <path className="emblem-outer" d="M32 3l25 14.5v29L32 61 7 46.5v-29z" />
      <path className="emblem-inner" d="M32 11l18 10.5v21L32 53 14 42.500v-21z" />
      <path className="emblem-flame" d="M32 20c5 6 8 9.500 8 14.500a8 8 0 0 1-16 0C24 29.5 27 26 32 20z" />
    </svg>
  );
}
