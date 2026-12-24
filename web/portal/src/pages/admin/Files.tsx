import { useState } from "react";
import { api } from "../../api";
import { bytes, date, n, platformName } from "../../format";
import type { AdminRelease, Config, Platform, StoredFile } from "../../types";
import { Check, ConfirmButton, Dialog, Empty, Form, PageHead, Section, Select, Show, Tag, TextArea, TextField, messageOf, useLoad, Problem } from "../../ui";
import { UploadButton } from "./Upload";

export function Files({ config }: { config: Config | null }) {
  const list = useLoad("files", () => api.get<{ items: StoredFile[] }>("/api/admin/files"));
  const [error, setError] = useState("");
  const share = async (f: StoredFile, shared: boolean) => {
    setError("");
    try { await api.put(`/api/admin/files/${f.id}`, { shared }); } catch (e) { setError(messageOf(e)); }
    list.reload();
  };
  const remove = (f: StoredFile) => <ConfirmButton question={`Delete ${f.name}?`} action={() => api.remove(`/api/admin/files/${f.id}`)} onDone={list.reload}>Delete</ConfirmButton>;
  return (
    <>
      <PageHead title="Files and images" />
      {error && <Problem text={error} />}
      <Show of={list}>{(d) => {
        const images = d.items.filter((f) => f.kind === "image"), files = d.items.filter((f) => f.kind === "file");
        return (
          <>
            <Section title="Images" note="For advertisements and news">
              <UploadButton kind="image" label="Upload image" config={config} onUploaded={list.reload} />
              {images.length ? <ul className="gallery">{images.map((f) => <li key={f.id}><a href={f.url} target="_blank" rel="noreferrer"><img src={f.url} alt={f.name} loading="lazy" /></a><div><span className="clip">{f.name}</span><span className="muted">{bytes(f.size)}</span></div>{remove(f)}</li>)}</ul> : <Empty>No images yet.</Empty>}
            </Section>
            <Section title="Files" note="Players find shared files under Downloads">
              <UploadButton kind="file" label="Upload file" config={config} onUploaded={list.reload} />
              {files.length ? (
                <div className="scroll"><table>
                  <thead><tr><th>Name</th><th className="num">Size</th><th>Uploaded</th><th>Shared with players</th><th /></tr></thead>
                  <tbody>{files.map((f) => <tr key={f.id}><td><a href={f.url} download>{f.name}</a></td><td className="num">{bytes(f.size)}</td><td>{date(f.createdMs)} by {f.uploadedBy}</td><td><Check label={f.shared ? "Shared" : "Not shared"} checked={f.shared} onChange={(v) => void share(f, v)} /></td><td className="rowactions">{remove(f)}</td></tr>)}</tbody>
                </table></div>) : <Empty>No files yet.</Empty>}
            </Section>
          </>
        );
      }}</Show>
    </>
  );
}

export function Releases({ config }: { config: Config | null }) {
  const list = useLoad("releases", () => api.get<{ items: AdminRelease[] }>("/api/admin/releases"));
  const [edit, setEdit] = useState<AdminRelease | "new" | null>(null);
  return (
    <>
      <PageHead title="App versions" intro="Signed-in players can download the newest published version of each platform. The game client asks for updates here."
        actions={<button className="button primary" onClick={() => setEdit("new")}>New version</button>} />
      <Show of={list}>{(d) => d.items.length ? (
        <div className="scroll"><table>
          <thead><tr><th>Platform</th><th>Version</th><th>File</th><th>Added</th><th className="num">Downloads</th><th>State</th><th /></tr></thead>
          <tbody>{d.items.map((r) => (
            <tr key={r.id}><td>{platformName[r.platform]}</td><td><b>{r.version}</b></td><td>{r.fileName} <span className="muted">{bytes(r.size)}</span></td><td>{date(r.createdMs)}</td><td className="num">{n(r.downloads)}</td>
              <td>{r.published ? <Tag tone="good">Published</Tag> : <Tag>Draft</Tag>} {r.mandatory && <Tag tone="warn">Required</Tag>}</td>
              <td className="rowactions"><button className="button small" onClick={() => setEdit(r)}>Edit</button><ConfirmButton question={`Delete version ${r.version} for ${platformName[r.platform]}?`} action={() => api.remove(`/api/admin/releases/${r.id}`)} onDone={list.reload}>Delete</ConfirmButton></td></tr>))}</tbody>
        </table></div>) : <Empty>No version has been added yet.</Empty>}</Show>
      {edit && <EditRelease item={edit === "new" ? null : edit} config={config} onClose={() => setEdit(null)} onSaved={() => { setEdit(null); list.reload(); }} />}
    </>
  );
}

function EditRelease({ item, config, onClose, onSaved }: { item: AdminRelease | null; config: Config | null; onClose: () => void; onSaved: () => void }) {
  const [platform, setPlatform] = useState<Platform>(item?.platform ?? "windows");
  const [version, setVersion] = useState(item?.version ?? "");
  const [notes, setNotes] = useState(item?.notes ?? "");
  const [file, setFile] = useState<{ id: number; name: string; size: number } | null>(item ? { id: item.fileId, name: item.fileName, size: item.size } : null);
  const [mandatory, setMandatory] = useState(item?.mandatory ?? false);
  const [published, setPublished] = useState(item?.published ?? true);
  return (
    <Dialog title={item ? "Edit version" : "New version"} onClose={onClose}>
      <Form label="App version" onSubmit={async () => {
        if (!file) throw new Error("Upload the application package first.");
        const body = { platform, version, notes, fileId: file.id, mandatory, published };
        await (item ? api.put(`/api/admin/releases/${item.id}`, body) : api.post("/api/admin/releases", body));
        onSaved();
      }}>
        <div className="cols">
          <Select label="Platform" value={platform} onChange={setPlatform} options={Object.entries(platformName) as [Platform, string][]} />
          <TextField label="Version" value={version} onChange={setVersion} required maxLength={40} hint="For example 1.2.0" />
        </div>
        <div className="field"><span className="label">Application package</span>
          {file && <p>{file.name} <span className="muted">{bytes(file.size)}</span></p>}
          <UploadButton kind="app" label={file ? "Upload another file" : "Upload package"} config={config} onUploaded={setFile} />
        </div>
        <TextArea label="What is new (optional)" value={notes} onChange={setNotes} maxLength={4000} rows={4} />
        <Check label="Required update" hint="The game client tells players with an older version that they must update" checked={mandatory} onChange={setMandatory} />
        <Check label="Published" checked={published} onChange={setPublished} />
      </Form>
    </Dialog>
  );
}
