/* SPDX-License-Identifier: GPL-3.0-or-later */
/* ps5-dash probe: hardware diagnostics (H1..H7 safe, X1..X2 experimental). Plain ES5 + XHR like index.html.
   D-pad: the page scrolls, Cross = click, Circle (Escape) disarms an armed experimental button. */
(function () {
'use strict';
var root = document.getElementById('hw');
if (!root) { root = document.createElement('div'); root.id = 'hw'; document.body.appendChild(root); }
function $(id) { return document.getElementById(id); }
function esc(s) { return String(s).replace(/[&<>"]/g, function (c) { return { '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' }[c]; }); }
function xhr(method, url, cb) {
  var x = new XMLHttpRequest();
  x.open(method, url, true);
  x.timeout = 120000;
  if (method !== 'GET') x.setRequestHeader('X-PS5Dash-Request', '1');
  x.onload = function () { var d = null; try { d = JSON.parse(x.responseText); } catch (e) {} cb(x.status, d); };
  x.onerror = x.ontimeout = function () { cb(0, null); };
  x.send(null);
}
var STEPS = [['H1', 'sce: температуры, частота, модель'], ['H2', 'sysctl: полный дамп (до 90 с)'],
  ['H3', 'ЦП: загрузка по ядрам, процессы'], ['H4', 'Память (ОЗУ, direct/flexible)'], ['H5', 'Диски и точки монтирования'],
  ['H6', 'Сетевые интерфейсы'], ['H7', 'Датчики/USB/BT из sysctl'],
  ['H8', 'Температуры: CPU + SoC-сенсоры 0..15'], ['H9', 'Вентилятор (duty → %)'], ['H10', 'Мощность по 8 рельсам (Вт/В/А)'],
  ['H11', 'Частоты: GPU (домен 20), память, ядра CPU'], ['H12', 'Нагрузка ЦП по idle-потокам (16 линий)'],
  ['H13', 'Система: версия ПО, ядро, аптайм'], ['H14', 'Память: direct/flexible, swap, wired'],
  ['H15', 'ICC: питание USB/BD, наработка, циклы вкл.'], ['H16', 'Процессы, игра (title id), хранилище']];
var EXP = [['X1', 'ЭКСП: sce вентилятор/мощность/частоты (сигнатуры сообщества)'], ['X2', 'ЭКСП: NVMe SMART (ioctl get log page)'],
  ['X3', 'ЭКСП: FPS игры (/dev/dce, только при игре на переднем плане)'], ['X4', 'ЭКСП: page tables CPU/GPU'],
  ['X5', 'ЭКСП: доп. геттеры (термо-алерт, причина включения, режимы, I/O)']];
var DATA = {};
function row(s, exp) {
  return '<div class="row"><span class="st WAIT" id="hst-' + s[0] + '">—</span><b>' + s[0] + '</b> ' + esc(s[1]) +
    ' <span class="small muted" id="hms-' + s[0] + '"></span> <button data-hw="' + s[0] + '"' + (exp ? ' data-exp="1"' : '') +
    '>Запустить</button><pre id="hout-' + s[0] + '" style="display:none"></pre></div>';
}
var h = '<div class="card"><h2>Железо и нагрузка (H1–H16)</h2>' +
  '<button class="primary" id="hw-all">Собрать всё железо</button> <a class="btn" href="/probe/hw/sysctl.txt">Скачать sysctl.txt</a> ' +
  '<a class="btn" href="/probe/hw/api/state?download=1">Скачать probe-hw.json</a> <button id="hw-unskip">Очистить список пропусков</button>' +
  '<div class="small muted" id="hw-info"></div><div id="hw-pic"></div>';
for (var i = 0; i < STEPS.length; i++) h += row(STEPS[i], 0);
h += '</div><div class="card"><h2>Экспериментальные шаги</h2><p class="small" style="color:#ffd24a">Внимание: вызовы с неофициальными ' +
  'сигнатурами и ioctl к NVMe. Могут уронить payload (тогда перезапустите ELF — упавший вызов будет пропущен автоматически). ' +
  'Первое нажатие — предупреждение, второе — запуск, ○ — отмена.</p>';
for (i = 0; i < EXP.length; i++) h += row(EXP[i], 1);
root.innerHTML = h + '</div>';

function bar(label, pct, text) {
  pct = Math.max(0, Math.min(100, pct || 0));
  var col = pct > 85 ? '#b03a3a' : pct > 60 ? '#c98a14' : '#2e8b57';
  return '<div class="row small"><span style="display:inline-block;width:150px">' + esc(label) + '</span>' +
    '<span style="display:inline-block;width:300px;height:18px;background:#0c0f15;border-radius:6px;vertical-align:middle">' +
    '<span style="display:block;height:18px;border-radius:6px;width:' + pct + '%;background:' + col + '"></span></span> ' + esc(text || (pct + '%')) + '</div>';
}
function picture() {
  var o = '', d;
  try {
    var t = [];
    if ((d = DATA.H1)) {
      if (d.sceKernelGetCpuTemperature && d.sceKernelGetCpuTemperature.celsius !== undefined) t.push('CPU ' + d.sceKernelGetCpuTemperature.celsius + ' °C');
      if (d.sceKernelGetSocSensorTemperature && d.sceKernelGetSocSensorTemperature.celsius !== undefined) t.push('SoC ' + d.sceKernelGetSocSensorTemperature.celsius + ' °C');
      if (d.sceKernelGetCpuFrequency) t.push('CPU ' + Math.round(d.sceKernelGetCpuFrequency.hz / 1e6) + ' МГц');
      if (d.sceKernelGetHwModelName && d.sceKernelGetHwModelName.model) t.push(d.sceKernelGetHwModelName.model);
    }
    if ((d = DATA.X1)) {
      for (var k in d) if (/SocSensorTemperature\(/.test(k) && d[k].celsius !== undefined) t.push(k.replace(/.*\(/, 'датчик ').replace(')', '') + ': ' + d[k].celsius + ' °C');
      if (d.sceKernelGetCurrentFanDuty && !d.sceKernelGetCurrentFanDuty.rc) t.push('Вентилятор duty ' + d.sceKernelGetCurrentFanDuty.duty);
    }
    if ((d = DATA.X2) && d.nvme) for (k in d.nvme) if (d.nvme[k].temperature_c !== undefined)
      t.push(k + ' ' + d.nvme[k].temperature_c + ' °C, износ ' + d.nvme[k].percentage_used + '%, ' + d.nvme[k].power_on_hours + ' ч');
    if (t.length) o += '<div class="row"><b>' + esc(t.join(' · ')) + '</b></div>';
    if ((d = DATA.H3)) {
      if (d.cores_pct && d.cores_pct.length) for (i = 0; i < d.cores_pct.length; i++) o += bar('Ядро ' + i, d.cores_pct[i]);
      if (d.loadavg) o += '<div class="row small">loadavg ' + d.loadavg.join(' ') + (d.uptime_s ? ', аптайм ' + Math.round(d.uptime_s / 3600) + ' ч' : '') + '</div>';
      if (d.top && d.top.map) o += '<div class="row small muted">Топ: ' + esc(d.top.slice(0, 8).map(function (p) { return p.name + ' ' + p.cpu_pct + '% ' + Math.round(p.rss_kb / 1024) + 'M'; }).join(', ')) + '</div>';
    }
    if ((d = DATA.H4) && d.mib && d.mib.total) o += bar('ОЗУ', Math.round(100 * (d.mib.total - (d.mib.free || 0)) / d.mib.total), 'занято ' + (d.mib.total - (d.mib.free || 0)) + ' из ' + d.mib.total + ' МиБ');
    if ((d = DATA.H5) && d.statvfs) for (i = 0; i < d.statvfs.length; i++) {
      var v = d.statvfs[i]; if (!v.total_mb) continue;
      o += bar(v.path, Math.round(100 * (v.total_mb - v.free_mb) / v.total_mb), 'своб. ' + (v.free_mb / 1024).toFixed(1) + ' из ' + (v.total_mb / 1024).toFixed(1) + ' ГиБ');
    }
    if ((d = DATA.H8)) {
      var tt = [];
      if (d.cpu && d.cpu.celsius !== undefined) tt.push('CPU ' + d.cpu.celsius);
      if (d.soc) for (i = 0; i < d.soc.length; i++) if (d.soc[i].celsius !== undefined) tt.push('s' + d.soc[i].sensor + ' ' + d.soc[i].celsius);
      if (tt.length) o += '<div class="row small">Температуры °C: ' + esc(tt.join(', ')) + '</div>';
    }
    if ((d = DATA.H9) && d.percent !== undefined) o += bar('Вентилятор', d.percent, d.percent + '% (duty ' + d.duty_raw + '/1024)');
    if ((d = DATA.H10) && d.rails) o += '<div class="row small">Мощность ' + d.total_w + ' Вт: ' + esc(d.rails.map(function (r) { return r.name + ' ' + r.w + ' Вт'; }).join(', ')) + '</div>';
    if ((d = DATA.H11) && d.soc && d.soc.gpu_mhz) o += '<div class="row small">GPU ' + d.soc.gpu_mhz + ' МГц</div>';
    if ((d = DATA.H12) && d.lanes_pct) for (i = 0; i < d.lanes_pct.length; i++) if (d.lanes_pct[i] !== null) o += bar('Линия ' + i, d.lanes_pct[i]);
    if ((d = DATA.H16) && d.foreground_title) o += '<div class="row small">Игра: ' + esc(d.foreground_title) + '</div>';
    if ((d = DATA.X3) && d.fps !== undefined) o += '<div class="row small">FPS ' + d.fps + '</div>';
  } catch (e) { o += '<div class="small">ошибка сводки: ' + esc(e.message) + '</div>'; }
  $('hw-pic').innerHTML = o ? '<h2 style="margin-top:12px">Сводка</h2>' + o : '';
}

function show(id, r) {
  $('hst-' + id).className = 'st ' + r.status; $('hst-' + id).textContent = r.status;
  $('hms-' + id).textContent = r.ms >= 0 ? r.ms + ' мс' : '';
  var o = $('hout-' + id); o.style.display = r.data ? '' : 'none'; o.textContent = r.data ? JSON.stringify(r.data, null, 1) : '';
  if (r.data) DATA[id] = r.data;
  picture();
}
function run(id, exp, cb) {
  $('hst-' + id).className = 'st WAIT'; $('hst-' + id).textContent = '…';
  xhr('POST', '/probe/hw/api/run?id=' + id + (exp ? '&confirm=1' : ''), function (code, d) {
    show(id, d && d.status ? d : { status: 'ERROR', ms: -1, data: { http: code } });
    cb && cb();
  });
}
var armed = null;
function disarm() { if (armed) { armed.textContent = 'Запустить'; armed.style.background = ''; armed = null; } }
root.addEventListener('click', function (e) {
  var b = e.target;
  if (!b || !b.getAttribute) return;
  var id = b.getAttribute('data-hw');
  if (!id) return;
  if (b.getAttribute('data-exp')) {
    if (armed !== b) { disarm(); armed = b; b.textContent = 'Да, запустить (риск)'; b.style.background = '#b03a3a'; return; }
    disarm();
    run(id, 1);
  } else run(id, 0);
});
document.addEventListener('keydown', function (e) { if (e.key === 'Escape' || e.keyCode === 27) disarm(); });
$('hw-all').onclick = function () {
  var i = 0;
  (function next() { if (i < STEPS.length) run(STEPS[i++][0], 0, next); else $('hw-info').textContent = 'Готово: безопасные шаги H1–H16 выполнены'; })();
};
$('hw-unskip').onclick = function () { xhr('POST', '/probe/hw/api/unskip', function () { load(); }); };
function load() {
  xhr('GET', '/probe/hw/api/state', function (code, d) {
    if (!d || !d.steps) return;
    for (var k in d.steps) if (d.steps[k].status !== 'NOT_RUN') show(k, d.steps[k]);
    var info = [];
    if (d.crashed_last) info.push('Прошлый запуск упал на вызове «' + d.crashed_last + '» — он пропускается.');
    if (d.skip && d.skip.length) info.push('Пропуски: ' + d.skip.join(', '));
    $('hw-info').textContent = info.join(' ');
  });
}
load();

/* ---- live values: polling /probe/hw/api/live every 2 s while the card is on (old WebKit: XHR + canvas 2D only) ---- */
var live = document.createElement('div');
live.className = 'card';
live.innerHTML = '<h2>Живые значения</h2>' +
  '<button class="primary" id="lv-on">Включить (10 мин)</button> <button id="lv-off">Выключить</button> ' +
  '<label class="small"><input type="checkbox" id="lv-fps"> FPS (эксп., /dev/dce)</label> ' +
  'Записывать <select id="lv-min"><option>5</option><option selected>15</option><option>30</option><option>60</option><option>120</option></select> мин ' +
  '<button id="lv-rec">Записать</button> <a class="btn" href="/probe/hw/series.csv">CSV (окно)</a> ' +
  '<a class="btn" href="/probe/hw/series.csv?file=1">CSV (запись)</a>' +
  '<div class="small muted" id="lv-st">выключено</div><div id="lv-now" class="row"></div><div id="lv-sp"></div>';
root.appendChild(live);
var SER = [], SEQ = 0, TIMER = null, MAXN = 300;
var SP = [['cpu_c', 'CPU °C', 0, 100], ['soc0', 'SoC0 °C', 0, 100], ['fan', 'Вентилятор %', 0, 100],
  ['load', 'Нагрузка ЦП %', 0, 100], ['power_w', 'Мощность Вт', 0, 250], ['gpu_mhz', 'GPU МГц', 0, 2500], ['fps', 'FPS', 0, 120]];
function val(s, k) {
  if (k === 'soc0') return s.soc_c && s.soc_c[0] !== null ? s.soc_c[0] : null;
  if (k === 'fan' || k === 'load') return s[k] !== undefined ? Math.round(s[k] * 1000) / 10 : null;
  return s[k] !== undefined ? s[k] : null;
}
function spark() {
  var o = '';
  for (var i = 0; i < SP.length; i++) o += '<div class="row small"><span style="display:inline-block;width:130px">' + SP[i][1] +
    '</span><canvas id="sp-' + SP[i][0] + '" width="360" height="40" style="background:#0c0f15;border-radius:6px;vertical-align:middle"></canvas> <span id="spv-' + SP[i][0] + '"></span></div>';
  $('lv-sp').innerHTML = o;
}
spark();
function draw() {
  for (var i = 0; i < SP.length; i++) {
    var c = $('sp-' + SP[i][0]); if (!c || !c.getContext) continue;
    var g = c.getContext('2d'), w = c.width, hh = c.height, lo = SP[i][2], hi = SP[i][3], last = null, k;
    for (k = 0; k < SER.length; k++) { var v0 = val(SER[k], SP[i][0]); if (v0 !== null && v0 > hi) hi = v0; }
    g.clearRect(0, 0, w, hh); g.strokeStyle = '#4aa3ff'; g.lineWidth = 1.5; g.beginPath();
    var pen = false;
    for (k = 0; k < SER.length; k++) {
      var v = val(SER[k], SP[i][0]);
      if (v === null) { pen = false; continue; }
      var x = SER.length > 1 ? k * (w - 2) / (MAXN - 1) + 1 : 1, y = hh - 2 - (v - lo) * (hh - 4) / (hi - lo || 1);
      if (pen) g.lineTo(x, y); else g.moveTo(x, y);
      pen = true; last = v;
    }
    g.stroke();
    $('spv-' + SP[i][0]).textContent = last === null ? '—' : String(last);
  }
}
function now(s) {
  var t = [];
  if (s.cpu_c !== undefined) t.push('CPU ' + s.cpu_c + ' °C');
  if (s.soc_c) { var a = []; for (var i = 0; i < s.soc_c.length; i++) if (s.soc_c[i] !== null) a.push(s.soc_c[i]); if (a.length) t.push('SoC ' + a.join('/') + ' °C'); }
  if (s.fan !== undefined) t.push('вент. ' + (s.fan * 100).toFixed(0) + '%');
  if (s.power_w !== undefined) t.push(s.power_w.toFixed(1) + ' Вт');
  if (s.gpu_mhz) t.push('GPU ' + s.gpu_mhz + ' МГц');
  if (s.load !== undefined) t.push('ЦП ' + (s.load * 100).toFixed(0) + '%');
  if (s.fps !== undefined) t.push(s.fps + ' FPS');
  $('lv-now').innerHTML = '<b>' + esc(t.join(' · ') || 'нет данных') + '</b>';
}
function poll() {
  xhr('GET', '/probe/hw/api/live?since=' + SEQ, function (code, d) {
    if (d && d.samples) {
      for (var i = 0; i < d.samples.length; i++) SER.push(d.samples[i]);
      if (SER.length > MAXN) SER = SER.slice(SER.length - MAXN);
      SEQ = d.seq;
      if (d.samples.length) { now(d.samples[d.samples.length - 1]); draw(); }
      var st = d.status, m = [];
      if (st.live_left_s) m.push('живые: ещё ' + Math.ceil(st.live_left_s / 60) + ' мин');
      if (st.record_left_s) m.push('запись в series.csv: ещё ' + Math.ceil(st.record_left_s / 60) + ' мин');
      if (st.note) m.push(st.note);
      $('lv-st').textContent = m.join(' · ') || 'выключено';
      if (!st.live_left_s && !st.record_left_s && TIMER) { clearInterval(TIMER); TIMER = null; }
    }
  });
}
function ctl(q) { xhr('POST', '/probe/hw/api/live?' + q, function () { if (!TIMER) TIMER = setInterval(poll, 2000); poll(); }); }
$('lv-on').onclick = function () { ctl('on=1&min=10&fps=' + ($('lv-fps').checked ? 1 : 0)); };
$('lv-off').onclick = function () { ctl('on=0'); };
$('lv-rec').onclick = function () { ctl('record=' + $('lv-min').value + '&fps=' + ($('lv-fps').checked ? 1 : 0)); };
poll(); TIMER = setInterval(poll, 2000);
})();
