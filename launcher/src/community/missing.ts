// The `missing` items of `409 incompatible_game` (the server's `docs/protocol/match-contract-2.md` 3, and 1.1.16's
// refused room start, which names every member who cannot play with everything it lacks). Pure functions (no
// imports, so that `npm run test:ui` runs them with Node alone); the sentences are `texts.ts`'s.

/** An item split at its first colon: `stage:Coop_A` is `{kind: "stage", rest: "Coop_A"}`, `rounds` has no rest. */
export function missingParts(item: string): { kind: string; rest: string } {
  const i = item.indexOf(":");
  return i < 0 ? { kind: item, rest: "" } : { kind: item.slice(0, i), rest: item.slice(i + 1) };
}

/** An item about the match's stage alone: a stage the game does not list (`stage:<id>`) or a game that cannot be told
 *  one (`rule_key:stage`). The game's own draw (no stage) would do. */
export function isStageItem(item: string): boolean {
  const { kind, rest } = missingParts(item);
  return (kind === "stage" && rest !== "") || (kind === "rule_key" && rest === "stage");
}

/** Every item of a player is about the stage: letting the game draw it lets the player play, no update helps. */
export function stageOnly(items: string[]): boolean {
  return items.length > 0 && items.every(isStageItem);
}

/** The players a refusal names (`details.players[]`), each with its items as text: at most 8 players and 12 items,
 *  items of at most 80 characters; a malformed entry is left out. */
export function refusedPlayers(data: unknown): { user_id: string | null; missing: string[] }[] {
  const players = data && typeof data === "object" && Array.isArray((data as { players?: unknown }).players) ? (data as { players: unknown[] }).players : [];
  return players
    .filter((p): p is Record<string, unknown> => !!p && typeof p === "object" && !Array.isArray(p))
    .slice(0, 8)
    .map((p) => ({
      user_id: typeof p.user_id === "string" && p.user_id.length <= 64 ? p.user_id : null,
      missing: (Array.isArray(p.missing) ? p.missing : []).filter((m): m is string => typeof m === "string" && m.length > 0).slice(0, 12).map((m) => m.slice(0, 80)),
    }));
}
