/*
webui.js

By Jv3xz0

03-19-2000
*/

const assert = require('assert');
const fs = require('fs');
const path = require('path');
const ui = require(path.join(__dirname, '..', '..', '..', 'webroot', 'app.js'));

let checks = 0;
const ok = (cond, msg) => { checks++; assert.ok(cond, msg); };
const clean = (html, name) => {
  ['NaN', 'undefined', '[object', 'null', 'Infinity'].forEach((bad) => ok(html.indexOf(bad) < 0, name + ' contains ' + bad));
  ok((html.match(/<div/g) || []).length === (html.match(/<\/div>/g) || []).length, name + ' balanced div tags');
  ok((html.match(/<details/g) || []).length === (html.match(/<\/details>/g) || []).length, name + ' balanced details tags');
};

const status = JSON.parse(fs.readFileSync(process.argv[2], 'utf8'));
const info = ui.parseInfo('manufacturer=vivo\nmodel=V2310\ngles=ARM, Mali-G52 MC2, OpenGL ES 3.2\nthermal=1\nstorage=1048576 524288\ncodename=\n');
let html = ui.renderHome(status, info);
clean(html, 'home');
ok(html.indexOf('V2310') >= 0 && html.indexOf('Mali-G52 MC2') >= 0 && html.indexOf('Light') >= 0 && html.indexOf('1.0 GB') >= 0, 'device facts rendered');
ok(html.indexOf('Unavailable') >= 0, 'missing facts are labelled');
ok(html.indexOf('Support me') < 0 && html.indexOf('JX') < 0 && html.indexOf('Game running') < 0, 'home holds device information only');
let live = ui.renderAnalysis(status, {});
ok(live.indexOf('Adreno740') < 0 && live.indexOf('Applied') >= 0 && live.indexOf('Game running') >= 0, 'live state shown on debug');
ok((live.match(/class="bar(?: off)?"/g) || []).length === status.cpu.cores.length, 'one bar per core');
let ana = ui.renderAnalysis(status, {});
clean(ana, 'analysis');
ok(ana.indexOf('Unsupported tweaks') >= 0 && ana.indexOf('No frame data yet') >= 0, 'honest empty frame state');
ok(ui.renderAnalysis(null, {}) === '', 'no analysis while offline');

const line = ui.renderAnalysis(status, { timeline: true }, '2,60.0,20,1,0,0,50\n4,12.0,400,1,9,0,50\n6,59.0,20,1,0,0,50\n8,0.0,5000,1,0,0,50\n');
ok(line.indexOf('memory stall') >= 0 && line.indexOf('<polyline') >= 0, 'timeline draws chart and names the drop cause');
ok(line.indexOf('Loading or long freezes') >= 0 && line.indexOf('5000 ms') < 0, 'long freezes counted apart from in-match drops');

ok(ui.renderAnalysis(Object.assign({}, status, { analysis: {} }), {}).indexOf('Not measured') >= 0, 'no window is not called healthy');
ok(ui.renderAnalysis(status, { timeline: true }, '2,60.0,20,1,0,0,50,0,0,0,0,0\n4,59.0,20,1,0,0,50,NaN,NaN,NaN,NaN,NaN\n').indexOf('<polyline') >= 0, 'timeline with vmstat rates draws');

const rich = JSON.parse(JSON.stringify(status));
rich.analysis.latest = { ok: true, fps: 58.4, p50: 16.7, p95: 18.2, p99: 33.1, jankPct: 2.1, bigJankPct: 0, freezes: 0, count: 300, periodMs: 16.6 };
rich.analysis.baseline = { ok: true, fps: 44.1, p50: 20.1, p95: 31.4, p99: 52.2, jankPct: 11.2, bigJankPct: 3, freezes: 1, count: 280, periodMs: 16.6 };
rich.analysis.targetMet = false;
rich.analysis.findings = [{ id: 'cpuDvfsLag', score: 91 }, { id: 'thermal', score: 1 }];
rich.analysis.trials = [{ group: 'cpuFloor', verdict: 'improved', p95Before: 31.4, p95After: 18.2, fpsBefore: 44.1, fpsAfter: 58.4, note: 'x' },
  { group: 'cpuRate', verdict: 'regressed', p95Before: 18.2, p95After: 25, fpsBefore: 58.4, fpsAfter: 50, note: 'y' }];
rich.analysis.hotThreads = [{ name: 'UnityMain', cpuPct: 92, waitUs: 1800, bigShare: 0.12 }];
rich.game.verification = 'verified';
html = ui.renderAnalysis(rich, { pacing: true });
clean(html, 'rich analysis');
ok(html.indexOf('class="ruler"') >= 0 && html.indexOf('Below target') >= 0, 'frame ruler and target tag');
ok(html.indexOf('CPU frequency floor') >= 0 && html.indexOf('Kept') >= 0 && html.indexOf('Reverted, worse') >= 0, 'trial verdicts rendered');
ok(html.indexOf('CPU clock ramps too slowly') >= 0 && html.indexOf('UnityMain') >= 0, 'findings and hot threads rendered');
ok(html.indexOf('<details data-key="pacing" open>') >= 0, 'open state restored');

const shared = JSON.parse(JSON.stringify(status));
shared.cpu.tempC = 51; shared.cpu.tempShared = true; shared.gpu.tempC = 51; shared.gpu.tempShared = true; shared.daemon.frameSource = 'timestats';
html = ui.renderAnalysis(shared, {});
clean(html, 'shared sensor status');
ok((html.match(/SoC sensor/g) || []).length === 2 && html.indexOf('SurfaceFlinger timestats') >= 0, 'shared sensor and frame source labelled');

const offline = ui.renderHome(null);
clean(offline, 'offline');
ok(offline.indexOf('Unavailable') >= 0 && offline.indexOf('V2310') < 0, 'offline state');

const apps = ui.parseApps('u:com.a.b\ns:com.android.settings\nu:evil;rm -rf\nu:com.a.b\nbad\ns:android\nu:com.game.x');
ok(apps.length === 3 && apps.every((a) => ui.pkgPattern.test(a.pkg)), 'package list parsed and validated');
apps[2].label = '<img src=x onerror=alert(1)>';
const cfg = { 'com.game.x': { tweaks: true, dnd: false, profile: 'performance' } };
let list = ui.visibleApps(apps, cfg, 'all', '');
ok(list[0].pkg === 'com.game.x', 'configured games sort first');
ok(ui.visibleApps(apps, cfg, 'user', '').length === 2, 'user filter');
ok(ui.visibleApps(apps, cfg, 'games', '').length === 1, 'games filter');
ok(ui.visibleApps(apps, cfg, 'all', 'settings').length === 1, 'search matches package');
html = ui.renderApps(list, cfg, 'com.game.x', 'com.game.x', true);
clean(html, 'apps');
ok(html.indexOf('<img src=x') < 0 && html.indexOf('&lt;img') >= 0, 'labels are escaped');
ok(html.indexOf('aria-checked="true"') >= 0 && html.indexOf('Apply Tweaks') >= 0 && html.indexOf('Turn on DND') >= 0, 'per game toggles');
ok(html.indexOf('Running') >= 0 && html.indexOf('ksu://icon/com.game.x') >= 0, 'running tag and icon');
ok(html.indexOf('Disable Thermal Throttling') >= 0 && html.indexOf('No temperature limit') >= 0, 'thermal toggle and hint');
ok(html.indexOf('class="launchRow"') >= 0 && html.indexOf('aria-label="Launch ') >= 0 && html.indexOf('<span>Launch ') >= 0, 'launch action is integrated as a labelled full-width button');
ok(ui.renderApps(list, cfg, 'com.game.x', '', false, false).indexOf(' disabled></button>') >= 0, 'unsupported thermal toggle disabled');
ok(ui.renderApps([], {}, null, '', false).indexOf('No apps match') >= 0, 'empty list state');

const log = ui.parseLog('100\tS\tfirst\n200\tE\tsecond\tpart\nnonsense\n300\tX\tbad level\n');
ok(log.length === 2 && log[0].msg === 'second part' && log[1].level === 'S', 'log parsed newest first, only success and error');
html = ui.renderLog(log, 'E');
ok(html.indexOf('lvl e') >= 0 && html.indexOf('first') < 0, 'error filter');
ok(ui.renderLog([], 'all').indexOf('No log entries yet') >= 0, 'empty log state');
if (process.argv[3]) {
  const real = ui.parseLog(fs.readFileSync(process.argv[3], 'utf8'));
  ok(real.length > 0 && real.every((e) => e.level === 'S' || e.level === 'E'), 'real daemon log parses');
  clean(ui.renderLog(real, 'all'), 'real log');
}
console.log(checks + ' checks, 0 failures');
