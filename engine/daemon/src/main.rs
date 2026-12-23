// main.rs
//
// By Jv3xz0

#![allow(non_snake_case, non_upper_case_globals)]

#[macro_use]
mod util;
mod analysis;
mod apps;
mod config;
mod cpu;
mod device;
mod downscale;
mod engine;
mod foreground;
mod frame;
mod guard;
mod ipc;
mod notify;
mod refresh;
mod report;
mod session;
mod soc;
mod sysmon;
mod timeline;
mod tweaks;

use std::os::unix::fs::{DirBuilderExt, OpenOptionsExt, PermissionsExt};
use std::os::unix::io::AsRawFd;
use std::sync::atomic::{AtomicBool, AtomicPtr, Ordering};

use analysis::*;
use config::*;
use cpu::*;
use device::*;
use engine::Engine;
use sysmon::*;
use util::*;

const jxVersion: &str = match option_env!("JX_VERSION") {
  Some(v) => v,
  None => "V1.4",
};

#[derive(Default)]
pub struct Ctx {
  pub dev: Device,
  pub topo: CpuTopo,
  pub gpu: Gpu,
  pub therm: Thermal,
  pub blk: Blk,
  pub plan: PlanCfg,
  pub games: Games,
  pub eng: Engine,
  pub supported: [bool; gCount],
  pub why: [String; gCount],
  pub fgSource: String,
  pub hasSf: bool,
  pub frame: frame::FrameState,
  pub timeline: timeline::Timeline,
  pub report: report::Report,
  pub apps: apps::Apps,
  pub screen: foreground::Screen,
  pub notify: notify::Notify,
  dataDir: String,
  hasPsi: bool,
  stA: CpuStat,
  stT: i64,
  stUtil: [f64; maxCpus],
}

#[derive(Default)]
struct App {
  c: Ctx,
  ses: session::Session,
  ds: downscale::Downscale,
  rf: refresh::Refresh,
  startedAt: i64,
}

static stopFlag: AtomicBool = AtomicBool::new(false);
static crashEngine: AtomicPtr<Engine> = AtomicPtr::new(std::ptr::null_mut());

extern "C" fn onSignal(_sig: libc::c_int) {
  stopFlag.store(true, Ordering::SeqCst);
}

extern "C" fn onFatal(_sig: libc::c_int) {
  let e = crashEngine.load(Ordering::SeqCst);
  unsafe {
    if !e.is_null() {
      (*e).panicRestore();
    }
    libc::_exit(70);
  }
}

fn cpuLive(c: &mut Ctx) {
  let now = nowMs();
  if c.stT != 0 && now - c.stT < 300 {
    return;
  }
  let Some(cur) = cpuStatRead() else { return };
  c.stUtil = if c.stT != 0 { cpuUtil(&c.stA, &cur) } else { [f64::NAN; maxCpus] };
  c.stA = cur;
  c.stT = now;
}

fn psiAvg10(path: &str, kind: &str) -> f64 {
  let b = fsReadRaw(path, 256).unwrap_or_default();
  b.find(kind).and_then(|l| b[l..].split_once("avg10=")).map(|(_, t)| atof(t)).unwrap_or(f64::NAN)
}

fn backgroundAnonMb() -> f64 {
  let Some(buf) = fsRead(&format!("{}/background/cgroup.procs", cpusetDir()), 8192) else { return f64::NAN };
  let anon: Vec<i64> = buf
    .split_whitespace()
    .filter_map(|pid| fsRead(&format!("/proc/{}/status", atoi(pid)), 4096))
    .filter_map(|st| st.split_once("RssAnon:").map(|(_, v)| atoi(v)))
    .collect();
  if anon.is_empty() { f64::NAN } else { anon.iter().sum::<i64>() as f64 / 1024.0 }
}

fn frameJson(j: &mut Json, key: &str, f: &frame::FrameStats) {
  let v = |x: f64| if f.ok { x } else { f64::NAN };
  j.openObj(Some(key));
  j.bool("ok", f.ok);
  j.num("fps", v(f.fps), 1);
  j.num("p50", v(f.p50), 2);
  j.num("p95", v(f.p95), 2);
  j.num("p99", v(f.p99), 2);
  j.num("jankPct", v(f.jankPct), 1);
  j.num("bigJankPct", v(f.bigJankPct), 1);
  j.int("freezes", f.freezes);
  j.int("count", f.count);
  j.num("periodMs", if f.periodMs > 0.0 { f.periodMs } else { f64::NAN }, 2);
  j.closeObj();
}

fn named(j: &mut Json, name: &str) {
  j.openObj(None);
  j.str("name", name);
  j.closeObj();
}

fn statusJson(a: &mut App) -> String {
  let App { c, ses: s, ds, rf, startedAt } = a;
  cpuLive(c);
  let (tc, tg, tb) = (c.therm.cpuTemp(), c.therm.gpuTemp(), c.therm.batTemp());
  let cores: Vec<f64> = c.stUtil[..c.topo.nCpu].iter().copied().filter(|u| !u.is_nan()).collect();
  let mut j = Json::new();
  j.openObj(None);
  j.bool("running", true);
  j.openObj(Some("daemon"));
  j.str("version", jxVersion);
  j.int("pid", std::process::id() as i64);
  j.int("uptimeSec", (nowMs() - *startedAt) / 1000);
  j.str("foregroundSource", &c.fgSource);
  j.bool("profileLoaded", c.plan.loaded);
  j.bool("frameData", c.hasSf);
  j.str("frameSource", if c.hasSf { c.frame.modeName() } else { "unavailable" });
  j.bool("pressureData", c.hasPsi);
  j.bool("unverifiedMode", c.plan.unverified);
  j.str("family", &c.plan.family);
  j.closeObj();
  j.openObj(Some("device"));
  j.str("brand", &c.dev.brand);
  j.str("model", &c.dev.model);
  j.str("android", &c.dev.release);
  j.int("sdk", c.dev.sdk);
  j.str("kernel", &c.dev.kernel);
  j.str("socVendor", c.dev.soc.name());
  j.str("socName", &c.dev.socName);
  j.str("socPlatform", &c.dev.socPlatform);
  j.str("gpuName", &c.dev.gpuName);
  j.str("gpuVendor", &c.dev.gpuVendor);
  j.str("hardware", &c.dev.hardware);
  j.closeObj();
  j.openObj(Some("cpu"));
  let avg = if cores.is_empty() { f64::NAN } else { cores.iter().sum::<f64>() / cores.len() as f64 };
  j.num("utilPct", avg, 1);
  j.num("tempC", tc, 1);
  j.bool("tempShared", c.therm.cpuShared);
  j.openArr(Some("clusters"));
  for p in &c.topo.pol {
    j.openObj(None);
    j.int("id", p.id);
    j.str("role", cpuRoleName(p.role));
    j.int("cpus", p.cpus.len() as i64);
    j.int("curKhz", cpuCurKhz(p));
    j.int("maxKhz", p.maxKhz);
    j.str("governor", &p.governor);
    j.closeObj();
  }
  j.closeArr();
  j.openArr(Some("cores"));
  for i in 0..c.topo.nCpu {
    let p = c.topo.cpuPol[i].map(|pi| &c.topo.pol[pi]);
    j.openObj(None);
    j.int("id", i as i64);
    j.int("cluster", p.map(|p| p.id).unwrap_or(-1));
    j.str("role", p.map(|p| cpuRoleName(p.role)).unwrap_or("unknown"));
    j.num("utilPct", c.stUtil[i], 1);
    j.closeObj();
  }
  j.closeArr();
  j.closeObj();
  let ghz = gpuCurHz(&c.gpu);
  j.openObj(Some("gpu"));
  j.bool("control", c.gpu.ok);
  j.num("utilPct", gpuUtil(&mut c.gpu), 1);
  j.int("curHz", ghz);
  j.int("maxHz", c.gpu.maxHz);
  j.num("tempC", tg, 1);
  j.bool("tempShared", c.therm.gpuShared);
  j.closeObj();
  j.openObj(Some("battery"));
  j.int("levelPct", c.therm.batLevel());
  j.num("tempC", tb, 1);
  j.str("status", &c.therm.batStatus());
  j.closeObj();
  j.openObj(Some("pressure"));
  j.num("cpuPct", psiAvg10("/proc/pressure/cpu", "some"), 2);
  j.num("memoryPct", psiAvg10("/proc/pressure/memory", "some"), 2);
  j.num("memoryFullPct", psiAvg10("/proc/pressure/memory", "full"), 2);
  j.num("ioPct", psiAvg10("/proc/pressure/io", "some"), 2);
  j.closeObj();
  let mi = memInfoRead();
  let mb = |kb: i64, ok: bool| if ok { kb as f64 / 1024.0 } else { f64::NAN };
  let lastOr = |v: f64| if s.last.dt > 0.0 { v } else { f64::NAN };
  j.openObj(Some("memory"));
  j.num("availMb", mb(mi.availKb, mi.ok), 0);
  j.num("totalMb", mb(mi.totalKb, mi.ok), 0);
  j.num("swapUsedMb", mb(mi.swapTotalKb - mi.swapFreeKb, mi.ok), 0);
  j.num("zramRatio", zramRatio().unwrap_or(f64::NAN), 2);
  j.int("level", c.apps.level() as i64);
  j.num("gameRssMb", mb(s.gameRssKb, s.gameRssKb > 0), 0);
  j.num("gameSwapMb", mb(s.gameSwapKb, s.gameRssKb > 0), 0);
  j.num("backgroundAnonMb", backgroundAnonMb(), 0);
  j.num("swapPagesPerSec", lastOr(s.last.swapPages), 0);
  j.num("refaultsPerSec", lastOr(s.last.refaults), 0);
  j.num("directScanPerSec", lastOr(s.last.directScan), 0);
  j.closeObj();
  let active = c.eng.activeCount();
  j.openObj(Some("profile"));
  j.str("active", if active > 0 { &s.cfg.profile } else { "none" });
  j.str("configured", if s.active { &s.cfg.profile } else { "" });
  j.closeObj();
  j.openObj(Some("game"));
  j.str("state", s.phaseName());
  j.str("package", if s.active { &s.pkg } else { "" });
  j.str("foreground", &s.fgPkg);
  j.int("pid", if s.active { s.pid } else { 0 });
  j.str("verification", s.ver.name());
  j.bool("locked", s.lockout);
  j.str("lockReason", &s.lockWhy);
  j.closeObj();
  j.openObj(Some("tweaks"));
  j.bool("applied", active > 0);
  j.int("entries", active as i64);
  j.bool("dnd", c.eng.dnd);
  j.bool("thermalOff", c.eng.groupActive(gThermal));
  j.int("unverifiedWrites", c.eng.blindCount() as i64);
  j.openArr(Some("groups"));
  for g in (0..gCount).filter(|&g| c.eng.groupActive(g)) {
    named(&mut j, groupNames[g]);
  }
  j.closeArr();
  j.openArr(Some("unsupported"));
  for g in (0..gCount).filter(|&g| !c.supported[g]) {
    j.openObj(None);
    j.str("name", groupNames[g]);
    j.str("reason", &c.why[g]);
    j.closeObj();
  }
  j.closeArr();
  j.closeObj();
  ds.statusJson(&mut j);
  rf.statusJson(&mut j);
  j.openObj(Some("analysis"));
  frameJson(&mut j, "baseline", &s.refStats.fr);
  let mut view = s.last.clone();
  if !view.fr.ok {
    view.fr = c.timeline.stats();
  }
  frameJson(&mut j, "latest", &view.fr);
  j.bool("measured", s.fnd.ran);
  j.bool("targetMet", anaTargetMet(c, &view));
  j.openArr(Some("findings"));
  let finding = |j: &mut Json, f: usize, score: f64| {
    j.openObj(None);
    j.str("id", findingNames[f]);
    j.num("score", score, 1);
    j.closeObj();
  };
  for f in (0..fnCount).filter(|&f| s.fnd.on[f]) {
    finding(&mut j, f, s.fnd.score[f]);
  }
  if s.active && c.apps.level() >= 2 && !s.fnd.on[fnMemSwap] {
    finding(&mut j, fnMemSwap, c.apps.swapRate());
  }
  j.closeArr();
  j.openArr(Some("trials"));
  for r in &s.res {
    j.openObj(None);
    j.str("group", groupNames[r.group]);
    j.str("verdict", r.v.name());
    j.num("p95Before", r.p95a, 2);
    j.num("p95After", r.p95b, 2);
    j.num("fpsBefore", r.fpsa, 1);
    j.num("fpsAfter", r.fpsb, 1);
    j.str("note", &r.note);
    j.closeObj();
  }
  j.closeArr();
  j.openArr(Some("hotThreads"));
  for h in &s.last.hot {
    j.openObj(None);
    j.str("name", &h.comm);
    j.num("cpuPct", h.cpuPct, 0);
    j.num("waitUs", h.waitUs, 0);
    j.num("bigShare", h.bigShare, 2);
    j.closeObj();
  }
  j.closeArr();
  j.openObj(Some("interference"));
  j.num("backgroundCpuPct", lastOr(s.last.bgCpuPct), 0);
  j.num("irqPerSec", lastOr(s.last.irqPerSec), 0);
  j.num("irqSkew", lastOr(s.last.irqSkew), 1);
  j.str("irqTop", &s.last.irqTop);
  j.closeObj();
  j.closeObj();
  j.closeObj();
  j.out
}

fn gamesJson(c: &Ctx) -> String {
  let mut j = Json::new();
  j.openObj(None);
  j.openArr(Some("games"));
  for g in &c.games.g {
    j.openObj(None);
    j.str("package", &g.pkg);
    j.bool("tweaks", g.tweaks);
    j.bool("dnd", g.dnd);
    j.str("profile", &g.profile);
    j.bool("thermal", g.thermal);
    if g.downscale != 0 {
      j.int("downscale", g.downscale);
    }
    if g.refresh != 0 {
      j.int("refresh", g.refresh);
    }
    j.closeObj();
  }
  j.closeArr();
  j.closeObj();
  j.out
}

impl App {
  fn path(&self, name: &str) -> String {
    format!("{}/{}", self.c.dataDir, name)
  }

  fn reload(&mut self) {
    self.c.plan = PlanCfg::load(&self.path("active.conf"));
    if !self.c.plan.loaded {
      logError!("active profile missing or unreadable: tweaks disabled until JXProfiler runs");
    }
    tweaks::twProbe(&mut self.c);
    self.c.games = Games::load(&self.path("games.conf"));
    self.ds.sync(&self.c, nowMs());
    self.rf.sync(&self.c, nowMs());
  }

  fn set(&mut self, t: &[&str]) -> Option<&'static str> {
    let int = |s: Option<&&str>| {
      s.and_then(|s| {
        let (v, n) = strtoll(s);
        (n > 0).then_some(v)
      })
    };
    let pkg = clip(t.get(1)?, pkgLen - 1);
    let tw = int(t.get(2))?;
    let dnd = int(t.get(3))?;
    let prof = t.get(4).copied();
    let th = int(t.get(5));
    let ds = th.and(int(t.get(6)));
    let rr = ds.and(int(t.get(7)));
    if ds.map(|d| !downscaleValid(d)).unwrap_or(false) {
      return Some("error: invalid downscale\n");
    }
    if rr.map(|r| r != 0 && !self.rf.supported(r)).unwrap_or(false) {
      return Some("error: unsupported refresh rate\n");
    }
    let games = &mut self.c.games;
    if !games.set(pkg, tw != 0, dnd != 0, prof.unwrap_or("balanced"), th.unwrap_or(0) != 0) {
      return Some("error: invalid package or profile\n");
    }
    if ds.map(|d| !games.setDownscale(pkg, d)).unwrap_or(false) {
      return Some("error: invalid package or downscale\n");
    }
    if rr.map(|r| !games.setRefresh(pkg, r)).unwrap_or(false) {
      return Some("error: invalid package or refresh rate\n");
    }
    session::sesSync(&mut self.c, &mut self.ses, nowMs());
    self.ds.sync(&self.c, nowMs());
    self.rf.sync(&self.c, nowMs());
    Some("ok\n")
  }

  fn handle(&mut self, req: &str) -> String {
    let t: Vec<&str> = req.split_whitespace().collect();
    let unknown = "error: unknown command\n";
    match t.first().copied().unwrap_or("") {
      "ping" => "pong\n".into(),
      "status" => statusJson(self),
      "games" => gamesJson(&self.c),
      "timeline" => self.c.timeline.text(),
      "set" => self.set(&t).unwrap_or(unknown).into(),
      "reload" => {
        self.reload();
        "ok\n".into()
      }
      "stop" => {
        stopFlag.store(true, Ordering::SeqCst);
        "ok\n".into()
      }
      _ => unknown.into(),
    }
  }

  fn init(&mut self, writeLog: bool) {
    self.c.plan = PlanCfg::defaults();
    if writeLog {
      logOpen(&self.path("jx.log"), 131072);
    }
    self.c.dev = devDetect();
    self.c.topo = cpuDiscover();
    self.c.gpu = gpuDiscover();
    self.c.blk = ioDiscover();
    self.c.therm = thermDiscover();
  }
}

fn cmdDetect(a: &mut App) -> i32 {
  let c = &mut a.c;
  let d = &c.dev;
  println!(
    "version={}\nsocVendor={}\nsocName={}\nsocPlatform={}\nhardware={}\ngpuName={}\ngpuVendor={}\nsdk={}",
    jxVersion, d.soc.name(), d.socName, d.socPlatform, d.hardware, d.gpuName, d.gpuVendor, d.sdk
  );
  println!("cpuClusters={}", c.topo.pol.len());
  for p in &c.topo.pol {
    println!("cluster.{}={},cpus={},maxKhz={}", p.id, cpuRoleName(p.role), p.cpus.len(), p.maxKhz);
  }
  tweaks::twProbe(c);
  for g in 0..gCount {
    println!("cap.{}={}", groupNames[g], c.supported[g] as i32);
    if !c.supported[g] {
      println!("capReason.{}={}", groupNames[g], c.why[g]);
    }
  }
  println!(
    "cap.pressure={}\ncap.gpuControl={}\ncap.gpuUtil={}\ncap.thermalCpu={}\ncap.thermalGpu={}\ncap.thermalBattery={}",
    psiRead().1 as i32,
    c.gpu.ok as i32,
    !c.gpu.utilPath.is_empty() as i32,
    c.therm.hasCpu() as i32,
    c.therm.hasGpu() as i32,
    !c.therm.bat.is_empty() as i32
  );
  println!("cap.frameSource={}", frame::frameProbe() as i32);
  0
}

fn cmdCtl(a: &App, args: &[String]) -> i32 {
  let joined = args.join(" ");
  let req = clip(&joined, 399);
  if req.is_empty() {
    eprintln!("usage: jxdaemon ctl <command>");
    return 2;
  }
  match ipc::ipcRequest(&a.path("jxd.sock"), req, 65536, 6000) {
    Some(out) => {
      print!("{}", out);
      0
    }
    None => {
      println!("{}", if req.starts_with("status") { "{\"running\":false}" } else { "error: daemon not running" });
      1
    }
  }
}

fn makeDataDir(dir: &str) {
  let _ = std::fs::DirBuilder::new().mode(0o700).create(dir);
  let _ = std::fs::set_permissions(dir, std::fs::Permissions::from_mode(0o700));
}

fn cmdDaemon(a: &mut App) -> i32 {
  makeDataDir(&a.c.dataDir);
  let lockFile = std::fs::OpenOptions::new().read(true).write(true).create(true).mode(0o600).open(a.path("jxd.lock"));
  let held = lockFile.as_ref().map(|f| unsafe { libc::flock(f.as_raw_fd(), libc::LOCK_EX | libc::LOCK_NB) } == 0);
  if !held.unwrap_or(false) {
    eprintln!("jxdaemon already running");
    return 3;
  }
  if propGet("sys.boot_completed", 8).map(|b| !b.starts_with('1')).unwrap_or(false) {
    eprintln!("boot not completed: refusing to start");
    return 4;
  }
  a.init(true);
  a.startedAt = nowMs();
  a.c.eng = Engine::new(&a.path("journal"), &a.c.dev.bootId);
  crashEngine.store(&mut a.c.eng, Ordering::SeqCst);
  a.c.eng.recover();
  a.reload();
  let dir = a.c.dataDir.clone();
  a.ds.init(&dir);
  a.ds.sync(&a.c, nowMs());
  a.rf.init(&dir);
  a.c.hasPsi = psiRead().1;
  if !a.c.hasPsi {
    logError!("pressure stall information unavailable: CPU, memory and I/O stall analysis disabled");
  }
  a.c.hasSf = frame::frameProbe();
  if !a.c.hasSf {
    logError!("SurfaceFlinger unavailable: frame pacing cannot be measured");
  }
  cpuLive(&mut a.c);
  unsafe {
    let stop = onSignal as extern "C" fn(libc::c_int) as libc::sighandler_t;
    let fatal = onFatal as extern "C" fn(libc::c_int) as libc::sighandler_t;
    for s in [libc::SIGTERM, libc::SIGINT, libc::SIGHUP] {
      libc::signal(s, stop);
    }
    // A Rust panic aborts (panic = "abort"), so SIGABRT restores too.
    for s in [libc::SIGSEGV, libc::SIGBUS, libc::SIGABRT, libc::SIGFPE] {
      libc::signal(s, fatal);
    }
  }
  let sock = a.path("jxd.sock");
  let listener = match ipc::ipcListen(&sock) {
    Ok(l) => l,
    Err(e) => {
      logError!("IPC socket failed: {}", e);
      return 5;
    }
  };
  logSuccess!("daemon started {} ({} {}, {} clusters)", jxVersion, a.c.dev.soc.name(), a.c.dev.socName, a.c.topo.pol.len());
  if !std::path::Path::new(&report::path(&a.c)).exists() {
    report::write(&mut a.c, &a.ses, "idle");
  }
  const guardGapMs: i64 = 100;
  let mut watch = guard::Guard { fd: -1 };
  let mut next = nowMs();
  let mut guardAt = 0;
  while !stopFlag.load(Ordering::SeqCst) {
    let now = nowMs();
    let mut wait = (next - now).max(0);
    watch.sync(&a.c.eng);
    let mut pf = [
      libc::pollfd { fd: listener.as_raw_fd(), events: libc::POLLIN, revents: 0 },
      libc::pollfd { fd: -1, events: libc::POLLIN, revents: 0 },
    ];
    if now >= guardAt {
      pf[1].fd = watch.fd;
    } else {
      wait = wait.min(guardGapMs);
    }
    if unsafe { libc::poll(pf.as_mut_ptr(), 2, wait.min(1000) as libc::c_int) } > 0 {
      if pf[0].revents & libc::POLLIN != 0 {
        ipc::ipcServeOne(&listener, |req| a.handle(req));
      }
      if pf[1].revents & libc::POLLIN != 0 {
        watch.drain();
        if a.ses.active {
          let n = a.c.eng.reassert();
          a.ses.addOverrides(n);
        }
        watch.drain();
        guardAt = nowMs() + guardGapMs;
      }
    }
    if stopFlag.load(Ordering::SeqCst) {
      break;
    }
    let now = nowMs();
    if now >= next {
      cpuLive(&mut a.c);
      let fg = session::sesDetect(&mut a.c, &mut a.ses, now);
      a.ds.tick(&mut a.c, &fg, now);
      a.rf.tick(&mut a.c, &fg, now);
      next = now + session::sesTick(&mut a.c, &mut a.ses, &fg, now);
    }
  }
  session::sesStop(&mut a.c, &mut a.ses, "daemon stopping");
  a.c.eng.revertAll();
  a.ds.shutdown();
  a.rf.shutdown();
  drop(listener);
  let _ = std::fs::remove_file(&sock);
  logSuccess!("daemon stopped cleanly");
  0
}

fn argValue(args: &mut Vec<String>, flag: &str) -> Option<String> {
  let i = args.iter().position(|a| a == flag).filter(|&i| i + 1 < args.len())?;
  let v = args.remove(i + 1);
  args.remove(i);
  Some(v)
}

fn run() -> i32 {
  let mut args: Vec<String> = std::env::args().skip(1).collect();
  let root = argValue(&mut args, "--root").unwrap_or_default();
  let data = argValue(&mut args, "--data").unwrap_or_else(|| "/data/adb/jxtweaks".into());
  fsSetRoot(&root);
  let mut a = Box::<App>::default();
  a.c.dataDir = data.clone();
  match args.first().map(String::as_str).unwrap_or("") {
    "run" => cmdDaemon(&mut a),
    "ctl" => cmdCtl(&a, &args[1..]),
    "detect" => {
      a.init(false);
      cmdDetect(&mut a)
    }
    "recover" => {
      makeDataDir(&data);
      logOpen(&a.path("jx.log"), 131072);
      a.c.dev = devDetect();
      a.c.eng = Engine::new(&a.path("journal"), &a.c.dev.bootId);
      println!("recovered={}", a.c.eng.recover());
      println!("downscaleRestored={}", a.ds.recover(&data));
      println!("refreshRestored={}", a.rf.recover(&data));
      0
    }
    "log" => {
      let lines = args.get(1).map(|s| atoi(s)).unwrap_or(200);
      print!("{}", logTail(&a.path("jx.log"), lines, 65536));
      0
    }
    "version" => {
      println!("{}", jxVersion);
      0
    }
    _ => {
      eprintln!("usage: jxdaemon [--root DIR] [--data DIR] run|ctl <cmd>|detect|recover|log [N]|version");
      2
    }
  }
}

fn main() {
  std::process::exit(run());
}
