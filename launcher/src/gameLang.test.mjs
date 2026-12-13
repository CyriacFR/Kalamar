import test from "node:test";
import assert from "node:assert/strict";
import fs from "node:fs";
import { GAME_LANGS, canonicalGameLang, currentChoice, gameLangName, launcherToGame, systemFontsNote, usesSystemFonts } from "./gameLang.ts";

test("like the launcher: fr, en, es and ja map to the game language of the same name", () => {
  assert.deepEqual(["fr", "en", "es", "ja"].map(launcherToGame), ["fr", "en-US", "es", "ja"]);
  assert.equal(launcherToGame("de"), "en-US");
  for (const l of ["fr", "en", "es", "ja"]) assert.ok(GAME_LANGS.some((g) => g.code === launcherToGame(l)));
});

test("a language set in the settings file is shown as an explicit choice, whatever the preference", () => {
  assert.equal(currentChoice(undefined, undefined), "launcher");
  assert.equal(currentChoice("", "launcher"), "launcher");
  assert.equal(currentChoice("  ", "windows"), "windows");
  assert.equal(currentChoice(undefined, "windows"), "windows");
  assert.equal(currentChoice("de", "launcher"), "de");
  assert.equal(currentChoice("de", "windows"), "de");
  assert.equal(currentChoice("pt-br", "launcher"), "pt-BR");
  // the older spellings of the two Chinese languages are the same choices as the new ones
  assert.equal(currentChoice("zh-CN", "launcher"), "zh-Hans");
  assert.equal(currentChoice("zh-TW", "launcher"), "zh-Hant");
  assert.equal(canonicalGameLang("fr"), "fr");
});

test("Chinese and Korean are offered without the extracted system fonts, with a note while one of them is chosen", () => {
  const using = GAME_LANGS.filter((l) => usesSystemFonts(l.code)).map((l) => l.code);
  assert.deepEqual(using.sort(), ["ko", "zh-Hans", "zh-Hant"]);
  assert.ok(usesSystemFonts("zh-CN") && usesSystemFonts("zh-TW") && !usesSystemFonts("ja"));
  // the note: only for a chosen language that uses them, only when they are known to be missing
  for (const c of ["ko", "zh-Hans", "zh-Hant", "zh-CN"]) assert.ok(systemFontsNote(c, false), c);
  for (const c of ["ko", "zh-Hans"]) assert.ok(!systemFontsNote(c, true) && !systemFontsNote(c, null), c);
  for (const c of ["launcher", "windows", "ja", "en-US", "fr"]) assert.ok(!systemFontsNote(c, false), c);
  // no option is greyed out for the fonts any more: the page has no such rule left
  const page = fs.readFileSync(new URL("./pages/Settings.tsx", import.meta.url), "utf8");
  assert.match(page, /const off = !ready;/);
});

test("every language is named in its own language and is a value of the settings schema and of the Rust list", () => {
  assert.equal(gameLangName("fr"), "Français");
  assert.equal(gameLangName("ja"), "日本語");
  assert.equal(gameLangName("zh-Hant"), "繁體中文");
  assert.equal(gameLangName("xx"), "xx");
  const schema = JSON.parse(fs.readFileSync(new URL("../src-tauri/resources/settings-schema.json", import.meta.url), "utf8"));
  const lang = schema.fields.find((f) => f.key === "lang");
  assert.equal(lang.ini_section, "language");
  for (const l of GAME_LANGS) assert.ok(lang.options.includes(l.code), l.code);
  const rust = fs.readFileSync(new URL("../src-tauri/src/gamelang.rs", import.meta.url), "utf8");
  const list = rust.match(/GAME_LANGS: &\[&str\] = &\[([^\]]*)\]/)[1].match(/"[^"]+"/g).map((x) => x.slice(1, -1));
  assert.deepEqual(list, GAME_LANGS.map((l) => l.code));
});
