/* Local installed-app database: one <root>/db/<repo-name>.db file per
 * installed GitHub repository.  Line-based and human-readable so it can be
 * inspected from both the host and the PoternX shell. */

use std::collections::BTreeMap;

pub const DB_FORMAT: &str = "poternx-pxal/1";

#[derive(Debug, Clone)]
pub struct BinaryEntry {
    pub name: String,
    pub sha256: String,
    pub size: u64,
}

#[derive(Debug, Clone)]
pub struct Record {
    pub name: String,
    pub author: String,
    pub repo: String,
    pub version: String,
    pub license: String,
    pub target: String,
    pub tag: String,
    pub packages: Vec<String>,
    pub binaries: Vec<BinaryEntry>,
    pub refs: BTreeMap<String, String>,
    pub installed: String,
}

fn get(fields: &BTreeMap<String, String>, key: &str) -> String {
    fields.get(key).cloned().unwrap_or_default()
}

pub fn parse(text: &str) -> Result<Record, String> {
    let mut fields: BTreeMap<String, String> = BTreeMap::new();
    let mut binaries = Vec::new();
    let mut refs = BTreeMap::new();
    for line in text.lines() {
        let line = line.trim();
        if line.is_empty() || line.starts_with('#') { continue; }
        if let Some(rest) = line.strip_prefix("binary=") {
            let parts: Vec<&str> = rest.split_whitespace().collect();
            if parts.len() != 3 {
                return Err(format!("bad binary line: {}", line));
            }
            binaries.push(BinaryEntry {
                name: parts[0].to_string(),
                sha256: parts[1].to_string(),
                size: parts[2].parse().unwrap_or(0),
            });
            continue;
        }
        if let Some(rest) = line.strip_prefix("ref=") {
            let parts: Vec<&str> = rest.split_whitespace().collect();
            if parts.len() != 2 {
                return Err(format!("bad ref line: {}", line));
            }
            refs.insert(parts[0].to_string(), parts[1].to_string());
            continue;
        }
        if let Some((k, v)) = line.split_once('=') {
            fields.insert(k.to_string(), v.to_string());
        }
    }
    if get(&fields, "format") != DB_FORMAT {
        return Err("unsupported local database format".into());
    }
    let packages = get(&fields, "packages")
        .split(',').filter(|s| !s.is_empty()).map(str::to_string).collect();
    Ok(Record {
        name: get(&fields, "name"),
        author: get(&fields, "author"),
        repo: get(&fields, "repo"),
        version: get(&fields, "version"),
        license: get(&fields, "license"),
        target: get(&fields, "target"),
        tag: get(&fields, "tag"),
        packages,
        binaries,
        refs,
        installed: get(&fields, "installed"),
    })
}

pub fn serialize(r: &Record) -> String {
    let mut s = String::new();
    let mut field = |k: &str, v: &str| s.push_str(&format!("{}={}\n", k, v));
    field("format", DB_FORMAT);
    field("name", &r.name);
    field("author", &r.author);
    field("repo", &r.repo);
    field("version", &r.version);
    field("license", &r.license);
    field("target", &r.target);
    field("tag", &r.tag);
    field("installed", &r.installed);
    field("packages", &r.packages.join(","));
    for b in &r.binaries {
        s.push_str(&format!("binary={} {} {}\n", b.name, b.sha256, b.size));
    }
    for (name, hash) in &r.refs {
        s.push_str(&format!("ref={} {}\n", name, hash));
    }
    s
}
