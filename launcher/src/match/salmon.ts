// Salmon Run in the private match: pure functions (no imports, so that `npm run test:ui` runs them with Node alone).
// What the installed engine can run comes from its capability list (`proto_engine`'s `salmon`, from
// src-tauri/src/proto/engine.rs `salmon_caps`): the mode is offered only when the engine says it drives a shift. The
// texts live in the locales (`mc.salmon.*`, `res.salmon.*`).

/** Salmon Run as the engine declares it (`salmon_caps`). */
export interface SalmonCaps {
  supported: boolean;
  players_min: number;
  players_max: number;
  /** Hazard levels in percent: from `hazard_min` to `hazard_max` by `hazard_step`. */
  hazard_min: number;
  hazard_max: number;
  hazard_step: number;
  verified_players_max: number;
  /** `{scene: label}` of the game's Salmon Run stages, from the player's own game data. */
  stages: Record<string, string>;
}

/** The engine's answer as a page holds it: `undefined` while it is asked, `null` when it could not be read. */
export type SalmonState = SalmonCaps | null | undefined;

/** The runtime's key for a shift (`mode=salmon`). */
export const SALMON = "salmon";
/** The hazard level of a new Salmon Run room (engine/docs/auto-match.md, "Salmon Run"): the level picked by default. */
export const ROOM_HAZARD = 10;
/** A private battle's player counts. */
const BATTLE_PLAYERS = [2, 3, 4, 5, 6, 7, 8];

function range(from: number, to: number, step: number): number[] {
  const out: number[] = [];
  for (let n = from; n <= to && out.length < 256; n += step) out.push(n);
  return out;
}

/** Salmon Run is offered only when the engine says it drives a shift. */
export function salmonOffered(s: SalmonState): boolean {
  return !!s && s.supported === true;
}

/** The player counts the page offers: 2 to 8 for a private battle, the engine's 2 to 4 for a shift. */
export function playerChoices(mode: string, s: SalmonState): number[] {
  if (mode !== SALMON) return BATTLE_PLAYERS;
  const min = Math.min(4, Math.max(2, Math.round(s?.players_min ?? 2)));
  const max = Math.min(4, Math.max(min, Math.round(s?.players_max ?? 4)));
  return range(min, max, 1);
}

/** The count a mode plays with: the one chosen when the mode allows it, else the nearest it does. */
export function fitPlayers(n: number, choices: number[]): number {
  if (!choices.length || choices.includes(n)) return n;
  return n > choices[choices.length - 1] ? choices[choices.length - 1] : choices[0];
}

/** The hazard levels in percent the engine offers; none when it cannot run a shift. */
export function hazardLevels(s: SalmonState): number[] {
  if (!s || !salmonOffered(s)) return [];
  const step = Math.max(1, Math.round(s.hazard_step));
  return range(Math.round(s.hazard_min), Math.round(s.hazard_max), step);
}

/** The level a shift plays at: the one asked for when the engine offers it, else a new room's own, else the lowest. */
export function pickHazard(wanted: number | null | undefined, levels: number[]): number | null {
  if (!levels.length) return null;
  if (wanted != null && levels.includes(wanted)) return wanted;
  return levels.includes(ROOM_HAZARD) ? ROOM_HAZARD : levels[0];
}

/** The mode a code is made for: the one chosen, except a shift while the engine is asked (null: wait) or when it
 *  cannot run one (Turf). */
export function effectiveMode(mode: string, s: SalmonState): string | null {
  if (mode !== SALMON) return mode;
  if (s === undefined) return null;
  return salmonOffered(s) ? SALMON : "turf";
}

/** What the Join page says about a code: for a shift, `checking` while the engine is asked and `update` when it cannot
 *  run one (the player then updates the game); null otherwise. */
export function joinBlock(mode: string | undefined, s: SalmonState): "checking" | "update" | null {
  if (mode !== SALMON) return null;
  if (s === undefined) return "checking";
  return salmonOffered(s) ? null : "update";
}

/** The backend's refusal of a shift on a game that cannot run one (`match_create`, `match_start`: a validation error on
 *  the field `code`, `commands::SALMON_UNSUPPORTED`): the pages show their "update the game" notice for it. */
export const SALMON_UNSUPPORTED = "salmon_unsupported";

export function salmonRefused(e: { kind: string; fields: { key: string; message: string }[] }): boolean {
  return e.kind === "validation" && e.fields.some((f) => f.key === "code" && f.message === SALMON_UNSUPPORTED);
}

// ---- a shift's result ---------------------------------------------------------------------------------------------

/** A player of a shift; `rescued_num`: the rescues the player made, `rescuee_num`: the times the player was rescued. */
export interface ShiftPlayer {
  name: string; self: boolean; golden_eggs: number; golden_egg_assists: number; power_eggs: number; defeated: number;
  rescued_num: number; rescuee_num: number; disconnected: boolean;
}
/** A wave; `result_code` is the game's result of it (`RoundResult`): 0 undecided, 1 the wave cleared, 2 the shift
 *  cleared, 3 to 5 the shift lost in this wave (4 measured: every player was down); absent in another runtime's file. */
export interface ShiftWave { wave: number; quota: number; delivered: number; result_code?: number | null }
export interface ShiftResult { outcome: string; players: ShiftPlayer[]; waves: ShiftWave[]; members_at_start: number | null; members_at_end: number | null }

/** How a wave ended, from its result code: `down` (every player was down: the shift lost there, whatever the golden eggs
 *  delivered), `lost` (the shift lost there otherwise), or null (cleared, or not said). */
export function waveEnd(code: number | null | undefined): "down" | "lost" | null {
  if (code === 4) return "down";
  if (code === 3 || code === 5) return "lost";
  return null;
}

export interface ShiftView {
  /** The banner's tone, as a private battle's: `victory` (cleared), `defeat` (failed) or `unknown`. */
  tone: "victory" | "defeat" | "unknown";
  /** `met`: the quota was reached; `end`: the shift was lost in this wave ([`waveEnd`]), quota met or not. */
  waves: { wave: number; quota: number; delivered: number; met: boolean; fraction: number; end: "down" | "lost" | null }[];
  /** Golden eggs delivered in all the waves. */
  delivered: number;
  /** The crew, most golden eggs first, then most power eggs. */
  crew: ShiftPlayer[];
  /** The most golden eggs of a player (at least 1), for the bars. */
  best: number;
  /** Fewer members were heard at the end than at the start: a player's game vanished during the shift. */
  lostMember: boolean;
}

/** The counters of a shift's player the result screen shows, under the names the engine writes in its result file
 *  (`engine/docs/auto-match.md`, "A shift's result"). */
export const PLAYER_COUNTERS = ["golden_eggs", "golden_egg_assists", "power_eggs", "defeated", "rescued_num", "rescuee_num"] as const;

/** A counter as a community server keeps it (`api.md`, "The record and its checks": an integer of 0 to 9,999,999);
 *  anything else is 0. */
function counter(v: unknown): number {
  return typeof v === "number" && Number.isInteger(v) && v >= 0 && v <= 9_999_999 ? v : 0;
}

/** A count of the session's other members as a community server keeps it (`outcome.coop`: 0 to 16), else `null`. */
function members(v: unknown): number | null {
  return typeof v === "number" && Number.isInteger(v) && v >= 0 && v <= 16 ? v : null;
}

/** Protocol 1.1.16: the record a community server agreed on for a cooperative match (`outcome.coop`) as a shift's
 *  result, for the same screen as a private match's shift: each wave's quota, delivery and result code (the game's
 *  own, which the server keeps and compares), each player's counters by the engine's names ([`PLAYER_COUNTERS`]; a
 *  counter the launcher does not know is ignored, a missing one is 0; `special` and the lists are identifiers, not
 *  shown), `self` from the player's user id, and the session's members heard at the start and at the end by the game
 *  whose record was kept (optional: fewer at the end, a player's game left). `null` when there is no such record (a
 *  void match, a match of two teams). */
export function shiftFromRecord(coop: unknown, me: string | null): ShiftResult | null {
  if (!coop || typeof coop !== "object" || Array.isArray(coop)) return null;
  const c = coop as Record<string, unknown>;
  const outcome = c.outcome === "cleared" || c.outcome === "failed" ? c.outcome : c.cleared === true ? "cleared" : c.cleared === false ? "failed" : "unknown";
  const list = (v: unknown, max: number): Record<string, unknown>[] => (Array.isArray(v) ? v.filter((x) => x && typeof x === "object" && !Array.isArray(x)).slice(0, max) : []);
  const waves: ShiftWave[] = list(c.waves, 16).map((w, i) => ({
    wave: Number.isInteger(w.wave) && (w.wave as number) >= 1 && (w.wave as number) <= 16 ? (w.wave as number) : i + 1,
    quota: counter(w.quota), delivered: counter(w.delivered),
    result_code: Number.isInteger(w.result_code) ? (w.result_code as number) : null,
  }));
  const players: ShiftPlayer[] = list(c.players, 8).map((p) => {
    const out: ShiftPlayer = {
      name: typeof p.name === "string" ? p.name.slice(0, 32) : "?",
      self: me !== null && typeof p.user_id === "string" && p.user_id === me,
      golden_eggs: 0, golden_egg_assists: 0, power_eggs: 0, defeated: 0, rescued_num: 0, rescuee_num: 0,
      disconnected: p.disconnected === true,
    };
    for (const k of PLAYER_COUNTERS) out[k] = counter(p[k]);
    return out;
  });
  return { outcome, players, waves, members_at_start: members(c.members_at_start), members_at_end: members(c.members_at_end) };
}

export function shiftView(r: ShiftResult): ShiftView {
  const tone = r.outcome === "cleared" ? "victory" : r.outcome === "failed" ? "defeat" : "unknown";
  const waves = [...r.waves].sort((a, b) => a.wave - b.wave).map((w) => ({
    wave: w.wave, quota: w.quota, delivered: w.delivered, met: w.quota > 0 && w.delivered >= w.quota,
    fraction: w.quota > 0 ? Math.min(1, w.delivered / w.quota) : 0, end: waveEnd(w.result_code),
  }));
  const crew = [...r.players].sort((a, b) => b.golden_eggs - a.golden_eggs || b.power_eggs - a.power_eggs);
  return {
    tone,
    waves,
    delivered: waves.reduce((s, w) => s + w.delivered, 0),
    crew,
    best: Math.max(1, ...crew.map((p) => p.golden_eggs)),
    lostMember: r.members_at_start != null && r.members_at_end != null && r.members_at_end < r.members_at_start,
  };
}
