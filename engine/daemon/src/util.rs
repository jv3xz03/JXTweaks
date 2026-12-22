// util.rs
//
// By Jv3xz0

use std::ffi::CStr;
use std::fmt::Write as _;
use std::fs::{self, File, OpenOptions, Permissions};
use std::io::{Read, Write};
use std::os::unix::ffi::OsStrExt;
use std::os::unix::fs::{MetadataExt, OpenOptionsExt, PermissionsExt};
use std::os::unix::io::AsRawFd;
use std::os::unix::process::CommandExt;
use std::path::Path;
use std::process::{Command, Stdio};
use std::sync::{Mutex, OnceLock};

macro_rules! logSuccess {
  ($($a:tt)*) => { crate::util::logWrite('S', format!($($a)*)) };
}
macro_rules! logError {
  ($($a:tt)*) => { crate::util::logWrite('E', format!($($a)*)) };
}

static rootDir: OnceLock<String> = OnceLock::new();

pub fn fsSetRoot(r: &str) {
  let _ = rootDir.set(r.to_string());
}

pub fn fsGetRoot() -> &'static str {
  rootDir.get().map(String::as_str).unwrap_or("")
}

pub fn fsReal(p: &str) -> String {
  format!("{}{}", fsGetRoot(), p)
}

pub fn clip(s: &str, max: usize) -> &str {
  if s.len() <= max {
    return s;
  }
  let mut n = max;
  while !s.is_char_boundary(n) {
    n -= 1;
  }
  &s[..n]
}

fn isSpace(c: char) -> bool {
  matches!(c, ' ' | '\t' | '\n' | '\r' | '\x0b' | '\x0c')
}

pub fn trimEnd(s: &str) -> &str {
  s.trim_end_matches(isSpace)
}

// Reads at most n - 1 bytes and stops at the first NUL, like the C buffers did.
pub fn readReal(rp: &str, n: usize) -> Option<String> {
  let mut f = File::open(rp).ok()?;
  let mut buf = Vec::new();
  let mut tmp = [0u8; 4096];
  let max = n.saturating_sub(1);
  while buf.len() < max {
    let want = tmp.len().min(max - buf.len());
    match f.read(&mut tmp[..want]) {
      Ok(0) => break,
      Ok(k) => buf.extend_from_slice(&tmp[..k]),
      Err(e) if e.kind() == std::io::ErrorKind::Interrupted => continue,
      Err(_) if buf.is_empty() => return None,
      Err(_) => break,
    }
  }
  if let Some(z) = buf.iter().position(|&b| b == 0) {
    buf.truncate(z);
  }
  Some(String::from_utf8_lossy(&buf).into_owned())
}

pub fn fsReadRaw(p: &str, n: usize) -> Option<String> {
  readReal(&fsReal(p), n)
}

// None when unreadable or empty.
pub fn fsRead(p: &str, n: usize) -> Option<String> {
  let s = fsReadRaw(p, n)?;
  let t = trimEnd(&s);
  if t.is_empty() {
    None
  } else {
    Some(t.to_string())
  }
}

pub fn fsReadNum(p: &str) -> Option<f64> {
  let b = fsReadRaw(p, 64)?;
  let (v, used) = strtod(&b);
  (used > 0).then_some(v)
}

pub fn strtod(s: &str) -> (f64, usize) {
  let b = s.as_bytes();
  let mut i = 0;
  while i < b.len() && isSpace(b[i] as char) {
    i += 1;
  }
  let start = i;
  if i < b.len() && (b[i] == b'+' || b[i] == b'-') {
    i += 1;
  }
  let mut digits = 0;
  while i < b.len() && b[i].is_ascii_digit() {
    i += 1;
    digits += 1;
  }
  if i < b.len() && b[i] == b'.' {
    i += 1;
    while i < b.len() && b[i].is_ascii_digit() {
      i += 1;
      digits += 1;
    }
  }
  if digits == 0 {
    return (0.0, 0);
  }
  if i < b.len() && (b[i] | 32) == b'e' {
    let mut k = i + 1;
    if k < b.len() && (b[k] == b'+' || b[k] == b'-') {
      k += 1;
    }
    if k < b.len() && b[k].is_ascii_digit() {
      while k < b.len() && b[k].is_ascii_digit() {
        k += 1;
      }
      i = k;
    }
  }
  (s[start..i].parse().unwrap_or(0.0), i)
}

pub fn strtoll(s: &str) -> (i64, usize) {
  let b = s.as_bytes();
  let mut i = 0;
  while i < b.len() && isSpace(b[i] as char) {
    i += 1;
  }
  let neg = i < b.len() && b[i] == b'-';
  if i < b.len() && (b[i] == b'+' || b[i] == b'-') {
    i += 1;
  }
  let first = i;
  let mut v: i64 = 0;
  while i < b.len() && b[i].is_ascii_digit() {
    v = v.saturating_mul(10).saturating_add((b[i] - b'0') as i64);
    i += 1;
  }
  if i == first {
    return (0, 0);
  }
  (if neg { -v } else { v }, i)
}

pub fn atoi(s: &str) -> i64 {
  strtoll(s).0
}

pub fn atof(s: &str) -> f64 {
  strtod(s).0
}

fn openWritable(rp: &str, trunc: bool) -> std::io::Result<File> {
  let open = || OpenOptions::new().write(true).truncate(trunc).open(rp);
  let err = match open() {
    Ok(f) => return Ok(f),
    Err(e) => e,
  };
  if err.kind() != std::io::ErrorKind::PermissionDenied {
    return Err(err);
  }
  match fs::metadata(rp) {
    Ok(m) if m.mode() & 0o200 == 0 => {
      fs::set_permissions(rp, Permissions::from_mode((m.mode() & 0o7777) | 0o200))?;
      open()
    }
    _ => Err(err),
  }
}

pub fn osCode(e: &std::io::Error) -> i32 {
  e.raw_os_error().unwrap_or(libc::EIO)
}

pub fn errText(code: i32) -> String {
  unsafe { CStr::from_ptr(libc::strerror(code)).to_string_lossy().into_owned() }
}

// A probe must not keep the write bit that openWritable adds.
pub fn fsCanWrite(p: &str) -> Result<(), i32> {
  let mode = fsMode(p);
  let res = openWritable(&fsReal(p), false).map(drop).map_err(|e| osCode(&e));
  if fsMode(p) != mode {
    fsChmod(p, mode);
  }
  res
}

pub fn fsWrite(p: &str, v: &str) -> Result<(), i32> {
  let mut f = openWritable(&fsReal(p), true).map_err(|e| osCode(&e))?;
  match f.write(v.as_bytes()) {
    Ok(n) if n == v.len() => Ok(()),
    Ok(_) => Err(libc::EIO),
    Err(e) => Err(osCode(&e)),
  }
}

pub fn fsExists(p: &str) -> bool {
  Path::new(&fsReal(p)).exists()
}

pub fn fsMode(p: &str) -> i32 {
  fs::metadata(fsReal(p)).map(|m| (m.mode() & 0o7777) as i32).unwrap_or(-1)
}

pub fn fsChmod(p: &str, mode: i32) {
  if mode >= 0 {
    let _ = fs::set_permissions(fsReal(p), Permissions::from_mode(mode as u32));
  }
}

pub fn fsList(dir: &str, max: usize) -> Vec<String> {
  let mut names = Vec::new();
  if let Ok(rd) = fs::read_dir(fsReal(dir)) {
    for e in rd.flatten() {
      if names.len() >= max {
        break;
      }
      let n = e.file_name();
      if n.as_bytes().first() == Some(&b'.') {
        continue;
      }
      names.push(clip(&n.to_string_lossy(), 63).to_string());
    }
  }
  names.sort();
  names
}

pub fn fsFindFirst(paths: &[&str]) -> Option<String> {
  paths.iter().find(|p| fsExists(p)).map(|p| p.to_string())
}

pub fn fsFindTagged(dir: &str, tags: &[&str], skip: &[&str]) -> Option<String> {
  fsList(dir, 256)
    .into_iter()
    .filter(|n| !skip.iter().any(|k| hasText(n, k)) && tags.iter().any(|k| hasText(n, k)))
    .map(|n| format!("{}/{}", dir, n))
    .find(|p| fsExists(p))
}

pub fn fsStatUid(p: &str) -> i64 {
  fs::metadata(fsReal(p)).map(|m| m.uid() as i64).unwrap_or(-1)
}

pub fn fsWriteAtomic(rp: &str, data: &str, sync: bool) -> bool {
  let tmp = format!("{}.tmp", rp);
  let Ok(mut f) = OpenOptions::new().write(true).create(true).truncate(true).mode(0o600).open(&tmp) else {
    return false;
  };
  if f.write_all(data.as_bytes()).is_err() {
    let _ = fs::remove_file(&tmp);
    return false;
  }
  if sync {
    let _ = f.sync_all();
  }
  drop(f);
  fs::rename(&tmp, rp).is_ok()
}

pub fn nowMs() -> i64 {
  let mut ts: libc::timespec = unsafe { std::mem::zeroed() };
  unsafe { libc::clock_gettime(libc::CLOCK_MONOTONIC, &mut ts) };
  ts.tv_sec as i64 * 1000 + ts.tv_nsec as i64 / 1_000_000
}

pub fn wallSec() -> i64 {
  std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map(|d| d.as_secs() as i64).unwrap_or(0)
}

pub fn sleepMs(ms: u64) {
  std::thread::sleep(std::time::Duration::from_millis(ms));
}

pub fn parseNums(s: &str, max: usize) -> Vec<f64> {
  let b = s.as_bytes();
  let mut out = Vec::new();
  let mut i = 0;
  while out.len() < max {
    while i < b.len() && !b[i].is_ascii_digit() && b[i] != b'-' {
      i += 1;
    }
    if i >= b.len() {
      break;
    }
    let (v, used) = strtod(&s[i..]);
    if used == 0 {
      break;
    }
    out.push(v);
    i += used;
  }
  out
}

pub fn findCi(hay: &str, needle: &str) -> Option<usize> {
  hay.to_ascii_lowercase().find(&needle.to_ascii_lowercase())
}

pub fn hasText(hay: &str, needle: &str) -> bool {
  findCi(hay, needle).is_some()
}

struct LogState {
  path: String,
  max: u64,
  lastKey: String,
}

static logState: Mutex<LogState> = Mutex::new(LogState { path: String::new(), max: 131072, lastKey: String::new() });

pub fn logOpen(rp: &str, maxBytes: u64) {
  if let Ok(mut l) = logState.lock() {
    l.path = rp.to_string();
    if maxBytes > 4096 {
      l.max = maxBytes;
    }
    l.lastKey.clear();
  }
}

fn logTrim(path: &str) {
  let Ok(buf) = fs::read(path) else { return };
  let half = buf.len() / 2;
  if let Some(cut) = buf[half..].iter().position(|&b| b == b'\n') {
    let tmp = format!("{}.tmp", path);
    if fs::write(&tmp, &buf[half + cut + 1..]).is_ok() {
      let _ = fs::rename(&tmp, path);
    }
  }
}

pub fn logWrite(level: char, msg: String) {
  let msg = clip(&msg, 299).replace(['\t', '\n', '\r'], " ");
  let Ok(mut l) = logState.lock() else { return };
  if l.path.is_empty() {
    return;
  }
  let key = format!("{}{}", level, msg);
  if key == l.lastKey {
    return;
  }
  l.lastKey = key;
  let Ok(mut f) = OpenOptions::new().append(true).create(true).mode(0o600).open(&l.path) else { return };
  let _ = f.write_all(format!("{}\t{}\t{}\n", wallSec(), level, msg).as_bytes());
  drop(f);
  if fs::metadata(&l.path).map(|m| m.len() > l.max).unwrap_or(false) {
    logTrim(&l.path);
  }
}

pub fn logTail(rp: &str, lines: i64, max: usize) -> String {
  let Ok(buf) = fs::read(rp) else { return String::new() };
  let mut p = buf.len();
  if p > 0 && buf[p - 1] == b'\n' {
    p -= 1;
  }
  let mut found = 0;
  while p > 0 {
    if buf[p - 1] == b'\n' {
      found += 1;
      if found >= lines {
        break;
      }
    }
    p -= 1;
  }
  clip(&String::from_utf8_lossy(&buf[p..]), max - 1).to_string()
}

pub struct Json {
  pub out: String,
  first: Vec<bool>,
}

impl Json {
  pub fn new() -> Json {
    Json { out: String::new(), first: vec![true] }
  }

  fn pre(&mut self, key: Option<&str>) {
    if let Some(f) = self.first.last_mut() {
      if *f {
        *f = false;
      } else {
        self.out.push(',');
      }
    }
    if let Some(k) = key {
      let _ = write!(self.out, "\"{}\":", k);
    }
  }

  fn open(&mut self, key: Option<&str>, c: char) {
    self.pre(key);
    self.out.push(c);
    self.first.push(true);
  }

  fn close(&mut self, c: char) {
    self.first.pop();
    self.out.push(c);
  }

  pub fn openObj(&mut self, key: Option<&str>) {
    self.open(key, '{');
  }

  pub fn closeObj(&mut self) {
    self.close('}');
  }

  pub fn openArr(&mut self, key: Option<&str>) {
    self.open(key, '[');
  }

  pub fn closeArr(&mut self) {
    self.close(']');
  }

  pub fn str(&mut self, key: &str, v: &str) {
    self.pre(Some(key));
    self.out.push('"');
    for c in v.chars() {
      if c == '"' || c == '\\' {
        self.out.push('\\');
        self.out.push(c);
      } else if (c as u32) < 0x20 {
        let _ = write!(self.out, "\\u{:04x}", c as u32);
      } else {
        self.out.push(c);
      }
    }
    self.out.push('"');
  }

  pub fn int(&mut self, key: &str, v: i64) {
    self.pre(Some(key));
    let _ = write!(self.out, "{}", v);
  }

  pub fn item(&mut self, v: i64) {
    self.pre(None);
    let _ = write!(self.out, "{}", v);
  }

  pub fn num(&mut self, key: &str, v: f64, dec: usize) {
    self.pre(Some(key));
    if v.is_finite() {
      let _ = write!(self.out, "{:.*}", dec, v);
    } else {
      self.out.push_str("null");
    }
  }

  pub fn bool(&mut self, key: &str, v: bool) {
    self.pre(Some(key));
    self.out.push_str(if v { "true" } else { "false" });
  }
}

fn resolve(name: &str) -> String {
  if !name.contains('/') {
    for d in ["/system/bin/", "/system/xbin/", "/vendor/bin/"] {
      let p = format!("{}{}", d, name);
      if fs::metadata(&p).map(|m| m.mode() & 0o111 != 0).unwrap_or(false) {
        return p;
      }
    }
  }
  name.to_string()
}

fn runCmd(argv: &[&str], timeoutMs: i64, cap: usize, low: bool) -> (i32, String) {
  let deadline = nowMs() + timeoutMs;
  let mut cmd = Command::new(resolve(argv[0]));
  cmd.arg0(argv[0]).args(&argv[1..]).stdin(Stdio::null()).stdout(Stdio::piped()).stderr(Stdio::null());
  if low {
    unsafe {
      cmd.pre_exec(|| {
        libc::setpriority(libc::PRIO_PROCESS as _, 0, 10);
        libc::syscall(libc::SYS_ioprio_set, 1 as libc::c_long, 0 as libc::c_long, ((2 << 13) | 7) as libc::c_long);
        Ok(())
      });
    }
  }
  let Ok(mut child) = cmd.spawn() else { return (-1, String::new()) };
  let mut out = Vec::new();
  let mut timedOut = false;
  if let Some(mut pipe) = child.stdout.take() {
    let mut tmp = [0u8; 1024];
    loop {
      let left = deadline - nowMs();
      if left <= 0 {
        timedOut = true;
        break;
      }
      let mut p = libc::pollfd { fd: pipe.as_raw_fd(), events: libc::POLLIN, revents: 0 };
      let r = unsafe { libc::poll(&mut p, 1, left as libc::c_int) };
      if r < 0 {
        if std::io::Error::last_os_error().kind() == std::io::ErrorKind::Interrupted {
          continue;
        }
        break;
      }
      if r == 0 {
        timedOut = true;
        break;
      }
      match pipe.read(&mut tmp) {
        Ok(0) | Err(_) => break,
        Ok(k) => {
          let room = cap.saturating_sub(1).saturating_sub(out.len());
          out.extend_from_slice(&tmp[..k.min(room)]);
        }
      }
    }
  }
  if timedOut {
    let _ = child.kill();
  }
  let status = child.wait();
  let text = String::from_utf8_lossy(&out).into_owned();
  if timedOut {
    return (-1, text);
  }
  (status.ok().and_then(|s| s.code()).unwrap_or(-1), text)
}

pub fn shRun(argv: &[&str], timeoutMs: i64, cap: usize) -> (i32, String) {
  runCmd(argv, timeoutMs, cap, false)
}

pub fn shRunLow(argv: &[&str], timeoutMs: i64, cap: usize) -> (i32, String) {
  runCmd(argv, timeoutMs, cap, true)
}

pub fn cpusetDir() -> &'static str {
  let roots = ["/dev/cpuset", "/sys/fs/cgroup/cpuset", "/sys/fs/cgroup"];
  roots.into_iter().find(|r| fsExists(&format!("{}/background", r))).unwrap_or(roots[0])
}

#[cfg(target_os = "android")]
extern "C" {
  fn __system_property_get(name: *const libc::c_char, value: *mut libc::c_char) -> libc::c_int;
}

#[cfg(target_os = "android")]
fn sysProp(key: &str) -> Option<String> {
  let k = std::ffi::CString::new(key).ok()?;
  let mut v = [0u8; 92];
  let n = unsafe { __system_property_get(k.as_ptr(), v.as_mut_ptr() as *mut libc::c_char) };
  (n > 0).then(|| String::from_utf8_lossy(&v[..(n as usize).min(91)]).into_owned())
}

#[cfg(not(target_os = "android"))]
fn sysProp(_key: &str) -> Option<String> {
  None
}

pub fn propGet(key: &str, n: usize) -> Option<String> {
  if !fsGetRoot().is_empty() {
    return fsRead(&format!("/props/{}", key), n);
  }
  if let Some(v) = sysProp(key) {
    return Some(clip(&v, n - 1).to_string());
  }
  let (rc, out) = shRun(&["getprop", key], 2000, n);
  let t = trimEnd(&out);
  (rc == 0 && !t.is_empty()).then(|| t.to_string())
}

#[cfg(test)]
mod tests {
  use super::*;

  #[test]
  fn numberParsing() {
    assert_eq!(strtod(" 12.5abc"), (12.5, 5));
    assert_eq!(strtod("max").1, 0);
    assert_eq!(atoi("-7 x"), -7);
    assert_eq!(parseNums("300 600\n900", 8), vec![300.0, 600.0, 900.0]);
  }

  #[test]
  fn probeKeepsMode() {
    let path = std::env::temp_dir().join(format!("jxProbe{}", std::process::id()));
    let p = path.to_str().unwrap();
    fs::write(p, "1").unwrap();
    fs::set_permissions(p, Permissions::from_mode(0o444)).unwrap();
    assert!(fsCanWrite(p).is_ok());
    assert_eq!(fsMode(p), 0o444);
    let _ = fs::remove_file(p);
  }

  #[test]
  fn jsonShape() {
    let mut j = Json::new();
    j.openObj(None);
    j.int("a", 1);
    j.openArr(Some("b"));
    j.item(2);
    j.item(3);
    j.closeArr();
    j.num("c", f64::NAN, 1);
    j.str("d", "q\"\n");
    j.closeObj();
    assert_eq!(j.out, "{\"a\":1,\"b\":[2,3],\"c\":null,\"d\":\"q\\\"\\u000a\"}");
  }
}
