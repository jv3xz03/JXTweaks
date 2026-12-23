// refresh.rs
//
// By Jv3xz0

use crate::config::*;
use crate::foreground::*;
use crate::util::*;
use crate::Ctx;

const maxRates: usize = 16;
const maxModes: usize = 160;
const dumpLen: usize = 196608;
const probeRetryMs: i64 = 60000;
const restoreRetryMs: i64 = 30000;
const restoreTries: u32 = 5;
const exitMisses: u32 = 8;
const verifyTries: u32 = 6;
const verifyGapMs: u64 = 200;
const confirmDelayMs: i64 = 2500;
const confirmRetryMs: i64 = 2000;
const confirmTries: u32 = 5;
const valLen: usize = 48;
const keyMin: &str = "min_refresh_rate";
const keyPeak: &str = "peak_refresh_rate";

#[derive(Default, Clone, Copy, PartialEq)]
enum RfState {
  #[default]
  Idle,
  Active,
  Failed,
  Pending,
}

#[derive(Default, Clone, Copy, PartialEq)]
enum Eff {
  #[default]
  Unknown,
  Pending,
  Confirmed,
  Mismatch,
}

#[derive(Default)]
struct RfCfg {
  avail: bool,
  rates: Vec<i64>,
  reason: String,
  probedAt: i64,
}

#[derive(Default)]
pub struct Refresh {
  cfg: RfCfg,
  st: RfState,
  eff: Eff,
  pkg: String,
  failPkg: String,
  reason: String,
  origMin: String,
  origPeak: String,
  hz: i64,
  failHz: i64,
  seen: u32,
  missed: u32,
  retries: u32,
  pid: i64,
  checkAt: i64,
  nextRetry: i64,
  watch: ExitWatch,
  recPath: String,
}

#[derive(Clone, Copy)]
struct Mode {
  id: i64,
  w: i64,
  h: i64,
  hz: i64,
}

struct Modes {
  m: Vec<Mode>,
  defId: i64,
  activeId: i64,
}

fn isWord(c: u8) -> bool {
  c.is_ascii_alphanumeric() || c == b'_'
}

fn keyNum(s: &str, key: &str) -> Option<f64> {
  let b = s.as_bytes();
  for (p, _) in s.match_indices(key) {
    let mut q = p + key.len();
    if (p > 0 && isWord(b[p - 1])) || (q < b.len() && isWord(b[q])) {
      continue;
    }
    while q < b.len() && matches!(b[q], b' ' | b'\t' | b'=') {
      q += 1;
    }
    let (v, n) = strtod(&s[q..]);
    if n > 0 {
      return Some(v);
    }
  }
  None
}

fn keyInt(s: &str, key: &str) -> Option<i64> {
  keyNum(s, key).map(|v| v.round() as i64)
}

// Parses the brace block at the start of s; returns the mode and the block length.
fn parseModeAt(s: &str) -> Option<(Mode, usize)> {
  if !s.starts_with('{') {
    return None;
  }
  let mut depth = 0;
  for (i, c) in s.bytes().enumerate() {
    if c == b'{' {
      depth += 1;
    } else if c == b'}' {
      depth -= 1;
      if depth == 0 {
        let body = &s[..i + 1];
        let hz = ["fps", "refreshRate", "peakRefreshRate", "vsyncRate", "vsync"].iter().find_map(|k| keyInt(body, k))?;
        let m = Mode {
          id: keyInt(body, "id").unwrap_or(-1),
          w: keyInt(body, "width").unwrap_or(0),
          h: keyInt(body, "height").unwrap_or(0),
          hz,
        };
        return (hz > 0).then_some((m, i + 1));
      }
    }
  }
  None
}

fn parseModeList(s: &str) -> Vec<Mode> {
  let mut out = Vec::new();
  let mut q = s;
  loop {
    q = q.trim_start_matches([' ', '\t', '\n', '\r', ',']);
    if !q.starts_with('{') {
      break;
    }
    match parseModeAt(q) {
      Some((m, n)) => {
        if out.len() < maxModes {
          out.push(m);
        }
        q = &q[n..];
      }
      None => q = &q[1..],
    }
  }
  out
}

fn lineFrom(s: &str) -> &str {
  s.split('\n').next().unwrap_or("")
}

fn modeListOpen(line: &str) -> Option<usize> {
  line.match_indices("supportedModes").find_map(|(p, k)| {
    let rest = &line[p + k.len()..];
    let t = rest.trim_start_matches([' ', '\t']);
    t.starts_with('[').then(|| line.len() - t.len())
  })
}

fn blockClose(s: &str) -> Option<usize> {
  let mut depth = 0;
  for (i, c) in s.bytes().enumerate() {
    if c == b'[' {
      depth += 1;
    } else if c == b']' {
      depth -= 1;
      if depth == 0 {
        return Some(i);
      }
    }
  }
  None
}

fn modesFromTag(out: &str, tag: &str, activeKey: &str, defKey: &str) -> Option<Modes> {
  let mut first = None;
  for (p, _) in out.match_indices(tag) {
    let line = lineFrom(&out[p..]);
    let Some(open) = modeListOpen(line) else { continue };
    let from = &out[p + open..];
    let Some(close) = blockClose(from) else { continue };
    let m = parseModeList(&from[1..close]);
    if m.is_empty() {
      continue;
    }
    let cur = Modes { m, activeId: keyInt(line, activeKey).unwrap_or(-1), defId: keyInt(line, defKey).unwrap_or(-1) };
    if hasText(&out[p..], "INTERNAL") && hasText(line, "INTERNAL") || hasText(line, "Built-in Screen") {
      return Some(cur);
    }
    if first.is_none() {
      first = Some(cur);
    }
  }
  first
}

fn modesAfter<'a>(it: impl Iterator<Item = &'a str>) -> Option<Modes> {
  let m: Vec<Mode> = it.filter_map(|s| parseModeAt(s).map(|x| x.0)).take(maxModes).collect();
  (!m.is_empty()).then_some(Modes { m, defId: -1, activeId: -1 })
}

fn parseDisplay(out: &str) -> Option<Modes> {
  let records = || {
    modesAfter(out.match_indices("DisplayModeRecord").filter_map(|(p, _)| {
      let line = lineFrom(&out[p..]);
      let m = line.find("mMode=")?;
      let b = line[m..].find('{')?;
      Some(&line[m + b..])
    }))
  };
  let legacy = || modesAfter(out.match_indices("DisplayMode{").map(|(p, _)| lineFrom(&out[p + 11..])));
  let mut r = modesFromTag(out, "DisplayDeviceInfo", "modeId", "defaultModeId")
    .or_else(|| modesFromTag(out, "DisplayInfo", "mode", "defaultMode"))
    .or_else(records)
    .or_else(legacy)?;
  if r.activeId < 0 {
    r.activeId = ["mActiveModeId", "activeModeId"].iter().find_map(|k| keyInt(out, k)).unwrap_or(-1);
  }
  if r.defId < 0 {
    r.defId = ["mDefaultModeId", "defaultModeId"].iter().find_map(|k| keyInt(out, k)).unwrap_or(-1);
  }
  Some(r)
}

fn readDisplaySource(which: usize) -> Option<String> {
  let sources: [&[&str]; 4] = [
    &["dumpsys", "display"],
    &["cmd", "display", "get-displays"],
    &["dumpsys", "SurfaceFlinger"],
    &["dumpsys", "window", "displays"],
  ];
  let (_, out) = shRun(sources[which], 6000, dumpLen);
  (!out.is_empty()).then_some(out)
}

fn activeHzFromText(out: &str) -> Option<i64> {
  if let Some(r) = parseDisplay(out) {
    if r.activeId >= 0 {
      if let Some(m) = r.m.iter().find(|m| m.id == r.activeId && m.hz > 0) {
        return Some(m.hz);
      }
    }
  }
  if let Some(p) = out.find("mActiveSfDisplayMode=") {
    let line = lineFrom(&out[p..]);
    if let Some((m, _)) = line.find('{').and_then(|b| parseModeAt(&line[b..])) {
      return Some(m.hz);
    }
  }
  keyInt(out, "mActiveRenderFrameRate").or_else(|| keyInt(out, "renderFrameRate"))
}

fn activeHz() -> Option<i64> {
  (0..4).filter_map(readDisplaySource).find_map(|o| activeHzFromText(&o).filter(|&h| h > 0))
}

fn probe() -> RfCfg {
  let mut cfg = RfCfg { probedAt: nowMs(), ..RfCfg::default() };
  let (mut w, mut h) = (0, 0);
  for src in 0..4 {
    let Some(r) = readDisplaySource(src).and_then(|o| parseDisplay(&o)) else { continue };
    if r.defId >= 0 {
      if let Some(m) = r.m.iter().find(|m| m.id == r.defId) {
        w = m.w;
        h = m.h;
      }
    }
    if w == 0 {
      if let Some(m) = r.m.iter().find(|m| m.w != 0 && m.h != 0) {
        w = m.w;
        h = m.h;
      }
    }
    for m in &r.m {
      if (w != 0 && m.w != w) || (h != 0 && m.h != h) || m.hz < 24 || m.hz > 240 {
        continue;
      }
      if !cfg.rates.contains(&m.hz) && cfg.rates.len() < maxRates {
        cfg.rates.push(m.hz);
      }
    }
    if !cfg.rates.is_empty() {
      break;
    }
  }
  cfg.rates.sort();
  match cfg.rates.len() {
    0 => cfg.reason = "Could not read supported display modes".into(),
    1 => cfg.reason = "This display has a single refresh rate".into(),
    _ => cfg.avail = true,
  }
  cfg
}

fn getSetting(key: &str) -> Option<String> {
  let (rc, buf) = shRun(&["settings", "get", "system", key], 3000, 256);
  if rc != 0 {
    return None;
  }
  for line in buf.split('\n') {
    let tok = line.trim_start_matches([' ', '\r']).split([' ', '\r']).next().unwrap_or("");
    let tok = clip(tok, valLen - 1);
    if tok == "null" {
      return Some("-".to_string());
    }
    if !tok.is_empty() && tok.bytes().all(|c| c.is_ascii_digit() || c == b'.' || c == b'-') {
      return Some(tok.to_string());
    }
  }
  None
}

fn putSetting(key: &str, val: &str) -> bool {
  let (rc, _) = if val == "-" {
    shRun(&["settings", "delete", "system", key], 3000, 1)
  } else {
    shRun(&["settings", "put", "system", key, val], 3000, 1)
  };
  rc == 0
}

fn sameNum(a: &str, b: &str) -> bool {
  if a == "-" || b == "-" {
    return a == b;
  }
  (atof(a) - atof(b)).abs() < 0.05
}

fn hzText(hz: i64) -> String {
  format!("{}.0", hz)
}

fn writePair(hz: i64, raiseFirst: bool) {
  let v = hzText(hz);
  let order = if raiseFirst { [keyPeak, keyMin] } else { [keyMin, keyPeak] };
  for k in order {
    putSetting(k, &v);
  }
}

fn verifyPair(pkg: &str, hz: i64) -> Result<(), String> {
  let want = hzText(hz);
  let (mut min, mut peak) = (String::new(), String::new());
  for i in 0..verifyTries {
    if i > 0 {
      sleepMs(verifyGapMs);
    }
    min = getSetting(keyMin).unwrap_or_default();
    peak = getSetting(keyPeak).unwrap_or_default();
    if sameNum(&min, &want) && sameNum(&peak, &want) {
      return Ok(());
    }
    if i == verifyTries / 2 {
      writePair(hz, true);
    }
  }
  if sameNum(&min, &want) || sameNum(&peak, &want) {
    logSuccess!("refresh {}: only one setting kept {} Hz (min {}, peak {})", pkg, hz, min, peak);
    return Ok(());
  }
  Err(format!("{} Hz did not read back from system settings (min {}, peak {})", hz, min, peak))
}

fn restoreValues(pkg: &str, hz: i64, oMin: &str, oPeak: &str) -> bool {
  let want = hzText(hz);
  let (Some(curMin), Some(curPeak)) = (getSetting(keyMin), getSetting(keyPeak)) else {
    logError!("refresh {}: restore could not read the current settings", pkg);
    return false;
  };
  let (mut ok, mut skipped) = (true, false);
  for (key, cur, orig) in [(keyMin, curMin, oMin), (keyPeak, curPeak, oPeak)] {
    if sameNum(&cur, &want) {
      putSetting(key, orig);
      ok &= getSetting(key).map(|v| sameNum(&v, orig)).unwrap_or(false);
    } else {
      skipped = true;
    }
  }
  if !ok {
    logError!("refresh {}: restore wrote the original values but they did not read back", pkg);
    return false;
  }
  if skipped {
    logSuccess!("refresh {}: restore skipped for a setting changed by something else", pkg);
  } else {
    logSuccess!("refresh {}: refresh rate settings restored (verified)", pkg);
  }
  true
}

fn pickWant(c: &Ctx, fg: &Fg) -> Option<(usize, i64)> {
  fg.app.iter().enumerate().filter(|(_, a)| a.adj <= 0).find_map(|(i, a)| {
    let g = c.games.find(&a.pkg)?;
    (g.refresh > 0).then_some((i, g.refresh))
  })
}

impl Refresh {
  pub fn supported(&self, hz: i64) -> bool {
    self.cfg.rates.contains(&hz)
  }

  fn ratesText(&self) -> String {
    self.cfg.rates.iter().map(|r| r.to_string()).collect::<Vec<_>>().join(", ")
  }

  fn saveRec(&self) {
    if !self.recPath.is_empty() {
      fsWriteAtomic(&self.recPath, &format!("{} {} {} {}\n", self.pkg, self.hz, self.origMin, self.origPeak), true);
    }
  }

  fn dropRec(&self) {
    if !self.recPath.is_empty() {
      let _ = std::fs::remove_file(&self.recPath);
    }
  }

  fn toIdle(&mut self) {
    self.st = RfState::Idle;
    self.eff = Eff::Unknown;
    self.seen = 0;
    self.missed = 0;
    self.hz = 0;
    self.pkg.clear();
    self.reason.clear();
  }

  fn fail(&mut self, pkg: &str, hz: i64, why: &str) {
    self.st = RfState::Failed;
    self.missed = 0;
    self.failHz = hz;
    self.failPkg = pkg.to_string();
    self.reason = why.to_string();
  }

  fn toPending(&mut self, now: i64) {
    self.st = RfState::Pending;
    self.retries = 0;
    self.nextRetry = now + restoreRetryMs;
    self.reason = "restore failed, retrying".into();
  }

  fn restoreOwn(&self) -> bool {
    restoreValues(&self.pkg, self.hz, &self.origMin, &self.origPeak)
  }

  fn finishRestore(&mut self, now: i64) {
    if self.restoreOwn() {
      self.dropRec();
      self.toIdle();
    } else {
      self.toPending(now);
    }
  }

  fn retryPending(&mut self, now: i64) {
    if now < self.nextRetry {
      return;
    }
    if self.restoreOwn() {
      self.dropRec();
      self.toIdle();
      return;
    }
    self.retries += 1;
    if self.retries >= restoreTries {
      logError!("refresh {}: restore failed {} times, settings left in place, will retry when the daemon next starts", self.pkg, restoreTries);
      self.toIdle();
      return;
    }
    self.nextRetry = now + restoreRetryMs;
  }

  fn applyHz(&mut self, pkg: &str, hz: i64, keepOrig: bool) -> Result<(), String> {
    let deny = |why: String| {
      logError!("refresh {}: {}", pkg, why);
      why
    };
    if !self.supported(hz) {
      return Err(deny(format!("{} Hz is not supported by this display (supports {} Hz)", hz, self.ratesText())));
    }
    if !keepOrig {
      let (Some(a), Some(b)) = (getSetting(keyMin), getSetting(keyPeak)) else {
        return Err(deny("Refresh rate settings are not readable".to_string()));
      };
      self.origMin = a;
      self.origPeak = b;
      self.pkg = pkg.to_string();
    }
    self.hz = hz;
    self.saveRec();
    let curPeak = getSetting(keyPeak).map(|p| atoi(&p)).unwrap_or(0);
    writePair(hz, hz >= curPeak);
    if let Err(e) = verifyPair(pkg, hz) {
      let why = deny(e);
      if self.restoreOwn() {
        self.dropRec();
      }
      self.hz = 0;
      return Err(why);
    }
    Ok(())
  }

  fn confirm(&mut self, now: i64) {
    if self.eff != Eff::Pending || now < self.checkAt {
      return;
    }
    let Some(hz) = activeHz() else {
      self.eff = Eff::Unknown;
      logSuccess!("refresh {}: {} Hz stored, active rate not readable on this device", self.pkg, self.hz);
      return;
    };
    if (hz - self.hz).abs() <= 1 {
      self.eff = Eff::Confirmed;
      logSuccess!("refresh {}: display confirmed at {} Hz", self.pkg, hz);
      return;
    }
    self.retries += 1;
    if self.retries <= confirmTries {
      self.checkAt = now + confirmRetryMs;
      return;
    }
    self.eff = Eff::Mismatch;
    logSuccess!("refresh {}: {} Hz stored but the display runs at {} Hz (device controls its own refresh rate)", self.pkg, self.hz, hz);
  }

  fn expectConfirm(&mut self, now: i64) {
    self.retries = 0;
    self.eff = Eff::Pending;
    self.checkAt = now + confirmDelayMs;
  }

  fn startApply(&mut self, hz: i64, w: &FgApp, now: i64) {
    if !self.cfg.avail && now - self.cfg.probedAt >= probeRetryMs {
      self.cfg = probe();
    }
    if !self.cfg.avail {
      let why = if self.cfg.reason.is_empty() { "Not available on this device".to_string() } else { self.cfg.reason.clone() };
      logError!("refresh {}: {}", w.pkg, why);
      self.fail(&w.pkg, hz, &why);
      return;
    }
    if let Err(why) = self.applyHz(&w.pkg, hz, false) {
      self.fail(&w.pkg, hz, &why);
      return;
    }
    self.st = RfState::Active;
    self.pid = w.pid;
    self.watch = ExitWatch::default();
    self.expectConfirm(now);
    logSuccess!("refresh {}: locked to {} Hz (settings verified)", w.pkg, hz);
  }

  pub fn tick(&mut self, c: &mut Ctx, fg: &Fg, now: i64) {
    let w = pickWant(c, fg).map(|(i, hz)| (&fg.app[i], hz));
    if self.st == RfState::Pending {
      self.retryPending(now);
      if self.st == RfState::Pending {
        return;
      }
    }
    match self.st {
      RfState::Idle => {
        let Some((app, hz)) = w else {
          self.seen = 0;
          return;
        };
        self.seen += 1;
        if self.seen >= 2 {
          self.seen = 0;
          self.startApply(hz, app, now);
        }
      }
      RfState::Failed => {
        if w.map(|(a, hz)| a.pkg == self.failPkg && hz == self.failHz).unwrap_or(false) {
          self.missed = 0;
          return;
        }
        self.missed += 1;
        if self.missed >= exitMisses {
          self.toIdle();
        }
      }
      RfState::Active => {
        if let Some((a, _)) = w.filter(|(a, _)| a.pkg == self.pkg) {
          self.watch = ExitWatch::default();
          self.pid = a.pid;
          self.confirm(now);
          return;
        }
        let why = fgWatchAway(&c.plan, &mut c.screen, &mut self.watch, &self.pkg, self.pid, w.is_some(), now);
        if why != 0 {
          logSuccess!("refresh {}: {}", self.pkg, fgExitName(why));
          self.finishRestore(now);
        }
      }
      RfState::Pending => {}
    }
  }

  pub fn sync(&mut self, c: &Ctx, now: i64) {
    if self.st == RfState::Idle || self.st == RfState::Pending {
      return;
    }
    if self.st == RfState::Failed {
      if c.games.find(&self.failPkg).map(|g| g.refresh != self.failHz).unwrap_or(true) {
        self.toIdle();
      }
      return;
    }
    let want = c.games.find(&self.pkg).map(|g| g.refresh).unwrap_or(0);
    if want == self.hz {
      return;
    }
    if want == 0 {
      logSuccess!("refresh {}: lock turned off", self.pkg);
      self.finishRestore(now);
      return;
    }
    let old = self.pkg.clone();
    let prev = self.hz;
    if let Err(why) = self.applyHz(&old, want, true) {
      self.hz = prev;
      self.finishRestore(now);
      if self.st == RfState::Idle {
        self.fail(&old, want, &why);
      }
      return;
    }
    logSuccess!("refresh {}: lock changed to {} Hz (settings verified)", old, want);
    self.expectConfirm(now);
  }

  pub fn shutdown(&mut self) {
    if matches!(self.st, RfState::Active | RfState::Pending) {
      if self.restoreOwn() {
        self.dropRec();
      } else {
        logError!("refresh {}: restore failed at shutdown, settings left in place, will retry when the daemon next starts", self.pkg);
      }
      self.toIdle();
    }
  }

  fn readRec(&self) -> Option<(String, i64, String, String)> {
    let buf = readReal(&self.recPath, 200).filter(|b| !b.is_empty())?;
    let f: Vec<&str> = buf.split_whitespace().collect();
    if f.len() >= 4 && pkgValid(f[0]) {
      let hz = atoi(f[1]);
      if hz != 0 && refreshValid(hz) {
        return Some((f[0].to_string(), hz, clip(f[2], valLen - 1).to_string(), clip(f[3], valLen - 1).to_string()));
      }
    }
    self.dropRec();
    None
  }

  pub fn recover(&mut self, dataDir: &str) -> i32 {
    self.recPath = format!("{}/refresh.applied", dataDir);
    let Some((pkg, hz, oMin, oPeak)) = self.readRec() else { return 0 };
    logSuccess!("refresh recovery: {} was left locked at {} Hz by an earlier session", pkg, hz);
    if restoreValues(&pkg, hz, &oMin, &oPeak) {
      self.dropRec();
      return 1;
    }
    self.pkg = pkg;
    self.origMin = oMin;
    self.origPeak = oPeak;
    self.hz = hz;
    self.toPending(nowMs());
    -1
  }

  pub fn init(&mut self, dataDir: &str) {
    self.cfg = probe();
    if self.cfg.avail {
      logSuccess!("refresh lock available: display supports {} Hz", self.ratesText());
    } else {
      logSuccess!("refresh lock unavailable: {}", self.cfg.reason);
    }
    self.recover(dataDir);
  }

  pub fn statusJson(&self, j: &mut Json) {
    let failed = self.st == RfState::Failed;
    j.openObj(Some("refresh"));
    j.bool("available", self.cfg.avail);
    j.openArr(Some("rates"));
    for &r in &self.cfg.rates {
      j.item(r);
    }
    j.closeArr();
    j.str("state", ["idle", "active", "failed", "pending"][self.st as usize]);
    j.str("package", if failed { &self.failPkg } else { &self.pkg });
    j.int("hz", if failed { self.failHz } else { self.hz });
    j.str("effective", ["unknown", "pending", "confirmed", "mismatch"][self.eff as usize]);
    let reason: &str = if failed || self.st == RfState::Pending {
      &self.reason
    } else if self.cfg.avail {
      ""
    } else {
      &self.cfg.reason
    };
    j.str("reason", reason);
    j.closeObj();
  }
}

#[cfg(test)]
mod tests {
  use super::*;

  #[test]
  fn displayModes() {
    let out = "DisplayDeviceInfo{\"Built-in Screen\", modeId 2, defaultModeId 1, supportedModes [{id=1, width=1080, height=2400, fps=60.0}, {id=2, width=1080, height=2400, fps=120.0}]}\n";
    let r = parseDisplay(out).unwrap();
    assert_eq!((r.m.len(), r.activeId, r.defId), (2, 2, 1));
    assert_eq!(activeHzFromText(out), Some(120));
  }
}
