// Every language must carry exactly the keys of the English reference, with the same {variables} and the same
// "|" separators (the install wizard splits some texts on them). The type checker enforces the keys too; this test
// also covers the variables and runs without a build.
import test from "node:test";
import assert from "node:assert/strict";
import fs from "node:fs";
import path from "node:path";
import { createRequire } from "node:module";
import { fileURLToPath } from "node:url";

const require = createRequire(import.meta.url);
const ts = require("typescript");
const dir = path.dirname(fileURLToPath(import.meta.url));
const SECTIONS = ["app", "community", "servers", "install"];
const codes = fs.readdirSync(dir, { withFileTypes: true }).filter((d) => d.isDirectory()).map((d) => d.name);

function load(code, section) {
  const src = fs.readFileSync(path.join(dir, code, `${section}.ts`), "utf8");
  const js = ts.transpileModule(src, { compilerOptions: { module: ts.ModuleKind.CommonJS, target: ts.ScriptTarget.ES2020 } }).outputText;
  const m = { exports: {} };
  new Function("module", "exports", js)(m, m.exports);
  return m.exports[section];
}
const vars = (s) => [...s.matchAll(/\{(\w+)\}/g)].map((x) => x[1]).sort().join(",");
const bars = (s) => s.split("|").length;

test("the language folders are the ones registered in index.ts", () => {
  const index = fs.readFileSync(path.join(dir, "index.ts"), "utf8");
  for (const c of codes) assert.ok(index.includes(`code: "${c}"`), `${c} is not registered in src/locales/index.ts`);
  assert.ok(codes.includes("fr") && codes.includes("en"));
});

// The install wizard shows a text for every error code, tool and download its Rust side names.
test("every id of the installer has its English text", () => {
  const install = load("en", "install");
  const rust = path.join(dir, "..", "..", "src-tauri", "src", "installer");
  // (The tests at the end of a file make up their own codes.)
  const src = fs.readdirSync(rust).filter((f) => f.endsWith(".rs")).map((f) => fs.readFileSync(path.join(rust, f), "utf8").split("\nmod tests {")[0]);
  const ids = (re) => src.flatMap((s) => [...s.matchAll(re)].map((m) => m[1]));
  // Codes the run handles itself, never shown.
  const internal = ["cancelled", "bg_failed"];
  const errors = ids(/(?:Fail::new|fail_log)\("(\w+)"/g).filter((c) => !internal.includes(c));
  // Check the translations even when the Linux platform layer is built separately.
  const linuxTools = ["clang", "lld", "llvm_ar", "ninja", "make", "cc", "pkg_config", "python", "git", "dotnet"];
  const tools = ids(/SystemTool \{ id: "(\w+)"/g);
  if (src.some((s) => s.includes("struct SystemTool"))) {
    for (const id of linuxTools) assert.ok(tools.includes(id), "missing system tool: " + id);
  }
  const downloads = ids(/Download \{\s*id: "(\w+)"/g);
  assert.ok(errors.length > 10 && downloads.length > 2, "the codes are found in the source");
  const wanted = [...errors.map((c) => `e.${c}`), ...[...linuxTools, ...tools].map((t) => `tool.${t}`), ...downloads.map((d) => `dl.${d}`)];
  assert.deepEqual([...new Set(wanted)].filter((k) => !(k in install)), [], "keys missing in en/install");
});

for (const section of SECTIONS) {
  const ref = load("en", section);
  for (const code of codes.filter((c) => c !== "en")) {
    test(`${code}/${section} matches the English keys and variables`, () => {
      const d = load(code, section);
      const missing = Object.keys(ref).filter((k) => !(k in d));
      const extra = Object.keys(d).filter((k) => !(k in ref));
      assert.deepEqual(missing, [], `keys missing in ${code}/${section}`);
      assert.deepEqual(extra, [], `unknown keys in ${code}/${section}`);
      const bad = [];
      for (const k of Object.keys(ref)) {
        if (typeof d[k] !== "string" || d[k].trim() === "") bad.push(`${k}: empty`);
        else if (vars(d[k]) !== vars(ref[k])) bad.push(`${k}: variables {${vars(d[k])}} instead of {${vars(ref[k])}}`);
        else if (bars(d[k]) !== bars(ref[k])) bad.push(`${k}: "|" separators differ`);
      }
      assert.deepEqual(bad, []);
    });
  }
}
