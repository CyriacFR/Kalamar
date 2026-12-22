import test from "node:test";
import assert from "node:assert/strict";
import { SALMON_UNSUPPORTED, effectiveMode, fitPlayers, hazardLevels, joinBlock, pickHazard, playerChoices, salmonOffered, salmonRefused, shiftFromRecord, shiftView, waveEnd } from "./salmon.ts";

const caps = (extra = {}) => ({ supported: true, players_min: 2, players_max: 4, hazard_min: 5, hazard_max: 200, hazard_step: 5, verified_players_max: 2, stages: {}, ...extra });

test("Salmon Run is offered only when the engine says it drives a shift", () => {
  assert.equal(salmonOffered(caps()), true);
  assert.equal(salmonOffered(caps({ supported: false })), false, "a game build whose offsets the engine lacks");
  assert.equal(salmonOffered(null), false, "no list (an older engine, no game)");
  assert.equal(salmonOffered(undefined), false, "still asked");
  assert.equal(salmonOffered({ ...caps(), supported: "yes" }), false);
});

test("a shift has two to four players, a private battle two to eight", () => {
  assert.deepEqual(playerChoices("salmon", caps()), [2, 3, 4]);
  assert.deepEqual(playerChoices("turf", caps()), [2, 3, 4, 5, 6, 7, 8]);
  assert.deepEqual(playerChoices("salmon", caps({ players_max: 8 })), [2, 3, 4], "never more than a code carries");
  assert.deepEqual(playerChoices("salmon", caps({ players_min: 3 })), [3, 4]);
  // The count chosen for a private battle is brought within a shift's, and kept when it fits.
  assert.equal(fitPlayers(8, [2, 3, 4]), 4);
  assert.equal(fitPlayers(3, [2, 3, 4]), 3);
  assert.equal(fitPlayers(2, [3, 4]), 3);
});

test("the hazard levels are the engine's, ten percent unless another is asked for", () => {
  const levels = hazardLevels(caps());
  assert.equal(levels.length, 40);
  assert.deepEqual([levels[0], levels[1], levels.at(-1)], [5, 10, 200]);
  assert.deepEqual(hazardLevels(caps({ supported: false })), []);
  assert.deepEqual(hazardLevels(null), []);
  assert.equal(pickHazard(null, levels), 10, "a new room's own level");
  assert.equal(pickHazard(135, levels), 135);
  assert.equal(pickHazard(137, levels), 10, "a level the engine does not offer");
  assert.equal(pickHazard(null, [20, 40, 60]), 20, "without ten: the lowest");
  assert.equal(pickHazard(35, []), null);
});

test("a code is made for a shift only once the engine is known to run it", () => {
  assert.equal(effectiveMode("zones", undefined), "zones");
  assert.equal(effectiveMode("salmon", undefined), null, "wait for the engine's answer");
  assert.equal(effectiveMode("salmon", caps()), "salmon");
  assert.equal(effectiveMode("salmon", caps({ supported: false })), "turf");
  assert.equal(effectiveMode("salmon", null), "turf");
});

test("a guest whose engine cannot run a shift is asked to update the game", () => {
  assert.equal(joinBlock("salmon", undefined), "checking");
  assert.equal(joinBlock("salmon", null), "update");
  assert.equal(joinBlock("salmon", caps({ supported: false })), "update");
  assert.equal(joinBlock("salmon", caps()), null);
  assert.equal(joinBlock("turf", null), null, "the private battles do not depend on it");
  assert.equal(joinBlock(undefined, null), null);
});

const p = (name, golden_eggs, power_eggs, extra = {}) => ({ name, self: false, golden_eggs, golden_egg_assists: 0, power_eggs, defeated: 0, rescued_num: 0, rescuee_num: 0, disconnected: false, ...extra });

test("a shift's result: its outcome, its waves against their quota, the crew by golden eggs", () => {
  const v = shiftView({
    outcome: "failed",
    waves: [{ wave: 2, quota: 5, delivered: 3 }, { wave: 1, quota: 4, delivered: 6 }],
    players: [p("Bravo", 4, 280, { rescuee_num: 1 }), p("Alpha", 5, 310, { self: true, rescued_num: 1 }), p("Charlie", 4, 300)],
    members_at_start: 2, members_at_end: 2,
  });
  assert.equal(v.tone, "defeat");
  assert.deepEqual(v.waves.map((w) => [w.wave, w.met, w.fraction]), [[1, true, 1], [2, false, 0.6]]);
  assert.equal(v.delivered, 9);
  assert.deepEqual(v.crew.map((x) => x.name), ["Alpha", "Charlie", "Bravo"]);
  // Each player keeps the rescues made and the times rescued (the one who revived a crewmate, and that crewmate).
  assert.deepEqual(v.crew.map((x) => [x.rescued_num, x.rescuee_num]), [[1, 0], [0, 0], [0, 1]]);
  assert.equal(v.best, 5);
  assert.equal(v.lostMember, false);
  assert.equal(shiftView({ outcome: "cleared", waves: [], players: [], members_at_start: null, members_at_end: null }).tone, "victory");
  const gone = shiftView({ outcome: "aborted", waves: [], players: [], members_at_start: 1, members_at_end: 0 });
  assert.deepEqual([gone.tone, gone.best, gone.delivered, gone.lostMember], ["unknown", 1, 0, true]);
  assert.equal(shiftView({ outcome: "failed", waves: [{ wave: 1, quota: 0, delivered: 0 }], players: [], members_at_start: null, members_at_end: null }).waves[0].met, false);
});

test("the backend's refusal of a shift is told apart from the other errors", () => {
  const v = (fields, kind = "validation") => ({ kind, message: "x", details: [], fields });
  assert.equal(SALMON_UNSUPPORTED, "salmon_unsupported", "commands::SALMON_UNSUPPORTED");
  assert.equal(salmonRefused(v([{ key: "code", message: "salmon_unsupported" }])), true);
  assert.equal(salmonRefused(v([{ key: "relay", message: "unconfirmed" }])), false, "an unknown relay is asked as before");
  assert.equal(salmonRefused(v([{ key: "code", message: "checksum" }])), false);
  assert.equal(salmonRefused(v([{ key: "code", message: "salmon_unsupported" }], "internal")), false);
  assert.equal(salmonRefused(v([])), false);
});

test("a wave says how the shift ended in it, its quota met or not", () => {
  assert.deepEqual([0, 1, 2, 3, 4, 5, 6, null, undefined].map(waveEnd), [null, null, null, "lost", "down", "lost", null, null, null]);
  // Shaped like a played shift's file: wave 1's quota met, and every player down before its end.
  const v = shiftView({
    outcome: "failed",
    waves: [{ wave: 1, quota: 2, delivered: 3, result_code: 4 }],
    players: [p("Alpha", 3, 110, { self: true, defeated: 12, rescued_num: 1 }), p("Bravo", 0, 0, { rescuee_num: 1 })],
    members_at_start: 1, members_at_end: 1,
  });
  assert.equal(v.tone, "defeat");
  assert.deepEqual(v.waves.map((w) => [w.met, w.end]), [[true, "down"]]);
  // A cleared wave before the one lost, and a file without the waves' results: nothing claimed.
  const two = shiftView({ outcome: "failed", waves: [{ wave: 1, quota: 4, delivered: 6, result_code: 1 }, { wave: 2, quota: 5, delivered: 3, result_code: 3 }], players: [], members_at_start: null, members_at_end: null });
  assert.deepEqual(two.waves.map((w) => [w.met, w.end]), [[true, null], [false, "lost"]]);
  assert.equal(shiftView({ outcome: "failed", waves: [{ wave: 1, quota: 4, delivered: 6 }], players: [], members_at_start: null, members_at_end: null }).waves[0].end, null);
});

test("a community server's cooperative record reads as a shift's result (protocol 1.1.16)", () => {
  // `outcome.coop` as the reference server sends it: the waves with their opaque counters, the players with user ids.
  const coop = {
    cleared: false, outcome: "failed", mode: "salmon", stage_id: 7, stage_scene: "Coop_Test", difficulty: 100, waves_reached: 1, end_utc: 1794346807,
    waves: [{ wave: 1, quota: 2, delivered: 3, water_level: 1, event: 0, golden_eggs_appeared: 3, result_code: 4 }],
    players: [
      { user_id: "u_a", name: "Camille", disconnected: false, golden_eggs: 3, golden_egg_assists: 0, power_eggs: 110, defeated: 12, rescued_num: 1, rescuee_num: 0, special: 20010, weapons: ["1"] },
      { user_id: "u_b", name: "Lou", disconnected: true, golden_eggs: 0, power_eggs: 0, rescuee_num: 1, x_future: 9, golden_egg_assists: "two" },
    ],
  };
  const r = shiftFromRecord(coop, "u_b");
  assert.equal(r.outcome, "failed");
  assert.deepEqual(r.waves, [{ wave: 1, quota: 2, delivered: 3, result_code: 4 }]);
  assert.deepEqual(r.players.map((x) => [x.name, x.self, x.golden_eggs, x.power_eggs, x.defeated, x.rescued_num, x.rescuee_num, x.disconnected]), [
    ["Camille", false, 3, 110, 12, 1, 0, false], ["Lou", true, 0, 0, 0, 0, 1, true],
  ]);
  assert.equal(r.players[1].golden_egg_assists, 0, "a value that is not a counter is 0");
  assert.ok(!("special" in r.players[0]) && !("x_future" in r.players[1]), "only the counters the screen knows");
  // The same screen as a private match's shift: the wave whose quota was met is still the one the crew went down in.
  const v = shiftView(r);
  assert.deepEqual([v.tone, v.waves[0].met, v.waves[0].end, v.lostMember], ["defeat", true, "down", false]);
  assert.equal(shiftFromRecord({ ...coop, outcome: undefined, cleared: true }, null).outcome, "cleared");
  assert.equal(shiftFromRecord({ ...coop, outcome: "odd", cleared: undefined }, null).outcome, "unknown");
  assert.equal(shiftFromRecord({ waves: [{ quota: -1, delivered: 1e9 }] }, null).waves[0].quota, 0);
  for (const nothing of [null, undefined, [], "coop", 3]) assert.equal(shiftFromRecord(nothing, "u_a"), null);
  assert.equal(shiftFromRecord(coop, null).players.some((x) => x.self), false, "nobody is the player without an id");
  assert.equal(shiftFromRecord({ players: Array.from({ length: 20 }, () => ({ name: "x" })) }, null).players.length, 8);
});

test("a cooperative record says that a player's game left, as a private shift's file does", () => {
  // The server's record as it keeps it since its result codes are decisive: `result_code` of the match and of each
  // wave, the player's `special` an identifier, the members the kept game heard.
  const coop = {
    cleared: false, outcome: "failed", result_code: 4, mode: "salmon", difficulty: 100, waves_reached: 2, members_at_start: 2, members_at_end: 1,
    waves: [{ wave: 1, quota: 4, delivered: 6, result_code: 1, water_level: 1 }, { wave: 2, quota: 5, delivered: 5, result_code: 4 }],
    players: [{ user_id: "u_a", name: "Alpha", disconnected: false, golden_eggs: 6, power_eggs: 300, special: 20010, weapons: ["1", "2"] },
      { user_id: "u_b", name: "Bravo", disconnected: false, golden_eggs: 5, power_eggs: 200, special: 20017, weapons: ["3", "4"] },
      { user_id: "u_c", name: "Cy", disconnected: false, golden_eggs: 0, power_eggs: 0, special: 20012, weapons: ["5"] }],
  };
  const r = shiftFromRecord(coop, "u_a");
  assert.deepEqual([r.members_at_start, r.members_at_end], [2, 1]);
  const v = shiftView(r);
  assert.equal(v.lostMember, true, "the same hint as a private match's shift");
  assert.deepEqual(v.waves.map((w) => [w.wave, w.met, w.end]), [[1, true, null], [2, true, "down"]], "each wave's note from its result code");
  assert.deepEqual([v.tone, v.delivered, v.crew[0].name], ["defeat", 11, "Alpha"]);
  // Absent or out of the protocol's range: not known, nothing claimed.
  for (const [a, b] of [[undefined, undefined], [2, 17], [-1, 0], [1.5, 1], ["2", "1"]]) {
    const x = shiftFromRecord({ ...coop, members_at_start: a, members_at_end: b }, "u_a");
    assert.equal(shiftView(x).lostMember, false, `${a} ${b}`);
  }
  assert.equal(shiftView(shiftFromRecord({ ...coop, members_at_start: 1, members_at_end: 1 }, null)).lostMember, false);
});
