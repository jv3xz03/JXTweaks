// apps.rs
//
// By Jv3xz0

use crate::config::*;
use crate::sysmon::*;
use crate::util::*;

const maxClose: usize = 48;
const maxClosed: usize = 64;
const maxCompacted: usize = 64;
const namesLen: usize = 240;
const closeAdjMin: i64 = 700;
const holdMargin: f64 = 1.25;
const launchBatch: usize = 3;
const launchGapMs: i64 = 4000;
const appUidMin: i64 = 10000;
const minCloseMb: f64 = 30.0;
const maxProtected: usize = 4;
const maxGameCloses: usize = 12;
const maxCompact: usize = 8;
const upTicks: u32 = 2;
const downTicks: u32 = 5;
const settleMs: i64 = 8000;
const ioFullPct: f64 = 1.0;
const thrashKillGapMs: i64 = 12000;
const memNormal: usize = 0;
const memElevated: usize = 1;
const memHigh: usize = 2;
const memCritical: usize = 3;
const never: i64 = -(1 << 40);
const compactGapMs: [i64; 4] = [60000, 60000, 30000, 15000];
const killGapMs: [i64; 4] = [0, 0, 45000, 20000];
const killsPerRound: [usize; 4] = [0, 0, 1, 3];
const stateNames: [&str; 4] = ["Normal", "Elevated", "High", "Critical"];
const essential: [&str; 17] = [
  "com.android.systemui", "com.android.phone", "com.android.server", "com.android.providers.", "com.android.settings",
  "com.android.permissioncontroller", "com.google.android.gms", "com.google.android.gsf", "com.google.android.permissioncontroller",
  "com.google.android.inputmethod", "me.weishu.kernelsu", "io.github.a13e300.ksuwebui", "com.dergoogler.mmrl", "com.topjohnwu.magisk",
  "me.bmax.apatch", "com.rifsxd.ksunext", "com.sukisu",
];

struct Cand {
  pid: i64,
  mb: f64,
  pkg: String,
}

#[derive(Default)]
struct Ctl {
  on: bool,
  seen: bool,
  state: usize,
  up: u32,
  down: u32,
  rounds: u32,
  havePsi: bool,
  noReclaimNoted: bool,
  launching: bool,
  compactAt: i64,
  killAt: i64,
  vmAt: i64,
  vm: VmStat,
  some: f64,
  full: f64,
  allocstall: f64,
  directScan: f64,
  swap: f64,
  refault: f64,
  majfault: f64,
}

#[derive(Default)]
pub struct Apps {
  closed: Vec<String>,
  boosted: i64,
  oldNice: i64,
  oldIo: i64,
  protected: Vec<String>,
  gameCloses: usize,
  compacted: Vec<(i64, bool, i64)>,
  ctl: Ctl,
}

fn cachedUser(pid: i64) -> bool {
  let adj = fsRead(&format!("/proc/{}/oom_score_adj", pid), 4096);
  if adj.map(|a| atoi(&a) < closeAdjMin).unwrap_or(true) {
    return false;
  }
  let Some(st) = fsRead(&format!("/proc/{}/status", pid), 4096) else { return false };
  st.lines().find_map(|l| l.strip_prefix("Uid:")).map(|u| atoi(u) >= appUidMin).unwrap_or(false)
}

fn psiPair(path: &str) -> Option<(f64, f64)> {
  let psi = fsRead(path, 256)?;
  let some = psi.strip_prefix("some avg10=").map(atof).unwrap_or(0.0);
  let full = psi.split_once("full avg10=").map(|(_, f)| atof(f)).unwrap_or(0.0);
  Some((some, full))
}

fn ioBusy(plan: &PlanCfg) -> bool {
  psiPair("/proc/pressure/io").map(|(some, full)| full >= ioFullPct || some >= plan.th.ioPsiPct * 2.0).unwrap_or(false)
}

fn rssMb(pid: i64) -> f64 {
  let buf = fsRead(&format!("/proc/{}/statm", pid), 96).unwrap_or_default();
  let v: Vec<i64> = buf.split_whitespace().map_while(|x| x.parse().ok()).collect();
  if v.len() < 2 {
    return -1.0;
  }
  v[1] as f64 * unsafe { libc::sysconf(libc::_SC_PAGESIZE) } as f64 / 1048576.0
}

fn swapMb(pid: i64) -> f64 {
  let st = fsRead(&format!("/proc/{}/status", pid), 4096).unwrap_or_default();
  st.split_once("VmSwap:").map(|(_, v)| mb(atoi(v))).unwrap_or(0.0)
}

fn reclaimSupported(pid: i64) -> bool {
  fsExists(&format!("/proc/{}/reclaim", pid))
}

fn mb(kb: i64) -> f64 {
  kb as f64 / 1024.0
}

fn elevatedMb(totalKb: i64) -> f64 {
  (mb(totalKb) * 0.22).clamp(384.0, 1536.0)
}

// How many of the largest-first sizes cover the shortage, at most one batch.
fn batchLen(sizes: impl Iterator<Item = f64>, needMb: f64) -> usize {
  let mut freed = 0.0;
  sizes
    .take(launchBatch)
    .take_while(|&size| {
      let short = freed < needMb;
      freed += size.max(0.0);
      short
    })
    .count()
}

impl Apps {
  pub fn level(&self) -> usize {
    if self.ctl.on { self.ctl.state } else { 0 }
  }

  pub fn swapRate(&self) -> f64 {
    if self.ctl.on { self.ctl.swap } else { 0.0 }
  }

  fn ctlReset(&mut self) {
    self.ctl = Ctl { on: true, compactAt: never, killAt: never, ..Ctl::default() };
  }

  fn sampleRates(&mut self, now: i64) {
    let c = &mut self.ctl;
    let v = vmRead();
    if !v.ok {
      c.vm.ok = false;
      return;
    }
    let dt = if c.vm.ok { (now - c.vmAt) as f64 / 1000.0 } else { 0.0 };
    if dt >= 0.5 {
      let rate = |n: u64, b: u64| n.saturating_sub(b) as f64 / dt;
      c.allocstall = rate(v.allocstall, c.vm.allocstall);
      c.directScan = rate(v.pgscanDirect, c.vm.pgscanDirect);
      c.swap = rate(v.pswpin + v.pswpout, c.vm.pswpin + c.vm.pswpout);
      c.refault = rate(v.refault, c.vm.refault);
      c.majfault = rate(v.majfault, c.vm.majfault);
    }
    if dt >= 0.5 || !c.vm.ok {
      c.vm = v;
      c.vmAt = now;
    }
  }

  fn target(&self, plan: &PlanCfg, mi: &MemInfo, sticky: bool) -> usize {
    let th = &plan.th;
    let ctl = &self.ctl;
    let availMb = mb(mi.availKb);
    let elev = elevatedMb(mi.totalKb);
    let m = if sticky { holdMargin } else { 1.0 };
    let k = if sticky { 0.7 } else { 1.0 };
    let availLvl = if mi.availKb <= 0 {
      0
    } else if availMb < elev * 0.3 * m {
      3
    } else if availMb < elev * 0.6 * m {
      2
    } else if availMb < elev * m {
      1
    } else {
      0
    };
    let swapLim = th.swapPagesPerSec * k;
    let stall = if ctl.full >= th.memFullPct * 10.0 * k {
      3
    } else if ctl.full >= th.memFullPct * k
      || ctl.allocstall >= th.allocstallPerSec * k
      || ctl.some >= th.memPsiPct * 2.0 * k
      || (ctl.refault >= swapLim && ctl.majfault >= th.swapPagesPerSec * 0.5 * k)
    {
      2
    } else if ctl.some >= th.memPsiPct * k || ctl.swap >= swapLim || ctl.refault >= swapLim || ctl.directScan >= swapLim {
      1
    } else {
      0
    };
    if availLvl > stall {
      if stall > 0 || (!ctl.havePsi && !ctl.vm.ok) { availLvl } else { memElevated }
    } else {
      stall
    }
  }

  fn update(&mut self, plan: &PlanCfg, mi: &MemInfo) {
    let up = self.target(plan, mi, false);
    let hold = self.target(plan, mi, true);
    let c = &mut self.ctl;
    let old = c.state;
    if !c.seen {
      c.state = up;
      c.seen = true;
    } else if up > c.state {
      c.down = 0;
      c.up += (up < memCritical) as u32;
      if up >= memCritical || c.up >= upTicks {
        c.state = up;
        c.up = 0;
      }
    } else if hold < c.state {
      c.up = 0;
      c.down += 1;
      if c.down >= downTicks {
        c.state -= 1;
        c.down = 0;
      }
    } else {
      c.up = 0;
      c.down = 0;
    }
    if c.state == old {
      return;
    }
    if c.state < memHigh {
      c.rounds = 0;
    }
    if old < memHigh && c.state >= memHigh {
      c.compactAt = never;
    }
    if old < memCritical && c.state == memCritical {
      c.killAt = never;
    }
    logSuccess!(
      "memory pressure {} to {} ({:.0} of {:.0} MB available, stall some {:.1}% full {:.1}%, allocstall {:.0}/s, swap {:.0} pages/s, refault {:.0}/s)",
      stateNames[old], stateNames[c.state], mb(mi.availKb), mb(mi.totalKb), c.some, c.full, c.allocstall, c.swap, c.refault
    );
  }

  fn protectOne(&mut self, text: &str) {
    let pkg = text.split(['/', ' ', '\t', '\r', '\n']).next().unwrap_or("");
    if self.protected.len() < maxProtected && pkgValid(pkg) {
      self.protected.push(pkg.to_string());
    }
  }

  fn protectSystem(&mut self) {
    self.protected.clear();
    let home = ["cmd", "package", "resolve-activity", "--brief", "-a", "android.intent.action.MAIN", "-c", "android.intent.category.HOME"];
    let (rc, out) = shRunLow(&home, 3000, 256);
    if rc == 0 {
      let last = trimEnd(&out).rsplit('\n').next().unwrap_or("");
      if last.contains('/') {
        self.protectOne(last);
      }
    }
    let (rc, out) = shRunLow(&["settings", "get", "secure", "default_input_method"], 3000, 256);
    if rc == 0 && out.contains('/') {
      self.protectOne(trimEnd(&out));
    }
  }

  fn isProtected(&self, pkg: &str) -> bool {
    self.protected.iter().any(|p| p == pkg) || essential.iter().any(|p| pkg.starts_with(p))
  }

  fn collect(&self, gamePkg: &str) -> Vec<Cand> {
    let mut out: Vec<Cand> = Vec::new();
    for name in fsList("/proc", 2048) {
      if !name.starts_with(|c: char| ('1'..='9').contains(&c)) {
        continue;
      }
      let pid = atoi(&name);
      // Before cmdline: reading it can pull another app's pages back from swap.
      if !cachedUser(pid) {
        continue;
      }
      let Some(cmd) = fsRead(&format!("/proc/{}/cmdline", pid), pkgLen) else { continue };
      let pkg = cmd.split([':', '\n']).next().unwrap_or("");
      if !pkgValid(pkg) || self.isProtected(pkg) || pkg == gamePkg || out.iter().any(|c| c.pkg == pkg) {
        continue;
      }
      let size = rssMb(pid);
      if size >= 0.0 && size + swapMb(pid) < minCloseMb {
        continue;
      }
      let at = out.iter().position(|c| c.mb < size).unwrap_or(out.len());
      if at < maxClose {
        out.insert(at, Cand { pid, mb: size, pkg: pkg.to_string() });
        out.truncate(maxClose);
      }
    }
    out
  }

  fn recentlyCompacted(&self, pid: i64, now: i64, gap: i64, deep: bool) -> bool {
    self.compacted.iter().find(|e| e.0 == pid).map(|e| now - e.2 < gap && deep <= e.1).unwrap_or(false)
  }

  fn noteCompacted(&mut self, pid: i64, now: i64, deep: bool) {
    if let Some(e) = self.compacted.iter_mut().find(|e| e.0 == pid) {
      *e = (pid, deep, now);
    } else if self.compacted.len() < maxCompacted {
      self.compacted.push((pid, deep, now));
    } else if let Some(e) = self.compacted.iter_mut().min_by_key(|e| e.2) {
      *e = (pid, deep, now);
    }
  }

  fn compactRound(&mut self, cand: &[Cand], now: i64, thrash: bool) {
    let gap = if self.ctl.state >= memCritical { 60000 } else { 300000 };
    let deep = self.ctl.state >= memHigh && !thrash;
    let mut pids = Vec::new();
    let mut total = 0.0;
    let mut supported = false;
    for c in cand {
      if pids.len() >= maxCompact {
        break;
      }
      if c.pid <= 0 || !reclaimSupported(c.pid) {
        continue;
      }
      supported = true;
      if !self.recentlyCompacted(c.pid, now, gap, deep) {
        pids.push(c.pid);
        total += c.mb;
      }
    }
    if !cand.is_empty() && !supported && !self.ctl.noReclaimNoted {
      self.ctl.noReclaimNoted = true;
      logSuccess!("per-app reclaim is not supported by this kernel: cached apps are closed or left alone, never trimmed in place");
    }
    if pids.is_empty() {
      return;
    }
    let mode = if deep { "all" } else { "file" };
    let script = "m=$1; shift; for p; do echo \"$m\" > /proc/$p/reclaim; sleep 1; done > /dev/null 2>&1 &";
    let args: Vec<String> = pids.iter().map(|p| p.to_string()).collect();
    let mut av = vec!["sh", "-c", script, "sh", mode];
    av.extend(args.iter().map(String::as_str));
    if shRunLow(&av, 3000, 1).0 == 0 {
      logSuccess!("compacted {} cached apps ({:.0} MB resident, {} pages) without closing them", pids.len(), total, mode);
    }
    for p in pids {
      self.noteCompacted(p, now, deep);
    }
  }

  fn closeApps(&mut self, cand: &mut [Cand], cap: usize, mi: &MemInfo) -> usize {
    let mut names: Vec<String> = Vec::new();
    for c in cand.iter_mut() {
      if names.len() >= cap || names.len() >= maxClose {
        break;
      }
      if self.closed.contains(&c.pkg) {
        continue;
      }
      names.push(c.pkg.clone());
      c.pid = -1;
    }
    if names.is_empty() {
      return 0;
    }
    let mut av = vec!["sh", "-c", "for p; do cmd activity kill \"$p\"; sleep 1; done > /dev/null 2>&1 &", "sh"];
    av.extend(names.iter().map(String::as_str));
    if shRunLow(&av, 3000, 1).0 == 0 {
      let text: String = names.iter().map(|n| format!(" {}", n)).collect();
      logSuccess!(
        "{} memory pressure ({:.0} of {:.0} MB available): closing {} background apps:{}",
        stateNames[self.ctl.state], mb(mi.availKb), mb(mi.totalKb), names.len(), clip(&text, namesLen - 1)
      );
    }
    let k = names.len();
    let room = maxClosed.saturating_sub(self.closed.len());
    self.closed.extend(names.into_iter().take(room));
    k
  }

  fn relieve(&mut self, plan: &PlanCfg, gamePkg: &str, mi: &MemInfo, now: i64) {
    let th = &plan.th;
    let st = self.ctl.state;
    let thrash = self.ctl.refault >= th.swapPagesPerSec && self.ctl.swap >= th.swapPagesPerSec;
    let need = elevatedMb(mi.totalKb) * holdMargin - mb(mi.availKb);
    if self.ctl.launching && (need <= 0.0 || self.closed.len() >= maxClose) {
      self.ctl.launching = false;
      logSuccess!("launch cleanup done: {:.0} MB available, {} apps closed", mb(mi.availKb), self.closed.len());
    }
    let launch = self.ctl.launching && now - self.ctl.killAt >= launchGapMs;
    if !plan.cleanup || (st == memNormal && !launch) {
      return;
    }
    let doCompact = now - self.ctl.compactAt >= compactGapMs[st] && (st == memCritical || !ioBusy(plan));
    let killGap = if thrash { killGapMs[st].min(thrashKillGapMs) } else { killGapMs[st] };
    let mut doKill = st >= memHigh
      && (st == memCritical || thrash || (self.ctl.rounds > 0 && now - self.ctl.compactAt >= settleMs))
      && now - self.ctl.killAt >= killGap;
    let mut cap = killsPerRound[st].min(maxGameCloses.saturating_sub(self.gameCloses));
    if cap == 0 {
      doKill = false;
    }
    if !doCompact && !doKill && !launch {
      return;
    }
    let mut cand = self.collect(gamePkg);
    // Without per-app reclaim, closing is the only way to free memory at launch.
    let launchKill = launch && cand.first().map(|c| !reclaimSupported(c.pid)).unwrap_or(false);
    if launchKill {
      cap = batchLen(cand.iter().filter(|c| !self.closed.contains(&c.pkg)).map(|c| c.mb), need);
      doKill = cap > 0;
    }
    if launch && (!launchKill || cap == 0) {
      self.ctl.launching = false;
      if launchKill {
        logSuccess!("launch cleanup stopped: nothing left to close, {:.0} MB available", mb(mi.availKb));
      }
    }
    if doKill {
      let closedNow = self.closeApps(&mut cand, cap, mi);
      if !launchKill {
        self.gameCloses += closedNow;
      }
      self.ctl.killAt = now;
    }
    if doCompact {
      self.compactRound(&cand, now, thrash);
      self.ctl.compactAt = now;
      if st >= memHigh {
        self.ctl.rounds += 1;
      }
    }
  }

  fn sample(&mut self, plan: &PlanCfg, now: i64) -> Option<MemInfo> {
    if !self.ctl.on {
      self.ctlReset();
    }
    let mi = memInfoRead();
    if !mi.ok {
      return None;
    }
    match psiPair("/proc/pressure/memory") {
      Some((some, full)) => {
        self.ctl.havePsi = true;
        self.ctl.some = some;
        self.ctl.full = full;
      }
      None => {
        self.ctl.havePsi = false;
        self.ctl.some = 0.0;
        self.ctl.full = 0.0;
      }
    }
    self.sampleRates(now);
    self.update(plan, &mi);
    Some(mi)
  }

  pub fn clean(&mut self, plan: &PlanCfg, gamePkg: &str) {
    let now = nowMs();
    if !plan.cleanup {
      return;
    }
    if !self.ctl.on {
      self.ctlReset();
    }
    self.protectSystem();
    let Some(mi) = self.sample(plan, now).filter(|m| m.availKb > 0) else { return };
    if mb(mi.availKb) >= elevatedMb(mi.totalKb) * holdMargin {
      logSuccess!("memory sufficient ({:.0} of {:.0} MB available): background apps left alone", mb(mi.availKb), mb(mi.totalKb));
      return;
    }
    self.ctl.launching = true;
    self.relieve(plan, gamePkg, &mi, now);
  }

  pub fn memTick(&mut self, plan: &PlanCfg, gamePkg: &str, now: i64) {
    if let Some(mi) = self.sample(plan, now) {
      self.relieve(plan, gamePkg, &mi, now);
    }
  }

  pub fn release(&mut self) {
    self.closed.clear();
    self.compacted.clear();
    self.protected.clear();
    self.gameCloses = 0;
    self.ctl = Ctl::default();
  }

  pub fn unboost(&mut self) {
    if self.boosted == 0 {
      return;
    }
    unsafe {
      libc::setpriority(libc::PRIO_PROCESS as _, self.boosted as libc::id_t, self.oldNice as libc::c_int);
      if self.oldIo >= 0 {
        libc::syscall(libc::SYS_ioprio_set, 1 as libc::c_long, self.boosted as libc::c_long, self.oldIo as libc::c_long);
      }
    }
    self.boosted = 0;
  }

  pub fn boost(&mut self, plan: &PlanCfg, pid: i64) {
    if !plan.priority || pid <= 1 || pid == self.boosted {
      return;
    }
    self.unboost();
    // The raw syscall returns 20 - nice, so -1 always means failure.
    let raw = unsafe { libc::syscall(libc::SYS_getpriority, libc::PRIO_PROCESS as libc::c_long, pid as libc::c_long) };
    if raw < 0 || unsafe { libc::setpriority(libc::PRIO_PROCESS as _, pid as libc::id_t, -10) } != 0 {
      return;
    }
    self.oldNice = 20 - raw as i64;
    unsafe {
      self.oldIo = libc::syscall(libc::SYS_ioprio_get, 1 as libc::c_long, pid as libc::c_long) as i64;
      libc::syscall(libc::SYS_ioprio_set, 1 as libc::c_long, pid as libc::c_long, (2 << 13) as libc::c_long);
    }
    self.boosted = pid;
    logSuccess!("game process priority raised (nice -10, best-effort high io)");
  }
}

#[cfg(test)]
mod tests {
  use super::*;

  #[test]
  fn launchKillStopsAtHeadroom() {
    let sizes = [300.0, 200.0, 100.0, 50.0];
    let n = |need| batchLen(sizes.into_iter(), need);
    assert_eq!((n(0.0), n(250.0), n(400.0), n(5000.0)), (0, 1, 2, launchBatch));
  }
}
