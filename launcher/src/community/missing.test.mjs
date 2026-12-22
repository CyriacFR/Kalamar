import test from "node:test";
import assert from "node:assert/strict";
import { isStageItem, missingParts, refusedPlayers, stageOnly } from "./missing.ts";

test("a missing item is its kind and the rest after the first colon", () => {
  assert.deepEqual(missingParts("stage:Coop_A"), { kind: "stage", rest: "Coop_A" });
  assert.deepEqual(missingParts("game_version:12.0.1"), { kind: "game_version", rest: "12.0.1" });
  assert.deepEqual(missingParts("mode:a:b"), { kind: "mode", rest: "a:b" });
  assert.deepEqual(missingParts("rounds"), { kind: "rounds", rest: "" });
});

test("a refusal about the stage alone is told apart: the game's draw would do", () => {
  assert.ok(isStageItem("stage:Coop_A") && isStageItem("rule_key:stage"));
  for (const x of ["stage", "rule_key:teams", "mode:salmon", "players:5", "launcher:coop", "contract:2"]) assert.ok(!isStageItem(x), x);
  assert.equal(stageOnly(["stage:Coop_A"]), true);
  assert.equal(stageOnly(["rule_key:stage"]), true);
  assert.equal(stageOnly(["stage:Coop_A", "launcher:coop"]), false, "an update is needed too");
  assert.equal(stageOnly([]), false);
});

test("the players a refused start names, as the 1.1.16 server sends them", () => {
  // A room start of 1.1.16: every member who cannot play, each with everything it lacks.
  const details = { players: [
    { user_id: "u_a", missing: ["stage:Coop_A"] },
    { user_id: "u_b", missing: ["launcher:coop", "contract:2", "mode:salmon", 3, ""] },
    "nonsense", { missing: ["players:5"] },
  ] };
  assert.deepEqual(refusedPlayers(details), [
    { user_id: "u_a", missing: ["stage:Coop_A"] },
    { user_id: "u_b", missing: ["launcher:coop", "contract:2", "mode:salmon"] },
    { user_id: null, missing: ["players:5"] },
  ]);
  assert.deepEqual(refusedPlayers(null), []);
  assert.deepEqual(refusedPlayers({ players: "x" }), []);
  assert.equal(refusedPlayers({ players: Array.from({ length: 20 }, () => ({ user_id: "u", missing: ["x"] })) }).length, 8);
  assert.equal(refusedPlayers({ players: [{ user_id: "u", missing: ["y".repeat(200)] }] })[0].missing[0].length, 80);
});
