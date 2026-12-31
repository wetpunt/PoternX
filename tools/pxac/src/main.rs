/* pxac - PoternX App Creator
 *
 * Creates Rust application projects targeting PoternX, builds static ELF64
 * binaries for the PoternX user window, and publishes them to GitHub as a
 * release in the official PoternX package format consumed by pxal.
 */

use poternx_pkg::{http, json, manifest, sha256, TARGET_ARCH};
use std::fs;
use std::path::{Path, PathBuf};
use std::process::Command;

const LINKER_SCRIPT: &str = include_str!("../../poternx-user.ld");

fn main() {
    let args: Vec<String> = std::env::args().skip(1).collect();
    if args.is_empty() || args.iter().any(|a| a == "--help" || a == "-h" || a == "help") {
        print_help();
        return;
    }
    if args.len() == 1 && (args[0] == "--version" || args[0] == "-V") {
        println!("pxac {} (PoternX App Creator)", env!("CARGO_PKG_VERSION"));
        println!("target: {} (x86_64-unknown-linux-musl, static ELF64)", TARGET_ARCH);
        return;
    }
    let result = match args[0].as_str() {
        "new" => cmd_new(&args[1..]),
        "login" => cmd_login(&args[1..]),
        "init" => cmd_init(&args[1..]),
        "build" => cmd_build(&args[1..]),
        "publish" => cmd_publish(&args[1..]),
        "--version" | "-V" => {
            println!("pxac {} (PoternX App Creator)", env!("CARGO_PKG_VERSION"));
            Ok(())
        }
        other => Err(format!("unknown command '{}' (try pxac --help)", other)),
    };
    if let Err(e) = result {
        eprintln!("pxac: {}", e);
        std::process::exit(1);
    }
}

fn cmd_login(args: &[String]) -> Result<(), String> {
    if let Some(token) = flag(args, "--token")? {
        if token.trim().is_empty() { return Err("GitHub token is empty".into()); }
        let dir = dirs_config()?;
        fs::create_dir_all(&dir).map_err(|e| format!("cannot create config dir: {}", e))?;
        let path = dir.join("github-token");
        fs::write(&path, token.trim()).map_err(|e| format!("cannot save token: {}", e))?;
        println!("GitHub token saved locally: {}", path.display());
        return Ok(());
    }

    let url = "https://github.com/settings/tokens";
    if args.iter().any(|a| a == "--browser") || !args.is_empty() {
        let _ = open_browser(url);
        println!("Opened GitHub token settings: {}", url);
        println!("Create a token, then run: pxac login --token <token>");
        return Ok(());
    }

    println!("GitHub browser login:");
    println!("  1. pxac login --browser");
    println!("  2. create a fine-grained PAT for the target repository");
    println!("  3. pxac login --token <token>");
    Ok(())
}

fn dirs_config() -> Result<PathBuf, String> {
    if let Some(v) = std::env::var_os("XDG_CONFIG_HOME") {
        return Ok(PathBuf::from(v).join("poternx"));
    }
    if let Ok(home) = std::env::var("HOME") {
        return Ok(PathBuf::from(home).join(".config").join("poternx"));
    }
    if let Some(v) = std::env::var_os("LOCALAPPDATA") {
        return Ok(PathBuf::from(v).join("PoternX"));
    }
    Err("cannot locate a local config directory".into())
}

fn open_browser(url: &str) -> Result<(), String> {
    #[cfg(target_os = "windows")]
    {
        std::process::Command::new("cmd")
            .args(["/C", "start", "", url])
            .spawn().map_err(|e| e.to_string())?;
    }
    #[cfg(target_os = "linux")]
    {
        std::process::Command::new("xdg-open").arg(url)
            .spawn().map_err(|e| e.to_string())?;
    }
    Ok(())
}

fn print_help() {
    println!("pxac {} - PoternX App Creator", env!("CARGO_PKG_VERSION"));
    println!("usage:");
    println!("  pxac new <name> [--author <a>] [--license <lic>] [--bin <name>]");
    println!("  pxac init [--author <a>] [--license <lic>]");
    println!("  pxac build [--release]");
    println!("  pxac publish [--repo <user>/<repo>] [--token <tok>] [--dry-run]");
    println!("  pxac login [--browser] [--token <tok>]");
    println!("  pxac --version | -V");
    println!("package format: {} + {} in the latest GitHub Release",
        manifest::MANIFEST_NAME, manifest::SUMS_NAME);
}

fn flag(args: &[String], name: &str) -> Result<Option<String>, String> {
    let mut i = 0;
    while i < args.len() {
        if args[i] == name {
            return args.get(i + 1).cloned()
                .map(Some)
                .ok_or_else(|| format!("{} needs a value", name));
        }
        i += 1;
    }
    Ok(None)
}

fn has_flag(args: &[String], name: &str) -> bool {
    args.iter().any(|a| a == name)
}

fn default_author() -> String {
    let out = Command::new("git")
        .args(["config", "user.name"])
        .output();
    match out {
        Ok(o) if o.status.success() => {
            let s = String::from_utf8_lossy(&o.stdout).trim().to_string();
            if !s.is_empty() { return s; }
        }
        _ => {}
    }
    "PoternX Developer".to_string()
}

fn valid_crate_name(s: &str) -> bool {
    !s.is_empty()
        && s.bytes().all(|b| b.is_ascii_alphanumeric() || b == b'-' || b == b'_')
        && !s.bytes().next().unwrap().is_ascii_digit()
}

fn cargo_config() -> &'static str {
    "[build]\ntarget = \"x86_64-unknown-linux-musl\"\n\n\
     [target.x86_64-unknown-linux-musl]\n\
     rustflags = [\n  \
       \"-C\", \"target-feature=+crt-static\",\n  \
       \"-C\", \"relocation-model=static\",\n  \
       \"-C\", \"link-arg=-no-pie\",\n  \
       \"-C\", \"link-arg=-Wl,-T,poternx-user.ld\",\n\
     ]\n"
}

fn write_new_file(path: &Path, content: &str, force: bool) -> Result<(), String> {
    if path.exists() && !force {
        return Err(format!("{} already exists", path.display()));
    }
    if let Some(parent) = path.parent() {
        fs::create_dir_all(parent)
            .map_err(|e| format!("cannot create {}: {}", parent.display(), e))?;
    }
    fs::write(path, content)
        .map_err(|e| format!("cannot write {}: {}", path.display(), e))
}

fn cmd_new(args: &[String]) -> Result<(), String> {
    let name = args.first()
        .ok_or("usage: pxac new <name> [--author <a>] [--license <lic>] [--bin <name>]")?;
    if !valid_crate_name(name) {
        return Err(format!("invalid Rust crate name '{}'", name));
    }
    let dir = PathBuf::from(name);
    if dir.exists() {
        return Err(format!("directory '{}' already exists", dir.display()));
    }
    let author = flag(args, "--author")?.unwrap_or_else(default_author);
    let license = flag(args, "--license")?.unwrap_or_else(|| "MIT".to_string());
    let bin = flag(args, "--bin")?.unwrap_or_else(|| name.replace('-', "_"));
    if !valid_crate_name(&bin) {
        return Err(format!("invalid binary name '{}'", bin));
    }
    let description = flag(args, "--description")?
        .unwrap_or_else(|| format!("PoternX application {}", name));
    let man = manifest::Manifest {
        format: manifest::FORMAT.to_string(),
        app: manifest::App {
            name: name.clone(),
            version: "0.1.0".to_string(),
            author: author.clone(),
            license: license.clone(),
            target: manifest::TARGET.to_string(),
            description: description.clone(),
        },
        packages: vec![manifest::Package {
            name: bin.clone(),
            binaries: vec![bin.clone()],
            description: description.clone(),
            version: "0.1.0".to_string(),
            license: license.clone(),
        }],
    };
    let cargo_toml = format!(
        "[package]\nname = \"{}\"\nversion = \"0.1.0\"\nedition = \"2021\"\n\
         authors = [\"{}\"]\nlicense = \"{}\"\ndescription = \"{}\"\n\n\
         [[bin]]\nname = \"{}\"\npath = \"src/main.rs\"\n",
        name, json::escape(&author), json::escape(&license), json::escape(&description), bin
    );
    let main_rs = format!(
        "/* {} - a Rust application for PoternX, created with PXAC. */\n\
         fn main() {{\n    \
           println!(\"Hello from {} on PoternX!\");\n    \
           let args: Vec<String> = std::env::args().skip(1).collect();\n    \
           for a in args {{ println!(\"arg: {{}}\", a); }}\n}}\n",
        name, name
    );
    let readme = format!(
        "# {}\n\n{}\n\nA Rust application for PoternX ({}), created with PXAC.\n\n\
         ## Build\n\n```bash\npxac build --release\n```\n\n\
         ## Publish to GitHub\n\n```bash\npxac publish --repo <user>/<repo>\n```\n\n\
         ## Install on PoternX\n\n```bash\npxal install <user>/<repo>\n```\n",
        name, description, TARGET_ARCH
    );
    write_new_file(&dir.join("Cargo.toml"), &cargo_toml, false)?;
    write_new_file(&dir.join("src/main.rs"), &main_rs, false)?;
    write_new_file(&dir.join("pxac.toml"), &man.render(), false)?;
    write_new_file(&dir.join("poternx-user.ld"), LINKER_SCRIPT, false)?;
    write_new_file(&dir.join(".cargo/config.toml"), cargo_config(), false)?;
    write_new_file(&dir.join(".gitignore"), "/target\n/dist\n", false)?;
    write_new_file(&dir.join("README.md"), &readme, false)?;
    println!("created Rust app '{}' in {}", name, dir.display());
    println!("next: cd {} && pxac build --release && pxac publish --repo <user>/<repo>", name);
    Ok(())
}

fn parse_cargo_package(text: &str) -> (String, String, String, String) {
    let mut name = String::new();
    let mut version = "0.1.0".to_string();
    let mut license = "MIT".to_string();
    let mut description = String::new();
    let mut in_package = false;
    for raw in text.lines() {
        let line = raw.trim();
        if line.starts_with('[') {
            in_package = line == "[package]";
            continue;
        }
        if !in_package { continue; }
        if let Some((k, v)) = line.split_once('=') {
            let v = v.trim().trim_matches('"').to_string();
            match k.trim() {
                "name" => name = v,
                "version" => version = v,
                "license" => license = v,
                "description" => description = v,
                _ => {}
            }
        }
    }
    (name, version, license, description)
}

fn cmd_init(args: &[String]) -> Result<(), String> {
    let text = fs::read_to_string("Cargo.toml")
        .map_err(|_| "Cargo.toml not found (run `pxac new <name>` or start in a Rust crate)".to_string())?;
    let (name, version, mut license, description) = parse_cargo_package(&text);
    if name.is_empty() { return Err("Cargo.toml has no [package].name".into()); }
    if license.is_empty() { license = "MIT".to_string(); }
    let author = flag(args, "--author")?.unwrap_or_else(default_author);
    let license = flag(args, "--license")?.unwrap_or(license);
    let bin = name.replace('-', "_");
    let man = manifest::Manifest {
        format: manifest::FORMAT.to_string(),
        app: manifest::App {
            name: name.clone(), version, author, license: license.clone(),
            target: manifest::TARGET.to_string(), description: description.clone(),
        },
        packages: vec![manifest::Package {
            name: bin.clone(), binaries: vec![bin.clone()],
            description, version: "0.1.0".to_string(), license,
        }],
    };
    write_new_file(Path::new(manifest::MANIFEST_NAME), &man.render(), false)?;
    write_new_file(Path::new("poternx-user.ld"), LINKER_SCRIPT, true)?;
    write_new_file(Path::new(".cargo/config.toml"), cargo_config(), true)?;
    println!("initialised {} for PoternX ({})", name, TARGET_ARCH);
    Ok(())
}

fn check_poternx_elf(data: &[u8]) -> Result<(), String> {
    if data.len() < 64 || &data[..4] != b"\x7fELF" || data[4] != 2 || data[5] != 1 {
        return Err("artifact is not a little-endian ELF64 image".into());
    }
    let etype = u16::from_le_bytes([data[16], data[17]]);
    let machine = u16::from_le_bytes([data[18], data[19]]);
    let entry = u64::from_le_bytes(data[24..32].try_into().unwrap());
    if etype != 2 || machine != 0x3E {
        return Err("artifact is not a static x86-64 ET_EXEC image (check PXAC link flags)".into());
    }
    if !(0x2000000..0x2200000).contains(&entry) {
        return Err(format!("ELF entry {:#x} is outside the PoternX user window", entry));
    }
    Ok(())
}

fn cmd_build(args: &[String]) -> Result<(), String> {
    let text = fs::read_to_string(manifest::MANIFEST_NAME)
        .map_err(|_| format!("{} not found (run `pxac new` or `pxac init`)", manifest::MANIFEST_NAME))?;
    let man = manifest::parse(&text)?;
    let release = has_flag(args, "--release");
    let profile = if release { "release" } else { "debug" };
    let triple = "x86_64-unknown-linux-musl";
    println!("building {} for {} ({})...", man.app.name, triple, profile);
    let mut cmd = Command::new("cargo");
    cmd.arg("build").arg("--target").arg(triple);
    if release { cmd.arg("--release"); }
    let status = cmd.status()
        .map_err(|e| format!("cannot run cargo: {}", e))?;
    if !status.success() {
        return Err(format!("cargo build failed (install the {} target with `rustup target add {}`)", triple, triple));
    }
    let src_dir = PathBuf::from("target").join(triple).join(profile);
    let dist = PathBuf::from("dist");
    fs::create_dir_all(&dist).map_err(|e| format!("cannot create dist/: {}", e))?;
    let mut sums = String::new();
    for bin in man.all_binaries() {
        let src = src_dir.join(&bin);
        let data = fs::read(&src)
            .map_err(|_| format!("built artifact not found: {}", src.display()))?;
        check_poternx_elf(&data)?;
        let hash = sha256::hex(&data);
        fs::write(dist.join(&bin), &data)
            .map_err(|e| format!("cannot copy {}: {}", bin, e))?;
        sums.push_str(&format!("{}  {}\n", hash, bin));
        println!("  {}  {}  ({} bytes)", bin, hash, data.len());
    }
    fs::write(dist.join(manifest::SUMS_NAME), &sums)
        .map_err(|e| format!("cannot write {}: {}", manifest::SUMS_NAME, e))?;
    fs::write(dist.join(manifest::MANIFEST_NAME), &text)
        .map_err(|e| format!("cannot copy {}: {}", manifest::MANIFEST_NAME, e))?;
    println!("dist/ ready: {} binary(ies) + {} + {}",
        man.all_binaries().len(), manifest::SUMS_NAME, manifest::MANIFEST_NAME);
    Ok(())
}

fn api_base() -> String {
    let mut s = std::env::var("PXAC_API_BASE")
        .unwrap_or_else(|_| "https://api.github.com".to_string());
    while s.ends_with('/') { s.pop(); }
    s
}

fn github_json(method: &str, path: &str, token: &str,
               body: Option<&[u8]>) -> Result<json::Value, String> {
    let url = if path.starts_with("http") {
        path.to_string()
    } else {
        format!("{}{}", api_base(), path)
    };
    let ctype = if body.is_some() { "application/json" } else { "" };
    let r = http::request(method, &url, Some(token), body.map(|b| (b, ctype)))?;
    if r.status == 404 {
        return Ok(json::Value::Null);
    }
    r.ok()?;
    if r.body.is_empty() { return Ok(json::Value::Null); }
    json::parse(&r.text())
}

fn cmd_publish(args: &[String]) -> Result<(), String> {
    let text = fs::read_to_string(manifest::MANIFEST_NAME)
        .map_err(|_| format!("{} not found", manifest::MANIFEST_NAME))?;
    let man = manifest::parse(&text)?;
    let dist = PathBuf::from("dist");
    let sums = dist.join(manifest::SUMS_NAME);
    let manifest_copy = dist.join(manifest::MANIFEST_NAME);
    if !sums.exists() || !manifest_copy.exists() {
        return Err("dist/ is incomplete: run `pxac build --release` first".into());
    }
    let mut files = Vec::new();
    for bin in man.all_binaries() {
        let p = dist.join(&bin);
        if !p.exists() {
            return Err(format!("dist/{} missing: run `pxac build --release` first", bin));
        }
        files.push(bin);
    }
    files.push(manifest::SUMS_NAME.to_string());
    files.push(manifest::MANIFEST_NAME.to_string());
    files.sort();
    files.dedup();

    let dry = has_flag(args, "--dry-run");
    let token = flag(args, "--token")?
        .or_else(|| std::env::var("GITHUB_TOKEN").ok())
        .or_else(|| std::env::var("GH_TOKEN").ok())
        .or_else(|| dirs_config().ok()
            .and_then(|d| fs::read_to_string(d.join("github-token")).ok())
            .map(|s| s.trim().to_string())
            .filter(|s| !s.is_empty()));
    let repo_spec = flag(args, "--repo")?
        .or_else(|| std::env::var("GITHUB_REPOSITORY").ok());
    let repo_spec = match repo_spec {
        Some(r) => r,
        None => {
            let login = github_json("GET", "/user", token.as_deref().unwrap_or(""), None)?
                .get("login").and_then(json::Value::as_str)
                .ok_or("cannot determine GitHub user; pass --repo <user>/<repo>")?
                .to_string();
            format!("{}/{}", login, man.app.name)
        }
    };
    let (user, repo) = repo_spec.split_once('/')
        .ok_or_else(|| format!("expected --repo <user>/<repo>, got '{}'", repo_spec))?;
    let tag = format!("v{}", man.app.version);
    println!("publish: {}/{} tag {} ({} file(s))", user, repo, tag, files.len());
    if dry {
        for f in &files { println!("  [dry-run] upload dist/{}", f); }
        return Ok(());
    }
    let token = token.ok_or("GitHub token required: set GITHUB_TOKEN or pass --token")?;

    // 1. Ensure the repository exists.
    let repo_path = format!("/repos/{}/{}", user, repo);
    let info = github_json("GET", &repo_path, &token, None)?;
    if info.get("full_name").is_none() {
        let body = format!("{{\"name\":\"{}\",\"description\":\"{}\",\"public\":true}}",
            json::escape(repo), json::escape(&man.app.description));
        github_json("POST", "/user/repos", &token, Some(body.as_bytes()))?;
        println!("  created repository {}/{}", user, repo);
    }
    let info = github_json("GET", &repo_path, &token, None)?;
    let branch = info.get("default_branch").and_then(json::Value::as_str)
        .unwrap_or("main").to_string();

    // 2. Commit pxac.toml onto the default branch (idempotent).
    let content_path = format!("{}/contents/{}", repo_path, manifest::MANIFEST_NAME);
    let existing = github_json("GET", &format!("{}?ref={}", content_path, branch), &token, None)?;
    let mut body = format!("{{\"message\":\"Publish PoternX package v{}\",\"content\":\"{}\"",
        json::escape(&man.app.version), json::encode_base64(text.as_bytes()));
    if let Some(sha) = existing.get("sha").and_then(json::Value::as_str) {
        body.push_str(&format!(",\"sha\":\"{}\"", json::escape(sha)));
    }
    body.push('}');
    github_json("PUT", &content_path, &token, Some(body.as_bytes()))?;
    println!("  committed {} on {}", manifest::MANIFEST_NAME, branch);

    // 3. Get or create the release for tag v<version>.
    let rel_path = format!("{}/releases/tags/{}", repo_path, tag);
    let rel = github_json("GET", &rel_path, &token, None)?;
    let (release_id, upload_url) = if rel.get("id").is_some() {
        (rel.get("id").and_then(json::Value::as_u64).unwrap_or(0),
         rel.get("upload_url").and_then(json::Value::as_str).unwrap_or("").to_string())
    } else {
        let body = format!(
            "{{\"tag_name\":\"{}\",\"name\":\"{} {}\",\"body\":\"PoternX package {} (target {})\",\"draft\":false,\"prerelease\":false}}",
            json::escape(&tag), json::escape(&man.app.name), json::escape(&tag),
            json::escape(&man.app.description), json::escape(&man.app.target)
        );
        let created = github_json("POST", &format!("{}/releases", repo_path), &token,
            Some(body.as_bytes()))?;
        (created.get("id").and_then(json::Value::as_u64).unwrap_or(0),
         created.get("upload_url").and_then(json::Value::as_str).unwrap_or("").to_string())
    };
    if release_id == 0 || upload_url.is_empty() {
        return Err("GitHub did not return a release id / upload_url".into());
    }
    let upload_base = upload_url.split('{').next().unwrap_or(&upload_url);
    let assets = rel.get("assets").and_then(json::Value::as_array)
        .map(|a| a.to_vec()).unwrap_or_default();
    for name in &files {
        for a in &assets {
            if a.get("name").and_then(json::Value::as_str) == Some(name.as_str()) {
                if let Some(id) = a.get("id").and_then(json::Value::as_u64) {
                    github_json("DELETE", &format!("{}/releases/assets/{}", repo_path, id),
                        &token, None)?;
                }
            }
        }
        let data = fs::read(dist.join(name))
            .map_err(|e| format!("cannot read dist/{}: {}", name, e))?;
        let url = format!("{}?name={}", upload_base, encode_component(name));
        let r = http::request("POST", &url, Some(&token),
            Some((&data, "application/octet-stream")))?;
        r.ok()?;
        println!("  uploaded {} ({} bytes)", name, data.len());
    }
    println!("published {}/{} release {}", user, repo, tag);
    Ok(())
}

fn encode_component(s: &str) -> String {
    let mut out = String::new();
    for b in s.bytes() {
        if b.is_ascii_alphanumeric() || matches!(b, b'-' | b'_' | b'.' | b'~') {
            out.push(b as char);
        } else {
            out.push_str(&format!("%{:02X}", b));
        }
    }
    out
}
