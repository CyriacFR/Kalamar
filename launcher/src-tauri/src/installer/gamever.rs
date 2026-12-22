//! The one place that names the game version this launcher builds, and the ones it built before.
//!
//! The launcher supports ONE version of the game at a time. When the game is updated, this file is what changes (the
//! constants of [`CURRENT`], the version it replaces put first in [`PREVIOUS`], with `recomp/targets.py` of the
//! engine's source), plus the version text of the four interface languages (`src/locales/*/install.ts`, checked by
//! `locale_versions_are_the_current_or_the_previous_one`). Everything else (the wizard, the file checks, the build
//! label, the Play page) reads it from here.
//!
//! [`PREVIOUS`] exists only to recognize what a player still has: an install built for one of those versions is
//! offered the update to [`CURRENT`], and their update files are named for what they are when the wizard is given one.
//! Nothing builds them any more.

use std::path::{Path, PathBuf};

/// Facts about the version the launcher builds. Sizes, versions and file names that identify the player's own copy
/// (the same kind of facts the file checks have always used); nothing in them comes from the game's contents.
pub struct GameVersion {
    /// As the player knows it (`12.0.1`).
    pub display: &'static str,
    /// The game's folder under `<install>\work`.
    pub game_dir: &'static str,
    /// The engine's build target (`recomp/targets.py`).
    pub target: &'static str,
    /// The update's content-meta version.
    pub update_version: u64,
    /// The file name of the update's Program NCA (the NCA id is a hash of its content).
    pub update_program_nca: &'static str,
    /// Size of the merged RomFS image (the merge step's progress and the space it needs).
    pub romfs_size: u64,
}

/// The version the launcher builds and runs.
pub const CURRENT: GameVersion = GameVersion {
    display: "12.0.1",
    game_dir: "splatoon3-12.0.1",
    target: "splatoon3-v1201",
    update_version: 2_883_584,
    update_program_nca: "a523e4bb3ad840d62b39dcc74ea8adaf.nca",
    romfs_size: 10_061_815_420,
};

/// A version the launcher built before [`CURRENT`]: what an older install may still hold.
pub struct PreviousVersion {
    pub display: &'static str,
    pub game_dir: &'static str,
    pub update_version: u64,
    pub update_program_nca: &'static str,
}

/// The versions the launcher built before [`CURRENT`], newest first: 11.3.0 (what most installs hold) and 11.2.0 (an
/// install that was never updated to 11.3.0). Both are updated straight to [`CURRENT`].
pub const PREVIOUS: [PreviousVersion; 2] = [
    PreviousVersion { display: "11.3.0", game_dir: "splatoon3-11.3.0", update_version: 2_752_512, update_program_nca: "b17c38424e33cec90d4407ef33c7848d.nca" },
    PreviousVersion { display: "11.2.0", game_dir: "splatoon3-11.2.0", update_version: 2_686_976, update_program_nca: "aada92e014fb1a953bbb735fceb491a9.nca" },
];

/// The previous version whose update has this Program NCA (by its file name) or this content-meta version.
pub fn previous_update(program_nca: Option<&str>, meta_version: Option<u64>) -> Option<&'static PreviousVersion> {
    PREVIOUS.iter().find(|v| program_nca == Some(v.update_program_nca)).or_else(|| PREVIOUS.iter().find(|v| meta_version == Some(v.update_version)))
}

/// Folder names of games are `splatoon3-<version>`.
const DIR_PREFIX: &str = "splatoon3-";

/// The version a game folder is for, from its name (`...\work\splatoon3-11.2.0` is `11.2.0`). `None` for any other
/// name (a folder somebody named by hand: nothing is claimed about it).
pub fn folder_version(root: &Path) -> Option<String> {
    let name = root.file_name()?.to_str()?;
    let v = name.strip_prefix(DIR_PREFIX)?;
    let ok = v.split('.').count() == 3 && v.split('.').all(|p| !p.is_empty() && p.len() <= 4 && p.bytes().all(|b| b.is_ascii_digit()));
    ok.then(|| v.to_string())
}

/// The game in `root` was built for another version than [`CURRENT`] (by its folder name, the only record it has).
/// Online play is not offered with it, and the Play page asks for the update. A folder with another kind of name is
/// taken as current: it is the player's own choice.
pub fn is_outdated_root(root: &Path) -> bool {
    folder_version(root).is_some_and(|v| v != CURRENT.display)
}

/// The game folder of a previous version in an install, when it is there as a real folder (a link is never one).
fn previous_folder(install: &Path, v: &PreviousVersion) -> Option<PathBuf> {
    let p = install.join("work").join(v.game_dir);
    let m = std::fs::symlink_metadata(&p).ok()?;
    (m.is_dir() && !is_link(&m)).then_some(p)
}

/// Every game folder of a previous version in an install (real folders only), newest version first.
pub fn previous_games(install: &Path) -> Vec<(&'static PreviousVersion, PathBuf)> {
    PREVIOUS.iter().filter_map(|v| previous_folder(install, v).map(|p| (v, p))).collect()
}

/// The previous version's game of an install: the folder the player's data is taken from. An install normally holds
/// one; when it holds several (an earlier update that could not delete the folder before it, or one that stopped
/// half-way), it is the one with the game's executable, then the one whose save was written last (a copy keeps the
/// time its file was written, so what an unfinished update copied is never newer than what it was copied from), then
/// the newer version.
pub fn previous_game(install: &Path) -> Option<(&'static PreviousVersion, PathBuf)> {
    let games = previous_games(install);
    let n = games.len();
    games.into_iter().enumerate().max_by_key(|(i, (_, p))| (p.join("build").join(crate::installer::exe_name(crate::installer::GAME_STEM)).is_file(), last_save(p), n - i)).map(|(_, g)| g)
}

/// When the save of a game folder was last written.
fn last_save(game: &Path) -> Option<std::time::SystemTime> {
    save_written(&crate::install::userdata_dir(game).join("profile"))
}

/// `root` is the game folder of a previous version in the install `install`.
pub fn is_previous_game_of(install: &Path, root: &Path) -> bool {
    previous_games(install).iter().any(|(_, p)| p.as_os_str().eq_ignore_ascii_case(root.as_os_str()))
}

/// A symbolic link, a junction or any other reparse point: something that may lead out of the folder it is in.
#[cfg(windows)]
pub fn is_link(m: &std::fs::Metadata) -> bool {
    use std::os::windows::fs::MetadataExt;
    const FILE_ATTRIBUTE_REPARSE_POINT: u32 = 0x400;
    m.file_type().is_symlink() || m.file_attributes() & FILE_ATTRIBUTE_REPARSE_POINT != 0
}

#[cfg(not(windows))]
pub fn is_link(m: &std::fs::Metadata) -> bool {
    m.file_type().is_symlink()
}

/// What the game derives from the code and shaders it runs (translated shaders, recorded pipelines): not the player's,
/// rebuilt by playing, and not carried to a game built from another `main`, whose use of them cannot be assumed.
pub const DERIVED_CACHES: [&str; 11] =
    ["shader-cache", "pipeline-cache.bin", "pipeline-keys.bin", "pipeline-use.bin", "shader-answers.bin", "shader-programs.bin", "shader-prepared.bin",
     "shader-preparation.json", "driver-cache", "game-answers.bin", "game-programs.bin"];

/// The parts of a profile folder that hold one save together: the committed save (`save/<uid>`), the commits that wait to
/// be swapped in (`save-tx`), and the identity that names `<uid>`. They are carried as one: `save-tx/ready-<n>` outranks
/// the committed save at the next start, so one left from an earlier copy would bring back an older save.
const SAVE_DIRS: [&str; 2] = ["save", "save-tx"];
const SAVE_UID: &str = "account.uid";
/// In `save-tx`, what is no save yet: the working copy of a run and an unfinished staging copy.
const SAVE_UNCOMMITTED: [&str; 2] = ["work", "new"];
/// The beginning of the name of the folder that keeps a save another one replaced, beside it.
const SAVE_ASIDE: &str = "save-replaced-";
/// The end of the name of a file being copied ([`copy_file`]).
const PART: &str = ".carry-part";

/// Copies what the player made in the old game folder (`userdata*`: saves, profile, logs, the second player's folder)
/// into the new one, never following a link; the derived caches ([`DERIVED_CACHES`]) stay behind. It may run again over
/// its own earlier copy (an update that stopped and goes on days later, the old game played meanwhile): what is newer in
/// the old folder replaces it, what is newer in the new folder stays. Anything that cannot be read is an error, since the
/// old folder is deleted afterwards. Returns the number of files copied and the links skipped.
pub fn carry_user_data(from_game: &Path, to_game: &Path) -> std::io::Result<(u64, u64)> {
    let (mut files, mut skipped) = (0u64, 0u64);
    for e in std::fs::read_dir(from_game)? {
        let e = e?;
        let name = e.file_name();
        if !name.to_string_lossy().to_ascii_lowercase().starts_with("userdata") {
            continue;
        }
        let m = std::fs::symlink_metadata(e.path())?;
        if is_link(&m) || !m.is_dir() {
            skipped += 1;
            continue;
        }
        let (from, to) = (e.path(), to_game.join(&name));
        let (from_profile, to_profile) = (from.join("profile"), to.join("profile"));
        let save_settled = carry_save(&from_profile, &to_profile, &mut files, &mut skipped)?;
        let skip = |p: &Path| {
            let (dir, name) = (p.parent().unwrap_or(p), p.file_name().unwrap_or_default().to_string_lossy());
            if dir == from {
                DERIVED_CACHES.iter().any(|c| name.eq_ignore_ascii_case(c))
            } else if dir == from_profile {
                save_settled && (SAVE_DIRS.contains(&&*name) || name == SAVE_UID)
            } else {
                p == from_profile.join("save-tx").join(SAVE_UNCOMMITTED[0])
            }
        };
        copy_tree(&from, &to, &skip, &mut files, &mut skipped)?;
    }
    Ok((files, skipped))
}

/// Carries the save of one profile folder as a whole: the one of `from` replaces the one of `to` when it was written
/// later (or `to` has none). `false`: both are as old (a copy that may have stopped half-way) or there is none, and the
/// files missing in `to` are left to the ordinary copy.
fn carry_save(from: &Path, to: &Path, files: &mut u64, skipped: &mut u64) -> std::io::Result<bool> {
    let real_dir = |p: &Path| std::fs::symlink_metadata(p).is_ok_and(|m| m.is_dir() && !is_link(&m));
    let link = |p: &Path| std::fs::symlink_metadata(p).is_ok_and(|m| is_link(&m));
    if !real_dir(from) || SAVE_DIRS.iter().any(|d| link(&from.join(d))) {
        return Ok(false);
    }
    // A player's own link in the new folder leads to a save kept elsewhere: not this function's to replace.
    if link(to) || SAVE_DIRS.iter().any(|d| link(&to.join(d))) {
        return Ok(true);
    }
    match save_written(from).cmp(&save_written(to)) {
        std::cmp::Ordering::Less => return Ok(true),
        std::cmp::Ordering::Equal => return Ok(false),
        std::cmp::Ordering::Greater => {}
    }
    // Copied beside first, so a copy that fails (a full disk) leaves the save in place as it was.
    let fresh = to.join("save-carry");
    if fresh.exists() {
        remove_tree_no_follow(&fresh)?;
    }
    let uncommitted = from.join("save-tx").join(SAVE_UNCOMMITTED[0]);
    let copied = SAVE_DIRS.iter().filter(|d| real_dir(&from.join(d))).try_for_each(|d| copy_tree(&from.join(d), &fresh.join(d), &|p| p == uncommitted, files, skipped));
    if let Err(e) = copied {
        let _ = remove_tree_no_follow(&fresh);
        return Err(e);
    }
    // Stopped anywhere below, `to` holds an older save than `from` or a part of the same one: the next run ends the work.
    // The replaced save is set aside, never deleted: file times alone say which one the player wants.
    let aside = to.join(format!("{SAVE_ASIDE}{}-{}", crate::util::now_secs(), crate::util::random_hex(2)));
    for d in SAVE_DIRS.iter().rev().filter(|d| to.join(d).exists()) {
        std::fs::create_dir_all(&aside)?;
        std::fs::rename(to.join(d), aside.join(d))?;
    }
    if aside.exists() && to.join(SAVE_UID).is_file() {
        std::fs::copy(to.join(SAVE_UID), aside.join(SAVE_UID))?;   // the name of the folder under save/
    }
    if from.join(SAVE_UID).is_file() {
        copy_file(&from.join(SAVE_UID), &to.join(SAVE_UID))?;
        *files += 1;
    }
    for d in SAVE_DIRS.iter().filter(|d| fresh.join(d).exists()) {
        std::fs::rename(fresh.join(d), to.join(d))?;
    }
    std::fs::remove_dir(&fresh)?;
    Ok(true)
}

/// When the save of a profile folder was last written: its newest committed file. `None`: it has no save.
fn save_written(profile: &Path) -> Option<std::time::SystemTime> {
    fn newest(dir: &Path, skip: &[&str]) -> Option<std::time::SystemTime> {
        let real = std::fs::symlink_metadata(dir).is_ok_and(|m| m.is_dir() && !is_link(&m));
        let rd = if real { std::fs::read_dir(dir).ok()? } else { return None };
        rd.flatten()
            .filter(|e| !skip.iter().any(|s| e.file_name() == *s) && !e.file_name().to_string_lossy().ends_with(PART))
            .filter_map(|e| {
                let m = std::fs::symlink_metadata(e.path()).ok()?;
                if m.is_dir() && !is_link(&m) { newest(&e.path(), &[]) } else if m.is_file() { m.modified().ok() } else { None }
            })
            .max()
    }
    newest(&profile.join(SAVE_DIRS[0]), &[]).max(newest(&profile.join(SAVE_DIRS[1]), &SAVE_UNCOMMITTED))
}

/// Copies the tree `from` into `to`, except what `skip` names: a file `to` has stays, unless the one of `from` is newer.
fn copy_tree(from: &Path, to: &Path, skip: &dyn Fn(&Path) -> bool, files: &mut u64, skipped: &mut u64) -> std::io::Result<()> {
    std::fs::create_dir_all(to)?;
    for e in std::fs::read_dir(from)? {
        let e = e?;
        let (src, dst) = (e.path(), to.join(e.file_name()));
        if skip(&src) {
            continue;
        }
        let m = std::fs::symlink_metadata(&src)?;
        if is_link(&m) {
            *skipped += 1;
        } else if m.is_dir() {
            copy_tree(&src, &dst, skip, files, skipped)?;
        } else if m.is_file() {
            let wanted = match std::fs::symlink_metadata(&dst) {
                Ok(d) => d.is_file() && !is_link(&d) && matches!((m.modified(), d.modified()), (Ok(a), Ok(b)) if a > b),
                Err(_) => true,
            };
            if wanted {
                copy_file(&src, &dst)?;
                *files += 1;
            }
        }
    }
    Ok(())
}

/// Copies one file over `dst` in one move, with the time it was written: a copy that stops half-way never passes for the
/// file, and a later run can tell which of the two is newer (`std::fs::copy` keeps the time on Windows only).
fn copy_file(src: &Path, dst: &Path) -> std::io::Result<()> {
    let mut part = dst.as_os_str().to_owned();
    part.push(PART);
    let part = PathBuf::from(part);
    writable(&part);
    let _ = std::fs::remove_file(&part);
    std::fs::copy(src, &part)?;
    // Windows sets times and flushes only through a handle that can write; elsewhere a read-only file must do.
    if let Ok(f) = std::fs::File::options().read(true).write(cfg!(windows)).open(&part) {
        if let Ok(t) = std::fs::metadata(src).and_then(|m| m.modified()) {
            let _ = f.set_modified(t);
        }
        f.sync_all()?;
    }
    writable(dst);
    std::fs::rename(&part, dst)
}

/// Windows neither replaces nor deletes a read-only file.
fn writable(p: &Path) {
    #[cfg(windows)]
    if let Ok(m) = std::fs::symlink_metadata(p)
        && m.permissions().readonly()
    {
        let mut perm = m.permissions();
        #[allow(clippy::permissions_set_readonly_false)]
        perm.set_readonly(false);
        let _ = std::fs::set_permissions(p, perm);
    }
    #[cfg(not(windows))]
    let _ = p;
}

/// Removes a folder tree without ever following a link: a link inside is removed itself (its target is left as it
/// is), and anything that is not a plain file or folder is removed as a file. Read-only files are made writable.
pub fn remove_tree_no_follow(dir: &Path) -> std::io::Result<u64> {
    let mut removed = 0u64;
    for e in std::fs::read_dir(dir)?.flatten() {
        let p = e.path();
        let m = std::fs::symlink_metadata(&p)?;
        if is_link(&m) {
            // A directory link (junction) goes with `remove_dir`, a file link with `remove_file`; neither touches the target.
            if std::fs::remove_dir(&p).is_err() {
                std::fs::remove_file(&p)?;
            }
            removed += 1;
        } else if m.is_dir() {
            removed += remove_tree_no_follow(&p)?;
        } else {
            let mut perm = m.permissions();
            #[allow(clippy::permissions_set_readonly_false)]
            perm.set_readonly(false);
            let _ = std::fs::set_permissions(&p, perm);
            std::fs::remove_file(&p)?;
            removed += 1;
        }
    }
    std::fs::remove_dir(dir)?;
    Ok(removed + 1)
}

/// Removes the game folder of every previous version of `install` once the current one is installed and checked, each
/// on its own: one that cannot be removed does not keep the others. Refuses a folder unless it is a real folder
/// inside the install folder (a link, or one that resolves elsewhere, is left alone). Returns each folder with the
/// entries removed or the error; empty: nothing to remove.
pub fn remove_previous_games(install: &Path) -> Vec<(PathBuf, std::io::Result<u64>)> {
    previous_games(install).into_iter().map(|(_, old)| (old.clone(), remove_inside(install, &old))).collect()
}

fn remove_inside(install: &Path, old: &Path) -> std::io::Result<u64> {
    let (Ok(real_old), Ok(real_install)) = (std::fs::canonicalize(old), std::fs::canonicalize(install)) else {
        return Err(std::io::Error::other("the old game folder cannot be resolved"));
    };
    if !real_old.starts_with(&real_install) || real_old.file_name() != old.file_name() {
        return Err(std::io::Error::other("the old game folder is not inside the install folder"));
    }
    remove_tree_no_follow(old)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn tmp(tag: &str) -> PathBuf {
        let d = std::env::temp_dir().join(format!("s3l-gamever-{tag}-{}", crate::util::random_hex(4)));
        std::fs::create_dir_all(&d).unwrap();
        d
    }

    fn touch(p: &Path, text: &str) {
        std::fs::create_dir_all(p.parent().unwrap()).unwrap();
        std::fs::write(p, text).unwrap();
    }

    /// A directory junction `link` to `target` (Windows): what a player or a tool can put inside a folder.
    #[cfg(windows)]
    fn junction(link: &Path, target: &Path) -> bool {
        std::process::Command::new("cmd").args(["/C", "mklink", "/J"]).arg(link).arg(target).output().is_ok_and(|o| o.status.success())
    }

    #[test]
    fn the_constants_agree_with_each_other() {
        assert_eq!(CURRENT.game_dir, format!("splatoon3-{}", CURRENT.display));
        assert_eq!(CURRENT.target, format!("splatoon3-v{}", CURRENT.display.replace('.', "")));
        // The content-meta version of an update is its revision << 16.
        assert_eq!(CURRENT.update_version & 0xFFFF, 0);
        let mut newer = CURRENT.update_version;
        for (i, v) in PREVIOUS.iter().enumerate() {
            assert_eq!(v.game_dir, format!("splatoon3-{}", v.display));
            assert_eq!(v.update_version & 0xFFFF, 0, "{}", v.display);
            assert!(v.update_version < newer, "{}: PREVIOUS is newest first, all older than CURRENT", v.display);
            newer = v.update_version;
            assert_ne!(CURRENT.update_program_nca, v.update_program_nca);
            assert_ne!(CURRENT.game_dir, v.game_dir);
            assert!(PREVIOUS[i + 1..].iter().all(|o| o.update_program_nca != v.update_program_nca && o.game_dir != v.game_dir), "{}", v.display);
        }
        // An update file is told by either mark.
        for v in &PREVIOUS {
            assert_eq!(previous_update(Some(v.update_program_nca), None).map(|p| p.display), Some(v.display));
            assert_eq!(previous_update(Some("0123.nca"), Some(v.update_version)).map(|p| p.display), Some(v.display));
        }
        assert!(previous_update(Some(CURRENT.update_program_nca), Some(CURRENT.update_version)).is_none());
        assert!(previous_update(None, None).is_none());
    }

    #[test]
    fn a_folder_name_tells_the_game_version() {
        assert_eq!(folder_version(Path::new("C:/K/work/splatoon3-11.2.0")).as_deref(), Some("11.2.0"));
        assert_eq!(folder_version(Path::new("C:/K/work/splatoon3-11.3.0/")).as_deref(), Some("11.3.0"));
        assert_eq!(folder_version(Path::new("C:/K/work/splatoon3-12.0.1")).as_deref(), Some("12.0.1"));
        for odd in [r"C:\K\work\game", r"C:\K\work\splatoon3-", r"C:\K\work\splatoon3-11.3", r"C:\K\work\splatoon3-11.3.x", r"C:\K\work\splatoon3-1.2.3.4"] {
            assert_eq!(folder_version(Path::new(odd)), None, "{odd}");
        }
        for v in &PREVIOUS {
            assert!(is_outdated_root(Path::new(&format!("C:/K/work/{}", v.game_dir))), "{}", v.display);
        }
        assert!(!is_outdated_root(Path::new(&format!("C:/K/work/{}", CURRENT.game_dir))));
        assert!(!is_outdated_root(Path::new("D:/my game")), "a folder named by hand is the player's own choice");
    }

    #[test]
    fn locale_versions_are_the_current_or_the_previous_one() {
        // Every game version (a three-part version from 10.0.0 on) in the install texts (and the refusals that name
        // the game) is a version this file names: a new game version is changed here and found there.
        let dir = Path::new(env!("CARGO_MANIFEST_DIR")).join("..").join("src").join("locales");
        let mut seen = 0;
        for lang in ["en", "fr", "es", "ja"] {
            // The wizard asks every player for the current version's update file.
            let install = std::fs::read_to_string(dir.join(lang).join("install.ts")).unwrap_or_default();
            assert!(install.lines().any(|l| l.contains("\"wiz.need.update\"") && l.contains(CURRENT.display)), "{lang}/install.ts: wiz.need.update does not name {}", CURRENT.display);
            for file in ["install.ts", "app.ts", "community.ts"] {
                let Ok(text) = std::fs::read_to_string(dir.join(lang).join(file)) else { continue };
                let b = text.as_bytes();
                let mut i = 0;
                while i < b.len() {
                    if b[i].is_ascii_digit() && (i == 0 || !(b[i - 1].is_ascii_digit() || b[i - 1] == b'.')) {
                        let mut j = i;
                        while j < b.len() && (b[j].is_ascii_digit() || b[j] == b'.') {
                            j += 1;
                        }
                        let tok = text[i..j].trim_end_matches('.');
                        let parts: Vec<&str> = tok.split('.').collect();
                        let game = parts.len() == 3 && parts.iter().all(|p| !p.is_empty() && p.len() <= 2) && parts[0].parse::<u32>().is_ok_and(|major| major >= 10);
                        if game {
                            assert!(tok == CURRENT.display || PREVIOUS.iter().any(|v| v.display == tok), "{lang}/{file}: version {tok} is neither {} nor a previous one", CURRENT.display);
                            seen += 1;
                        }
                        i = j;
                    } else {
                        i += 1;
                    }
                }
            }
        }
        assert!(seen >= 8, "the locale files were not read ({seen} versions found)");
    }

    /// The game folder of `v` in the install `i`.
    fn game_of(i: &Path, v: &PreviousVersion) -> PathBuf {
        i.join("work").join(v.game_dir)
    }

    fn found(i: &Path) -> Option<(&'static str, PathBuf)> {
        previous_game(i).map(|(v, p)| (v.display, p))
    }

    #[test]
    fn the_old_game_is_found_only_as_a_real_folder() {
        for v in &PREVIOUS {
            let i = tmp("find");
            assert_eq!(found(&i), None);
            touch(&game_of(&i, v).join("exefs").join("main"), "x");
            assert_eq!(found(&i), Some((v.display, game_of(&i, v))));
            assert_eq!(previous_games(&i).len(), 1);
            // the current version's folder is never a previous one
            touch(&i.join("work").join(CURRENT.game_dir).join("build").join(crate::installer::exe_name(crate::installer::GAME_STEM)), "new");
            assert_eq!(found(&i), Some((v.display, game_of(&i, v))));
            std::fs::remove_dir_all(&i).unwrap();
        }
    }

    /// A save written `age` seconds before a fixed moment in the game folder `game`.
    fn save_written(game: &Path, age: u64) {
        let p = crate::install::save_dir(game).join("save.dat");
        touch(&p, "SAVE");
        let f = std::fs::File::options().write(true).open(&p).unwrap();
        f.set_modified(std::time::UNIX_EPOCH + std::time::Duration::from_secs(1_800_000_000 - age)).unwrap();
    }

    #[test]
    fn with_two_old_games_the_one_played_is_the_one_taken() {
        let [v113, v112] = [&PREVIOUS[0], &PREVIOUS[1]];
        // 11.3.0 installed by an update that could not delete all of 11.2.0, played since: 11.3.0
        let i = tmp("two-a");
        for v in [v113, v112] {
            touch(&game_of(&i, v).join("build").join(crate::installer::exe_name(crate::installer::GAME_STEM)), "exe");
        }
        save_written(&game_of(&i, v112), 3600);
        save_written(&game_of(&i, v113), 60);
        assert_eq!(found(&i).map(|f| f.0), Some(v113.display));
        // ... not played since (the copy keeps the time of the save it came from): the newer version
        save_written(&game_of(&i, v113), 3600);
        assert_eq!(found(&i).map(|f| f.0), Some(v113.display));
        assert_eq!(previous_games(&i).iter().map(|g| g.0.display).collect::<Vec<_>>(), [v113.display, v112.display]);
        std::fs::remove_dir_all(&i).unwrap();
        // an update to 11.3.0 that stopped before its executable: 11.2.0, the game the player still has
        let i = tmp("two-b");
        touch(&game_of(&i, v113).join("exefs").join("main"), "x");
        save_written(&game_of(&i, v113), 60);
        touch(&game_of(&i, v112).join("build").join(crate::installer::exe_name(crate::installer::GAME_STEM)), "exe");
        save_written(&game_of(&i, v112), 3600);
        assert_eq!(found(&i).map(|f| f.0), Some(v112.display));
        // ... and one that stopped after it, while 11.2.0 was played on: 11.2.0, whose save is the newer one
        touch(&game_of(&i, v113).join("build").join(crate::installer::exe_name(crate::installer::GAME_STEM)), "exe");
        save_written(&game_of(&i, v113), 3600);
        save_written(&game_of(&i, v112), 60);
        assert_eq!(found(&i).map(|f| f.0), Some(v112.display));
        std::fs::remove_dir_all(&i).unwrap();
    }

    #[test]
    fn user_data_is_copied_and_nothing_the_new_game_has_is_overwritten() {
        let i = tmp("carry");
        let (old, new) = (i.join("old"), i.join("new"));
        touch(&old.join("userdata").join("profile").join("save").join("save.dat"), "SAVE-OLD");
        touch(&old.join("userdata").join("logs").join("a.log"), "log");
        touch(&old.join("userdata").join("shader-cache").join("0001.bin"), "derived");
        touch(&old.join("userdata").join("pipeline-keys.bin"), "derived");
        touch(&old.join("userdata").join("profile").join("shader-cache"), "a save-side file of that name is the player's");
        touch(&old.join("userdata-p2").join("profile").join("save").join("save.dat"), "SAVE-P2");
        touch(&old.join("build").join(crate::installer::exe_name(crate::installer::GAME_STEM)), "old exe");
        touch(&new.join("userdata").join("logs").join("a.log"), "newer log");
        let (n, links) = carry_user_data(&old, &new).unwrap();
        assert_eq!((n, links), (3, 0));
        assert_eq!(std::fs::read_to_string(new.join("userdata/profile/save/save.dat")).unwrap(), "SAVE-OLD");
        assert_eq!(std::fs::read_to_string(new.join("userdata-p2/profile/save/save.dat")).unwrap(), "SAVE-P2");
        assert_eq!(std::fs::read_to_string(new.join("userdata/logs/a.log")).unwrap(), "newer log");
        assert!(!new.join("userdata/shader-cache").exists() && !new.join("userdata/pipeline-keys.bin").exists(), "derived caches are rebuilt by playing");
        assert!(!new.join("build").exists(), "only the player's data is carried");
        std::fs::remove_dir_all(&i).unwrap();
    }

    /// Writes `text` to the file `p`, `at` seconds after a fixed moment.
    fn written(p: &Path, text: &str, at: u64) {
        touch(p, text);
        std::fs::File::options().write(true).open(p).unwrap().set_modified(std::time::UNIX_EPOCH + std::time::Duration::from_secs(1_800_000_000 + at)).unwrap();
    }

    fn text(p: PathBuf) -> String {
        std::fs::read_to_string(&p).unwrap_or_else(|e| panic!("{}: {e}", p.display()))
    }

    #[test]
    fn a_save_made_after_an_unfinished_update_is_the_one_carried() {
        for user in ["userdata", "userdata-p2"] {
            let i = tmp("resume");
            let (old, new) = (i.join("old").join(user).join("profile"), i.join("new").join(user).join("profile"));
            written(&old.join("account.uid"), "UID", 0);
            written(&old.join("save/uid/a.sav"), "A1", 10);
            written(&old.join("save/uid/b.sav"), "B1", 10);
            written(&old.join("save/uid/gone.sav"), "GONE", 10);
            // a finished commit that waited when the update first copied the save
            written(&old.join("save-tx/ready-0000000001/a.sav"), "R1", 11);
            written(&old.join("save-tx/work/a.sav"), "uncommitted", 12);
            written(&old.join("playtime.txt"), "1", 10);
            carry_user_data(&i.join("old"), &i.join("new")).unwrap();
            assert_eq!(text(new.join("save/uid/a.sav")), "A1");
            assert_eq!(text(new.join("save-tx/ready-0000000001/a.sav")), "R1");
            assert!(!new.join("save-tx/work").exists(), "what no commit took is no save");
            assert_eq!(std::fs::metadata(new.join("save/uid/a.sav")).unwrap().modified().unwrap(), std::fs::metadata(old.join("save/uid/a.sav")).unwrap().modified().unwrap());
            // nothing changed: nothing is copied again
            assert_eq!(carry_user_data(&i.join("old"), &i.join("new")).unwrap().0, 0);
            // the old game is played: one file of the save changes, one goes, the waiting commit is swapped in
            std::fs::remove_dir_all(old.join("save-tx/ready-0000000001")).unwrap();
            std::fs::remove_file(old.join("save/uid/gone.sav")).unwrap();
            written(&old.join("save/uid/a.sav"), "A2", 500);
            written(&old.join("playtime.txt"), "2", 500);
            carry_user_data(&i.join("old"), &i.join("new")).unwrap();
            assert_eq!((text(new.join("save/uid/a.sav")), text(new.join("save/uid/b.sav"))), ("A2".into(), "B1".into()));
            assert!(!new.join("save-tx/ready-0000000001").exists(), "an old waiting commit would outrank the newer save");
            assert!(!new.join("save/uid/gone.sav").exists(), "the save is replaced as a whole");
            assert_eq!(text(new.join("playtime.txt")), "2");
            assert_eq!(text(new.join("account.uid")), "UID");
            assert!(!new.join("save-carry").exists());
            let aside: Vec<_> = std::fs::read_dir(&new).unwrap().flatten().map(|e| e.path()).filter(|p| p.file_name().unwrap().to_string_lossy().starts_with(SAVE_ASIDE)).collect();
            assert_eq!(aside.len(), 1, "the replaced save is kept, once");
            assert_eq!((text(aside[0].join("save/uid/a.sav")), text(aside[0].join("save/uid/gone.sav")), text(aside[0].join("save-tx/ready-0000000001/a.sav")), text(aside[0].join("account.uid"))),
                ("A1".into(), "GONE".into(), "R1".into(), "UID".into()));
            std::fs::remove_dir_all(&i).unwrap();
        }
    }

    #[test]
    fn a_save_played_on_in_the_new_game_is_left_whole() {
        // The old folder of an earlier update, still there because it could not be deleted.
        let i = tmp("played");
        let (old, new) = (i.join("old/userdata/profile"), i.join("new/userdata/profile"));
        written(&old.join("save/uid/a.sav"), "A1", 10);
        written(&old.join("save/uid/b.sav"), "B1", 10);
        written(&old.join("save-tx/ready-0000000001/a.sav"), "R1", 11);
        written(&new.join("save/uid/a.sav"), "A9", 900);
        carry_user_data(&i.join("old"), &i.join("new")).unwrap();
        assert_eq!(text(new.join("save/uid/a.sav")), "A9");
        assert!(!new.join("save-tx").exists() && !new.join("save/uid/b.sav").exists(), "no part of the older save is mixed in");
        std::fs::remove_dir_all(&i).unwrap();
    }

    #[test]
    fn a_copy_that_stopped_half_way_is_completed() {
        let i = tmp("half");
        let (old, new) = (i.join("old/userdata/profile"), i.join("new/userdata/profile"));
        written(&old.join("save/uid/a.sav"), "A1", 10);
        written(&old.join("save/uid/b.sav"), "B1", 20);
        // only the newest file arrived, and leftovers of the two ways to stop
        written(&new.join("save/uid/b.sav"), "B1", 20);
        written(&new.join("save/uid/a.sav.carry-part"), "A", 900);
        touch(&new.join("save-carry/save/uid/x.sav"), "X");
        carry_user_data(&i.join("old"), &i.join("new")).unwrap();
        assert_eq!((text(new.join("save/uid/a.sav")), text(new.join("save/uid/b.sav"))), ("A1".into(), "B1".into()));
        assert!(!new.join("save/uid/a.sav.carry-part").exists());
        // only the older file arrived: the save is taken again as a whole
        std::fs::remove_file(new.join("save/uid/b.sav")).unwrap();
        carry_user_data(&i.join("old"), &i.join("new")).unwrap();
        assert_eq!((text(new.join("save/uid/a.sav")), text(new.join("save/uid/b.sav"))), ("A1".into(), "B1".into()));
        assert!(!new.join("save-carry").exists());
        std::fs::remove_dir_all(&i).unwrap();
    }

    #[test]
    fn the_time_of_a_save_is_read_below_the_accounts_folder() {
        // The game keeps its save in `save/<uid>`, not in `save` itself.
        let i = tmp("deep");
        let exe = crate::installer::exe_name(crate::installer::GAME_STEM);
        for (v, at) in [(&PREVIOUS[0], 10), (&PREVIOUS[1], 500)] {
            touch(&game_of(&i, v).join("build").join(&exe), "exe");
            written(&crate::install::save_dir(&game_of(&i, v)).join("uid").join("a.sav"), "A", at);
        }
        assert_eq!(found(&i).map(|f| f.0), Some(PREVIOUS[1].display), "the game played last");
        assert!(is_previous_game_of(&i, &game_of(&i, &PREVIOUS[1])) && !is_previous_game_of(&i, &i.join("work").join(CURRENT.game_dir)));
        std::fs::remove_dir_all(&i).unwrap();
    }

    #[cfg(windows)]
    #[test]
    fn a_junction_inside_user_data_is_not_followed_when_carrying() {
        let i = tmp("carrylink");
        let (old, new, outside) = (i.join("old"), i.join("new"), i.join("outside"));
        touch(&outside.join("secret.txt"), "not yours to copy");
        touch(&old.join("userdata").join("profile").join("save").join("save.dat"), "SAVE");
        if !junction(&old.join("userdata").join("link"), &outside) {
            std::fs::remove_dir_all(&i).unwrap();
            return; // the PC does not let this account make junctions
        }
        let (n, links) = carry_user_data(&old, &new).unwrap();
        assert_eq!((n, links), (1, 1));
        assert!(!new.join("userdata").join("link").exists());
        std::fs::remove_dir_all(old.join("userdata").join("link")).unwrap();
        std::fs::remove_dir_all(&i).unwrap();
    }

    #[test]
    fn removing_the_old_games_removes_those_folders_and_only_them() {
        let i = tmp("remove");
        for v in &PREVIOUS {
            let old = game_of(&i, v);
            touch(&old.join("romfs").join("romfs.bin"), "big");
            touch(&old.join("userdata").join("profile").join("save").join("save.dat"), "SAVE");
            std::fs::set_permissions(old.join("romfs").join("romfs.bin"), {
                let mut p = std::fs::metadata(old.join("romfs").join("romfs.bin")).unwrap().permissions();
                p.set_readonly(true);
                p
            })
            .unwrap();
        }
        touch(&i.join("work").join(CURRENT.game_dir).join("build").join(crate::installer::exe_name(crate::installer::GAME_STEM)), "new exe");
        touch(&i.join("work").join("xlate").join("totk_xlate.exe"), "x");
        let removed = remove_previous_games(&i);
        assert_eq!(removed.iter().map(|r| r.0.clone()).collect::<Vec<_>>(), PREVIOUS.iter().map(|v| game_of(&i, v)).collect::<Vec<_>>());
        assert!(removed.iter().all(|r| r.1.as_ref().is_ok_and(|&n| n > 0)));
        assert!(PREVIOUS.iter().all(|v| !game_of(&i, v).exists()));
        assert!(i.join("work").join(CURRENT.game_dir).join("build").join(crate::installer::exe_name(crate::installer::GAME_STEM)).is_file());
        assert!(i.join("work").join("xlate").join("totk_xlate.exe").is_file());
        assert!(remove_previous_games(&i).is_empty(), "nothing left to remove");
        std::fs::remove_dir_all(&i).unwrap();
    }

    #[cfg(windows)]
    #[test]
    fn a_junction_is_never_followed_out_of_the_install_folder() {
        let i = tmp("junction");
        let outside = tmp("outside");
        touch(&outside.join("precious.txt"), "keep me");
        let old = game_of(&i, &PREVIOUS[0]);
        touch(&old.join("exefs").join("main"), "x");
        // 1. a junction inside the old folder: it is removed, its target stays whole
        if !junction(&old.join("shared"), &outside) {
            std::fs::remove_dir_all(&i).unwrap();
            std::fs::remove_dir_all(&outside).unwrap();
            return;
        }
        assert!(remove_previous_games(&i).iter().all(|r| r.1.is_ok()));
        assert!(!old.exists());
        assert_eq!(std::fs::read_to_string(outside.join("precious.txt")).unwrap(), "keep me");
        // 2. the old folder itself is a junction to somewhere else: nothing is removed
        assert!(junction(&old, &outside));
        assert_eq!(found(&i), None);
        assert!(remove_previous_games(&i).is_empty());
        assert_eq!(std::fs::read_to_string(outside.join("precious.txt")).unwrap(), "keep me");
        std::fs::remove_dir(&old).unwrap();
        std::fs::remove_dir_all(&i).unwrap();
        std::fs::remove_dir_all(&outside).unwrap();
    }
}
