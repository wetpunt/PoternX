/* Minimal HTTP/1.1 GET client.  Plain HTTP uses std::net directly (works on
 * Windows, Linux and inside PoternX); HTTPS on the host delegates TLS to the
 * platform's `curl`, keeping both tools dependency-free and offline-buildable. */

use std::io::{Read, Write};
use std::net::TcpStream;
use std::time::Duration;

pub struct Response {
    pub status: u16,
    pub body: Vec<u8>,
}

impl Response {
    pub fn text(&self) -> String {
        String::from_utf8_lossy(&self.body).into_owned()
    }
    pub fn ok(&self) -> Result<(), String> {
        if (200..300).contains(&self.status) {
            Ok(())
        } else {
            let preview = self.text();
            let preview: String = preview.chars().take(240).collect();
            Err(format!("HTTP {}: {}", self.status, preview))
        }
    }
}

fn user_agent() -> String {
    format!("pxal/0.1 (PoternX App Installer; {})", std::env::consts::OS)
}

fn parse_http_url(url: &str) -> Result<(String, u16, String), String> {
    let rest = url.strip_prefix("http://")
        .ok_or_else(|| format!("not an HTTP URL: {}", url))?;
    let (authority, path) = match rest.find('/') {
        Some(i) => (&rest[..i], &rest[i..]),
        None => (rest, "/"),
    };
    let (host, port) = match authority.rfind(':') {
        Some(i) => (
            authority[..i].to_string(),
            authority[i + 1..].parse::<u16>()
                .map_err(|_| format!("bad port in {}", url))?,
        ),
        None => (authority.to_string(), 80),
    };
    if host.is_empty() { return Err(format!("empty host in {}", url)); }
    Ok((host, port, path.to_string()))
}

fn decode_chunked(body: &[u8]) -> Vec<u8> {
    let mut out = Vec::new();
    let mut pos = 0;
    while pos < body.len() {
        let end = match body[pos..].windows(2).position(|w| w == b"\r\n") {
            Some(i) => pos + i,
            None => break,
        };
        let line = String::from_utf8_lossy(&body[pos..end]).into_owned();
        let size = match line.split(';').next().unwrap_or("").trim().parse::<usize>() {
            Ok(n) => n,
            Err(_) => break,
        };
        pos = end + 2;
        if size == 0 { break; }
        if pos + size > body.len() { break; }
        out.extend_from_slice(&body[pos..pos + size]);
        pos += size;
        if body.get(pos..pos + 2) == Some(b"\r\n") { pos += 2; }
    }
    out
}

fn get_http(url: &str, token: Option<&str>, accept: &str) -> Result<Response, String> {
    let (host, port, path) = parse_http_url(url)?;
    let mut stream = TcpStream::connect((host.as_str(), port))
        .map_err(|e| format!("connect {}:{}: {}", host, port, e))?;
    stream.set_read_timeout(Some(Duration::from_secs(60))).ok();
    stream.set_write_timeout(Some(Duration::from_secs(20))).ok();
    let mut req = format!(
        "GET {} HTTP/1.1\r\nHost: {}\r\nUser-Agent: {}\r\nAccept: {}\r\nConnection: close\r\n",
        path, host, user_agent(), accept
    );
    if let Some(t) = token {
        if host == "api.github.com" || host.ends_with(".github.com") {
            req.push_str(&format!("Authorization: Bearer {}\r\n", t));
        }
    }
    req.push_str("\r\n");
    stream.write_all(req.as_bytes()).map_err(|e| format!("HTTP write: {}", e))?;
    let mut raw = Vec::new();
    stream.read_to_end(&mut raw).map_err(|e| format!("HTTP read: {}", e))?;
    let split = raw.windows(4).position(|w| w == b"\r\n\r\n")
        .ok_or("truncated HTTP response")?;
    let headers = String::from_utf8_lossy(&raw[..split]).to_lowercase();
    let status = headers.lines().next()
        .and_then(|l| l.split_whitespace().nth(1))
        .and_then(|s| s.parse::<u16>().ok())
        .ok_or("bad HTTP status line")?;
    let body = &raw[split + 4..];
    let body = if headers.contains("transfer-encoding: chunked") {
        decode_chunked(body)
    } else {
        let len = headers.lines()
            .find_map(|l| l.strip_prefix("content-length:"))
            .and_then(|s| s.trim().parse::<usize>().ok());
        match len {
            Some(n) => body[..body.len().min(n)].to_vec(),
            None => body.to_vec(),
        }
    };
    Ok(Response { status, body })
}

#[cfg(not(feature = "poternx"))]
fn get_https(url: &str, token: Option<&str>, accept: &str) -> Result<Response, String> {
    let exe = if cfg!(windows) { "curl.exe" } else { "curl" };
    let tmp = std::env::temp_dir().join(format!(
        "pxal_{}_{}.bin", std::process::id(),
        std::time::SystemTime::now()
            .duration_since(std::time::UNIX_EPOCH).unwrap_or_default().as_nanos()
    ));
    let mut cmd = std::process::Command::new(exe);
    cmd.arg("-sS").arg("-L").arg("--max-time").arg("90")
        .arg("-o").arg(&tmp)
        .arg("-w").arg("%{http_code}")
        .arg("-H").arg(format!("Accept: {}", accept))
        .arg("-H").arg(format!("User-Agent: {}", user_agent()));
    if let Some(t) = token {
        cmd.arg("-H").arg(format!("Authorization: Bearer {}", t));
    }
    cmd.arg(url);
    let out = cmd.output().map_err(|e| format!("cannot run {}: {}", exe, e))?;
    let status = String::from_utf8_lossy(&out.stdout).trim().parse::<u16>()
        .unwrap_or(0);
    let body = std::fs::read(&tmp).unwrap_or_default();
    let _ = std::fs::remove_file(&tmp);
    if status == 0 {
        return Err(format!("curl failed for {}: {}",
            url, String::from_utf8_lossy(&out.stderr).trim()));
    }
    Ok(Response { status, body })
}

#[cfg(feature = "poternx")]
fn raw_syscall(n: i64, a1: i64, a2: i64, a3: i64, a4: i64) -> i64 {
    let ret: i64;
    unsafe {
        core::arch::asm!(
            "syscall",
            inlateout("rax") n => ret,
            in("rdi") a1,
            in("rsi") a2,
            in("rdx") a3,
            in("r10") a4,
            lateout("rcx") _, lateout("r11") _,
            in("r8") 0i64,
            in("r9") 0i64,
            options(nostack)
        );
    }
    ret
}

#[cfg(feature = "poternx")]
fn get_http_raw(url: &str, token: Option<&str>, accept: &str) -> Result<Response, String> {
    let (host, port, path) = parse_http_url(url)?;
    let fd = raw_syscall(41, 2, 1, 0, 0); // socket(AF_INET, SOCK_STREAM)
    if fd < 0 { return Err(format!("HTTP socket: errno {}", -fd)); }

    let mut addr = [0u8; 16];
    addr[0] = 2; addr[1] = 0;
    addr[2] = (port >> 8) as u8; addr[3] = port as u8;
    let ip: [u8; 4] = if host == "10.0.2.2" { [10, 0, 2, 2] }
        else if host == "127.0.0.1" { [127, 0, 0, 1] }
        else { return Err(format!("unsupported host: {}", host)); };
    addr[4..8].copy_from_slice(&ip);

    let rc = raw_syscall(42, fd, addr.as_ptr() as i64, 16, 0); // connect
    if rc < 0 { raw_syscall(3, fd, 0, 0, 0); return Err(format!("HTTP connect {}:{} ({}): errno {}", host, port, path, -rc)); }

    let mut req = format!(
        "GET {} HTTP/1.1\r\nHost: {}\r\nUser-Agent: {}\r\nAccept: {}\r\nConnection: close\r\n",
        path, host, user_agent(), accept);
    if let Some(t) = token { if host == "api.github.com" || host.ends_with(".github.com") {
        req.push_str(&format!("Authorization: Bearer {}\r\n", t));
    } }
    req.push_str("\r\n");

    let written = raw_syscall(44, fd, req.as_ptr() as i64, req.len() as i64, 0);
    if written < 0 { raw_syscall(3, fd, 0, 0, 0); return Err(format!("HTTP write: errno {}", -written)); }

    let mut raw = Vec::new();
    let mut chunk = [0u8; 4096];
    loop {
        let n = raw_syscall(45, fd, chunk.as_mut_ptr() as i64, chunk.len() as i64, 0);
        if n < 0 { raw_syscall(3, fd, 0, 0, 0); return Err(format!("HTTP read: errno {}", -n)); }
        if n == 0 { break; }
        raw.extend_from_slice(&chunk[..n as usize]);
        if raw.len() > 16 * 1024 * 1024 { break; }
    }
    raw_syscall(3, fd, 0, 0, 0);

    let split = raw.windows(4).position(|w| w == b"\r\n\r\n")
        .ok_or("truncated HTTP response")?;
    let headers = raw[..split].to_ascii_lowercase();
    let status_line = headers.split(|c| *c == b'\r' || *c == b'\n')
        .find(|l| !l.is_empty()).unwrap_or(&[]);
    let status = status_line.split(|c| *c == b' ' || *c == b'\t')
        .filter(|s| !s.is_empty()).nth(1)
        .and_then(|s| std::str::from_utf8(s).ok())
        .and_then(|s| s.parse::<u16>().ok())
        .ok_or("bad HTTP status line")?;
    let mut body = raw[split + 4..].to_vec();
    let chunked = headers.windows(27).any(|w| w == b"transfer-encoding: chunked");
    if chunked { body = decode_chunked(&body); }
    Ok(Response { status, body })
}

#[cfg(feature = "poternx")]
fn get_https(_url: &str, _token: Option<&str>, _accept: &str) -> Result<Response, String> {
    Err("HTTPS is unavailable in the PoternX guest: use --api http://10.0.2.2:8765/github (pxal bridge)".into())
}

pub fn get(url: &str, token: Option<&str>, accept: &str) -> Result<Response, String> {
    if url.starts_with("https://") {
        get_https(url, token, accept)
    } else {
        #[cfg(feature = "poternx")]
        { return get_http_raw(url, token, accept); }
        #[cfg(not(feature = "poternx"))]
        { return get_http(url, token, accept); }
    }
}

pub fn get_json(url: &str, token: Option<&str>) -> Result<crate::json::Value, String> {
    let r = get(url, token, "application/vnd.github+json")?;
    r.ok()?;
    crate::json::parse(&r.text())
}

pub fn get_bytes(url: &str, token: Option<&str>) -> Result<Vec<u8>, String> {
    let r = get(url, token, "application/octet-stream")?;
    r.ok()?;
    Ok(r.body)
}

// Arbitrary HTTP request via curl (host tools only).  Used by PXAC to talk
// to the GitHub REST API without any external Rust crates.
pub fn request(
    method: &str,
    url: &str,
    token: Option<&str>,
    body: Option<(&[u8], &str)>,
) -> Result<Response, String> {
    let exe = if cfg!(windows) { "curl.exe" } else { "curl" };
    let tmp = std::env::temp_dir().join(format!(
        "pxac_{}_{}.bin", std::process::id(),
        std::time::SystemTime::now()
            .duration_since(std::time::UNIX_EPOCH).unwrap_or_default().as_nanos()
    ));
    let mut cmd = std::process::Command::new(exe);
    cmd.arg("-sS").arg("-L").arg("--max-time").arg("120")
        .arg("-X").arg(method)
        .arg("-o").arg(&tmp)
        .arg("-w").arg("%{http_code}")
        .arg("-H").arg(format!("Accept: application/vnd.github+json"))
        .arg("-H").arg(format!("User-Agent: {}", user_agent()))
        .arg("-H").arg("X-GitHub-Api-Version: 2022-11-28");
    if let Some(t) = token {
        cmd.arg("-H").arg(format!("Authorization: Bearer {}", t));
    }
    if let Some((data, ctype)) = body {
        let body_tmp = std::env::temp_dir().join(format!(
            "pxac_body_{}_{}.bin", std::process::id(),
            std::time::SystemTime::now()
                .duration_since(std::time::UNIX_EPOCH).unwrap_or_default().as_nanos()
        ));
        std::fs::write(&body_tmp, data)
            .map_err(|e| format!("cannot stage request body: {}", e))?;
        cmd.arg("-H").arg(format!("Content-Type: {}", ctype))
            .arg("--data-binary").arg(&body_tmp);
        let out = cmd.arg(url).output()
            .map_err(|e| format!("cannot run {}: {}", exe, e))?;
        let _ = std::fs::remove_file(&body_tmp);
        let status = String::from_utf8_lossy(&out.stdout).trim().parse::<u16>().unwrap_or(0);
        let body = std::fs::read(&tmp).unwrap_or_default();
        let _ = std::fs::remove_file(&tmp);
        if status == 0 {
            return Err(format!("curl {} {} failed: {}", method, url,
                String::from_utf8_lossy(&out.stderr).trim()));
        }
        return Ok(Response { status, body });
    }
    let out = cmd.arg(url).output().map_err(|e| format!("cannot run {}: {}", exe, e))?;
    let status = String::from_utf8_lossy(&out.stdout).trim().parse::<u16>().unwrap_or(0);
    let body = std::fs::read(&tmp).unwrap_or_default();
    let _ = std::fs::remove_file(&tmp);
    if status == 0 {
        return Err(format!("curl {} {} failed: {}", method, url,
            String::from_utf8_lossy(&out.stderr).trim()));
    }
    Ok(Response { status, body })
}
