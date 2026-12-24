// The battlefield of the game (120 x 60 units, bases at both ends) as chalk lines on the ground.
export function ArenaMap() {
  return (
    <svg className="map" viewBox="0 0 120 60" aria-hidden="true">
      <g fill="none" stroke="currentColor" strokeWidth="0.35">
        <rect x="2" y="2" width="116" height="56" rx="1.5" />
        <path d="M60 2v56" />
        <circle cx="60" cy="30" r="9" />
        <path d="M2 14h15v32H2M118 14h-15v32h15" />
        <path d="M17 30h34M69 30h34" strokeDasharray="1.6 1.6" />
        <path d="M17 20C34 6 86 6 103 20M17 40c17 14 69 14 86 0" strokeDasharray="1.6 1.6" />
      </g>
      <circle className="ember" cx="8" cy="30" r="3.4" /><circle className="tide" cx="112" cy="30" r="3.4" />
      <g className="ember"><circle cx="38" cy="30" r="1.1" /><circle cx="41.5" cy="28" r="1.1" /><circle cx="41.5" cy="32" r="1.1" /><circle cx="33" cy="12.2" r="1.7" /><circle cx="52" cy="27" r="1.7" /></g>
      <g className="tide"><circle cx="77" cy="30" r="1.1" /><circle cx="73.5" cy="28" r="1.1" /><circle cx="73.5" cy="32" r="1.1" /><circle cx="86" cy="47.8" r="1.7" /><circle cx="67" cy="34" r="1.7" /></g>
    </svg>
  );
}
