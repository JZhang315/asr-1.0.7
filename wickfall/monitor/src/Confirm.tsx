import { useState } from "react";

/** A button that asks once more before doing something that cannot be taken back. */
export function Confirm({ label, question, disabled, onConfirm }: { label: string; question: string; disabled?: boolean; onConfirm: () => void }) {
  const [asking, setAsking] = useState(false);
  if (!asking || disabled)
    return (
      <button type="button" className="quiet" disabled={disabled} onClick={() => setAsking(true)}>
        {label}
      </button>
    );
  return (
    <span className="confirm" role="group" aria-label={question}>
      {question}
      <button
        type="button"
        autoFocus
        onClick={() => {
          setAsking(false);
          onConfirm();
        }}
      >
        {label}
      </button>
      <button type="button" className="quiet" onClick={() => setAsking(false)}>
        No
      </button>
    </span>
  );
}
