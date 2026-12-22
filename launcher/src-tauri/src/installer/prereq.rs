//! The tools the build needs, found the way `Install-Splat3Recomp.ps1` finds them (Find-Git, Find-Dotnet, Find-Python,
//! Find-VsCpp, Missing-MsysPackages), and what installs them: winget's official packages and MSYS2's pacman.

use super::sys;
use serde::Serialize;
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};
use std::time::{Duration, Instant};

pub const MSYS_ROOT: &str = r"C:\msys64";
pub const WINGET_MSYS2: &str = "MSYS2.MSYS2";
pub const WINGET_DOTNET: &str = "Microsoft.DotNet.SDK.10";
pub const WINGET_PYTHON: &str = "Python.Python.3.13";
pub const WINGET_GIT: &str = "Git.Git";
pub const WINGET_VS: &str = "Microsoft.VisualStudio.BuildTools";
/// winget `--override` for the Visual Studio Build Tools (the C++ workload NativeAOT links with).
pub const VS_OVERRIDE: &str = "--passive --wait --norestart --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended";

/// MSYS2 UCRT64 packages, then the base ones (the script's `$MsysPackages`).
pub fn msys_packages() -> Vec<String> {
    let ucrt = [
        "clang", "lld", "ninja", "gcc", "make", "pkgconf", "sdl3", "opus", "libvpx", "zstd", "vulkan-devel", "vulkan-memory-allocator",
        "vulkan-validation-layers", "shaderc", "spirv-tools",
    ];
    let mut v: Vec<String> = ucrt.iter().map(|p| format!("mingw-w64-ucrt-x86_64-{p}")).collect();
    v.extend(["base-devel", "git", "unzip"].iter().map(|s| s.to_string()));
    v
}

/// Runs a detection command without a window; `None` on failure to start or after the timeout.
pub fn run_capture(exe: &Path, args: &[&str], timeout: Duration) -> Option<(i32, String)> {
    let mut cmd = Command::new(exe);
    cmd.args(args).stdin(Stdio::null()).stdout(Stdio::piped()).stderr(Stdio::null());
    sys::clean_child_env(&mut cmd);
    sys::no_window(&mut cmd);
    let mut child = cmd.spawn().ok()?;
    let out = child.stdout.take();
    let reader = std::thread::spawn(move || {
        let mut s = String::new();
        if let Some(mut o) = out {
            let _ = std::io::Read::read_to_string(&mut o, &mut s);
        }
        s
    });
    let start = Instant::now();
    loop {
        match child.try_wait() {
            Ok(Some(st)) => return Some((st.code().unwrap_or(-1), reader.join().unwrap_or_default())),
            Ok(None) if start.elapsed() < timeout => std::thread::sleep(Duration::from_millis(50)),
            _ => {
                let _ = child.kill();
                let _ = child.wait();
                return None;
            }
        }
    }
}

const T: Duration = Duration::from_secs(30);

/// `exe` names found on PATH, in order. Only absolute entries: an empty or relative one would mean the current folder.
pub fn on_path(exe: &str) -> Vec<PathBuf> {
    std::env::var_os("PATH")
        .map(|p| std::env::split_paths(&p).filter(|d| d.is_absolute()).map(|d| d.join(exe)).filter(|p| p.is_file()).collect())
        .unwrap_or_default()
}

fn env_dir(var: &str) -> Option<PathBuf> {
    std::env::var_os(var).map(PathBuf::from)
}

#[cfg(windows)]
pub fn find_git() -> Option<PathBuf> {
    let mut c = on_path("git.exe");
    c.push(PathBuf::from(r"C:\Program Files\Git\cmd\git.exe"));
    if let Some(l) = env_dir("LOCALAPPDATA") {
        c.push(l.join(r"Programs\Git\cmd\git.exe"));
    }
    c.into_iter().find(|p| p.is_file())
}

#[cfg(windows)]
pub fn find_dotnet() -> Option<PathBuf> {
    let mut c = on_path("dotnet.exe");
    c.push(PathBuf::from(r"C:\Program Files\dotnet\dotnet.exe"));
    c.into_iter()
        .filter(|p| p.is_file())
        .find(|d| run_capture(d, &["--list-sdks"], T).is_some_and(|(_, out)| out.lines().any(|l| l.trim_start().starts_with("10."))))
}

#[cfg(not(windows))]
pub fn find_git() -> Option<PathBuf> {
    on_path("git").into_iter().next()
}

/// `dotnet` with an SDK 10 (`dotnet --list-sdks`), which the shader translator's NativeAOT publish needs.
#[cfg(not(windows))]
pub fn find_dotnet() -> Option<PathBuf> {
    let d = on_path("dotnet").into_iter().next()?;
    dotnet_sdk_10().then_some(d)
}

fn is_py313(p: &Path) -> bool {
    run_capture(p, &["-c", "import sys;print(sys.version_info[:2]==(3,13))"], T).is_some_and(|(_, o)| o.trim() == "True")
}

pub fn find_python() -> Option<PathBuf> {
    let mut c: Vec<PathBuf> = Vec::new();
    for py in on_path("py.exe") {
        if let Some((0, out)) = run_capture(&py, &["-3.13", "-c", "import sys;print(sys.executable)"], T) {
            let p = PathBuf::from(out.trim());
            if !out.trim().is_empty() {
                c.push(p);
            }
        }
    }
    if let Some(l) = env_dir("LOCALAPPDATA") {
        c.push(l.join(r"Programs\Python\Python313\python.exe"));
    }
    c.push(PathBuf::from(r"C:\Program Files\Python313\python.exe"));
    c.extend(on_path("python.exe"));
    c.into_iter().filter(|p| p.is_file()).find(|p| is_py313(p))
}

pub fn vswhere_path() -> PathBuf {
    let pf86 = env_dir("ProgramFiles(x86)").unwrap_or_else(|| PathBuf::from(r"C:\Program Files (x86)"));
    pf86.join(r"Microsoft Visual Studio\Installer\vswhere.exe")
}

pub fn find_vs_cpp() -> Option<PathBuf> {
    let vw = vswhere_path();
    if !vw.is_file() {
        return None;
    }
    let (_, out) = run_capture(
        &vw,
        &["-products", "*", "-latest", "-requires", "Microsoft.VisualStudio.Component.VC.Tools.x86.x64", "-property", "installationPath"],
        T,
    )?;
    let p = out.lines().next().map(str::trim).filter(|s| !s.is_empty())?;
    Some(PathBuf::from(p))
}

pub fn find_winget() -> Option<PathBuf> {
    let mut c = on_path("winget.exe");
    if let Some(l) = env_dir("LOCALAPPDATA") {
        c.push(l.join(r"Microsoft\WindowsApps\winget.exe"));
    }
    c.into_iter().find(|p| p.exists())
}

pub fn msys_bash() -> PathBuf {
    Path::new(MSYS_ROOT).join(r"usr\bin\bash.exe")
}

/// Packages of [`msys_packages`] that pacman does not report as installed (a group counts when pacman lists its
/// members).
pub fn missing_msys_packages() -> Vec<String> {
    let pm = Path::new(MSYS_ROOT).join(r"usr\bin\pacman.exe");
    let all = msys_packages();
    if !pm.is_file() {
        return all;
    }
    let have: Vec<String> = run_capture(&pm, &["-Qq"], T).map(|(_, o)| o.lines().map(|l| l.trim().to_string()).collect()).unwrap_or_default();
    all.into_iter()
        .filter(|p| !have.contains(p))
        .filter(|p| !run_capture(&pm, &["-Qgq", p], T).is_some_and(|(_, o)| o.lines().any(|l| !l.trim().is_empty())))
        .collect()
}

/// MSYS2 UCRT64 has what `tools/build_game.py` compiles and links the game with (installs whose objects were
/// compiled with it keep using it; a first install never needs it).
pub fn msys2_builds() -> bool {
    // Asked once per launcher session (pacman takes seconds; the Play page asks at each visit).
    static ANSWER: std::sync::OnceLock<bool> = std::sync::OnceLock::new();
    *ANSWER.get_or_init(msys2_builds_now)
}

fn msys2_builds_now() -> bool {
    let bin = Path::new(MSYS_ROOT).join("ucrt64").join("bin");
    if !["clang.exe", "ld.lld.exe", "ninja.exe", "SDL3.dll", "libopus-0.dll"].iter().all(|f| bin.join(f).is_file()) {
        return false;
    }
    let need = ["clang", "lld", "ninja", "sdl3", "opus", "libvpx", "zstd", "vulkan-devel", "vulkan-memory-allocator"];
    let missing = missing_msys_packages();
    !need.iter().any(|p| missing.contains(&format!("mingw-w64-ucrt-x86_64-{p}")))
}

#[derive(Debug, Clone, Serialize, PartialEq, Eq)]
pub struct Tool {
    /// `msys2`, `dotnet`, `python`, `git`, `vs_cpp`.
    pub id: &'static str,
    pub winget: &'static str,
    pub path: Option<String>,
}

#[derive(Debug, Clone, Serialize, PartialEq, Eq)]
pub struct Detection {
    pub tools: Vec<Tool>,
    pub missing_packages: Vec<String>,
    pub winget: Option<String>,
}

impl Detection {
    pub fn missing_tools(&self) -> Vec<&Tool> {
        self.tools.iter().filter(|t| t.path.is_none()).collect()
    }
    pub fn complete(&self) -> bool {
        self.missing_tools().is_empty() && self.missing_packages.is_empty()
    }
    pub fn path_of(&self, id: &str) -> Option<PathBuf> {
        self.tools.iter().find(|t| t.id == id).and_then(|t| t.path.clone()).map(PathBuf::from)
    }
}

#[cfg(windows)]
pub fn detect() -> Detection {
    let s = |p: Option<PathBuf>| p.map(|p| p.display().to_string());
    let bash = msys_bash();
    let tools = vec![
        Tool { id: "msys2", winget: WINGET_MSYS2, path: bash.is_file().then(|| bash.display().to_string()) },
        Tool { id: "dotnet", winget: WINGET_DOTNET, path: s(find_dotnet()) },
        Tool { id: "python", winget: WINGET_PYTHON, path: s(find_python()) },
        Tool { id: "git", winget: WINGET_GIT, path: s(find_git()) },
        Tool { id: "vs_cpp", winget: WINGET_VS, path: s(find_vs_cpp()) },
    ];
    Detection { tools, missing_packages: missing_msys_packages(), winget: s(find_winget()) }
}

/// The winget command line for one package (the script's `winget install` arguments, VS override included).
pub fn winget_args(id: &str) -> Vec<String> {
    let mut a: Vec<String> = ["install", "--id", id, "-e", "--source", "winget", "--accept-package-agreements", "--accept-source-agreements"]
        .iter()
        .map(|s| s.to_string())
        .collect();
    if id == WINGET_VS {
        a.push("--override".into());
        a.push(VS_OVERRIDE.into());
    }
    a
}

/// winget exit codes: 0 installed; APPINSTALLER_CLI_ERROR_UPDATE_NOT_APPLICABLE (already there, accepted by the
/// script); "restart required to finish" (the Build Tools with `--norestart`).
pub const WINGET_ALREADY: i32 = -1_978_335_189; // 0x8A15002B
pub const WINGET_REBOOT: i32 = -1_978_334_967; // 0x8A150109
pub const MSI_REBOOT: i32 = 3010;

#[derive(Debug, PartialEq, Eq)]
pub enum WingetOutcome {
    Ok,
    Reboot,
    Failed,
}

pub fn winget_outcome(code: i32) -> WingetOutcome {
    match code {
        0 | WINGET_ALREADY => WingetOutcome::Ok,
        WINGET_REBOOT | MSI_REBOOT => WingetOutcome::Reboot,
        _ => WingetOutcome::Failed,
    }
}

// ---- Linux: the system's tools ---------------------------------------------------------------------------------

/// A tool the Linux build takes from the system (`engine/docs/building.md`, "Linux"), and the packages that provide it.
#[cfg(not(windows))]
#[derive(Debug, Clone, Copy)]
pub struct SystemTool {
    /// Stable id the interface translates: `clang`, `lld`, `ninja`, `python`, ...
    pub id: &'static str,
    /// The package on Arch, and on most distributions.
    pub package: &'static str,
    /// The package on Debian and Ubuntu.
    pub debian: &'static str,
    /// File names looked for on `PATH`, in order.
    pub names: &'static [&'static str],
}

#[cfg(not(windows))]
pub const SYSTEM_TOOLS: [SystemTool; 10] = [
    SystemTool { id: "clang", package: "clang", debian: "clang", names: &["clang"] },
    SystemTool { id: "lld", package: "lld", debian: "lld", names: &["ld.lld", "lld"] },
    // `build_game.py` falls back on the system archiver the same way.
    SystemTool { id: "llvm_ar", package: "binutils", debian: "binutils", names: &["llvm-ar", "ar"] },
    SystemTool { id: "ninja", package: "ninja", debian: "ninja-build", names: &["ninja"] },
    SystemTool { id: "make", package: "make", debian: "make", names: &["make", "gmake"] },
    SystemTool { id: "cc", package: "gcc", debian: "gcc", names: &["cc"] },
    // Only this check runs it (the link names its libraries itself): without it no library could be looked for.
    SystemTool { id: "pkg_config", package: "pkgconf", debian: "pkg-config", names: &["pkg-config", "pkgconf"] },
    SystemTool { id: "python", package: "python", debian: "python3-venv", names: &["python3"] },
    SystemTool { id: "git", package: "git", debian: "git", names: &["git"] },
    SystemTool { id: "dotnet", package: "dotnet-sdk", debian: "dotnet-sdk-10.0", names: &["dotnet"] },
];

/// The development libraries the game links against: id, `pkg-config` name, package on Arch, package on Debian and
/// Ubuntu.
#[cfg(not(windows))]
pub const SYSTEM_LIBS: [(&str, &str, &str, &str); 5] = [
    ("sdl3", "sdl3", "sdl3", "libsdl3-dev"),
    ("opus", "opus", "opus", "libopus-dev"),
    ("vpx", "vpx", "libvpx", "libvpx-dev"),
    ("zstd", "libzstd", "zstd", "libzstd-dev"),
    ("vulkan", "vulkan", "vulkan-headers vulkan-icd-loader", "libvulkan-dev"),
];

/// The static C++ library (`libstdc++.a`, which the game links): id, and the package of the distributions that keep it
/// apart from the compiler (Fedora).
#[cfg(not(windows))]
pub const STATIC_LIBSTDCXX: (&str, &str) = ("libstdcxx", "libstdc++-static");

/// What a run still builds with the system's tools. A step whose result is there asks for none, so an installed game
/// that is up to date needs nothing of the system, and an update only what its own steps use.
#[cfg(not(windows))]
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct SystemNeeds {
    /// The game is compiled and linked.
    pub compile: bool,
    /// hactool is built (`build_hactool.py`).
    pub hactool: bool,
    /// The shader translator is built (`build_xlate.py`).
    pub xlate: bool,
    /// The install folder has no working Python environment.
    pub python: bool,
}

#[cfg(not(windows))]
impl SystemNeeds {
    /// A first install.
    pub const ALL: SystemNeeds = SystemNeeds { compile: true, hactool: true, xlate: true, python: true };

    /// Whether one of those steps uses the tool or library `id`.
    pub fn uses(&self, id: &str) -> bool {
        match id {
            "clang" => self.compile || self.xlate,
            "llvm_ar" => self.compile || self.hactool,
            "make" | "cc" => self.hactool,
            "git" => self.hactool || self.xlate,
            "dotnet" => self.xlate,
            "python" => self.python,
            // lld, Ninja, pkg-config and the libraries: the game's own build.
            _ => self.compile,
        }
    }
}

#[cfg(not(windows))]
pub fn find_system_tool(tool: &SystemTool) -> Option<PathBuf> {
    tool.names.iter().find_map(|n| on_path(n).into_iter().next())
}

/// `pkg-config --exists <name>`: a development library with its headers.
#[cfg(not(windows))]
fn pkg_ready(pkg_config: &Path, name: &str) -> bool {
    run_capture(pkg_config, &["--exists", name], T).is_some_and(|(c, _)| c == 0)
}

/// Whether clang finds `libstdc++.a`: it prints the bare name of a file it does not find. A missing clang is reported as
/// such, not here.
#[cfg(not(windows))]
fn static_libstdcxx_ready() -> bool {
    let Some(clang) = on_path("clang").into_iter().next() else { return true };
    run_capture(&clang, &["-print-file-name=libstdc++.a"], T).is_none_or(|(_, out)| out.trim() != "libstdc++.a")
}

/// The system tools and libraries that the steps of `needs` use and that are not there (`engine/docs/building.md`,
/// "Linux"). It starts several programs: a caller keeps the answer.
#[cfg(not(windows))]
pub fn system_missing(needs: &SystemNeeds) -> Vec<&'static str> {
    let mut missing: Vec<&'static str> = SYSTEM_TOOLS.iter().filter(|t| needs.uses(t.id) && find_system_tool(t).is_none()).map(|t| t.id).collect();
    if needs.uses("dotnet") && !missing.contains(&"dotnet") && !dotnet_sdk_10() {
        missing.push("dotnet");
    }
    if needs.uses("python") && !missing.contains(&"python") && !python_usable() {
        missing.push("python");
    }
    if needs.compile {
        // Without pkg-config nothing can be said of the libraries: it alone is reported, not five that may be there.
        if let Some(pkg_config) = SYSTEM_TOOLS.iter().find(|t| t.id == "pkg_config").and_then(find_system_tool) {
            missing.extend(SYSTEM_LIBS.iter().filter(|(_, name, _, _)| !pkg_ready(&pkg_config, name)).map(|(id, _, _, _)| *id));
        }
        if !static_libstdcxx_ready() {
            missing.push(STATIC_LIBSTDCXX.0);
        }
    }
    missing
}

/// The packages that provide what [`system_missing`] reports, for the plan and the error screen: the Arch name, then the
/// Debian and Ubuntu one when it differs (`sdl3 (libsdl3-dev)`).
#[cfg(not(windows))]
pub fn packages_of(missing: &[&str]) -> Vec<String> {
    let both = |arch: &str, debian: &str| if arch == debian { arch.to_string() } else { format!("{arch} ({debian})") };
    missing
        .iter()
        .map(|id| {
            let tool = SYSTEM_TOOLS.iter().find(|t| t.id == *id).map(|t| both(t.package, t.debian));
            let lib = || SYSTEM_LIBS.iter().find(|(i, _, _, _)| i == id).map(|(_, _, arch, debian)| both(arch, debian));
            tool.or_else(lib).unwrap_or_else(|| if *id == STATIC_LIBSTDCXX.0 { STATIC_LIBSTDCXX.1.to_string() } else { id.to_string() })
        })
        .collect()
}

/// .NET SDK 10 (`dotnet --list-sdks`), which the shader translator's NativeAOT publish needs.
#[cfg(not(windows))]
fn dotnet_sdk_10() -> bool {
    on_path("dotnet")
        .into_iter()
        .next()
        .is_some_and(|d| run_capture(&d, &["--list-sdks"], T).is_some_and(|(_, out)| out.lines().any(|l| l.trim_start().starts_with("10."))))
}

/// The `python3` programs to try, the system's own first: a shell session can put a tool environment's older Python
/// ahead on PATH, and that one is not the interpreter the build needs.
#[cfg(not(windows))]
pub fn python3_candidates() -> Vec<PathBuf> {
    let mut v: Vec<PathBuf> = ["/usr/bin/python3", "/usr/local/bin/python3"].iter().map(PathBuf::from).collect();
    for p in on_path("python3") {
        if !v.contains(&p) {
            v.push(p);
        }
    }
    v
}

/// Whether this `python3` runs and is 3.14 or later (`compression.zstd` is in that standard library). `venv` and pip
/// problems are the Python step's to report, with its log.
#[cfg(not(windows))]
fn python_is_new_enough(p: &Path) -> bool {
    // A single retry covers a spawn that failed because the interpreter was momentarily unavailable.
    (0..2).any(|_| {
        run_capture(p, &["-c", "import sys; print(sys.version_info >= (3, 14))"], T).is_some_and(|(c, out)| c == 0 && out.trim() == "True")
    })
}

#[cfg(not(windows))]
pub fn python_usable() -> bool {
    python3_candidates().iter().any(|p| python_is_new_enough(p))
}

#[cfg(not(windows))]
pub fn find_python_system() -> Option<PathBuf> {
    python3_candidates().into_iter().find(|p| python_is_new_enough(p))
}

#[cfg(not(windows))]
pub fn detect() -> Detection {
    detection(&SystemNeeds::ALL, &system_missing(&SystemNeeds::ALL))
}

/// The tools the steps of `needs` use, and the packages to install for `missing` ([`system_missing`]'s answer for the same
/// needs). A tool that is there but cannot be used (Python before 3.14, a .NET SDK other than 10) has no path.
#[cfg(not(windows))]
pub fn detection(needs: &SystemNeeds, missing: &[&'static str]) -> Detection {
    let path = |t: &SystemTool| find_system_tool(t).filter(|_| !missing.contains(&t.id)).map(|p| p.display().to_string());
    let tools: Vec<Tool> = SYSTEM_TOOLS.iter().filter(|t| needs.uses(t.id)).map(|t| Tool { id: t.id, winget: t.package, path: path(t) }).collect();
    Detection { tools, missing_packages: packages_of(missing), winget: None }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn package_list_matches_the_script() {
        let p = msys_packages();
        assert_eq!(p.len(), 18);
        assert_eq!(p[0], "mingw-w64-ucrt-x86_64-clang");
        assert!(p.contains(&"mingw-w64-ucrt-x86_64-vulkan-memory-allocator".to_string()));
        assert_eq!(&p[15..], ["base-devel", "git", "unzip"]);
    }

    #[test]
    fn winget_arguments_and_codes() {
        let a = winget_args(WINGET_GIT);
        assert_eq!(a[..4], ["install", "--id", "Git.Git", "-e"]);
        assert!(a.contains(&"--source".to_string()) && a.contains(&"winget".to_string()));
        assert!(!a.contains(&"--override".to_string()));
        let v = winget_args(WINGET_VS);
        assert_eq!(v[v.len() - 1], VS_OVERRIDE);
        assert_eq!(winget_outcome(0), WingetOutcome::Ok);
        assert_eq!(winget_outcome(-1978335189), WingetOutcome::Ok);
        assert_eq!(winget_outcome(-1978334967), WingetOutcome::Reboot);
        assert_eq!(winget_outcome(1), WingetOutcome::Failed);
    }

    #[cfg(windows)]
    #[test]
    fn capture_times_out_and_reads_output() {
        let sys = std::env::var_os("SystemRoot").map(PathBuf::from).unwrap_or_else(|| PathBuf::from(r"C:\Windows"));
        let cmd = sys.join(r"System32\cmd.exe");
        let (code, out) = run_capture(&cmd, &["/C", "echo hi"], T).unwrap();
        assert_eq!(code, 0);
        assert_eq!(out.trim(), "hi");
        assert!(run_capture(&cmd, &["/C", "ping -n 5 127.0.0.1 >NUL"], Duration::from_millis(200)).is_none());
        assert!(run_capture(Path::new(r"Z:\none.exe"), &[], T).is_none());
    }

    /// The detection reports only known ids, and a tool it finds is a file that exists. (The CI runner has no game
    /// build tools, so this does not require them: whether a machine is ready is what the plan screen shows.)
    #[cfg(unix)]
    #[test]
    fn linux_system_tool_detection_is_consistent() {
        let known: Vec<&str> = SYSTEM_TOOLS.iter().map(|t| t.id).chain(SYSTEM_LIBS.iter().map(|(id, _, _, _)| *id)).chain([STATIC_LIBSTDCXX.0]).collect();
        let missing = system_missing(&SystemNeeds::ALL);
        for id in &missing {
            assert!(known.contains(id), "unknown id {id}");
        }
        // Without pkg-config the libraries are not reported: they may well be there.
        if missing.contains(&"pkg_config") {
            assert!(!SYSTEM_LIBS.iter().any(|(id, _, _, _)| missing.contains(id)), "{missing:?}");
        }
        let d = detection(&SystemNeeds::ALL, &missing);
        assert_eq!(d.tools.len(), SYSTEM_TOOLS.len());
        assert_eq!(d.missing_packages.len(), missing.len());
        assert!(d.tools.iter().all(|t| t.path.is_none() == missing.contains(&t.id)), "a tool without a path is a missing one: {d:?}");
        for tool in &SYSTEM_TOOLS {
            if let Some(p) = find_system_tool(tool) {
                assert!(p.is_file(), "{}: {}", tool.id, p.display());
            }
        }
    }

    #[cfg(unix)]
    #[test]
    fn missing_packages_are_named_for_both_families_of_distributions() {
        assert_eq!(packages_of(&["clang", "ninja", "sdl3", "zstd", "libstdcxx"]), ["clang", "ninja (ninja-build)", "sdl3 (libsdl3-dev)", "zstd (libzstd-dev)", "libstdc++-static"]);
        for id in SYSTEM_TOOLS.iter().map(|t| t.id).chain(SYSTEM_LIBS.iter().map(|(id, _, _, _)| *id)) {
            assert!(!packages_of(&[id])[0].contains('_'), "{id} has a package name, not its id");
        }
    }

    #[cfg(unix)]
    #[test]
    fn only_the_tools_of_the_steps_left_are_asked_for() {
        let none = SystemNeeds { compile: false, hactool: false, xlate: false, python: false };
        assert!(system_missing(&none).is_empty(), "an up-to-date game needs nothing of the system");
        assert!(detection(&none, &[]).tools.is_empty());
        let ids = |n: &SystemNeeds| SYSTEM_TOOLS.iter().map(|t| t.id).filter(|id| n.uses(id)).collect::<Vec<_>>();
        assert_eq!(ids(&SystemNeeds { compile: true, ..none }), ["clang", "lld", "llvm_ar", "ninja", "pkg_config"]);
        assert_eq!(ids(&SystemNeeds { hactool: true, ..none }), ["llvm_ar", "make", "cc", "git"]);
        assert_eq!(ids(&SystemNeeds { xlate: true, ..none }), ["clang", "git", "dotnet"]);
        assert_eq!(ids(&SystemNeeds { python: true, ..none }), ["python"]);
        assert_eq!(ids(&SystemNeeds::ALL).len(), SYSTEM_TOOLS.len());
    }

    #[cfg(unix)]
    #[test]
    fn capture_times_out_and_reads_output() {        let (code, out) = run_capture(Path::new("sh"), &["-c", "echo hi"], T).unwrap();
        assert_eq!(code, 0);
        assert_eq!(out.trim(), "hi");
        assert!(run_capture(Path::new("sh"), &["-c", "sleep 5"], Duration::from_millis(200)).is_none());
        assert!(run_capture(Path::new("/nonexistent/kalamar-no-such-tool"), &[], T).is_none());
    }
}
