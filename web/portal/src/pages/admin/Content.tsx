import { useState } from "react";
import { api } from "../../api";
import { dateTime, fromLocalInput, toLocalInput } from "../../format";
import type { AdminAd, AdminNews, Config } from "../../types";
import { Check, ConfirmButton, Dialog, Empty, Form, PageHead, Select, Show, Tag, TextArea, TextField, useLoad } from "../../ui";
import { ImagePicker } from "./Upload";

function adState(a: AdminAd): { text: string; tone: "good" | "plain" | "warn" } {
  const now = Date.now();
  if (!a.active) return { text: "Off", tone: "plain" };
  if (a.endMs && now >= a.endMs) return { text: "Ended", tone: "plain" };
  if (a.startMs && now < a.startMs) return { text: "Scheduled", tone: "warn" };
  return { text: "Shown", tone: "good" };
}

export function Ads({ config }: { config: Config | null }) {
  const list = useLoad("ads", () => api.get<{ items: AdminAd[] }>("/api/admin/ads"));
  const [edit, setEdit] = useState<AdminAd | "new" | null>(null);
  return (
    <>
      <PageHead title="Advertisements" intro="After signing in, players see the image advertisements in this order, then the news. Text advertisements stay on the main page."
        actions={<><a className="button" href="#/launch">Preview</a><button className="button primary" onClick={() => setEdit("new")}>New advertisement</button></>} />
      <Show of={list}>{(d) => d.items.length ? (
        <div className="scroll"><table>
          <thead><tr><th className="num">Order</th><th>Image</th><th>Title</th><th>Period</th><th>State</th><th /></tr></thead>
          <tbody>{d.items.map((a) => { const s = adState(a); return (
            <tr key={a.id}><td className="num">{a.sortOrder}</td><td>{a.image ? <img className="thumb" src={a.image} alt="" loading="lazy" /> : <span className="muted">Text</span>}</td><td><b>{a.title}</b>{a.text && <div className="clip muted">{a.text}</div>}</td>
              <td>{a.startMs || a.endMs ? <>{a.startMs ? dateTime(a.startMs) : "Now"} – {a.endMs ? dateTime(a.endMs) : "open"}</> : "Always"}</td><td><Tag tone={s.tone}>{s.text}</Tag></td>
              <td className="rowactions"><button className="button small" onClick={() => setEdit(a)}>Edit</button><ConfirmButton question={`Delete "${a.title}"?`} action={() => api.remove(`/api/admin/ads/${a.id}`)} onDone={list.reload}>Delete</ConfirmButton></td></tr>); })}</tbody>
        </table></div>) : <Empty>There are no advertisements. Players go straight to the news.</Empty>}</Show>
      {edit && <EditAd ad={edit === "new" ? null : edit} next={Math.max(0, ...(list.data?.items.map((a) => a.sortOrder) ?? [])) + 1} config={config} onClose={() => setEdit(null)} onSaved={() => { setEdit(null); list.reload(); }} />}
    </>
  );
}

function EditAd({ ad, next, config, onClose, onSaved }: { ad: AdminAd | null; next: number; config: Config | null; onClose: () => void; onSaved: () => void }) {
  const [type, setType] = useState<"image" | "text">(ad?.type ?? "image");
  const [title, setTitle] = useState(ad?.title ?? "");
  const [text, setText] = useState(ad?.text ?? "");
  const [imageId, setImage] = useState(ad?.imageId ?? 0);
  const [order, setOrder] = useState(String(ad?.sortOrder ?? next));
  const [active, setActive] = useState(ad?.active ?? true);
  const [start, setStart] = useState(toLocalInput(ad?.startMs ?? 0));
  const [end, setEnd] = useState(toLocalInput(ad?.endMs ?? 0));
  return (
    <Dialog title={ad ? "Edit advertisement" : "New advertisement"} onClose={onClose} wide>
      <Form label="Advertisement" onSubmit={async () => {
        const body = { type, title, text, imageId, sortOrder: Number(order), active, startMs: fromLocalInput(start), endMs: fromLocalInput(end) };
        await (ad ? api.put(`/api/admin/ads/${ad.id}`, body) : api.post("/api/admin/ads", body));
        onSaved();
      }}>
        <Select label="Kind" value={type} onChange={setType} options={[["image", "Image, shown after signing in"], ["text", "Text, shown on the main page"]]} />
        <TextField label="Title" value={title} onChange={setTitle} required maxLength={120} />
        <TextArea label={type === "image" ? "Text (optional)" : "Text"} value={text} onChange={setText} required={type === "text"} maxLength={500} rows={3} />
        {type === "image" && <ImagePicker value={imageId} onChange={setImage} config={config} />}
        <div className="cols">
          <TextField label="Order" type="number" value={order} onChange={setOrder} required hint="Lower numbers come first" />
          <TextField label="Start (optional)" type="datetime-local" value={start} onChange={setStart} />
          <TextField label="End (optional)" type="datetime-local" value={end} onChange={setEnd} />
        </div>
        <Check label="Show this advertisement" checked={active} onChange={setActive} />
      </Form>
    </Dialog>
  );
}

export function NewsAdmin({ config }: { config: Config | null }) {
  const list = useLoad("news", () => api.get<{ items: AdminNews[] }>("/api/admin/news"));
  const [edit, setEdit] = useState<AdminNews | "new" | null>(null);
  return (
    <>
      <PageHead title="News" intro="Players see the five newest after the advertisements." actions={<button className="button primary" onClick={() => setEdit("new")}>New article</button>} />
      <Show of={list}>{(d) => d.items.length ? (
        <div className="scroll"><table>
          <thead><tr><th>Title</th><th>Published</th><th>State</th><th /></tr></thead>
          <tbody>{d.items.map((x) => (
            <tr key={x.id}><td><b>{x.title}</b><div className="clip muted">{x.body}</div></td><td>{dateTime(x.publishMs)}</td>
              <td>{!x.published ? <Tag>Draft</Tag> : x.publishMs > Date.now() ? <Tag tone="warn">Scheduled</Tag> : <Tag tone="good">Published</Tag>} {x.pinned && <Tag>Pinned</Tag>}</td>
              <td className="rowactions"><button className="button small" onClick={() => setEdit(x)}>Edit</button><ConfirmButton question={`Delete "${x.title}"?`} action={() => api.remove(`/api/admin/news/${x.id}`)} onDone={list.reload}>Delete</ConfirmButton></td></tr>))}</tbody>
        </table></div>) : <Empty>There is no news yet.</Empty>}</Show>
      {edit && <EditNews item={edit === "new" ? null : edit} config={config} onClose={() => setEdit(null)} onSaved={() => { setEdit(null); list.reload(); }} />}
    </>
  );
}

function EditNews({ item, config, onClose, onSaved }: { item: AdminNews | null; config: Config | null; onClose: () => void; onSaved: () => void }) {
  const [title, setTitle] = useState(item?.title ?? "");
  const [body, setBody] = useState(item?.body ?? "");
  const [imageId, setImage] = useState(item?.imageId ?? 0);
  const [pinned, setPinned] = useState(item?.pinned ?? false);
  const [published, setPublished] = useState(item?.published ?? true);
  const [publish, setPublish] = useState(toLocalInput(item?.publishMs ?? 0));
  // The field has minutes only: keep the exact time unless it was edited.
  const publishMs = item && publish === toLocalInput(item.publishMs) ? item.publishMs : fromLocalInput(publish);
  return (
    <Dialog title={item ? "Edit article" : "New article"} onClose={onClose} wide>
      <Form label="Article" onSubmit={async () => {
        const data = { title, body, imageId, pinned, published, publishMs };
        await (item ? api.put(`/api/admin/news/${item.id}`, data) : api.post("/api/admin/news", data));
        onSaved();
      }}>
        <TextField label="Title" value={title} onChange={setTitle} required maxLength={200} />
        <TextArea label="Text" value={body} onChange={setBody} required maxLength={20000} rows={10} hint="Leave a blank line between paragraphs." />
        <ImagePicker value={imageId} onChange={setImage} config={config} optional />
        <TextField label="Publish at (optional)" type="datetime-local" value={publish} onChange={setPublish} hint="Empty: right away" />
        <Check label="Published" hint="Turn off to keep it as a draft" checked={published} onChange={setPublished} />
        <Check label="Keep at the top" checked={pinned} onChange={setPinned} />
      </Form>
    </Dialog>
  );
}
