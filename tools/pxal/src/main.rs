/* pxal - PoternX App Installer
 *
 * Installs Rust applications published on GitHub in the official PoternX
 * package format (pxac.toml + SHA256SUMS in the latest release):
 *
 *   pxal install <user>/<repo>
 *   pxal install <user>/<repo>:<pkg1>,<pkg2> [-p <pkg3> <pkg4>]
 *   pxal remove|uninstall|delete|rm <repo-name>
 *   pxal info <repo-name>
 *   pxal verify <repo-name>
 *   pxal --version | -V
 */

use poternx_pkg::{db, fs, http, json, manifest, sha256, PXAL_VERSION, TARGET_ARCH};
use std::collections::BTreeMap;

struct Opts {
    root: String,
    api: String,
    token: Option<String>,
}

impl Opts {
    fn from_args(args: &[String]) -> Result<(Opts, Vec<String>), String> {
        let mut root = fs::default_root();
        let mut api = std::env::var("PXAL_API_BASE").unwrap_or_else(|_| {
            if cfg!(feature = "poternx") {
                "http://10.0.2.2:8765/github".to_string()
            } else {
                "https://api.github.com".to_string()
            }
        });
        let mut token = std::env::var("GITHUB_TOKEN")
            .or_else(|_| std::env::var("GH_TOKEN")).ok();
        let mut rest = Vec::new();
        let mut i = 0;
        while i < args.len() {
            match args[i].as_str() {
                "--root" => {
                    i += 1;
                    root = args.get(i).ok_or("--root needs a directory")?.clone();
                }
                "--api" => {
                    i += 1;
                    api = args.get(i).ok_or("--api needs a base URL")?.clone();
                }
                "--token" => {
                    i += 1;
                    token = Some(args.get(i).ok_or("--token needs a value")?.clone());
                }
                _ => rest.push(args[i].clone()),
            }
            i += 1;
        }
        while api.ends_with('/') { api.pop(); }
        Ok((Opts { root, api, token }, rest))
    }
    fn arg(&self, path: &str) -> String {
        format!("{}/{}", self.api, path.trim_start_matches('/'))
    }
}

fn print_version() {
    println!("pxal {} (PoternX App Installer)", PXAL_VERSION);
    println!("target: {} (x86-64 long mode, static ELF64)", TARGET_ARCH);
    println!("format: {} / {}", manifest::FORMAT, manifest::SUMS_NAME);
}

fn print_help() {
    println!("pxal {} - PoternX App Installer", PXAL_VERSION);
    println!("usage:");
    println!("  pxal install <user>/<repo>");
    println!("  pxal install <user>/<repo>:<pkg1>[,<pkg2>,...] [-p <pkg1> <pkg2>]");
    println!("  pxal remove|uninstall|delete|rm <repo-name>");
    println!("  pxal info <repo-name>");
    println!("  pxal verify <repo-name>");
    println!("  pxal --version | -V");
    println!("options: --root <dir>  --api <base-url>  --token <github-token>");
}

fn main() {
    let args: Vec<String> = std::env::args().skip(1).collect();
    if args.iter().any(|a| a == "-V" || a == "--version") && args.len() <= 3 {
        print_version();
        return;
    }
    if args.is_empty() || args.iter().any(|a| a == "-h" || a == "--help" || a == "help") {
        print_help();
        return;
    }
    let (opts, rest) = match Opts::from_args(&args) {
        Ok(v) => v,
        Err(e) => { eprintln!("pxal: {}", e); std::process::exit(2); }
    };
    let cmd = rest[0].as_str();
    let result = match cmd {
        "version" | "-V" | "--version" => { print_version(); Ok(()) }
        "help" | "-h" | "--help" => { print_help(); Ok(()) }
        "install" => cmd_install(&opts, &rest[1..]),
        "remove" | "uninstall" | "delete" | "rm" => cmd_remove(&opts, &rest[1..]),
        "info" => cmd_info(&opts, &rest[1..]),
        "verify" => cmd_verify(&opts, &rest[1..]),
        _ => Err(format!("unknown command '{}' (try pxal --help)", cmd)),
    };
    if let Err(e) = result {
        eprintln!("pxal: {}", e);
        std::process::exit(1);
    }
}

fn load_record(root: &str, repo: &str) -> Result<db::Record, String> {
    let text = fs::read(root, &format!("db/{}.db", repo))
        .ok_or_else(|| format!("'{}' is not installed", repo))?;
    db::parse(&std::str::from_utf8(&text)
        .map_err(|_| "corrupt local database entry".to_string())?)
}

/// Query GitHub for the manifest and the latest release of <user>/<repo>.
struct Upstream {
    user: String,
    repo: String,
    manifest: manifest::Manifest,
    tag: String,
    assets: BTreeMap<String, String>,   /* asset name -> download URL */
    sums: BTreeMap<String, String>,     /* asset name -> sha256 */
}

fn fetch_upstream(opts: &Opts, user_repo: &str) -> Result<Upstream, String> {
    let (user, repo) = user_repo.split_once('/')
        .ok_or_else(|| format!("expected <user>/<repo>, got '{}'", user_repo))?;
    fs::safe_name(user)?;
    fs::safe_name(repo)?;

    let m_url = opts.arg(&format!("repos/{}/{}/contents/{}", user, repo, manifest::MANIFEST_NAME));
    let m_json = http::get_json(&m_url, opts.token.as_deref())?;
    let encoded = m_json.get("content").and_then(json::Value::as_str)
        .ok_or_else(|| format!("{}: no content field ({}?)", manifest::MANIFEST_NAME, m_url))?;
    let m_text = String::from_utf8(json::decode_base64(encoded)?)
        .map_err(|_| "pxac.toml is not UTF-8".to_string())?;
    let man = manifest::parse(&m_text)?;

    let r_url = opts.arg(&format!("repos/{}/{}/releases/latest", user, repo));
    let r_json = http::get_json(&r_url, opts.token.as_deref())?;
    r_json.get("tag_name").and_then(json::Value::as_str)
        .ok_or("latest release has no tag_name")?;
    let tag = r_json.get("tag_name").unwrap().as_str().unwrap().to_string();
    let mut assets = BTreeMap::new();
    if let Some(list) = r_json.get("assets").and_then(json::Value::as_array) {
        for a in list {
            if let (Some(name), Some(url)) = (
                a.get("name").and_then(json::Value::as_str),
                a.get("browser_download_url").and_then(json::Value::as_str),
            ) {
                // A custom --api base (bridge or offline mock) serves raw
                // assets at <api>/repos/<user>/<repo>/releases/assets/<name>.
                let dl = if opts.api == "https://api.github.com" {
                    url.to_string()
                } else {
                    opts.arg(&format!("repos/{}/{}/releases/assets/{}", user, repo, name))
                };
                assets.insert(name.to_string(), dl);
            }
        }
    }
    let sum_name = if assets.contains_key(manifest::SUMS_NAME) {
        manifest::SUMS_NAME
    } else if assets.contains_key("checksums.txt") {
        "checksums.txt"
    } else {
        return Err("latest release has no SHA256SUMS / checksums.txt asset".into());
    };
    let sum_bytes = http::get_bytes(&assets[sum_name], opts.token.as_deref())?;
    let mut sums = BTreeMap::new();
    for line in String::from_utf8_lossy(&sum_bytes).lines() {
        if let Some((name, hash)) = sha256::parse_sum_line(line) {
            sums.insert(name, hash);
        }
    }
    if sums.is_empty() {
        return Err(format!("{} contains no valid SHA-256 lines", sum_name));
    }
    Ok(Upstream {
        user: user.to_string(), repo: repo.to_string(),
        manifest: man, tag, assets, sums,
    })
}

fn now_string() -> String {
    match std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH) {
        Ok(d) => format!("unix-{}", d.as_secs()),
        Err(_) => "unknown".to_string(),
    }
}

fn cmd_install(opts: &Opts, args: &[String]) -> Result<(), String> {
    if args.is_empty() {
        return Err("usage: pxal install <user>/<repo>[:<pkg1>,<pkg2>] [-p <pkg1> <pkg2>]".into());
    }
    let mut spec = args[0].clone();
    let mut selected: Vec<String> = Vec::new();
    let mut i = 1;
    while i < args.len() {
        if args[i] == "-p" || args[i] == "--packages" {
            i += 1;
            while i < args.len() && !args[i].starts_with('-') {
                selected.push(args[i].clone());
                i += 1;
            }
        } else {
            return Err(format!("unexpected argument '{}'", args[i]));
        }
    }
    if let Some((base, pkgs)) = spec.clone().split_once(':') {
        let pkgs = pkgs.to_string();
        spec = base.to_string();
        for p in pkgs.split(',') {
            if !p.is_empty() { selected.push(p.trim().to_string()); }
        }
    }
    let up = fetch_upstream(opts, &spec)?;
    let packages = up.manifest.select(&selected)?;
    let mut wanted = Vec::new();
    for p in &packages {
        for b in &p.binaries {
            if !wanted.contains(b) { wanted.push(b.clone()); }
        }
    }
    println!("install: {}/{} ({}, target {})", up.user, up.repo, up.tag, up.manifest.app.target);
    println!("packages: {}", packages.iter().map(|p| p.name.as_str())
        .collect::<Vec<_>>().join(", "));

    let mut binaries = Vec::new();
    let mut refs = BTreeMap::new();
    for name in &wanted {
        let url = up.assets.get(name)
            .ok_or_else(|| format!("release {} is missing asset '{}'", up.tag, name))?;
        let expected = up.sums.get(name)
            .ok_or_else(|| format!("{} has no checksum for '{}'", manifest::SUMS_NAME, name))?;
        let data = http::get_bytes(url, opts.token.as_deref())?;
        let got = sha256::hex(&data);
        if &got != expected {
            return Err(format!("checksum mismatch for '{}': expected {}, got {}",
                name, expected, got));
        }
        fs::write(opts.root.as_str(), &format!("bin/{}", name), &data)?;
        // Re-read what actually landed in the app root (FAT/userfs/disk).
        let stored = fs::read(opts.root.as_str(), &format!("bin/{}", name))
            .ok_or_else(|| format!("readback of '{}' failed", name))?;
        let stored_hash = sha256::hex(&stored);
        if &stored_hash != expected {
            return Err(format!("installed '{}' failed readback verification", name));
        }
        println!("  {}  {} ({} bytes)", name, stored_hash, stored.len());
        binaries.push(db::BinaryEntry {
            name: name.clone(), sha256: stored_hash, size: stored.len() as u64,
        });
        refs.insert(name.clone(), expected.clone());
    }

    let rec = db::Record {
        name: up.manifest.app.name.clone(),
        author: up.manifest.app.author.clone(),
        repo: format!("{}/{}", up.user, up.repo),
        version: up.manifest.app.version.clone(),
        license: up.manifest.app.license.clone(),
        target: up.manifest.app.target.clone(),
        tag: up.tag.clone(),
        packages: packages.iter().map(|p| p.name.clone()).collect(),
        binaries,
        refs,
        installed: now_string(),
    };
    fs::write(opts.root.as_str(), &format!("db/{}.db", up.repo), db::serialize(&rec).as_bytes())?;
    println!("installed {} package(s), {} binary(ies) from {}/{}",
        rec.packages.len(), rec.binaries.len(), up.user, up.repo);
    Ok(())
}

fn cmd_remove(opts: &Opts, args: &[String]) -> Result<(), String> {
    let repo = args.first()
        .ok_or("usage: pxal remove <repo-name>")?;
    let repo = fs::repo_name(repo)?;
    let rec = load_record(&opts.root, &repo)?;
    let mut removed = 0;
    for b in &rec.binaries {
        let path = format!("bin/{}", b.name);
        if fs::exists(&opts.root, &path) {
            fs::remove(&opts.root, &path)?;
            removed += 1;
        }
    }
    fs::remove(&opts.root, &format!("db/{}.db", repo))?;
    println!("removed {}: {} file(s), local database entry deleted", repo, removed);
    Ok(())
}

fn print_record(r: &db::Record, repo: &str) {
    println!("repo:      {}", r.repo);
    println!("name:      {}", if r.name.is_empty() { repo } else { &r.name });
    println!("author:    {}", r.author);
    println!("version:   {}", r.version);
    println!("license:   {}", r.license);
    println!("target:    {}", r.target);
    println!("release:   {}", r.tag);
    println!("installed: {}", r.installed);
    println!("packages:  {}", r.packages.join(", "));
    println!("binaries ({}):", r.binaries.len());
    for b in &r.binaries {
        println!("  {:<20} {}  {} bytes", b.name, b.sha256, b.size);
    }
}

fn cmd_info(opts: &Opts, args: &[String]) -> Result<(), String> {
    let target = args.first()
        .ok_or("usage: pxal info <repo-name>")?;
    if target.contains('/') {
        let up = fetch_upstream(opts, target)?;
        println!("repo:      {}/{} (GitHub API)", up.user, up.repo);
        println!("name:      {}", up.manifest.app.name);
        println!("author:    {}", up.manifest.app.author);
        println!("version:   {}", up.manifest.app.version);
        println!("license:   {}", up.manifest.app.license);
        println!("target:    {}", up.manifest.app.target);
        println!("release:   {}", up.tag);
        if !up.manifest.app.description.is_empty() {
            println!("summary:   {}", up.manifest.app.description);
        }
        println!("packages:  {}", up.manifest.packages.iter()
            .map(|p| p.name.as_str()).collect::<Vec<_>>().join(", "));
        println!("binaries:  {}", up.manifest.all_binaries().join(", "));
        return Ok(());
    }
    let repo = fs::repo_name(target)?;
    if let Ok(rec) = load_record(&opts.root, &repo) {
        print_record(&rec, &repo);
        return Ok(());
    }
    // Not installed: ask GitHub. Try an explicit user prefix first, then
    // GitHub repository search for the repo name.
    if let Ok(user) = std::env::var("PXAL_USER") {
        let candidate = format!("{}/{}", user, repo);
        if let Ok(up) = fetch_upstream(opts, &candidate) {
            println!("{} is not installed; GitHub info:", repo);
            println!("repo:      {}/{}", up.user, up.repo);
            println!("name:      {}", up.manifest.app.name);
            println!("author:    {}", up.manifest.app.author);
            println!("version:   {}", up.manifest.app.version);
            println!("license:   {}", up.manifest.app.license);
            println!("target:    {}", up.manifest.app.target);
            println!("release:   {}", up.tag);
            println!("packages:  {}", up.manifest.packages.iter()
                .map(|p| p.name.as_str()).collect::<Vec<_>>().join(", "));
            return Ok(());
        }
    }
    let q = opts.arg(&format!("search/repositories?q={}", repo));
    if let Ok(v) = http::get_json(&q, opts.token.as_deref()) {
        if let Some(items) = v.get("items").and_then(json::Value::as_array) {
            for item in items {
                let full = item.get("full_name").and_then(json::Value::as_str).unwrap_or("");
                if full.rsplit('/').next() == Some(repo.as_str()) {
                    let up = fetch_upstream(opts, full)?;
                    println!("{} is not installed; GitHub info:", repo);
                    println!("repo:      {}/{}", up.user, up.repo);
                    println!("name:      {}", up.manifest.app.name);
                    println!("author:    {}", up.manifest.app.author);
                    println!("version:   {}", up.manifest.app.version);
                    println!("license:   {}", up.manifest.app.license);
                    println!("target:    {}", up.manifest.app.target);
                    println!("release:   {}", up.tag);
                    println!("packages:  {}", up.manifest.packages.iter()
                        .map(|p| p.name.as_str()).collect::<Vec<_>>().join(", "));
                    return Ok(());
                }
            }
        }
    }
    Err(format!("'{}' is not installed and no matching GitHub package was found", repo))
}

fn cmd_verify(opts: &Opts, args: &[String]) -> Result<(), String> {
    let repo = fs::repo_name(args.first()
        .ok_or("usage: pxal verify <repo-name>")?)?;
    let rec = load_record(&opts.root, &repo)?;
    // Prefer live reference hashes from the GitHub release; fall back to the
    // ones recorded in the local DB when offline.
    let mut refs = rec.refs.clone();
    let mut source = "cached release hashes".to_string();
    if let Ok(up) = fetch_upstream(opts, &rec.repo) {
        for (name, hash) in &up.sums {
            if refs.contains_key(name) {
                refs.insert(name.clone(), hash.clone());
            }
        }
        source = format!("GitHub release {}", up.tag);
    }
    println!("verify {}: {} (source: {})", repo, rec.repo, source);
    let mut bad = 0;
    for b in &rec.binaries {
        let path = format!("bin/{}", b.name);
        let actual = match fs::read(&opts.root, &path) {
            Some(data) => sha256::hex(&data),
            None => { println!("  MISSING  {}", b.name); bad += 1; continue; }
        };
        let expected = refs.get(&b.name)
            .map(|s| s.as_str()).unwrap_or(&b.sha256);
        if &actual == expected {
            println!("  ok       {}  {}", b.name, actual);
        } else {
            println!("  MISMATCH {}  expected {} got {}", b.name, expected, actual);
            bad += 1;
        }
    }
    if bad != 0 {
        return Err(format!("{} file(s) failed verification", bad));
    }
    println!("verify: all {} installed file(s) match the release checksums",
        rec.binaries.len());
    Ok(())
}
