/* Official PoternX GitHub package manifest (pxac.toml, format v1). */

use crate::toml::{self, Document, Table};

pub const FORMAT: &str = "poternx-pxac/1";
pub const MANIFEST_NAME: &str = "pxac.toml";
pub const SUMS_NAME: &str = "SHA256SUMS";
pub const TARGET: &str = "poternx-x86_64";

#[derive(Debug, Clone)]
pub struct App {
    pub name: String,
    pub version: String,
    pub author: String,
    pub license: String,
    pub target: String,
    pub description: String,
}

#[derive(Debug, Clone)]
pub struct Package {
    pub name: String,
    pub binaries: Vec<String>,
    pub description: String,
    pub version: String,
    pub license: String,
}

#[derive(Debug, Clone)]
pub struct Manifest {
    pub format: String,
    pub app: App,
    pub packages: Vec<Package>,
}

fn valid_name(s: &str) -> bool {
    !s.is_empty()
        && s.bytes().all(|b| b.is_ascii_alphanumeric() || b == b'-' || b == b'_' || b == b'.')
}

fn require_str(t: &Table, key: &str, where_: &str) -> Result<String, String> {
    t.str(key)
        .map(str::to_string)
        .ok_or_else(|| format!("{}: missing string '{}'", where_, key))
}

pub fn parse(text: &str) -> Result<Manifest, String> {
    let doc: Document = toml::parse(text)?;
    let format = doc.root().str("format").unwrap_or(FORMAT).to_string();
    if format != FORMAT {
        return Err(format!("unsupported pxac.toml format '{}' (expected {})", format, FORMAT));
    }
    let a = doc.table("app").ok_or("pxac.toml: missing [app] section")?;
    let app = App {
        name: require_str(a, "name", "[app]")?,
        version: require_str(a, "version", "[app]")?,
        author: require_str(a, "author", "[app]")?,
        license: require_str(a, "license", "[app]")?,
        target: a.str("target").unwrap_or(TARGET).to_string(),
        description: a.str("description").unwrap_or("").to_string(),
    };
    if !valid_name(&app.name) {
        return Err("pxac.toml: invalid [app].name".into());
    }
    if app.target != TARGET {
        return Err(format!("pxac.toml: unsupported target '{}' (expected {})", app.target, TARGET));
    }
    let mut packages = Vec::new();
    for p in doc.arrays("package") {
        let name = require_str(&p, "name", "[[package]]")?;
        if !valid_name(&name) {
            return Err(format!("pxac.toml: invalid package name '{}'", name));
        }
        let binaries = p.get("binaries")
            .and_then(|v| v.as_array())
            .map(|a| a.to_vec())
            .unwrap_or_else(|| vec![name.clone()]);
        if binaries.is_empty() {
            return Err(format!("pxac.toml: package '{}' has no binaries", name));
        }
        for b in &binaries {
            if !valid_name(b) {
                return Err(format!("pxac.toml: invalid binary name '{}'", b));
            }
        }
        packages.push(Package {
            name,
            binaries,
            description: p.str("description").unwrap_or("").to_string(),
            version: p.str("version").unwrap_or(&app.version).to_string(),
            license: p.str("license").unwrap_or(&app.license).to_string(),
        });
    }
    if packages.is_empty() {
        return Err("pxac.toml: no [[package]] entries".into());
    }
    Ok(Manifest { format, app, packages })
}

impl Manifest {
    pub fn all_binaries(&self) -> Vec<String> {
        let mut out = Vec::new();
        for p in &self.packages {
            for b in &p.binaries {
                if !out.contains(b) {
                    out.push(b.clone());
                }
            }
        }
        out
    }
    pub fn select(&self, names: &[String]) -> Result<Vec<Package>, String> {
        if names.is_empty() {
            return Ok(self.packages.clone());
        }
        let mut out = Vec::new();
        for want in names {
            let found = self.packages.iter().find(|p| p.name == *want)
                .ok_or_else(|| format!("package '{}' is not in pxac.toml", want))?;
            if !out.iter().any(|p: &Package| p.name == found.name) {
                out.push(found.clone());
            }
        }
        Ok(out)
    }
    pub fn render(&self) -> String {
        let mut s = String::new();
        s.push_str(&format!("format = \"{}\"\n\n", FORMAT));
        s.push_str("[app]\n");
        s.push_str(&format!("name = \"{}\"\n", self.app.name));
        s.push_str(&format!("version = \"{}\"\n", self.app.version));
        s.push_str(&format!("author = \"{}\"\n", self.app.author));
        s.push_str(&format!("license = \"{}\"\n", self.app.license));
        s.push_str(&format!("target = \"{}\"\n", self.app.target));
        if !self.app.description.is_empty() {
            s.push_str(&format!("description = \"{}\"\n", escape_toml(&self.app.description)));
        }
        for p in &self.packages {
            s.push_str("\n[[package]]\n");
            s.push_str(&format!("name = \"{}\"\n", p.name));
            let list = p.binaries.iter()
                .map(|b| format!("\"{}\"", b))
                .collect::<Vec<_>>()
                .join(", ");
            s.push_str(&format!("binaries = [{}]\n", list));
            if !p.description.is_empty() {
                s.push_str(&format!("description = \"{}\"\n", escape_toml(&p.description)));
            }
        }
        s
    }
}

fn escape_toml(s: &str) -> String {
    s.replace('\\', "\\\\").replace('"', "\\\"")
}
