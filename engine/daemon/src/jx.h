/*
jx.h

By Jv3xz0

03-19-2000
*/

#ifndef jxH
#define jxH

#include <stddef.h>
#include <stdint.h>

#ifndef jxVersion
#define jxVersion "V1.3"
#endif

enum {
  maxCpus = 32, maxPolicies = 8, maxFreqs = 64, maxBlk = 12, maxThr = 256, maxIrq = 512,
  maxProcs = 1536, maxFrames = 2048, maxGames = 128, maxEntries = 256, maxWrites = 192,
  pathLen = 160, valLen = 48, pkgLen = 96, maxCand = 8
};

void fsSetRoot(const char *root);
const char *fsGetRoot(void);
int fsReal(char *out, size_t n, const char *path);
int fsReadReal(const char *realPath, char *buf, size_t n);
int fsReadRaw(const char *path, char *buf, size_t n);
int fsRead(const char *path, char *buf, size_t n);
int fsReadNum(const char *path, double *out);
int fsWrite(const char *path, const char *val);
int fsCanWrite(const char *path);
int fsExists(const char *path);
int fsMode(const char *path);
void fsChmod(const char *path, int mode);
int fsList(const char *dir, char names[][64], int max);
int fsFindFirst(const char *const *paths, char *out, size_t n);
int fsFindTagged(const char *dir, const char *const *tags, const char *const *skip, char *out, size_t n);
int fsStatUid(const char *path);
int fsWriteAtomic(const char *realPath, const char *data, int sync);
int64_t nowMs(void);
void clockSet(int64_t ms);
int64_t wallSec(void);
int parseNums(const char *s, double *out, int max);
void trimEnd(char *s);
int hasPrefix(const char *s, const char *p);
int hasText(const char *hay, const char *needle);

void logOpen(const char *realPath, long maxBytes);
void logSuccess(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void logError(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
int logTail(const char *realPath, int lines, char *out, size_t n);

typedef struct { char *b; size_t n, cap; int depth, err; unsigned char first[16]; } Json;
void jInit(Json *j);
void jFree(Json *j);
void jOpenObj(Json *j, const char *key);
void jCloseObj(Json *j);
void jOpenArr(Json *j, const char *key);
void jCloseArr(Json *j);
void jStr(Json *j, const char *key, const char *v);
void jInt(Json *j, const char *key, long long v);
void jNum(Json *j, const char *key, double v, int dec);
void jBool(Json *j, const char *key, int v);

int shRun(char *const argv[], int timeoutMs, char *out, size_t n);
void notifyPost(const char *what, const char *pkg);
const char *cpusetDir(void);
int shRunLow(char *const argv[], int timeoutMs, char *out, size_t n);
int propGet(const char *key, char *out, size_t n);

typedef enum { socUnknown, socQualcomm, socMediatek, socUnisoc, socExynos, socTensor, socKirin } SocVendor;
typedef struct {
  char brand[32], model[48], release[16], kernel[64], socName[48], socPlatform[32], hardware[32];
  char gpuName[48], gpuVendor[16], bootId[48];
  int sdk;
  SocVendor soc;
} Device;
SocVendor socClassify(const char *manufacturer, const char *platform, const char *hardware, const char *chip);
const char *socVendorName(SocVendor v);
int devDetect(Device *d);

typedef struct {
  int id, nCpu, cpus[maxCpus], nFreq, role, hasCap;
  long long minKhz, maxKhz, freqs[maxFreqs];
  double capacity;
  char dir[pathLen], governor[24], rateFile[24], rateDir[pathLen], rateNote[96];
} Policy;
typedef struct { Policy pol[maxPolicies]; int nPol; int cpuPol[maxCpus]; int nCpu; } CpuTopo;
typedef struct { unsigned long long busy[maxCpus], total[maxCpus]; int n; } CpuStat;
typedef struct { int n; long long f[maxFreqs]; unsigned long long t[maxFreqs]; } Tis;
typedef struct { int tid; char comm[20]; unsigned long long ticks, waitNs, slices; int cpu; } Thr;
typedef struct { Thr t[maxThr]; int n; } ThrSnap;
typedef struct { int n; int tid[maxThr]; unsigned hits[maxThr], big[maxThr]; } PlaceAcc;
typedef struct { int pid; char comm[20]; unsigned long long ticks; } Proc;

int cpuDiscover(CpuTopo *t);
int cpuIsBig(const CpuTopo *t, int cpu);
const char *cpuRoleName(int role);
int cpuStatRead(CpuStat *s);
void cpuUtil(const CpuStat *a, const CpuStat *b, double out[maxCpus]);
long long cpuCurKhz(const Policy *p);
long long cpuTopKhz(const Policy *p);
int cpuTisRead(const Policy *p, Tis *t);
double cpuTisAvgKhz(const Tis *a, const Tis *b);
int thrRead(int pid, ThrSnap *s);
void thrPlaceSample(int pid, PlaceAcc *acc, const CpuTopo *t);
int procScan(Proc *out, int max);

typedef struct {
  char dir[pathLen], utilPath[pathLen], freqPath[pathLen], name[48], vendor[16];
  long long minHz, maxHz, freqs[maxFreqs];
  int nFreq, ok, live, doubt, generic;
  double freqScale;
} Gpu;
typedef struct { unsigned long long someUs, fullUs; int ok; } Psi;
typedef struct { Psi cpu, mem, io; } PsiSet;
typedef struct {
  unsigned long long allocstall, pgscanDirect, pswpin, pswpout, refault, majfault;
  int ok;
} VmStat;
typedef struct { long long availKb, totalKb, swapTotalKb, swapFreeKb; int ok; } MemInfo;
typedef struct { int ok; double ratio; long long origKb, usedKb; } Zram;
typedef struct { char name[maxBlk][32]; int n, primary; } Blk;
typedef struct { unsigned long long rIos, rTicks, wIos, wTicks, ioTicks, rSect, wSect; int ok; } BlkStat;
typedef struct {
  unsigned long long cpu[maxCpus], tot[maxIrq];
  char names[maxIrq][32];
  int nCpu, nIrq, ok;
} IrqSnap;
typedef struct {
  char cpu[6][pathLen], gpu[3][pathLen], bat[pathLen], batCap[pathLen], batStatus[pathLen], zones[200];
  int nCpu, nGpu, cpuShared, gpuShared;
} Thermal;

int gpuDiscover(Gpu *g);
double gpuUtil(Gpu *g);
long long gpuCurHz(const Gpu *g);
int psiRead(PsiSet *p);
int vmRead(VmStat *v);
int memInfoRead(MemInfo *m);
int zramRead(Zram *z);
int ioDiscover(Blk *b);
int ioRead(const char *dev, BlkStat *s);
int irqRead(IrqSnap *s);
int thermDiscover(Thermal *t);
double thermCpu(const Thermal *t);
double thermGpu(const Thermal *t);
double thermBat(const Thermal *t);
int batLevel(const Thermal *t);
void batStatus(const Thermal *t, char *out, size_t n);

typedef struct {
  double fps, avgMs, p50, p90, p95, p99, maxMs, jankPct, bigJankPct, periodMs;
  int count, freezes, ok;
} FrameStats;
enum { histBins = 256 };
typedef struct {
  int64_t ts[maxFrames], last, histStart, histEnd;
  int n, misses, fails, mode, layersSeen;
  double periodMs;
  char layer[160];
  unsigned hist[histBins], histTotal;
} FrameAcc;
typedef int (*FrameSrc)(const char *pkg, FrameAcc *acc);
extern FrameSrc frameSource;
void appsRelease(void);
void timelineStart(const char *pkg, int64_t now);
void timelineTick(const char *pkg, double temp, int64_t now);
char *timelineText(void);
int frameParseLatency(const char *text, int64_t *ts, int max, double *periodMs);
int frameParseTimeStats(const char *text, const char *pkg, unsigned *bins, int nBins, unsigned *total);
int frameSampleSf(const char *pkg, FrameAcc *acc);
void frameAccReset(FrameAcc *a);
void frameStatsCompute(const FrameAcc *a, FrameStats *out);
int frameProbe(void);
void frameBegin(FrameAcc *a);
void frameEnd(const char *pkg, FrameAcc *a);
void frameSessionReset(void);
void frameSessionEnd(void);
const char *frameModeName(void);

typedef enum { gCpuFloor, gCpuRate, gTopUclamp, gGpuFloor, gMemReclaim, gMemSwap, gIoReadAhead, gIoSched, gSoc, gThermal, gCount } Group;
extern const char *const groupNames[gCount];
typedef enum {
  fnDvfsLag, fnPlacement, fnSchedLatency, fnGpuFreqLag, fnGpuBound, fnGpuSaturated, fnMemReclaim,
  fnMemSwap, fnIoLatency, fnIoInterference, fnThermal, fnIrq, fnCount
} Finding;
extern const char *const findingNames[fnCount];

typedef struct {
  double dvfsUtilPct, dvfsFreqPct, placementHotPct, placementBigShare, schedWaitUs;
  double gpuBusyPct, gpuLagFreqPct, gpuSatFreqPct, memPsiPct, memFullPct, allocstallPerSec;
  double swapPagesPerSec, ioPsiPct, ioAwaitMs, irqSkew, targetFps, targetJankPct;
} Thresholds;

typedef struct {
  char name[16], ioSched[16];
  double cpuFloorPct, cpuCapPct, cpuRateUs, uclampPct, gpuFloorPct, gpuCapPct, memWatermark;
  double memSwappiness, ioReadAheadKb;
} Profile;

typedef struct {
  int loaded, unverified, adaptive, cleanup, timeline, priority, enabled[gCount];
  int warmupSec, windowSec, settleSec, maxBaselineSec, sampleMs, idleMs, maxTrials, minFrames, firstSampleSec, remeasureSec;
  double limCpuC, limGpuC, limBatC, softMarginC;
  Thresholds th;
  Profile prof[2];
  char family[16];
} PlanCfg;

typedef struct { char pkg[pkgLen]; int tweaks, dnd; char profile[16]; int thermal, downscale, refresh; } Game;
typedef struct { Game g[maxGames]; int n; char file[256]; } Games;

int pkgValid(const char *pkg);
int gamesLoad(Games *g, const char *file);
int gamesSave(const Games *g);
Game *gamesFind(Games *g, const char *pkg);
int gamesSet(Games *g, const char *pkg, int tweaks, int dnd, const char *profile, int thermal);
int downscaleValid(int hundredths);
int gamesSetDownscale(Games *g, const char *pkg, int hundredths);
int refreshValid(int hz);
int gamesSetRefresh(Games *g, const char *pkg, int hz);
int planLoad(PlanCfg *p, const char *file);
void planDefaults(PlanCfg *p);
const Profile *planProfile(const PlanCfg *p, const char *name);

typedef struct { char path[pathLen], val[valLen], restore[valLen]; } Wr;
typedef struct {
  char path[pathLen], real[pathLen + 200], orig[valLen], applied[valLen];
  int group, active, blind, mode;
} Entry;
typedef struct {
  Entry e[maxEntries];
  int n, dnd, dndOrig;
  char game[pkgLen], bootId[48], file[256];
} Engine;

int engInit(Engine *e, const char *journalFile, const char *bootId);
int engApplyGroup(Engine *e, int group, const Wr *w, int n, char *err, size_t errN);
int uclampEq(const char *path, const char *applied, const char *cur);
int engRevertGroup(Engine *e, int group);
int engRevertAll(Engine *e);
int engReassert(Engine *e);
int engReassert(Engine *e);
int guardFd(void);
void guardSync(const Engine *e);
void guardDrain(void);
int engBlindCount(const Engine *e);
int engRecover(Engine *e);
int engActiveCount(const Engine *e);
int engGroupActive(const Engine *e, int group);
void engPanicRestore(const Engine *e);
int valEq(const char *a, const char *b);
int engReadVal(const char *path, char *out, size_t n);
int dndApply(Engine *e);
int dndRestore(Engine *e);

enum { maxFg = 16 };
typedef struct { char pkg[pkgLen]; int pid, uid, adj; } FgApp;
typedef struct { FgApp app[maxFg]; int n; char source[pathLen]; } Fg;
int fgDetect(Fg *f);
int fgPickGame(const Fg *f, Games *g);

typedef struct {
  int64_t t;
  CpuStat cs;
  PsiSet psi;
  VmStat vm;
  BlkStat blk;
  IrqSnap irq;
  ThrSnap thr;
  Tis tis[maxPolicies];
  Proc procs[maxProcs];
  int nProcs;
} Snap;

typedef struct {
  int ticks, gpuUtilN, gpuFreqN, cluN;
  double gpuUtilSum, gpuFreqPctSum, cluFreqPctSum[maxPolicies], tCpuMax, tGpuMax, tBatMax;
  PlaceAcc place;
  FrameAcc frames;
} WinAcc;

typedef struct {
  char comm[20];
  int tid;
  double cpuPct, waitUs, bigShare;
} HotThr;
typedef struct { char comm[20]; int pid; double cpuPct; } BgProc;

typedef struct {
  double dt;
  int nCpu, nClu, hotN, bgN, thermalClamp;
  double coreUtil[maxCpus], cluUtil[maxPolicies], cluMaxCore[maxPolicies], cluFreqPct[maxPolicies];
  double cpuPsi, memPsiSome, memPsiFull, ioPsiSome, ioPsiFull;
  double allocstall, swapPages, refaults, directScan;
  double ioAwaitMs, ioUtilPct, ioReadShare, ioIops;
  double gpuUtil, gpuFreqPct, tCpu, tGpu, tBat;
  double bgCpuPct, irqPerSec, irqSkew;
  char irqTop[32];
  HotThr hot[3];
  BgProc bg[3];
  FrameStats fr;
} WinStats;

typedef struct {
  int on[fnCount];
  double score[fnCount];
  unsigned cluMask;
} Findings;

typedef enum { vdNone, vdImproved, vdNeutral, vdRegressed, vdInconclusive } Verdict;
typedef struct { double p95Pct, fpsPct, jankPts; int stability; } Delta;

typedef enum { phIdle, phWarmup, phBaseline, phTrial, phSteady, phMeasure } Phase;
typedef enum { vsNone, vsPending, vsVerified, vsNoGain, vsNotNeeded, vsUnavailable, vsUnverified, vsLocked, vsMax, vsApplied } VerState;
typedef struct {
  int group;
  Verdict v;
  double p95a, p95b, fpsa, fpsb, janka, jankb;
  char note[80];
} TrialRes;

typedef struct {
  Phase ph;
  VerState ver;
  int active, pid, seen, miss, winOpen, nBase, nCand, ci, trialStep, nRes, lockout, nKept;
  char pkg[pkgLen], fgPkg[pkgLen], lockWhy[96];
  Game cfg;
  int64_t phStart, winStart, baseStart, stepStart;
  WinStats base[2], ref, last;
  double noiseP95, noiseFps, noiseJank;
  Findings fnd;
  int cand[maxCand];
  int cutoff, measures, sampled, overrides;
  int64_t checkAt, checkWin, lockAt, cleanAt;
  long long gameRssKb, gameSwapKb;
  TrialRes res[maxCand];
  Snap a, b;
  WinAcc acc;
} Session;

typedef struct {
  Device dev;
  CpuTopo topo;
  Gpu gpu;
  Thermal therm;
  Blk blk;
  PlanCfg plan;
  Games games;
  Engine eng;
  Session ses;
  int supported[gCount];
  char why[gCount][96];
  char dataDir[200], fgSource[pathLen];
  int hasPsi, hasSf, running;
  CpuStat stA;
  int64_t stT;
  double stUtil[maxCpus];
} Ctx;
void appsClean(const Ctx *c);
void appsKeep(const Ctx *c);
int appsRelieve(const Ctx *c);
int appsRelieveIo(const Ctx *c);
int memLevel(void);
int ioPressure(void);
int memLowRam(void);
void appsBoost(const Ctx *c, int pid);
void appsUnboost(void);

int anaWindowBegin(Ctx *c, Snap *a, WinAcc *acc);
void anaWindowTick(Ctx *c, WinAcc *acc, const char *pkg, int pid);
void anaWindowEnd(Ctx *c, const Snap *a, Snap *b, WinAcc *acc, int pid, WinStats *out);
void anaMean(const WinStats *a, const WinStats *b, WinStats *out);
void anaClassify(const Ctx *c, const WinStats *w, Findings *f);
int anaCandidates(const Ctx *c, const Findings *f, int *cand, int max);
int anaTargetMet(const Ctx *c, const WinStats *w);
Verdict anaVerdict(const Ctx *c, const WinStats *ref, const WinStats *aft, double nP95, double nFps, double nJank, Delta *d);

int twPlan(const Ctx *c, int group, const Profile *pr, unsigned cluMask, Wr *out, int max, char *why, size_t whyN);
void twProbe(Ctx *c);
int socPlan(const Ctx *c, int level, Wr *out, int max);
int socThermal(const Ctx *c, Wr *out, int max);
int socPpm(Wr *out, int max);

void dsReset(void);
void dsInit(Ctx *c);
void dsTick(Ctx *c, const Fg *fg, int64_t now);
void dsSync(Ctx *c, int64_t now);
void dsShutdown(Ctx *c);
int dsRecover(Ctx *c);
void dsStatusJson(Json *j, const Ctx *c);
int dsAvailable(void);

void rfReset(void);
void rfInit(Ctx *c);
void rfTick(Ctx *c, const Fg *fg, int64_t now);
void rfSync(Ctx *c, int64_t now);
void rfShutdown(Ctx *c);
int rfRecover(Ctx *c);
int rfSupported(int hz);
void rfStatusJson(Json *j, const Ctx *c);

void sesInit(Ctx *c);
int sesTick(Ctx *c, int64_t now);
void sesStop(Ctx *c, const char *why);
void sesSync(Ctx *c, int64_t now);

int ipcListen(const char *sockPath);
int ipcServeOne(int fd, char *(*handler)(const char *req, void *arg), void *arg);
int ipcRequest(const char *sockPath, const char *req, char *out, size_t n, int timeoutMs);

#endif
