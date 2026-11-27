use std::collections::{HashMap, HashSet};
use std::ffi::c_void;
use std::mem::ManuallyDrop;
use std::path::{Path, PathBuf};
use std::sync::{Arc, Mutex, OnceLock};

use libloading::{Library, Symbol};
use vst3::ComPtr;
use vst3::Steinberg::{
    IPluginFactory, IPluginFactory2, IPluginFactory2Trait, IPluginFactoryTrait, PClassInfo,
    PClassInfo2, kResultOk,
};

use super::util::{cstr_to_string, tuid_to_bytes};

#[derive(Clone, Debug)]
pub struct PluginDescriptor {
    pub name: String,
    pub vendor: String,
    pub subcategories: String,
    pub path: PathBuf,
    pub class_id: [u8; 16],
    pub is_instrument: bool,
}

#[cfg(target_os = "macos")]
#[allow(dead_code)]
struct MacBundleGuard(core_foundation::bundle::CFBundle);

#[cfg(target_os = "macos")]
unsafe impl Send for MacBundleGuard {}
#[cfg(target_os = "macos")]
unsafe impl Sync for MacBundleGuard {}

pub struct Vst3Module {
    // Declare COM pointers before `_library` and drop them explicitly before calling `exit_fn`.
    factory: ManuallyDrop<ComPtr<IPluginFactory>>,
    #[cfg(target_os = "macos")]
    _bundle: Option<MacBundleGuard>,
    #[cfg(target_os = "macos")]
    exit_fn: Option<unsafe extern "C" fn() -> bool>,
    #[cfg(target_os = "linux")]
    exit_fn: Option<unsafe extern "C" fn() -> bool>,
    #[cfg(target_os = "windows")]
    exit_fn: Option<unsafe extern "system" fn() -> bool>,
    _library: Library,
}

impl Drop for Vst3Module {
    fn drop(&mut self) {
        unsafe {
            ManuallyDrop::drop(&mut self.factory);
            if let Some(exit) = self.exit_fn {
                let _ = exit();
            }
        }
    }
}

static MODULE_CACHE: OnceLock<Mutex<HashMap<PathBuf, Arc<Vst3Module>>>> = OnceLock::new();

impl Vst3Module {
    pub fn load(path: &Path) -> Result<Arc<Self>, String> {
        let canonical = std::fs::canonicalize(path).unwrap_or_else(|_| path.to_path_buf());
        let cache = MODULE_CACHE.get_or_init(|| Mutex::new(HashMap::new()));
        if let Ok(guard) = cache.lock()
            && let Some(existing) = guard.get(&canonical)
        {
            return Ok(Arc::clone(existing));
        }

        let bin_path = resolve_binary_path(path)
            .ok_or_else(|| format!("could not resolve VST3 binary inside {}", path.display()))?;

        unsafe {
            let library = Library::new(&bin_path)
                .map_err(|e| format!("failed to load {}: {e}", bin_path.display()))?;

            #[cfg(target_os = "macos")]
            let (bundle_guard, exit_fn) = {
                use core_foundation::base::TCFType;
                use core_foundation::bundle::CFBundle;
                use core_foundation::url::CFURL;

                let bundle = if path.is_dir() {
                    CFURL::from_path(path, true).and_then(CFBundle::new)
                } else {
                    None
                };
                let bundle_ptr = bundle
                    .as_ref()
                    .map(|b| b.as_concrete_TypeRef().cast::<c_void>())
                    .unwrap_or(std::ptr::null_mut());

                if let Ok(entry) =
                    library.get::<unsafe extern "C" fn(*mut c_void) -> bool>(b"bundleEntry\0")
                    && !entry(bundle_ptr)
                {
                    return Err(format!("bundleEntry returned false for {}", path.display()));
                }
                let exit = library
                    .get::<unsafe extern "C" fn() -> bool>(b"bundleExit\0")
                    .ok()
                    .map(|s| *s);
                (bundle.map(MacBundleGuard), exit)
            };

            #[cfg(target_os = "linux")]
            let exit_fn = {
                if let Ok(entry) =
                    library.get::<unsafe extern "C" fn(*mut c_void) -> bool>(b"ModuleEntry\0")
                    && !entry(std::ptr::null_mut())
                {
                    return Err(format!("ModuleEntry returned false for {}", path.display()));
                }
                library
                    .get::<unsafe extern "C" fn() -> bool>(b"ModuleExit\0")
                    .ok()
                    .map(|s| *s)
            };

            #[cfg(target_os = "windows")]
            let exit_fn = {
                if let Ok(entry) = library.get::<unsafe extern "system" fn() -> bool>(b"InitDll\0")
                    && !entry()
                {
                    return Err(format!("InitDll returned false for {}", path.display()));
                }
                library
                    .get::<unsafe extern "system" fn() -> bool>(b"ExitDll\0")
                    .ok()
                    .map(|s| *s)
            };

            let get_factory: Symbol<unsafe extern "system" fn() -> *mut c_void> = library
                .get(b"GetPluginFactory\0")
                .map_err(|e| format!("missing GetPluginFactory in {}: {e}", bin_path.display()))?;

            let raw_factory = get_factory();
            let factory = ComPtr::<IPluginFactory>::from_raw(raw_factory.cast())
                .ok_or_else(|| format!("GetPluginFactory returned null in {}", path.display()))?;

            let module = Arc::new(Self {
                factory: ManuallyDrop::new(factory),
                #[cfg(target_os = "macos")]
                _bundle: bundle_guard,
                exit_fn,
                _library: library,
            });
            if let Ok(mut guard) = cache.lock() {
                guard.insert(canonical, Arc::clone(&module));
            }
            Ok(module)
        }
    }

    pub fn factory(&self) -> &ComPtr<IPluginFactory> {
        &self.factory
    }

    pub fn enumerate_classes(&self, bundle_path: &Path) -> Vec<PluginDescriptor> {
        let mut out = Vec::new();
        let factory2 = self.factory.cast::<IPluginFactory2>();
        let count = unsafe { self.factory.countClasses() };
        for i in 0..count {
            if let Some(f2) = &factory2 {
                let mut info = unsafe { std::mem::zeroed::<PClassInfo2>() };
                if unsafe { f2.getClassInfo2(i, &mut info) } == kResultOk {
                    let category = cstr_to_string(&info.category);
                    if category != "Audio Module Class" {
                        continue;
                    }
                    let subcats = cstr_to_string(&info.subCategories);
                    let is_instrument = subcats.split('|').any(|s| s == "Instrument");
                    out.push(PluginDescriptor {
                        name: cstr_to_string(&info.name),
                        vendor: cstr_to_string(&info.vendor),
                        subcategories: subcats,
                        path: bundle_path.to_path_buf(),
                        class_id: tuid_to_bytes(info.cid),
                        is_instrument,
                    });
                    continue;
                }
            }

            let mut info = unsafe { std::mem::zeroed::<PClassInfo>() };
            if unsafe { self.factory.getClassInfo(i, &mut info) } == kResultOk {
                let category = cstr_to_string(&info.category);
                if category != "Audio Module Class" {
                    continue;
                }
                out.push(PluginDescriptor {
                    name: cstr_to_string(&info.name),
                    vendor: String::new(),
                    subcategories: String::new(),
                    path: bundle_path.to_path_buf(),
                    class_id: tuid_to_bytes(info.cid),
                    is_instrument: true,
                });
            }
        }
        out
    }
}

pub fn resolve_binary_path(path: &Path) -> Option<PathBuf> {
    if path.is_file() {
        return Some(path.to_path_buf());
    }
    if !path.is_dir() {
        return None;
    }

    #[cfg(target_os = "macos")]
    {
        let dir = path.join("Contents/MacOS");
        let entries = std::fs::read_dir(&dir).ok()?;
        let stem = path.file_stem().and_then(|s| s.to_str());
        if let Some(stem) = stem {
            let preferred = dir.join(stem);
            if preferred.is_file() {
                return Some(preferred);
            }
        }
        for entry in entries.flatten() {
            let p = entry.path();
            if p.is_file() {
                return Some(p);
            }
        }
        None
    }

    #[cfg(target_os = "linux")]
    {
        let arch = if cfg!(target_arch = "x86_64") {
            "x86_64-linux"
        } else if cfg!(target_arch = "aarch64") {
            "aarch64-linux"
        } else {
            return None;
        };
        let dir = path.join("Contents").join(arch);
        let entries = std::fs::read_dir(&dir).ok()?;
        for entry in entries.flatten() {
            let p = entry.path();
            if p.is_file() && p.extension().is_some_and(|e| e == "so") {
                return Some(p);
            }
        }
        None
    }

    #[cfg(target_os = "windows")]
    {
        let arch = if cfg!(target_arch = "x86_64") {
            "x86_64-win"
        } else if cfg!(target_arch = "aarch64") {
            "aarch64-win"
        } else {
            "x86-win"
        };
        let dir = path.join("Contents").join(arch);
        let entries = std::fs::read_dir(&dir).ok()?;
        for entry in entries.flatten() {
            let p = entry.path();
            if p.is_file() && p.extension().is_some_and(|e| e == "vst3") {
                return Some(p);
            }
        }
        None
    }
}

fn wavetable_filename() -> &'static str {
    #[cfg(target_os = "macos")]
    {
        "libenableton_wavetable.dylib"
    }
    #[cfg(target_os = "linux")]
    {
        "libenableton_wavetable.so"
    }
    #[cfg(target_os = "windows")]
    {
        "enableton_wavetable.dll"
    }
}

fn candidate_plugin_paths() -> Vec<PathBuf> {
    let mut paths = Vec::new();
    let wt_name = wavetable_filename();

    if let Ok(exe) = std::env::current_exe()
        && let Some(exe_dir) = exe.parent()
    {
        let direct = exe_dir.join(wt_name);
        if direct.is_file() {
            paths.push(direct);
        }
        // When running unit/integration tests from `target/debug/deps/`, check parent dir too.
        if let Some(parent) = exe_dir.parent() {
            let parent_wt = parent.join(wt_name);
            if parent_wt.is_file() {
                paths.push(parent_wt);
            }
        }
    }

    let manifest_dir = PathBuf::from(env!("CARGO_MANIFEST_DIR"));
    let profile_dirs = if cfg!(debug_assertions) {
        ["target/debug", "target/release"]
    } else {
        ["target/release", "target/debug"]
    };
    for sub in profile_dirs {
        let p = manifest_dir.join(sub).join(wt_name);
        if p.is_file() {
            paths.push(p);
        }
    }

    let mut search_dirs = Vec::new();
    #[cfg(target_os = "macos")]
    {
        search_dirs.push(PathBuf::from("/Library/Audio/Plug-Ins/VST3"));
        if let Ok(home) = std::env::var("HOME") {
            search_dirs.push(PathBuf::from(home).join("Library/Audio/Plug-Ins/VST3"));
        }
    }
    #[cfg(target_os = "linux")]
    {
        search_dirs.push(PathBuf::from("/usr/lib/vst3"));
        search_dirs.push(PathBuf::from("/usr/local/lib/vst3"));
        if let Ok(home) = std::env::var("HOME") {
            search_dirs.push(PathBuf::from(home).join(".vst3"));
        }
    }
    #[cfg(target_os = "windows")]
    {
        if let Ok(common) = std::env::var("COMMONPROGRAMFILES") {
            search_dirs.push(PathBuf::from(common).join("VST3"));
        }
        if let Ok(local) = std::env::var("LOCALAPPDATA") {
            search_dirs.push(PathBuf::from(local).join("Programs/Common/VST3"));
        }
    }

    for dir in search_dirs {
        collect_vst3_bundles(&dir, &mut paths, 3);
    }

    paths
}

fn collect_vst3_bundles(dir: &Path, out: &mut Vec<PathBuf>, depth: usize) {
    if depth == 0 {
        return;
    }
    let Ok(entries) = std::fs::read_dir(dir) else {
        return;
    };
    for entry in entries.flatten() {
        let p = entry.path();
        if p.extension().is_some_and(|e| e == "vst3") {
            out.push(p);
        } else if p.is_dir() {
            collect_vst3_bundles(&p, out, depth - 1);
        }
    }
}

pub fn scan_plugins() -> Vec<PluginDescriptor> {
    let mut seen_cids: HashSet<[u8; 16]> = HashSet::new();
    let mut seen_paths: HashSet<PathBuf> = HashSet::new();
    let mut result = Vec::new();

    for path in candidate_plugin_paths() {
        let canonical = std::fs::canonicalize(&path).unwrap_or_else(|_| path.clone());
        if !seen_paths.insert(canonical) {
            continue;
        }
        let Ok(module) = Vst3Module::load(&path) else {
            continue;
        };
        for desc in module.enumerate_classes(&path) {
            if seen_cids.insert(desc.class_id) {
                result.push(desc);
            }
        }
    }

    result
}

pub fn wavetable_class_id() -> [u8; 16] {
    tuid_to_bytes(vst3::uid(
        0x454E_4142,
        0x4C45_5754,
        0x5653_5433,
        0x0000_0001,
    ))
}

pub fn find_wavetable_plugin() -> Option<PluginDescriptor> {
    let cid = wavetable_class_id();
    let plugins = scan_plugins();
    plugins
        .iter()
        .find(|p| p.class_id == cid)
        .or_else(|| plugins.iter().find(|p| p.name == "Enableton Wavetable"))
        .cloned()
}
