import { useCallback, useEffect, useState } from "react";
import { api } from "../api";
import { date } from "../format";
import type { Ad, Home, News } from "../types";
import { Paragraphs } from "./News";

const AD_MS = 5000;

/** What a player sees first: the image advertisements one after the other, then the news, then the main page. */
export function Launch({ onDone }: { onDone: () => void }) {
  const [home, setHome] = useState<Home | null>(null);
  const [step, setStep] = useState(0);                 // 0..ads-1 = advertisement, ads = news

  useEffect(() => {
    let live = true;
    // Nothing here may keep a player from the main page.
    api.get<Home>("/api/home").then((h) => { if (live) { if (h.imageAds.length + h.news.length === 0) onDone(); else setHome(h); } }, () => live && onDone());
    return () => { live = false; };
  }, [onDone]);

  const count = home?.imageAds.length ?? 0;
  const next = useCallback(() => {
    if (!home) return;
    const after = step + 1;
    if (after < count || (after === count && home.news.length > 0)) setStep(after); else onDone();
  }, [home, step, count, onDone]);

  if (!home) return <main className="center"><p className="muted" role="status">Loading…</p></main>;
  const ad = home.imageAds[step];
  if (ad) return <AdSlide key={ad.id} ad={ad} index={step} count={count} onNext={next} onSkip={() => (home.news.length ? setStep(count) : onDone())} />;
  return <LaunchNews news={home.news} onDone={onDone} />;
}

function AdSlide({ ad, index, count, onNext, onSkip }: { ad: Ad; index: number; count: number; onNext: () => void; onSkip: () => void }) {
  const [ready, setReady] = useState(false);
  const [held, setHeld] = useState(false);
  // The time runs once the picture is visible, and stops while the player looks closer.
  useEffect(() => {
    if (!ready || held) return;
    const t = setTimeout(onNext, AD_MS);
    return () => clearTimeout(t);
  }, [ready, held, onNext]);

  return (
    <main className="adslide" aria-label={`Advertisement ${index + 1} of ${count}`} onPointerEnter={(e) => e.pointerType === "mouse" && setHeld(true)} onPointerLeave={() => setHeld(false)}>
      <img src={ad.image} alt={ad.text ? "" : ad.title} onLoad={() => setReady(true)} onError={onNext} />
      <div className="adbars" aria-hidden="true">
        {Array.from({ length: count }, (_, i) => <span key={i} className={i < index ? "done" : i === index && ready ? (held ? "run held" : "run") : ""}><i style={{ animationDuration: `${AD_MS}ms` }} /></span>)}
      </div>
      <button className="button skip" onClick={onSkip}>Skip</button>
      <div className="adtext">
        <div><span className="adlabel">Advertisement</span><h1>{ad.title}</h1>{ad.text && <p>{ad.text}</p>}</div>
        <button className="button primary" autoFocus onClick={onNext}>Next</button>
      </div>
    </main>
  );
}

function LaunchNews({ news, onDone }: { news: News[]; onDone: () => void }) {
  return (
    <main className="launchnews">
      <header><h1>News</h1><button className="button primary" autoFocus onClick={onDone}>Go to main page</button></header>
      {news.map((x) => (
        <article key={x.id}>
          {x.image && <img src={x.image} alt="" />}
          <div><h2>{x.title}</h2><p className="muted">{date(x.publishMs)}</p><Paragraphs text={x.body} max={3} /></div>
        </article>
      ))}
      <footer><button className="button primary" onClick={onDone}>Go to main page</button></footer>
    </main>
  );
}
