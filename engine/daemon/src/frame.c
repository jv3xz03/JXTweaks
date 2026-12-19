/*
frame.c

By Jv3xz0

03-19-2000
*/

#include "jx.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

FrameSrc frameSource = frameSampleSf;

enum { maxLayers = 12 };
static int statsMode, statsArmed, statsBroken, statsDry;

void frameAccReset(FrameAcc *a) {
  a->n = 0;
  a->last = 0;
  a->misses = 0;
  a->fails = 0;
  a->mode = 0;
  a->layersSeen = 0;
  a->periodMs = 0;
  a->layer[0] = 0;
  a->histTotal = 0;
  a->histStart = a->histEnd = 0;
  memset(a->hist, 0, sizeof a->hist);
}

void frameSessionReset(void) {
  statsMode = statsBroken = statsDry = 0;
}

const char *frameModeName(void) {
  if (statsBroken) return "unavailable";
  return statsMode ? "timestats" : "latency";
}

static void statsCmd(const char *a, const char *b) {
  char *av[] = { "dumpsys", "SurfaceFlinger", "--timestats", (char *)a, (char *)b, NULL };
  statsArmed = shRun(av, 3000, NULL, 0) == 0 && b && !strcmp(b, "-enable");
}

void frameBegin(FrameAcc *a) {
  if (frameSource != frameSampleSf || !statsMode || statsBroken) return;
  statsCmd("-clear", "-enable");
  if (!statsArmed) {
    statsBroken = 1;
    logError("SurfaceFlinger timestats could not be enabled: frame data unavailable");
    return;
  }
  a->mode = 1;
  a->histStart = nowMs();
}

void frameSessionEnd(void) {
  if (!statsArmed) return;
  statsCmd("-disable", NULL);
  statsArmed = 0;
}

void frameEnd(const char *pkg, FrameAcc *a) {
  static char out[1048576];
  char *av[] = { "dumpsys", "SurfaceFlinger", "--timestats", "-dump", NULL };
  if (frameSource != frameSampleSf) return;
  if (a->mode == 1) {
    a->histEnd = nowMs();
    if (shRun(av, 4000, out, sizeof out) == 0 && frameParseTimeStats(out, pkg, a->hist, histBins, &a->histTotal) > 0) {
      statsDry = 0;
      return;
    }
    a->histTotal = 0;
    if (++statsDry == 3) logError("SurfaceFlinger timestats listed no frames for %s in 3 windows: is the game rendering?", pkg);
    return;
  }
  if (a->n == 0 && !statsMode && !statsBroken) {
    statsMode = 1;
    logSuccess("frame source: --latency gave no frames for %s (%d matching layers), switching to timestats", pkg, a->layersSeen);
  }
}

int frameParseTimeStats(const char *text, const char *pkg, unsigned *bins, int nBins, unsigned *total) {
  const char *p = text;
  unsigned best[histBins] = { 0 }, bestSum = 0;
  int matched = 0;
  memset(bins, 0, (size_t)nBins * sizeof *bins);
  *total = 0;
  while ((p = strstr(p, "layerName = ")) != NULL) {
    const char *eol = strchr(p, '\n'), *blockEnd, *h;
    char name[200];
    unsigned t[histBins] = { 0 }, sum = 0;
    size_t nl = eol ? (size_t)(eol - (p + 12)) : strlen(p + 12);
    snprintf(name, sizeof name, "%.*s", (int)(nl < sizeof name - 1 ? nl : sizeof name - 1), p + 12);
    blockEnd = strstr(p + 12, "layerName = ");
    h = strstr(p, "present2present histogram is as below:");
    p += 12;
    if (!strstr(name, pkg) || hasText(name, "Background") || hasText(name, "Splash")) continue;
    if (!h || (blockEnd && h > blockEnd) || !(h = strchr(h, '\n'))) continue;
    for (h++; *h && *h != '\n';) {
      int ms, used = 0;
      unsigned cnt;
      if (sscanf(h, "%dms=%u%n", &ms, &cnt, &used) == 2 && used > 0) {
        ms = ms < 0 ? 0 : (ms >= histBins ? histBins - 1 : ms);
        t[ms] += cnt;
        sum += cnt;
        h += used;
      } else {
        h++;
      }
    }
    matched++;
    if (sum > bestSum) {
      bestSum = sum;
      memcpy(best, t, sizeof best);
    }
  }
  if (!bestSum) return 0;
  for (int i = 0; i < nBins && i < histBins; i++) bins[i] = best[i];
  *total = bestSum;
  return matched;
}

int frameParseLatency(const char *text, int64_t *ts, int max, double *periodMs) {
  char *e;
  const char *p = text;
  long long period = strtoll(p, &e, 10);
  int n = 0;
  if (e == p || period <= 0) return -1;
  *periodMs = (double)period / 1e6;
  while ((p = strchr(p, '\n')) && n < max) {
    long long a, b, c;
    p++;
    if (sscanf(p, "%lld %lld %lld", &a, &b, &c) == 3 && a > 0 && b > 0 && b < 9000000000000000000LL)
      ts[n++] = b;
  }
  return n;
}

static int appendNew(FrameAcc *acc, const int64_t *ts, int n) {
  int added = 0;
  for (int i = 0; i < n && acc->n < maxFrames; i++)
    if (ts[i] > acc->last) {
      acc->ts[acc->n++] = ts[i];
      acc->last = ts[i];
      added++;
    }
  return added;
}

static int latencyOf(const char *layer, int64_t *ts, double *period) {
  static char out[24576];
  char *av[] = { "dumpsys", "SurfaceFlinger", "--latency", (char *)layer, NULL };
  if (shRunLow(av, 2500, out, sizeof out) != 0) return -1;
  return frameParseLatency(out, ts, 160, period);
}

static void unwrapLayer(char *line) {
  static const char *const ends[] = { " parentId=", " relativeParentId=", " z=", " layerStack=", NULL };
  const char *tag = "RequestedLayerState{";
  char *cut = NULL;
  if (!hasPrefix(line, tag)) return;
  memmove(line, line + strlen(tag), strlen(line + strlen(tag)) + 1);
  for (int i = 0; ends[i]; i++) {
    char *p = strstr(line, ends[i]);
    if (p && (!cut || p < cut)) cut = p;
  }
  if (!cut) cut = strrchr(line, '}');
  if (cut) *cut = 0;
}

static int pickLayer(const char *pkg, FrameAcc *acc) {
  static char out[262144];
  char *av[] = { "dumpsys", "SurfaceFlinger", "--list", NULL };
  char *line, *save = NULL, cand[maxLayers][160];
  int nc = 0, best = -1, bestN = -1;
  int64_t deadline = nowMs() + 6000;
  if (shRunLow(av, 3000, out, sizeof out) != 0) return -1;
  for (line = strtok_r(out, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
    int surface, at;
    trimEnd(line);
    if (!strstr(line, pkg) || strstr(line, "Background") || strstr(line, "Splash")) continue;
    unwrapLayer(line);
    surface = strstr(line, "SurfaceView") != NULL;
    if (nc == maxLayers) {
      if (!surface) continue;
      nc--;
    }
    at = surface ? 0 : nc;
    memmove(cand[at + 1], cand[at], (size_t)(nc - at) * sizeof cand[0]);
    snprintf(cand[at], sizeof cand[0], "%s", line);
    nc++;
  }
  acc->layersSeen = nc;
  for (int i = 0; i < nc && nowMs() < deadline; i++) {
    int64_t ts[160];
    double per;
    int n = latencyOf(cand[i], ts, &per);
    if (n > bestN) { bestN = n; best = i; }
    if (n > 60) break;
  }
  if (best < 0 || bestN < 1) return -1;
  snprintf(acc->layer, sizeof acc->layer, "%s", cand[best]);
  return 0;
}

static void forgetLayer(FrameAcc *acc) {
  acc->layer[0] = 0;
  acc->misses = 0;
}

int frameSampleSf(const char *pkg, FrameAcc *acc) {
  int64_t ts[160];
  double per;
  int n;
  if (acc->mode == 1) return -1;
  if (!acc->layer[0]) {
    if (acc->misses > 0) {
      acc->misses--;
      return -1;
    }
    if (pickLayer(pkg, acc)) {
      acc->fails++;
      acc->misses = acc->fails < 4 ? 3 : (acc->fails < 7 ? 12 : 40);
      return -1;
    }
    acc->fails = 0;
  }
  n = latencyOf(acc->layer, ts, &per);
  if (n < 0) {
    if (++acc->misses > 8) forgetLayer(acc);
    return -1;
  }
  if (per > 0) acc->periodMs = per;
  if (appendNew(acc, ts, n) == 0) {
    if (++acc->misses > 10) forgetLayer(acc);
  } else {
    acc->misses = 0;
  }
  return n;
}

int frameProbe(void) {
  char out[512];
  char *av[] = { "dumpsys", "SurfaceFlinger", "--list", NULL };
  return shRun(av, 3000, out, sizeof out) == 0 && out[0];
}

static int cmpDouble(const void *a, const void *b) {
  double x = *(const double *)a, y = *(const double *)b;
  return (x > y) - (x < y);
}

static double pct(const double *s, int n, double p) {
  double idx = p * (double)(n - 1);
  int lo = (int)idx;
  double fr = idx - lo;
  return lo + 1 < n ? s[lo] * (1 - fr) + s[lo + 1] * fr : s[lo];
}

static double histPct(const unsigned *h, unsigned total, double p) {
  double want = p * (double)total;
  unsigned long long run = 0;
  for (int i = 0; i < histBins; i++) {
    run += h[i];
    if (run > 0 && (double)run >= want) return (double)i;
  }
  return (double)(histBins - 1);
}

static double jankLim(double period) {
  double target = 1000.0 / 60;
  if (period <= 0) period = target;
  return (ceil(target / period - 0.1) + 0.5) * period;
}

static void histStats(const FrameAcc *a, FrameStats *o) {
  double sum = 0, span = (double)(a->histEnd - a->histStart) / 1000.0, lim;
  unsigned total = 0, jank = 0, big = 0;
  for (int i = 0; i < histBins; i++) {
    total += a->hist[i];
    sum += (double)i * a->hist[i];
    if (a->hist[i]) o->maxMs = (double)i;
    if (i >= 250) o->freezes += (int)a->hist[i];
  }
  if (total < 3 || span <= 0) return;
  o->count = (int)total + 1;
  o->fps = (double)total / span;
  o->avgMs = sum / total;
  o->p50 = histPct(a->hist, total, 0.5);
  o->p90 = histPct(a->hist, total, 0.9);
  o->p95 = histPct(a->hist, total, 0.95);
  o->p99 = histPct(a->hist, total, 0.99);
  lim = jankLim(a->periodMs);
  for (int i = 0; i < histBins; i++) {
    if (i > lim) jank += a->hist[i];
    if (i > lim + 1000.0 / 60) big += a->hist[i];
  }
  o->jankPct = 100.0 * jank / total;
  o->bigJankPct = 100.0 * big / total;
  o->ok = 1;
}

void frameStatsCompute(const FrameAcc *a, FrameStats *o) {
  static double iv[maxFrames];
  int n = 0;
  double sum = 0, span;
  memset(o, 0, sizeof *o);
  o->periodMs = a->periodMs;
  if (a->n < 3) {
    histStats(a, o);
    return;
  }
  for (int i = 1; i < a->n; i++) {
    double d = (double)(a->ts[i] - a->ts[i - 1]) / 1e6;
    if (d <= 0) continue;
    iv[n++] = d;
    sum += d;
    if (d >= 250.0) o->freezes++;
  }
  if (n < 2) return;
  span = (double)(a->ts[a->n - 1] - a->ts[0]) / 1e9;
  qsort(iv, (size_t)n, sizeof iv[0], cmpDouble);
  o->count = n + 1;
  o->fps = span > 0 ? (double)n / span : 0;
  o->avgMs = sum / n;
  o->p50 = pct(iv, n, 0.5);
  o->p90 = pct(iv, n, 0.9);
  o->p95 = pct(iv, n, 0.95);
  o->p99 = pct(iv, n, 0.99);
  o->maxMs = iv[n - 1];
  for (int i = 0; i < n; i++) {
    if (iv[i] > jankLim(a->periodMs)) o->jankPct += 1;
    if (iv[i] > jankLim(a->periodMs) + 1000.0 / 60) o->bigJankPct += 1;
  }
  o->jankPct = 100.0 * o->jankPct / n;
  o->bigJankPct = 100.0 * o->bigJankPct / n;
  o->ok = 1;
}
