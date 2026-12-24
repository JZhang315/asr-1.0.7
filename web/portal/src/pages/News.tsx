import { useState } from "react";
import { api, query } from "../api";
import { date } from "../format";
import type { News, Paged } from "../types";
import { Empty, PageHead, Pager, Show, Tag, useLoad } from "../ui";

/** News text is plain text: blank lines separate paragraphs, single line breaks are kept. */
export function Paragraphs({ text, max }: { text: string; max?: number }) {
  const all = text.replace(/\r/g, "").split(/\n{2,}/);
  return <div className="prose">{all.slice(0, max).map((p, i) => <p key={i}>{p}</p>)}{max && all.length > max ? <p>…</p> : null}</div>;
}

export function NewsRow({ item }: { item: News }) {
  return (
    <a className={item.image ? "newsrow withimage" : "newsrow"} href={`#/news/${item.id}`}>
      {item.image && <img src={item.image} alt="" loading="lazy" />}
      <span><b>{item.title}</b><small className="muted">{item.pinned && <Tag>Pinned</Tag>} {date(item.publishMs)}</small><span className="clip">{item.body}</span></span>
    </a>
  );
}

export function NewsPage() {
  const [page, setPage] = useState(1);
  const limit = 10;
  const list = useLoad(`news${page}`, () => api.get<Paged<News>>("/api/news" + query({ page, limit })));
  return (
    <>
      <PageHead title="News" />
      <Show of={list}>{(d) => d.items.length ? <><div className="rows">{d.items.map((x) => <NewsRow key={x.id} item={x} />)}</div><Pager page={page} limit={limit} total={d.total} onPage={setPage} /></> : <Empty>There is no news yet.</Empty>}</Show>
    </>
  );
}

export function NewsArticle({ id }: { id: string }) {
  const item = useLoad(`news/${id}`, () => api.get<News>(`/api/news/${encodeURIComponent(id)}`));
  return (
    <article className="article">
      <a className="link" href="#/news">All news</a>
      <Show of={item}>{(x) => <><h1>{x.title}</h1><p className="muted">{date(x.publishMs)}</p>{x.image && <img src={x.image} alt="" />}<Paragraphs text={x.body} /></>}</Show>
    </article>
  );
}
