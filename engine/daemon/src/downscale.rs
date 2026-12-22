// downscale.rs
//
// By Jv3xz0

use crate::config::*;
use crate::foreground::*;
use crate::util::*;
use crate::Ctx;

const maxTok: usize = 24;
const graceMs: i64 = 90000;
const probeRetryMs: i64 = 60000;
const restoreRetryMs: i64 = 30000;
const restoreTries: u32 = 5;
const exitMisses: u32 = 8;
const outLen: usize = 8192;

#[derive(Default, Clone, Copy, PartialEq)]
enum DsState {
  #[default]
  Idle,
  Armed,
  Running,
  Failed,
  Pending,
}

#[derive(Default)]
struct DsCfg {
  avail: bool,
  hasDisable: bool,
  allowed: Vec<(i64, String)>,
  synSet: bool,
  listVerb: &'static str,
  reason: String,
  probedAt: i64,
}

#[derive(Default)]
pub struct Downscale {
  cfg: DsCfg,
  st: DsState,
  pkg: String,
  failPkg: String,
  reason: String,
  pct: i64,
  pid: i64,
  baseHad: bool,
  seen: u32,
  missed: u32,
  retries: u32,
  failPct: i64,
  armedAt: i64,
  nextRetry: i64,
  watch: ExitWatch,
  recPath: String,
}

fn firstLine(text: &str) -> &str {
  clip(text.trim_start().split(['\n', '\r']).next().unwrap_or(""), 95)
}

fn times(pct: i64) -> String {
  format!("{}.{:02}x", pct / 100, pct % 100)
}

fn parseAllowed(cfg: &mut DsCfg, list: &str) {
  let list = list.split(']').next().unwrap_or("");
  for raw in list.split('|') {
    let tok: String = raw.chars().filter(|c| !c.is_whitespace()).take(31).collect();
    if tok == "disable" {
      cfg.hasDisable = true;
      continue;
    }
    let (v, n) = strtod(&tok);
    let h = (v * 100.0).round() as i64;
    if n > 0 && n == tok.len() && h > 0 && h < 100 && downscaleValid(h) && cfg.allowed.len() < maxTok {
      cfg.allowed.push((h, clip(&tok, 7).to_string()));
    }
  }
}

fn probe() -> DsCfg {
  let mut cfg = DsCfg { probedAt: nowMs(), ..DsCfg::default() };
  let (rc, out) = shRun(&["cmd", "game", "help"], 4000, outLen);
  let has = |k: &str| hasText(&out, k);
  if out.is_empty() || has("Can't find service") || has("Unknown service") || (rc != 0 && !has("Game manager") && !has("downscale")) {
    cfg.reason = "GameManager service not available on this device".into();
    return cfg;
  }
  if let Some(at) = findCi(&out, "--downscale [") {
    cfg.synSet = !has("set --mode");
    parseAllowed(&mut cfg, &out[at + 13..]);
  } else if has("downscale [") {
    cfg.reason = "Android 12 GameManager cannot report its config, so scaling cannot be verified".into();
    return cfg;
  } else {
    cfg.reason = "This Android build has no GameManager downscale command".into();
    return cfg;
  }
  if cfg.allowed.is_empty() {
    cfg.reason = "GameManager reported no usable scale values".into();
    return cfg;
  }
  cfg.listVerb = if has("list-configs") { "list-configs" } else { "list" };
  cfg.avail = true;
  cfg
}

fn parseScalings(t: &str) -> Vec<f64> {
  let low = t.to_ascii_lowercase();
  low
    .split("scaling")
    .skip(1)
    .filter_map(|p| {
      let (v, n) = strtod(p.trim_start_matches([':', '=', ' ', '\t', '"']));
      (n > 0).then_some(v)
    })
    .take(16)
    .collect()
}

fn has(v: &[f64], pct: i64) -> bool {
  v.iter().any(|&x| (x - pct as f64 / 100.0).abs() < 0.0005)
}

fn stopGame(pkg: &str) {
  if shRun(&["am", "force-stop", pkg], 5000, 1).0 != 0 {
    logError!("downscale {}: could not stop the game, relaunch it manually", pkg);
  }
}

fn pickWant(c: &Ctx, fg: &Fg) -> Option<(usize, i64)> {
  fg.app.iter().enumerate().filter(|(_, a)| a.adj <= 0).find_map(|(i, a)| {
    let g = c.games.find(&a.pkg)?;
    (g.downscale > 0 && g.downscale < 100).then_some((i, g.downscale))
  })
}

impl Downscale {
  fn token(&self, pct: i64) -> Option<&str> {
    self.cfg.allowed.iter().find(|a| a.0 == pct).map(|a| a.1.as_str())
  }

  fn range(&self) -> (i64, i64) {
    (self.cfg.allowed.first().map(|a| a.0).unwrap_or(0), self.cfg.allowed.last().map(|a| a.0).unwrap_or(0))
  }

  fn listScalings(&self, pkg: &str) -> Option<Vec<f64>> {
    let (rc, text) = shRun(&["cmd", "game", self.cfg.listVerb, pkg], 4000, outLen);
    (rc == 0).then(|| parseScalings(&text))
  }

  fn runCmd(&self, pkg: &str, pct: i64, restore: bool) -> (i32, String) {
    let tok = if restore { Some("disable") } else { self.token(pct) };
    let Some(tok) = tok else { return (-1, String::new()) };
    let reset = ["cmd", "game", "reset", pkg];
    let short = ["cmd", "game", "set", "--downscale", tok, pkg];
    let long = ["cmd", "game", "set", "--mode", "performance", "--downscale", tok, pkg];
    let av: &[&str] = if restore && (!self.cfg.hasDisable || !self.cfg.synSet) {
      &reset
    } else if self.cfg.synSet {
      &short
    } else {
      &long
    };
    let (rc, out) = shRun(av, 5000, outLen);
    (rc, if rc != 0 { firstLine(&out).to_string() } else { String::new() })
  }

  fn saveRec(&self, pkg: &str) {
    if !self.recPath.is_empty() {
      fsWriteAtomic(&self.recPath, &format!("{} {} {}\n", pkg, self.pct, self.baseHad as i32), true);
    }
  }

  fn dropRec(&self) {
    if !self.recPath.is_empty() {
      let _ = std::fs::remove_file(&self.recPath);
    }
  }

  // Ok(baseHad) when set and verified, Err(reason) otherwise.
  fn applyCfg(&mut self, pkg: &str, pct: i64) -> Result<bool, String> {
    let px = times(pct);
    if self.token(pct).is_none() {
      let (lo, hi) = self.range();
      let why = format!("{} is not accepted by this device (accepts {} to {})", px, times(lo), times(hi));
      logError!("downscale {}: {}", pkg, why);
      return Err(why);
    }
    let baseHad = self.listScalings(pkg).map(|v| has(&v, pct)).unwrap_or(false);
    let rec = format!("{} {} {}\n", pkg, pct, baseHad as i32);
    if !self.recPath.is_empty() {
      fsWriteAtomic(&self.recPath, &rec, true);
    }
    let (rc, msg) = self.runCmd(pkg, pct, false);
    if rc != 0 {
      let why = format!("GameManager rejected {}{}{}", px, if msg.is_empty() { "" } else { ": " }, msg);
      logError!("downscale {}: {}", pkg, why);
      self.dropRec();
      return Err(why);
    }
    let after = self.listScalings(pkg);
    if after.as_ref().map(|v| has(v, pct)).unwrap_or(false) {
      return Ok(baseHad);
    }
    let why = if after.is_none() {
      format!("{} accepted but GameManager cannot list configs, not verified", px)
    } else {
      format!("{} accepted but not visible in GameManager config (is the app a game?)", px)
    };
    logError!("downscale {}: {}", pkg, why);
    if self.runCmd(pkg, pct, true).0 == 0 {
      self.dropRec();
    }
    Err(why)
  }

  fn restoreCfg(&self, pkg: &str, pct: i64, baseHad: bool) -> bool {
    let px = times(pct);
    let (rc, msg) = self.runCmd(pkg, pct, true);
    if rc != 0 {
      logError!("downscale {}: restore to 1.00x failed{}{}", pkg, if msg.is_empty() { "" } else { ": " }, msg);
      return false;
    }
    let now = self.listScalings(pkg);
    if now.as_ref().map(|v| !has(v, pct)).unwrap_or(false) {
      logSuccess!("downscale {}: restored to 1.00x (verified, {} no longer set)", pkg, px);
      return true;
    }
    if now.is_none() || baseHad {
      let why = if now.is_none() { "GameManager cannot list configs" } else { "same value exists in stock config" };
      logSuccess!("downscale {}: restore command accepted, not verified ({})", pkg, why);
      return true;
    }
    logError!("downscale {}: restore command accepted but {} is still set", pkg, px);
    false
  }

  fn fail(&mut self, pkg: &str, pct: i64, why: &str) {
    self.st = DsState::Failed;
    self.missed = 0;
    self.failPct = pct;
    self.failPkg = pkg.to_string();
    self.reason = why.to_string();
  }

  fn toIdle(&mut self) {
    self.st = DsState::Idle;
    self.seen = 0;
    self.missed = 0;
    self.pid = 0;
    self.pct = 0;
    self.pkg.clear();
    self.reason.clear();
  }

  fn toPending(&mut self, now: i64) {
    self.st = DsState::Pending;
    self.retries = 0;
    self.nextRetry = now + restoreRetryMs;
    self.reason = "restore failed, retrying".into();
  }

  fn finishRestore(&mut self, now: i64) {
    if self.restoreCfg(&self.pkg, self.pct, self.baseHad) {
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
    if self.restoreCfg(&self.pkg, self.pct, self.baseHad) {
      self.dropRec();
      self.toIdle();
      return;
    }
    self.retries += 1;
    if self.retries >= restoreTries {
      logError!("downscale {}: restore failed {} times, config left in place, will retry when the daemon next starts", self.pkg, restoreTries);
      self.toIdle();
      return;
    }
    self.nextRetry = now + restoreRetryMs;
  }

  fn startApply(&mut self, w: &FgApp, pct: i64, now: i64) {
    if !self.cfg.avail && now - self.cfg.probedAt >= probeRetryMs {
      self.cfg = probe();
    }
    if !self.cfg.avail {
      let why = if self.cfg.reason.is_empty() { "Not available on this device".to_string() } else { self.cfg.reason.clone() };
      logError!("downscale {}: {}", w.pkg, why);
      self.fail(&w.pkg, pct, &why);
      return;
    }
    self.pct = pct;
    match self.applyCfg(&w.pkg, pct) {
      Ok(had) => self.baseHad = had,
      Err(why) => {
        self.pct = 0;
        self.fail(&w.pkg, pct, &why);
        return;
      }
    }
    logSuccess!("downscale {}: {} set and verified in GameManager, stopping the game so it relaunches scaled", w.pkg, times(pct));
    self.pkg = w.pkg.clone();
    self.pid = w.pid;
    self.st = DsState::Armed;
    self.armedAt = now;
    self.missed = 0;
    stopGame(&w.pkg);
  }

  pub fn tick(&mut self, c: &mut Ctx, fg: &Fg, now: i64) {
    let want = pickWant(c, fg);
    let w = want.map(|(i, pct)| (&fg.app[i], pct));
    if self.st == DsState::Pending {
      self.retryPending(now);
      if self.st == DsState::Pending {
        return;
      }
    }
    match self.st {
      DsState::Idle => {
        let Some((app, pct)) = w else {
          self.seen = 0;
          return;
        };
        self.seen += 1;
        if self.seen >= 2 {
          self.seen = 0;
          self.startApply(app, pct, now);
        }
      }
      DsState::Failed => {
        if w.map(|(a, pct)| a.pkg == self.failPkg && pct == self.failPct).unwrap_or(false) {
          self.missed = 0;
          return;
        }
        self.missed += 1;
        if self.missed >= exitMisses {
          self.toIdle();
        }
      }
      DsState::Armed => {
        if let Some((a, _)) = w.filter(|(a, _)| a.pkg == self.pkg) {
          if a.pid != self.pid {
            self.st = DsState::Running;
            self.pid = a.pid;
            self.watch = ExitWatch::default();
            logSuccess!("downscale {}: game relaunched with {}", self.pkg, times(self.pct));
          }
          return;
        }
        if w.is_some() || now - self.armedAt >= graceMs {
          logSuccess!("downscale {}: {}", self.pkg, if w.is_some() { "another game started" } else { "game was not relaunched in time" });
          self.finishRestore(now);
        }
      }
      DsState::Running => {
        if let Some((a, _)) = w.filter(|(a, _)| a.pkg == self.pkg) {
          self.watch = ExitWatch::default();
          self.pid = a.pid;
          return;
        }
        let why = fgWatchAway(&c.plan, &mut c.screen, &mut self.watch, &self.pkg, self.pid, w.is_some(), now);
        if why != 0 {
          logSuccess!("downscale {}: {}", self.pkg, fgExitName(why));
          self.finishRestore(now);
        }
      }
      DsState::Pending => {}
    }
  }

  pub fn sync(&mut self, c: &Ctx, now: i64) {
    if self.st == DsState::Idle || self.st == DsState::Pending {
      return;
    }
    if self.st == DsState::Failed {
      if c.games.find(&self.failPkg).map(|g| g.downscale != self.failPct).unwrap_or(true) {
        self.toIdle();
      }
      return;
    }
    let want = c.games.find(&self.pkg).map(|g| g.downscale).unwrap_or(0);
    if want == self.pct {
      return;
    }
    let wasRunning = self.st == DsState::Running;
    let pkg = self.pkg.clone();
    if want == 0 || want >= 100 {
      logSuccess!("downscale {}: turned off", pkg);
      self.finishRestore(now);
      if self.st == DsState::Idle && wasRunning {
        stopGame(&pkg);
      }
      return;
    }
    let prev = self.pct;
    let had = self.baseHad;
    self.pct = want;
    match self.applyCfg(&pkg, want) {
      Ok(h) => self.baseHad = h,
      Err(why) => {
        self.pct = prev;
        self.baseHad = had;
        self.finishRestore(now);
        if self.st == DsState::Idle {
          self.fail(&pkg, want, &why);
        } else {
          self.saveRec(&pkg);
        }
        return;
      }
    }
    logSuccess!("downscale {}: changed to {} and verified{}", pkg, times(want), if wasRunning { ", stopping the game" } else { "" });
    self.st = DsState::Armed;
    self.armedAt = now;
    self.missed = 0;
    if wasRunning {
      stopGame(&pkg);
    }
  }

  pub fn shutdown(&mut self) {
    if matches!(self.st, DsState::Armed | DsState::Running | DsState::Pending) {
      if self.restoreCfg(&self.pkg, self.pct, self.baseHad) {
        self.dropRec();
      } else {
        logError!("downscale {}: restore failed at shutdown, config left in place, will retry when the daemon next starts", self.pkg);
      }
      self.toIdle();
    }
  }

  fn readRec(&self) -> Option<(String, i64, bool)> {
    let buf = readReal(&self.recPath, 200).filter(|b| !b.is_empty())?;
    let f: Vec<&str> = buf.split_whitespace().collect();
    if f.len() >= 3 && pkgValid(f[0]) {
      let pct = atoi(f[1]);
      if pct > 0 && pct < 100 {
        return Some((f[0].to_string(), pct, atoi(f[2]) != 0));
      }
    }
    self.dropRec();
    None
  }

  pub fn recover(&mut self, dataDir: &str) -> i32 {
    self.recPath = format!("{}/downscale.applied", dataDir);
    let Some((pkg, pct, baseHad)) = self.readRec() else { return 0 };
    if self.cfg.probedAt == 0 {
      self.cfg = probe();
    }
    if !self.cfg.avail {
      logError!("downscale {}: recovery needs GameManager but {}, config left in place", pkg, self.cfg.reason);
      return -1;
    }
    logSuccess!("downscale recovery: {} was left at {} by an earlier session", pkg, times(pct));
    if self.restoreCfg(&pkg, pct, baseHad) {
      self.dropRec();
      return 1;
    }
    self.pkg = pkg;
    self.pct = pct;
    self.baseHad = baseHad;
    self.toPending(nowMs());
    -1
  }

  pub fn init(&mut self, dataDir: &str) {
    self.cfg = probe();
    if self.cfg.avail {
      let (lo, hi) = self.range();
      logSuccess!("downscale available ({}): accepts {} to {}", if self.cfg.synSet { "set" } else { "set --mode" }, times(lo), times(hi));
    } else {
      logSuccess!("downscale unavailable: {}", self.cfg.reason);
    }
    self.recover(dataDir);
  }

  pub fn statusJson(&self, j: &mut Json) {
    let failed = self.st == DsState::Failed;
    let (lo, hi) = self.range();
    j.openObj(Some("downscale"));
    j.bool("available", self.cfg.avail);
    j.str("state", ["idle", "armed", "running", "failed", "pending"][self.st as usize]);
    j.str("package", if failed { &self.failPkg } else { &self.pkg });
    j.int("percent", if failed { self.failPct } else { self.pct });
    let reason: &str = if failed || self.st == DsState::Pending {
      &self.reason
    } else if self.cfg.avail {
      ""
    } else {
      &self.cfg.reason
    };
    j.str("reason", reason);
    j.int("min", lo);
    j.int("max", hi);
    j.closeObj();
  }
}

#[cfg(test)]
mod tests {
  use super::*;

  #[test]
  fn helpParsing() {
    let mut cfg = DsCfg::default();
    parseAllowed(&mut cfg, "0.3|0.5|0.55|disable] <PKG>");
    assert!(cfg.hasDisable);
    assert_eq!(cfg.allowed.iter().map(|a| a.0).collect::<Vec<_>>(), vec![30, 50]);
    assert_eq!(parseScalings("Scaling:0.5,x scaling=\"0.7\""), vec![0.5, 0.7]);
  }
}
