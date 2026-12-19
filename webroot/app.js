/*
app.js

By Jv3xz0

03-19-2000
*/

(() => {
  'use strict';

  const modDir = '/data/adb/modules/jxtweaks';
  const dataDir = '/data/adb/jxtweaks';
  const daemonCmd = modDir + '/engine/jxdaemon --data ' + dataDir;
  const profilerCmd = 'sh ' + modDir + '/engine/jxprofiler/jxprofiler.sh';
  const pkgPattern = /^[A-Za-z][A-Za-z0-9_]*(\.[A-Za-z0-9_]+)+$/;

  const groupLabels = {
    cpuFloor: 'CPU frequency floor', cpuRate: 'CPU rate limit', topUclamp: 'Top-app utilization clamp',
    gpuFloor: 'GPU frequency floor', memReclaim: 'Reclaim headroom', memSwap: 'Swappiness',
    ioReadAhead: 'Read-ahead', ioScheduler: 'I/O scheduler', socBoost: 'SoC tuning', thermalControl: 'Thermal throttling control'
  };
  const findingLabels = {
    cpuDvfsLag: 'CPU clock ramps too slowly', threadPlacement: 'Busy thread stays on small cores',
    schedLatency: 'Threads wait for CPU time', gpuFreqLag: 'GPU clock below demand', gpuBound: 'GPU bound',
    gpuSaturated: 'GPU at maximum clock', memReclaim: 'Memory reclaim stalls', memSwap: 'Swap activity',
    ioLatency: 'Storage read latency', ioInterference: 'Background writes', thermal: 'Thermal limit active',
    irqSkew: 'Interrupts concentrated on one core'
  };
  const stateLabels = {
    idle: 'No game detected', warmup: 'Game detected', baseline: 'Measuring baseline',
    tuning: 'Testing tweaks', steady: 'Game running'
  };
  const verifyLabels = {
    none: 'Tweaks off', pending: 'Pending', verified: 'Verified', noGain: 'No gain', notNeeded: 'Not needed',
    unavailable: 'Unavailable', unverified: 'Unverified', locked: 'Locked', maxLock: 'Clock lock', applied: 'Applied'
  };
  const verifyNotes = {
    none: 'Tweaks are off for this game', pending: 'Waiting for measurements',
    verified: 'Only tweaks that measured better were kept', noGain: 'No tweak measured better, nothing kept',
    notNeeded: 'Frame pacing already meets the target', unavailable: 'Tweaks not applied, see the Debug tab', applied: 'Profile applied at game start',
    unverified: 'Applied, frame data unavailable', locked: 'Restored after a thermal limit',
    maxLock: 'Top frequency requested, thermal limits still apply'
  };
  const verdictLabels = {
    improved: ['Kept', 'good'], neutral: ['Reverted, no gain', ''], regressed: ['Reverted, worse', 'bad'],
    inconclusive: ['Reverted, too few frames', '']
  };
  const sourceNames = { latency: 'SurfaceFlinger latency', timestats: 'SurfaceFlinger timestats', unavailable: 'Unavailable' };
  const profiles = ['balanced', 'performance'];
  const roleLabels = { little: 'Little', mid: 'Mid', big: 'Big', prime: 'Prime', uniform: 'All cores', unknown: 'Other' };

  const icons = {
    gauge: '<path d="M4 15a8 8 0 1 1 16 0"/><path d="M12 15l4-5"/><path d="M5 19h14"/>',
    chart: '<path d="M3.5 17l5-6 4 3.5 5-8 3 3.5"/><path d="M3.5 20.5h17"/>',
    funnel: '<path d="M4 5.5h16l-6 7.5v5.5l-4-2V13z"/>',
    clock: '<circle cx="12" cy="12" r="8.5"/><path d="M12 7.5V12l3 2"/>',
    memory: '<rect x="6" y="6" width="12" height="12" rx="2.5"/><path d="M9.5 3v3M14.5 3v3M9.5 18v3M14.5 18v3M3 9.5h3M3 14.5h3M18 9.5h3M18 14.5h3"/>',
    block: '<circle cx="12" cy="12" r="8.5"/><path d="M6 6l12 12"/>',
    phone: '<rect x="6.5" y="2.5" width="11" height="19" rx="3"/><path d="M10.5 18.5h3"/>',
    thermo: '<path d="M10 14.5V5a2 2 0 0 1 4 0v9.5a4 4 0 1 1-4 0z"/>',
    search: '<circle cx="11" cy="11" r="6.5"/><path d="M16 16l4.5 4.5"/>',
    terminal: '<rect x="3" y="4.5" width="18" height="15" rx="3.5"/><path d="M7.5 10l3 2.5-3 2.5"/><path d="M13 15h3.5"/>',
    check: '<circle cx="12" cy="12" r="8.5"/><path d="M8.5 12.2l2.4 2.4 4.6-4.9"/>',
    error: '<circle cx="12" cy="12" r="8.5"/><path d="M12 7.5v5.5M12 16.2h.01"/>',
    arrow: '<path d="M9 5.5l7 6.5-7 6.5"/>',
  };
  const icon = (name) => '<svg class="ic" viewBox="0 0 24 24" aria-hidden="true">' + icons[name] + '</svg>';
  const chevron = '<svg class="chev" viewBox="0 0 24 24" aria-hidden="true"><path d="M6 9.5l6 6 6-6"/></svg>';
  const na = '<span class="na">N/A</span>';
  const isNum = (v) => typeof v === 'number' && isFinite(v);
  const esc = (s) => String(s).replace(/[&<>"']/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));
  const clamp = (v) => Math.max(0, Math.min(100, v));
  const fixed = (v, d, unit) => (isNum(v) ? esc(v.toFixed(d)) + (unit ? '<small>' + esc(unit) + '</small>' : '') : na);
  const text = (v, d, unit) => (isNum(v) ? esc(v.toFixed(d)) + (unit ? ' ' + esc(unit) : '') : na);
  const freq = (khz) => (isNum(khz) && khz > 0 ? (khz >= 1000000 ? (khz / 1e6).toFixed(2) + ' GHz' : Math.round(khz / 1000) + ' MHz') : null);
  const hzText = (hz) => (isNum(hz) && hz > 0 ? Math.round(hz / 1e6) + ' MHz' : null);
  const cap = (s) => (s ? s.charAt(0).toUpperCase() + s.slice(1) : '');
  const kv = (rows) => '<dl class="kv">' + rows.map((r) => '<div><dt>' + esc(r[0]) + '</dt><dd>' + r[1] + '</dd></div>').join('') + '</dl>';
  const val = (v) => (v === null || v === undefined || v === '' ? na : esc(v));

  function sourceLabel(s) {
    if (!s) return na;
    return s.indexOf('top-app') >= 0 ? 'Top-app cgroup' : (s === 'procAdj' ? 'Process priority scan' : esc(s));
  }

  function coreMap(cpu) {
    const groups = new Map();
    (cpu.cores || []).forEach((c) => {
      if (!groups.has(c.cluster)) groups.set(c.cluster, []);
      groups.get(c.cluster).push(c);
    });
    return '<div class="cores">' + Array.from(groups.entries()).map(([id, cores]) => {
      const cl = (cpu.clusters || []).find((x) => x.id === id);
      const role = cl ? cl.role : 'unknown';
      const bars = cores.map((c) => '<div class="bar' + (isNum(c.utilPct) ? '' : ' off') + '" title="CPU ' + c.id + '"><i style="transform:scaleY(' +
        (isNum(c.utilPct) ? (clamp(c.utilPct) / 100).toFixed(2) : 0) + ')"></i></div>').join('');
      const ids = cores.map((c) => '<span>' + c.id + '</span>').join('');
      const now = cl ? freq(cl.curKhz) : null;
      const max = cl ? freq(cl.maxKhz) : null;
      return '<div class="cluster"><div class="cl"><b>' + esc(roleLabels[role] || cap(role)) + '</b><span>' + (now ? esc(now) : 'N/A') + '</span>' +
        (max ? '<span>max ' + esc(max) + '</span>' : '') + '</div><div><div class="bars">' + bars + '</div><div class="ids">' + ids + '</div></div></div>';
    }).join('') + '</div>';
  }

  function ruler(f) {
    const max = Math.max(50, Math.ceil(f.p99 / 10) * 10);
    const at = (v) => clamp((v / max) * 100).toFixed(1);
    return '<div class="ruler"><div class="track"></div>' +
      '<i class="mk t" style="left:' + at(1000 / 60) + '%"></i>' +
      '<i class="mk b" style="left:' + at(f.p50) + '%"></i>' +
      '<i class="mk" style="left:' + at(f.p95) + '%"></i>' +
      '<i class="mk" style="left:' + at(f.p99) + '%"></i></div>' +
      '<div class="scale"><span>0 ms</span><span>' + max + ' ms</span></div>' +
      '<div class="legend"><span><i class="t"></i>60 fps target</span><span><i class="b"></i>p50</span><span><i></i>p95 and p99</span></div>';
  }

  function metrics(base, last) {
    const cell = (f, k, d, u) => (f && f.ok ? text(f[k], d, u) : na);
    const rows = [['FPS', 'fps', 1, ''], ['p50', 'p50', 1, 'ms'], ['p95', 'p95', 1, 'ms'], ['p99', 'p99', 1, 'ms'], ['Jank', 'jankPct', 1, '%'], ['Freezes', 'freezes', 0, '']];
    return '<table class="metrics"><thead><tr><th></th><th>Baseline</th><th>Latest</th></tr></thead><tbody>' + rows.map((r) =>
      '<tr><td>' + r[0] + '</td><td>' + cell(base, r[1], r[2], r[3]) + '</td><td>' + cell(last, r[1], r[2], r[3]) + '</td></tr>').join('') + '</tbody></table>';
  }

  function section(key, title, tag, body, open) {
    return '<details data-key="' + key + '"' + (open[key] ? ' open' : '') + '><summary class="rip"><span class="stitle">' + esc(title) + '</span>' +
      (tag || '') + chevron + '</summary><div class="dbody"><div class="dinner">' + body + '</div></div></details>';
  }

  function reading(label, value, pct, sub) {
    const v = isNum(pct) ? clamp(pct) / 100 : 0;
    return '<div><b>' + value + '</b><span>' + esc(label) + '</span><div class="meter"><i style="transform:scaleX(' + v.toFixed(3) + ')"></i></div><em>' + (sub || '') + '</em></div>';
  }

  function pacingBody(a, idle) {
    const f = a.latest && a.latest.ok ? a.latest : (a.baseline && a.baseline.ok ? a.baseline : null);
    if (!f) return '<p>No frame data yet. Frames are measured while a configured game is in the foreground.</p>';
    return (idle ? '<p>Last game session</p>' : '') + ruler(f) + metrics(a.baseline, a.latest);
  }

  function trialsBody(a) {
    const findings = (a.findings || []).map((f) => '<li><b>' + esc(findingLabels[f.id] || f.id) + '</b></li>').join('');
    const trials = (a.trials || []).map((t) => {
      const v = verdictLabels[t.verdict] || [t.verdict, ''];
      return '<li><div class="row2"><b>' + esc(groupLabels[t.group] || t.group) + '</b><span class="tag ' + v[1] + '">' + esc(v[0]) + '</span></div><span>' +
        'fps ' + (isNum(t.fpsBefore) ? t.fpsBefore.toFixed(1) : 'N/A') + ' to ' + (isNum(t.fpsAfter) ? t.fpsAfter.toFixed(1) : 'N/A') +
        ', p95 ' + (isNum(t.p95Before) ? t.p95Before.toFixed(1) : 'N/A') + ' to ' + (isNum(t.p95After) ? t.p95After.toFixed(1) : 'N/A') + ' ms</span></li>';
    }).join('');
    return '<h3>Detected bottlenecks</h3>' +
      (findings ? '<ul class="list">' + findings + '</ul>' : '<p>No bottleneck detected in the current session</p>') +
      (trials ? '<h3>Trials</h3><ul class="list">' + trials + '</ul>' : '');
  }

  function interferenceBody(a) {
    const hot = (a.hotThreads || []).map((t) => '<li><div class="row2"><b>' + esc(t.name) + '</b><span>' + text(t.cpuPct, 0, '%') + ' of a core</span></div><span>wait ' +
      text(t.waitUs, 0, 'us') + ', big cores ' + (isNum(t.bigShare) ? Math.round(t.bigShare * 100) + '%' : 'N/A') + '</span></li>').join('');
    const i = a.interference || {};
    return (hot ? '<ul class="list">' + hot + '</ul>' : '<p>No thread data yet</p>') + kv([
      ['Other processes', text(i.backgroundCpuPct, 0, '% of a core')], ['Interrupts', text(i.irqPerSec, 0, '/s')],
      ['Interrupt skew', text(i.irqSkew, 1, 'x')], ['Busiest interrupt', val(i.irqTop)]
    ]);
  }

  function systemBody(s) {
    const p = s.pressure || {};
    const m = s.memory || {};
    return kv([
      ['CPU pressure', text(p.cpuPct, 1, '%')], ['Memory pressure', text(p.memoryPct, 1, '%')],
      ['Memory stall, all tasks', text(p.memoryFullPct, 1, '%')], ['I/O pressure', text(p.ioPct, 1, '%')],
      ['Available memory', text(m.availMb, 0, 'MB') + (isNum(m.totalMb) ? ' of ' + Math.round(m.totalMb) + ' MB' : '')],
      ['Swap used', text(m.swapUsedMb, 0, 'MB')], ['ZRAM ratio', text(m.zramRatio, 2, 'x')],
      ['Pressure level', levelNames[m.level] || na], ['Game memory', text(m.gameRssMb, 0, 'MB')], ['Game swapped out', text(m.gameSwapMb, 0, 'MB')],
      ['Background apps (RSS)', text(m.backgroundRssMb, 0, 'MB')], ['Swap activity, last window', text(m.swapPagesPerSec, 0, 'pages/s')],
      ['Refaults, last window', text(m.refaultsPerSec, 0, '/s')], ['Direct reclaim scan, last window', text(m.directScanPerSec, 0, 'pages/s')]
    ]);
  }

  function unsupportedBody(t) {
    const list = (t.unsupported || []).map((u) => '<li><b>' + esc(groupLabels[u.name] || u.name) + '</b><span>' + esc(u.reason || 'No usable interface') + '</span></li>').join('');
    return list ? '<ul class="list">' + list + '</ul>' : '<p>Every tweak group has a usable kernel interface on this device</p>';
  }

  const headline = (s) => stateLabels[s.game.state] || cap(s.game.state);

  function dropSignals(p) {
    const signals = [];
    if (p.cpu >= 10) signals.push('CPU scheduling pressure ' + p.cpu.toFixed(0) + '%');
    if (p.mem >= 5) signals.push('memory pressure ' + p.mem.toFixed(0) + '%');
    if (p.io >= 10) signals.push('I/O pressure ' + p.io.toFixed(0) + '%');
    if (p.temp >= 80) signals.push('CPU temperature ' + p.temp.toFixed(0) + ' °C');
    return signals.length ? signals.join(', ') : 'No sampled pressure or heat spike';
  }

  function chart(title, values, max, marks) {
    const x = (i) => (i * 300 / Math.max(1, values.length - 1)).toFixed(1);
    const y = (v) => (60 - Math.min(v, max) * 58 / max).toFixed(1);
    return '<h3>' + title + ' (0 to ' + max + ')</h3><div class="chartBox"><svg viewBox="0 0 300 60" preserveAspectRatio="none" width="100%" height="72" role="img" aria-label="' + title + ' over time">' +
      marks.map((i) => '<line x1="' + x(i) + '" x2="' + x(i) + '" y1="0" y2="60" stroke="var(--neg)" stroke-opacity="0.5"/>').join('') +
      '<polyline fill="none" stroke="currentColor" stroke-width="2" stroke-linejoin="round" stroke-linecap="round" vector-effect="non-scaling-stroke" points="' + values.map((v, i) => x(i) + ',' + y(v)).join(' ') + '"/></svg></div>';
  }

  function timelineBody(raw) {
    const pts = String(raw || '').split('\n').map((l) => l.split(',').map(Number)).filter((a) => a.length === 7 && isFinite(a[1]))
      .map((a) => ({ sec: a[0], fps: a[1], worst: a[2], cpu: a[3], mem: a[4], io: a[5], temp: a[6] }));
    if (pts.length < 2) return '<p>No match data yet. Play, then come back.</p>';
    const mid = pts.map((p) => p.fps).sort((a, b) => a - b)[pts.length >> 1];
    const drops = pts.map((p, i) => ({ p, i })).filter((d) => d.p.worst > 100 || d.p.fps < mid * 0.7);
    const marks = drops.map((d) => d.i);
    const time = (s) => Math.floor(s / 60) + ':' + String(s % 60).padStart(2, '0');
    const long = drops.filter((d) => d.p.worst >= 2000).length;
    const worst = drops.filter((d) => d.p.worst < 2000).sort((a, b) => b.p.worst - a.p.worst).slice(0, 5)
      .map((d) => [time(d.p.sec), esc(Math.round(d.p.fps) + ' fps, ' + d.p.worst + ' ms; ' + dropSignals(d.p))]);
    return chart('FPS', pts.map((p) => p.fps), 90, marks) + chart('Worst frame ms', pts.map((p) => p.worst), 200, marks) +
      chart('CPU scheduling pressure', pts.map((p) => p.cpu), 100, marks) + chart('Memory pressure', pts.map((p) => p.mem), 100, marks) +
      chart('I/O pressure', pts.map((p) => p.io), 100, marks) +
      '<p>Drop markers show nearby system signals sampled about every 1.8 seconds. These signals show correlation, not proof of the game-side cause.</p>' +
      '<h3>Largest drops and nearby signals</h3>' + (worst.length ? kv(worst) : '<p>No in-match drops recorded.</p>') +
      (long ? kv([['Loading or long freezes', long + ' x']]) : '');
  }

  const levelNames = ['Normal', 'Moderate', 'High', 'Critical'];

  function parseInfo(out) {
    const info = {};
    String(out).split('\n').forEach((l) => {
      const i = l.indexOf('=');
      if (i > 0 && l.slice(i + 1).trim()) info[l.slice(0, i)] = l.slice(i + 1).trim();
    });
    return info;
  }

  const homeGroup = (title, rows) => '<section class="homeSection">' + (title ? '<h2>' + esc(title) + '</h2>' : '') + '<dl class="homeRows">' + rows.map((r) =>
    '<div><dt>' + esc(r[0]) + '</dt><dd>' + (r[1] === null || r[1] === undefined || r[1] === '' ? '<span class="na">Unavailable</span>' : esc(r[1])) + '</dd></div>').join('') + '</dl></section>';

  function renderHome(s, info) {
    info = info || {};
    s = s || {};
    const dev = s.device || {};
    const model = info.model || dev.model;
    const kernelInfo = info.kernelInfo || '';
    const kernel = info.kernel || (kernelInfo.match(/Linux version ([^\s]+)/) || [])[1];
    return '<div class="homeBanner"><img src="banner.png" alt="JX Tweaks character artwork"><div class="bannerDetails"><strong>JX Tweaks <span>(' + esc(info.moduleVersion || 'Unknown') + ')</span></strong><span class="bannerApplied">😋 Tweaks Applied</span></div></div>' + homeGroup('', [
      ['Device', model], ['Kernel', kernel], ['Fingerprint', info.fingerprint],
      ['SoC', dev.socName || info.soc], ['Android SDK', info.sdk]
    ]) + '<a class="supportCard" href="https://t.me/jxmodules" target="_blank" rel="noopener noreferrer" aria-label="Support Me by joining us on Telegram">' +
      '<span><strong>Support Me</strong><span>Join us on Telegram</span></span>' +
      '<svg class="ic" viewBox="0 0 24 24" aria-hidden="true"><path d="M7 17 17 7M7 7h10v10"/></svg></a>';
  }

  function liveBody(s) {
    const g = s.game || {};
    const t = s.tweaks || {};
    const a = s.analysis || {};
    const cpu = s.cpu || {};
    const gpu = s.gpu || {};
    const bat = s.battery || {};
    const groups = (t.groups || []).map((x) => groupLabels[x.name] || x.name);
    const active = !!g.state && g.state !== 'idle';
    const working = ['warmup', 'baseline', 'tuning'].indexOf(g.state) >= 0;
    const fps = a.latest && a.latest.ok ? a.latest.fps : null;
    const refresh = a.latest && a.latest.ok && isNum(a.latest.periodMs) && a.latest.periodMs > 0 ? 1000 / a.latest.periodMs : 60;
    const verTag = '<span class="tag ' + (g.verification === 'verified' ? 'good' : (g.verification === 'locked' ? 'bad' : '')) + '">' + esc(verifyLabels[g.verification] || g.verification) + '</span>';
    const sub = g.package ? esc(g.package) : (g.foreground ? 'Foreground: ' + esc(g.foreground) : 'No foreground app reported');
    const note = g.state === 'steady' ? '<p>' + esc(verifyNotes[g.verification] || '') + (g.locked && g.lockReason ? ' (' + esc(g.lockReason) + ')' : '') + '</p>' : '';
    const hero = '<section class="status' + (active ? ' live' : '') + '"><div class="statusTop"><i class="dot' + (working ? ' work' : (active ? ' on' : '')) + '"></i>' +
      '<div class="heroText"><h2 class="state">' + esc(headline(s)) + '</h2><p class="sub">' + sub + '</p></div>' + verTag + '</div>' + note +
      kv([
        ['Profile', (s.profile && s.profile.active && s.profile.active !== 'none') ? esc(cap(s.profile.active)) : 'None'],
        ['Tweaks', t.applied ? 'Applied' + (groups.length ? ': ' + esc(groups.join(', ')) : '') : 'Not applied'],
        ['Thermal throttling', t.cutoff ? 'Stock (Cutoff)' : (t.thermalOff ? 'Disabled' : 'Stock')],
        ['Do not disturb', t.dnd ? 'On' : 'Off'],
        ...(t.unverifiedWrites ? [['Writes without readback', esc(t.unverifiedWrites)]] : []),
      ]) + '</section>';
    const load = '<h3 class="subhead">Load</h3><div class="readings">' + reading('CPU', fixed(cpu.utilPct, 0, '%'), cpu.utilPct) +
      reading('GPU', fixed(gpu.utilPct, 0, '%'), gpu.utilPct, hzText(gpu.curHz) ? esc(hzText(gpu.curHz)) : '') +
      reading('Frame rate', fixed(fps, 0), isNum(fps) ? fps / refresh * 100 : null, isNum(fps) ? 'fps' : '') + '</div>';
    const cores = '<h3 class="subhead">CPU cores</h3>' + coreMap(cpu);
    const temps = '<h3 class="subhead">Temperature</h3><div class="readings"><div><b>' + fixed(cpu.tempC, 1, '°C') + '</b><span>CPU</span><em>' +
      (cpu.tempShared && isNum(cpu.tempC) ? 'SoC sensor' : '') + '</em></div><div><b>' + fixed(gpu.tempC, 1, '°C') + '</b><span>GPU</span><em>' +
      (gpu.tempShared && isNum(gpu.tempC) ? 'SoC sensor' : '') + '</em></div><div><b>' + fixed(bat.tempC, 1, '°C') + '</b><span>Battery</span><em></em></div></div>' +
      kv([['Battery level', isNum(bat.levelPct) && bat.levelPct >= 0 ? esc(bat.levelPct) + '%' : na], ['Battery state', val(bat.status)]]);
    const source = kv([['Game detection', sourceLabel((s.daemon || {}).foregroundSource)],
      ['Frame source', esc(sourceNames[(s.daemon || {}).frameSource] || 'N/A')]]);
    return hero + load + cores + temps + source;
  }

  function renderAnalysis(s, open, timeline) {
    if (!s) return '';
    const g = s.game || {};
    const t = s.tweaks || {};
    const a = s.analysis || {};
    open = open || {};
    const targetTag = a.latest && a.latest.ok ? '<span class="tag ' + (a.targetMet ? 'good' : '') + '">' + (a.targetMet ? 'Target met' : 'Below target') + '</span>' : '';
    return '<h3 class="subhead" data-key="analysis">Analysis</h3><div class="group">' +
      section('pacing', 'Frame pacing', targetTag, pacingBody(a, g.state === 'idle'), open, 'gauge') +
      section('timeline', 'Match timeline', '', timelineBody(timeline), open, 'chart') +
      section('bottlenecks', 'Bottlenecks and trials', '', trialsBody(a), open, 'funnel') +
      section('interference', 'Scheduling and interrupts', '', interferenceBody(a), open, 'clock') +
      section('system', 'Memory and storage pressure', '', systemBody(s), open, 'memory') +
      section('unsupported', 'Unsupported tweaks', '<span class="tag">' + (t.unsupported || []).length + '</span>', unsupportedBody(t), open, 'block') + '</div>';
  }

  function parseApps(out) {
    const seen = new Map();
    String(out).split('\n').forEach((line) => {
      const m = /^([us]):(\S+)$/.exec(line.trim());
      if (m && pkgPattern.test(m[2]) && !seen.has(m[2])) seen.set(m[2], { pkg: m[2], user: m[1] === 'u', label: m[2] });
    });
    return Array.from(seen.values());
  }

  function visibleApps(apps, cfg, filter, query) {
    const q = query.trim().toLowerCase();
    return apps.filter((a) => {
      if (filter === 'user' && !a.user) return false;
      if (filter === 'games' && !cfg[a.pkg]) return false;
      return !q || a.label.toLowerCase().indexOf(q) >= 0 || a.pkg.toLowerCase().indexOf(q) >= 0;
    }).sort((x, y) => {
      const cx = cfg[x.pkg] ? 0 : 1;
      const cy = cfg[y.pkg] ? 0 : 1;
      return cx - cy || x.label.localeCompare(y.label);
    });
  }

  function switchBtn(act, on, label, off) {
    return '<button type="button" class="switch" role="switch" data-act="' + act + '" aria-checked="' + (on ? 'true' : 'false') + '" aria-label="' + esc(label) + '"' + (off ? ' disabled' : '') + '></button>';
  }

  const profileNotes = { balanced: 'Minimum clock at 60% of maximum', performance: 'Clocks held at maximum' };

  const scaleMin = 10, scaleMax = 100, scaleStep = 5;
  const snapScale = (v) => {
    const n = Math.round(Number(v) / scaleStep) * scaleStep;
    return Number.isFinite(n) ? Math.min(scaleMax, Math.max(scaleMin, n)) : scaleMax;
  };
  const fillPct = (h) => Math.round(((h - scaleMin) * 1000) / (scaleMax - scaleMin)) / 10;
  const scaleX = (h) => (h / 100).toFixed(2) + 'x';
  const scaleText = (h) => scaleX(h) + ' (' + h + '%)';

  function refreshLine(pkg, cur, rf) {
    const info = rf || {};
    const rates = Array.isArray(info.rates) ? info.rates : [];
    const usable = info.available === true && rates.length > 1;
    const own = info.state === 'failed' && info.package === pkg && info.reason;
    let hint = 'Held while the game runs, then restored';
    if (!rf) hint = 'Waiting for JXDaemon';
    else if (!usable) hint = 'Not supported on this device';
    else if (own) hint = info.reason;
    else if (cur.refresh && rates.indexOf(cur.refresh) < 0) hint = 'Saved ' + cur.refresh + ' Hz is not supported by this display';
    else if (info.state === 'active' && info.package === pkg && info.effective === 'mismatch') hint = 'Display did not follow, this device may control its own refresh rate';
    const opts = '<option value="0"' + (cur.refresh && rates.indexOf(cur.refresh) >= 0 ? '' : ' selected') + '>Default</option>' +
      (usable ? rates.map((r) => '<option value="' + r + '"' + (r === cur.refresh ? ' selected' : '') + '>' + r + ' Hz</option>').join('') : '');
    return '<div class="line"><span>Lock Refresh Rate<em' + (own || (cur.refresh && usable && rates.indexOf(cur.refresh) < 0) ? ' class="warn"' : '') + '>' + esc(hint) + '</em></span>' +
      '<select class="rfSelect" aria-label="Lock Refresh Rate"' + (usable ? '' : ' disabled') + '>' + opts + '</select></div>';
  }

  function downscaleLines(pkg, cur, ds) {
    const info = ds || {};
    const off = info.available === false && !cur.downscale;
    const own = info.state === 'failed' && info.package === pkg && info.reason;
    let hint = 'Applied at launch, the game restarts once';
    if (off) hint = 'Not supported on this device';
    else if (own) hint = info.reason;
    else if (info.available && (info.min > scaleMin || (info.max && info.max < scaleMax))) hint = 'This device accepts ' + scaleX(info.min) + ' to ' + scaleX(info.max);
    const sw = '<div class="line"><span>Enable Downscaling<em' + (own ? ' class="warn"' : '') + '>' + esc(hint) + '</em></span>' + switchBtn('downscale', !!cur.downscale, 'Enable Downscaling', off) + '</div>';
    if (!cur.downscale) return sw;
    return sw + '<div class="line stack dsBlock"><div class="dsHead"><span>Resolution scale</span><b class="dsValue">' + scaleText(cur.downscale) + '</b></div>' +
      '<input type="range" class="dsRange" style="--fill:' + fillPct(cur.downscale) + '%" min="' + scaleMin + '" max="' + scaleMax + '" step="' + scaleStep + '" value="' + cur.downscale + '" aria-label="Downscale multiplier" aria-valuetext="' + scaleText(cur.downscale) + '">' +
      '<div class="dsEnds"><span>' + scaleX(scaleMin) + '</span><span>' + scaleX(scaleMax) + '</span></div></div>';
  }

  function appRow(a, c, open, running, icons, thermalOk, ds, rf) {
    const tags = running ? '<span class="tag live">Running</span>' : '';
    const chips = c ? [c.tweaks ? 'Tweaks ' + cap(c.profile) : '', c.dnd ? 'DND' : '', c.thermal ? 'No throttling' : '', c.downscale ? 'Scale ' + scaleX(c.downscale) : '', c.refresh ? c.refresh + ' Hz' : ''].filter(Boolean) : [];
    const meta = chips.length ? '<span class="appMeta">' + esc(chips.join(' · ')) + '</span>' : '';
    const letter = esc((a.label.charAt(0) || '?').toUpperCase());
    const img = icons ? '<img src="ksu://icon/' + esc(a.pkg) + '" alt="" loading="lazy" decoding="async">' : '';
    const cur = Object.assign({ tweaks: false, dnd: false, profile: 'balanced', thermal: false, downscale: 0, refresh: 0 }, c);
    const noThermal = thermalOk === false && !cur.thermal;
    const hint = noThermal ? 'Not supported on this device' : 'Cutoff restores stock at 47 °C battery';
    const panel = open ? '<div class="panel"><div class="panelWrap"><div class="panelBody"><div class="line"><span>Apply Tweaks</span>' + switchBtn('tweaks', cur.tweaks, 'Apply Tweaks') + '</div>' +
      '<div class="line"><span>Turn on DND</span>' + switchBtn('dnd', cur.dnd, 'Turn on DND') + '</div>' +
      '<div class="line"><span>Disable Thermal Throttling<em>' + hint + '</em></span>' + switchBtn('thermal', cur.thermal, 'Disable Thermal Throttling', noThermal) + '</div>' +
      downscaleLines(a.pkg, cur, ds) +
      refreshLine(a.pkg, cur, rf) +
      '<div class="line stack"><span>Profile</span><div class="choice" role="radiogroup" aria-label="Profile">' + profiles.map((p) => '<button type="button" class="rip" role="radio" data-act="profile" data-profile="' + p + '" aria-checked="' +
        (cur.profile === p ? 'true' : 'false') + '"><i></i><span><b>' + cap(p) + '</b><em>' + profileNotes[p] + '</em></span></button>').join('') + '</div></div>' +
      '<div class="launchRow"><button type="button" class="launchBtn rip" data-act="launch" aria-label="Launch ' + esc(a.label) + '"><span>Launch ' + esc(a.label) + '</span></button></div></div></div></div>' : '';
    return '<div class="app spotlight' + (open ? ' open' : '') + '" data-pkg="' + esc(a.pkg) + '"><button type="button" class="appHead rip" data-act="open" aria-expanded="' + (open ? 'true' : 'false') +
      '"><span class="avatar" data-l="' + letter + '">' + img + '</span><span class="appText"><span class="appName">' + esc(a.label) + '</span>' +
      (a.label !== a.pkg ? '<span class="appPkg">' + esc(a.pkg) + '</span>' : '') + meta + '</span><span class="appTags">' + tags + '</span>' + chevron + '</button>' + panel + '</div>';
  }

  function renderApps(list, cfg, openPkg, runningPkg, icons, thermalOk, error, ds, rf) {
    if (error) return '<div class="empty">' + icon('error') + 'Could not load installed apps<button type="button" class="retry" data-retry-apps>Retry</button></div>';
    if (!list.length) return '<div class="apps"><div class="empty">' + icon('search') + 'No apps match</div></div>';
    const tuned = list.filter((a) => cfg[a.pkg]).length;
    return '<div class="apps">' + list.map((a, i) => (tuned && tuned < list.length && (i === 0 || i === tuned)
      ? '<div class="subhead" data-key="' + (i ? 'rest' : 'tuned') + '">' + (i ? 'Other apps' : 'Tuned games') + '</div>' : '') +
      appRow(a, cfg[a.pkg], a.pkg === openPkg, a.pkg === runningPkg, icons, thermalOk, ds, rf)).join('') + '</div>';
  }

  function parseLog(out) {
    return String(out).split('\n').map((line) => {
      const p = line.split('\t');
      if (p.length < 3 || (p[1] !== 'S' && p[1] !== 'E')) return null;
      return { t: Number(p[0]), level: p[1], msg: p.slice(2).join(' ') };
    }).filter(Boolean).reverse();
  }

  function stamp(sec) {
    const d = new Date(sec * 1000);
    if (isNaN(d.getTime())) return 'N/A';
    const time = String(d.getHours()).padStart(2, '0') + ':' + String(d.getMinutes()).padStart(2, '0') + ':' + String(d.getSeconds()).padStart(2, '0');
    return time;
  }

  function fullStamp(sec) {
    const d = new Date(sec * 1000);
    return isNaN(d.getTime()) ? '' : d.toLocaleString();
  }

  function renderLog(entries, filter, error) {
    if (error) return '<div class="logs"><div class="empty">' + icon('error') + 'Could not load debug logs</div></div>';
    const list = entries.filter((e) => filter === 'all' || e.level === filter);
    if (!list.length) return '<div class="logs"><div class="empty">' + icon('terminal') + 'No log entries yet</div></div>';
    return '<div class="logs">' + list.map((e) => '<div class="log ' + (e.level === 'E' ? 'e' : 's') + '"><div class="meta"><time title="' + esc(fullStamp(e.t)) + '">' + stamp(e.t) +
      '</time><span class="lvl ' + (e.level === 'E' ? 'e' : 's') + '">' + (e.level === 'E' ? 'ERROR' : 'OK') + '</span></div><p>' + esc(e.msg) + '</p></div>').join('') + '</div>';
  }

  if (typeof module !== 'undefined' && module.exports) {
    module.exports = { parseInfo, renderHome, renderAnalysis, parseApps, visibleApps, renderApps, parseLog, renderLog, pkgPattern, snapScale, scaleText };
    return;
  }

  let callbackSeq = 0;
  const hostAvailable = () => typeof ksu !== 'undefined' && ksu && typeof ksu.exec === 'function';
  const reduceMotion = !!(window.matchMedia && matchMedia('(prefers-reduced-motion: reduce)').matches);
  const emphasized = 'cubic-bezier(0.2, 0, 0, 1)';
  const tabInfo = {
    home: ['Device', ''],
    games: ['Games', 'Apps JXDaemon tunes while they run'],
    debug: ['Debug', 'Analysis and log from JXDaemon']
  };

  function exec(cmd) {
    return new Promise((resolve, reject) => {
      if (!hostAvailable()) { reject(new Error('host')); return; }
      const name = 'jxExec' + Date.now() + '_' + (callbackSeq++);
      const timer = setTimeout(() => { window[name] = () => { delete window[name]; }; reject(new Error('timeout')); }, 10000);
      window[name] = (errno, stdout, stderr) => { clearTimeout(timer); delete window[name]; resolve({ errno, stdout: stdout || '', stderr: stderr || '' }); };
      try { ksu.exec(cmd, '{}', name); } catch (e) { clearTimeout(timer); delete window[name]; reject(e); }
    });
  }

  const ctl = (args) => exec(daemonCmd + ' ctl ' + args);
  const $ = (id) => document.getElementById(id);
  const state = { tab: 'home', status: null, statusLoaded: false, raw: '', open: {}, apps: [], cfg: {}, appFilter: 'all', query: '', openPkg: null, appLimit: 80, appsVisibleCount: 0, icons: false, logs: [], logFilter: 'all', busy: false, tick: 0, appsLoaded: false, appsError: false, appsHandoffDone: false, appsHandoffTimer: null, logsLoaded: false, logsError: false, homeLoaded: false, homeHandoffDone: false, homeHandoffTimer: null, analysisHandoffDone: false, analysisHandoffTimer: null, drawn: '', info: {} };

  const keyOf = (n) => (n.nodeType === 1 ? n.dataset.pkg || n.dataset.key || '' : '');
  const isRipple = (n) => n.nodeType === 1 && n.classList.contains('ripple');
  const nextKid = (n) => { while (n && isRipple(n)) n = n.nextSibling; return n; };

  function syncAttrs(a, b) {
    Array.from(a.attributes).forEach((x) => { if (!b.hasAttribute(x.name)) a.removeAttribute(x.name); });
    Array.from(b.attributes).forEach((x) => { if (a.getAttribute(x.name) !== x.value) a.setAttribute(x.name, x.value); });
  }

  function sync(a, b) {
    const keyed = new Map();
    for (let n = nextKid(a.firstChild); n; n = nextKid(n.nextSibling)) { const k = keyOf(n); if (k) keyed.set(k, n); }
    let cur = nextKid(a.firstChild);
    Array.from(b.childNodes).forEach((nb) => {
      const k = keyOf(nb);
      let na = k ? keyed.get(k) : cur;
      if (k) keyed.delete(k);
      else if (na && (keyOf(na) || na.nodeType !== nb.nodeType || na.nodeName !== nb.nodeName)) na = null;
      if (!na) { a.insertBefore(document.importNode(nb, true), cur); return; }
      if (na === cur) cur = nextKid(cur.nextSibling);
      else a.insertBefore(na, cur);
      if (na.nodeType !== 1) {
        if (na.nodeValue !== nb.nodeValue) {
          const parent = na.parentElement;
          const numeric = /^\s*-?[\d,.]+(?:\s|$)/.test(na.nodeValue) && /^\s*-?[\d,.]+(?:\s|$)/.test(nb.nodeValue);
          if (numeric && parent && parent.matches('.readings b, .kv dd, .homeRows dd, .cl span, .metrics td') && !reduceMotion && parent.animate) {
            parent.getAnimations().forEach((a) => a.cancel());
            parent.animate([{ opacity: 0.68, transform: 'translateY(2px)' }, { opacity: 1, transform: 'translateY(0)' }], { duration: 200, easing: emphasized });
          }
          na.nodeValue = nb.nodeValue;
        }
        return;
      }
      syncAttrs(na, nb);
      sync(na, nb);
    });
    while (cur) {
      const n = cur;
      cur = nextKid(cur.nextSibling);
      n.remove();
    }
  }

  function patch(el, html) {
    const tpl = document.createElement('template');
    tpl.innerHTML = html;
    sync(el, tpl.content);
  }

  const listSkeleton = (n) => '<div class="skel skelApps" aria-hidden="true">' + '<div class="skelRow"><i class="sa skeletonBlock"></i><span class="sb"><i class="skeletonBlock"></i><i class="skeletonBlock"></i></span></div>'.repeat(n) + '</div>';
  const logSkeleton = (n) => '<div class="skel skelLogs" aria-hidden="true">' + '<div class="skelLog"><i class="skeletonBlock"></i><i class="skeletonBlock"></i><i class="skeletonBlock"></i></div>'.repeat(n) + '</div>';
  const emptySkeleton = () => '<div class="empty skelEmpty" aria-hidden="true"><i class="skeletonBlock"></i><i class="skeletonBlock"></i></div>';
  const handoff = (skeletonHtml, contentHtml, loaded) => '<div class="handoff' + (loaded ? ' ready' : '') + '" aria-busy="' + (!loaded) + '"><div class="handoffSkeleton">' + skeletonHtml + '</div><div class="handoffContent"' + (loaded ? '' : ' aria-hidden="true"') + '>' + contentHtml + '</div></div>';
  const homeSkeleton = () => '<div class="homeSkeleton" aria-hidden="true"><div class="homeSkeletonBanner skeletonBlock"></div>' +
    '<section class="homeSection"><div class="homeRows">' + '<div><i class="skeletonBlock"></i><i class="skeletonBlock"></i></div>'.repeat(5) + '</div></section></div>';
  const analysisSkeleton = () => '<div class="analysisSkeleton" aria-hidden="true"><i class="skeletonBlock"></i>' +
    '<div class="analysisSkeletonCard"><i class="skeletonBlock"></i><i class="skeletonBlock"></i></div>'.repeat(6) + '</div>';

  let loads = 0;
  let activeAppAnimation = null;

  function progress(on) {
    loads = Math.max(0, loads + (on ? 1 : -1));
    $('progress').classList.toggle('on', loads > 0);
  }

  function toast(msg) {
    const el = $('toast');
    el.textContent = msg;
    el.classList.add('show');
    clearTimeout(toast.timer);
    toast.timer = setTimeout(() => el.classList.remove('show'), 2400);
  }

  function renderLive() {
    const s = state.status;
    const dot = $('liveDot');
    dot.className = 'dot' + (s ? (s.game && s.game.state !== 'idle' ? ' work' : ' on') : '');
    $('liveText').textContent = !hostAvailable() ? 'No host' : (s ? (s.game && s.game.state !== 'idle' ? 'Game active' : 'Daemon running') : 'Daemon offline');
  }

  function drawHome() {
    const content = renderHome(state.status, state.info);
    if (state.homeLoaded && state.homeHandoffDone) patch($('home'), content);
    else {
      patch($('home'), handoff(homeSkeleton(), content, state.homeLoaded));
      if (state.homeLoaded && !state.homeHandoffTimer) state.homeHandoffTimer = setTimeout(() => {
        state.homeHandoffDone = true;
        state.homeHandoffTimer = null;
        $('home').innerHTML = renderHome(state.status, state.info);
      }, 260);
    }
    renderLive();
  }

  function drawAnalysis() {
    const content = state.status ? renderAnalysis(state.status, state.open, state.timeline) : '<div class="notice"><h2>JXDaemon data unavailable</h2><p>Live analysis will appear when JXDaemon is running.</p></div>';
    if (state.statusLoaded && (!state.status || state.analysisHandoffDone)) {
      clearTimeout(state.analysisHandoffTimer);
      state.analysisHandoffTimer = null;
      state.analysisHandoffDone = true;
      patch($('analysis'), content);
    }
    else {
      patch($('analysis'), state.statusLoaded ? handoff(analysisSkeleton(), content, true) : handoff(analysisSkeleton(), '', false));
      if (state.statusLoaded && !state.analysisHandoffTimer) state.analysisHandoffTimer = setTimeout(() => {
        state.analysisHandoffDone = true;
        state.analysisHandoffTimer = null;
        $('analysis').innerHTML = state.status ? renderAnalysis(state.status, state.open, state.timeline) : '<div class="notice"><h2>JXDaemon data unavailable</h2><p>Live analysis will appear when JXDaemon is running.</p></div>';
      }, 260);
    }
  }

  function drawTab() {
    if (state.tab === 'home') drawHome();
    else {
      if (state.tab === 'debug') drawAnalysis();
      renderLive();
    }
  }

  async function loadInfo(kind) {
    if (!hostAvailable()) return;
    try {
      Object.assign(state.info, parseInfo((await exec(profilerCmd + ' ' + kind)).stdout));
    } catch (e) {
      delete state.info.thermal;
    }
    if (state.tab === 'home') drawHome();
  }

  async function loadModuleVersion() {
    if (!hostAvailable()) return;
    try {
      const result = await exec("sed -n 's/^version=//p' " + modDir + '/module.prop');
      state.info.moduleVersion = result.stdout.trim();
    } catch (e) {
      state.info.moduleVersion = '';
    }
    if (state.tab === 'home') drawHome();
  }

  async function refreshStatus() {
    if (state.busy || !hostAvailable()) return;
    state.busy = true;
    try {
      const r = await ctl('status');
      const line = state.open.timeline && state.tab === 'debug' ? (await ctl('timeline')).stdout : state.timeline;
      if (r.stdout !== state.raw || line !== state.timeline) {
        state.timeline = line;
        state.raw = r.stdout;
        const s = JSON.parse(r.stdout);
        state.status = s && s.running ? s : null;
        drawTab();
        if (state.tab === 'games' && appsKey() !== state.drawn) drawApps();
      }
    } catch (e) {
      state.raw = '';
      state.status = null;
      drawTab();
    }
    state.busy = false;
    state.statusLoaded = true;
    if (state.tab === 'debug') drawAnalysis();
  }

  const runningPkg = () => (state.status && state.status.game && state.status.game.state !== 'idle' ? state.status.game.package : '');
  const thermalOk = () => !(state.status && state.status.tweaks && (state.status.tweaks.unsupported || []).some((u) => u.name === 'thermalControl'));
  const dsInfo = () => (state.status && state.status.downscale) || null;
  const rfInfo = () => (state.status && state.status.refresh) || null;
  const appsKey = () => {
    const d = dsInfo() || {};
    const r = rfInfo() || {};
    return (r.available === true) + ':' + (r.rates || []).join('/') + ':' + (r.state === 'failed' ? r.package + r.reason : '') + ':' + runningPkg() + ':' + thermalOk() + ':' + (d.available !== false) + ':' + (d.state === 'failed' ? d.package + d.reason : '');
  };

  function drawApps() {
    const list = visibleApps(state.apps, state.cfg, state.appFilter, state.query);
    const shown = list.slice(0, state.appLimit);
    state.appsVisibleCount = list.length;
    const content = renderApps(shown, state.cfg, state.openPkg, runningPkg(), state.icons, thermalOk(), state.appsError, dsInfo(), rfInfo()) +
      (shown.length < list.length ? '<div class="appMore" role="status">Showing ' + shown.length + ' of ' + list.length + ' apps</div>' : '');
    const showContent = state.appsLoaded && (state.appsHandoffDone || state.appsError || (!list.length && state.apps.length > 0));
    const skeletonHtml = !list.length && state.appsLoaded ? emptySkeleton() : listSkeleton(state.appsLoaded ? Math.min(list.length, 7) : 7);
    const html = showContent ? content : handoff(skeletonHtml, content, state.appsLoaded);
    state.drawn = appsKey();
    $('appCount').textContent = shown.length < list.length ? shown.length + ' of ' + list.length : list.length + ' of ' + state.apps.length;
    if (html === state.appsHtml) return;
    state.appsHtml = html;
    patch($('appList'), html);
    if (state.appsLoaded && !showContent && !state.appsHandoffDone && !state.appsHandoffTimer) state.appsHandoffTimer = setTimeout(() => {
      state.appsHandoffDone = true;
      state.appsHandoffTimer = null;
      const currentList = visibleApps(state.apps, state.cfg, state.appFilter, state.query);
      const current = renderApps(currentList.slice(0, state.appLimit), state.cfg, state.openPkg, runningPkg(), state.icons, thermalOk(), state.appsError, dsInfo(), rfInfo()) +
        (state.appLimit < currentList.length ? '<div class="appMore" role="status">Showing ' + state.appLimit + ' of ' + currentList.length + ' apps</div>' : '');
      state.appsHtml = current;
      $('appList').innerHTML = current;
    }, 260);
  }

  async function loadApps() {
    progress(true);
    try {
      const r = await exec(profilerCmd + ' apps');
      state.apps = parseApps(r.stdout);
      state.appsError = false;
      if (typeof ksu.getPackagesInfo === 'function' && state.apps.length) {
        try {
          const info = JSON.parse(ksu.getPackagesInfo(JSON.stringify(state.apps.map((a) => a.pkg))));
          const labels = new Map(info.map((i) => [i.packageName, i.appLabel]));
          state.apps.forEach((a) => { if (labels.get(a.pkg)) a.label = labels.get(a.pkg); });
          state.icons = true;
        } catch (e) {
          state.icons = false;
        }
      }
    } catch (e) {
      state.appsError = true;
      toast('Could not list installed apps');
    }
    state.appsLoaded = true;
    await loadCfg();
    drawApps();
    progress(false);
  }

  async function loadCfg() {
    try {
      const r = await ctl('games');
      const g = JSON.parse(r.stdout);
      state.cfg = {};
      (g.games || []).forEach((x) => { state.cfg[x.package] = { tweaks: x.tweaks, dnd: x.dnd, profile: x.profile, thermal: !!x.thermal, downscale: x.downscale ? snapScale(x.downscale) : 0, refresh: x.refresh || 0 }; });
    } catch (e) {
      state.cfg = {};
    }
  }

  async function saveGame(pkg, c) {
    if (!pkgPattern.test(pkg) || profiles.indexOf(c.profile) < 0) return;
    try {
      const r = await ctl('set ' + pkg + ' ' + (c.tweaks ? 1 : 0) + ' ' + (c.dnd ? 1 : 0) + ' ' + c.profile + ' ' + (c.thermal ? 1 : 0) + ' ' + (c.downscale ? snapScale(c.downscale) : 0) + ' ' + (c.refresh > 0 ? c.refresh : 0));
      if (r.stdout.trim() !== 'ok') throw new Error(r.stdout || 'rejected');
      if (c.tweaks || c.dnd || c.thermal || c.downscale || c.refresh) state.cfg[pkg] = c; else delete state.cfg[pkg];
    } catch (e) {
      toast('Could not save, is JXDaemon running');
      await loadCfg();
    }
    drawApps();
    refreshStatus();
  }

  async function loadLogs(manual) {
    const btn = $('logRefresh');
    const wasLoaded = state.logsLoaded;
    if (manual) { progress(true); btn.setAttribute('aria-busy', 'true'); }
    try {
      let r = await exec(daemonCmd + ' log 300');
      if (!r.stdout.trim()) r = await exec('tail -n 300 ' + dataDir + '/jx.log');
      if (state.logsLoaded && r.stdout === state.logRaw) {
        if (manual) { progress(false); btn.removeAttribute('aria-busy'); }
        return;
      }
      state.logRaw = r.stdout;
      state.logs = parseLog(r.stdout);
      state.logsError = false;
    } catch (e) {
      state.logRaw = null;
      if (!state.logsLoaded) { state.logs = []; state.logsError = true; }
    }
    state.logsLoaded = true;
    const content = renderLog(state.logs, state.logFilter, state.logsError);
    const visibleCount = state.logs.filter((e) => state.logFilter === 'all' || e.level === state.logFilter).length;
    patch($('logList'), wasLoaded || state.logsError ? content : handoff(visibleCount ? logSkeleton(Math.min(visibleCount, 6)) : emptySkeleton(), content, true));
    if (!wasLoaded && !state.logsError) setTimeout(() => { $('logList').innerHTML = renderLog(state.logs, state.logFilter, false); }, 260);
    if (manual) { progress(false); btn.removeAttribute('aria-busy'); }
  }

  function copyLog() {
    const rows = state.logs.filter((e) => state.logFilter === 'all' || e.level === state.logFilter);
    const body = rows.map((e) => fullStamp(e.t) + '  ' + (e.level === 'E' ? 'ERROR' : 'OK') + '  ' + e.msg).join('\n');
    const done = () => toast(rows.length ? 'Copied ' + rows.length + ' log lines' : 'Nothing to copy');
    const legacy = () => {
      const box = document.createElement('textarea');
      box.value = body;
      box.style.cssText = 'position:fixed;opacity:0';
      document.body.appendChild(box);
      box.select();
      try { document.execCommand('copy'); done(); } catch (e) { toast('Copy not allowed here'); }
      box.remove();
    };
    if (navigator.clipboard && navigator.clipboard.writeText) navigator.clipboard.writeText(body).then(done, legacy);
    else legacy();
  }

  function setTab(tab) {
    const tabs = ['home', 'games', 'debug'];
    const previousIndex = tabs.indexOf(state.tab);
    state.tab = tab;
    document.body.dataset.tab = tab;
    ['home', 'games', 'debug'].forEach((t) => { $(t).hidden = t !== tab; });
    document.querySelectorAll('.tabs button[data-tab]').forEach((b) => b.setAttribute('aria-selected', b.dataset.tab === tab ? 'true' : 'false'));
    positionIndicator();
    const panel = $(tab);
    if (!reduceMotion && panel.animate) {
      panel.getAnimations().forEach((a) => a.cancel());
      panel.animate([{ opacity: 0, transform: 'translateX(' + (tabs.indexOf(tab) > previousIndex ? '10px' : '-10px') + ')' }, { opacity: 1, transform: 'translateX(0)' }], { duration: 200, easing: emphasized });
    }
    if (document.activeElement && document.activeElement.blur) document.activeElement.blur();
    $('pageTitle').textContent = tabInfo[tab][0];
    $('pageSub').textContent = tabInfo[tab][1];
    if (tab === 'home') { drawHome(); refreshStatus(); loadInfo('live'); }
    if (tab === 'games') {
      if (!state.appsLoaded) { state.appsHtml = ''; drawApps(); loadApps(); } else drawApps();
      refreshStatus();
    }
    if (tab === 'debug') {
      drawAnalysis();
      if (!state.logsLoaded) patch($('logList'), handoff(logSkeleton(6), renderLog(state.logs, state.logFilter), false));
      loadLogs(true);
      refreshStatus();
    }
    window.scrollTo(0, 0);
  }

  function segment(container, handler) {
    container.addEventListener('click', (e) => {
      const b = e.target.closest('button[data-filter]');
      if (!b) return;
      container.querySelectorAll('button').forEach((x) => x.setAttribute('aria-pressed', x === b ? 'true' : 'false'));
      handler(b.dataset.filter);
    });
  }

  function toggleDetails(d) {
    const body = d.querySelector('.dbody');
    const opening = !state.open[d.dataset.key];
    state.open[d.dataset.key] = opening;
    body.getAnimations().forEach((a) => a.cancel());
    if (reduceMotion || !body.animate) { d.open = opening; return; }
    if (opening) {
      d.open = true;
      body.animate([{ height: '0px', opacity: 0 }, { height: body.offsetHeight + 'px', opacity: 1 }], { duration: 320, easing: emphasized });
      return;
    }
    const anim = body.animate([{ height: body.offsetHeight + 'px', opacity: 1 }, { height: '0px', opacity: 0 }], { duration: 220, easing: emphasized, fill: 'forwards' });
    anim.onfinish = () => { d.open = false; anim.cancel(); };
  }

  async function launchApp(pkg, label) {
    if (!pkgPattern.test(pkg)) return;
    const intent = 'android.intent.category.LAUNCHER';
    const cmd = 'c=$(cmd package resolve-activity --brief -c ' + intent + ' ' + pkg + ' 2>/dev/null | tail -n 1); case "$c" in */*) am start -n "$c" > /dev/null 2>&1 && echo launched ;; *) monkey -p ' + pkg + ' -c ' + intent + ' 1 2>&1 | grep -q "Events injected: 1" && echo launched ;; esac';
    try {
      const r = await exec(cmd);
      toast(r.stdout.indexOf('launched') >= 0 ? 'Launching ' + label : 'Could not launch ' + label);
    } catch (e) {
      toast('Could not launch ' + label);
    }
  }

  function toggleApp(row, pkg) {
    if (activeAppAnimation) { activeAppAnimation.cancel(); activeAppAnimation = null; }
    const opening = state.openPkg !== pkg;
    const panel = !opening ? row.querySelector('.panel') : null;
    const apply = () => {
      state.openPkg = opening ? pkg : null;
      drawApps();
      if (opening && !reduceMotion) requestAnimationFrame(() => { const r = document.querySelector('.app.open'); if (r) r.scrollIntoView({ block: 'nearest', behavior: 'smooth' }); });
    };
    if (!panel || reduceMotion || !panel.animate) { apply(); return; }
    state.openPkg = null;
    activeAppAnimation = panel.animate([{ height: panel.offsetHeight + 'px', opacity: 1 }, { height: '0px', opacity: 0 }], { duration: 220, easing: emphasized });
    activeAppAnimation.onfinish = () => { activeAppAnimation = null; apply(); };
  }

  function ripples() {
    document.addEventListener('pointerdown', (e) => {
      if (reduceMotion || e.button > 0) return;
      const host = e.target.closest && e.target.closest('.rip');
      if (!host || host.disabled) return;
      const r = host.getBoundingClientRect();
      const size = Math.hypot(Math.max(e.clientX - r.left, r.right - e.clientX), Math.max(e.clientY - r.top, r.bottom - e.clientY)) * 2;
      const d = document.createElement('span');
      d.className = 'ripple';
      d.style.cssText = 'width:' + size + 'px;height:' + size + 'px;left:' + (e.clientX - r.left - size / 2) + 'px;top:' + (e.clientY - r.top - size / 2) + 'px';
      host.appendChild(d);
      d.addEventListener('animationend', () => d.remove());
    }, { passive: true });
    document.addEventListener('pointercancel', () => document.querySelectorAll('.ripple').forEach((x) => x.remove()), { passive: true });
  }

  function positionIndicator() {
    const nav = document.querySelector('.tabs');
    const selected = nav.querySelector('button[aria-selected="true"]');
    if (!selected) return;
    const nr = nav.getBoundingClientRect();
    const r = selected.getBoundingClientRect();
    const desktop = window.innerWidth >= 840;
    nav.style.setProperty('--indicator-x', (r.left + r.width / 2 - nr.left - (desktop ? 40 : 32)) + 'px');
    nav.style.setProperty('--indicator-y', (r.top + (desktop ? 4 : 0) - nr.top) + 'px');
  }

  function pointerEffects() {
    const desktop = window.matchMedia && matchMedia('(hover: hover) and (pointer: fine)');
    if (!desktop || !desktop.matches) return;
    document.addEventListener('pointermove', (e) => {
      if (e.pointerType !== 'mouse') return;
      const spot = e.target.closest && e.target.closest('.spotlight');
      if (spot) {
        const r = spot.getBoundingClientRect();
        spot.style.setProperty('--spot-x', (e.clientX - r.left) + 'px');
        spot.style.setProperty('--spot-y', (e.clientY - r.top) + 'px');
      }
      const btn = e.target.closest && e.target.closest('.magnetic');
      if (btn) {
        const r = btn.getBoundingClientRect();
        btn.style.setProperty('--mag-x', ((e.clientX - r.left - r.width / 2) * 0.05).toFixed(1) + 'px');
        btn.style.setProperty('--mag-y', ((e.clientY - r.top - r.height / 2) * 0.05).toFixed(1) + 'px');
      }
    }, { passive: true });
    document.addEventListener('pointerout', (e) => {
      const target = e.target;
      if (!target || !target.closest) return;
      const spot = target.closest('.spotlight');
      const btn = target.closest('.magnetic');
      if (spot && !spot.contains(e.relatedTarget)) { spot.style.removeProperty('--spot-x'); spot.style.removeProperty('--spot-y'); }
      if (btn && !btn.contains(e.relatedTarget)) { btn.style.removeProperty('--mag-x'); btn.style.removeProperty('--mag-y'); }
    }, { passive: true });
  }

  function collapseHeader() {
    const targets = [document.querySelector('.top'), document.querySelector('.pageHead')];
    let queued = false;
    window.addEventListener('scroll', () => {
      if (queued) return;
      queued = true;
      requestAnimationFrame(() => {
        queued = false;
        const p = Math.min(1, window.scrollY / 56).toFixed(3);
        targets.forEach((t) => t.style.setProperty('--p', p));
      });
    }, { passive: true });
  }

  function boot() {
    $('hostNote').hidden = hostAvailable();
    document.querySelector('.tabs').addEventListener('click', (e) => {
      const b = e.target.closest('button[data-tab]');
      if (b && b.dataset.tab !== state.tab) setTab(b.dataset.tab);
    });
    [$('analysis')].forEach((el) => {
      el.addEventListener('toggle', (e) => {
        const d = e.target;
        if (d.tagName === 'DETAILS' && d.dataset.key) state.open[d.dataset.key] = d.open;
      }, true);
      el.addEventListener('click', (e) => {
        const head = e.target.closest('summary');
        if (!head) return;
        e.preventDefault();
        toggleDetails(head.parentNode);
        if (el.id === 'analysis') refreshStatus();
      });
    });
    segment($('appFilter'), (f) => { state.appFilter = f; state.appLimit = 80; drawApps(); });
    segment($('logFilter'), (f) => {
      state.logFilter = f;
      const content = renderLog(state.logs, f, state.logsError);
      patch($('logList'), state.logsLoaded ? content : handoff(logSkeleton(6), content, false));
    });
    $('logRefresh').addEventListener('click', () => loadLogs(true));
    $('logCopy').addEventListener('click', copyLog);
    let typing = 0;
    $('search').addEventListener('input', (e) => {
      $('searchClear').hidden = !e.target.value;
      clearTimeout(typing);
      typing = setTimeout(() => { state.query = e.target.value; state.appLimit = 80; drawApps(); }, 120);
    });
    $('searchClear').addEventListener('click', () => {
      $('search').value = '';
      $('searchClear').hidden = true;
      state.query = '';
      state.appLimit = 80;
      drawApps();
      $('search').focus();
    });
    $('appList').addEventListener('click', (e) => {
      if (e.target.closest('[data-retry-apps]')) {
        clearTimeout(state.appsHandoffTimer);
        state.appsHandoffTimer = null;
        state.appsLoaded = false;
        state.appsError = false;
        state.appsHandoffDone = false;
        state.appsHtml = '';
        drawApps();
        loadApps();
        return;
      }
      const row = e.target.closest('.app');
      const btn = e.target.closest('button[data-act]');
      if (!row || !btn) return;
      const pkg = row.dataset.pkg;
      const cur = Object.assign({ tweaks: false, dnd: false, profile: 'balanced', thermal: false, downscale: 0, refresh: 0 }, state.cfg[pkg]);
      if (btn.dataset.act === 'open') { toggleApp(row, pkg); return; }
      if (btn.dataset.act === 'launch') { launchApp(pkg, row.querySelector('.appName') ? row.querySelector('.appName').textContent : pkg); return; }
      if (btn.dataset.act === 'tweaks') cur.tweaks = !cur.tweaks;
      if (btn.dataset.act === 'dnd') cur.dnd = !cur.dnd;
      if (btn.dataset.act === 'thermal') cur.thermal = !cur.thermal;
      if (btn.dataset.act === 'downscale') cur.downscale = cur.downscale ? 0 : scaleMax;
      if (btn.dataset.act === 'profile') cur.profile = btn.dataset.profile;
      state.cfg[pkg] = cur;
      drawApps();
      saveGame(pkg, cur);
    });
    $('appList').addEventListener('input', (e) => {
      if (!e.target.classList.contains('dsRange')) return;
      const v = snapScale(e.target.value);
      e.target.value = v;
      e.target.style.setProperty('--fill', fillPct(v) + '%');
      const label = e.target.closest('.dsBlock').querySelector('.dsValue');
      label.textContent = scaleText(v);
      e.target.setAttribute('aria-valuetext', scaleText(v));
    });
    $('appList').addEventListener('change', (e) => {
      if (e.target.classList.contains('rfSelect')) {
        const pkg = e.target.closest('.app').dataset.pkg;
        const cur = Object.assign({ tweaks: false, dnd: false, profile: 'balanced', thermal: false, downscale: 0, refresh: 0 }, state.cfg[pkg]);
        const rates = (rfInfo() || {}).rates || [];
        const v = Number(e.target.value);
        if (v !== 0 && rates.indexOf(v) < 0) { e.target.value = '0'; return; }
        if (cur.refresh === v) return;
        cur.refresh = v;
        state.cfg[pkg] = cur;
        saveGame(pkg, cur);
        return;
      }
      if (!e.target.classList.contains('dsRange')) return;
      const row = e.target.closest('.app');
      const pkg = row.dataset.pkg;
      const cur = Object.assign({ tweaks: false, dnd: false, profile: 'balanced', thermal: false, downscale: 0, refresh: 0 }, state.cfg[pkg]);
      const v = snapScale(e.target.value);
      if (cur.downscale === v) return;
      cur.downscale = v;
      state.cfg[pkg] = cur;
      saveGame(pkg, cur);
    });
    $('appList').addEventListener('error', (e) => { if (e.target.tagName === 'IMG') e.target.remove(); }, true);
    ripples();
    pointerEffects();
    collapseHeader();
    positionIndicator();
    window.addEventListener('resize', positionIndicator, { passive: true });
    window.addEventListener('scroll', () => {
      if (state.tab !== 'games' || !state.appsLoaded || state.appLimit >= state.appsVisibleCount) return;
      if (window.scrollY + window.innerHeight >= document.documentElement.scrollHeight - 700) {
        state.appLimit += 60;
        drawApps();
      }
    }, { passive: true });
    if (!hostAvailable()) { state.homeLoaded = true; state.homeHandoffDone = true; state.statusLoaded = true; state.analysisHandoffDone = true; }
    drawHome();
    Promise.allSettled([hostAvailable() ? refreshStatus() : Promise.resolve(), loadInfo('device'), loadInfo('live'), loadModuleVersion()]).then(() => {
      state.homeLoaded = true;
      drawHome();
    });
    setInterval(() => {
      if (document.hidden) return;
      state.tick++;
      if (state.tab === 'home') {
        refreshStatus();
        if (state.tick % 5 === 0) loadInfo('live');
      }
      else if (state.tab === 'games' && state.tick % 2 === 0) refreshStatus();
      else if (state.tab === 'debug' && state.tick % 2 === 0) {
        loadLogs(false);
        refreshStatus();
      }
    }, 2000);
  }

  if (document.readyState === 'loading') document.addEventListener('DOMContentLoaded', boot);
  else boot();
})();
