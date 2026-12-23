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
    idle: 'No game running', warmup: 'Game detected', baseline: 'Measuring baseline',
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
    maxLock: 'Top frequency requested'
  };
  const verdictLabels = {
    improved: ['Kept', 'good'], neutral: ['Reverted, no gain', ''], regressed: ['Reverted, worse', 'bad'],
    inconclusive: ['Reverted, too few frames', '']
  };
  const sourceNames = { latency: 'SurfaceFlinger latency', timestats: 'SurfaceFlinger timestats', unavailable: 'Unavailable' };
  const levelNames = ['Normal', 'Elevated', 'High', 'Critical'];
  const profiles = ['balanced', 'performance'];
  const roleLabels = { little: 'Little', mid: 'Mid', big: 'Big', prime: 'Prime', uniform: 'All cores', unknown: 'Other' };
  const profileNotes = { balanced: 'Minimum clock at 60% of maximum', performance: 'Clocks held at maximum' };

  const icons = {
    gauge: '<path d="M4 15a8 8 0 1 1 16 0"/><path d="M12 15l4-5"/><path d="M5 19h14"/>',
    chart: '<path d="M3.5 17l5-6 4 3.5 5-8 3 3.5"/><path d="M3.5 20.5h17"/>',
    funnel: '<path d="M4 5.5h16l-6 7.5v5.5l-4-2V13z"/>',
    clock: '<circle cx="12" cy="12" r="8.5"/><path d="M12 7.5V12l3 2"/>',
    memory: '<rect x="6" y="6" width="12" height="12" rx="2.5"/><path d="M9.5 3v3M14.5 3v3M9.5 18v3M14.5 18v3M3 9.5h3M3 14.5h3M18 9.5h3M18 14.5h3"/>',
    block: '<circle cx="12" cy="12" r="8.5"/><path d="M6 6l12 12"/>',
    phone: '<rect x="6.5" y="2.5" width="11" height="19" rx="3"/><path d="M10.5 18.5h3"/>',
    thermo: '<path d="M10 14.5V5a2 2 0 0 1 4 0v9.5a4 4 0 1 1-4 0z"/>',
    dnd: '<circle cx="12" cy="12" r="8.5"/><path d="M8 12h8"/>',
    search: '<circle cx="11" cy="11" r="6.5"/><path d="M16 16l4.5 4.5"/>',
    terminal: '<rect x="3" y="4.5" width="18" height="15" rx="3.5"/><path d="M7.5 10l3 2.5-3 2.5"/><path d="M13 15h3.5"/>',
    check: '<circle cx="12" cy="12" r="8.5"/><path d="M8.5 12.2l2.4 2.4 4.6-4.9"/>',
    error: '<circle cx="12" cy="12" r="8.5"/><path d="M12 7.5v5.5M12 16.2h.01"/>',
    arrow: '<path d="M7 17L17 7M7 7h10v10"/>',
    close: '<path d="M6 6l12 12M18 6L6 18"/>',
    copy: '<rect x="8.5" y="8.5" width="11" height="12" rx="2.5"/><path d="M15.5 8.5V6A2.5 2.5 0 0 0 13 3.5H7A2.5 2.5 0 0 0 4.5 6v8A2.5 2.5 0 0 0 7 16.5h1.5"/>'
  };
  const icon = (name) => '<svg class="ic" viewBox="0 0 24 24" aria-hidden="true">' + icons[name] + '</svg>';
  const chevron = '<svg class="chev" viewBox="0 0 24 24" aria-hidden="true"><path d="M6 9.5l6 6 6-6"/></svg>';
  const na = '<span class="na">Not available</span>';
  const isNum = (v) => typeof v === 'number' && isFinite(v);
  const frameStats = (f) => (f && f.ok !== false && isNum(f.fps) ? f : null);
  const esc = (s) => String(s).replace(/[&<>"']/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));
  const clamp = (v) => Math.max(0, Math.min(100, v));
  const pad2 = (n) => (n < 10 ? '0' : '') + n;
  const fixed = (v, d, unit) => (isNum(v) ? esc(v.toFixed(d)) + (unit ? '<small>' + esc(unit) + '</small>' : '') : na);
  const text = (v, d, unit) => (isNum(v) ? esc(v.toFixed(d)) + (unit ? ' ' + esc(unit) : '') : na);
  const freq = (khz) => (isNum(khz) && khz > 0 ? (khz >= 1000000 ? (khz / 1e6).toFixed(2) + ' GHz' : Math.round(khz / 1000) + ' MHz') : null);
  const hzText = (hz) => (isNum(hz) && hz > 0 ? Math.round(hz / 1e6) + ' MHz' : null);
  const cap = (s) => (s ? s.charAt(0).toUpperCase() + s.slice(1) : '');
  const kv = (rows) => '<dl class="kv">' + rows.map((r) => '<div><dt>' + esc(r[0]) + '</dt><dd>' + r[1] + '</dd></div>').join('') + '</dl>';
  const val = (v) => (v === null || v === undefined || v === '' ? na : esc(v));

  const genericParts = { com: 1, org: 1, net: 1, io: 1, android: 1, google: 1, example: 1, app: 1, apps: 1, mobile: 1 };

  function pkgParts(pkg) {
    return String(pkg || '').split('.').filter((s) => s.length > 0);
  }

  function pkgPart(pkg) {
    const parts = pkgParts(pkg);
    for (let i = parts.length - 1; i >= 0; i--) {
      const p = parts[i];
      if (!genericParts[p.toLowerCase()] && /[A-Za-z]/.test(p)) return p;
    }
    return parts.length ? parts[parts.length - 1] : '';
  }

  function pkgDisplayName(pkg) {
    const part = pkgPart(pkg).replace(/[_-]+/g, ' ').trim();
    if (!part) return String(pkg || '');
    return cap(part);
  }

  function appDisplayName(a) {
    if (!a) return '';
    if (a.label && a.label !== a.pkg) return a.label;
    return pkgDisplayName(a.pkg);
  }

  function avatarLetter(pkg, label) {
    const part = pkg ? pkgPart(pkg) : String(label || '');
    const m = /[A-Za-z0-9]/.exec(part);
    return (m ? m[0] : '?').toUpperCase();
  }

  function sourceLabel(s) {
    if (!s) return na;
    return s.indexOf('top-app') >= 0 ? 'Top-app cgroup' : (s === 'procAdj' ? 'Process priority scan' : esc(s));
  }

  function coreMap(cpu) {
    cpu = cpu || {};
    const cores = cpu.cores || [];
    if (!cores.length) return '<p class="emptyHint">No core data yet. Play a configured game to collect live readings.</p>';
    const groups = new Map();
    cores.forEach((c) => {
      if (!groups.has(c.cluster)) groups.set(c.cluster, []);
      groups.get(c.cluster).push(c);
    });
    return '<div class="cores">' + Array.from(groups.entries()).map(([id, list]) => {
      const cl = (cpu.clusters || []).find((x) => x.id === id);
      const role = cl ? cl.role : 'unknown';
      const bars = list.map((c) => '<div class="bar' + (isNum(c.utilPct) ? '' : ' off') + '" title="CPU ' + esc(c.id) + '"><i style="transform:scaleY(' +
        (isNum(c.utilPct) ? (clamp(c.utilPct) / 100).toFixed(2) : 0) + ')"></i></div>').join('');
      const ids = list.map((c) => '<span>' + esc(c.id) + '</span>').join('');
      const now = cl ? freq(cl.curKhz) : null;
      const max = cl ? freq(cl.maxKhz) : null;
      return '<div class="cluster"><div class="cl"><b>' + esc(roleLabels[role] || cap(role)) + '</b><span>' + (now ? esc(now) : 'No clock reading') + '</span>' +
        (max ? '<span>Max ' + esc(max) + '</span>' : '') + '</div><div><div class="bars">' + bars + '</div><div class="ids">' + ids + '</div></div></div>';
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

  function section(key, title, stateText, body, open, dim) {
    const cls = dim ? ' class="dim"' : '';
    const tagCls = stateText === 'Target met' || stateText === 'All supported' || stateText === 'No issues' ? ' good' : (/\bissue/.test(stateText) || /unsupported/.test(stateText) ? ' warn' : '');
    return '<details data-key="' + key + '"' + (open && open[key] ? ' open' : '') + cls + '><summary class="pressable"><span class="stitle">' + esc(title) + '</span>' +
      '<span class="stateTag' + tagCls + '">' + esc(stateText) + '</span>' + chevron + '</summary><div class="dbody"><div class="dinner">' + body + '</div></div></details>';
  }

  function reading(label, value, pct, sub) {
    const v = isNum(pct) ? clamp(pct) / 100 : 0;
    return '<div><b>' + value + '</b><span>' + esc(label) + '</span><div class="meter"><i style="transform:scaleX(' + v.toFixed(3) + ')"></i></div><em>' + (sub || '') + '</em></div>';
  }

  function pacingBody(a, idle) {
    const f = frameStats(a.latest) || frameStats(a.baseline);
    if (!f) return '<p>No frame data yet. Play a configured game to measure frame pacing.</p>';
    return (idle ? '<p>Last game session</p>' : '') + ruler(f) + metrics(a.baseline, a.latest);
  }

  function trialsBody(a) {
    const findings = (a.findings || []).map((f) => '<li><b>' + esc(findingLabels[f.id] || f.id) + '</b></li>').join('');
    const trials = (a.trials || []).map((t) => {
      const v = verdictLabels[t.verdict] || [t.verdict, ''];
      return '<li><div class="row2"><b>' + esc(groupLabels[t.group] || t.group) + '</b><span class="tag ' + v[1] + '">' + esc(v[0]) + '</span></div><span>' +
        'fps ' + (isNum(t.fpsBefore) ? t.fpsBefore.toFixed(1) : 'Not available') + ' to ' + (isNum(t.fpsAfter) ? t.fpsAfter.toFixed(1) : 'Not available') +
        ', p95 ' + (isNum(t.p95Before) ? t.p95Before.toFixed(1) : 'Not available') + ' to ' + (isNum(t.p95After) ? t.p95After.toFixed(1) : 'Not available') + ' ms</span></li>';
    }).join('');
    if (!findings && !trials) {
      return '<p>' + (a.measured ? 'No bottleneck detected in the current session.' : 'Not measured yet. Play a configured game to collect bottleneck data.') + '</p>';
    }
    return (findings ? '<h3>Detected bottlenecks</h3><ul class="list">' + findings + '</ul>' : '') +
      (trials ? '<h3>Trials</h3><ul class="list">' + trials + '</ul>' : '');
  }

  function hasInterference(a) {
    const i = a.interference || {};
    if ((a.hotThreads || []).length) return true;
    return isNum(i.backgroundCpuPct) || isNum(i.irqPerSec) || isNum(i.irqSkew) || (i.irqTop && String(i.irqTop).length > 0);
  }

  function interferenceIssueCount(a) {
    const i = a.interference || {};
    let n = (a.hotThreads || []).length;
    if (isNum(i.backgroundCpuPct) && i.backgroundCpuPct >= 5) n++;
    if (isNum(i.irqSkew) && i.irqSkew >= 1.5) n++;
    return n;
  }

  function interferenceBody(a) {
    if (!hasInterference(a)) return '<p>No scheduling data yet. Play a configured game to sample threads and interrupts.</p>';
    const hot = (a.hotThreads || []).map((t) => '<li><div class="row2"><b>' + esc(t.name) + '</b><span>' + text(t.cpuPct, 0, '%') + ' of a core</span></div><span>Wait ' +
      text(t.waitUs, 0, 'us') + ', big cores ' + (isNum(t.bigShare) ? Math.round(t.bigShare * 100) + '%' : 'Not available') + '</span></li>').join('');
    const i = a.interference || {};
    const rows = [];
    if (isNum(i.backgroundCpuPct)) rows.push(['Other processes', text(i.backgroundCpuPct, 0, '% of a core')]);
    if (isNum(i.irqPerSec)) rows.push(['Interrupts', text(i.irqPerSec, 0, '/s')]);
    if (isNum(i.irqSkew)) rows.push(['Interrupt skew', text(i.irqSkew, 1, 'x')]);
    if (i.irqTop) rows.push(['Busiest interrupt', val(i.irqTop)]);
    return (hot ? '<ul class="list">' + hot + '</ul>' : '') + (rows.length ? kv(rows) : '') +
      (!hot && !rows.length ? '<p>No scheduling data yet. Play a configured game to sample threads and interrupts.</p>' : '');
  }

  function hasSystemData(s) {
    const p = s.pressure || {};
    const m = s.memory || {};
    return [p.cpuPct, p.memoryPct, p.memoryFullPct, p.ioPct, m.availMb, m.totalMb, m.swapUsedMb, m.zramRatio, m.gameRssMb, m.gameSwapMb,
      m.backgroundAnonMb, m.swapPagesPerSec, m.refaultsPerSec, m.directScanPerSec].some(isNum);
  }

  function systemIssueCount(s) {
    const p = s.pressure || {};
    const m = s.memory || {};
    let n = 0;
    if (isNum(p.cpuPct) && p.cpuPct >= 10) n++;
    if (isNum(p.memoryPct) && p.memoryPct >= 5) n++;
    if (isNum(p.memoryFullPct) && p.memoryFullPct >= 5) n++;
    if (isNum(p.ioPct) && p.ioPct >= 10) n++;
    if (isNum(m.swapPagesPerSec) && m.swapPagesPerSec > 0) n++;
    if (isNum(m.directScanPerSec) && m.directScanPerSec > 0) n++;
    return n;
  }

  function systemBody(s) {
    const p = s.pressure || {};
    const m = s.memory || {};
    if (!hasSystemData(s)) return '<p>No pressure data yet. Play a configured game to collect memory and I/O pressure readings.</p>';
    const rows = [];
    if (isNum(p.cpuPct)) rows.push(['CPU pressure', text(p.cpuPct, 1, '%')]);
    if (isNum(p.memoryPct)) rows.push(['Memory pressure', text(p.memoryPct, 1, '%')]);
    if (isNum(p.memoryFullPct)) rows.push(['Memory stall, all tasks', text(p.memoryFullPct, 1, '%')]);
    if (isNum(p.ioPct)) rows.push(['I/O pressure', text(p.ioPct, 1, '%')]);
    if (isNum(m.availMb)) rows.push(['Available memory', text(m.availMb, 0, 'MB') + (isNum(m.totalMb) ? ' of ' + Math.round(m.totalMb) + ' MB' : '')]);
    if (isNum(m.swapUsedMb)) rows.push(['Swap used', text(m.swapUsedMb, 0, 'MB')]);
    if (isNum(m.zramRatio)) rows.push(['ZRAM ratio', text(m.zramRatio, 2, 'x')]);
    if (isNum(m.level)) rows.push(['Pressure level', esc(levelNames[m.level] || 'Not available')]);
    if (isNum(m.gameRssMb)) rows.push(['Game memory', text(m.gameRssMb, 0, 'MB')]);
    if (isNum(m.gameSwapMb)) rows.push(['Game swapped out', text(m.gameSwapMb, 0, 'MB')]);
    if (isNum(m.backgroundAnonMb)) rows.push(['Background apps (anonymous)', text(m.backgroundAnonMb, 0, 'MB')]);
    if (isNum(m.swapPagesPerSec)) rows.push(['Swap activity, last window', text(m.swapPagesPerSec, 0, 'pages/s')]);
    if (isNum(m.refaultsPerSec)) rows.push(['Refaults, last window', text(m.refaultsPerSec, 0, '/s')]);
    if (isNum(m.directScanPerSec)) rows.push(['Direct reclaim scan, last window', text(m.directScanPerSec, 0, 'pages/s')]);
    return rows.length ? kv(rows) : '<p>No pressure data yet. Play a configured game to collect memory and I/O pressure readings.</p>';
  }

  function unsupportedBody(t) {
    const list = (t.unsupported || []).map((u) => '<li><b>' + esc(groupLabels[u.name] || u.name) + '</b><span>' + esc(u.reason || 'No usable interface') + '</span></li>').join('');
    return list ? '<ul class="list">' + list + '</ul>' : '<p>Every tweak group has a usable kernel interface on this device.</p>';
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
      marks.map((i) => '<line class="dropMark" x1="' + x(i) + '" x2="' + x(i) + '" y1="0" y2="60"/>').join('') +
      '<polyline class="chartLine" fill="none" stroke-width="2" stroke-linejoin="round" stroke-linecap="round" vector-effect="non-scaling-stroke" points="' + values.map((v, i) => x(i) + ',' + y(v)).join(' ') + '"/></svg></div>';
  }

  function parseTimeline(raw) {
    return String(raw || '').split('\n').map((l) => l.split(',').map(Number)).filter((a) => a.length >= 7 && isFinite(a[1]))
      .map((a) => ({ sec: a[0], fps: a[1], worst: a[2], cpu: a[3], mem: a[4], io: a[5], temp: a[6] }));
  }

  function timelineBody(raw) {
    const pts = parseTimeline(raw);
    if (pts.length < 2) return '<p>No match data yet. Play a game with the timeline enabled, then come back.</p>';
    const mid = pts.map((p) => p.fps).sort((a, b) => a - b)[pts.length >> 1];
    const drops = pts.map((p, i) => ({ p, i })).filter((d) => d.p.worst > 100 || d.p.fps < mid * 0.7);
    const marks = drops.map((d) => d.i);
    const time = (s) => Math.floor(s / 60) + ':' + pad2(s % 60);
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

  function parseInfo(out) {
    const info = {};
    String(out).split('\n').forEach((l) => {
      const i = l.indexOf('=');
      if (i > 0 && l.slice(i + 1).trim()) info[l.slice(0, i)] = l.slice(i + 1).trim();
    });
    return info;
  }

  function gpuFromGles(gles) {
    const parts = String(gles || '').split(',').map((s) => s.trim()).filter(Boolean);
    const named = parts.find((s) => /mali|adreno|powervr|immortalis|radeon/i.test(s));
    return named || parts[1] || '';
  }

  function liveState(s, info) {
    const g = s.game || {};
    const t = s.tweaks || {};
    const active = !!g.state && g.state !== 'idle';
    const groups = (t.groups || []).map((x) => groupLabels[x.name] || x.name);
    const pkg = g.package || g.foreground || '';
    const title = active ? (info.gameLabel || pkgDisplayName(pkg) || 'Game running') : 'No game running';
    const sub = active ? (stateLabels[g.state] || cap(g.state)) : 'Waiting for a configured game';
    const tag = active && g.verification
      ? '<span class="tag ' + (g.verification === 'verified' ? 'good' : (g.verification === 'locked' ? 'bad' : '')) + '">' + esc(verifyLabels[g.verification] || g.verification) + '</span>'
      : '';
    const note = active && g.state === 'steady' && verifyNotes[g.verification]
      ? verifyNotes[g.verification] + (g.locked && g.lockReason ? ' (' + g.lockReason + ')' : '')
      : '';
    const rows = [
      ['Profile', (s.profile && s.profile.active && s.profile.active !== 'none') ? esc(cap(s.profile.active)) : 'None'],
      ['Tweaks', t.applied ? (groups.length ? esc(groups.join(', ')) : 'Applied') : 'Not applied'],
      ['Thermal throttling', t.thermalOff ? '<span class="tag warn">Disabled</span>' : 'Stock'],
      ['Do not disturb', t.dnd ? 'On' : 'Off']
    ];
    if (t.unverifiedWrites) rows.push(['Writes without readback', esc(t.unverifiedWrites)]);
    return '<section class="homeSection" data-key="state"><div class="stateHead"><div class="stateText"><h2 class="stateTitle">' +
      esc(title) + '</h2><p class="stateSub">' + esc(sub) + '</p></div>' + tag + '</div>' +
      (note ? '<p class="stateHint">' + esc(note) + '</p>' : '') + kv(rows) + '</section>';
  }

  function liveBody(s, fps) {
    s = s || {};
    const cpu = s.cpu || {};
    const gpu = s.gpu || {};
    const bat = s.battery || {};
    const tempHasCpu = isNum(cpu.tempC);
    const tempHasGpu = isNum(gpu.tempC);
    const tempHasBat = isNum(bat.tempC);
    const mainTemp = tempHasCpu ? cpu.tempC : (tempHasGpu ? gpu.tempC : (tempHasBat ? bat.tempC : null));
    const mainTempLabel = tempHasCpu ? 'CPU temp' : (tempHasGpu ? 'GPU temp' : (tempHasBat ? 'Battery temp' : 'Temperature'));
    const tempParts = [];
    if (tempHasCpu && mainTempLabel !== 'CPU temp') tempParts.push('CPU ' + text(cpu.tempC, 1, '°C'));
    if (tempHasGpu && mainTempLabel !== 'GPU temp') tempParts.push('GPU ' + text(gpu.tempC, 1, '°C'));
    if (tempHasBat && mainTempLabel !== 'Battery temp') tempParts.push('Battery ' + text(bat.tempC, 1, '°C'));
    const batVal = isNum(bat.levelPct) && bat.levelPct >= 0 ? esc(bat.levelPct) + '<small>%</small>' : na;
    const batSub = isNum(bat.levelPct) && bat.levelPct >= 0 ? (bat.status ? esc(cap(String(bat.status))) : '') : 'No battery data';
    const cells =
      reading('CPU', fixed(cpu.utilPct, 0, '%'), cpu.utilPct, isNum(cpu.utilPct) ? '' : 'No CPU data') +
      reading('GPU', fixed(gpu.utilPct, 0, '%'), gpu.utilPct, hzText(gpu.curHz) ? esc(hzText(gpu.curHz)) : (isNum(gpu.utilPct) ? '' : 'No GPU data')) +
      reading('Frame rate', fixed(fps, 0, 'fps'), isNum(fps) ? fps / 120 * 100 : null, 'WebUI') +
      reading(mainTempLabel, fixed(mainTemp, 1, '°C'), isNum(mainTemp) ? clamp(mainTemp) : null, tempParts.join(', ') || (mainTemp === null ? 'No temperature data' : '')) +
      reading('Battery', batVal, isNum(bat.levelPct) && bat.levelPct >= 0 ? clamp(bat.levelPct) : null, batSub);
    return '<section class="homeSection" data-key="live"><h2 class="sectionTitle">Live readings</h2><div class="readings">' + cells + '</div>' +
      '<h3 class="subTitle">CPU cores</h3>' + coreMap(cpu) + '</section>';
  }

  function deviceSection(s, info, dev) {
    const model = info.model || dev.model || '';
    const soc = dev.socName || info.soc || info.socName || '';
    const gpu = dev.gpuName || gpuFromGles(info.gles) || '';
    const android = info.android ? info.android + (info.sdk ? ' (API ' + info.sdk + ')' : '') : (info.sdk ? 'API ' + info.sdk : (dev.sdk ? 'API ' + dev.sdk : ''));
    const kernelInfo = info.kernelInfo || '';
    const kernel = info.kernel || dev.kernel || (kernelInfo.match(/Linux version ([^\s]+)/) || [])[1] || '';
    const fp = info.fingerprint || '';
    const rows = [['Model', model], ['SoC', soc], ['GPU', gpu], ['Android', android]];
    const grid = rows.map((r) => '<div class="devItem"><span class="devLabel">' + esc(r[0]) + '</span><span class="devValue">' +
      (r[1] ? esc(r[1]) : 'Unavailable') + '</span></div>').join('');
    const copyRow = (label, value) => '<div class="copyRow"><span class="copyTop"><span class="devLabel">' + esc(label) + '</span></span><span class="copyValue' +
      (value ? '' : ' na') + '">' + (value ? esc(value) : 'Unavailable') + '</span></div>';
    return '<section class="homeSection" data-key="device"><h2 class="sectionTitle">Device</h2><div class="deviceGrid">' + grid + '</div>' +
      copyRow('Kernel', kernel) + copyRow('Fingerprint', fp) + '</section>';
  }

  function renderHome(s, info) {
    info = info || {};
    const offline = !s || s.running === false;
    const dev = (s && s.device) || {};
    const version = info.moduleVersion || '';
    const versionLabel = version ? esc(version) : 'Version unavailable';
    const banner = '<div class="homeBanner"><img src="banner.png" alt="" width="1672" height="941" decoding="async"><span class="bannerVersion">' + versionLabel + '</span></div>';
    const stateSec = offline
      ? '<section class="homeSection" data-key="state"><h2 class="sectionTitle">Current state</h2><h2 class="stateTitle">Service stopped</h2><p class="stateHint">Start the service from the module manager or reboot.</p></section>'
      : liveState(s, info);
    const liveSec = liveBody(offline ? {} : s, info.uiFps);
    const devSec = deviceSection(offline ? {} : s, info, dev);
    const foot = '<section class="homeSection" data-key="about">' +
      '<a class="telegramRow supportCard" href="https://t.me/jxmodules" target="_blank" rel="noopener noreferrer" aria-label="Join the Telegram channel">Join the Telegram channel' + icon('arrow') + '</a></section>';
    return banner + stateSec + liveSec + devSec + foot;
  }

  function renderAnalysis(s, open, timeline) {
    if (!s) return '';
    const g = s.game || {};
    const t = s.tweaks || {};
    const a = s.analysis || {};
    open = open || {};
    const pts = parseTimeline(timeline);
    const hasFrames = !!(frameStats(a.latest) || frameStats(a.baseline));
    const findings = a.findings || [];
    const hasBottleneck = findings.length > 0 || (a.trials || []).length > 0 || !!a.measured;
    const hasInter = hasInterference(a);
    const hasSys = hasSystemData(s);
    const unsupported = t.unsupported || [];
    const pacingState = hasFrames ? (a.targetMet ? 'Target met' : 'Below target') : 'No data yet';
    const timelineState = pts.length >= 2 ? pts.length + ' samples' : 'No data yet';
    const bottleneckState = findings.length ? findings.length + (findings.length === 1 ? ' issue' : ' issues') : (hasBottleneck ? 'No issues' : 'No data yet');
    const interIssues = interferenceIssueCount(a);
    const interState = hasInter ? (interIssues ? interIssues + (interIssues === 1 ? ' issue' : ' issues') : 'No issues') : 'No data yet';
    const sysIssues = systemIssueCount(s);
    const sysState = hasSys ? (sysIssues ? sysIssues + (sysIssues === 1 ? ' issue' : ' issues') : 'Normal') : 'No data yet';
    const unsupportedState = unsupported.length ? unsupported.length + ' unsupported' : 'All supported';
    return '<h2 class="sectionTitle analysisTitle" data-key="analysis">Analysis</h2><div class="group">' +
      section('pacing', 'Frame pacing', pacingState, pacingBody(a, g.state === 'idle'), open, !hasFrames) +
      section('timeline', 'Match timeline', timelineState, timelineBody(timeline), open, pts.length < 2) +
      section('bottlenecks', 'Bottlenecks and trials', bottleneckState, trialsBody(a), open, !hasBottleneck) +
      section('interference', 'Scheduling and interrupts', interState, interferenceBody(a), open, !hasInter) +
      section('system', 'Memory and storage pressure', sysState, systemBody(s), open, !hasSys) +
      section('unsupported', 'Unsupported tweaks', unsupportedState, unsupportedBody(t), open, false) + '</div>';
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
      if (filter === 'user' && !a.user && !cfg[a.pkg]) return false;
      if (filter === 'games' && !cfg[a.pkg]) return false;
      if (!q) return true;
      const label = String(a.label || a.pkg || '');
      const shown = appDisplayName(a);
      return label.toLowerCase().indexOf(q) >= 0 || shown.toLowerCase().indexOf(q) >= 0 || a.pkg.toLowerCase().indexOf(q) >= 0;
    }).sort((x, y) => {
      const cx = cfg[x.pkg] ? 0 : 1;
      const cy = cfg[y.pkg] ? 0 : 1;
      const lx = appDisplayName(x);
      const ly = appDisplayName(y);
      return (cx - cy) || lx.localeCompare(ly);
    });
  }

  const scaleMin = 10, scaleMax = 100, scaleStep = 10;

  function dsLimits(ds) {
    const info = ds || {};
    let lo = isNum(info.min) && info.min > 0 ? Math.round(info.min) : scaleMin;
    let hi = isNum(info.max) && info.max > 0 ? Math.round(info.max) : 90;
    lo = Math.max(scaleMin, Math.min(scaleMax, lo));
    hi = Math.max(scaleMin, Math.min(scaleMax, hi));
    if (hi < lo) hi = lo;
    if (hi === lo && lo < scaleMax) hi = Math.min(scaleMax, lo + scaleStep);
    return { min: lo, max: hi, step: scaleStep };
  }

  const snapScale = (v, lo, hi) => {
    const min = isNum(lo) ? lo : scaleMin;
    const max = isNum(hi) ? hi : scaleMax;
    const n = Math.round(Number(v) / scaleStep) * scaleStep;
    return Number.isFinite(n) ? Math.min(max, Math.max(min, n)) : max;
  };

  function scaleX(h) {
    const v = Math.round(Number(h)) / 100;
    if (!Number.isFinite(v)) return '0x';
    const s = String(parseFloat(v.toFixed(2)));
    return (s.indexOf('.') < 0 ? s + '.0' : s) + 'x';
  }

  const scaleText = (h) => scaleX(h);

  function dsFrac(v, lo, hi) {
    if (hi <= lo) return 1;
    return Math.max(0, Math.min(1, (v - lo) / (hi - lo)));
  }

  function toggleRow(act, title, hint, on, disabled, warnHint, flash) {
    return '<button type="button" class="sheetRow pressable' + (flash ? ' toggled' : '') + '" role="switch" data-act="' + act + '" aria-checked="' + (on ? 'true' : 'false') + '"' + (disabled ? ' disabled' : '') + '>' +
      '<span class="sheetRowText"><span class="sheetRowTitle">' + esc(title) + '</span>' +
      (hint ? '<span class="sheetRowHint' + (warnHint ? ' warn' : '') + '">' + esc(hint) + '</span>' : '') +
      '</span><span class="switch" aria-hidden="true"></span></button>';
  }

  function downscaleBlock(pkg, cur, ds, flash) {
    const info = ds || {};
    const lim = dsLimits(ds);
    const off = info.available === false && !cur.downscale;
    const own = info.state === 'failed' && info.package === pkg && info.reason;
    let hint = 'Applies from the next game start';
    if (off) hint = 'Not supported on this device';
    else if (own) hint = info.reason;
    else if (info.available && (info.min > scaleMin || (info.max && info.max < scaleMax))) hint = 'This device accepts ' + scaleX(info.min) + ' to ' + scaleX(info.max);
    let html = toggleRow('downscale', 'Enable downscaling', hint, !!cur.downscale, off, !!own, flash);
    if (!cur.downscale) return html;
    const v = snapScale(cur.downscale, lim.min, lim.max);
    const frac = dsFrac(v, lim.min, lim.max);
    let ticks = '';
    for (let t = lim.min; t <= lim.max; t += lim.step) {
      const left = (dsFrac(t, lim.min, lim.max) * 100).toFixed(2);
      ticks += '<i class="' + (t === v ? 'on' : '') + '" data-v="' + t + '" style="left:' + left + '%"></i>';
    }
    html += '<div class="sheetBlock dsBlock" data-key="downscale"><div class="dsHead"><span>Resolution scale</span><b class="dsValue">' + scaleX(v) + '</b></div>' +
      '<div class="dsSlider"><div class="dsTrack"><i style="transform:scaleX(' + frac.toFixed(3) + ')"></i></div>' +
      '<input type="range" class="dsRange" min="' + lim.min + '" max="' + lim.max + '" step="' + lim.step + '" value="' + v +
      '" aria-label="Downscale multiplier" aria-valuetext="' + scaleX(v) + '"></div>' +
      '<div class="dsTicks" aria-hidden="true">' + ticks + '</div>' +
      '<div class="dsEnds"><span>' + scaleX(lim.min) + '</span><span>' + scaleX(lim.max) + '</span></div></div>';
    return html;
  }

  let warnTimer = 0;

  function profileBlock(cur) {
    const idx = Math.max(0, profiles.indexOf(cur.profile));
    const warn = warnTimer && !cur.tweaks;
    return '<div class="sheetBlock" data-key="profile"><span class="blockTitle">Profile</span><div class="seg segFull profileSeg"' + (cur.tweaks ? '' : ' aria-disabled="true"') + ' style="--count:2;--seg-index:' + idx + '" role="radiogroup" aria-label="Profile">' +
      '<span class="segThumb" aria-hidden="true"></span>' +
      profiles.map((p) => '<button type="button" role="radio" data-act="profile" data-profile="' + p + '" aria-checked="' + (cur.profile === p ? 'true' : 'false') + '">' + cap(p) + '</button>').join('') +
      '</div><p class="blockHint' + (warn ? ' warn' : '') + '">' + esc(warn ? 'Enable Tweaks to change profile!' : profileNotes[cur.profile] || '') + '</p></div>';
  }

  function refreshBlock(pkg, cur, rf) {
    const info = rf || {};
    const rates = Array.isArray(info.rates) ? info.rates.filter((r) => isNum(r) && r > 0) : [];
    const unique = [];
    rates.forEach((r) => { if (unique.indexOf(r) < 0) unique.push(r); });
    const usable = info.available === true && unique.length > 1;
    const own = info.state === 'failed' && info.package === pkg && info.reason;
    const savedUnsupported = !!cur.refresh && usable && unique.indexOf(cur.refresh) < 0;
    let hint = 'Held while the game runs, then restored';
    let warn = false;
    if (!rf) hint = 'Waiting for current status';
    else if (!usable) hint = 'Not supported on this device';
    else if (own) { hint = info.reason; warn = true; }
    else if (savedUnsupported) { hint = 'Saved ' + cur.refresh + ' Hz is not supported by this display'; warn = true; }
    else if (info.state === 'active' && info.package === pkg && info.effective === 'mismatch') hint = 'Display did not follow, this device may control its own refresh rate';
    const chosen = (cur.refresh > 0 && usable && unique.indexOf(cur.refresh) >= 0) ? cur.refresh : 0;
    let chips = '<button type="button" class="chip pressable" data-act="refresh" data-value="0" aria-pressed="' + (chosen === 0 ? 'true' : 'false') + '"' + (usable ? '' : ' disabled') + '>Default</button>';
    if (usable) {
      chips += unique.map((r) => '<button type="button" class="chip pressable" data-act="refresh" data-value="' + r + '" aria-pressed="' + (chosen === r ? 'true' : 'false') + '">' + esc(r) + ' Hz</button>').join('');
    }
    return '<div class="sheetBlock" data-key="refresh"><span class="blockTitle">Refresh rate</span><div class="chips" role="group" aria-label="Lock refresh rate">' + chips + '</div>' +
      '<p class="blockHint' + (warn ? ' warn' : '') + '">' + esc(hint) + '</p></div>';
  }

  function appRow(a, c, open, running, icons, thermalOk, ds, rf) {
    const name = appDisplayName(a);
    const tags = running ? '<span class="tag live">Running</span>' : '';
    let summary = 'Not configured';
    if (c) {
      const parts = [];
      parts.push(c.tweaks ? cap(c.profile || 'balanced') : 'Tweaks off');
      if (c.downscale) parts.push(scaleX(c.downscale));
      if (c.refresh) parts.push(c.refresh + ' Hz');
      summary = parts.join(', ');
    }
    const letter = esc(avatarLetter(a.pkg, a.label));
    const img = icons ? '<img src="ksu://icon/' + esc(a.pkg) + '" alt="" loading="lazy" decoding="async">' : '';
    const rowIcon = (name, cls, label) => '<span class="rowIcon' + (cls ? ' ' + cls : '') + '" title="' + esc(label) + '" aria-hidden="true">' + icon(name) + '</span>';
    let flags = '';
    if (c && c.dnd) flags += rowIcon('dnd', '', 'Do not disturb is on');
    if (c && c.thermal) flags += rowIcon('thermo', 'warn', 'Thermal throttling is disabled');
    if (c && c.dnd) flags += '<span class="sr">Do not disturb is on</span>';
    if (c && c.thermal) flags += '<span class="sr">Thermal throttling is disabled</span>';
    return '<div class="app" data-pkg="' + esc(a.pkg) + '"><button type="button" class="appHead appRow pressable" data-act="open" aria-haspopup="dialog" aria-expanded="' + (open === a.pkg ? 'true' : 'false') + '">' +
      '<span class="avatar" data-l="' + letter + '">' + img + '</span><span class="appText"><span class="appName">' + esc(name) + '</span>' +
      '<span class="appMeta">' + esc(summary) + '</span></span><span class="appTags">' + tags + flags + '</span>' + chevron + '</button></div>';
  }

  function renderApps(list, cfg, openPkg, runningPkg, icons, thermalOk, error, ds, rf) {
    if (error) return '<div class="empty">' + icon('error') + '<span class="emptyTitle">Could not load installed apps</span><button type="button" class="retry" data-retry-apps>Retry</button></div>';
    if (!list.length) return '<div class="apps"><div class="empty">' + icon('search') + '<span class="emptyTitle">No apps match</span><span class="emptyHint">Try another filter or search term.</span></div></div>';
    return '<div class="apps">' + list.map((a) => appRow(a, cfg[a.pkg], openPkg, a.pkg === runningPkg, icons, thermalOk, ds, rf)).join('') + '</div>';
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
    if (isNaN(d.getTime())) return 'Unknown time';
    return pad2(d.getHours()) + ':' + pad2(d.getMinutes()) + ':' + pad2(d.getSeconds());
  }

  function fullStamp(sec) {
    const d = new Date(sec * 1000);
    return isNaN(d.getTime()) ? '' : d.toLocaleString();
  }

  function dateKey(sec) {
    const d = new Date(sec * 1000);
    if (isNaN(d.getTime())) return 'unknown';
    return d.getFullYear() + '-' + pad2(d.getMonth() + 1) + '-' + pad2(d.getDate());
  }

  function dateLabel(sec) {
    const d = new Date(sec * 1000);
    if (isNaN(d.getTime())) return 'Unknown date';
    const now = new Date();
    const key = dateKey(sec);
    if (key === dateKey(now.getTime() / 1000)) return 'Today';
    const yesterday = new Date(now.getFullYear(), now.getMonth(), now.getDate() - 1);
    if (key === dateKey(yesterday.getTime() / 1000)) return 'Yesterday';
    const months = ['Jan', 'Feb', 'Mar', 'Apr', 'May', 'Jun', 'Jul', 'Aug', 'Sep', 'Oct', 'Nov', 'Dec'];
    return months[d.getMonth()] + ' ' + d.getDate() + ', ' + d.getFullYear();
  }

  function renderLog(entries, filter, error) {
    if (error) return '<div class="logs"><div class="empty">' + icon('error') + '<span class="emptyTitle">Could not load debug logs</span><span class="emptyHint">Logs retry automatically.</span></div></div>';
    const list = entries.filter((e) => filter === 'all' || e.level === filter);
    if (!list.length) {
      const filtered = entries.length > 0;
      return '<div class="logs"><div class="empty">' + icon('terminal') + '<span class="emptyTitle">' +
        (filtered ? 'No matching log entries' : 'No log entries yet') + '</span><span class="emptyHint">' +
        (filtered ? 'Try another filter.' : 'Logs appear here after the service runs during a game.') + '</span></div></div>';
    }
    const groups = [];
    const byKey = {};
    list.forEach((e) => {
      const k = dateKey(e.t);
      if (!byKey[k]) {
        byKey[k] = { label: dateLabel(e.t), items: [] };
        groups.push(byKey[k]);
      }
      byKey[k].items.push(e);
    });
    return '<div class="logs">' + groups.map((group) => '<h4 class="logDate">' + esc(group.label) + '</h4>' + group.items.map((e) =>
      '<div class="log ' + (e.level === 'E' ? 'e' : 's') + '"><div class="meta"><time title="' + esc(fullStamp(e.t)) + '">' + esc(stamp(e.t)) + '</time>' +
      (e.level === 'E' ? '<span class="lvl e">Error</span>' : '') + '</div><p>' + esc(e.msg) + '</p></div>').join('')).join('') + '</div>';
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
    home: ['Home'],
    games: ['Games'],
    debug: ['Debug']
  };

  function exec(cmd, ms = 10000) {
    return new Promise((resolve, reject) => {
      if (!hostAvailable()) { reject(new Error('host')); return; }
      const name = 'jxExec' + Date.now() + '_' + (callbackSeq++);
      const timer = setTimeout(() => { window[name] = () => { delete window[name]; }; reject(new Error('timeout')); }, ms);
      window[name] = (errno, stdout, stderr) => { clearTimeout(timer); delete window[name]; resolve({ errno, stdout: stdout || '', stderr: stderr || '' }); };
      try { ksu.exec(cmd, '{}', name); } catch (e) { clearTimeout(timer); delete window[name]; reject(e); }
    });
  }

  const ctl = (args) => exec(daemonCmd + ' ctl ' + args);
  const $ = (id) => document.getElementById(id);
  const state = {
    tab: 'home', status: null, statusLoaded: false, raw: '', timeline: '',
    open: {}, apps: [], cfg: {}, appFilter: 'user', query: '', appLimit: 80, appsVisibleCount: 0, toggleFlash: null,
    icons: false, logs: [], logFilter: 'all', busy: false, tick: 0, labels: {}, labelsTried: {},
    appsLoaded: false, appsLoading: false, appsError: false, appsHtml: '', drawn: '',
    logsLoaded: false, logsLoading: false, logsError: false, logRaw: null, logsHtml: '',
    homeLoaded: false, homeHtml: '', uiFps: null,
    analysisHtml: '', zygisk: false, spoof: {}, spoofOpen: false, spoofQuery: '', boxloot: false,
    info: {}, scroll: { home: 0, games: 0, debug: 0 },
    sheetPkg: null, sheetConfirmThermal: false, frozenOrder: null, historyPushed: false, sheetScrollY: 0, sheetReturnFocus: null
  };

  const keyOf = (n) => (n.nodeType === 1 ? n.dataset.pkg || n.dataset.key || '' : '');

  function syncAttrs(a, b) {
    Array.from(a.attributes).forEach((x) => { if (!b.hasAttribute(x.name)) a.removeAttribute(x.name); });
    Array.from(b.attributes).forEach((x) => { if (a.getAttribute(x.name) !== x.value) a.setAttribute(x.name, x.value); });
  }

  function sync(a, b) {
    const keyed = new Map();
    for (let n = a.firstChild; n; n = n.nextSibling) { const k = keyOf(n); if (k) keyed.set(k, n); }
    let cur = a.firstChild;
    Array.from(b.childNodes).forEach((nb) => {
      const k = keyOf(nb);
      let na = k ? keyed.get(k) : cur;
      if (k) keyed.delete(k);
      else if (na && (keyOf(na) || na.nodeType !== nb.nodeType || na.nodeName !== nb.nodeName)) na = null;
      if (!na) { a.insertBefore(document.importNode(nb, true), cur); return; }
      if (na === cur) cur = cur.nextSibling;
      else a.insertBefore(na, cur);
      if (na.nodeType !== 1) {
        if (na.nodeValue !== nb.nodeValue) na.nodeValue = nb.nodeValue;
        return;
      }
      syncAttrs(na, nb);
      sync(na, nb);
    });
    while (cur) {
      const n = cur;
      cur = cur.nextSibling;
      n.remove();
    }
  }

  const pressSelector = 'button, a, summary';
  function markPressable(root) {
    if (!root) return;
    if (root.matches && root.matches(pressSelector)) root.classList.add('pressable');
    if (!root.querySelectorAll) return;
    const list = root.querySelectorAll(pressSelector);
    for (let i = 0; i < list.length; i++) list[i].classList.add('pressable');
  }

  const skelSelector = '.skel, .homeSkeleton, .analysisSkeleton';

  function handoff(el, next) {
    const skel = el.firstElementChild;
    if (reduceMotion || !skel || !skel.matches(skelSelector) || el.closest('[hidden]') ||
      (next.firstElementChild && next.firstElementChild.matches(skelSelector))) return;
    const ghost = document.createElement('div');
    ghost.className = 'skelGhost';
    ghost.setAttribute('aria-hidden', 'true');
    ghost.appendChild(skel);
    el.before(ghost);
    el.classList.add('reveal');
    setTimeout(() => { ghost.remove(); el.classList.remove('reveal'); }, 300);
  }

  function patch(el, html) {
    if (!el) return;
    const tpl = document.createElement('template');
    tpl.innerHTML = html;
    handoff(el, tpl.content);
    sync(el, tpl.content);
    markPressable(el);
  }

  const listSkeleton = (n) => '<div class="skel" aria-hidden="true">' + '<div class="skelRow"><i class="sa skeletonBlock"></i><span class="sb"><i class="skeletonBlock"></i><i class="skeletonBlock"></i></span></div>'.repeat(n) + '</div>';
  const logSkeleton = (n) => '<div class="skel" aria-hidden="true">' + '<div class="skelLog"><i class="skeletonBlock"></i><i class="skeletonBlock"></i><i class="skeletonBlock"></i></div>'.repeat(n) + '</div>';
  const emptySkeleton = () => '<div class="empty skelEmpty" aria-hidden="true"><i class="skeletonBlock"></i></div>';
  const homeSkeleton = () => '<div class="homeSkeleton" aria-hidden="true"><div class="skeletonBlock skelBanner"></div>' +
    '<div class="homeSection">' + '<div class="skelHomeRow"><i class="skeletonBlock"></i><i class="skeletonBlock"></i></div>'.repeat(4) + '</div>' +
    '<div class="homeSection">' + '<div class="skelHomeRow"><i class="skeletonBlock"></i><i class="skeletonBlock"></i></div>'.repeat(3) + '</div></div>';
  const analysisSkeleton = () => '<div class="analysisSkeleton" aria-hidden="true"><i class="skeletonBlock skTitle"></i>' +
    '<div class="analysisSkeletonCard"><i class="skeletonBlock"></i><i class="skeletonBlock"></i></div>'.repeat(6) + '</div>';

  let loads = 0;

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

  function resolveLabel(pkg) {
    if (!pkg || state.labels[pkg] || state.labelsTried[pkg]) return state.labels[pkg] || '';
    state.labelsTried[pkg] = true;
    if (typeof ksu === 'undefined' || !ksu || typeof ksu.getPackagesInfo !== 'function' || !pkgPattern.test(pkg)) return '';
    try {
      const info = JSON.parse(ksu.getPackagesInfo(JSON.stringify([pkg])));
      const item = (info || []).find((i) => i.packageName === pkg);
      if (item && item.appLabel) state.labels[pkg] = String(item.appLabel);
    } catch (e) {}
    return state.labels[pkg] || '';
  }

  function gameDisplayName(pkg) {
    if (!pkg) return '';
    for (let i = 0; i < state.apps.length; i++) {
      if (state.apps[i].pkg === pkg) return appDisplayName(state.apps[i]);
    }
    return state.labels[pkg] || resolveLabel(pkg) || pkgDisplayName(pkg);
  }

  function statusText() {
    const s = state.status;
    if (!hostAvailable() || !s) return 'Stopped';
    const g = s.game || {};
    if (g.state && g.state !== 'idle') {
      const pkg = g.package || g.foreground || '';
      return pkg ? gameDisplayName(pkg) : 'Running';
    }
    return 'Running';
  }

  function renderLive() {
    const el = $('liveText');
    if (!el) return;
    const txt = statusText();
    if (el.textContent !== txt) el.textContent = txt;
    const stopped = !hostAvailable() || !state.status;
    el.title = stopped ? 'Start JX Tweaks from the module manager or reboot.' : '';
  }

  function homeInfo() {
    const info = Object.assign({ uiFps: state.uiFps }, state.info);
    const s = state.status;
    const g = s && s.game;
    if (g && g.state && g.state !== 'idle') {
      const pkg = g.package || g.foreground || '';
      if (pkg) info.gameLabel = gameDisplayName(pkg);
    }
    return info;
  }

  function sampleFps() {
    let start;
    let frames = 0;
    const tick = (now) => {
      if (start === undefined) start = now;
      else frames++;
      if (now - start < 250) return requestAnimationFrame(tick);
      state.uiFps = frames * 1000 / (now - start);
      if (state.tab === 'home') drawHome();
    };
    requestAnimationFrame(tick);
  }

  function drawHome() {
    const html = state.homeLoaded
      ? renderHome(state.status, homeInfo())
      : (hostAvailable() ? homeSkeleton() : '');
    if (html && html !== state.homeHtml) {
      state.homeHtml = html;
      patch($('home'), html);
    }
    renderLive();
  }

  function drawAnalysis() {
    const content = state.status
      ? renderAnalysis(state.status, state.open, state.timeline)
      : '<div class="notice"><h2>Service stopped</h2><p>Start the service from the module manager or reboot to see analysis.</p></div>';
    const html = state.statusLoaded ? content : (hostAvailable() ? analysisSkeleton() : '');
    if (html && html !== state.analysisHtml) {
      state.analysisHtml = html;
      patch($('analysis'), html);
    }
  }

  function drawLogs() {
    const html = state.logsLoaded
      ? renderLog(state.logs, state.logFilter, state.logsError)
      : (hostAvailable() ? logSkeleton(6) : '');
    if (html && html !== state.logsHtml) {
      state.logsHtml = html;
      patch($('logList'), html);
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
    const first = !state.statusLoaded;
    state.busy = true;
    let changed = false;
    try {
      const r = await ctl('status');
      const line = state.tab === 'debug' ? (await ctl('timeline')).stdout : state.timeline;
      if (r.stdout !== state.raw || line !== state.timeline) {
        state.timeline = line;
        state.raw = r.stdout;
        const s = JSON.parse(r.stdout);
        state.status = s && s.running ? s : null;
        if (state.status && state.status.game && state.status.game.state !== 'idle') resolveLabel(state.status.game.package || state.status.game.foreground);
        changed = true;
      }
    } catch (e) {
      state.raw = '';
      state.status = null;
      changed = true;
    }
    state.busy = false;
    state.statusLoaded = true;
    if (changed || first) {
      drawTab();
      if (state.tab === 'games' && appsKey() !== state.drawn) drawApps();
    }
    renderLive();
  }

  const runningPkg = () => (state.status && state.status.game && state.status.game.state !== 'idle' ? state.status.game.package : '');
  const thermalOk = () => !(state.status && state.status.tweaks && (state.status.tweaks.unsupported || []).some((u) => u.name === 'thermalControl'));
  const dsInfo = () => (state.status && state.status.downscale) || null;
  const rfInfo = () => (state.status && state.status.refresh) || null;
  const appsKey = () => {
    const d = dsInfo() || {};
    const r = rfInfo() || {};
    return (r.available === true) + ':' + (r.rates || []).join('/') + ':' + (r.state === 'failed' ? r.package + r.reason : '') + ':' + runningPkg() + ':' + thermalOk() + ':' + (d.available !== false) + ':' + (d.min || '') + '-' + (d.max || '') + ':' + (d.state === 'failed' ? d.package + d.reason : '');
  };

  function currentList() {
    if (state.sheetPkg && state.frozenOrder) {
      const byPkg = new Map();
      state.apps.forEach((a) => byPkg.set(a.pkg, a));
      const frozen = [];
      state.frozenOrder.forEach((p) => { if (byPkg.has(p)) frozen.push(byPkg.get(p)); });
      return frozen;
    }
    return visibleApps(state.apps, state.cfg, state.appFilter, state.query);
  }

  function drawApps() {
    const list = currentList();
    const shown = list.slice(0, state.appLimit);
    state.appsVisibleCount = list.length;
    const countEl = $('appCount');
    if (!state.appsLoaded) {
      countEl.textContent = '';
      if (hostAvailable()) {
        const content = appListSkeleton();
        if (content !== state.appsHtml) {
          state.appsHtml = content;
          patch($('appList'), content);
        }
      } else if (state.appsHtml) {
        state.appsHtml = '';
        patch($('appList'), '');
      }
      state.drawn = appsKey();
      return;
    }
    countEl.textContent = list.length + (list.length === 1 ? ' app' : ' apps');
    const content = renderApps(shown, state.cfg, state.sheetPkg, runningPkg(), state.icons, thermalOk(), state.appsError, dsInfo(), rfInfo());
    state.drawn = appsKey();
    if (content === state.appsHtml) return;
    state.appsHtml = content;
    patch($('appList'), content);
  }

  function appListSkeleton() {
    return '<div class="skel" aria-hidden="true">' + '<div class="skelRow"><i class="sa skeletonBlock"></i><span class="sb"><i class="skeletonBlock"></i><i class="skeletonBlock"></i></span></div>'.repeat(6) + '</div>';
  }

  function loadMoreApps() {
    if (!state.appsLoaded || state.sheetPkg) return;
    const list = currentList();
    if (state.appLimit >= list.length) return;
    const start = state.appLimit;
    const end = Math.min(list.length, start + 60);
    const wrap = $('appList').querySelector('.apps');
    if (!wrap) {
      state.appLimit = end;
      drawApps();
      return;
    }
    const tmp = document.createElement('div');
    tmp.innerHTML = list.slice(start, end).map((a) => appRow(a, state.cfg[a.pkg], state.sheetPkg, a.pkg === runningPkg(), state.icons, thermalOk(), dsInfo(), rfInfo())).join('');
    const frag = document.createDocumentFragment();
    while (tmp.firstChild) frag.appendChild(tmp.firstChild);
    wrap.appendChild(frag);
    markPressable(wrap);
    state.appLimit = end;
    state.appsHtml = '';
  }

  async function loadApps() {
    if (state.appsLoading) return;
    state.appsLoading = true;
    progress(true);
    try {
      const r = await exec(profilerCmd + ' apps');
      state.apps = parseApps(r.stdout);
      state.appsError = false;
      if (typeof ksu.getPackagesInfo === 'function' && state.apps.length) {
        try {
          const info = [];
          for (let i = 0; i < state.apps.length; i += 10) {
            await new Promise((r) => setTimeout(r));
            info.push(...JSON.parse(ksu.getPackagesInfo(JSON.stringify(state.apps.slice(i, i + 10).map((a) => a.pkg)))));
          }
          const labels = new Map(info.map((i) => [i.packageName, i.appLabel]));
          state.apps.forEach((a) => { if (labels.get(a.pkg)) a.label = labels.get(a.pkg); });
          info.forEach((i) => { if (i.packageName && i.appLabel) state.labels[i.packageName] = String(i.appLabel); });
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
    await autoEnable();
    state.appsHtml = '';
    drawApps();
    renderLive();
    if (state.tab === 'home') drawHome();
    state.appsLoading = false;
    progress(false);
  }

  async function autoEnable() {
    const marker = dataDir + '/auto.list';
    try {
      const r = await exec('cat ' + modDir + '/games.txt; echo ---; cat ' + marker + ' 2>/dev/null');
      const parts = r.stdout.split('---');
      const list = new Set(parts[0].split('\n').map((l) => l.trim()));
      const done = new Set((parts[1] || '').split('\n').map((l) => l.trim()));
      for (const { pkg } of state.apps) {
        if (!list.has(pkg) || done.has(pkg)) continue;
        if (!state.cfg[pkg]) {
          const thermal = thermalOk();
          const res = await ctl('set ' + pkg + ' 1 0 performance ' + (thermal ? 1 : 0));
          if (res.stdout.trim() !== 'ok') continue;
          state.cfg[pkg] = { tweaks: true, dnd: false, profile: 'performance', thermal, downscale: 0, refresh: 0 };
        }
        await exec('echo ' + pkg + ' >> ' + marker);
      }
    } catch (e) {
      toast('Could not auto-enable games');
    }
  }

  async function loadCfg() {
    try {
      const r = await ctl('games');
      const g = JSON.parse(r.stdout);
      state.cfg = {};
      (g.games || []).forEach((x) => {
        state.cfg[x.package] = {
          tweaks: !!x.tweaks, dnd: !!x.dnd, profile: x.profile || 'balanced', thermal: !!x.thermal,
          downscale: x.downscale ? Number(x.downscale) || 0 : 0, refresh: x.refresh ? Number(x.refresh) || 0 : 0
        };
      });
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
      toast('Could not save. Is the background service running?');
      await loadCfg();
    }
    drawApps();
    if (state.sheetPkg === pkg) drawSheet();
    refreshStatus();
  }

  async function loadLogs(showProgress) {
    if (!hostAvailable()) {
      state.logsLoaded = true;
      state.logs = [];
      state.logsError = false;
      state.logRaw = null;
      drawLogs();
      return;
    }
    if (state.logsLoading) return;
    state.logsLoading = true;
    if (showProgress) progress(true);
    try {
      let r = await exec(daemonCmd + ' log 300');
      if (!r.stdout.trim()) r = await exec('tail -n 300 ' + dataDir + '/jx.log');
      if (state.logsLoaded && r.stdout === state.logRaw) {
        state.logsLoading = false;
        if (showProgress) progress(false);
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
    drawLogs();
    state.logsLoading = false;
    if (showProgress) progress(false);
  }

  function copyText(body, okMsg) {
    if (!body) { toast('Nothing to copy'); return; }
    const legacy = () => {
      const box = document.createElement('textarea');
      box.value = body;
      box.style.cssText = 'position:fixed;top:0;left:0;opacity:0';
      document.body.appendChild(box);
      box.select();
      try { document.execCommand('copy'); toast(okMsg); } catch (e) { toast('Copy not allowed here'); }
      box.remove();
    };
    if (navigator.clipboard && navigator.clipboard.writeText) navigator.clipboard.writeText(body).then(() => toast(okMsg), legacy);
    else legacy();
  }

  function logBody(entries) {
    return entries.map((e) => fullStamp(e.t) + '  ' + (e.level === 'E' ? 'Error' : 'Succeeded') + '  ' + e.msg).join('\n');
  }

  function copyLog() {
    const rows = state.logs.filter((e) => state.logFilter === 'all' || e.level === state.logFilter);
    copyText(logBody(rows), rows.length ? 'Copied ' + rows.length + ' log line' + (rows.length === 1 ? '' : 's') : 'Nothing to copy');
  }

  async function shareLogs() {
    if (!hostAvailable()) { toast('Open from the root manager to share'); return; }

    const src = dataDir + '/BUGREPORT.txt';
    const script = [
      'u=content://media/external/file',
      'w="_data LIKE \'%/Download/JXTweaks/%\'"',
      'content delete --uri $u --where "$w"',
      'if [ $(getprop ro.build.version.sdk) -ge 29 ]; then p=relative_path:s:Download/JXTweaks/; else p=_data:s:/storage/emulated/0/Download/JXTweaks/BUGREPORT.txt; fi',
      'content insert --uri $u --bind _display_name:s:BUGREPORT.txt --bind mime_type:s:text/plain --bind $p',
      'f=$u/$(content query --uri $u --projection _id --where "$w" | sed -n "s/.*_id=//p" | tail -n 1)',
      'content write --uri $f && content read --uri $f | grep -q . || exit 3',
      'am start -a android.intent.action.SEND -t text/plain -d $f --eu android.intent.extra.STREAM $f --grant-read-uri-permission || exit 4',
      '(sleep 600; content delete --uri $u --where "$w") > /dev/null 2>&1 < /dev/null &'
    ].join('\n');
    const button = $('logShare');
    button.disabled = true;
    try {
      const res = await exec('[ -s ' + src + ' ] || exit 2; cat ' + src + " | su 2000 -c '" + script.replace(/'/g, "'\\''") + "'", 20000);
      if (res.errno === 2) toast('No report yet. Play a game first');
      else if (res.errno !== 0 || /^Error/m.test(res.stderr)) toast('Share failed');
    } catch (e) {
      toast('Share failed');
    } finally {
      button.disabled = false;
    }
  }
  function setTab(tab) {
    const tabs = ['home', 'games', 'debug'];
    if (tabs.indexOf(tab) < 0 || state.tab === tab) return;
    state.scroll[state.tab] = window.scrollY || window.pageYOffset || 0;
    state.tab = tab;
    document.body.dataset.tab = tab;
    document.querySelectorAll('.skelGhost').forEach((n) => n.remove());
    ['home', 'games', 'debug'].forEach((t) => { $(t).hidden = t !== tab; });
    document.querySelectorAll('.tabs button[data-tab]').forEach((b) => b.setAttribute('aria-selected', b.dataset.tab === tab ? 'true' : 'false'));
    if (document.activeElement && document.activeElement.blur) document.activeElement.blur();
    $('pageTitle').textContent = tabInfo[tab][0];
    if (tab === 'home') { drawHome(); refreshStatus(); loadInfo('live'); }
    if (tab === 'games') {
      drawApps();
      if (!state.appsLoaded) setTimeout(loadApps, 250);
      refreshStatus();
    }
    if (tab === 'debug') {
      drawAnalysis();
      drawLogs();
      loadLogs(true);
      refreshStatus();
    }
    const target = state.scroll[tab] || 0;
    window.scrollTo(0, target);
  }

  function setSegIndex(container, b, attr) {
    const btns = container.querySelectorAll('button[data-filter], button[data-act="profile"]');
    let idx = 0;
    for (let i = 0; i < btns.length; i++) {
      const on = btns[i] === b;
      btns[i].setAttribute(attr, on ? 'true' : 'false');
      if (on) idx = i;
    }
    container.style.setProperty('--seg-index', String(idx));
  }

  function segment(container, handler) {
    container.addEventListener('click', (e) => {
      const b = e.target.closest('button[data-filter]');
      if (!b) return;
      setSegIndex(container, b, 'aria-pressed');
      handler(b.dataset.filter);
    });
  }

  function toggleDetails(d) {
    const body = d.querySelector('.dbody');
    if (!body) return;
    const key = d.dataset.key;
    const opening = !state.open[key];
    state.open[key] = opening;
    const from = body.getBoundingClientRect().height;
    if (reduceMotion || !body.animate) {
      d.open = opening;
      return;
    }
    if (body.getAnimations) body.getAnimations().forEach((a) => a.cancel());
    else if (body._jxAnim) body._jxAnim.cancel();
    if (opening) d.open = true;
    const target = opening ? body.scrollHeight : 0;
    const anim = body.animate([{ height: from + 'px' }, { height: target + 'px' }], { duration: 260, easing: emphasized, fill: 'both' });
    body._jxAnim = anim;
    anim.onfinish = () => {
      if (body._jxAnim === anim) body._jxAnim = null;
      anim.cancel();
      d.open = opening;
      body.style.height = '';
    };
  }

  let launching = false;

  async function launchApp(pkg, label) {
    if (!pkgPattern.test(pkg) || launching) return;
    launching = true;
    const intent = 'android.intent.category.LAUNCHER';
    const cmd = 'c=$(cmd package resolve-activity --brief -c ' + intent + ' ' + pkg + ' 2>/dev/null | tail -n 1); case "$c" in */*) am start -n "$c" > /dev/null 2>&1 && echo launched ;; *) monkey -p ' + pkg + ' -c ' + intent + ' 1 2>&1 | grep -q "Events injected: 1" && echo launched ;; esac';
    try {
      const r = await exec(cmd);
      toast(r.stdout.indexOf('launched') >= 0 ? 'Launching ' + label : 'Could not launch ' + label);
    } catch (e) {
      toast('Could not launch ' + label);
    } finally {
      setTimeout(() => { launching = false; }, 3000);
    }
  }

  function sheetDefaults(c) {
    return Object.assign({ tweaks: false, dnd: false, profile: 'performance', thermal: false, downscale: 0, refresh: 0 }, c);
  }

  async function loadSpoof() {
    try {
      const r = await exec('cd ' + dataDir + ' && [ "$(cat .zygisk)" = "$(cat /proc/sys/kernel/random/boot_id)" ] && echo zygisk; [ -f boxloot ] && echo boxloot; grep -H . spoof/* 2>/dev/null');
      const lines = r.stdout.split('\n');
      state.zygisk = lines.indexOf('zygisk') >= 0;
      state.boxloot = lines.indexOf('boxloot') >= 0;
      state.spoof = {};
      lines.forEach((l) => {
        const m = /^spoof\/([^:]+):(.+)$/.exec(l);
        if (m) state.spoof[m[1]] = m[2].split('|')[2];
      });
    } catch (e) {
      state.zygisk = false;
    }
    drawSheet();
  }

  async function saveSpoof(pkg, model) {
    if (!pkgPattern.test(pkg)) return;
    const d = spoofDevices.find((x) => x[3] === model);
    const file = dataDir + '/spoof/' + pkg;
    try {
      const r = await exec(d ? 'mkdir -p ' + dataDir + "/spoof && printf %s '" + d.slice(1).join('|') + "' > " + file : 'rm -f ' + file);
      if (r.errno) throw new Error(r.stderr);
    } catch (e) {
      toast('Could not save spoof device');
    }
    loadSpoof();
  }

  function spoofBlock(pkg) {
    const model = state.spoof[pkg] || '';
    const row = toggleRow('spoof', 'Spoof Device', state.zygisk ? 'Zygisk required. Applies at next launch' : 'Zygisk required, not found', !!model, !state.zygisk && !model, true, false);
    if (!model) return row;
    const cur = spoofDevices.find((d) => d[3] === model);
    const open = !!state.spoofOpen && state.zygisk;
    const head = '<button type="button" class="sheetRow spoofHead" data-act="spoofList" data-key="spoofDevice" aria-expanded="' + open + '"' + (state.zygisk ? '' : ' disabled') + '><span>Device</span><b>' + esc(cur ? cur[0] : model) + '</b>' + chevron + '</button>';
    if (!open) return row + head;
    const q = String(state.spoofQuery || '').trim().toLowerCase();
    let hits = 0;
    const options = spoofDevices.map((d) => {
      const terms = (d[0] + ' ' + d[1] + ' ' + d[2] + ' ' + d[3]).toLowerCase();
      const hit = !q || terms.indexOf(q) >= 0;
      if (hit) hits++;
      return '<button type="button" role="radio" data-act="spoofPick" data-model="' + esc(d[3]) + '" data-search="' + esc(terms) + '" aria-checked="' + (d[3] === model) + '"' + (hit ? '' : ' hidden') + '>' + esc(d[0]) + '</button>';
    }).join('');
    const panel = '<div class="spoofPanel" data-key="spoofPanel">' +
      '<label class="spoofSearch">' + icon('search') +
      '<input type="search" class="spoofSearchInput" data-key="spoofSearch" placeholder="Search devices" aria-label="Search spoof devices" autocomplete="off" autocapitalize="off" spellcheck="false" value="' + esc(state.spoofQuery || '') + '">' +
      '</label>' +
      '<div class="spoofList" data-key="spoofList" role="radiogroup" aria-label="Spoofed device">' + options +
      '<div class="spoofEmpty" role="status"' + (hits ? ' hidden' : '') + '>No devices match</div></div></div>';
    return row + head + panel;
  }

  async function saveBoxloot(on) {
    try {
      const r = await exec((on ? 'touch ' : 'rm -f ') + dataDir + '/boxloot');
      if (r.errno) throw new Error(r.stderr);
    } catch (e) {
      toast('Could not save Boxloot');
    }
    loadSpoof();
  }

  function boxlootBlock(pkg) {
    if (pkg !== 'com.garena.game.codm') return '';
    return toggleRow('boxloot', 'Enable Boxloot', state.zygisk ? 'Zygisk required. Applies at next launch' : 'Zygisk required, not found', state.boxloot, !state.zygisk && !state.boxloot, true, false);
  }

  function drawSheet() {
    const pkg = state.sheetPkg;
    if (!pkg) return;
    const app = state.apps.find((a) => a.pkg === pkg);
    if (!app) return;
    const cur = sheetDefaults(state.cfg[pkg]);
    const ds = dsInfo();
    const rf = rfInfo();
    const tOk = thermalOk();
    const name = appDisplayName(app);
    const letter = esc(avatarLetter(app.pkg, app.label));
    const img = state.icons ? '<img src="ksu://icon/' + esc(app.pkg) + '" alt="" loading="lazy" decoding="async">' : '';
    const header = '<div class="sheetHead"><span class="avatar sheetAvatar" data-l="' + letter + '">' + img + '</span>' +
      '<div class="sheetTitleWrap"><h2 id="sheetTitle">' + esc(name) + '</h2><span class="sheetPkg">' + esc(app.pkg) + '</span></div>' +
      '<button type="button" class="closeBtn pressable" data-act="close" aria-label="Close">' + icon('close') + '</button></div>';
    const noThermal = tOk === false && !cur.thermal;
    const thermalHint = noThermal ? 'Not supported on this device' : (cur.thermal ? 'No temperature limit until the game exits' : 'Removes temperature limits while the game runs');
    let confirm = '';
    if (state.sheetConfirmThermal) {
      confirm = '<div class="confirm"><p>Disable thermal throttling?</p><p>This removes every temperature limit until the game exits. Overheating can damage the phone. Do not play while charging.</p>' +
        '<div class="confirmActions"><button type="button" class="pressable" data-act="thermalCancel">Cancel</button><button type="button" class="pressable" data-act="thermalConfirm">Disable</button></div></div>';
    }
    const flash = state.toggleFlash && state.toggleFlash.pkg === pkg ? state.toggleFlash.act : '';
    const body = toggleRow('tweaks', 'Apply tweaks', '', cur.tweaks, false, false, flash === 'tweaks') +
      toggleRow('dnd', 'Turn on DND', '', cur.dnd, false, false, flash === 'dnd') +
      toggleRow('thermal', 'Disable thermal throttling', thermalHint, cur.thermal, noThermal, true, flash === 'thermal') + confirm +
      downscaleBlock(pkg, cur, ds, flash === 'downscale') +
      profileBlock(cur) +
      refreshBlock(pkg, cur, rf) +
      boxlootBlock(pkg) +
      spoofBlock(pkg);
    const foot = '<button type="button" class="launchBtn pressable" data-act="launch" aria-label="Launch ' + esc(name) + '"><span>Launch ' + esc(name) + '</span></button>';
    patch($('sheetHeader'), header);
    patch($('sheetContent'), body);
    patch($('sheetFoot'), foot);
  }

  function lockScroll() {
    state.sheetScrollY = window.scrollY || window.pageYOffset || 0;
    document.body.style.position = 'fixed';
    document.body.style.top = (-state.sheetScrollY) + 'px';
    document.body.style.left = '0';
    document.body.style.right = '0';
    document.body.style.width = '100%';
  }

  function unlockScroll() {
    document.body.style.position = '';
    document.body.style.top = '';
    document.body.style.left = '';
    document.body.style.right = '';
    document.body.style.width = '';
    window.scrollTo(0, state.sheetScrollY || 0);
  }

  function openSheet(pkg) {
    if (!state.apps.some((a) => a.pkg === pkg)) return;
    if (state.sheetPkg) return;
    state.frozenOrder = visibleApps(state.apps, state.cfg, state.appFilter, state.query).map((a) => a.pkg);
    state.sheetPkg = pkg;
    state.sheetConfirmThermal = false;
    state.spoofOpen = false;
    state.spoofQuery = '';
    state.toggleFlash = null;
    state.sheetReturnFocus = document.activeElement;
    lockScroll();
    const root = $('sheetRoot');
    const sheet = $('sheet');
    sheet.style.transform = '';
    sheet.style.transition = '';
    $('sheetScrim').style.opacity = '';
    drawSheet();
    root.hidden = false;
    sheet.style.height = '';
    sheet.style.height = sheet.offsetHeight + 'px';
    root.classList.add('open');
    document.querySelector('.tabs').setAttribute('aria-hidden', 'true');
    document.querySelector('.stage').setAttribute('aria-hidden', 'true');
    if (!state.historyPushed) {
      try { history.pushState({ jxSheet: 1 }, ''); state.historyPushed = true; } catch (e) { state.historyPushed = false; }
    }
    drawApps();
    sheet.focus();
    loadSpoof();
  }

  function reorderAppsAnimated() {
    const oldRows = $('appList').querySelectorAll('.app');
    const before = {};
    for (let i = 0; i < oldRows.length; i++) before[oldRows[i].dataset.pkg] = oldRows[i].getBoundingClientRect().top;
    state.appsHtml = '';
    drawApps();
    if (reduceMotion) return;
    const newRows = $('appList').querySelectorAll('.app');
    for (let i = 0; i < newRows.length; i++) {
      const pkg = newRows[i].dataset.pkg;
      if (before[pkg] === undefined) continue;
      const dy = before[pkg] - newRows[i].getBoundingClientRect().top;
      if (Math.abs(dy) > 1 && newRows[i].animate) {
        newRows[i].animate([{ transform: 'translateY(' + dy + 'px)' }, { transform: 'translateY(0)' }], { duration: 260, easing: emphasized });
      }
    }
  }

  function closeSheet(fromPop) {
    if (!state.sheetPkg) return;
    const root = $('sheetRoot');
    const sheet = $('sheet');
    const scrim = $('sheetScrim');
    state.sheetPkg = null;
    state.sheetConfirmThermal = false;
    if (!fromPop && state.historyPushed) {
      state.historyPushed = false;
      try { history.back(); } catch (e) {}
    } else {
      state.historyPushed = false;
    }
    root.classList.remove('open');
    sheet.classList.remove('dragging');
    sheet.style.transform = '';
    sheet.style.transition = '';
    scrim.style.opacity = '';
    const finish = () => {
      if (state.sheetPkg) return;
      root.hidden = true;
      document.querySelector('.tabs').removeAttribute('aria-hidden');
      document.querySelector('.stage').removeAttribute('aria-hidden');
      unlockScroll();
      reorderAppsAnimated();
      const f = state.sheetReturnFocus;
      state.sheetReturnFocus = null;
      if (f && f.focus && document.body.contains(f)) {
        try { f.focus({ preventScroll: true }); } catch (e) { try { f.focus(); } catch (_) {} }
      }
    };
    if (reduceMotion) finish();
    else setTimeout(finish, 240);
  }

  function updateRangeUi(input) {
    const block = input.closest('.dsBlock');
    if (!block) return;
    const min = Number(input.min);
    const max = Number(input.max);
    const v = snapScale(input.value, min, max);
    input.value = v;
    input.setAttribute('aria-valuetext', scaleX(v));
    const valEl = block.querySelector('.dsValue');
    if (valEl) valEl.textContent = scaleX(v);
    const fill = block.querySelector('.dsTrack i');
    if (fill) fill.style.transform = 'scaleX(' + dsFrac(v, min, max).toFixed(3) + ')';
    const ticks = block.querySelectorAll('.dsTicks i');
    for (let i = 0; i < ticks.length; i++) ticks[i].classList.toggle('on', Number(ticks[i].dataset.v) === v);
  }

  function pressEffects() {
    let target = null;
    let timer = null;
    let startX = 0;
    let startY = 0;
    const cancel = () => {
      clearTimeout(timer);
      timer = null;
      if (target) target.classList.remove('pressed');
      target = null;
    };
    const start = (node, x, y, isMouse, button) => {
      if (reduceMotion || (isMouse && button > 0)) return;
      const host = node.closest && node.closest(pressSelector);
      if (!host || host.disabled) return;
      cancel();
      target = host;
      startX = x;
      startY = y;
      timer = setTimeout(() => {
        timer = null;
        if (target === host) host.classList.add('pressed');
      }, 40);
    };
    const move = (x, y) => {
      if (!target) return;
      if (Math.abs(x - startX) > 8 || Math.abs(y - startY) > 8) cancel();
    };
    let lastTouch = 0;
    if (window.PointerEvent) {
      document.addEventListener('pointerdown', (e) => start(e.target, e.clientX, e.clientY, e.pointerType === 'mouse', e.button), { passive: true });
      document.addEventListener('pointermove', (e) => move(e.clientX, e.clientY), { passive: true });
      document.addEventListener('pointerup', cancel, { passive: true });
      document.addEventListener('pointercancel', cancel, { passive: true });
    } else {
      if ('ontouchstart' in window) {
        document.addEventListener('touchstart', (e) => { lastTouch = Date.now(); const t = e.touches[0]; if (t) start(e.target, t.clientX, t.clientY, false, 0); }, { passive: true });
        document.addEventListener('touchmove', (e) => { lastTouch = Date.now(); const t = e.touches[0]; if (t) move(t.clientX, t.clientY); }, { passive: true });
        document.addEventListener('touchend', (e) => { lastTouch = Date.now(); cancel(); }, { passive: true });
        document.addEventListener('touchcancel', (e) => { lastTouch = Date.now(); cancel(); }, { passive: true });
      }
      document.addEventListener('mousedown', (e) => { if (Date.now() - lastTouch > 700) start(e.target, e.clientX, e.clientY, true, e.button); });
      document.addEventListener('mousemove', (e) => { if (Date.now() - lastTouch > 700) move(e.clientX, e.clientY); });
      document.addEventListener('mouseup', (e) => { if (Date.now() - lastTouch > 700) cancel(); });
    }
    window.addEventListener('scroll', cancel, { passive: true });
  }

  function sheetDrag() {
    const sheet = $('sheet');
    const scrim = $('sheetScrim');
    const body = $('sheetContent');
    let drag = null;
    sheet.addEventListener('touchstart', (e) => {
      if (!state.sheetPkg || e.touches.length > 1) return;
      if (e.target.closest && e.target.closest('.spoofList')) return;
      const t = e.touches[0];
      const inBody = body.contains(e.target);
      drag = {
        x: t.clientX, y: t.clientY, dy: 0, speed: 0, time: e.timeStamp, on: false,
        canDown: !inBody || body.scrollTop <= 0,
        canUp: !inBody || body.scrollTop + body.clientHeight >= body.scrollHeight - 1
      };
    }, { passive: true });
    sheet.addEventListener('touchmove', (e) => {
      if (!drag) return;
      const t = e.touches[0];
      const dx = t.clientX - drag.x;
      const dy = t.clientY - drag.y;
      if (!drag.on) {
        if (Math.abs(dx) < 4 && Math.abs(dy) < 4) return;
        if (Math.abs(dx) > Math.abs(dy) || !(dy > 0 ? drag.canDown : drag.canUp)) { drag = null; return; }
        drag.on = true;
        sheet.classList.add('dragging');
        scrim.style.transition = 'none';
      }
      if (e.cancelable) e.preventDefault();
      drag.speed = (dy - drag.dy) / Math.max(1, e.timeStamp - drag.time);
      drag.dy = dy;
      drag.time = e.timeStamp;
      const shift = dy > 0 ? dy : -60 * (1 - Math.exp(dy / 150));
      sheet.style.transform = 'translateY(' + shift + 'px)';
      scrim.style.opacity = String(Math.max(0, 1 - Math.max(0, dy) / window.innerHeight));
    }, { passive: false });
    const end = (e) => {
      const d = drag;
      drag = null;
      if (!d || !d.on) return;
      sheet.classList.remove('dragging');
      scrim.style.transition = '';
      const flick = d.dy > 30 && d.speed > 0.5 && e.timeStamp - d.time < 100;
      if (e.type === 'touchend' && (d.dy > 110 || flick)) {
        closeSheet(false);
        return;
      }
      sheet.style.transform = '';
      scrim.style.opacity = '';
    };
    sheet.addEventListener('touchend', end);
    sheet.addEventListener('touchcancel', end);
  }

  function sliderTouch() {
    const box = $('sheetContent');
    let touch = null;
    const set = (x) => {
      const input = touch.input;
      const r = input.getBoundingClientRect();
      const min = Number(input.min);
      const frac = Math.min(1, Math.max(0, (x - r.left - 8) / (r.width - 16)));
      input.value = min + (Number(input.max) - min) * frac;
      updateRangeUi(input);
    };
    box.addEventListener('touchstart', (e) => {
      const slider = e.target.closest('.dsSlider');
      const t = e.touches[0];
      touch = slider ? { input: slider.querySelector('.dsRange'), x: t.clientX, y: t.clientY, axis: '' } : null;
    }, { passive: true });
    box.addEventListener('touchmove', (e) => {
      if (!touch) return;
      const t = e.touches[0];
      const dx = Math.abs(t.clientX - touch.x);
      const dy = Math.abs(t.clientY - touch.y);
      if (!touch.axis && (dx >= 4 || dy >= 4)) touch.axis = dx > dy ? 'x' : 'y';
      if (touch.axis === 'x') set(t.clientX);
    }, { passive: true });
    box.addEventListener('touchend', (e) => {
      if (touch && touch.axis !== 'y') {
        set(e.changedTouches[0].clientX);
        touch.input.dispatchEvent(new Event('change', { bubbles: true }));
      }
      touch = null;
    });
    box.addEventListener('touchcancel', () => { touch = null; });
  }

  function trapFocus(e) {
    if (!state.sheetPkg) return;
    if (e.key === 'Escape') {
      e.preventDefault();
      closeSheet(false);
      return;
    }
    if (e.key !== 'Tab') return;
    const sheet = $('sheet');
    const nodes = sheet.querySelectorAll('a[href], button:not([disabled]), input:not([disabled]), [tabindex]:not([tabindex="-1"])');
    const list = [];
    for (let i = 0; i < nodes.length; i++) if (nodes[i].offsetParent !== null) list.push(nodes[i]);
    if (!list.length) { e.preventDefault(); sheet.focus(); return; }
    const first = list[0];
    const last = list[list.length - 1];
    if (e.shiftKey) {
      if (document.activeElement === first || !sheet.contains(document.activeElement)) {
        e.preventDefault();
        last.focus();
      }
    } else if (document.activeElement === last || !sheet.contains(document.activeElement)) {
      e.preventDefault();
      first.focus();
    }
  }

  function boot() {
    $('hostNote').hidden = hostAvailable();
    markPressable(document.body);
    $('pageTitle').textContent = tabInfo[state.tab][0];
    document.querySelector('.tabs').addEventListener('click', (e) => {
      const b = e.target.closest('button[data-tab]');
      if (b && b.dataset.tab !== state.tab) setTab(b.dataset.tab);
    });
    $('analysis').addEventListener('toggle', (e) => {
      const d = e.target;
      if (d.tagName === 'DETAILS' && d.dataset.key) state.open[d.dataset.key] = d.open;
    }, true);
    $('analysis').addEventListener('click', (e) => {
      const head = e.target.closest('summary');
      if (!head) return;
      e.preventDefault();
      toggleDetails(head.parentNode);
      if ($('analysis')) refreshStatus();
    });
    segment($('appFilter'), (f) => {
      state.appFilter = f;
      state.appLimit = 80;
      state.appsHtml = '';
      drawApps();
    });
    segment($('logFilter'), (f) => {
      state.logFilter = f;
      drawLogs();
    });
    $('logShare').addEventListener('click', shareLogs);
    $('logCopy').addEventListener('click', copyLog);
    let typing = 0;
    $('search').addEventListener('input', (e) => {
      $('searchClear').hidden = !e.target.value;
      clearTimeout(typing);
      typing = setTimeout(() => { state.query = e.target.value; state.appLimit = 80; state.appsHtml = ''; drawApps(); }, 120);
    });
    $('searchClear').addEventListener('click', () => {
      $('search').value = '';
      $('searchClear').hidden = true;
      state.query = '';
      state.appLimit = 80;
      state.appsHtml = '';
      drawApps();
      $('search').focus();
    });
    $('appList').addEventListener('click', (e) => {
      if (e.target.closest('[data-retry-apps]')) {
        state.appsLoaded = false;
        state.appsError = false;
        state.appsHtml = '';
        drawApps();
        loadApps();
        return;
      }
      const row = e.target.closest('.app');
      const btn = e.target.closest('button[data-act="open"]');
      if (!row || !btn) return;
      openSheet(row.dataset.pkg);
    });
    $('appList').addEventListener('error', (e) => { if (e.target.tagName === 'IMG') e.target.remove(); }, true);
    $('sheetScrim').addEventListener('click', () => closeSheet(false));
    $('sheetRoot').addEventListener('click', (e) => {
      const btn = e.target.closest('button[data-act]');
      if (!btn || btn.disabled) return;
      const pkg = state.sheetPkg;
      if (!pkg) return;
      const app = state.apps.find((a) => a.pkg === pkg);
      const act = btn.dataset.act;
      if (act === 'close') { closeSheet(false); return; }
      if (act === 'launch') { launchApp(pkg, app ? appDisplayName(app) : pkg); return; }
      if (act === 'spoof') { saveSpoof(pkg, state.spoof[pkg] ? '' : spoofDevices[0][3]); return; }
      if (act === 'boxloot') { saveBoxloot(!state.boxloot); return; }
      if (act === 'spoofList') {
        const panel = $('sheetContent').querySelector('.spoofPanel');
        const opening = !state.spoofOpen;
        state.spoofQuery = '';
        if (!opening && panel && !reduceMotion && panel.animate) {
          state.spoofOpen = false;
          btn.setAttribute('aria-expanded', 'false');
          if (panel.getAnimations) panel.getAnimations().forEach((a) => a.cancel());
          const h = panel.getBoundingClientRect().height;
          const anim = panel.animate([{ height: h + 'px', opacity: 1 }, { height: '0px', opacity: 0 }], { duration: 220, easing: emphasized, fill: 'both' });
          anim.onfinish = () => { anim.cancel(); if (!state.spoofOpen) drawSheet(); };
          return;
        }
        state.spoofOpen = opening;
        drawSheet();
        if (opening) {
          const next = $('sheetContent').querySelector('.spoofPanel');
          if (next && !reduceMotion && next.animate) {
            const h = next.scrollHeight;
            const anim = next.animate([{ height: '0px', opacity: 0 }, { height: h + 'px', opacity: 1 }], { duration: 280, easing: emphasized, fill: 'both' });
            anim.onfinish = () => { anim.cancel(); next.style.height = ''; };
          }
        }
        return;
      }
      if (act === 'spoofPick') {
        state.spoofOpen = false;
        state.spoofQuery = '';
        state.spoof[pkg] = btn.dataset.model;
        drawSheet();
        saveSpoof(pkg, btn.dataset.model);
        return;
      }
      const cur = sheetDefaults(state.cfg[pkg]);
      if (act === 'thermalCancel') { state.sheetConfirmThermal = false; state.toggleFlash = null; drawSheet(); return; }
      if (act === 'thermalConfirm') {
        cur.thermal = true;
        state.sheetConfirmThermal = false;
        state.toggleFlash = { pkg: pkg, act: 'thermal' };
        state.cfg[pkg] = cur;
        drawSheet();
        saveGame(pkg, cur);
        return;
      }
      if (act === 'tweaks') cur.tweaks = !cur.tweaks;
      else if (act === 'dnd') cur.dnd = !cur.dnd;
      else if (act === 'thermal') {
        if (cur.thermal) cur.thermal = false;
        else { state.sheetConfirmThermal = true; drawSheet(); return; }
      } else if (act === 'downscale') {
        if (cur.downscale) cur.downscale = 0;
        else cur.downscale = dsLimits(dsInfo()).max;
      } else if (act === 'profile') {
        if (!cur.tweaks) {
          clearTimeout(warnTimer);
          warnTimer = setTimeout(() => { warnTimer = 0; drawSheet(); }, 2000);
          drawSheet();
          return;
        }
        const p = btn.dataset.profile;
        if (profiles.indexOf(p) < 0) return;
        const seg = btn.closest('.seg');
        if (seg) setSegIndex(seg, btn, 'aria-checked');
        if (cur.profile === p) return;
        cur.profile = p;
      } else if (act === 'refresh') {
        const rates = ((rfInfo() || {}).rates || []);
        const v = Number(btn.dataset.value);
        if (v !== 0 && rates.indexOf(v) < 0) return;
        if ((cur.refresh || 0) === v) return;
        cur.refresh = v;
      } else {
        return;
      }
      state.cfg[pkg] = cur;
      if (act === 'tweaks' || act === 'dnd' || act === 'thermal' || act === 'downscale') {
        state.toggleFlash = { pkg: pkg, act: act };
        const oldRow = $('sheetContent').querySelector('[data-act="' + act + '"]');
        if (oldRow) {
          oldRow.classList.remove('toggled');
          void oldRow.offsetWidth;
        }
      }
      drawSheet();
      saveGame(pkg, cur);
    });
    $('sheetContent').addEventListener('input', (e) => {
      if (e.target.classList.contains('dsRange')) { updateRangeUi(e.target); return; }
      if (!e.target.classList.contains('spoofSearchInput')) return;
      const panel = e.target.closest('.spoofPanel');
      if (!panel) return;
      state.spoofQuery = e.target.value;
      const q = state.spoofQuery.trim().toLowerCase();
      const buttons = panel.querySelectorAll('.spoofList button');
      let shown = 0;
      for (let i = 0; i < buttons.length; i++) {
        const hit = !q || buttons[i].dataset.search.indexOf(q) >= 0;
        buttons[i].hidden = !hit;
        if (hit) shown++;
      }
      const empty = panel.querySelector('.spoofEmpty');
      if (empty) empty.hidden = shown > 0;
      const list = panel.querySelector('.spoofList');
      if (list) list.scrollTop = 0;
    });
    $('sheetContent').addEventListener('change', (e) => {
      if (!e.target.classList.contains('dsRange')) return;
      const pkg = state.sheetPkg;
      if (!pkg) return;
      const cur = sheetDefaults(state.cfg[pkg]);
      const v = snapScale(e.target.value, Number(e.target.min), Number(e.target.max));
      updateRangeUi(e.target);
      if (cur.downscale === v) return;
      cur.downscale = v;
      state.cfg[pkg] = cur;
      saveGame(pkg, cur);
    });
    $('sheetContent').addEventListener('error', (e) => { if (e.target.tagName === 'IMG') e.target.remove(); }, true);
    pressEffects();
    sheetDrag();
    sliderTouch();
    document.addEventListener('keydown', trapFocus);
    window.addEventListener('popstate', () => { if (state.sheetPkg) closeSheet(true); });
    window.addEventListener('scroll', () => {
      if (state.tab !== 'games' || !state.appsLoaded || state.sheetPkg || state.appLimit >= state.appsVisibleCount) return;
      if (window.scrollY + window.innerHeight >= document.documentElement.scrollHeight - 700) loadMoreApps();
    }, { passive: true });
    if (!hostAvailable()) { state.homeLoaded = true; state.statusLoaded = true; }
    drawHome();
    sampleFps();
    Promise.all([
      hostAvailable() ? refreshStatus() : Promise.resolve(),
      loadInfo('device'),
      loadInfo('live'),
      loadModuleVersion()
    ]).then(() => {
      state.homeLoaded = true;
      drawHome();
    });
    setInterval(() => {
      if (document.hidden) return;
      state.tick++;
      if (state.tab === 'home') {
        sampleFps();
        refreshStatus();
        if (state.tick % 5 === 0) loadInfo('live');
      } else if (state.tab === 'games' && state.tick % 2 === 0) refreshStatus();
      else if (state.tab === 'debug' && state.tick % 2 === 0) {
        loadLogs(false);
        refreshStatus();
      }
    }, 2000);
  }

  if (document.readyState === 'loading') document.addEventListener('DOMContentLoaded', boot);
  else boot();
})();
