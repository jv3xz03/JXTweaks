// engine.rs
//
// By Jv3xz0

use std::ffi::CString;

use crate::analysis::{gCount, gThermal, groupNames};
use crate::util::*;

const maxEntries: usize = 256;
const valLen: usize = 48;

#[derive(Clone)]
pub struct Wr {
  pub path: String,
  pub val: String,
  pub restore: String,
}

pub struct Entry {
  pub path: String,
  pub orig: String,
  pub applied: String,
  pub group: usize,
  pub active: bool,
  pub blind: bool,
  mode: i32,
  cReal: CString,
  cSvc: CString,
}

impl Entry {
  fn new(group: usize, path: &str, orig: &str, applied: &str, blind: bool, mode: i32) -> Entry {
    Entry {
      path: path.to_string(),
      orig: orig.to_string(),
      applied: applied.to_string(),
      group,
      active: true,
      blind,
      mode,
      cReal: CString::new(fsReal(path)).unwrap_or_default(),
      cSvc: CString::new(path.strip_prefix("svc:").unwrap_or("")).unwrap_or_default(),
    }
  }

  pub fn watchable(&self) -> Option<&CString> {
    (self.active && !self.blind && self.mode >= 0).then_some(&self.cReal)
  }
}

#[derive(Default)]
pub struct Engine {
  pub e: Vec<Entry>,
  pub dnd: bool,
  dndOrig: i64,
  pub game: String,
  bootId: String,
  file: String,
  synced: Option<bool>,
}

fn isService(path: &str) -> bool {
  path.starts_with("svc:")
}

fn isThermal(path: &str) -> bool {
  path.starts_with("thermal:")
}

fn thermalStatus() -> Option<String> {
  let (rc, dump) = shRun(&["dumpsys", "thermalservice"], 3000, 65536);
  if rc != 0 {
    return None;
  }
  let (_, held) = dump.split_once("IsStatusOverride: ")?;
  if held.starts_with("false") {
    return Some("reset".to_string());
  }
  let (_, status) = dump.split_once("Thermal Status: ")?;
  Some(atoi(status).to_string())
}

fn serviceState(name: &str) -> Option<String> {
  propGet(&format!("init.svc.{}", name), valLen)
}

fn valWrite(path: &str, val: &str) -> Result<(), i32> {
  if isThermal(path) {
    let rc = if val == "reset" {
      shRun(&["cmd", "thermalservice", "reset"], 3000, 1).0
    } else {
      shRun(&["cmd", "thermalservice", "override-status", val], 3000, 1).0
    };
    return if rc == 0 { Ok(()) } else { Err(libc::EIO) };
  }
  let Some(name) = path.strip_prefix("svc:") else { return fsWrite(path, val) };
  if shRun(&[if val == "running" { "start" } else { "stop" }, name], 3000, 1).0 != 0 {
    return Err(libc::EIO);
  }
  for _ in 0..20 {
    if serviceState(name).as_deref() == Some(val) {
      break;
    }
    sleepMs(50);
  }
  Ok(())
}

pub fn engReadVal(path: &str) -> Option<String> {
  if let Some(name) = path.strip_prefix("svc:") {
    return serviceState(name);
  }
  if isThermal(path) {
    return thermalStatus();
  }
  let mut out = fsRead(path, valLen)?;
  if path.ends_with("/queue/scheduler") || path.ends_with("/power_policy") {
    let inner = out.split_once('[').and_then(|(_, r)| r.split_once(']')).map(|(v, _)| v.to_string());
    match inner {
      Some(v) => out = v,
      None if out.contains(' ') => return None,
      None => {}
    }
  }
  (!out.contains(['\t', '\n'])).then_some(out)
}

pub fn valEq(a: &str, b: &str) -> bool {
  let (x, na) = strtod(a);
  let (y, nb) = strtod(b);
  if na > 0 && nb > 0 && na == a.len() && nb == b.len() {
    return (x - y).abs() < 1e-6;
  }
  a == b
}

fn uclampEq(path: &str, applied: &str, cur: &str) -> bool {
  path.ends_with("uclamp.min") && cur == "max" && atof(applied) >= 99.99
}

fn clampedFloor(en: &Entry, cur: &str) -> bool {
  let Some(base) = en.path.strip_suffix("min_freq") else { return false };
  if atof(cur) >= atof(&en.applied) {
    return false;
  }
  engReadVal(&format!("{}max_freq", base)).map(|top| valEq(cur, &top)).unwrap_or(false)
}

fn holds(en: &Entry, cur: &str) -> bool {
  valEq(cur, &en.applied) || clampedFloor(en, cur) || uclampEq(&en.path, &en.applied, cur)
}

fn settled(en: &Entry) -> (bool, String) {
  let mut last = String::new();
  for i in 0..5 {
    if let Some(cur) = engReadVal(&en.path) {
      if holds(en, &cur) {
        return (true, cur);
      }
      last = cur;
    }
    if i < 4 {
      sleepMs(20);
    }
  }
  (false, last)
}

fn lockNode(en: &Entry) {
  if en.mode >= 0 {
    fsChmod(&en.path, en.mode & !0o222);
  }
}

// Ok(1) restored, Ok(0) left alone, Err on failure.
fn restoreValue(en: &Entry) -> Result<i32, ()> {
  let write = || {
    valWrite(&en.path, &en.orig).map_err(|c| {
      logError!("restore failed {}: {}", en.path, errText(c));
    })
  };
  if en.blind {
    return write().map(|_| 1);
  }
  let Some(cur) = engReadVal(&en.path) else {
    logError!("restore failed {}: value unreadable", en.path);
    return Err(());
  };
  if valEq(&cur, &en.orig) {
    return Ok(0);
  }
  if !valEq(&cur, &en.applied) && !clampedFloor(en, &cur) {
    logSuccess!("restore skipped {}: changed externally to {}", en.path, cur);
    return Ok(0);
  }
  write()?;
  // vendor nodes may update their readback asynchronously
  for i in 0..10 {
    if engReadVal(&en.path).map(|c| valEq(&c, &en.orig)).unwrap_or(false) {
      return Ok(1);
    }
    if i < 9 {
      sleepMs(50);
    }
  }
  Err(())
}

fn restoreEntry(en: &Entry) -> Result<i32, ()> {
  let rc = restoreValue(en);
  fsChmod(&en.path, en.mode);
  rc
}

fn releaseWrite(path: &str, list: &str) -> Result<String, i32> {
  let mut err = libc::EINVAL;
  for tok in list.split('|').filter(|t| !t.is_empty()) {
    match valWrite(path, tok) {
      Ok(()) => return Ok(tok.to_string()),
      Err(c) => err = c,
    }
  }
  Err(err)
}

fn zenMode() -> i64 {
  let (rc, o) = shRun(&["settings", "get", "global", "zen_mode"], 2500, 32);
  if rc == 0 && o.starts_with(|c: char| c.is_ascii_digit()) { atoi(&o) } else { -1 }
}

impl Engine {
  pub fn new(file: &str, bootId: &str) -> Engine {
    // Capacity is fixed so the crash handler never sees a moving buffer.
    Engine { e: Vec::with_capacity(maxEntries), file: file.to_string(), bootId: bootId.to_string(), ..Engine::default() }
  }

  fn save(&mut self) {
    if self.activeCount() == 0 && !self.dnd {
      let _ = std::fs::remove_file(&self.file);
      self.synced = None;
      return;
    }
    let mut buf = format!("H\t{}\t{}\n", self.bootId, self.game);
    for x in self.e.iter().filter(|x| x.active) {
      buf += &format!("E\t{}\t{}\t{}\t{}\t{}\t{}\n", x.group, x.path, x.orig, x.applied, x.blind as i32, x.mode);
    }
    if self.dnd {
      buf += &format!("D\t{}\n", self.dndOrig);
    }
    if fsWriteAtomic(&self.file, &buf, self.synced != Some(self.dnd)) {
      self.synced = Some(self.dnd);
    } else {
      logError!("journal write failed: crash recovery degraded");
    }
  }

  fn rollback(&mut self, start: usize) {
    for x in &self.e[start..] {
      let _ = restoreEntry(x);
    }
    self.e.truncate(start);
    self.save();
  }

  pub fn applyGroup(&mut self, group: usize, w: &[Wr]) -> Result<usize, String> {
    let start = self.e.len();
    for x in w {
      if let Some(o) = self.e.iter().find(|o| o.active && o.path == x.path && (x.restore.is_empty() || o.applied == x.val)) {
        return Err(format!("{} already owned by {}", x.path, groupNames[o.group]));
      }
    }
    if self.e.len() + w.len() > maxEntries {
      return Err("journal full".to_string());
    }
    for x in w {
      let mut orig = engReadVal(&x.path).filter(|v| !v.is_empty());
      let mut blind = false;
      if !x.restore.is_empty() && !isService(&x.path) {
        let garbled = match &orig {
          None => true,
          Some(o) => {
            let (_, n) = strtoll(o);
            x.path.ends_with("_protect_stop") || (!x.path.ends_with("/power_policy") && (n == 0 || n != o.len()))
          }
        };
        if garbled {
          if fsExists(&x.path) {
            orig = Some(x.restore.clone());
            blind = true;
          } else {
            orig = None;
          }
        }
      }
      let Some(mut orig) = orig else {
        self.rollback(start);
        return Err(format!("cannot read original value of {}", x.path));
      };
      if !blind && valEq(&orig, &x.val) && !(group == gThermal && x.path.contains("/cooling_device")) {
        continue;
      }
      let mode = if isService(&x.path) || isThermal(&x.path) { -1 } else { fsMode(&x.path) };
      if blind {
        let released = releaseWrite(&x.path, &orig);
        fsChmod(&x.path, mode);
        match released {
          Ok(v) => orig = v,
          Err(c) => {
            self.rollback(start);
            return Err(format!("{} rejects release value {} ({}), left untouched", x.path, orig, errText(c)));
          }
        }
      }
      self.e.push(Entry::new(group, &x.path, &orig, &x.val, blind, mode));
    }
    let added = self.e.len() - start;
    if added == 0 {
      return Ok(0);
    }
    self.save();
    for k in start..self.e.len() {
      if let Err(c) = valWrite(&self.e[k].path, &self.e[k].applied) {
        let msg = format!("write {} failed: {}", self.e[k].path, errText(c));
        self.rollback(start);
        return Err(msg);
      }
      if !self.e[k].blind {
        let (ok, cur) = settled(&self.e[k]);
        if !ok {
          let msg = format!("{} rejected value {} (read {})", self.e[k].path, self.e[k].applied, cur);
          if !cur.is_empty() {
            self.e[k].applied = cur;
          }
          self.rollback(start);
          return Err(msg);
        }
      }
      lockNode(&self.e[k]);
    }
    Ok(added)
  }

  pub fn revertGroup(&mut self, group: usize) {
    for x in self.e.iter_mut().filter(|x| x.active && x.group == group) {
      if restoreEntry(x).is_ok() {
        x.active = false;
      }
    }
    self.e.retain(|x| x.active);
    self.save();
  }

  pub fn reassert(&self) -> i64 {
    let mut n = 0;
    for x in self.e.iter().filter(|x| x.active && !x.blind && !isThermal(&x.path)) {
      if x.mode >= 0 {
        let m = fsMode(&x.path);
        if m < 0 || m & 0o222 != 0 {
          lockNode(x);
        }
      }
      let Some(cur) = engReadVal(&x.path) else { continue };
      if holds(x, &cur) {
        continue;
      }
      if valWrite(&x.path, &x.applied).is_ok() {
        n += 1;
      }
      lockNode(x);
    }
    n
  }

  pub fn holdStatus(&self) -> bool {
    match self.e.iter().find(|x| x.active && isThermal(&x.path)) {
      Some(x) => engReadVal(&x.path).map(|c| !valEq(&c, &x.applied) && valWrite(&x.path, &x.applied).is_ok()).unwrap_or(false),
      None => false,
    }
  }

  pub fn blindCount(&self) -> usize {
    self.e.iter().filter(|x| x.active && x.blind).count()
  }

  pub fn activeCount(&self) -> usize {
    self.e.iter().filter(|x| x.active).count()
  }

  pub fn groupActive(&self, group: usize) -> bool {
    self.e.iter().any(|x| x.active && x.group == group)
  }

  pub fn revertAll(&mut self) -> usize {
    for _ in 0..3 {
      if self.activeCount() == 0 {
        break;
      }
      for g in 0..gCount {
        self.revertGroup(g);
      }
      if self.activeCount() > 0 {
        sleepMs(100);
      }
    }
    for x in self.e.iter().filter(|x| x.active) {
      let cur = engReadVal(&x.path).unwrap_or_else(|| "unreadable".to_string());
      logError!("restore failed {}: expected {}, read {}", x.path, x.orig, cur);
    }
    self.dndRestore();
    self.activeCount()
  }

  pub fn recover(&mut self) -> usize {
    let Some(buf) = readReal(&self.file, maxEntries * 420 + 512).filter(|b| !b.is_empty()) else { return 0 };
    let mut boot = String::new();
    let mut n = 0;
    for line in buf.split('\n') {
      let f: Vec<&str> = line.split('\t').filter(|s| !s.is_empty()).take(7).collect();
      match f.first() {
        Some(&"H") if f.len() >= 2 => boot = f[1].to_string(),
        Some(&"D") if f.len() >= 2 => {
          self.dnd = true;
          self.dndOrig = atoi(f[1]);
        }
        Some(&"E") if f.len() >= 5 && self.e.len() < maxEntries => {
          let blind = f.len() > 5 && atoi(f[5]) != 0;
          let mode = if f.len() > 6 { atoi(f[6]) as i32 } else { -1 };
          let group = (atoi(f[1]) as usize).min(gCount - 1);
          self.e.push(Entry::new(group, f[2], f[3], f[4], blind, mode));
          n += 1;
        }
        _ => {}
      }
    }
    if self.bootId.is_empty() || boot != self.bootId {
      logSuccess!("stale journal discarded: device rebooted since it was written");
      self.e.clear();
      self.dnd = false;
      let _ = std::fs::remove_file(&self.file);
      return 0;
    }
    logSuccess!("journal recovery: {} entries from interrupted session", n);
    self.revertAll();
    n
  }

  // Runs inside a fatal signal handler: no allocation, raw syscalls only.
  pub fn panicRestore(&self) {
    for x in self.e.iter().filter(|x| x.active) {
      unsafe {
        if isThermal(&x.path) {
          if x.orig == "reset" && libc::fork() == 0 {
            let argv = [b"cmd\0".as_ptr().cast(), b"thermalservice\0".as_ptr().cast(), b"reset\0".as_ptr().cast(), std::ptr::null()];
            libc::execv(b"/system/bin/cmd\0".as_ptr().cast(), argv.as_ptr());
            libc::_exit(127);
          }
          continue;
        }
        if isService(&x.path) {
          if x.orig == "running" && libc::fork() == 0 {
            let argv = [b"start\0".as_ptr().cast(), x.cSvc.as_ptr(), std::ptr::null()];
            libc::execv(b"/system/bin/start\0".as_ptr().cast(), argv.as_ptr());
            libc::_exit(127);
          }
          continue;
        }
        let path = x.cReal.as_ptr();
        if x.mode >= 0 {
          libc::chmod(path, (x.mode | 0o200) as libc::mode_t);
        }
        'write: {
          if !x.blind {
            let mut cur = [0u8; valLen + 16];
            let fd = libc::open(path, libc::O_RDONLY);
            if fd < 0 {
              break 'write;
            }
            let r = libc::read(fd, cur.as_mut_ptr().cast(), cur.len() - 1);
            libc::close(fd);
            if r <= 0 {
              break 'write;
            }
            let mut s = &cur[..r as usize];
            if let Some(l) = s.iter().position(|&b| b == b'[') {
              s = &s[l + 1..];
              let Some(end) = s.iter().position(|&b| b == b']') else { break 'write };
              s = &s[..end];
            } else {
              while let [rest @ .., b'\n' | b' '] = s {
                s = rest;
              }
            }
            if s != x.applied.as_bytes() {
              break 'write;
            }
          }
          let fd = libc::open(path, libc::O_WRONLY | libc::O_TRUNC);
          if fd >= 0 {
            libc::write(fd, x.orig.as_ptr().cast(), x.orig.len());
            libc::close(fd);
          }
        }
        if x.mode >= 0 {
          libc::chmod(path, x.mode as libc::mode_t);
        }
      }
    }
  }

  pub fn dndApply(&mut self) {
    let cur = zenMode();
    if cur < 0 {
      logError!("DND unavailable: zen_mode unreadable");
      return;
    }
    if cur != 0 {
      logSuccess!("DND already active (mode {}): left unchanged", cur);
      return;
    }
    shRun(&["cmd", "notification", "set_dnd", "priority"], 3000, 1);
    if zenMode() != 1 {
      logError!("DND apply failed: zen_mode did not change");
      return;
    }
    self.dnd = true;
    self.dndOrig = 0;
    self.save();
    logSuccess!("DND enabled for {}", self.game);
  }

  pub fn dndRestore(&mut self) {
    if !self.dnd {
      return;
    }
    let cur = zenMode();
    if cur == 1 {
      shRun(&["cmd", "notification", "set_dnd", "off"], 3000, 1);
      if zenMode() != 0 {
        logError!("DND restore failed: zen_mode still active");
        return;
      }
      logSuccess!("DND restored");
    } else {
      logSuccess!("DND restore skipped: changed externally (mode {})", cur);
    }
    self.dnd = false;
    self.save();
  }
}
