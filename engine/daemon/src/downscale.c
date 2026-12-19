/*
downscale.c

By Jv3xz0
*/

#include "jx.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

enum { maxTok = 24, tokLen = 8, graceMs = 90000, probeRetryMs = 60000, restoreRetryMs = 30000, restoreTries = 5, exitMisses = 8, outLen = 8192 };

typedef enum { dsIdle, dsArmed, dsRunning, dsFailed, dsPending } DsState;
typedef enum { synNone, synLegacy, synSet, synSetMode } Syntax;

static struct {
  int avail, nAllowed, hasDisable, allowed[maxTok];
  Syntax syn;
  char tok[maxTok][tokLen], listVerb[16], reason[96];
  int64_t probedAt;
} cfg;

static struct {
  DsState st;
  char pkg[pkgLen], failPkg[pkgLen], reason[96];
  int pct, pid, baseHad, seen, missed, retries, failPct;
  int64_t armedAt, nextRetry;
} S;

static char recPath[320];
static const char *const stateNames[] = { "idle", "armed", "running", "failed", "pending" };

void dsReset(void) {
  memset(&cfg, 0, sizeof cfg);
  memset(&S, 0, sizeof S);
  recPath[0] = 0;
}

int dsAvailable(void) { return cfg.avail; }

static int findCi(const char *hay, const char *needle, const char **at) {
  size_t n = strlen(needle);
  for (const char *p = hay; *p; p++) {
    size_t i = 0;
    while (i < n && p[i] && tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i])) i++;
    if (i == n) { *at = p; return 1; }
  }
  return 0;
}

static void firstLine(const char *text, char *out, size_t n) {
  size_t i = 0;
  while (*text && isspace((unsigned char)*text)) text++;
  for (; text[i] && text[i] != '\n' && text[i] != '\r' && i + 1 < n; i++) out[i] = text[i];
  out[i] = 0;
}

static void parseAllowed(const char *list) {
  char tok[32];
  size_t t = 0;
  cfg.nAllowed = cfg.hasDisable = 0;
  for (const char *p = list;; p++) {
    if (*p == '|' || *p == ']' || !*p) {
      tok[t] = 0;
      if (!strcmp(tok, "disable")) cfg.hasDisable = 1;
      else if (t) {
        char *e;
        double v = strtod(tok, &e);
        int h = (int)lround(v * 100.0);
        if (!*e && h > 0 && h < 100 && downscaleValid(h) && cfg.nAllowed < maxTok) {
          snprintf(cfg.tok[cfg.nAllowed], tokLen, "%s", tok);
          cfg.allowed[cfg.nAllowed++] = h;
        }
      }
      t = 0;
      if (*p == ']' || !*p) break;
    } else if (!isspace((unsigned char)*p) && t + 1 < sizeof tok) tok[t++] = *p;
  }
}

static void probe(void) {
  static char out[outLen];
  char *av[] = { "cmd", "game", "help", NULL };
  const char *at;
  int rc;
  memset(&cfg, 0, sizeof cfg);
  cfg.probedAt = nowMs();
  out[0] = 0;
  rc = shRun(av, 4000, out, sizeof out);
  if (!out[0] || findCi(out, "Can't find service", &at) || findCi(out, "Unknown service", &at) ||
      (rc != 0 && !findCi(out, "Game manager", &at) && !findCi(out, "downscale", &at))) {
    snprintf(cfg.reason, sizeof cfg.reason, "GameManager service not available on this device");
    return;
  }
  if (findCi(out, "--downscale [", &at)) {
    cfg.syn = findCi(out, "set --mode", &at) ? synSetMode : synSet;
    findCi(out, "--downscale [", &at);
    parseAllowed(at + 13);
  } else if (findCi(out, "downscale [", &at)) {
    cfg.syn = synLegacy;
    snprintf(cfg.reason, sizeof cfg.reason, "Android 12 GameManager cannot report its config, so scaling cannot be verified");
    return;
  } else {
    snprintf(cfg.reason, sizeof cfg.reason, "This Android build has no GameManager downscale command");
    return;
  }
  if (!cfg.nAllowed) {
    cfg.syn = synNone;
    snprintf(cfg.reason, sizeof cfg.reason, "GameManager reported no usable scale values");
    return;
  }
  snprintf(cfg.listVerb, sizeof cfg.listVerb, "%s", findCi(out, "list-configs", &at) ? "list-configs" : "list");
  cfg.avail = 1;
}

static const char *tokenFor(int pct) {
  for (int i = 0; i < cfg.nAllowed; i++)
    if (cfg.allowed[i] == pct) return cfg.tok[i];
  return NULL;
}

static int downscaleSupported(int pct) {
  for (int i = 0; i < cfg.nAllowed; i++)
    if (cfg.allowed[i] == pct) return 1;
  return 0;
}

static int parseScalings(const char *t, double *out, int max) {
  int n = 0;
  const char *p = t, *at;
  while (n < max && findCi(p, "scaling", &at)) {
    char *e;
    double v;
    p = at + 7;
    while (*p == ':' || *p == '=' || *p == ' ' || *p == '\t' || *p == '"') p++;
    v = strtod(p, &e);
    if (e != p) { out[n++] = v; p = e; }
  }
  return n;
}

static int listScalings(const char *pkg, double *out, int max) {
  static char text[outLen];
  char *av[] = { "cmd", "game", cfg.listVerb, (char *)pkg, NULL };
  if (shRun(av, 4000, text, sizeof text) != 0) return -1;
  return parseScalings(text, out, max);
}

static int has(const double *v, int n, int pct) {
  for (int i = 0; i < n; i++)
    if (fabs(v[i] - pct / 100.0) < 0.0005) return 1;
  return 0;
}

static int runCmd(const char *pkg, int pct, int restore, char *msg, size_t msgN) {
  static char out[outLen];
  const char *tok = restore ? "disable" : tokenFor(pct);
  char *a2[] = { "cmd", "game", "set", "--downscale", (char *)tok, (char *)pkg, NULL };
  char *a3[] = { "cmd", "game", "set", "--mode", "performance", "--downscale", (char *)tok, (char *)pkg, NULL };
  char *a4[] = { "cmd", "game", "reset", (char *)pkg, NULL };
  char *const *av = cfg.syn == synSet ? a2 : (restore ? a4 : a3);
  int rc;
  msg[0] = 0;
  if (!tok && !restore) return -1;
  if (restore && !cfg.hasDisable) av = a4;
  rc = shRun(av, 5000, out, sizeof out);
  if (rc != 0) firstLine(out, msg, msgN);
  return rc;
}

static void saveRec(const char *pkg, int pct, int baseHad) {
  char buf[160];
  if (!recPath[0]) return;
  snprintf(buf, sizeof buf, "%s %d %d\n", pkg, pct, baseHad);
  fsWriteAtomic(recPath, buf, 1);
}

static void dropRec(void) {
  if (recPath[0]) unlink(recPath);
}

static void pctText(char *out, size_t n, int pct) { snprintf(out, n, "%d.%02dx", pct / 100, pct % 100); }

static int applyCfg(const char *pkg, int pct, int *baseHad, char *why, size_t whyN) {
  double before[16], after[16];
  char msg[96], px[12];
  int nb, na, rc;
  pctText(px, sizeof px, pct);
  if (!tokenFor(pct)) {
    snprintf(why, whyN, "%s is not accepted by this device (accepts %d.%02dx to %d.%02dx)", px, cfg.allowed[0] / 100,
             cfg.allowed[0] % 100, cfg.allowed[cfg.nAllowed - 1] / 100, cfg.allowed[cfg.nAllowed - 1] % 100);
    logError("downscale %s: %s", pkg, why);
    return 0;
  }
  nb = listScalings(pkg, before, 16);
  *baseHad = nb > 0 && has(before, nb, pct);
  saveRec(pkg, pct, *baseHad);
  rc = runCmd(pkg, pct, 0, msg, sizeof msg);
  if (rc != 0) {
    snprintf(why, whyN, "GameManager rejected %s%s%s", px, msg[0] ? ": " : "", msg);
    logError("downscale %s: %s", pkg, why);
    dropRec();
    return 0;
  }
  na = listScalings(pkg, after, 16);
  if (na > 0 && has(after, na, pct)) return 1;
  snprintf(why, whyN, na < 0 ? "%s accepted but GameManager cannot list configs, not verified"
                              : "%s accepted but not visible in GameManager config (is the app a game?)", px);
  logError("downscale %s: %s", pkg, why);
  {
    int rr = runCmd(pkg, pct, 1, msg, sizeof msg);
    if (rr == 0) dropRec();
  }
  return 0;
}

static int restoreCfg(const char *pkg, int pct, int baseHad) {
  double v[16];
  char msg[96], px[12];
  int rc, n;
  pctText(px, sizeof px, pct);
  rc = runCmd(pkg, pct, 1, msg, sizeof msg);
  if (rc != 0) {
    logError("downscale %s: restore to 1.00x failed%s%s", pkg, msg[0] ? ": " : "", msg);
    return 0;
  }
  n = listScalings(pkg, v, 16);
  if (n >= 0 && !has(v, n, pct)) {
    logSuccess("downscale %s: restored to 1.00x (verified, %s no longer set)", pkg, px);
    return 1;
  }
  if (n < 0 || baseHad) {
    logSuccess("downscale %s: restore command accepted, not verified (%s)", pkg,
               n < 0 ? "GameManager cannot list configs" : "same value exists in stock config");
    return 2;
  }
  logError("downscale %s: restore command accepted but %s is still set", pkg, px);
  return 0;
}

static void stopGame(const char *pkg) {
  char *av[] = { "am", "force-stop", (char *)pkg, NULL };
  if (shRun(av, 5000, NULL, 0)) logError("downscale %s: could not stop the game, relaunch it manually", pkg);
}

static void fail(const char *pkg, int pct, const char *why) {
  S.st = dsFailed;
  S.missed = 0;
  S.failPct = pct;
  snprintf(S.failPkg, sizeof S.failPkg, "%s", pkg);
  snprintf(S.reason, sizeof S.reason, "%s", why);
}

static void toIdle(void) {
  S.st = dsIdle;
  S.seen = S.missed = S.pid = 0;
  S.pkg[0] = S.reason[0] = 0;
  S.pct = 0;
}

static void finishRestore(int64_t now) {
  int r = restoreCfg(S.pkg, S.pct, S.baseHad);
  if (r) { dropRec(); toIdle(); return; }
  S.st = dsPending;
  S.retries = 0;
  S.nextRetry = now + restoreRetryMs;
  snprintf(S.reason, sizeof S.reason, "restore failed, retrying");
}

static void retryPending(int64_t now) {
  if (now < S.nextRetry) return;
  if (restoreCfg(S.pkg, S.pct, S.baseHad)) { dropRec(); toIdle(); return; }
  if (++S.retries >= restoreTries) {
    logError("downscale %s: restore failed %d times, config left in place, will retry when the daemon next starts", S.pkg, restoreTries);
    toIdle();
    return;
  }
  S.nextRetry = now + restoreRetryMs;
}

static void startApply(Ctx *c, const FgApp *w, int pct, int64_t now) {
  char why[96], px[12];
  (void)c;
  if (!cfg.avail && now - cfg.probedAt >= probeRetryMs) probe();
  if (!cfg.avail) {
    logError("downscale %s: %s", w->pkg, cfg.reason[0] ? cfg.reason : "not available");
    fail(w->pkg, pct, cfg.reason[0] ? cfg.reason : "Not available on this device");
    return;
  }
  why[0] = 0;
  if (!applyCfg(w->pkg, pct, &S.baseHad, why, sizeof why)) {
    fail(w->pkg, pct, why);
    return;
  }
  pctText(px, sizeof px, pct);
  logSuccess("downscale %s: %s set and verified in GameManager, stopping the game so it relaunches scaled", w->pkg, px);
  snprintf(S.pkg, sizeof S.pkg, "%s", w->pkg);
  S.pct = pct;
  S.pid = w->pid;
  S.st = dsArmed;
  S.armedAt = now;
  S.missed = 0;
  stopGame(w->pkg);
}

static const FgApp *pickWant(Ctx *c, const Fg *fg, int *pct) {
  for (int i = 0; i < fg->n; i++) {
    const Game *g;
    if (fg->app[i].adj > 0) continue;
    g = gamesFind(&c->games, fg->app[i].pkg);
    if (g && g->downscale > 0 && g->downscale < 100) {
      if (!cfg.avail || !downscaleSupported(g->downscale)) {
        logError("downscale %s: configured %d%% not supported by GameManager, clearing", g->pkg, g->downscale);
        gamesSetDownscale(&c->games, g->pkg, 0);
        continue;
      }
      *pct = g->downscale;
      return &fg->app[i];
    }
  }
  return NULL;
}

void dsTick(Ctx *c, const Fg *fg, int64_t now) {
  int pct = 0;
  const FgApp *w = pickWant(c, fg, &pct);
  if (S.st == dsPending) {
    retryPending(now);
    if (S.st == dsPending) return;
  }
  switch (S.st) {
    case dsIdle:
      if (!w) { S.seen = 0; return; }
      if (++S.seen < 2) return;
      S.seen = 0;
      startApply(c, w, pct, now);
      return;
    case dsFailed:
      if (w && !strcmp(w->pkg, S.failPkg) && pct == S.failPct) { S.missed = 0; return; }
      if (++S.missed >= exitMisses) toIdle();
      return;
    case dsArmed:
      if (w && !strcmp(w->pkg, S.pkg)) {
        if (w->pid != S.pid) { S.st = dsRunning; S.pid = w->pid; S.missed = 0; logSuccess("downscale %s: game relaunched with %d.%02dx", S.pkg, S.pct / 100, S.pct % 100); }
        return;
      }
      if (w || now - S.armedAt >= graceMs) {
        logSuccess("downscale %s: %s", S.pkg, w ? "another game started" : "game was not relaunched in time");
        finishRestore(now);
      }
      return;
    case dsRunning:
      if (w && !strcmp(w->pkg, S.pkg)) { S.missed = 0; S.pid = w->pid; return; }
      if (w || ++S.missed >= exitMisses) {
        logSuccess("downscale %s: %s", S.pkg, w ? "another game started" : "game left the foreground");
        finishRestore(now);
      }
      return;
    default: return;
  }
}

void dsSync(Ctx *c, int64_t now) {
  const Game *g;
  int want, wasRunning;
  char why[96] = "";
  if (S.st == dsIdle || S.st == dsPending) return;
  if (S.st == dsFailed) {
    g = gamesFind(&c->games, S.failPkg);
    if (!g || g->downscale != S.failPct) toIdle();
    return;
  }
  g = gamesFind(&c->games, S.pkg);
  want = g ? g->downscale : 0;
  if (want == S.pct) return;
  wasRunning = S.st == dsRunning;
  if (want == 0 || want >= 100) {
    char off[pkgLen];
    snprintf(off, sizeof off, "%s", S.pkg);
    logSuccess("downscale %s: turned off", off);
    finishRestore(now);
    if (S.st == dsIdle && wasRunning) stopGame(off);
    return;
  }
  if (!applyCfg(S.pkg, want, &S.baseHad, why, sizeof why)) {
    char old[pkgLen];
    snprintf(old, sizeof old, "%s", S.pkg);
    finishRestore(now);
    if (S.st == dsIdle) fail(old, want, why);
    return;
  }
  S.pct = want;
  logSuccess("downscale %s: changed to %d.%02dx and verified%s", S.pkg, want / 100, want % 100, wasRunning ? ", stopping the game" : "");
  S.st = dsArmed;
  S.armedAt = now;
  S.missed = 0;
  if (wasRunning) stopGame(S.pkg);
}

void dsShutdown(Ctx *c) {
  (void)c;
  if (S.st == dsArmed || S.st == dsRunning || S.st == dsPending) {
    if (restoreCfg(S.pkg, S.pct, S.baseHad)) dropRec();
    else logError("downscale %s: restore failed at shutdown, config left in place, will retry when the daemon next starts", S.pkg);
    toIdle();
  }
}

static int readRec(char *pkg, size_t n, int *pct, int *baseHad) {
  char buf[200], p[pkgLen];
  if (!recPath[0] || fsReadReal(recPath, buf, sizeof buf) <= 0) return 0;
  if (sscanf(buf, "%95s %d %d", p, pct, baseHad) != 3 || !pkgValid(p) || *pct <= 0 || *pct >= 100) { dropRec(); return 0; }
  snprintf(pkg, n, "%s", p);
  return 1;
}

int dsRecover(Ctx *c) {
  char pkg[pkgLen];
  int pct, baseHad;
  snprintf(recPath, sizeof recPath, "%s/downscale.applied", c->dataDir);
  if (!readRec(pkg, sizeof pkg, &pct, &baseHad)) return 0;
  if (!cfg.probedAt) probe();
  if (!cfg.avail) {
    logError("downscale %s: recovery needs GameManager but %s, config left in place", pkg, cfg.reason);
    return -1;
  }
  logSuccess("downscale recovery: %s was left at %d.%02dx by an earlier session", pkg, pct / 100, pct % 100);
  if (restoreCfg(pkg, pct, baseHad)) { dropRec(); return 1; }
  snprintf(S.pkg, sizeof S.pkg, "%s", pkg);
  S.pct = pct;
  S.baseHad = baseHad;
  S.st = dsPending;
  S.nextRetry = nowMs() + restoreRetryMs;
  snprintf(S.reason, sizeof S.reason, "restore failed, retrying");
  return -1;
}

void dsInit(Ctx *c) {
  memset(&S, 0, sizeof S);
  snprintf(recPath, sizeof recPath, "%s/downscale.applied", c->dataDir);
  probe();
  if (cfg.avail) logSuccess("downscale available (%s): accepts %d.%02dx to %d.%02dx", cfg.syn == synSet ? "set" : "set --mode",
                            cfg.allowed[0] / 100, cfg.allowed[0] % 100, cfg.allowed[cfg.nAllowed - 1] / 100, cfg.allowed[cfg.nAllowed - 1] % 100);
  else logSuccess("downscale unavailable: %s", cfg.reason);
  dsRecover(c);
}

void dsStatusJson(Json *j, const Ctx *c) {
  (void)c;
  jOpenObj(j, "downscale");
  jBool(j, "available", cfg.avail);
  jStr(j, "state", stateNames[S.st]);
  jStr(j, "package", S.st == dsFailed ? S.failPkg : S.pkg);
  jInt(j, "percent", S.st == dsFailed ? S.failPct : S.pct);
  jStr(j, "reason", S.st == dsFailed || S.st == dsPending ? S.reason : (cfg.avail ? "" : cfg.reason));
  jInt(j, "min", cfg.nAllowed ? cfg.allowed[0] : 0);
  jInt(j, "max", cfg.nAllowed ? cfg.allowed[cfg.nAllowed - 1] : 0);
  jCloseObj(j);
}
