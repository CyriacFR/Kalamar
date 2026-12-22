// A Salmon Run shift's waves and crew, drawn from `salmon.ts`'s `shiftView`: the private match's result screen
// (`MatchFlow.tsx`, `ShiftResults`) and a community server's cooperative match (protocol 1.1.16, `community/Match.tsx`)
// show the same board.
import { useI18n } from "../i18n";
import type { ShiftView } from "./salmon";

/** Fewer of the session's members were heard at the end than at the start: a player's game left during the shift
 *  (the record does not say whose). */
export function ShiftLostHint({ view, className }: { view: ShiftView; className?: string }) {
  const { t } = useI18n();
  return view.lostMember ? <p className={className}>{t("res.salmon.lost")}</p> : null;
}

/** Each wave's golden eggs against its quota, and the wave the shift was lost in. */
export function ShiftWaves({ view }: { view: ShiftView }) {
  const { t } = useI18n();
  if (view.waves.length === 0) return null;
  return (
    <section className="res-teams" aria-label={t("res.salmon.waves")}>
      {view.waves.map((w) => (
        <div key={w.wave} className={`team-card ${w.met && !w.end ? "t-charlie win" : "t-bravo"}`}>
          <div className="team-head">
            <span className="team-name">{t("res.salmon.wave", { n: w.wave })}</span>
            {w.met && <span className="badge badge-new">{t("res.salmon.met")}</span>}
          </div>
          <div className="team-score"><span className="display">{w.delivered}</span><span className="muted"> {t("res.salmon.quota", { n: w.quota })}</span></div>
          <div className="bar" role="img" aria-label={`${w.delivered} / ${w.quota}`}><span style={{ width: `${Math.max(2, w.fraction * 100)}%` }} /></div>
          {/* The shift was lost in this wave: said even when its quota was met (the crew went down before its end). */}
          {w.end && <p className="hint">{t(w.end === "down" ? "res.salmon.wave.down" : "res.salmon.wave.lost")}</p>}
        </div>
      ))}
    </section>
  );
}

/** Each player's golden eggs (and those helped to deliver), power eggs, the game's "defeated" count, the rescues made
 *  and the times rescued. */
export function ShiftCrew({ view }: { view: ShiftView }) {
  const { t } = useI18n();
  if (view.crew.length === 0) return null;
  return (
    <section className="card res-table-card" aria-label={t("res.salmon.crew")}>
      <table className="res-table">
        <thead>
          <tr>
            <th>{t("res.col.player")}</th><th className="num">{t("res.col.golden")}</th><th className="num">{t("res.col.power")}</th><th className="num">{t("res.col.defeated")}</th>
            <th className="num">{t("res.col.rescues")}</th><th className="num">{t("res.col.rescued")}</th>
          </tr>
        </thead>
        <tbody>
          {view.crew.map((p, i) => (
            <tr key={`${i}-${p.name}`} className={`t-charlie ${p.self ? "me" : ""} ${p.disconnected ? "dc" : ""}`}>
              <td>
                <div className="p-cell">
                  <span className="p-team" />
                  <span className="p-name">{p.name}</span>
                  {p.self && <span className="badge badge-soft">{t("res.you")}</span>}
                  {p.disconnected && <span className="badge badge-live">{t("res.left")}</span>}
                  <span className="p-bar" aria-hidden="true"><span style={{ width: `${(p.golden_eggs / view.best) * 100}%` }} /></span>
                </div>
              </td>
              <td className="num mono">{p.golden_eggs}{p.golden_egg_assists > 0 && <span className="muted"> +{p.golden_egg_assists}</span>}</td>
              <td className="num mono">{p.power_eggs}</td><td className="num mono">{p.defeated}</td>
              <td className="num mono">{p.rescued_num}</td><td className="num mono">{p.rescuee_num}</td>
            </tr>
          ))}
        </tbody>
      </table>
      {view.delivered > 0 && <p className="hint">{t("res.salmon.delivered", { n: view.delivered })}</p>}
    </section>
  );
}
