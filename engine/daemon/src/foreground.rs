// foreground.rs
//
// By Jv3xz0

use crate::config::*;
use crate::cpu::maxProcs;
use crate::util::*;

const maxFg: usize = 16;
const visibleAdjEnd: i64 = 200;

const sources: [&str; 8] = [
  "/dev/cpuset/top-app/cgroup.procs",
  "/dev/cpuset/top-app/tasks",
  "/dev/cpuctl/top-app/cgroup.procs",
  "/dev/cpuctl/top-app/tasks",
  "/dev/stune/top-app/cgroup.procs",
  "/dev/stune/top-app/tasks",
  "/sys/fs/cgroup/cpuset/top-app/cgroup.procs",
  "/sys/fs/cgroup/top-app/cgroup.procs",
];

pub struct FgApp {
  pub pkg: String,
  pub pid: i64,
  pub adj: i64,
}

#[derive(Default)]
pub struct Fg {
  pub app: Vec<FgApp>,
  pub source: String,
}

fn consider(f: &mut Fg, id: i64) {
  if f.app.len() >= maxFg {
    return;
  }
  let Some(cmd) = fsReadRaw(&format!("/proc/{}/cmdline", id), pkgLen + 8).filter(|c| !c.is_empty()) else { return };
  let cmd = clip(&cmd, pkgLen - 1);
  if !pkgValid(cmd) {
    return;
  }
  let uid = fsStatUid(&format!("/proc/{}", id));
  if uid < 0 || uid % 100000 < 10000 || f.app.iter().any(|a| a.pkg == cmd) {
    return;
  }
  let adj = fsRead(&format!("/proc/{}/oom_score_adj", id), 16).map(|a| atoi(&a)).unwrap_or(1000);
  f.app.push(FgApp { pkg: cmd.to_string(), pid: id, adj });
}

pub fn fgDetect() -> Fg {
  let mut f = Fg::default();
  for s in sources {
    let Some(buf) = fsReadRaw(s, 32768) else { continue };
    f.source = s.to_string();
    for id in buf.split_whitespace().map(atoi).filter(|&i| i > 0) {
      consider(&mut f, id);
    }
    return f;
  }
  f.source = "procAdj".to_string();
  for n in fsList("/proc", maxProcs) {
    if !n.starts_with(|c: char| c.is_ascii_digit()) {
      continue;
    }
    if fsRead(&format!("/proc/{}/oom_score_adj", n), 16).map(|a| atoi(&a) == 0).unwrap_or(false) {
      consider(&mut f, atoi(&n));
    }
  }
  f
}

pub fn fgPickGame(f: &Fg, g: &Games) -> Option<usize> {
  f.app.iter().position(|a| a.adj <= 0 && g.find(&a.pkg).map(Game::wanted).unwrap_or(false))
}

pub fn fgExitName(why: usize) -> &'static str {
  ["holding", "game process ended", "another game started", "game left the foreground"][if why <= 3 { why } else { 0 }]
}

#[derive(Default, Clone, Copy)]
pub struct ExitWatch {
  miss: i64,
  dead: i64,
  pub away: bool,
  awayAt: i64,
}

#[derive(Default)]
pub struct Screen {
  at: Option<i64>,
  off: bool,
}

impl Screen {
  fn isOff(&mut self, now: i64) -> bool {
    if let Some(at) = self.at {
      if now >= at && now - at < 3000 {
        return self.off;
      }
    }
    self.at = Some(now);
    let (rc, out) = shRun(&["dumpsys", "power"], 3000, 16384);
    self.off = rc == 0 && out.split_once("mWakefulness=").map(|(_, w)| !w.starts_with("Awake")).unwrap_or(false);
    self.off
  }
}

fn procAlive(pkg: &str, pid: i64) -> bool {
  pid <= 1 || fsReadRaw(&format!("/proc/{}/cmdline", pid), pkgLen + 8).map(|c| c == pkg).unwrap_or(false)
}

fn procVisible(pid: i64) -> bool {
  pid > 1 && fsRead(&format!("/proc/{}/oom_score_adj", pid), 16).map(|a| atoi(&a) < visibleAdjEnd).unwrap_or(false)
}

#[allow(clippy::too_many_arguments)]
pub fn fgWatchAway(plan: &PlanCfg, screen: &mut Screen, w: &mut ExitWatch, pkg: &str, pid: i64, otherGame: bool, now: i64) -> usize {
  let checks = plan.exitChecks.max(1);
  w.miss += 1;
  w.away = true;
  if !procAlive(pkg, pid) {
    w.dead += 1;
    return (w.dead >= checks) as usize;
  }
  w.dead = 0;
  if procVisible(pid) {
    w.miss = 0;
    w.awayAt = 0;
    return 0;
  }
  if screen.isOff(now) {
    w.miss = 0;
    w.awayAt = 0;
    return 0;
  }
  if w.awayAt == 0 {
    w.awayAt = now;
  }
  if w.miss < checks {
    0
  } else if otherGame {
    2
  } else if now - w.awayAt >= plan.exitVerifySec * 1000 {
    3
  } else {
    0
  }
}
