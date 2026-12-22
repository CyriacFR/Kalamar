// Play page: "prepare the game". The installed game translates the visual effects of its own files once, so the first
// matches do not stop to do it (docs/shader-preparation.md). Offered while it is not complete, started on a click, put
// off for this session with "Later"; starting a game ends it and what is done is kept.
import { useCallback, useEffect, useRef, useState } from "react";
import { api, onShadersProgress, type ShadersView } from "../../api";
import { useApp } from "../../ctx";
import { useI18n } from "../../i18n";
import { IconBolt } from "../../icons";

let putOff = false;

/** Where each phase begins on the one bar and its share of the time, measured on a full run. */
const SPANS = { list: [0, 0], translate: [0, 0.6], build: [0.6, 0.3], tidy: [0.9, 0.1] } as const;

/** Minutes left at the pace seen since `from`, once it means something. */
function minutesLeft(from: { t: number; at: number }, at: number): number | null {
  const secs = (performance.now() - from.t) / 1000;
  return at - from.at < 0.03 || secs < 5 ? null : Math.max(1, Math.ceil(((secs / (at - from.at)) * (1 - at)) / 60));
}

export default function ShadersLine({ live }: { live: boolean }) {
  const { t } = useI18n();
  const { fail, toast } = useApp();
  const [view, setView] = useState<ShadersView | null>(null);
  const [off, setOff] = useState(putOff);
  const from = useRef<{ t: number; at: number } | null>(null);
  const reload = useCallback(() => { void api.shadersView().then(setView).catch(() => {}); }, []);
  useEffect(reload, [reload, live]);
  useEffect(() => {
    const un = onShadersProgress((p) => {
      setView((v) => (v ? { ...v, progress: p } : v));
      if (p.phase !== "idle") return;
      if (p.outcome === "done") toast({ kind: "ok", text: t("shaders.done") });
      reload();
    });
    return () => { void un.then((f) => f()); };
  }, [reload, toast, t]);

  if (!view) return null;
  const p = view.progress;
  if (p.phase === "idle") {
    from.current = null;
    if (!view.needed || off || live) return null;
    const start = () => void api.shadersPrepare().then((q) => setView((v) => (v ? { ...v, progress: q } : v))).catch(fail);
    const note = p.outcome === "failed" ? t("shaders.failed") : p.outcome === "space" ? t("shaders.space", { gb: Math.round(view.need_bytes / 2 ** 30) })
      : p.outcome === "stopped" ? t("shaders.stopped") : t("shaders.why");
    return (
      <div className="upd-line" role="status">
        <IconBolt className="upd-ico" />
        <div className="grow upd-text">
          <p className="upd-title">{t("shaders.title")}</p>
          <p className="small muted">{note}</p>
        </div>
        <div className="upd-actions">
          <button className="btn btn-small" onClick={start}>{p.outcome === "stopped" ? t("shaders.resume") : t("shaders.go")}</button>
          <button className="btn btn-small btn-ghost" onClick={() => { putOff = true; setOff(true); }}>{t("shaders.later")}</button>
        </div>
      </div>
    );
  }
  const frac = p.of ? p.done / p.of : 0;
  const at = SPANS[p.phase][0] + SPANS[p.phase][1] * frac;
  if (!from.current && p.phase !== "list") from.current = { t: performance.now(), at };
  const pct = Math.floor(100 * at);
  const left = from.current ? minutesLeft(from.current, at) : null;
  return (
    <div className="upd-line" role="status">
      <IconBolt className="upd-ico" />
      <div className="grow upd-text">
        <p className="upd-title">{t("shaders.running", { pct })}</p>
        <div className="shd-bar" role="progressbar" aria-label={t("shaders.title")} aria-valuemin={0} aria-valuemax={100} aria-valuenow={pct}><span style={{ width: `${pct}%` }} /></div>
        <p className="tiny muted">{left ? `${t("shaders.left", { m: left })} ` : ""}{t("shaders.note")}</p>
      </div>
      <div className="upd-actions">
        <button className="btn btn-small btn-ghost" onClick={() => void api.shadersStop().catch(fail)}>{t("shaders.stop")}</button>
      </div>
    </div>
  );
}
