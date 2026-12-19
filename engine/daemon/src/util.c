/*
util.c

By Jv3xz0

03-19-2000
*/

#include "jx.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#ifdef __ANDROID__
#include <sys/system_properties.h>
#endif
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static char rootDir[200];
static char logPath[256];
static long logMax = 131072;
static char lastKey[340];

void fsSetRoot(const char *r) { snprintf(rootDir, sizeof rootDir, "%s", r ? r : ""); }
const char *fsGetRoot(void) { return rootDir; }

int fsReal(char *out, size_t n, const char *p) {
  int w = snprintf(out, n, "%s%s", rootDir, p);
  return (w < 0 || (size_t)w >= n) ? -1 : 0;
}

int fsReadReal(const char *rp, char *buf, size_t n) {
  int fd = open(rp, O_RDONLY | O_CLOEXEC);
  size_t got = 0;
  if (fd < 0 || n < 2) return -1;
  while (got + 1 < n) {
    ssize_t r = read(fd, buf + got, n - 1 - got);
    if (r < 0) {
      if (errno == EINTR) continue;
      if (got == 0) { close(fd); return -1; }
      break;
    }
    if (r == 0) break;
    got += (size_t)r;
  }
  close(fd);
  buf[got] = 0;
  return (int)got;
}

int fsReadRaw(const char *p, char *buf, size_t n) {
  char rp[512];
  if (fsReal(rp, sizeof rp, p)) return -1;
  return fsReadReal(rp, buf, n);
}

void trimEnd(char *s) {
  size_t l = strlen(s);
  while (l && isspace((unsigned char)s[l - 1])) s[--l] = 0;
}

int fsRead(const char *p, char *buf, size_t n) {
  int r = fsReadRaw(p, buf, n);
  if (r < 0) return -1;
  trimEnd(buf);
  return (int)strlen(buf);
}

int fsReadNum(const char *p, double *out) {
  char b[64], *e;
  if (fsReadRaw(p, b, sizeof b) <= 0) return -1;
  *out = strtod(b, &e);
  return e == b ? -1 : 0;
}

static int openWritable(const char *rp, int flags) {
  struct stat st;
  int fd = open(rp, O_WRONLY | O_CLOEXEC | flags);
  if (fd >= 0 || (errno != EACCES && errno != EPERM) || stat(rp, &st) || (st.st_mode & S_IWUSR)) return fd;
  if (chmod(rp, st.st_mode | S_IWUSR)) return -1;
  return open(rp, O_WRONLY | O_CLOEXEC | flags);
}

int fsCanWrite(const char *p) {
  char rp[512];
  int fd;
  if (fsReal(rp, sizeof rp, p)) return -ENAMETOOLONG;
  fd = openWritable(rp, 0);
  if (fd < 0) return -errno;
  close(fd);
  return 0;
}

int fsWrite(const char *p, const char *v) {
  char rp[512];
  size_t len = strlen(v);
  int fd, err;
  ssize_t w;
  if (fsReal(rp, sizeof rp, p)) return -ENAMETOOLONG;
  fd = openWritable(rp, O_TRUNC);
  if (fd < 0) return -errno;
  w = write(fd, v, len);
  err = errno;
  close(fd);
  if (w < 0) return -err;
  return (size_t)w == len ? 0 : -EIO;
}

int fsExists(const char *p) {
  char rp[512];
  return !fsReal(rp, sizeof rp, p) && access(rp, F_OK) == 0;
}

int fsMode(const char *p) {
  char rp[512];
  struct stat st;
  if (fsReal(rp, sizeof rp, p) || stat(rp, &st)) return -1;
  return (int)(st.st_mode & 07777);
}

void fsChmod(const char *p, int mode) {
  char rp[512];
  if (mode >= 0 && !fsReal(rp, sizeof rp, p)) chmod(rp, (mode_t)mode);
}

static int cmpName(const void *a, const void *b) { return strcmp((const char *)a, (const char *)b); }

int fsList(const char *dir, char names[][64], int max) {
  char rp[512];
  DIR *d;
  struct dirent *e;
  int n = 0;
  if (fsReal(rp, sizeof rp, dir)) return 0;
  d = opendir(rp);
  if (!d) return 0;
  while ((e = readdir(d)) && n < max) {
    if (e->d_name[0] == '.') continue;
    snprintf(names[n++], 64, "%s", e->d_name);
  }
  closedir(d);
  qsort(names, (size_t)n, 64, cmpName);
  return n;
}

int fsFindFirst(const char *const *paths, char *out, size_t n) {
  for (int i = 0; paths && paths[i]; i++)
    if (fsExists(paths[i])) {
      if (out && n) snprintf(out, n, "%s", paths[i]);
      return 1;
    }
  return 0;
}

int fsFindTagged(const char *dir, const char *const *tags, const char *const *skip, char *out, size_t n) {
  static char names[256][64];
  int count = fsList(dir, names, 256);
  for (int i = 0; i < count; i++) {
    char path[512];
    int match = 0;
    for (int k = 0; skip && skip[k]; k++)
      if (hasText(names[i], skip[k])) match = -1;
    if (match < 0) continue;
    for (int k = 0; tags && tags[k]; k++)
      if (hasText(names[i], tags[k])) { match = 1; break; }
    if (!match) continue;
    snprintf(path, sizeof path, "%s/%s", dir, names[i]);
    if (!fsExists(path)) continue;
    if (out && n) snprintf(out, n, "%s", path);
    return 1;
  }
  return 0;
}

int fsStatUid(const char *p) {
  char rp[512];
  struct stat st;
  if (fsReal(rp, sizeof rp, p) || stat(rp, &st)) return -1;
  return (int)st.st_uid;
}

int fsWriteAtomic(const char *rp, const char *data, int sync) {
  char tmp[300];
  size_t len = strlen(data), off = 0;
  int fd;
  snprintf(tmp, sizeof tmp, "%s.tmp", rp);
  fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
  if (fd < 0) return -1;
  while (off < len) {
    ssize_t w = write(fd, data + off, len - off);
    if (w < 0) {
      if (errno == EINTR) continue;
      close(fd);
      unlink(tmp);
      return -1;
    }
    off += (size_t)w;
  }
  if (sync) fsync(fd);
  close(fd);
  return rename(tmp, rp);
}

static int64_t clockFixed;

void clockSet(int64_t ms) { clockFixed = ms; }

int64_t nowMs(void) {
  struct timespec ts;
  if (clockFixed) return clockFixed;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

int64_t wallSec(void) { return (int64_t)time(NULL); }

int parseNums(const char *s, double *out, int max) {
  int n = 0;
  char *e;
  while (n < max) {
    while (*s && !isdigit((unsigned char)*s) && *s != '-') s++;
    if (!*s) break;
    out[n] = strtod(s, &e);
    if (e == s) break;
    n++;
    s = e;
  }
  return n;
}

int hasPrefix(const char *s, const char *p) { return strncmp(s, p, strlen(p)) == 0; }

int hasText(const char *hay, const char *needle) {
  size_t n = strlen(needle);
  if (!n) return 1;
  for (; *hay; hay++) {
    size_t i = 0;
    while (i < n && hay[i] && tolower((unsigned char)hay[i]) == tolower((unsigned char)needle[i])) i++;
    if (i == n) return 1;
  }
  return 0;
}

static void logTrim(void) {
  FILE *f = fopen(logPath, "rb");
  long len;
  char *buf, *cut, tmp[300];
  if (!f) return;
  fseek(f, 0, SEEK_END);
  len = ftell(f);
  rewind(f);
  buf = malloc((size_t)len + 1);
  if (!buf) { fclose(f); return; }
  len = (long)fread(buf, 1, (size_t)len, f);
  fclose(f);
  buf[len] = 0;
  cut = strchr(buf + len / 2, '\n');
  if (cut) {
    snprintf(tmp, sizeof tmp, "%s.tmp", logPath);
    f = fopen(tmp, "wb");
    if (f) {
      fwrite(cut + 1, 1, (size_t)(buf + len - cut - 1), f);
      fclose(f);
      rename(tmp, logPath);
    }
  }
  free(buf);
}

void logOpen(const char *rp, long maxBytes) {
  snprintf(logPath, sizeof logPath, "%s", rp);
  if (maxBytes > 4096) logMax = maxBytes;
  lastKey[0] = 0;
}

static void logWrite(char level, const char *fmt, va_list ap) {
  char msg[300], key[340], line[400];
  struct stat st;
  int fd, n;
  vsnprintf(msg, sizeof msg, fmt, ap);
  for (char *p = msg; *p; p++)
    if (*p == '\t' || *p == '\n' || *p == '\r') *p = ' ';
  if (!logPath[0]) return;
  snprintf(key, sizeof key, "%c%s", level, msg);
  if (!strcmp(key, lastKey)) return;
  snprintf(lastKey, sizeof lastKey, "%s", key);
  fd = open(logPath, O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0600);
  if (fd < 0) return;
  n = snprintf(line, sizeof line, "%lld\t%c\t%s\n", (long long)wallSec(), level, msg);
  if (n > 0 && write(fd, line, (size_t)n) < 0) n = 0;
  close(fd);
  if (stat(logPath, &st) == 0 && st.st_size > logMax) logTrim();
}

void logSuccess(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  logWrite('S', fmt, ap);
  va_end(ap);
}

void logError(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  logWrite('E', fmt, ap);
  va_end(ap);
}

int logTail(const char *rp, int lines, char *out, size_t n) {
  FILE *f = fopen(rp, "rb");
  long len;
  char *buf, *p;
  int found = 0;
  if (!f) { out[0] = 0; return 0; }
  fseek(f, 0, SEEK_END);
  len = ftell(f);
  rewind(f);
  buf = malloc((size_t)len + 1);
  if (!buf) { fclose(f); out[0] = 0; return 0; }
  len = (long)fread(buf, 1, (size_t)len, f);
  fclose(f);
  buf[len] = 0;
  p = buf + len;
  if (len > 0 && p[-1] == '\n') p--;
  while (p > buf) {
    if (p[-1] == '\n' && ++found >= lines) break;
    p--;
  }
  snprintf(out, n, "%s", p);
  free(buf);
  return (int)strlen(out);
}

static void jPut(Json *j, const char *fmt, ...) {
  va_list ap;
  if (j->err) return;
  va_start(ap, fmt);
  for (;;) {
    va_list cp;
    int w;
    va_copy(cp, ap);
    w = vsnprintf(j->b + j->n, j->cap - j->n, fmt, cp);
    va_end(cp);
    if (w < 0) { j->err = 1; break; }
    if ((size_t)w < j->cap - j->n) { j->n += (size_t)w; break; }
    {
      size_t nc = j->cap * 2 + (size_t)w;
      char *nb = realloc(j->b, nc);
      if (!nb) { j->err = 1; break; }
      j->b = nb;
      j->cap = nc;
    }
  }
  va_end(ap);
}

static void jPre(Json *j, const char *key) {
  if (j->first[j->depth]) j->first[j->depth] = 0;
  else jPut(j, ",");
  if (key) jPut(j, "\"%s\":", key);
}

void jInit(Json *j) {
  memset(j, 0, sizeof *j);
  j->cap = 4096;
  j->b = malloc(j->cap);
  if (!j->b) { j->err = 1; return; }
  j->b[0] = 0;
  j->first[0] = 1;
}

void jFree(Json *j) { free(j->b); j->b = NULL; }

void jOpenObj(Json *j, const char *key) {
  jPre(j, key);
  jPut(j, "{");
  if (j->depth < 15) j->first[++j->depth] = 1;
}

void jCloseObj(Json *j) {
  if (j->depth > 0) j->depth--;
  jPut(j, "}");
}

void jOpenArr(Json *j, const char *key) {
  jPre(j, key);
  jPut(j, "[");
  if (j->depth < 15) j->first[++j->depth] = 1;
}

void jCloseArr(Json *j) {
  if (j->depth > 0) j->depth--;
  jPut(j, "]");
}

void jStr(Json *j, const char *key, const char *v) {
  jPre(j, key);
  jPut(j, "\"");
  for (; *v; v++) {
    unsigned char ch = (unsigned char)*v;
    if (ch == '"' || ch == '\\') jPut(j, "\\%c", ch);
    else if (ch < 0x20) jPut(j, "\\u%04x", ch);
    else jPut(j, "%c", ch);
  }
  jPut(j, "\"");
}

void jInt(Json *j, const char *key, long long v) {
  jPre(j, key);
  jPut(j, "%lld", v);
}

void jNum(Json *j, const char *key, double v, int dec) {
  jPre(j, key);
  if (!isfinite(v)) jPut(j, "null");
  else jPut(j, "%.*f", dec, v);
}

void jBool(Json *j, const char *key, int v) {
  jPre(j, key);
  jPut(j, v ? "true" : "false");
}

static void execResolved(char *const argv[]) {
  static const char *const dirs[] = { "/system/bin/", "/system/xbin/", "/vendor/bin/" };
  if (!strchr(argv[0], '/'))
    for (size_t i = 0; i < sizeof dirs / sizeof *dirs; i++) {
      char p[160];
      snprintf(p, sizeof p, "%s%s", dirs[i], argv[0]);
      if (!access(p, X_OK)) execv(p, argv);
    }
  execvp(argv[0], argv);
}

static int runCmd(char *const argv[], int timeoutMs, char *out, size_t n, int low) {
  int pf[2], st = 0, timedOut = 0;
  size_t got = 0;
  pid_t pid;
  int64_t dl = nowMs() + timeoutMs;
  if (pipe2(pf, O_CLOEXEC) < 0) return -1;
  pid = fork();
  if (pid < 0) { close(pf[0]); close(pf[1]); return -1; }
  if (pid == 0) {
    int dn = open("/dev/null", O_RDWR);
    if (low) {
      setpriority(PRIO_PROCESS, 0, 10);
      syscall(SYS_ioprio_set, 1, 0, (2 << 13) | 7);
    }
    dup2(dn, 0);
    dup2(pf[1], 1);
    dup2(dn, 2);
    execResolved(argv);
    _exit(127);
  }
  close(pf[1]);
  for (;;) {
    int64_t left = dl - nowMs();
    struct pollfd p = { pf[0], POLLIN, 0 };
    char tmp[1024];
    ssize_t k;
    int r;
    if (left <= 0) { timedOut = 1; break; }
    r = poll(&p, 1, (int)left);
    if (r < 0) {
      if (errno == EINTR) continue;
      break;
    }
    if (r == 0) { timedOut = 1; break; }
    k = read(pf[0], tmp, sizeof tmp);
    if (k <= 0) break;
    if (out && got + 1 < n) {
      size_t c = (size_t)k < n - 1 - got ? (size_t)k : n - 1 - got;
      memcpy(out + got, tmp, c);
      got += c;
    }
  }
  close(pf[0]);
  if (timedOut) kill(pid, SIGKILL);
  waitpid(pid, &st, 0);
  if (out && n) out[got] = 0;
  if (timedOut) return -1;
  return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

const char *cpusetDir(void) {
  static const char *const roots[] = { "/dev/cpuset", "/sys/fs/cgroup/cpuset", "/sys/fs/cgroup", NULL };
  char p[pathLen];
  for (int i = 0; roots[i]; i++) {
    snprintf(p, sizeof p, "%s/background", roots[i]);
    if (fsExists(p)) return roots[i];
  }
  return roots[0];
}

int shRun(char *const argv[], int timeoutMs, char *out, size_t n) { return runCmd(argv, timeoutMs, out, n, 0); }

int shRunLow(char *const argv[], int timeoutMs, char *out, size_t n) { return runCmd(argv, timeoutMs, out, n, 1); }

int propGet(const char *key, char *out, size_t n) {
  out[0] = 0;
  if (rootDir[0]) {
    char p[200];
    snprintf(p, sizeof p, "/props/%s", key);
    return fsRead(p, out, n) > 0 ? 0 : -1;
  }
#ifdef __ANDROID__
  {
    char v[PROP_VALUE_MAX];
    if (__system_property_get(key, v) > 0) {
      snprintf(out, n, "%s", v);
      return 0;
    }
  }
#endif
  {
    char *av[] = { "getprop", (char *)key, NULL };
    if (shRun(av, 2000, out, n) != 0) { out[0] = 0; return -1; }
    trimEnd(out);
    return out[0] ? 0 : -1;
  }
}
