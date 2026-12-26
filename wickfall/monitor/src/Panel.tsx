import type { ReactNode } from "react";

/** The frame around everything: cut corners, and light on its edges. */
export function Panel({ title, about, tone = "blue", actions, className = "", id, children }: { title?: string; about?: ReactNode; tone?: "blue" | "violet" | "both" | "alarm"; actions?: ReactNode; className?: string; id?: string; children: ReactNode }) {
  return (
    <section className={`panel ${tone} ${className}`} id={id} aria-label={title}>
      {title && (
        <div className="panel-head">
          <div>
            <h2>{title}</h2>
            {about && <p className="note">{about}</p>}
          </div>
          {actions && <div className="row">{actions}</div>}
        </div>
      )}
      {children}
    </section>
  );
}
