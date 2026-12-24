import { useCallback, useEffect, useId, useRef, useState, type FormEvent, type ReactNode } from "react";
import { n } from "./format";

// ---------------------------------------------------------------- data loading

export interface Loaded<T> { data: T | undefined; error: string; busy: boolean; reload: () => void }

/** Loads when `key` changes. Keeps the previous data on screen while newer data is on its way. */
export function useLoad<T>(key: string, fn: () => Promise<T>): Loaded<T> {
  const [state, setState] = useState<{ data?: T; error: string; busy: boolean }>({ error: "", busy: true });
  const [turn, setTurn] = useState(0);
  const latest = useRef(fn);
  latest.current = fn;
  useEffect(() => {
    let live = true;
    setState((s) => ({ ...s, busy: true, error: "" }));
    latest.current().then(
      (data) => live && setState({ data, error: "", busy: false }),
      (e: unknown) => live && setState((s) => ({ ...s, error: messageOf(e), busy: false })),
    );
    return () => { live = false; };
  }, [key, turn]);
  const reload = useCallback(() => setTurn((t) => t + 1), []);
  return { data: state.data, error: state.error, busy: state.busy, reload };
}

export const messageOf = (e: unknown) => (e instanceof Error ? e.message : String(e));

/** Renders loaded data, or why there is none. */
export function Show<T>({ of, children }: { of: Loaded<T>; children: (data: T) => ReactNode }) {
  if (of.data !== undefined) {
    return (
      <div className={of.busy ? "stale" : undefined}>
        {of.error && <Problem text={of.error} retry={of.reload} />}
        {children(of.data)}
      </div>
    );
  }
  if (of.error) return <Problem text={of.error} retry={of.reload} />;
  return <p className="muted" role="status">Loading…</p>;
}

export function Problem({ text, retry }: { text: string; retry?: () => void }) {
  return (
    <div className="problem" role="alert">
      <span>{text}</span>
      {retry && <button className="button small" onClick={retry}>Try again</button>}
    </div>
  );
}

export function Empty({ children }: { children: ReactNode }) { return <p className="empty">{children}</p>; }

// ---------------------------------------------------------------- layout

export function PageHead({ title, intro, actions }: { title: string; intro?: ReactNode; actions?: ReactNode }) {
  return (
    <header className="pagehead">
      <div>
        <h1>{title}</h1>
        {intro && <p className="muted">{intro}</p>}
      </div>
      {actions && <div className="actions">{actions}</div>}
    </header>
  );
}

export function Section({ title, note, children }: { title: string; note?: ReactNode; children: ReactNode }) {
  return (
    <section className="section">
      <div className="sectionhead"><h2>{title}</h2>{note && <span className="muted">{note}</span>}</div>
      {children}
    </section>
  );
}

export function Tag({ tone = "plain", children }: { tone?: "plain" | "good" | "warn" | "bad"; children: ReactNode }) {
  return <span className={`tag ${tone}`}>{children}</span>;
}

export function Coins({ value, plus }: { value: number; plus?: boolean }) {
  return <span className="coins"><i aria-hidden="true" />{plus ? "+" : ""}{n(value)}<span className="sr"> coins</span></span>;
}

export function Pager({ page, limit, total, onPage }: { page: number; limit: number; total: number; onPage: (p: number) => void }) {
  const pages = Math.max(1, Math.ceil(total / limit));
  if (pages === 1) return null;
  return (
    <nav className="pager" aria-label="Pages">
      <button className="button small" disabled={page <= 1} onClick={() => onPage(page - 1)}>Previous</button>
      <span className="muted">Page {page} of {pages}</span>
      <button className="button small" disabled={page >= pages} onClick={() => onPage(page + 1)}>Next</button>
    </nav>
  );
}

// ---------------------------------------------------------------- forms

export function Field({ label, hint, children }: { label: string; hint?: ReactNode; children: (id: string, hintId: string | undefined) => ReactNode }) {
  const id = useId();
  const hintId = hint ? id + "-hint" : undefined;
  return (
    <div className="field">
      <label htmlFor={id}>{label}</label>
      {children(id, hintId)}
      {hint && <p className="hint" id={hintId}>{hint}</p>}
    </div>
  );
}

type TextProps = {
  label: string; value: string; onChange: (v: string) => void; hint?: ReactNode; type?: string; required?: boolean;
  maxLength?: number; minLength?: number; autoComplete?: string; disabled?: boolean; min?: string | number; max?: string | number; inputMode?: "numeric" | "text"; autoFocus?: boolean;
};
export function TextField({ label, value, onChange, hint, type = "text", ...rest }: TextProps) {
  return (
    <Field label={label} hint={hint}>
      {(id, hintId) => <input id={id} aria-describedby={hintId} type={type} value={value} onChange={(e) => onChange(e.target.value)} {...rest} />}
    </Field>
  );
}
export function TextArea({ label, value, onChange, hint, rows = 5, ...rest }: { label: string; value: string; onChange: (v: string) => void; hint?: ReactNode; rows?: number; required?: boolean; maxLength?: number }) {
  return (
    <Field label={label} hint={hint}>
      {(id, hintId) => <textarea id={id} aria-describedby={hintId} rows={rows} value={value} onChange={(e) => onChange(e.target.value)} {...rest} />}
    </Field>
  );
}
export function Select<T extends string>({ label, value, onChange, options, hint }: { label: string; value: T; onChange: (v: T) => void; options: [T, string][]; hint?: ReactNode }) {
  return (
    <Field label={label} hint={hint}>
      {(id, hintId) => (
        <select id={id} aria-describedby={hintId} value={value} onChange={(e) => onChange(e.target.value as T)}>
          {options.map(([v, text]) => <option key={v} value={v}>{text}</option>)}
        </select>
      )}
    </Field>
  );
}
export function Check({ label, checked, onChange, hint, disabled }: { label: string; checked: boolean; onChange: (v: boolean) => void; hint?: ReactNode; disabled?: boolean }) {
  return (
    <label className="check">
      <input type="checkbox" checked={checked} disabled={disabled} onChange={(e) => onChange(e.target.checked)} />
      <span>{label}{hint && <small className="hint">{hint}</small>}</span>
    </label>
  );
}

/** A form that shows what went wrong next to its button and cannot be sent twice. */
export function Form({ submit, label, busyLabel, onSubmit, children, extra }: {
  submit?: string; label: string; busyLabel?: string; onSubmit: () => Promise<void>; children: ReactNode; extra?: ReactNode;
}) {
  const [busy, setBusy] = useState(false);
  const [error, setError] = useState("");
  const alive = useRef(true);
  useEffect(() => { alive.current = true; return () => { alive.current = false; }; }, []);
  async function run(e: FormEvent) {
    e.preventDefault();
    if (busy) return;
    setBusy(true);
    setError("");
    try { await onSubmit(); }
    catch (x) { if (alive.current) setError(messageOf(x)); }
    if (alive.current) setBusy(false);
  }
  return (
    <form className="form" aria-label={label} onSubmit={run}>
      {children}
      {error && <Problem text={error} />}
      <div className="actions">
        <button className="button primary" disabled={busy}>{busy ? busyLabel ?? "Saving…" : submit ?? "Save"}</button>
        {extra}
      </div>
    </form>
  );
}

// ---------------------------------------------------------------- dialogs

export function Dialog({ title, onClose, children, wide }: { title: string; onClose: () => void; children: ReactNode; wide?: boolean }) {
  const ref = useRef<HTMLDialogElement>(null);
  const titleId = useId();
  useEffect(() => { ref.current?.showModal(); }, []);
  return (
    <dialog ref={ref} className={wide ? "wide" : undefined} aria-labelledby={titleId} onClose={onClose}
      onMouseDown={(e) => { if (e.target === ref.current) ref.current?.close(); }}>
      <div className="dialog">
        <header><h2 id={titleId}>{title}</h2><button className="icon" aria-label="Close" onClick={() => ref.current?.close()}>×</button></header>
        {children}
      </div>
    </dialog>
  );
}

/** Asks before something is deleted; stays open and explains when the server refuses. */
export function ConfirmButton({ children, question, action, onDone }: { children: ReactNode; question: string; action: () => Promise<unknown>; onDone: () => void }) {
  const [open, setOpen] = useState(false);
  return (
    <>
      <button className="button small danger" onClick={() => setOpen(true)}>{children}</button>
      {open && (
        <Dialog title={question} onClose={() => setOpen(false)}>
          <Form label={question} submit={typeof children === "string" ? children : "Delete"} busyLabel="Working…" onSubmit={async () => { await action(); setOpen(false); onDone(); }}
            extra={<button type="button" className="button" onClick={() => setOpen(false)}>Cancel</button>}>
            <p className="muted">This cannot be undone.</p>
          </Form>
        </Dialog>
      )}
    </>
  );
}
