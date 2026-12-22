import test from "node:test";
import assert from "node:assert/strict";
import { COOP, coopStart, crewRange, crewSize, difficultyOf, historyCoop, isCoop, knownFormat } from "./coop.ts";

test("a cooperative room, queue or match is told by its format, and only by it", () => {
  assert.equal(COOP, "coop");
  assert.equal(isCoop({ format: "coop", teams: [4, 0] }), true);
  for (const x of [{ teams: [4, 0] }, { format: "versus" }, { format: "Coop" }, null, undefined, "coop", [{ format: "coop" }]]) assert.equal(isCoop(x), false, JSON.stringify(x));
  assert.equal(knownFormat(undefined), true);
  assert.equal(knownFormat(null), true);
  assert.equal(knownFormat("coop"), true);
  assert.equal(knownFormat("raid"), false, "a queue of a format this launcher does not know is not offered");
});

test("a crew's size comes from players, else from teams [n, 0]", () => {
  assert.deepEqual(crewRange({ format: "coop", players: { min: 2, max: 4 }, teams: [4, 0], min_teams: [2, 0] }), { min: 2, max: 4 });
  assert.deepEqual(crewRange({ teams: [4, 0], min_teams: [3, 0] }), { min: 3, max: 4 });
  assert.deepEqual(crewRange({ teams: [3, 0] }), { min: 3, max: 3 });
  assert.deepEqual(crewRange({ players: { min: 4, max: 2 }, teams: [4, 0] }), { min: 4, max: 4 }, "an odd players member falls back on teams");
  assert.equal(crewRange({ teams: [2, 2] }), null, "two teams are not a crew");
  assert.equal(crewRange({ players: { min: 0, max: 99 } }), null);
  assert.equal(crewRange(null), null);
  assert.equal(crewSize({ rules: { teams: [3, 0] } }), 3);
  assert.equal(crewSize({ rules: {}, participants: [{}, {}] }), 2);
  assert.equal(crewSize({}), null);
  assert.deepEqual([difficultyOf(100), difficultyOf(0), difficultyOf(1001), difficultyOf(1.5), difficultyOf(null)], [100, null, null, null, null]);
});

test("a cooperative room starts with every other member ready and players.min to players.max players", () => {
  const r = { min: 2, max: 4 };
  assert.deepEqual(coopStart(r, 2, true), { ok: true, why: null });
  assert.deepEqual(coopStart(r, 1, true), { ok: false, why: "few" });
  assert.deepEqual(coopStart(r, 5, true), { ok: false, why: "many" });
  assert.deepEqual(coopStart(r, 3, false), { ok: false, why: "ready" });
  assert.deepEqual(coopStart(null, 2, true), { ok: true, why: null }, "the protocol's 2 to 4 without a declaration");
  assert.deepEqual(coopStart({ min: 3, max: 4 }, 2, false), { ok: false, why: "few" }, "the count before the readiness");
});

test("a history item of a cooperative match says cleared or not and the waves, never a win or a loss", () => {
  const item = { match_id: "m_1", result: "none", stats: null, rules: { format: "coop", teams: [2, 0], mode: "salmon" },
    coop: { cleared: false, waves_reached: 1, difficulty: 100, stats: { golden_eggs: 3, power_eggs: 110, special: 20010, weapons: ["1"] } } };
  assert.deepEqual(historyCoop(item), { cleared: false, waves: 1, difficulty: 100, golden: 3, power: 110 });
  assert.deepEqual(historyCoop({ coop: { cleared: true, waves_reached: 3 } }), { cleared: true, waves: 3, difficulty: null, golden: null, power: null });
  assert.equal(historyCoop({ result: "none", rules: { format: "coop" } }), null, "a void cooperative match: no coop");
  assert.equal(historyCoop({ result: "win", stats: { paint: 1 } }), null);
  assert.equal(historyCoop({ coop: { cleared: "yes" } }), null);
});
