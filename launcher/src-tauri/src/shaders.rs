//! Shader preparation: the installed game translates the shaders of its own files once, before the first match, so a
//! match does not stop to translate them (`docs/shader-preparation.md`). The engine does the work
//! (`splat3.exe --prepare-shaders`, `runtime/shader_seed.c`); this module starts it, follows its progress lines, and ends
//! it when a game starts or the player asks. What was translated is kept, so a later run goes on where it stopped.

use crate::error::{AppError, AppResult};
use crate::install;
use crate::installer::sys;
use crate::launch::{self, LaunchSpec};
use crate::util;
use serde::{Deserialize, Serialize};
use std::io::{BufRead, BufReader};
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};
use std::sync::{Arc, Mutex};

pub const ARG: &str = "--prepare-shaders";
/// Free space asked for before a run: the shaders of 12.0.1 and the working files next to them.
pub const NEED_BYTES: u64 = 5 << 30;
/// Written into the user data folder after a complete run.
const MARKER: &str = "shader-preparation.json";
/// The engine's list of the game's shaders (250 MB): it deletes it at its end, and a stopped run leaves it.
const LISTS: [&str; 2] = ["game-answers.bin", "game-programs.bin"];

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize)]
#[serde(rename_all = "snake_case")]
pub enum Phase {
    /// Nothing runs.
    Idle,
    /// Reads the shaders out of the game's files.
    List,
    Translate,
    /// The graphics driver builds them.
    Build,
    /// The engine packs what was made and deletes its working files.
    Tidy,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize)]
pub struct Progress {
    pub phase: Phase,
    pub done: u64,
    pub of: u64,
    /// How the last run of this launcher ended: `done`, `stopped`, `failed`, `space`.
    pub outcome: Option<&'static str>,
    pub started_at: Option<u64>,
}

impl Progress {
    const fn idle(outcome: Option<&'static str>) -> Self {
        Progress { phase: Phase::Idle, done: 0, of: 0, outcome, started_at: None }
    }
}

/// `prepare-progress translate 120 22033`, as the engine prints it.
pub fn parse_line(line: &str) -> Option<(Phase, u64, u64)> {
    let mut f = line.trim().strip_prefix("prepare-progress ")?.split(' ');
    let phase = match f.next()? {
        "translate" => Phase::Translate,
        "build" => Phase::Build,
        "tidy" => Phase::Tidy,
        _ => return None,
    };
    let (done, of) = (f.next()?.parse().ok()?, f.next()?.parse().ok()?);
    (f.next().is_none() && done <= of && of > 0).then_some((phase, done, of))
}

/// What a finished run stands for: another translator makes other shaders, so its run is asked for again.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
struct Marker {
    translator: String,
}

fn translator_id(translator: &Path) -> Option<String> {
    let id = util::read_text_limited(&translator.with_extension("id"), 4096).ok().flatten()?;
    let id = id.trim();
    (!id.is_empty()).then(|| id.to_string())
}

/// The installed engine can list the shaders itself (from its source, which every installation keeps next to the game).
pub fn supported(root: &Path) -> bool {
    root.parent().and_then(Path::parent).is_some_and(|i| i.join("src").join("runtime").join("shader_seed.c").is_file())
}

/// The game of `root` is installed, its engine can prepare its shaders, and no complete run is recorded for them.
pub fn needed(root: &Path, translator_override: Option<&Path>) -> bool {
    if !supported(root) || !launch::missing_for_launch(root, translator_override).is_empty() {
        return false;
    }
    let Some(id) = translator_id(&install::translator_path(root, translator_override)) else { return false };
    let done = util::read_text_limited(&install::userdata_dir(root).join(MARKER), 4096).ok().flatten();
    done.and_then(|t| serde_json::from_str::<Marker>(&t).ok()).is_none_or(|m| m.translator != id)
}

type Emit = Arc<dyn Fn(&Progress) + Send + Sync>;

struct Shared {
    progress: Progress,
    job: Option<Arc<sys::Job>>,
    stop: bool,
}

#[derive(Clone)]
pub struct Preparation {
    shared: Arc<Mutex<Shared>>,
}

impl Default for Preparation {
    fn default() -> Self {
        Preparation { shared: Arc::new(Mutex::new(Shared { progress: Progress::idle(None), job: None, stop: false })) }
    }
}

impl Preparation {
    fn lock(&self) -> std::sync::MutexGuard<'_, Shared> {
        self.shared.lock().unwrap_or_else(|p| p.into_inner())
    }

    pub fn progress(&self) -> Progress {
        self.lock().progress.clone()
    }

    pub fn active(&self) -> bool {
        self.lock().progress.phase != Phase::Idle
    }

    /// Starts the run described by `spec` (a launch of the same install, whose arguments end with [`ARG`]).
    /// `translator` is recorded when it completes.
    pub fn start(&self, spec: LaunchSpec, translator: &Path, emit: Emit) -> AppResult<Progress> {
        let id = translator_id(translator).ok_or_else(|| AppError::NotInstalled(vec!["translator".into()]))?;
        std::fs::create_dir_all(spec.cwd.join("logs")).map_err(|e| AppError::io(&spec.cwd, &e))?;
        let mut g = self.lock();
        if g.progress.phase != Phase::Idle {
            return Ok(g.progress.clone());
        }
        if sys::free_bytes(&spec.cwd).is_some_and(|b| b < NEED_BYTES) {
            g.progress = Progress::idle(Some("space"));
            return Ok(g.progress.clone());
        }
        let err = std::fs::File::create(&spec.stderr_log).map_err(|e| AppError::io(&spec.stderr_log, &e))?;
        let mut cmd = Command::new(&spec.exe);
        cmd.args(&spec.args).current_dir(&spec.cwd).stdin(Stdio::null()).stdout(Stdio::piped()).stderr(err);
        launch::apply_env(&mut cmd, &spec.env_remove, &spec.env);
        sys::clean_child_env(&mut cmd);
        sys::build_command(&mut cmd, false);
        // In a job of its own: stopping ends the engine and the translators it started, and so does the launcher's end.
        let job = Arc::new(sys::Job::new(false).map_err(|e| AppError::io(&spec.exe, &e))?);
        let mut child = cmd.spawn().map_err(|e| AppError::io(&spec.exe, &e))?;
        if let Err(e) = job.assign(&child) {
            let _ = child.kill();
            let _ = child.wait();
            return Err(AppError::io(&spec.exe, &e));
        }
        g.progress = Progress { phase: Phase::List, started_at: Some(util::now_secs()), ..Progress::idle(None) };
        g.job = Some(job.clone());
        g.stop = false;
        let first = g.progress.clone();
        drop(g);
        emit(&first);
        let me = self.clone();
        let marker = spec.cwd.join(MARKER);
        std::thread::spawn(move || {
            if let Some(out) = child.stdout.take() {
                for line in BufReader::new(out).lines().map_while(Result::ok) {
                    let Some((phase, done, of)) = parse_line(&line) else { continue };
                    let mut g = me.lock();
                    g.progress = Progress { phase, done, of, ..g.progress.clone() };
                    let p = g.progress.clone();
                    drop(g);
                    emit(&p);
                }
            }
            let ok = loop {
                match job.try_wait(&mut child) {
                    Ok(None) => std::thread::sleep(std::time::Duration::from_millis(50)),
                    end => break end.is_ok_and(|s| s.is_some_and(|s| s.success())),
                }
            };
            for f in LISTS {
                let _ = std::fs::remove_file(marker.with_file_name(f));
            }
            if ok && let Ok(text) = serde_json::to_string(&Marker { translator: id }) {
                let _ = util::atomic_write(&marker, text.as_bytes());
            }
            let mut g = me.lock();
            g.job = None;
            g.progress = Progress::idle(Some(if ok { "done" } else if g.stop { "stopped" } else { "failed" }));
            let p = g.progress.clone();
            drop(g);
            emit(&p);
        });
        Ok(first)
    }

    /// Ends the run, if any, and waits (briefly) until it is gone: a game may start right after.
    pub fn stop(&self) {
        {
            let mut g = self.lock();
            let Some(job) = g.job.clone() else { return };
            g.stop = true;
            job.terminate();
        }
        for _ in 0..50 {
            if !self.active() {
                return;
            }
            std::thread::sleep(std::time::Duration::from_millis(100));
        }
    }
}

/// The files a run is about, for the launch description: the first player's user data folder.
pub fn spec(root: &Path, translator_override: Option<&Path>) -> (LaunchSpec, PathBuf) {
    let u = install::userdata_dir(root);
    let stamp = format!("{}-shaders", launch::log_stamp());
    let spec = launch::build_launch_spec(root, &u, translator_override, &[ARG.to_string()], &[], &stamp, "shaders");
    (spec, install::translator_path(root, translator_override))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn progress_lines_are_read_and_anything_else_is_not() {
        assert_eq!(parse_line("prepare-progress translate 120 22033\r\n"), Some((Phase::Translate, 120, 22033)));
        assert_eq!(parse_line("prepare-progress build 0 7"), Some((Phase::Build, 0, 7)));
        assert_eq!(parse_line("prepare-progress tidy 3 9"), Some((Phase::Tidy, 3, 9)));
        for bad in ["", "prepare-progress", "prepare-progress other 1 2", "prepare-progress build 3 2", "prepare-progress build 0 0",
                    "prepare-progress build 1 2 3", "prepare-progress build -1 2", "prepare-shaders: 5 variants"] {
            assert_eq!(parse_line(bad), None, "{bad}");
        }
    }

    fn install(name: &str) -> (PathBuf, PathBuf) {
        let base = std::env::temp_dir().join(format!("klm-shaders-{name}-{}", util::random_hex(6)));
        let root = base.join("work").join("game");
        std::fs::create_dir_all(base.join("src").join("runtime")).unwrap();
        std::fs::create_dir_all(install::userdata_dir(&root).join("logs")).unwrap();
        std::fs::create_dir_all(base.join("work").join("xlate")).unwrap();
        (base, root)
    }

    #[test]
    fn an_engine_that_cannot_list_the_shaders_is_never_asked_to() {
        let (base, root) = install("old");
        assert!(!supported(&root) && !needed(&root, None));
        std::fs::write(base.join("src").join("runtime").join("shader_seed.c"), "x").unwrap();
        assert!(supported(&root));
        assert!(!needed(&root, None), "no game there yet");
        std::fs::remove_dir_all(&base).unwrap();
    }

    #[test]
    fn a_translators_identity_is_the_text_of_its_id_file() {
        let (base, _) = install("id");
        let exe = base.join("work").join("xlate").join("totk_xlate.exe");
        assert_eq!(translator_id(&exe), None);
        std::fs::write(exe.with_extension("id"), "\r\n").unwrap();
        assert_eq!(translator_id(&exe), None);
        std::fs::write(exe.with_extension("id"), "abc\r\n").unwrap();
        assert_eq!(translator_id(&exe).as_deref(), Some("abc"));
        std::fs::remove_dir_all(&base).unwrap();
    }

    /// A stand-in for the engine (cmd.exe): `script` runs in the user data folder.
    #[cfg(windows)]
    fn run(name: &str, script: &str) -> (PathBuf, PathBuf, Preparation, Arc<Mutex<Vec<Progress>>>) {
        let (base, root) = install(name);
        let (mut s, xlate) = spec(&root, None);
        std::fs::write(xlate.with_extension("id"), "abc").unwrap();
        assert_eq!(s.args.last().map(String::as_str), Some(ARG));
        s.exe = crate::winutil::system_exe("cmd.exe");
        s.args = vec!["/d".into(), "/c".into(), script.into()];
        let seen = Arc::new(Mutex::new(Vec::new()));
        let (p, s2) = (Preparation::default(), seen.clone());
        p.start(s, &xlate, Arc::new(move |x| s2.lock().unwrap().push(x.clone()))).unwrap();
        (base, install::userdata_dir(&root).join(MARKER), p, seen)
    }

    #[cfg(windows)]
    fn wait(p: &Preparation) {
        for _ in 0..200 {
            if !p.active() {
                return;
            }
            std::thread::sleep(std::time::Duration::from_millis(50));
        }
        panic!("still running");
    }

    #[cfg(windows)]
    #[test]
    fn a_complete_run_reports_its_progress_and_is_recorded() {
        let (base, marker, p, seen) = run("done", "echo prepare-progress translate 1 2& echo noise& echo prepare-progress build 2 2");
        wait(&p);
        let phases: Vec<_> = seen.lock().unwrap().iter().map(|x| (x.phase, x.done, x.outcome)).collect();
        assert_eq!(phases, [(Phase::List, 0, None), (Phase::Translate, 1, None), (Phase::Build, 2, None), (Phase::Idle, 0, Some("done"))]);
        assert!(std::fs::read_to_string(&marker).unwrap().contains("abc"));
        std::fs::remove_dir_all(&base).unwrap();
    }

    #[cfg(windows)]
    #[test]
    fn a_failed_or_stopped_run_is_not_recorded() {
        let (base, marker, p, _) = run("failed", "exit 3");
        wait(&p);
        assert_eq!((p.progress().outcome, marker.exists()), (Some("failed"), false));
        std::fs::remove_dir_all(&base).unwrap();
        let (base, marker, p, _) = run("stopped", "echo x> game-programs.bin& ping -n 30 127.0.0.1 >nul");
        assert!(p.active());
        let list = marker.with_file_name(LISTS[1]);
        for _ in 0..100 {
            if list.exists() {
                break;
            }
            std::thread::sleep(std::time::Duration::from_millis(50));
        }
        assert!(list.exists());
        p.stop();
        assert_eq!((p.active(), p.progress().outcome, marker.exists()), (false, Some("stopped"), false));
        assert!(!list.exists());
        std::fs::remove_dir_all(&base).unwrap();
    }
}
