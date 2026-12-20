/*
main.c

By Jv3xz0

03-19-2000
*/

#include "jx.h"
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

static volatile sig_atomic_t stopFlag;
static Ctx ctx;
static int64_t startedAt;

static void onSignal(int sig) { (void)sig; stopFlag = 1; }
static void onFatal(int sig) {
  (void)sig;
  engPanicRestore(&ctx.eng);
  _exit(70);
}

static void cpuLive(Ctx *c) {
  int64_t now = nowMs();
  CpuStat cur;
  if (c->stT && now - c->stT < 300) return;
  if (cpuStatRead(&cur)) return;
  if (c->stT) cpuUtil(&c->stA, &cur, c->stUtil);
  else for (int i = 0; i < maxCpus; i++) c->stUtil[i] = NAN;
  c->stA = cur;
  c->stT = now;
}

static double psiAvg10(const char *path, const char *kind) {
  char b[256], *l, *t;
  if (fsReadRaw(path, b, sizeof b) <= 0 || !(l = strstr(b, kind)) || !(t = strstr(l, "avg10="))) return NAN;
  return atof(t + 6);
}

static double backgroundRssMb(void) {
  static char buf[8192];
  char *p = buf, *e, path[48], statm[96];
  double pages = 0;
  char procs[pathLen];
  snprintf(procs, sizeof procs, "%s/background/cgroup.procs", cpusetDir());
  if (fsRead(procs, buf, sizeof buf) <= 0) return NAN;
  for (long pid = strtol(p, &e, 10); e != p; pid = strtol(p, &e, 10)) {
    long long size, rss;
    snprintf(path, sizeof path, "/proc/%ld/statm", pid);
    if (fsRead(path, statm, sizeof statm) > 0 && sscanf(statm, "%lld %lld", &size, &rss) == 2) pages += (double)rss;
    p = e;
  }
  return pages * (double)sysconf(_SC_PAGESIZE) / 1048576.0;
}

static void paths(Ctx *c, char *buf, size_t n, const char *name) { snprintf(buf, n, "%s/%s", c->dataDir, name); }

static const char *phaseName(const Session *s) {
  if (!s->active) return "idle";
  switch (s->ph) {
    case phWarmup: return "warmup";
    case phBaseline: return "baseline";
    case phTrial: return "tuning";
    default: return "steady";
  }
}

static const char *verName(VerState v) {
  static const char *const n[] = { "none", "pending", "verified", "noGain", "notNeeded", "unavailable", "unverified", "locked", "maxLock", "applied" };
  return n[v];
}

static const char *verdictName(Verdict v) {
  static const char *const n[] = { "none", "improved", "neutral", "regressed", "inconclusive" };
  return n[v];
}

static void frameJson(Json *j, const char *key, const FrameStats *f) {
  jOpenObj(j, key);
  jBool(j, "ok", f->ok);
  jNum(j, "fps", f->ok ? f->fps : NAN, 1);
  jNum(j, "p50", f->ok ? f->p50 : NAN, 2);
  jNum(j, "p95", f->ok ? f->p95 : NAN, 2);
  jNum(j, "p99", f->ok ? f->p99 : NAN, 2);
  jNum(j, "jankPct", f->ok ? f->jankPct : NAN, 1);
  jNum(j, "bigJankPct", f->ok ? f->bigJankPct : NAN, 1);
  jInt(j, "freezes", f->freezes);
  jInt(j, "count", f->count);
  jNum(j, "periodMs", f->periodMs > 0 ? f->periodMs : NAN, 2);
  jCloseObj(j);
}

static char *statusJson(Ctx *c) {
  Json j;
  const Session *s = &c->ses;
  double u = 0, tc = thermCpu(&c->therm), tg = thermGpu(&c->therm), tb = thermBat(&c->therm);
  int nu = 0;
  long long ghz = gpuCurHz(&c->gpu);
  MemInfo mi;
  Zram z;
  char st[32];
  char *out;
  cpuLive(c);
  for (int i = 0; i < c->topo.nCpu; i++)
    if (!isnan(c->stUtil[i])) { u += c->stUtil[i]; nu++; }
  jInit(&j);
  jOpenObj(&j, NULL);
  jBool(&j, "running", 1);
  jOpenObj(&j, "daemon");
  jStr(&j, "version", jxVersion);
  jInt(&j, "pid", getpid());
  jInt(&j, "uptimeSec", (nowMs() - startedAt) / 1000);
  jStr(&j, "foregroundSource", c->fgSource);
  jBool(&j, "profileLoaded", c->plan.loaded);
  jBool(&j, "frameData", c->hasSf);
  jStr(&j, "frameSource", c->hasSf ? frameModeName() : "unavailable");
  jBool(&j, "pressureData", c->hasPsi);
  jBool(&j, "unverifiedMode", c->plan.unverified);
  jStr(&j, "family", c->plan.family);
  jCloseObj(&j);
  jOpenObj(&j, "device");
  jStr(&j, "brand", c->dev.brand);
  jStr(&j, "model", c->dev.model);
  jStr(&j, "android", c->dev.release);
  jInt(&j, "sdk", c->dev.sdk);
  jStr(&j, "kernel", c->dev.kernel);
  jStr(&j, "socVendor", socVendorName(c->dev.soc));
  jStr(&j, "socName", c->dev.socName);
  jStr(&j, "socPlatform", c->dev.socPlatform);
  jStr(&j, "gpuName", c->dev.gpuName);
  jStr(&j, "gpuVendor", c->dev.gpuVendor);
  jStr(&j, "hardware", c->dev.hardware);
  jCloseObj(&j);
  jOpenObj(&j, "cpu");
  jNum(&j, "utilPct", nu ? u / nu : NAN, 1);
  jNum(&j, "tempC", tc, 1);
  jBool(&j, "tempShared", c->therm.cpuShared);
  jOpenArr(&j, "clusters");
  for (int i = 0; i < c->topo.nPol; i++) {
    const Policy *p = &c->topo.pol[i];
    long long k = cpuCurKhz(p);
    jOpenObj(&j, NULL);
    jInt(&j, "id", p->id);
    jStr(&j, "role", cpuRoleName(p->role));
    jInt(&j, "cpus", p->nCpu);
    jInt(&j, "curKhz", k);
    jInt(&j, "maxKhz", p->maxKhz);
    jStr(&j, "governor", p->governor);
    jCloseObj(&j);
  }
  jCloseArr(&j);
  jOpenArr(&j, "cores");
  for (int i = 0; i < c->topo.nCpu; i++) {
    int pi = c->topo.cpuPol[i];
    jOpenObj(&j, NULL);
    jInt(&j, "id", i);
    jInt(&j, "cluster", pi >= 0 ? c->topo.pol[pi].id : -1);
    jStr(&j, "role", pi >= 0 ? cpuRoleName(c->topo.pol[pi].role) : "unknown");
    jNum(&j, "utilPct", c->stUtil[i], 1);
    jCloseObj(&j);
  }
  jCloseArr(&j);
  jCloseObj(&j);
  jOpenObj(&j, "gpu");
  jBool(&j, "control", c->gpu.ok);
  jNum(&j, "utilPct", gpuUtil(&c->gpu), 1);
  jInt(&j, "curHz", ghz);
  jInt(&j, "maxHz", c->gpu.maxHz);
  jNum(&j, "tempC", tg, 1);
  jBool(&j, "tempShared", c->therm.gpuShared);
  jCloseObj(&j);
  batStatus(&c->therm, st, sizeof st);
  jOpenObj(&j, "battery");
  jInt(&j, "levelPct", batLevel(&c->therm));
  jNum(&j, "tempC", tb, 1);
  jStr(&j, "status", st);
  jCloseObj(&j);
  jOpenObj(&j, "pressure");
  jNum(&j, "cpuPct", psiAvg10("/proc/pressure/cpu", "some"), 2);
  jNum(&j, "memoryPct", psiAvg10("/proc/pressure/memory", "some"), 2);
  jNum(&j, "memoryFullPct", psiAvg10("/proc/pressure/memory", "full"), 2);
  jNum(&j, "ioPct", psiAvg10("/proc/pressure/io", "some"), 2);
  jCloseObj(&j);
  memInfoRead(&mi);
  zramRead(&z);
  jOpenObj(&j, "memory");
  jNum(&j, "availMb", mi.ok ? (double)mi.availKb / 1024.0 : NAN, 0);
  jNum(&j, "totalMb", mi.ok ? (double)mi.totalKb / 1024.0 : NAN, 0);
  jNum(&j, "swapUsedMb", mi.ok ? (double)(mi.swapTotalKb - mi.swapFreeKb) / 1024.0 : NAN, 0);
  jNum(&j, "zramRatio", z.ok ? z.ratio : NAN, 2);
  jInt(&j, "level", memLevel());
  jNum(&j, "gameRssMb", s->gameRssKb > 0 ? (double)s->gameRssKb / 1024.0 : NAN, 0);
  jNum(&j, "gameSwapMb", s->gameRssKb > 0 ? (double)s->gameSwapKb / 1024.0 : NAN, 0);
  jNum(&j, "backgroundRssMb", backgroundRssMb(), 0);
  jNum(&j, "swapPagesPerSec", s->last.dt > 0 ? s->last.swapPages : NAN, 0);
  jNum(&j, "refaultsPerSec", s->last.dt > 0 ? s->last.refaults : NAN, 0);
  jNum(&j, "directScanPerSec", s->last.dt > 0 ? s->last.directScan : NAN, 0);
  jCloseObj(&j);
  jOpenObj(&j, "profile");
  jStr(&j, "active", engActiveCount(&c->eng) ? s->cfg.profile : "none");
  jStr(&j, "configured", s->active ? s->cfg.profile : "");
  jCloseObj(&j);
  jOpenObj(&j, "game");
  jStr(&j, "state", phaseName(s));
  jStr(&j, "package", s->active ? s->pkg : "");
  jStr(&j, "foreground", s->fgPkg);
  jInt(&j, "pid", s->active ? s->pid : 0);
  jStr(&j, "verification", verName(s->ver));
  jBool(&j, "locked", s->lockout);
  jStr(&j, "lockReason", s->lockWhy);
  jCloseObj(&j);
  jOpenObj(&j, "tweaks");
  jBool(&j, "applied", engActiveCount(&c->eng) > 0);
  jInt(&j, "entries", engActiveCount(&c->eng));
  jBool(&j, "dnd", c->eng.dnd);
  jBool(&j, "thermalOff", engGroupActive(&c->eng, gThermal));
  jBool(&j, "cutoff", s->active && s->cutoff);
  jInt(&j, "unverifiedWrites", engBlindCount(&c->eng));
  jOpenArr(&j, "groups");
  for (int g = 0; g < gCount; g++)
    if (engGroupActive(&c->eng, g)) {
      jOpenObj(&j, NULL);
      jStr(&j, "name", groupNames[g]);
      jCloseObj(&j);
    }
  jCloseArr(&j);
  jOpenArr(&j, "unsupported");
  for (int g = 0; g < gCount; g++)
    if (!c->supported[g]) {
      jOpenObj(&j, NULL);
      jStr(&j, "name", groupNames[g]);
      jStr(&j, "reason", c->why[g]);
      jCloseObj(&j);
    }
  jCloseArr(&j);
  jCloseObj(&j);
  dsStatusJson(&j, c);
  rfStatusJson(&j, c);
  jOpenObj(&j, "analysis");
  frameJson(&j, "baseline", &s->ref.fr);
  frameJson(&j, "latest", &s->last.fr);
  jBool(&j, "targetMet", anaTargetMet(c, &s->last));
  jOpenArr(&j, "findings");
  for (int f = 0; f < fnCount; f++)
    if (s->fnd.on[f]) {
      jOpenObj(&j, NULL);
      jStr(&j, "id", findingNames[f]);
      jNum(&j, "score", s->fnd.score[f], 1);
      jCloseObj(&j);
    }
  jCloseArr(&j);
  jOpenArr(&j, "trials");
  for (int i = 0; i < s->nRes; i++) {
    jOpenObj(&j, NULL);
    jStr(&j, "group", groupNames[s->res[i].group]);
    jStr(&j, "verdict", verdictName(s->res[i].v));
    jNum(&j, "p95Before", s->res[i].p95a, 2);
    jNum(&j, "p95After", s->res[i].p95b, 2);
    jNum(&j, "fpsBefore", s->res[i].fpsa, 1);
    jNum(&j, "fpsAfter", s->res[i].fpsb, 1);
    jStr(&j, "note", s->res[i].note);
    jCloseObj(&j);
  }
  jCloseArr(&j);
  jOpenArr(&j, "hotThreads");
  for (int i = 0; i < s->last.hotN; i++) {
    jOpenObj(&j, NULL);
    jStr(&j, "name", s->last.hot[i].comm);
    jNum(&j, "cpuPct", s->last.hot[i].cpuPct, 0);
    jNum(&j, "waitUs", s->last.hot[i].waitUs, 0);
    jNum(&j, "bigShare", s->last.hot[i].bigShare, 2);
    jCloseObj(&j);
  }
  jCloseArr(&j);
  jOpenObj(&j, "interference");
  jNum(&j, "backgroundCpuPct", s->last.dt > 0 ? s->last.bgCpuPct : NAN, 0);
  jNum(&j, "irqPerSec", s->last.irqPerSec, 0);
  jNum(&j, "irqSkew", s->last.irqSkew, 1);
  jStr(&j, "irqTop", s->last.irqTop);
  jCloseObj(&j);
  jCloseObj(&j);
  jCloseObj(&j);
  out = j.err ? NULL : j.b;
  if (!j.err) j.b = NULL;
  jFree(&j);
  return out;
}

static char *gamesJson(Ctx *c) {
  Json j;
  char *out;
  jInit(&j);
  jOpenObj(&j, NULL);
  jOpenArr(&j, "games");
  for (int i = 0; i < c->games.n; i++) {
    jOpenObj(&j, NULL);
    jStr(&j, "package", c->games.g[i].pkg);
    jBool(&j, "tweaks", c->games.g[i].tweaks);
    jBool(&j, "dnd", c->games.g[i].dnd);
    jStr(&j, "profile", c->games.g[i].profile);
    jBool(&j, "thermal", c->games.g[i].thermal);
    if (c->games.g[i].downscale) jInt(&j, "downscale", c->games.g[i].downscale);
    if (c->games.g[i].refresh) jInt(&j, "refresh", c->games.g[i].refresh);
    jCloseObj(&j);
  }
  jCloseArr(&j);
  jCloseObj(&j);
  out = j.err ? NULL : j.b;
  if (!j.err) j.b = NULL;
  jFree(&j);
  return out;
}

static void reload(Ctx *c) {
  char p[256];
  paths(c, p, sizeof p, "active.conf");
  if (planLoad(&c->plan, p)) logError("active profile missing or unreadable: tweaks disabled until JXProfiler runs");
  twProbe(c);
  paths(c, p, sizeof p, "games.conf");
  gamesLoad(&c->games, p);
  dsSync(c, nowMs());
  rfSync(c, nowMs());
}

static char *handle(const char *req, void *arg) {
  Ctx *c = arg;
  char cmd[16] = "", pkg[pkgLen] = "", prof[16] = "";
  int t = 0, d = 0, th = 0, ds = 0, rr = 0, n = sscanf(req, "%15s %95s %d %d %15s %d %d %d", cmd, pkg, &t, &d, prof, &th, &ds, &rr);
  if (!strcmp(cmd, "ping")) return strdup("pong\n");
  if (!strcmp(cmd, "status")) return statusJson(c);
  if (!strcmp(cmd, "games")) return gamesJson(c);
  if (!strcmp(cmd, "timeline")) return timelineText();
  if (!strcmp(cmd, "set") && n >= 4) {
    if (n >= 7 && !downscaleValid(ds)) return strdup("error: invalid downscale\n");
    if (n >= 8 && rr != 0 && !rfSupported(rr)) return strdup("error: unsupported refresh rate\n");
    if (gamesSet(&c->games, pkg, t != 0, d != 0, n >= 5 ? prof : "balanced", th != 0)) return strdup("error: invalid package or profile\n");
    if (n >= 7 && gamesSetDownscale(&c->games, pkg, ds)) return strdup("error: invalid package or downscale\n");
    if (n >= 8 && gamesSetRefresh(&c->games, pkg, rr)) return strdup("error: invalid package or refresh rate\n");
    sesSync(c, nowMs());
    dsSync(c, nowMs());
    rfSync(c, nowMs());
    return strdup("ok\n");
  }
  if (!strcmp(cmd, "reload")) {
    reload(c);
    return strdup("ok\n");
  }
  if (!strcmp(cmd, "stop")) {
    stopFlag = 1;
    return strdup("ok\n");
  }
  return strdup("error: unknown command\n");
}

static int argValue(int *argc, char **argv, const char *flag, char *out, size_t n) {
  for (int i = 1; i + 1 < *argc; i++)
    if (!strcmp(argv[i], flag)) {
      snprintf(out, n, "%s", argv[i + 1]);
      for (int k = i; k + 2 < *argc; k++) argv[k] = argv[k + 2];
      *argc -= 2;
      return 1;
    }
  return 0;
}

static void initCtx(Ctx *c, int writeLog) {
  char p[256], dir[sizeof c->dataDir];
  memcpy(dir, c->dataDir, sizeof dir);
  memset(c, 0, sizeof *c);
  memcpy(c->dataDir, dir, sizeof dir);
  planDefaults(&c->plan);
  if (writeLog) {
    paths(c, p, sizeof p, "jx.log");
    logOpen(p, 131072);
  }
  devDetect(&c->dev);
  cpuDiscover(&c->topo);
  gpuDiscover(&c->gpu);
  ioDiscover(&c->blk);
  thermDiscover(&c->therm);
}

static int cmdDetect(Ctx *c) {
  PsiSet ps;
  printf("version=%s\nsocVendor=%s\nsocName=%s\nsocPlatform=%s\nhardware=%s\ngpuName=%s\ngpuVendor=%s\nsdk=%d\n",
         jxVersion, socVendorName(c->dev.soc), c->dev.socName, c->dev.socPlatform, c->dev.hardware, c->dev.gpuName,
         c->dev.gpuVendor, c->dev.sdk);
  printf("cpuClusters=%d\n", c->topo.nPol);
  for (int i = 0; i < c->topo.nPol; i++)
    printf("cluster.%d=%s,cpus=%d,maxKhz=%lld\n", c->topo.pol[i].id, cpuRoleName(c->topo.pol[i].role),
           c->topo.pol[i].nCpu, c->topo.pol[i].maxKhz);
  twProbe(c);
  for (int g = 0; g < gCount; g++) {
    printf("cap.%s=%d\n", groupNames[g], c->supported[g]);
    if (!c->supported[g]) printf("capReason.%s=%s\n", groupNames[g], c->why[g]);
  }
  printf("cap.pressure=%d\ncap.gpuControl=%d\ncap.gpuUtil=%d\ncap.thermalCpu=%d\ncap.thermalGpu=%d\ncap.thermalBattery=%d\n",
         psiRead(&ps) > 0, c->gpu.ok, c->gpu.utilPath[0] != 0, c->therm.nCpu > 0, c->therm.nGpu > 0,
         c->therm.bat[0] != 0);
  printf("cap.frameSource=%d\n", frameProbe());
  return 0;
}

static int cmdCtl(Ctx *c, int argc, char **argv) {
  char sock[256], req[400] = "", out[65536];
  int n;
  for (int i = 2; i < argc; i++) {
    if (i > 2) strncat(req, " ", sizeof req - strlen(req) - 1);
    strncat(req, argv[i], sizeof req - strlen(req) - 1);
  }
  if (!req[0]) { fprintf(stderr, "usage: jxdaemon ctl <command>\n"); return 2; }
  paths(c, sock, sizeof sock, "jxd.sock");
  n = ipcRequest(sock, req, out, sizeof out, 6000);
  if (n < 0) {
    printf(hasPrefix(req, "status") ? "{\"running\":false}\n" : "error: daemon not running\n");
    return 1;
  }
  fputs(out, stdout);
  return 0;
}

static int cmdDaemon(Ctx *c) {
  char p[256], boot[8];
  int lockFd, lfd;
  mkdir(c->dataDir, 0700);
  chmod(c->dataDir, 0700);
  paths(c, p, sizeof p, "jxd.lock");
  lockFd = open(p, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
  if (lockFd < 0 || flock(lockFd, LOCK_EX | LOCK_NB) < 0) {
    fprintf(stderr, "jxdaemon already running\n");
    return 3;
  }
  if (!propGet("sys.boot_completed", boot, sizeof boot) && boot[0] != '1') {
    fprintf(stderr, "boot not completed: refusing to start\n");
    return 4;
  }
  initCtx(c, 1);
  startedAt = nowMs();
  paths(c, p, sizeof p, "journal");
  engInit(&c->eng, p, c->dev.bootId);
  engRecover(&c->eng);
  reload(c);
  sesInit(c);
  dsInit(c);
  rfInit(c);
  {
    PsiSet ps;
    c->hasPsi = psiRead(&ps) > 0;
  }
  if (!c->hasPsi) logError("pressure stall information unavailable: CPU, memory and I/O stall analysis disabled");
  c->hasSf = frameProbe();
  if (!c->hasSf) logError("SurfaceFlinger unavailable: frame pacing cannot be measured");
  cpuLive(c);
  signal(SIGTERM, onSignal);
  signal(SIGINT, onSignal);
  signal(SIGHUP, onSignal);
  signal(SIGSEGV, onFatal);
  signal(SIGBUS, onFatal);
  signal(SIGABRT, onFatal);
  signal(SIGFPE, onFatal);
  paths(c, p, sizeof p, "jxd.sock");
  lfd = ipcListen(p);
  if (lfd < 0) { logError("IPC socket failed: %s", strerror(errno)); return 5; }
  logSuccess("daemon started %s (%s %s, %d clusters)", jxVersion, socVendorName(c->dev.soc), c->dev.socName, c->topo.nPol);
  {
    int64_t next = nowMs(), guardAt = 0;
    enum { guardGapMs = 100 };
    while (!stopFlag) {
      int64_t now = nowMs();
      int wait = next > now ? (int)(next - now) : 0;
      struct pollfd pf[2] = { { lfd, POLLIN, 0 }, { -1, POLLIN, 0 } };
      guardSync(&c->eng);
      if (now >= guardAt) pf[1].fd = guardFd();
      else if (wait > guardGapMs) wait = guardGapMs;
      if (wait > 1000) wait = 1000;
      if (poll(pf, 2, wait) > 0) {
        if (pf[0].revents & POLLIN) ipcServeOne(lfd, handle, c);
        if (pf[1].revents & POLLIN) {
          guardDrain();
          if (c->ses.active) c->ses.overrides += engReassert(&c->eng);
          guardDrain();
          guardAt = nowMs() + guardGapMs;
        }
      }
      if (stopFlag) break;
      now = nowMs();
      if (now >= next) {
        cpuLive(c);
        next = now + sesTick(c, now);
      }
    }
  }
  sesStop(c, "daemon stopping");
  engRevertAll(&c->eng);
  dsShutdown(c);
  rfShutdown(c);
  close(lfd);
  unlink(p);
  logSuccess("daemon stopped cleanly");
  return 0;
}

int main(int argc, char **argv) {
  char root[200] = "", data[200] = "/data/adb/jxtweaks", p[256];
  const char *cmd;
  argValue(&argc, argv, "--root", root, sizeof root);
  argValue(&argc, argv, "--data", data, sizeof data);
  fsSetRoot(root);
  snprintf(ctx.dataDir, sizeof ctx.dataDir, "%s", data);
  cmd = argc > 1 ? argv[1] : "";
  if (!strcmp(cmd, "run")) return cmdDaemon(&ctx);
  if (!strcmp(cmd, "ctl")) return cmdCtl(&ctx, argc, argv);
  if (!strcmp(cmd, "detect")) {
    initCtx(&ctx, 0);
    return cmdDetect(&ctx);
  }
  if (!strcmp(cmd, "recover")) {
    mkdir(data, 0700);
    paths(&ctx, p, sizeof p, "jx.log");
    logOpen(p, 131072);
    devDetect(&ctx.dev);
    paths(&ctx, p, sizeof p, "journal");
    engInit(&ctx.eng, p, ctx.dev.bootId);
    printf("recovered=%d\n", engRecover(&ctx.eng));
    printf("downscaleRestored=%d\n", dsRecover(&ctx));
    printf("refreshRestored=%d\n", rfRecover(&ctx));
    return 0;
  }
  if (!strcmp(cmd, "log")) {
    static char out[65536];
    paths(&ctx, p, sizeof p, "jx.log");
    logTail(p, argc > 2 ? atoi(argv[2]) : 200, out, sizeof out);
    fputs(out, stdout);
    return 0;
  }
  if (!strcmp(cmd, "version")) {
    printf("%s\n", jxVersion);
    return 0;
  }
  fprintf(stderr, "usage: jxdaemon [--root DIR] [--data DIR] run|ctl <cmd>|detect|recover|log [N]|version\n");
  return 2;
}
