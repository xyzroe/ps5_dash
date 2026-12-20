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
  ['H6', 'Сетевые интерфейсы'], ['H7', 'Датчики/USB/BT из sysctl']];
var EXP = [['X1', 'ЭКСП: sce вентилятор/мощность/частоты (сигнатуры сообщества)'], ['X2', 'ЭКСП: NVMe SMART (ioctl get log page)']];
var DATA = {};
function row(s, exp) {
  return '<div class="row"><span class="st WAIT" id="hst-' + s[0] + '">—</span><b>' + s[0] + '</b> ' + esc(s[1]) +
    ' <span class="small muted" id="hms-' + s[0] + '"></span> <button data-hw="' + s[0] + '"' + (exp ? ' data-exp="1"' : '') +
    '>Запустить</button><pre id="hout-' + s[0] + '" style="display:none"></pre></div>';
}
var h = '<div class="card"><h2>Железо и нагрузка (H1–H7)</h2>' +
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
  (function next() { if (i < STEPS.length) run(STEPS[i++][0], 0, next); else $('hw-info').textContent = 'Готово: безопасные шаги H1–H7 выполнены'; })();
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
})();
