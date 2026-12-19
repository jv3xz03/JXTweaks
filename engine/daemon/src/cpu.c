/*
cpu.c

By Jv3xz0

03-19-2000
*/

#include "jx.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const roleNames[] = { "little", "mid", "big", "prime", "uniform" };
enum { roleLittle, roleMid, roleBig, rolePrime, roleUniform };

const char *cpuRoleName(int r) { return roleNames[r >= 0 && r <= roleUniform ? r : roleUniform]; }

int cpuIsBig(const CpuTopo *t, int cpu) {
  int pi;
  if (cpu < 0 || cpu >= maxCpus) return 0;
  pi = t->cpuPol[cpu];
  if (pi < 0) return 0;
  return t->pol[pi].role == roleBig || t->pol[pi].role == rolePrime || t->pol[pi].role == roleUniform;
}

static void assignRoles(CpuTopo *t) {
  int order[maxPolicies], n = t->nPol;
  int useCap = 1;
  for (int i = 0; i < n; i++) {
    order[i] = i;
    if (!t->pol[i].hasCap) useCap = 0;
  }
  for (int i = 1; i < n; i++) {
    int k = order[i], j = i - 1;
    double kv = useCap ? t->pol[k].capacity : (double)t->pol[k].maxKhz;
    while (j >= 0 && (useCap ? t->pol[order[j]].capacity : (double)t->pol[order[j]].maxKhz) > kv) {
      order[j + 1] = order[j];
      j--;
    }
    order[j + 1] = k;
  }
  for (int r = 0; r < n; r++) {
    Policy *p = &t->pol[order[r]];
    int topSmall = t->pol[order[n - 1]].nCpu <= 2;
    if (n == 1) p->role = roleUniform;
    else if (r == 0) p->role = roleLittle;
    else if (r == n - 1) p->role = topSmall && n >= 3 ? rolePrime : roleBig;
    else if (r == n - 2 && topSmall) p->role = roleBig;
    else p->role = roleMid;
    if (n == 2 && r == 1) p->role = roleBig;
  }
}

static void readFreqList(Policy *p) {
  char path[pathLen + 48], buf[1024];
  double v[maxFreqs];
  int n;
  snprintf(path, sizeof path, "%s/scaling_available_frequencies", p->dir);
  if (fsReadRaw(path, buf, sizeof buf) > 0 && (n = parseNums(buf, v, maxFreqs)) > 0) {
    for (int i = 0; i < n; i++) p->freqs[i] = (long long)v[i];
    p->nFreq = n;
  } else {
    Tis t;
    if (cpuTisRead(p, &t) > 0)
      for (int i = 0; i < t.n && i < maxFreqs; i++) p->freqs[p->nFreq++] = t.f[i];
  }
  for (int i = 1; i < p->nFreq; i++) {
    long long k = p->freqs[i];
    int j = i - 1;
    while (j >= 0 && p->freqs[j] > k) { p->freqs[j + 1] = p->freqs[j]; j--; }
    p->freqs[j + 1] = k;
  }
}

long long cpuTopKhz(const Policy *p) {
  char path[pathLen + 48];
  double hw;
  long long top = 0;
  snprintf(path, sizeof path, "%s/cpuinfo_max_freq", p->dir);
  if (fsReadNum(path, &hw) || hw <= 0) hw = (double)p->maxKhz;
  for (int i = 0; i < p->nFreq; i++)
    if (p->freqs[i] > top && (double)p->freqs[i] <= hw) top = p->freqs[i];
  return top ? top : (long long)hw;
}

static int rateRank(const char *n) {
  size_t l = strlen(n);
  if (!strcmp(n, "up_rate_limit_us")) return 3;
  if (!strcmp(n, "rate_limit_us")) return 2;
  return l > 13 && !strcmp(n + l - 13, "rate_limit_us") && !hasPrefix(n, "down") ? 1 : 0;
}

static void rateNoteAdd(char *note, size_t n, const char *name) {
  size_t l = strlen(note);
  if (l + strlen(name) + 3 >= n) return;
  snprintf(note + l, n - l, "%s%s", l ? ", " : "", name);
}

static void findRate(Policy *p) {
  char dirs[4][pathLen + 24], names[64][64], tunables[48] = "";
  int nd = 0, found = 0, bestRank = 0, seen = 0;
  snprintf(dirs[nd++], sizeof dirs[0], "%s/%s", p->dir, p->governor);
  snprintf(dirs[nd++], sizeof dirs[0], "%s/schedutil", p->dir);
  snprintf(dirs[nd++], sizeof dirs[0], "%s/sugov_ext", p->dir);
  snprintf(dirs[nd++], sizeof dirs[0], "/sys/devices/system/cpu/cpufreq/%s", p->governor);
  for (int d = 0; d < nd && !found; d++) {
    int dup = 0, n;
    for (int k = 0; k < d; k++)
      if (!strcmp(dirs[k], dirs[d])) dup = 1;
    if (dup || !fsExists(dirs[d])) continue;
    n = fsList(dirs[d], names, 64);
    seen = 1;
    for (int i = 0; i < n; i++) {
      int r = rateRank(names[i]);
      if (r > bestRank) {
        bestRank = r;
        snprintf(p->rateDir, sizeof p->rateDir, "%s", dirs[d]);
        snprintf(p->rateFile, sizeof p->rateFile, "%s", names[i]);
      } else if (!r && i < 12) {
        rateNoteAdd(tunables, sizeof tunables, names[i]);
      }
    }
    if (bestRank) found = 1;
  }
  if (found) return;
  p->rateDir[0] = p->rateFile[0] = 0;
  snprintf(p->rateNote, sizeof p->rateNote, "%s%s", seen ? "found: " : "no tunables directory", seen ? (tunables[0] ? tunables : "none") : "");
}

static int addPolicy(CpuTopo *t, const char *dir, int id, int dedupe) {
  Policy *p = &t->pol[t->nPol];
  char path[pathLen + 48], buf[256];
  double v[maxCpus], cap;
  int nc;
  memset(p, 0, sizeof *p);
  p->id = id;
  snprintf(p->dir, sizeof p->dir, "%s", dir);
  snprintf(path, sizeof path, "%s/related_cpus", p->dir);
  if (fsRead(path, buf, sizeof buf) <= 0) {
    snprintf(path, sizeof path, "%s/affected_cpus", p->dir);
    if (fsRead(path, buf, sizeof buf) <= 0) return 0;
  }
  nc = parseNums(buf, v, maxCpus);
  for (int k = 0; k < nc; k++)
    if (v[k] >= 0 && v[k] < maxCpus) p->cpus[p->nCpu++] = (int)v[k];
  if (!p->nCpu) return 0;
  if (dedupe) {
    for (int k = 0; k < p->nCpu; k++)
      if (t->cpuPol[p->cpus[k]] >= 0) return 0;
    p->id = p->cpus[0];
  }
  snprintf(path, sizeof path, "%s/cpuinfo_max_freq", p->dir);
  if (fsReadNum(path, &cap) || cap <= 0) {
    snprintf(path, sizeof path, "%s/scaling_max_freq", p->dir);
    if (fsReadNum(path, &cap) || cap <= 0) {
      logError("cpufreq %s: max frequency unreadable, cluster skipped", p->dir);
      return 0;
    }
  }
  p->maxKhz = (long long)cap;
  snprintf(path, sizeof path, "%s/cpuinfo_min_freq", p->dir);
  if (fsReadNum(path, &cap)) {
    snprintf(path, sizeof path, "%s/scaling_min_freq", p->dir);
    p->minKhz = fsReadNum(path, &cap) ? 0 : (long long)cap;
  } else p->minKhz = (long long)cap;
  snprintf(path, sizeof path, "%s/scaling_governor", p->dir);
  fsRead(path, p->governor, sizeof p->governor);
  snprintf(path, sizeof path, "/sys/devices/system/cpu/cpu%d/cpu_capacity", p->cpus[0]);
  if (fsReadNum(path, &p->capacity) == 0 && p->capacity > 0) p->hasCap = 1;
  readFreqList(p);
  p->maxKhz = cpuTopKhz(p);
  if (p->governor[0]) findRate(p);
  for (int k = 0; k < p->nCpu; k++) {
    t->cpuPol[p->cpus[k]] = t->nPol;
    if (p->cpus[k] + 1 > t->nCpu) t->nCpu = p->cpus[k] + 1;
  }
  t->nPol++;
  return 1;
}

int cpuDiscover(CpuTopo *t) {
  char names[64][64];
  int n;
  memset(t, 0, sizeof *t);
  for (int i = 0; i < maxCpus; i++) t->cpuPol[i] = -1;
  n = fsList("/sys/devices/system/cpu/cpufreq", names, 24);
  for (int i = 0; i < n && t->nPol < maxPolicies; i++) {
    char dir[pathLen];
    if (!hasPrefix(names[i], "policy")) continue;
    snprintf(dir, sizeof dir, "/sys/devices/system/cpu/cpufreq/%s", names[i]);
    addPolicy(t, dir, atoi(names[i] + 6), 0);
  }
  if (!t->nPol) {
    n = fsList("/sys/devices/system/cpu", names, 64);
    for (int i = 0; i < n && t->nPol < maxPolicies; i++) {
      char dir[pathLen];
      if (strncmp(names[i], "cpu", 3) || !isdigit((unsigned char)names[i][3])) continue;
      snprintf(dir, sizeof dir, "/sys/devices/system/cpu/%s/cpufreq", names[i]);
      if (!fsExists(dir)) continue;
      addPolicy(t, dir, atoi(names[i] + 3), 1);
    }
  }
  if (!t->nPol) logError("cpufreq policies not found: CPU tweaks and DVFS analysis unavailable");
  else assignRoles(t);
  return t->nPol;
}

int cpuStatRead(CpuStat *s) {
  char rp[512], line[512];
  FILE *f;
  memset(s, 0, sizeof *s);
  if (fsReal(rp, sizeof rp, "/proc/stat")) return -1;
  f = fopen(rp, "r");
  if (!f) return -1;
  while (fgets(line, sizeof line, f)) {
    unsigned long long v[8] = { 0 };
    int id;
    if (strncmp(line, "cpu", 3)) break;
    if (!isdigit((unsigned char)line[3])) continue;
    if (sscanf(line, "cpu%d %llu %llu %llu %llu %llu %llu %llu %llu", &id, &v[0], &v[1], &v[2], &v[3], &v[4],
               &v[5], &v[6], &v[7]) < 5 || id < 0 || id >= maxCpus)
      continue;
    s->busy[id] = v[0] + v[1] + v[2] + v[5] + v[6] + v[7];
    s->total[id] = s->busy[id] + v[3] + v[4];
    if (id + 1 > s->n) s->n = id + 1;
  }
  fclose(f);
  return s->n ? 0 : -1;
}

void cpuUtil(const CpuStat *a, const CpuStat *b, double out[maxCpus]) {
  for (int i = 0; i < maxCpus; i++) {
    unsigned long long dt = b->total[i] - a->total[i];
    out[i] = (dt > 0 && b->total[i] >= a->total[i]) ? 100.0 * (double)(b->busy[i] - a->busy[i]) / (double)dt : NAN;
  }
}

long long cpuCurKhz(const Policy *p) {
  char path[pathLen + 48];
  double v;
  snprintf(path, sizeof path, "%s/scaling_cur_freq", p->dir);
  if (fsReadNum(path, &v) == 0) return (long long)v;
  snprintf(path, sizeof path, "%s/cpuinfo_cur_freq", p->dir);
  return fsReadNum(path, &v) == 0 ? (long long)v : -1;
}

int cpuTisRead(const Policy *p, Tis *t) {
  char path[pathLen + 48], buf[2048], *line, *save = NULL;
  t->n = 0;
  snprintf(path, sizeof path, "%s/stats/time_in_state", p->dir);
  if (fsReadRaw(path, buf, sizeof buf) <= 0) return 0;
  for (line = strtok_r(buf, "\n", &save); line && t->n < maxFreqs; line = strtok_r(NULL, "\n", &save)) {
    long long f;
    unsigned long long tm;
    if (sscanf(line, "%lld %llu", &f, &tm) == 2) {
      t->f[t->n] = f;
      t->t[t->n++] = tm;
    }
  }
  return t->n;
}

double cpuTisAvgKhz(const Tis *a, const Tis *b) {
  double w = 0, tot = 0;
  if (!a->n || a->n != b->n) return NAN;
  for (int i = 0; i < a->n; i++) {
    double dt = (double)(b->t[i] - a->t[i]);
    if (b->t[i] < a->t[i]) return NAN;
    w += dt * (double)a->f[i];
    tot += dt;
  }
  return tot > 0 ? w / tot : NAN;
}

static int statFields(const char *buf, char *comm, size_t cn, char *scratch, size_t sn, char **tok, int maxTok) {
  const char *lp = strchr(buf, '('), *rp = strrchr(buf, ')');
  char *save = NULL, *t;
  int n = 0;
  if (!lp || !rp || rp < lp) return 0;
  snprintf(comm, cn, "%.*s", (int)(rp - lp - 1), lp + 1);
  snprintf(scratch, sn, "%s", rp + 1);
  for (t = strtok_r(scratch, " \n", &save); t && n < maxTok; t = strtok_r(NULL, " \n", &save)) tok[n++] = t;
  return n;
}

int thrRead(int pid, ThrSnap *s) {
  static char names[maxThr][64];
  char path[96], buf[1024], scratch[1024], comm[32], *tok[64];
  int n;
  s->n = 0;
  snprintf(path, sizeof path, "/proc/%d/task", pid);
  n = fsList(path, names, maxThr);
  for (int i = 0; i < n; i++) {
    Thr *t = &s->t[s->n];
    int nt;
    snprintf(path, sizeof path, "/proc/%d/task/%s/stat", pid, names[i]);
    if (fsReadRaw(path, buf, sizeof buf) <= 0) continue;
    nt = statFields(buf, comm, sizeof comm, scratch, sizeof scratch, tok, 64);
    if (nt < 37) continue;
    memset(t, 0, sizeof *t);
    t->tid = atoi(names[i]);
    snprintf(t->comm, sizeof t->comm, "%.15s", comm);
    t->ticks = strtoull(tok[11], NULL, 10) + strtoull(tok[12], NULL, 10);
    t->cpu = atoi(tok[36]);
    snprintf(path, sizeof path, "/proc/%d/task/%s/schedstat", pid, names[i]);
    if (fsReadRaw(path, buf, sizeof buf) > 0) {
      unsigned long long run, wait, sl;
      if (sscanf(buf, "%llu %llu %llu", &run, &wait, &sl) == 3) {
        t->waitNs = wait;
        t->slices = sl;
      }
    }
    s->n++;
  }
  return s->n;
}

void thrPlaceSample(int pid, PlaceAcc *acc, const CpuTopo *topo) {
  static char names[maxThr][64];
  char path[96], buf[1024], scratch[1024], comm[32], *tok[64];
  int n;
  snprintf(path, sizeof path, "/proc/%d/task", pid);
  n = fsList(path, names, maxThr);
  for (int i = 0; i < n; i++) {
    int tid = atoi(names[i]), k = -1;
    snprintf(path, sizeof path, "/proc/%d/task/%s/stat", pid, names[i]);
    if (fsReadRaw(path, buf, sizeof buf) <= 0) continue;
    if (statFields(buf, comm, sizeof comm, scratch, sizeof scratch, tok, 64) < 37) continue;
    for (int j = 0; j < acc->n; j++)
      if (acc->tid[j] == tid) { k = j; break; }
    if (k < 0) {
      if (acc->n >= maxThr) continue;
      k = acc->n++;
      acc->tid[k] = tid;
      acc->hits[k] = acc->big[k] = 0;
    }
    acc->hits[k]++;
    if (cpuIsBig(topo, atoi(tok[36]))) acc->big[k]++;
  }
}

int procScan(Proc *out, int max) {
  static char names[maxProcs][64];
  char path[64], buf[1024], scratch[1024], comm[32], *tok[64];
  int n = fsList("/proc", names, maxProcs), cnt = 0;
  for (int i = 0; i < n && cnt < max; i++) {
    if (!isdigit((unsigned char)names[i][0])) continue;
    snprintf(path, sizeof path, "/proc/%s/stat", names[i]);
    if (fsReadRaw(path, buf, sizeof buf) <= 0) continue;
    if (statFields(buf, comm, sizeof comm, scratch, sizeof scratch, tok, 64) < 13) continue;
    out[cnt].pid = atoi(names[i]);
    snprintf(out[cnt].comm, sizeof out[cnt].comm, "%.15s", comm);
    out[cnt].ticks = strtoull(tok[11], NULL, 10) + strtoull(tok[12], NULL, 10);
    cnt++;
  }
  return cnt;
}
