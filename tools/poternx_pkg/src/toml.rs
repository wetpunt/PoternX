/* Small dependency-free TOML reader covering the pxac.toml subset:
 * key = "string" | integer | bool | ["string", ...], [table], [[array-of-tables]]. */

#[derive(Debug, Clone, PartialEq)]
pub enum Val {
    Str(String),
    Int(i64),
    Bool(bool),
    Array(Vec<String>),
}

impl Val {
    pub fn as_str(&self) -> Option<&str> {
        match self { Val::Str(s) => Some(s), _ => None }
    }
    pub fn as_array(&self) -> Option<&[String]> {
        match self { Val::Array(a) => Some(a), _ => None }
    }
}

#[derive(Debug, Clone, Default)]
pub struct Table {
    pub fields: Vec<(String, Val)>,
}

impl Table {
    pub fn get(&self, key: &str) -> Option<&Val> {
        self.fields.iter().find(|(k, _)| k == key).map(|(_, v)| v)
    }
    pub fn str(&self, key: &str) -> Option<&str> {
        self.get(key).and_then(Val::as_str)
    }
}

#[derive(Debug, Clone, Default)]
pub struct Document {
    pub tables: Vec<(String, Table)>,
    pub array_tables: Vec<(String, Vec<Table>)>,
}

impl Document {
    pub fn table(&self, name: &str) -> Option<&Table> {
        self.tables.iter().find(|(n, _)| n == name).map(|(_, t)| t)
    }
    pub fn arrays(&self, name: &str) -> Vec<Table> {
        self.array_tables.iter()
            .filter(|(n, _)| n == name)
            .flat_map(|(_, v)| v.iter().cloned())
            .collect()
    }
    fn array_tables_mut(&mut self, name: &str) -> &mut Vec<Table> {
        if !self.array_tables.iter().any(|(n, _)| n == name) {
            self.array_tables.push((name.to_string(), Vec::new()));
        }
        &mut self.array_tables.iter_mut()
            .find(|(n, _)| n == name).unwrap().1
    }
    pub fn root(&self) -> &Table {
        static EMPTY: Table = Table { fields: Vec::new() };
        self.table("").unwrap_or(&EMPTY)
    }
}

fn strip_comment(s: &str) -> &str {
    let mut quote = false;
    let mut escape = false;
    for (i, b) in s.bytes().enumerate() {
        if quote {
            if escape { escape = false; }
            else if b == b'\\' { escape = true; }
            else if b == b'"' { quote = false; }
        } else if b == b'"' {
            quote = true;
        } else if b == b'#' {
            return &s[..i];
        }
    }
    s
}

fn parse_string(s: &str) -> Result<String, String> {
    let s = s.trim();
    if s.starts_with('"') && s.ends_with('"') && s.len() >= 2 {
        let inner = &s[1..s.len() - 1];
        let mut out = String::new();
        let mut chars = inner.chars();
        while let Some(c) = chars.next() {
            if c != '\\' {
                out.push(c);
                continue;
            }
            match chars.next() {
                Some('n') => out.push('\n'),
                Some('t') => out.push('\t'),
                Some('r') => out.push('\r'),
                Some('"') => out.push('"'),
                Some('\\') => out.push('\\'),
                Some('u') => {
                    let hex: String = chars.by_ref().take(4).collect();
                    let code = u32::from_str_radix(&hex, 16)
                        .map_err(|_| "bad \\u escape in TOML string".to_string())?;
                    out.push(char::from_u32(code).unwrap_or('\u{fffd}'));
                }
                _ => return Err("bad escape in TOML string".into()),
            }
        }
        return Ok(out);
    }
    if s.starts_with('\'') && s.ends_with('\'') && s.len() >= 2 {
        return Ok(s[1..s.len() - 1].to_string());
    }
    Err(format!("invalid TOML string: {}", s))
}

fn parse_value(s: &str) -> Result<Val, String> {
    let s = s.trim();
    if s.is_empty() { return Err("empty TOML value".into()); }
    if s.starts_with('"') || s.starts_with('\'') {
        return Ok(Val::Str(parse_string(s)?));
    }
    if s.starts_with('[') && s.ends_with(']') {
        let inner = s[1..s.len() - 1].trim();
        let mut items = Vec::new();
        if !inner.is_empty() {
            for part in split_top_level(inner, ',') {
                items.push(parse_string(part.trim())?);
            }
        }
        return Ok(Val::Array(items));
    }
    if s == "true" { return Ok(Val::Bool(true)); }
    if s == "false" { return Ok(Val::Bool(false)); }
    if let Ok(n) = s.parse::<i64>() { return Ok(Val::Int(n)); }
    Err(format!("unsupported TOML value: {}", s))
}

fn split_top_level(s: &str, sep: char) -> Vec<&str> {
    let mut out = Vec::new();
    let mut start = 0;
    let mut quote = false;
    for (i, c) in s.char_indices() {
        if c == '"' { quote = !quote; }
        if c == sep && !quote {
            out.push(&s[start..i]);
            start = i + 1;
        }
    }
    out.push(&s[start..]);
    out
}

fn parse_header(s: &str) -> Result<(String, bool), String> {
    let s = s.trim();
    if s.starts_with("[[") && s.ends_with("]]") {
        return Ok((s[2..s.len() - 2].trim().to_string(), true));
    }
    if s.starts_with('[') && s.ends_with(']') {
        return Ok((s[1..s.len() - 1].trim().to_string(), false));
    }
    Err(format!("invalid TOML header: {}", s))
}

pub fn parse(text: &str) -> Result<Document, String> {
    let mut doc = Document::default();
    doc.tables.push((String::new(), Table::default()));
    let mut current = String::new();
    let mut is_array = false;
    for (lineno, raw) in text.lines().enumerate() {
        let line = strip_comment(raw).trim();
        if line.is_empty() { continue; }
        if line.starts_with('[') {
            let (name, arr) = parse_header(line)
                .map_err(|e| format!("line {}: {}", lineno + 1, e))?;
            current = name;
            is_array = arr;
            if is_array {
                doc.array_tables_mut(&current).push(Table::default());
            } else if doc.table(&current).is_none() {
                doc.tables.push((current.clone(), Table::default()));
            }
            continue;
        }
        let (key, val) = line.split_once('=')
            .ok_or_else(|| format!("line {}: expected key = value", lineno + 1))?;
        let key = key.trim().to_string();
        if key.is_empty() { return Err(format!("line {}: empty key", lineno + 1)); }
        let v = parse_value(val)
            .map_err(|e| format!("line {}: {}", lineno + 1, e))?;
        if is_array {
            let entry = doc.array_tables_mut(&current)
                .last_mut().ok_or("internal TOML error")?;
            entry.fields.push((key, v));
        } else {
            let entry = doc.tables.iter_mut()
                .find(|(n, _)| n == &current)
                .map(|(_, t)| t)
                .ok_or("internal TOML error")?;
            entry.fields.push((key, v));
        }
    }
    Ok(doc)
}
