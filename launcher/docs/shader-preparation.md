# Preparing the game's shaders

A game that has never run has none of its shaders translated for this PC. It translated them the first time something was
drawn with them, in the middle of the first matches. The Play page offers to do it beforehand, once: "Prepare the game".

## What happens

1. The launcher starts the installed game with `--prepare-shaders` (`src-tauri/src/shaders.rs`), with the same folders as
   a launch, no window and no network. It never starts by itself: the player clicks.
2. The engine lists the shaders in the player's own game files (`runtime/shader_seed.c`), translates them into
   `userdata\shader-cache`, and lets the graphics driver compile the ones matches draw with. Last,
   it packs the translations into one file and deletes the loose ones.
3. The translator's identity goes into `userdata\shader-preparation.json`. The offer is gone until the translator or the
   game version changes.

Story mode and special events are left out; their shaders are translated when they are first drawn, as before.

## Progress and stopping

The engine prints `prepare-progress <translate|build|tidy> <done> <of>` on its standard output, at most twice a second
per phase; the page gets it as the `shaders-progress` event. "Stop", starting a game, an installation or an update, an
uninstallation, and closing the launcher all end the run with every process it started. Translations already made are
kept, so the next run goes on from there.

It needs 5 GB free on the game's drive while it runs (4.4 GB measured near the end; about half stays used), and is refused below that.

## Commands

| Command | What |
|---|---|
| `shaders_view` | whether the offer applies, the space needed, the state of the run |
| `shaders_prepare` | starts it; refused while a game or an installation runs |
| `shaders_stop` | ends it |

An engine without `runtime/shader_seed.c` in the installation's `src` folder cannot list the shaders: nothing is offered
until the game is updated.
