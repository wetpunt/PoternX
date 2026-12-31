/* Small dependency-free JSON reader for GitHub REST API responses. */

#[derive(Debug, Clone, PartialEq)]
pub enum Value {
    Null,
    Bool(bool),
    Num(f64),
    Str(String),
    Arr(Vec<Value>),
    Obj(Vec<(String, Value)>),
}

impl Value {
    pub fn get(&self, key: &str) -> Option<&Value> {
        match self {
            Value::Obj(fields) => fields.iter().find(|(k, _)| k == key).map(|(_, v)| v),
            _ => None,
        }
    }
    pub fn as_str(&self) -> Option<&str> {
        match self {
            Value::Str(s) => Some(s),
            _ => None,
        }
    }
    pub fn as_u64(&self) -> Option<u64> {
        match self {
            Value::Num(n) if *n >= 0.0 => Some(*n as u64),
            _ => None,
        }
    }
    pub fn as_array(&self) -> Option<&[Value]> {
        match self {
            Value::Arr(v) => Some(v),
            _ => None,
        }
    }
}

struct Parser<'a> {
    b: &'a [u8],
    i: usize,
}

impl<'a> Parser<'a> {
    fn skip(&mut self) {
        while self.i < self.b.len() && self.b[self.i].is_ascii_whitespace() {
            self.i += 1;
        }
    }
    fn peek(&mut self) -> Option<u8> {
        self.skip();
        self.b.get(self.i).copied()
    }
    fn value(&mut self) -> Result<Value, String> {
        match self.peek().ok_or("unexpected end of JSON")? {
            b'{' => self.obj(),
            b'[' => self.arr(),
            b'"' => Ok(Value::Str(self.string()?)),
            b't' => self.lit("true", Value::Bool(true)),
            b'f' => self.lit("false", Value::Bool(false)),
            b'n' => self.lit("null", Value::Null),
            b'-' | b'0'..=b'9' => self.num(),
            c => Err(format!("unexpected JSON byte {:?}", c as char)),
        }
    }
    fn lit(&mut self, word: &str, val: Value) -> Result<Value, String> {
        if self.b[self.i..].starts_with(word.as_bytes()) {
            self.i += word.len();
            Ok(val)
        } else {
            Err(format!("invalid JSON literal {}", word))
        }
    }
    fn num(&mut self) -> Result<Value, String> {
        let start = self.i;
        while self.i < self.b.len()
            && (self.b[self.i].is_ascii_digit()
                || matches!(self.b[self.i], b'-' | b'+' | b'.' | b'e' | b'E'))
        {
            self.i += 1;
        }
        let s = std::str::from_utf8(&self.b[start..self.i])
            .map_err(|_| "invalid JSON number".to_string())?;
        s.parse::<f64>().map(Value::Num).map_err(|_| "invalid JSON number".to_string())
    }
    fn string(&mut self) -> Result<String, String> {
        if self.peek() != Some(b'"') {
            return Err("expected JSON string".into());
        }
        self.i += 1;
        let mut out = String::new();
        while self.i < self.b.len() {
            let c = self.b[self.i];
            self.i += 1;
            match c {
                b'"' => return Ok(out),
                b'\\' => {
                    let e = *self.b.get(self.i).ok_or("unterminated JSON escape")?;
                    self.i += 1;
                    match e {
                        b'"' => out.push('"'),
                        b'\\' => out.push('\\'),
                        b'/' => out.push('/'),
                        b'b' => out.push('\u{0008}'),
                        b'f' => out.push('\u{000c}'),
                        b'n' => out.push('\n'),
                        b'r' => out.push('\r'),
                        b't' => out.push('\t'),
                        b'u' => {
                            let hex = std::str::from_utf8(
                                self.b.get(self.i..self.i + 4)
                                    .ok_or("short JSON unicode escape")?,
                            ).map_err(|_| "bad JSON unicode escape".to_string())?;
                            let code = u32::from_str_radix(hex, 16)
                                .map_err(|_| "bad JSON unicode escape".to_string())?;
                            self.i += 4;
                            out.push(char::from_u32(code).unwrap_or('\u{fffd}'));
                        }
                        _ => return Err("invalid JSON escape".into()),
                    }
                }
                _ => {
                    // UTF-8 bytes pass through unchanged; decode at the end.
                    let start = self.i - 1;
                    while self.i < self.b.len()
                        && self.b[self.i] != b'"' && self.b[self.i] != b'\\'
                        && self.b[self.i] >= 0x80
                    {
                        self.i += 1;
                    }
                    let s = std::str::from_utf8(&self.b[start..self.i])
                        .map_err(|_| "invalid UTF-8 in JSON string".to_string())?;
                    out.push_str(s);
                }
            }
        }
        Err("unterminated JSON string".into())
    }
    fn arr(&mut self) -> Result<Value, String> {
        self.i += 1;
        let mut items = Vec::new();
        loop {
            if self.peek() == Some(b']') {
                self.i += 1;
                return Ok(Value::Arr(items));
            }
            items.push(self.value()?);
            match self.peek().ok_or("unterminated JSON array")? {
                b',' => self.i += 1,
                b']' => { self.i += 1; return Ok(Value::Arr(items)); }
                _ => return Err("expected comma or ] in JSON array".into()),
            }
        }
    }
    fn obj(&mut self) -> Result<Value, String> {
        self.i += 1;
        let mut fields = Vec::new();
        loop {
            if self.peek() == Some(b'}') {
                self.i += 1;
                return Ok(Value::Obj(fields));
            }
            let key = self.string()?;
            if self.peek() != Some(b':') {
                return Err("expected : in JSON object".into());
            }
            self.i += 1;
            let val = self.value()?;
            fields.push((key, val));
            match self.peek().ok_or("unterminated JSON object")? {
                b',' => self.i += 1,
                b'}' => { self.i += 1; return Ok(Value::Obj(fields)); }
                _ => return Err("expected comma or } in JSON object".into()),
            }
        }
    }
}

pub fn parse(s: &str) -> Result<Value, String> {
    let mut p = Parser { b: s.as_bytes(), i: 0 };
    // Skip a UTF-8 BOM if present.
    if p.b.starts_with(&[0xEF, 0xBB, 0xBF]) {
        p.i = 3;
    }
    let v = p.value()?;
    Ok(v)
}

pub fn decode_base64(s: &str) -> Result<Vec<u8>, String> {
    const T: &[u8; 64] = b"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    let clean: Vec<u8> = s.bytes().filter(|b| !b.is_ascii_whitespace()).collect();
    if clean.len() % 4 != 0 {
        return Err("invalid base64 length".into());
    }
    let mut out = Vec::with_capacity(clean.len() / 4 * 3);
    for c in clean.chunks_exact(4) {
        let mut v = [0u8; 4];
        for i in 0..4 {
            let idx = if c[i] == b'=' {
                0
            } else {
                T.iter().position(|&x| x == c[i])
                    .ok_or("invalid base64 character".to_string())?
            };
            v[i] = idx as u8;
        }
        out.push((v[0] << 2) | (v[1] >> 4));
        if c[2] != b'=' { out.push((v[1] << 4) | (v[2] >> 2)); }
        if c[3] != b'=' { out.push((v[2] << 6) | v[3]); }
    }
    Ok(out)
}

pub fn encode_base64(data: &[u8]) -> String {
    const T: &[u8; 64] = b"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    let mut out = String::with_capacity((data.len() + 2) / 3 * 4);
    for c in data.chunks(3) {
        let b0 = c[0];
        let b1 = *c.get(1).unwrap_or(&0);
        let b2 = *c.get(2).unwrap_or(&0);
        out.push(T[(b0 >> 2) as usize] as char);
        out.push(T[(((b0 & 3) << 4) | (b1 >> 4)) as usize] as char);
        if c.len() > 1 {
            out.push(T[(((b1 & 15) << 2) | (b2 >> 6)) as usize] as char);
        } else { out.push('='); }
        if c.len() > 2 {
            out.push(T[(b2 & 63) as usize] as char);
        } else { out.push('='); }
    }
    out
}

/// Escape a string for use inside a JSON string literal.
pub fn escape(s: &str) -> String {
    let mut out = String::with_capacity(s.len());
    for c in s.chars() {
        match c {
            '"' => out.push_str("\\\""),
            '\\' => out.push_str("\\\\"),
            '\n' => out.push_str("\\n"),
            '\r' => out.push_str("\\r"),
            '\t' => out.push_str("\\t"),
            c if (c as u32) < 0x20 => out.push_str(&format!("\\u{:04x}", c as u32)),
            c => out.push(c),
        }
    }
    out
}
