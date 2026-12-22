// The interface build Tauri runs before bundling: `tsc` then Vite, through Node directly so that no particular package
// manager has to be on PATH (`npm run build` stays the developer's command). Run `npm ci` (or `pnpm install`) first.

import { spawnSync } from "node:child_process";
import { existsSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const launcher = resolve(dirname(fileURLToPath(import.meta.url)), "..");

/** Runs a package's own script with this Node: node_modules/.bin holds .cmd files on Windows, which Node only starts
 *  through a shell. */
function run(name, script, args) {
  const file = join(launcher, "node_modules", ...script.split("/"));
  if (!existsSync(file)) {
    console.error(`build-ui: ${name} is not installed (run npm ci or pnpm install first)`);
    process.exit(1);
  }
  const r = spawnSync(process.execPath, [file, ...args], { cwd: launcher, stdio: "inherit" });
  if (r.error) {
    console.error(`build-ui: cannot run ${name}: ${r.error.message}`);
    process.exit(1);
  }
  if (r.status !== 0) process.exit(r.status ?? 1);
}

run("tsc", "typescript/bin/tsc", []);
run("vite", "vite/bin/vite.js", ["build"]);
