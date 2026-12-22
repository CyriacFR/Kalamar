// Cooperative matches of a community server (protocol 1.1.16, the server's `docs/protocol/api.md`, "Cooperative
// matches"): one team of 2 to 4 players against the game, no winner, never rated. Pure functions (no imports, so that
// `npm run test:ui` runs them with Node alone); the pages draw what they say. A server without the area `coop` sends
// none of these members, and nothing here changes what a page shows for it.

/** The value of `format` (a room's options, a queue, a match's rules) of a cooperative match. */
export const COOP = "coop";

const obj = (x: unknown): Record<string, unknown> | null => (x && typeof x === "object" && !Array.isArray(x) ? (x as Record<string, unknown>) : null);
const small = (v: unknown, max = 8): number | null => (typeof v === "number" && Number.isInteger(v) && v >= 1 && v <= max ? v : null);

/** A room's options, a queue or a match's rules of a cooperative match (`format` `coop`). */
export function isCoop(x: unknown): boolean {
  return obj(x)?.format === COOP;
}

/** A `format` this launcher knows: none (a match of two teams) or `coop`. A queue of another format is not offered,
 *  a match of another one is refused by the backend (`contract::plan`). */
export function knownFormat(f: unknown): boolean {
  return f === undefined || f === null || f === COOP;
}

/** The fewest and the most players of a cooperative room or queue: its `players` (`{min, max}`), else its `teams` and
 *  `min_teams` (`[max, 0]`, `[min, 0]`). `null` when it says neither. */
export function crewRange(x: unknown): { min: number; max: number } | null {
  const o = obj(x);
  if (!o) return null;
  const p = obj(o.players);
  const [min, max] = p ? [small(p.min), small(p.max)] : [null, null];
  if (min !== null && max !== null && min <= max) return { min, max };
  const t = Array.isArray(o.teams) ? o.teams : null;
  const m = Array.isArray(o.min_teams) ? o.min_teams : null;
  const tmax = t && t.length === 2 && t[1] === 0 ? small(t[0]) : null;
  if (tmax === null) return null;
  const tmin = m && m.length === 2 && m[1] === 0 ? small(m[0]) : null;
  return { min: tmin !== null && tmin <= tmax ? tmin : tmax, max: tmax };
}

/** The players of a cooperative match: `rules.teams` `[n, 0]`, else its participants. */
export function crewSize(m: unknown): number | null {
  const o = obj(m);
  const t = obj(o?.rules)?.teams;
  if (Array.isArray(t) && t.length === 2 && t[1] === 0 && small(t[0]) !== null) return t[0] as number;
  const parts = Array.isArray(o?.participants) ? (o.participants as unknown[]).length : 0;
  return parts >= 1 && parts <= 8 ? parts : null;
}

/** A difficulty level as a server gives it (1 to 1000), else `null` (the game's own level). */
export function difficultyOf(v: unknown): number | null {
  return typeof v === "number" && Number.isInteger(v) && v >= 1 && v <= 1000 ? v : null;
}

/** Whether a cooperative room can start (the owner's view): every other member ready, and `players.min` to
 *  `players.max` players. `why`: `ready` (someone is not ready), `few` or `many` (the count). */
export function coopStart(range: { min: number; max: number } | null, players: number, othersReady: boolean): { ok: boolean; why: "ready" | "few" | "many" | null } {
  const r = range ?? { min: 2, max: 4 };
  if (players < r.min) return { ok: false, why: "few" };
  if (players > r.max) return { ok: false, why: "many" };
  if (!othersReady) return { ok: false, why: "ready" };
  return { ok: true, why: null };
}

/** A history item of a cooperative match (`GET /v1/users/{id}/matches`, `coop`): cleared or not, the waves reached,
 *  the difficulty level, and the player's golden and power eggs when the server kept them. `null` for any other item
 *  (a void cooperative match has no `coop`: it reads as any match without a result). */
export function historyCoop(item: unknown): { cleared: boolean; waves: number | null; difficulty: number | null; golden: number | null; power: number | null } | null {
  const o = obj(item);
  const c = obj(o?.coop);
  if (!c || typeof c.cleared !== "boolean") return null;
  const s = obj(c.stats);
  const n = (v: unknown) => (typeof v === "number" && Number.isInteger(v) && v >= 0 && v <= 9_999_999 ? v : null);
  return { cleared: c.cleared, waves: small(c.waves_reached, 16), difficulty: difficultyOf(c.difficulty), golden: n(s?.golden_eggs), power: n(s?.power_eggs) };
}
