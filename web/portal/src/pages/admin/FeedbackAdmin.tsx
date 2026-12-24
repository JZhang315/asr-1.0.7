import { useState } from "react";
import { api, query } from "../../api";
import { categoryName, dateTime, statusName } from "../../format";
import type { Feedback, FeedbackStatus, Paged } from "../../types";
import { Dialog, Empty, Form, PageHead, Pager, Select, Show, Tag, TextArea, useLoad } from "../../ui";
import { statusTone } from "../Player";

export function FeedbackAdmin() {
  const [status, setStatus] = useState<FeedbackStatus | "">("");
  const [page, setPage] = useState(1);
  const [open, setOpen] = useState<Feedback | null>(null);
  const list = useLoad(`feedback|${status}|${page}`, () => api.get<Paged<Feedback>>("/api/admin/feedback" + query({ status, page, limit: 20 })));
  return (
    <>
      <PageHead title="Feedback" />
      <div className="filters"><select aria-label="State" value={status} onChange={(e) => { setStatus(e.target.value as FeedbackStatus | ""); setPage(1); }}><option value="">All messages</option>{Object.entries(statusName).map(([k, v]) => <option key={k} value={k}>{v}</option>)}</select></div>
      <Show of={list}>{(d) => d.items.length ? (
        <>
          <div className="scroll"><table>
            <thead><tr><th>Received</th><th>Player</th><th>Category</th><th>Message</th><th>State</th><th /></tr></thead>
            <tbody>{d.items.map((f) => (
              <tr key={f.id}><td>{dateTime(f.createdMs)}</td><td><a href={`#/admin/accounts/${f.accountId}`}>{f.username}</a></td><td>{categoryName[f.category]}</td><td><b>{f.title}</b><div className="clip muted">{f.message}</div></td>
                <td><Tag tone={statusTone[f.status]}>{statusName[f.status]}</Tag></td><td className="rowactions"><button className="button small" onClick={() => setOpen(f)}>{f.reply ? "Open" : "Answer"}</button></td></tr>))}</tbody>
          </table></div>
          <Pager page={page} limit={20} total={d.total} onPage={setPage} />
        </>) : <Empty>{status ? "No messages in this state." : "No player has sent feedback yet."}</Empty>}</Show>
      {open && <Answer item={open} onClose={() => setOpen(null)} onSaved={() => { setOpen(null); list.reload(); }} />}
    </>
  );
}

function Answer({ item, onClose, onSaved }: { item: Feedback; onClose: () => void; onSaved: () => void }) {
  const [status, setStatus] = useState<FeedbackStatus>(item.status === "open" ? "closed" : item.status);
  const [reply, setReply] = useState(item.reply);
  return (
    <Dialog title={item.title} onClose={onClose} wide>
      <p className="muted">{item.username}, {categoryName[item.category]}, {dateTime(item.createdMs)}</p>
      <p className="pre">{item.message}</p>
      <Form label="Answer feedback" onSubmit={async () => { await api.put(`/api/admin/feedback/${item.id}`, { status, reply }); onSaved(); }}>
        <TextArea label="Answer" value={reply} onChange={setReply} maxLength={4000} hint={item.repliedBy ? `Last answered by ${item.repliedBy}, ${dateTime(item.repliedMs)}` : "The player sees it on the feedback page."} />
        <Select label="State" value={status} onChange={setStatus} options={Object.entries(statusName) as [FeedbackStatus, string][]} />
      </Form>
    </Dialog>
  );
}
