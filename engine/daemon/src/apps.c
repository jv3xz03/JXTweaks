/*
apps.c

By Jv3xz0
*/

#include "jx.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>

enum { maxMoved = 32, maxSkipped = 128, maxClose = 48, maxClosed = 64, maxCloses = 3, namesLen = 240, listLen = 4096, procsLen = 8192 };
enum { moderateSomePct = 5, highSomePct = 10, reliefFullPct = 1, criticalFullPct = 10, cachedAdjMin = 900, startAdjMin = 700, midCloseMb = 80, appUidMin = 10000, minCloseMb = 30, maxProtected = 4, maxGameCloses = 12, maxCompact = 8 };
static char closed[maxClosed][pkgLen];
static int closes[maxClosed], nClosed;
static int moved[maxMoved], nMoved, skipped[maxSkipped], nSkipped, boosted, oldNice;
static long oldIo;
static char protectedPkg[maxProtected][pkgLen];
static int nProtected, gameCloses;

static int listed(const char *list, const char *pkg) {
  size_t n = strlen(pkg);
  for (const char *p = list; (p = strstr(p, pkg)); p += n)
    if ((p == list || p[-1] == '\n') && (!p[n] || p[n] == '\n' || p[n] == '\r')) return 1;
  return 0;
}

static void readList(const Ctx *c, char *out, size_t n) {
  char path[256];
  snprintf(path, sizeof path, "%s/notifList.txt", c->dataDir);
  if (fsReadReal(path, out, n) <= 0) out[0] = 0;
}

static int isSkipped(long pid) {
  for (int i = 0; i < nSkipped; i++)
    if (skipped[i] == pid) return 1;
  return 0;
}

static long nextApp(char **p, char *pkg, size_t n, int useSkip) {
  while (**p) {
    char *e, path[48], cmd[pkgLen];
    long pid = strtol(*p, &e, 10);
    if (e == *p) return 0;
    *p = e + strspn(e, "\n");
    if (useSkip && isSkipped(pid)) continue;
    snprintf(path, sizeof path, "/proc/%ld/cmdline", pid);
    if (fsRead(path, cmd, sizeof cmd) <= 0) continue;
    cmd[strcspn(cmd, ":\n")] = 0;
    if (!strchr(cmd, '.') || !pkgValid(cmd)) continue;
    snprintf(pkg, n, "%s", cmd);
    return pid;
  }
  return 0;
}

static int cachedUser(long pid, int atStart) {
  char path[48], buf[4096], *p;
  snprintf(path, sizeof path, "/proc/%ld/oom_score_adj", pid);
  if (fsRead(path, buf, sizeof buf) <= 0 || strtol(buf, NULL, 10) < (atStart ? startAdjMin : cachedAdjMin)) return 0;
  snprintf(path, sizeof path, "/proc/%ld/status", pid);
  if (fsRead(path, buf, sizeof buf) <= 0) return 0;
  p = strstr(buf, "\nUid:");
  if (!p && !hasPrefix(buf, "Uid:")) return 0;
  p = p ? p + 5 : buf + 4;
  while (*p == ' ' || *p == '\t') p++;
  return strtol(p, NULL, 10) >= appUidMin;
}

static double memField(const char *text, const char *key) {
  const char *p = strstr(text, key);
  return p ? strtod(p + strlen(key), NULL) / 1024.0 : 0;
}

int memLevel(void) {
  char psi[256] = "";
  const char *p;
  double some = 0, full = 0;
  if (fsRead("/proc/pressure/memory", psi, sizeof psi) <= 0) return 0;
  sscanf(psi, "some avg10=%lf", &some);
  if ((p = strstr(psi, "full avg10="))) full = strtod(p + 11, NULL);
  if (full >= criticalFullPct) return 3;
  if (full >= reliefFullPct || some >= highSomePct) return 2;
  return some >= moderateSomePct;
}

int ioPressure(void) {
  char psi[256] = "";
  const char *p;
  double some = 0, full = 0;
  if (fsRead("/proc/pressure/io", psi, sizeof psi) <= 0) return 0;
  sscanf(psi, "some avg10=%lf", &some);
  if ((p = strstr(psi, "full avg10="))) full = strtod(p + 11, NULL);
  if (full >= reliefFullPct || some >= highSomePct) return 2;
  return some >= moderateSomePct;
}

int memLowRam(void) {
  char buf[1024];
  if (fsRead("/proc/meminfo", buf, sizeof buf) <= 0) return 0;
  return memField(buf, "MemTotal:") <= 4608;
}

static int closedSlot(const char *pkg) {
  for (int i = 0; i < nClosed; i++)
    if (!strcmp(closed[i], pkg)) return i;
  return -1;
}

static void countClose(const char *pkg) {
  int i = closedSlot(pkg);
  if (i < 0) {
    if (nClosed >= maxClosed) return;
    i = nClosed++;
    snprintf(closed[i], pkgLen, "%s", pkg);
    closes[i] = 0;
  }
  closes[i]++;
}

static void logClosed(char names[][pkgLen], int n, double avail, double total, const char *reason) {
  char text[namesLen] = "";
  size_t len = 0;
  for (int i = 0; i < n && len < sizeof text; i++)
    len += (size_t)snprintf(text + len, sizeof text - len, " %s", names[i]);
  logSuccess("%s (%.0f of %.0f MB free): closing %d background apps:%s", reason, avail, total, n, text);
}

static int memoryTight(double *avail, double *total, int atStart) {
  char buf[2048];
  double comfortable, hard;
  int lvl;
  if (fsRead("/proc/meminfo", buf, sizeof buf) <= 0) return 0;
  *total = memField(buf, "MemTotal:");
  *avail = memField(buf, "MemAvailable:");
  if (*total <= 0 || *avail <= 0) return 0;
  {
    double swapTotal = memField(buf, "SwapTotal:"), swapFree = memField(buf, "SwapFree:");
    if (swapTotal > 0 && swapFree < swapTotal * 0.15 && *avail < *total * 0.30) return 1;
  }
  if (*total <= 4608) {
    comfortable = *total * 0.20;
    hard = *total * 0.08;
    if (comfortable < 384) comfortable = 384;
    if (comfortable > 1024) comfortable = 1024;
    if (hard < 192) hard = 192;
    if (hard > 384) hard = 384;
  } else if (*total <= 8192) {
    comfortable = *total * 0.35;
    hard = *total * 0.18;
  } else {
    comfortable = 2048;
    hard = 1024;
  }
  if (*avail < hard) return 1;
  lvl = memLevel();
  if (lvl >= 2) return 1;
  if (*avail >= comfortable) return 0;
  if (lvl >= 1) return 1;
  if (!fsExists("/proc/pressure/memory")) return atStart;
  return atStart && *total <= 4608;
}

static const char *cgProcs(const char *group) {
  static char path[pathLen];
  snprintf(path, sizeof path, "%s/%s/cgroup.procs", cpusetDir(), group);
  return path;
}

static void protectOne(const char *text) {
  char pkg[pkgLen];
  size_t n = strcspn(text, "/ \t\r\n");
  if (nProtected >= maxProtected || !n || n >= sizeof pkg) return;
  memcpy(pkg, text, n);
  pkg[n] = 0;
  if (pkgValid(pkg)) snprintf(protectedPkg[nProtected++], pkgLen, "%s", pkg);
}

static void protectSystem(void) {
  char out[256], *last;
  char *home[] = { "cmd", "package", "resolve-activity", "--brief", "-a", "android.intent.action.MAIN", "-c", "android.intent.category.HOME", NULL };
  char *ime[] = { "settings", "get", "secure", "default_input_method", NULL };
  nProtected = 0;
  if (shRunLow(home, 3000, out, sizeof out) == 0) {
    trimEnd(out);
    last = strrchr(out, '\n');
    if (strchr(last ? last : out, '/')) protectOne(last ? last + 1 : out);
  }
  if (shRunLow(ime, 3000, out, sizeof out) == 0) {
    trimEnd(out);
    if (strchr(out, '/')) protectOne(out);
  }
}

static int isProtected(const char *pkg) {
  for (int i = 0; i < nProtected; i++)
    if (!strcmp(protectedPkg[i], pkg)) return 1;
  return 0;
}

static double rssMb(long pid) {
  char path[48], buf[96];
  long long size, rss;
  snprintf(path, sizeof path, "/proc/%ld/statm", pid);
  if (fsRead(path, buf, sizeof buf) <= 0 || sscanf(buf, "%lld %lld", &size, &rss) != 2) return -1;
  return (double)rss * (double)sysconf(_SC_PAGESIZE) / 1048576.0;
}

static int reclaimSupported(long pid) {
  char path[40];
  snprintf(path, sizeof path, "/proc/%ld/reclaim", pid);
  return fsExists(path);
}

static void compactApps(long *pids, int n, double *sizes) {
  char *av[maxCompact + 5] = { "sh", "-c", "for p; do echo all > /proc/$p/reclaim; sleep 1; done > /dev/null 2>&1 &", "sh" };
  char arg[maxCompact][16];
  double mb = 0;
  for (int i = 0; i < n; i++) {
    snprintf(arg[i], sizeof arg[i], "%ld", pids[i]);
    av[4 + i] = arg[i];
    mb += sizes[i];
  }
  av[4 + n] = NULL;
  if (!shRunLow(av, 3000, NULL, 0)) logSuccess("compacted %d cached apps (%.0f MB resident) without closing them", n, mb);
}

static void sweep(const Ctx *c, int atStart, int force) {
  static char list[listLen], buf[procsLen], names[maxClose][pkgLen];
  static double sizes[maxClose];
  static long pids[maxClose];
  char *av[maxClose + 5] = { "sh", "-c", "for p; do cmd activity kill \"$p\"; sleep 1; done > /dev/null 2>&1 &", "sh" };
  char *stop[] = { "am", "force-stop", "com.android.vending", NULL };
  char *p = buf, pkg[pkgLen];
  double avail = 0, total = 0;
  long pid;
  int n = 0, cap, low, again, kill;
  if (!c->plan.cleanup) return;
  if (!force && !memoryTight(&avail, &total, atStart)) {
    if (total > 0) logSuccess("memory sufficient (%.0f of %.0f MB free): background apps left alone", avail, total);
    return;
  }
  if (force) {
    MemInfo mi;
    if (memInfoRead(&mi)) {
      avail = (double)mi.availKb / 1024.0;
      total = (double)mi.totalKb / 1024.0;
    }
  }
  low = total > 0 && total <= 4608;
  cap = atStart ? (low ? 6 : 12) : (low ? 3 : 6);
  again = atStart ? maxCloses : (low ? 1 : maxCloses);
  if (!atStart && gameCloses >= maxGameCloses) return;
  if (!atStart && gameCloses + cap > maxGameCloses) cap = maxGameCloses - gameCloses;
  if (atStart) protectSystem();
  readList(c, list, sizeof list);
  if (fsRead(cgProcs("background"), buf, sizeof buf) <= 0) buf[0] = 0;
  while ((pid = nextApp(&p, pkg, sizeof pkg, 0))) {
    int slot, at, seen;
    double mb;
    if (!cachedUser(pid, atStart)) continue;
    slot = closedSlot(pkg);
    seen = listed(list, pkg) || isProtected(pkg) || !strcmp(pkg, c->ses.pkg) || (slot >= 0 && closes[slot] >= again);
    for (int i = 0; i < n && !seen; i++) seen = !strcmp(names[i], pkg);
    if (seen) continue;
    mb = rssMb(pid);
    if (mb >= 0 && mb < (atStart ? minCloseMb : midCloseMb)) continue;
    for (at = 0; at < n && sizes[at] >= mb; at++) {}
    if (at >= maxClose) continue;
    if (n == maxClose) n--;
    memmove(names[at + 1], names[at], (size_t)(n - at) * sizeof names[0]);
    memmove(sizes + at + 1, sizes + at, (size_t)(n - at) * sizeof sizes[0]);
    memmove(pids + at + 1, pids + at, (size_t)(n - at) * sizeof pids[0]);
    snprintf(names[at], pkgLen, "%s", pkg);
    sizes[at] = mb;
    pids[at] = pid;
    n++;
  }
  kill = n < cap ? n : cap;
  for (int i = 0; i < kill; i++) av[4 + i] = names[i];
  av[4 + kill] = NULL;
  if (kill && !shRunLow(av, 3000, NULL, 0)) {
    logClosed(names, kill, avail, total, force ? "high I/O pressure" : "low memory");
    if (!atStart) gameCloses += kill;
  }
  for (int i = 0; i < kill; i++) countClose(names[i]);
  if (atStart && low && n > kill) {
    long keep[maxCompact];
    double mbs[maxCompact];
    int k = 0;
    if (!reclaimSupported(pids[kill])) logSuccess("per-app reclaim is not supported by this kernel: cached apps are closed or left alone, never trimmed in place");
    else {
      for (int i = kill; i < n && k < maxCompact; i++)
        if (sizes[i] >= minCloseMb) {
          keep[k] = pids[i];
          mbs[k++] = sizes[i];
        }
      if (k) compactApps(keep, k, mbs);
    }
  }
  if (atStart && !listed(list, "com.android.vending") && !shRun(stop, 3000, NULL, 0)) logSuccess("Play Store stopped for this game");
}

void appsClean(const Ctx *c) { sweep(c, 1, 0); }

int appsRelieve(const Ctx *c) {
  double avail = 0, total = 0;
  int lvl;
  if (!c->plan.cleanup) return 0;
  lvl = memLevel();
  if (lvl >= 3 || !memoryTight(&avail, &total, 0)) return 0;
  sweep(c, 0, 0);
  return 1;
}

int appsRelieveIo(const Ctx *c) {
  if (!c->plan.cleanup || ioPressure() < 2 || memLevel() >= 3) return 0;
  sweep(c, 0, 1);
  return 1;
}

void appsKeep(const Ctx *c) {
  static char list[listLen], buf[procsLen];
  char *p = buf, pkg[pkgLen], val[24];
  long pid;
  readList(c, list, sizeof list);
  if (!list[0] || fsRead(cgProcs("background"), buf, sizeof buf) <= 0) return;
  while ((pid = nextApp(&p, pkg, sizeof pkg, 1))) {
    int known = 0;
    if (!listed(list, pkg)) {
      if (nSkipped < maxSkipped) skipped[nSkipped++] = (int)pid;
      continue;
    }
    snprintf(val, sizeof val, "%ld", pid);
    if (fsWrite(cgProcs("foreground"), val)) continue;
    for (int i = 0; i < nMoved; i++) known |= moved[i] == pid;
    if (!known && nMoved < maxMoved) moved[nMoved++] = (int)pid;
  }
}

void appsRelease(void) {
  char val[24];
  for (int i = 0; i < nMoved; i++) {
    snprintf(val, sizeof val, "%d", moved[i]);
    fsWrite(cgProcs("background"), val);
  }
  nMoved = nClosed = nSkipped = 0;
  nProtected = gameCloses = 0;
}

void appsUnboost(void) {
  if (!boosted) return;
  setpriority(PRIO_PROCESS, (id_t)boosted, oldNice);
  if (oldIo >= 0) syscall(SYS_ioprio_set, 1, boosted, oldIo);
  boosted = 0;
}

void appsBoost(const Ctx *c, int pid) {
  if (!c->plan.priority || pid <= 1 || pid == boosted) return;
  appsUnboost();
  errno = 0;
  oldNice = getpriority(PRIO_PROCESS, (id_t)pid);
  if (errno || setpriority(PRIO_PROCESS, (id_t)pid, -10)) return;
  oldIo = syscall(SYS_ioprio_get, 1, pid);
  syscall(SYS_ioprio_set, 1, pid, 2 << 13);
  boosted = pid;
  logSuccess("game process priority raised (nice -10, best-effort high io)");
}
