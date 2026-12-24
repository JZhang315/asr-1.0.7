import type { FileKind, StoredFile } from "./types";

export class ApiError extends Error {
  constructor(readonly status: number, message: string) { super(message); }
}

// Called when the server no longer knows this browser's session.
let onSignedOut = () => {};
export function setSignedOutHandler(fn: () => void) { onSignedOut = fn; }

function failure(status: number, text: string): ApiError {
  let message = "The server answered with an error. Try again in a moment.";
  try {
    const parsed: unknown = JSON.parse(text);
    if (parsed && typeof parsed === "object" && "error" in parsed) message = String(parsed.error);
  } catch { /* not JSON: keep the general message */ }
  if (status === 401) onSignedOut();
  return new ApiError(status, message);
}

async function send<T>(method: string, path: string, body?: unknown): Promise<T> {
  let res: Response;
  try {
    res = await fetch(path, {
      method,
      credentials: "same-origin",
      headers: { "X-Arena-Portal": "1", ...(body === undefined ? {} : { "Content-Type": "application/json" }) },
      body: body === undefined ? undefined : JSON.stringify(body),
    });
  } catch {
    throw new ApiError(0, "The server cannot be reached. Check your connection and try again.");
  }
  const text = await res.text();
  if (!res.ok) throw failure(res.status, text);
  return JSON.parse(text) as T;
}

export const api = {
  get: <T>(path: string) => send<T>("GET", path),
  post: <T>(path: string, body: unknown = {}) => send<T>("POST", path, body),
  put: <T>(path: string, body: unknown) => send<T>("PUT", path, body),
  remove: (path: string) => send<{ ok: boolean }>("DELETE", path),
};

export function query(params: Record<string, string | number | undefined>): string {
  const q = new URLSearchParams();
  for (const [k, v] of Object.entries(params)) if (v !== undefined && v !== "") q.set(k, String(v));
  const s = q.toString();
  return s ? `?${s}` : "";
}

/** Uploads the file as the request body. XMLHttpRequest, because fetch cannot report upload progress. */
export function upload(file: File, kind: FileKind, shared: boolean, onProgress: (fraction: number) => void): Promise<StoredFile> {
  return new Promise((resolve, reject) => {
    const x = new XMLHttpRequest();
    x.open("POST", "/api/admin/files" + query({ kind, name: file.name, shared: shared ? "1" : undefined }));
    x.setRequestHeader("X-Arena-Portal", "1");
    x.setRequestHeader("Content-Type", "application/octet-stream");
    x.upload.onprogress = (e) => { if (e.lengthComputable) onProgress(e.loaded / e.total); };
    x.onload = () => (x.status < 300 ? resolve(JSON.parse(x.responseText) as StoredFile) : reject(failure(x.status, x.responseText)));
    x.onerror = () => reject(new ApiError(0, "The upload was interrupted. Check your connection and try again."));
    x.send(file);
  });
}
