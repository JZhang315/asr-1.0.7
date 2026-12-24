import { useId, useRef, useState } from "react";
import { api, upload } from "../../api";
import { bytes } from "../../format";
import type { Config, FileKind, StoredFile } from "../../types";
import { Problem, messageOf, useLoad } from "../../ui";

/** File chooser that uploads at once and shows the progress. */
export function UploadButton({ kind, label, config, shared, onUploaded, primary }: { kind: FileKind; label: string; config: Config | null; shared?: boolean; onUploaded: (f: StoredFile) => void; primary?: boolean }) {
  const input = useRef<HTMLInputElement>(null);
  const [progress, setProgress] = useState<number | null>(null);
  const [error, setError] = useState("");
  const limit = (kind === "image" ? config?.maxImageMb : config?.maxUploadMb) ?? 0;
  const pick = async (file: File | undefined) => {
    if (!file) return;
    setError("");
    if (limit && file.size > limit * 1024 * 1024) { setError(`${file.name} has ${bytes(file.size)}. The limit is ${limit} MB.`); return; }
    setProgress(0);
    try { onUploaded(await upload(file, kind, shared ?? false, setProgress)); }
    catch (e) { setError(messageOf(e)); }
    setProgress(null);
    if (input.current) input.current.value = "";
  };
  return (
    <div className="upload">
      <input ref={input} type="file" hidden accept={kind === "image" ? "image/png,image/jpeg,image/gif,image/webp" : undefined} onChange={(e) => void pick(e.target.files?.[0])} />
      <button type="button" className={primary ? "button primary" : "button"} disabled={progress !== null} onClick={() => input.current?.click()}>{progress === null ? label : `Uploading ${Math.round(progress * 100)}%`}</button>
      {progress !== null && <progress value={progress} max={1} aria-label="Upload" />}
      {error && <Problem text={error} />}
    </div>
  );
}

/** Choose one of the uploaded images, or upload a new one. */
export function ImagePicker({ value, onChange, config, optional }: { value: number; onChange: (id: number) => void; config: Config | null; optional?: boolean }) {
  const images = useLoad("images", () => api.get<{ items: StoredFile[] }>("/api/admin/files?kind=image"));
  const name = useId();
  return (
    <fieldset className="images">
      <legend>Image{optional ? " (optional)" : ""}</legend>
      <div className="imagegrid">
        {optional && <label className="none"><input type="radio" name={name} checked={value === 0} onChange={() => onChange(0)} /><span>No image</span></label>}
        {images.data?.items.map((f) => <label key={f.id}><input type="radio" name={name} checked={value === f.id} onChange={() => onChange(f.id)} /><img src={f.url} alt={f.name} title={f.name} loading="lazy" /></label>)}
      </div>
      {images.error && <Problem text={images.error} retry={images.reload} />}
      <UploadButton kind="image" label="Upload image" config={config} onUploaded={(f) => { onChange(f.id); images.reload(); }} />
      <p className="hint">PNG, JPEG, GIF or WebP</p>
    </fieldset>
  );
}
