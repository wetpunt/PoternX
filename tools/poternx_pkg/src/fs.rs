/* App-root storage.  On Windows/Linux this is a directory tree
 * (<root>/bin, <root>/db, <root>/cache); inside PoternX it is the FAT32
 * /apps volume reached through the kernel's SYS_PXAL_VFS bridge. */

pub const SYS_PXAL_VFS: i64 = 900;
pub const VFS_READ: i64 = 1;
pub const VFS_WRITE: i64 = 2;
pub const VFS_REMOVE: i64 = 3;
pub const VFS_EXISTS: i64 = 4;
pub const VFS_LIST: i64 = 5;
pub const VFS_SIZE: i64 = 6;

#[cfg(feature = "poternx")]
mod syscall {
    use core::arch::asm;
    pub fn raw(n: i64, a1: i64, a2: i64, a3: i64, a4: i64) -> i64 {
        let ret: i64;
        unsafe {
            asm!(
                "syscall",
                inlateout("rax") n => ret,
                in("rdi") a1,
                in("rsi") a2,
                in("rdx") a3,
                in("r10") a4,
                lateout("rcx") _,
                lateout("r11") _,
                options(nostack)
            );
        }
        ret
    }
}

#[cfg(feature = "poternx")]
fn c_path(rel: &str) -> Result<Vec<u8>, String> {
    if rel.is_empty() || rel.contains("..") || rel.starts_with('/') {
        return Err(format!("unsafe app path '{}'", rel));
    }
    let mut b = rel.as_bytes().to_vec();
    b.push(0);
    Ok(b)
}

#[cfg(feature = "poternx")]
pub fn default_root() -> String {
    std::env::var("PXAL_ROOT").unwrap_or_else(|_| "/apps".to_string())
}

#[cfg(not(feature = "poternx"))]
pub fn default_root() -> String {
    if let Ok(r) = std::env::var("PXAL_ROOT") {
        if !r.is_empty() { return r; }
    }
    #[cfg(windows)]
    {
        if let Ok(local) = std::env::var("LOCALAPPDATA") {
            return format!("{}\\PoternX\\apps", local);
        }
        if let Ok(home) = std::env::var("USERPROFILE") {
            return format!("{}\\.poternx\\apps", home);
        }
        return "poternx-apps".to_string();
    }
    #[cfg(not(windows))]
    {
        if let Ok(xdg) = std::env::var("XDG_DATA_HOME") {
            if !xdg.is_empty() { return format!("{}/poternx/apps", xdg); }
        }
        if let Ok(home) = std::env::var("HOME") {
            return format!("{}/.local/share/poternx/apps", home);
        }
        return ".poternx/apps".to_string();
    }
}

pub fn join(root: &str, rel: &str) -> String {
    if cfg!(feature = "poternx") {
        rel.trim_start_matches('/').to_string()
    } else {
        format!("{}/{}", root.trim_end_matches(['/', '\\']), rel)
    }
}

#[cfg(feature = "poternx")]
pub fn read(_root: &str, rel: &str) -> Option<Vec<u8>> {
    let p = c_path(rel).ok()?;
    // Query the exact FAT file size first: a fixed 1 MiB scratch buffer
    // would exhaust the guest's limited heap on every local DB read.
    let size = syscall::raw(SYS_PXAL_VFS, VFS_SIZE, p.as_ptr() as i64, 0, 0);
    if size < 0 || size > 1024 * 1024 { return None; }
    let mut buf = vec![0u8; size as usize];
    let n = syscall::raw(SYS_PXAL_VFS, VFS_READ,
        p.as_ptr() as i64, buf.as_mut_ptr() as i64, buf.len() as i64);
    if n < 0 { None } else { buf.truncate(n as usize); Some(buf) }
}

#[cfg(feature = "poternx")]
pub fn write(_root: &str, rel: &str, data: &[u8]) -> Result<(), String> {
    let p = c_path(rel)?;
    let r = syscall::raw(SYS_PXAL_VFS, VFS_WRITE,
        p.as_ptr() as i64, data.as_ptr() as i64, data.len() as i64);
    if r == 0 { Ok(()) } else { Err(format!("FAT write '{}' failed ({})", rel, r)) }
}

#[cfg(feature = "poternx")]
pub fn remove(_root: &str, rel: &str) -> Result<(), String> {
    let p = c_path(rel)?;
    let r = syscall::raw(SYS_PXAL_VFS, VFS_REMOVE, p.as_ptr() as i64, 0, 0);
    if r == 0 { Ok(()) } else { Err(format!("FAT remove '{}' failed ({})", rel, r)) }
}

#[cfg(feature = "poternx")]
pub fn exists(_root: &str, rel: &str) -> bool {
    match c_path(rel) {
        Ok(p) => syscall::raw(SYS_PXAL_VFS, VFS_EXISTS, p.as_ptr() as i64, 0, 0) == 1,
        Err(_) => false,
    }
}

#[cfg(feature = "poternx")]
pub fn list_db(_root: &str) -> Vec<String> {
    let mut buf = vec![0u8; 8192];
    let n = syscall::raw(SYS_PXAL_VFS, VFS_LIST, 0,
        buf.as_mut_ptr() as i64, buf.len() as i64);
    if n < 0 { return Vec::new(); }
    String::from_utf8_lossy(&buf[..n as usize])
        .lines().map(str::to_string).collect()
}

#[cfg(not(feature = "poternx"))]
fn ensure_dirs(root: &str) -> Result<(), String> {
    for sub in ["bin", "db", "cache"] {
        std::fs::create_dir_all(join(root, sub))
            .map_err(|e| format!("cannot create {}: {}", join(root, sub), e))?;
    }
    Ok(())
}

#[cfg(not(feature = "poternx"))]
pub fn read(root: &str, rel: &str) -> Option<Vec<u8>> {
    std::fs::read(join(root, rel)).ok()
}

#[cfg(not(feature = "poternx"))]
pub fn write(root: &str, rel: &str, data: &[u8]) -> Result<(), String> {
    ensure_dirs(root)?;
    let path = join(root, rel);
    std::fs::write(&path, data).map_err(|e| format!("cannot write {}: {}", path, e))
}

#[cfg(not(feature = "poternx"))]
pub fn remove(root: &str, rel: &str) -> Result<(), String> {
    let path = join(root, rel);
    if !std::path::Path::new(&path).exists() {
        return Err(format!("'{}' not found", rel));
    }
    std::fs::remove_file(&path).map_err(|e| format!("cannot remove {}: {}", path, e))
}

#[cfg(not(feature = "poternx"))]
pub fn exists(root: &str, rel: &str) -> bool {
    std::path::Path::new(&join(root, rel)).exists()
}

#[cfg(not(feature = "poternx"))]
pub fn list_db(root: &str) -> Vec<String> {
    let mut out = Vec::new();
    if let Ok(entries) = std::fs::read_dir(join(root, "db")) {
        for e in entries.flatten() {
            let name = e.file_name().to_string_lossy().into_owned();
            if let Some(base) = name.strip_suffix(".db") {
                out.push(base.to_string());
            }
        }
    }
    out.sort();
    out
}

/// Validate a filename used inside the app root (no path separators / traversal).
pub fn safe_name(name: &str) -> Result<(), String> {
    if name.is_empty() || name == "." || name == ".."
        || name.contains('/') || name.contains('\\') || name.contains("..")
        || name.bytes().any(|b| b.is_ascii_control())
    {
        return Err(format!("unsafe name '{}'", name));
    }
    Ok(())
}

/// Extract the local DB base name from either `<repo-name>` or
/// `<user>/<repo>`.  Rejects path separators and traversal in the result.
pub fn repo_name(user_repo: &str) -> Result<String, String> {
    let name = match user_repo.split_once('/') {
        Some((user, repo)) => {
            if user.is_empty() || repo.is_empty() || repo.contains('/') {
                return Err(format!("expected <user>/<repo>, got '{}'", user_repo));
            }
            safe_name(user)?;
            repo
        }
        None => user_repo,
    };
    safe_name(name)?;
    Ok(name.to_string())
}
