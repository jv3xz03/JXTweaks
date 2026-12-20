/*
engine.c

By Jv3xz0

03-19-2000
*/

#include "jx.h"
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int endsWith(const char *s, const char *suf) {
  size_t a = strlen(s), b = strlen(suf);
  return a >= b && !strcmp(s + a - b, suf);
}

static int isService(const char *path) { return hasPrefix(path, "svc:"); }
static int isThermal(const char *path) { return hasPrefix(path, "thermal:"); }
static int isCommand(const char *path) { return isService(path) || isThermal(path); }

static int thermalStatus(char *out, size_t n) {
  static char dump[65536];
  char *av[] = { "dumpsys", "thermalservice", NULL };
  const char *held, *status;
  if (shRun(av, 3000, dump, sizeof dump) != 0 || !(held = strstr(dump, "IsStatusOverride: "))) return -1;
  if (hasPrefix(held + 18, "false")) {
    snprintf(out, n, "reset");
    return 0;
  }
  if (!(status = strstr(dump, "Thermal Status: "))) return -1;
  snprintf(out, n, "%d", atoi(status + 16));
  return 0;
}

static int thermalWrite(const char *val) {
  char *set[] = { "cmd", "thermalservice", "override-status", (char *)val, NULL };
  char *reset[] = { "cmd", "thermalservice", "reset", NULL };
  return shRun(strcmp(val, "reset") ? set : reset, 3000, NULL, 0) ? -EIO : 0;
}

static int serviceState(const char *name, char *out, size_t n) {
  char key[96];
  snprintf(key, sizeof key, "init.svc.%s", name);
  return propGet(key, out, n);
}

static int valWrite(const char *path, const char *val) {
  char *av[] = { NULL, NULL, NULL };
  char cur[valLen];
  if (isThermal(path)) return thermalWrite(val);
  if (!isService(path)) return fsWrite(path, val);
  av[0] = !strcmp(val, "running") ? "start" : "stop";
  av[1] = (char *)path + 4;
  if (shRun(av, 3000, NULL, 0) != 0) return -EIO;
  for (int i = 0; i < 20; i++) {
    if (!serviceState(path + 4, cur, sizeof cur) && !strcmp(cur, val)) break;
    usleep(50000);
  }
  return 0;
}

int engReadVal(const char *path, char *out, size_t n) {
  if (isService(path)) return serviceState(path + 4, out, n);
  if (isThermal(path)) return thermalStatus(out, n);
  if (fsRead(path, out, n) <= 0) return -1;
  if (endsWith(path, "/queue/scheduler") || endsWith(path, "/power_policy")) {
    char *l = strchr(out, '['), *r = l ? strchr(l, ']') : NULL;
    if (l && r) {
      memmove(out, l + 1, (size_t)(r - l - 1));
      out[r - l - 1] = 0;
    } else if (strchr(out, ' ')) {
      return -1;
    }
  }
  return (strchr(out, '\t') || strchr(out, '\n')) ? -1 : 0;
}

int valEq(const char *a, const char *b) {
  char *ea, *eb;
  double x = strtod(a, &ea), y = strtod(b, &eb);
  if (ea != a && eb != b && !*ea && !*eb) return fabs(x - y) < 1e-6;
  return !strcmp(a, b);
}

int engInit(Engine *e, const char *file, const char *bootId) {
  memset(e, 0, sizeof *e);
  snprintf(e->file, sizeof e->file, "%s", file);
  snprintf(e->bootId, sizeof e->bootId, "%s", bootId ? bootId : "");
  return 0;
}

static void engSave(Engine *e) {
  static int synced = -1;
  static char buf[maxEntries * 420 + 512];
  size_t n = 0;
  int active = 0;
  for (int i = 0; i < e->n; i++) active += e->e[i].active;
  if (!active && !e->dnd) {
    unlink(e->file);
    synced = -1;
    return;
  }
  n += (size_t)snprintf(buf + n, sizeof buf - n, "H\t%s\t%s\n", e->bootId, e->game);
  for (int i = 0; i < e->n; i++)
    if (e->e[i].active)
      n += (size_t)snprintf(buf + n, sizeof buf - n, "E\t%d\t%s\t%s\t%s\t%d\t%d\n", e->e[i].group, e->e[i].path,
                            e->e[i].orig, e->e[i].applied, e->e[i].blind, e->e[i].mode);
  if (e->dnd) n += (size_t)snprintf(buf + n, sizeof buf - n, "D\t%d\n", e->dndOrig);
  if (fsWriteAtomic(e->file, buf, synced != e->dnd)) logError("journal write failed: crash recovery degraded");
  else synced = e->dnd;
}

static void compact(Engine *e) {
  int k = 0;
  for (int i = 0; i < e->n; i++)
    if (e->e[i].active) e->e[k++] = e->e[i];
  e->n = k;
}

static int clampedFloor(const Entry *en, const char *cur);

int uclampEq(const char *path, const char *applied, const char *cur) {
  return endsWith(path, "uclamp.min") && !strcmp(cur, "max") && atof(applied) >= 99.99;
}

static int settled(const Entry *en, char *cur, size_t n) {
  for (int i = 0; i < 5; i++) {
    if (engReadVal(en->path, cur, n) >= 0 && (valEq(cur, en->applied) || clampedFloor(en, cur) || uclampEq(en->path, en->applied, cur))) return 1;
    if (i < 4) usleep(20000);
  }
  return 0;
}

static int clampedFloor(const Entry *en, const char *cur) {
  char path[pathLen], top[valLen], *at;
  if (!endsWith(en->path, "min_freq") || atof(cur) >= atof(en->applied)) return 0;
  snprintf(path, sizeof path, "%s", en->path);
  at = path + strlen(path) - strlen("min_freq");
  memcpy(at, "max", 3);
  return engReadVal(path, top, sizeof top) >= 0 && valEq(cur, top);
}

static void lockNode(const Entry *en) {
  if (en->mode >= 0) fsChmod(en->path, en->mode & ~0222);
}

static int restoreValue(const Entry *en) {
  char cur[valLen];
  if (en->blind) {
    int rc = valWrite(en->path, en->orig);
    if (rc < 0) {
      logError("restore failed %s: %s", en->path, strerror(-rc));
      return -1;
    }
    return 1;
  }
  if (engReadVal(en->path, cur, sizeof cur) < 0) {
    logError("restore failed %s: value unreadable", en->path);
    return -1;
  }
  if (valEq(cur, en->orig)) return 0;
  if (!valEq(cur, en->applied) && !clampedFloor(en, cur)) {
    logSuccess("restore skipped %s: changed externally to %s", en->path, cur);
    return 0;
  }
  {
    int rc = valWrite(en->path, en->orig);
    if (rc < 0) {
      logError("restore failed %s: %s", en->path, strerror(-rc));
      return -1;
    }
  }
  /* vendor nodes may update their readback asynchronously */
  for (int i = 0; i < 10; i++) {
    if (engReadVal(en->path, cur, sizeof cur) >= 0 && valEq(cur, en->orig)) return 1;
    if (i < 9) usleep(50000);
  }
  logError("restore verify failed %s: expected %s", en->path, en->orig);
  return -1;
}

static int restoreEntry(const Entry *en) {
  int rc = restoreValue(en);
  fsChmod(en->path, en->mode);
  return rc;
}

static int releaseWrite(const char *path, char *val, size_t n) {
  char list[valLen], *tok, *save = NULL;
  int rc = -EINVAL;
  snprintf(list, sizeof list, "%s", val);
  for (tok = strtok_r(list, "|", &save); tok; tok = strtok_r(NULL, "|", &save))
    if ((rc = valWrite(path, tok)) >= 0) {
      snprintf(val, n, "%s", tok);
      break;
    }
  return rc;
}

int engApplyGroup(Engine *e, int group, const Wr *w, int n, char *err, size_t errN) {
  int start = e->n, added = 0;
  for (int i = 0; i < n; i++)
    for (int j = 0; j < e->n; j++)
      if (e->e[j].active && !strcmp(e->e[j].path, w[i].path) && (!w[i].restore[0] || !strcmp(e->e[j].applied, w[i].val))) {
        snprintf(err, errN, "%s already owned by %s", w[i].path, groupNames[e->e[j].group]);
        return -1;
      }
  if (e->n + n > maxEntries) {
    snprintf(err, errN, "journal full");
    return -1;
  }
  for (int i = 0; i < n; i++) {
    char orig[valLen], *end;
    int blind = 0, readable, mode;
    Entry *en;
    readable = engReadVal(w[i].path, orig, sizeof orig) >= 0 && orig[0];
    if (w[i].restore[0] && !isService(w[i].path)) {
      if (readable) strtol(orig, &end, 10);
      if (!readable || endsWith(w[i].path, "_protect_stop") || (!endsWith(w[i].path, "/power_policy") && (end == orig || *end))) {
        if (!fsExists(w[i].path)) readable = 0;
        else {
          snprintf(orig, sizeof orig, "%s", w[i].restore);
          blind = readable = 1;
        }
      }
    }
    if (!readable) {
      snprintf(err, errN, "cannot read original value of %s", w[i].path);
      goto fail;
    }
    if (!blind && valEq(orig, w[i].val)) continue;
    mode = isCommand(w[i].path) ? -1 : fsMode(w[i].path);
    if (blind) {
      int rc = releaseWrite(w[i].path, orig, sizeof orig);
      if (rc < 0) {
        snprintf(err, errN, "%s rejects release value %s (%s), left untouched", w[i].path, orig, strerror(-rc));
        goto fail;
      }
      fsChmod(w[i].path, mode);
    }
    en = &e->e[e->n++];
    memset(en, 0, sizeof *en);
    snprintf(en->path, sizeof en->path, "%s", w[i].path);
    fsReal(en->real, sizeof en->real, w[i].path);
    snprintf(en->orig, sizeof en->orig, "%s", orig);
    snprintf(en->applied, sizeof en->applied, "%s", w[i].val);
    en->group = group;
    en->active = 1;
    en->blind = blind;
    en->mode = mode;
    added++;
  }
  if (!added) return 0;
  engSave(e);
  for (int k = start; k < e->n; k++) {
    char cur[valLen] = "";
    int rc = valWrite(e->e[k].path, e->e[k].applied);
    if (rc < 0) {
      snprintf(err, errN, "write %s failed: %s", e->e[k].path, strerror(-rc));
      goto fail;
    }
    if (!e->e[k].blind && !settled(&e->e[k], cur, sizeof cur)) {
      snprintf(err, errN, "%s rejected value %s (read %s)", e->e[k].path, e->e[k].applied, cur);
      if (cur[0]) snprintf(e->e[k].applied, sizeof e->e[k].applied, "%s", cur);
      goto fail;
    }
    lockNode(&e->e[k]);
  }
  return added;
fail:
  for (int k = start; k < e->n; k++) restoreEntry(&e->e[k]);
  e->n = start;
  engSave(e);
  return -1;
}

int engRevertGroup(Engine *e, int group) {
  int restored = 0;
  for (int i = 0; i < e->n; i++) {
    int rc;
    if (!e->e[i].active || e->e[i].group != group) continue;
    rc = restoreEntry(&e->e[i]);
    if (rc >= 0) {
      e->e[i].active = 0;
      restored += rc;
    }
  }
  compact(e);
  engSave(e);
  return restored;
}

int engReassert(Engine *e) {
  int n = 0;
  for (int i = 0; i < e->n; i++) {
    const Entry *en = &e->e[i];
    char cur[valLen];
    if (!en->active || en->blind || isThermal(en->path)) continue;
    if (en->mode >= 0 && (fsMode(en->path) & 0222) > 0) lockNode(en);
    if (engReadVal(en->path, cur, sizeof cur) < 0 || valEq(cur, en->applied) || clampedFloor(en, cur) || uclampEq(en->path, en->applied, cur)) continue;
    if (!valWrite(en->path, en->applied)) n++;
    lockNode(en);
  }
  return n;
}

int engBlindCount(const Engine *e) {
  int n = 0;
  for (int i = 0; i < e->n; i++) n += e->e[i].active && e->e[i].blind;
  return n;
}

int engActiveCount(const Engine *e) {
  int n = 0;
  for (int i = 0; i < e->n; i++) n += e->e[i].active;
  return n;
}

int engGroupActive(const Engine *e, int group) {
  for (int i = 0; i < e->n; i++)
    if (e->e[i].active && e->e[i].group == group) return 1;
  return 0;
}

int engRevertAll(Engine *e) {
  for (int attempt = 0; attempt < 3 && engActiveCount(e); attempt++) {
    for (int g = 0; g < gCount; g++) engRevertGroup(e, g);
    if (engActiveCount(e)) usleep(100000);
  }
  dndRestore(e);
  return engActiveCount(e);
}

int engRecover(Engine *e) {
  static char buf[maxEntries * 420 + 512];
  char *line, *save = NULL, boot[48] = "";
  int n = 0;
  if (fsReadReal(e->file, buf, sizeof buf) <= 0) return 0;
  for (line = strtok_r(buf, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
    char *f[7] = { 0 }, *s2 = NULL;
    int nf = 0;
    for (char *t = strtok_r(line, "\t", &s2); t && nf < 7; t = strtok_r(NULL, "\t", &s2)) f[nf++] = t;
    if (!nf) continue;
    if (f[0][0] == 'H' && nf >= 2) snprintf(boot, sizeof boot, "%s", f[1]);
    else if (f[0][0] == 'D' && nf >= 2) {
      e->dnd = 1;
      e->dndOrig = atoi(f[1]);
    } else if (f[0][0] == 'E' && nf >= 5 && e->n < maxEntries) {
      Entry *en = &e->e[e->n++];
      memset(en, 0, sizeof *en);
      en->group = atoi(f[1]);
      snprintf(en->path, sizeof en->path, "%s", f[2]);
      snprintf(en->orig, sizeof en->orig, "%s", f[3]);
      snprintf(en->applied, sizeof en->applied, "%s", f[4]);
      fsReal(en->real, sizeof en->real, en->path);
      en->blind = nf > 5 && atoi(f[5]) != 0;
      en->mode = nf > 6 ? atoi(f[6]) : -1;
      en->active = 1;
      n++;
    }
  }
  if (!e->bootId[0] || strcmp(boot, e->bootId)) {
    logSuccess("stale journal discarded: device rebooted since it was written");
    e->n = 0;
    e->dnd = 0;
    unlink(e->file);
    return 0;
  }
  logSuccess("journal recovery: %d entries from interrupted session", n);
  engRevertAll(e);
  return n;
}

void engPanicRestore(const Engine *e) {
  for (int i = 0; i < e->n; i++) {
    char cur[valLen + 16];
    const Entry *en = &e->e[i];
    ssize_t r;
    int fd;
    if (!en->active) continue;
    if (isThermal(en->path)) {
      if (!strcmp(en->orig, "reset") && fork() == 0) {
        execl("/system/bin/cmd", "cmd", "thermalservice", "reset", (char *)NULL);
        _exit(127);
      }
      continue;
    }
    if (isService(en->path)) {
      if (!strcmp(en->orig, "running") && fork() == 0) {
        execl("/system/bin/start", "start", en->path + 4, (char *)NULL);
        _exit(127);
      }
      continue;
    }
    if (en->mode >= 0) chmod(en->real, (mode_t)(en->mode | S_IWUSR));
    if (en->blind) {
      fd = open(en->real, O_WRONLY | O_TRUNC);
      if (fd < 0) continue;
      if (write(fd, en->orig, strlen(en->orig)) < 0) {
      }
      close(fd);
      continue;
    }
    fd = open(en->real, O_RDONLY);
    if (fd < 0) continue;
    r = read(fd, cur, sizeof cur - 1);
    close(fd);
    if (r <= 0) continue;
    cur[r] = 0;
    {
      char *s = cur, *end;
      size_t al = strlen(en->applied), ol = strlen(en->orig);
      if (*s == '[' || strchr(s, '[')) {
        s = strchr(s, '[') + 1;
        end = strchr(s, ']');
        if (!end) continue;
        *end = 0;
      } else {
        end = s + r;
        while (end > s && (end[-1] == '\n' || end[-1] == ' ')) end--;
        *end = 0;
      }
      if (strlen(s) != al || memcmp(s, en->applied, al)) continue;
      fd = open(en->real, O_WRONLY | O_TRUNC);
      if (fd < 0) continue;
      if (write(fd, en->orig, ol) < 0) {
      }
      close(fd);
    }
  }
}

static int zenMode(void) {
  char o[32];
  char *av[] = { "settings", "get", "global", "zen_mode", NULL };
  if (shRun(av, 2500, o, sizeof o) != 0) return -1;
  return (o[0] >= '0' && o[0] <= '9') ? atoi(o) : -1;
}

int dndApply(Engine *e) {
  char *av[] = { "cmd", "notification", "set_dnd", "priority", NULL };
  int cur = zenMode();
  if (cur < 0) { logError("DND unavailable: zen_mode unreadable"); return -1; }
  if (cur != 0) { logSuccess("DND already active (mode %d): left unchanged", cur); return 0; }
  shRun(av, 3000, NULL, 0);
  if (zenMode() != 1) { logError("DND apply failed: zen_mode did not change"); return -1; }
  e->dnd = 1;
  e->dndOrig = 0;
  engSave(e);
  logSuccess("DND enabled for %s", e->game);
  return 1;
}

int dndRestore(Engine *e) {
  int cur;
  char *av[] = { "cmd", "notification", "set_dnd", "off", NULL };
  if (!e->dnd) return 0;
  cur = zenMode();
  if (cur == 1) {
    shRun(av, 3000, NULL, 0);
    if (zenMode() != 0) { logError("DND restore failed: zen_mode still active"); return -1; }
    logSuccess("DND restored");
  } else {
    logSuccess("DND restore skipped: changed externally (mode %d)", cur);
  }
  e->dnd = 0;
  engSave(e);
  return 1;
}
