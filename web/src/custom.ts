// SPDX-License-Identifier: GPL-3.0-or-later
// Customisation UI (settings cards + pickers): accent, background (colour / pattern with scale / own picture: picked
// on the console's disks or uploaded from a phone; fit, dim, blur), header text colour, tile opacity, groups, icon
// picker with uploads. D-pad friendly: steppers and own sliders (Left/Right change the value) instead of range
// inputs, own file buttons, every control is a real button with data-nav (Cross only clicks).
import { api } from './api';
import { app, errText, isConsole, toast } from './app';
import { closeModal, confirmDialog, openModal, segmented } from './dialog';
import { h, icon } from './h';
import { GLYPH_NAMES, glyphSvg } from './icons';
import { getLang, pickName, t } from './i18n';
import { saveLayout } from './order';
import { pickConsole } from './picker';
import { ACCENTS, BG_COLORS, HEADER_COLORS, applyAppearance, autoHeaderColor, bgStyle, clampScale, contrast, effectiveBg, parseHex, resolveTheme } from './theme';
import { Group, Settings } from './types';

type Bg = Settings['background'];

export function save(part: Partial<Settings>): void {
  api.putSettings(part).then(function () { toast(t('settings.saved')); app.refresh(); }, function (e) { toast(errText(e), 'error'); });
}

/** − value + ; D-pad: focus a button, press Cross */
export function stepper(id: string, value: number, min: number, max: number, step: number, fmt: (v: number) => string, onChange: (v: number) => void): HTMLElement {
  let v = value;
  const out = h('span.step-val', { text: fmt(v) });
  function set(nv: number) {
    nv = Math.max(min, Math.min(max, Math.round(nv / step) * step));
    if (nv === v) return;
    v = nv; out.textContent = fmt(v); onChange(v);
  }
  return h('span.stepper#' + id, null,
    h('button.btn.small.step', { type: 'button', 'data-nav': '', 'aria-label': '−', text: '−', onClick: function () { set(v - step); } }), out,
    h('button.btn.small.step', { type: 'button', 'data-nav': '', 'aria-label': '+', text: '+', onClick: function () { set(v + step); } }));
}

/** slider for the D-pad: the focused track takes Left/Right (own keydown before the document-level navigation),
 *  − / + buttons for Cross clicks; onLive on every step, onChange debounced (one PUT per pause) */
export function slider(id: string, value: number, min: number, max: number, step: number, fmt: (v: number) => string,
  onLive: (v: number) => void, onChange: (v: number) => void): HTMLElement {
  let v = value, timer: any = 0;
  const fill = h('span.slider-fill'), out = h('span.slider-val', { text: fmt(v) });
  const track = h('button.slider-track', { type: 'button', 'data-nav': '', role: 'slider', 'aria-valuemin': String(min), 'aria-valuemax': String(max),
    'aria-valuenow': String(v), 'aria-label': fmt(v) }, h('span.slider-bar', null, fill), out);
  function paint() {
    fill.style.width = Math.round((v - min) / (max - min) * 100) + '%';
    out.textContent = fmt(v); track.setAttribute('aria-valuenow', String(v)); track.setAttribute('aria-label', fmt(v));
  }
  function set(nv: number) {
    nv = Math.max(min, Math.min(max, Math.round(nv / step) * step));
    if (nv === v) return;
    v = nv; paint(); onLive(v);
    clearTimeout(timer); timer = setTimeout(function () { onChange(v); }, 400);
  }
  track.addEventListener('keydown', function (e: KeyboardEvent) {
    const k = e.key, c = e.keyCode;
    const d = k === 'ArrowLeft' || k === 'Left' || c === 37 ? -1 : k === 'ArrowRight' || k === 'Right' || c === 39 ? 1 : 0;
    if (!d) return;
    e.preventDefault(); e.stopPropagation();
    set(v + d * step);
  });
  paint();
  return h('span.slider#' + id, null,
    h('button.btn.small.step', { type: 'button', 'data-nav': '', 'aria-label': '−', text: '−', onClick: function () { set(v - step); } }), track,
    h('button.btn.small.step', { type: 'button', 'data-nav': '', 'aria-label': '+', text: '+', onClick: function () { set(v + step); } }));
}

/** own file button (the console's native file input is hard to reach with the D-pad) */
export function fileButton(label: string, accept: string, maxBytes: number, onFile: (f: File) => void): HTMLElement {
  const input = h('input', { type: 'file', accept: accept, class: 'visually-hidden', tabindex: '-1' }) as HTMLInputElement;
  input.addEventListener('change', function () {
    const f = input.files && input.files[0];
    input.value = '';
    if (!f) return;
    if (f.size > maxBytes) { toast(t('upload.too_large', { kb: Math.round(maxBytes / 1024) }), 'error'); return; }
    onFile(f);
  });
  return h('span.file-btn', null, input,
    h('button.btn', { type: 'button', 'data-nav': '', onClick: function () { input.click(); } }, icon('folder'), h('span', { text: label })));
}

function swatch(color: string, current: string, label: string, onPick: () => void): HTMLElement {
  return h('button.swatch', { type: 'button', 'data-nav': '', 'aria-label': label, title: label, 'aria-checked': String(color.toLowerCase() === current.toLowerCase()),
    role: 'radio', style: color ? 'background:' + color : '', onClick: onPick });
}

export function accentRow(st: Settings): HTMLElement {
  const hex = h('input', { type: 'text', 'data-nav': '', maxlength: '7', value: st.accent, id: 'set-accent', class: 'hex', 'aria-label': 'hex' }) as HTMLInputElement;
  hex.addEventListener('change', function () { if (/^#[0-9a-fA-F]{6}$/.test(hex.value)) save({ accent: hex.value }); else toast(t('custom.bad_hex'), 'error'); });
  return h('div.swatches', { role: 'radiogroup' }, ACCENTS.map(function (c) { return swatch(c, st.accent, c, function () { save({ accent: c }); }); }), hex);
}

function bgThumb(bg: Bg, cur: Bg, label: string, extra?: HTMLElement | null): HTMLElement {
  const on = bg.kind === cur.kind && bg.value === cur.value;
  const b = h('button.bg-thumb', { type: 'button', 'data-nav': '', role: 'radio', 'aria-checked': String(on), 'aria-label': label, title: label,
    'data-bg-kind': bg.kind, 'data-bg-value': bg.value,
    onClick: function () { save({ background: { kind: bg.kind, value: bg.value } as Bg }); } },
    h('span.bg-prev', { style: bgStyle(bg, bg.kind === 'pattern' ? patternOf(bg.value) : null) || 'background:var(--bg)', 'data-kind': bg.kind }));
  return extra ? h('span.bg-cell', null, b, extra) : b;
}

function patternOf(name: string) {
  const m = app.state!.media;
  return m ? m.patterns.filter(function (p) { return p.name === name; })[0] || null : null;
}

export function backgroundCard(): HTMLElement {
  const s = app.state!, st = s.settings, cur = st.background, m = s.media;
  const tab = (app as any).bgTab || (cur.kind === 'upload' ? 'mine' : cur.kind === 'pattern' ? 'pattern' : 'color');
  const tabs = segmented('bgtab', [{ value: 'color', label: t('bg.color') }, { value: 'pattern', label: t('bg.pattern') },
    { value: 'mine', label: t('bg.mine') }], tab, function (v) { (app as any).bgTab = v; app.render(); });
  const scale = clampScale(cur.scale);
  let grid: HTMLElement;
  if (tab === 'color') {
    grid = h('div.bg-grid', { role: 'radiogroup' }, BG_COLORS.map(function (c) {
      return bgThumb({ kind: 'color', value: c, fit: 'cover', dim: 0 }, cur, c || t('bg.theme_default'));
    }));
  } else if (tab === 'pattern') {
    grid = h('div.bg-grid', { role: 'radiogroup' }, (m ? m.patterns : []).map(function (p) {
      return bgThumb({ kind: 'pattern', value: p.name, fit: 'tile', dim: 0, scale: scale }, cur, p.name);
    }));
  } else {
    const ups = m ? m.backgrounds : [];
    const lim = m ? m.limits.background_bytes : 4194304;
    grid = h('div.bg-grid', { role: 'radiogroup' }, ups.map(function (p) {
      const del = h('button.btn.small.bg-del', { type: 'button', 'data-nav': '', 'aria-label': t('bg.delete'), title: t('bg.delete'),
        onClick: function () {
          confirmDialog(t('bg.delete_q'), t('bg.delete'), function () {
            api.deleteBackground(p.name).then(function () { toast(t('bg.deleted')); app.refresh(); }, function (e) { toast(errText(e), 'error'); });
          });
        } }, icon('trash'));
      return bgThumb({ kind: 'upload', value: p.name, fit: cur.fit, dim: 0 }, cur, p.name, del);
    }), ups.length ? null : h('p.hint', { text: t('bg.none_uploaded') }));
    const picked = function (name: string) { toast(t('picker.imported')); save({ background: { kind: 'upload', value: name } as Bg }); };
    grid = h('div', null, grid, h('div.row-btns.bg-src', null,
      h('button.btn.primary', { type: 'button', 'data-nav': '', id: 'bg-pick-console', onClick: function () { pickConsole({ kind: 'picture', maxBytes: lim, onPick: function (path) { return api.importBackground(path).then(function (r) { closeModal(); picked(r.data.name); }); } }); } },
        icon('folder'), h('span', { text: t('bg.pick_console') })),
      // the console's native file input does not work (probe: file_dialog=false): server picker only there
      isConsole ? null : fileButton(t('bg.upload'), 'image/jpeg,image/png', lim, function (f) {
        toast(t('upload.uploading'));
        api.uploadBackground(f).then(function (r) { save({ background: { kind: 'upload', value: r.data.name } as Bg }); },
          function (e) { toast(errText(e), 'error'); });
      })), h('p.hint', { text: t('bg.upload_hint') }));
  }
  const img = cur.kind === 'upload';
  const row = function (label: string, ctl: HTMLElement) { return h('div.set-row', null, h('span.set-label', { text: label }), ctl); };
  return h('section.card#card-bg', null, h('h2', { text: t('bg.title') }), tabs, grid,
    cur.kind === 'pattern' ? row(t('bg.scale'), slider('sl-scale', scale, 50, 300, 10, function (v) { return v + '%'; },
      function (v) { const ns = JSON.parse(JSON.stringify(st)); ns.background.scale = v; applyAppearance(ns, m ? m.patterns : null); },
      function (v) { save({ background: { scale: v } as Bg }); })) : null,
    img ? row(t('bg.fit'), segmented('fit', [{ value: 'cover', label: t('bg.cover') }, { value: 'contain', label: t('bg.contain') }, { value: 'tile', label: t('bg.tile') }],
      cur.fit, function (v) { save({ background: { fit: v } as Bg }); })) : null,
    img ? row(t('bg.dim'), stepper('st-dim', Math.round(cur.dim * 100), 0, 90, 10, function (v) { return v + '%'; }, function (v) { save({ background: { dim: v / 100 } as Bg }); })) : null,
    img ? row(t('bg.blur'), stepper('st-blur', cur.blur || 0, 0, 20, 2, function (v) { return v + ' px'; }, function (v) { save({ background: { blur: v } as Bg }); })) : null,
    row(t('custom.tile_alpha'), stepper('st-alpha', typeof st.tile_alpha === 'number' ? st.tile_alpha : 92, 40, 100, 10, function (v) { return v + '%'; },
      function (v) { save({ tile_alpha: v }); })));
}

/** header text colour: Auto (WCAG contrast against the background) / preset swatches / own #rrggbb */
export function headerCard(): HTMLElement {
  const st = app.state!.settings, cur = st.header_color || 'auto';
  const theme = resolveTheme(st.theme), eb = effectiveBg(st, theme);
  const autoC = eb ? autoHeaderColor(eb) : '';
  const live = function (c: string) {
    const ns = JSON.parse(JSON.stringify(st)); ns.header_color = c;
    applyAppearance(ns, app.state!.media ? app.state!.media.patterns : null);
  };
  const pick = function (c: string) { live(c); save({ header_color: c }); };
  const hex = h('input', { type: 'text', 'data-nav': '', maxlength: '7', value: cur === 'auto' ? '' : cur, placeholder: '#rrggbb', id: 'set-head-hex', class: 'hex', 'aria-label': 'hex' }) as HTMLInputElement;
  hex.addEventListener('change', function () { if (/^#[0-9a-fA-F]{6}$/.test(hex.value)) pick(hex.value); else toast(t('custom.bad_hex'), 'error'); });
  const shown = cur === 'auto' ? autoC : cur;
  const ratio = eb && parseHex(shown) ? contrast(parseHex(shown)!, eb) : 0;
  const auto = h('button.btn.small.head-auto', { type: 'button', 'data-nav': '', role: 'radio', 'aria-checked': String(cur === 'auto'), id: 'head-auto',
    onClick: function () { pick('auto'); } }, h('span', { text: t('head.auto') }));
  return h('section.card#card-head', null, h('h2', { text: t('head.title') }),
    h('div.swatches', { role: 'radiogroup' }, auto,
      HEADER_COLORS.map(function (c) { return swatch(c, cur, c, function () { pick(c); }); }), hex),
    h('p.hint#head-contrast', { 'data-low': ratio && ratio < 4.5 ? '1' : null,
      text: ratio ? t('head.contrast', { r: (Math.round(ratio * 10) / 10).toFixed(1) }) + (ratio < 4.5 ? ' · ' + t('head.low') : '') : t('head.hint') }));
}

/* ---- groups ---- */
function groupsCopy(): Group[] { return (app.state!.groups || []).map(function (g) { return { id: g.id, name: g.name, order: g.order, collapsed: g.collapsed }; }); }

export function groupName(g: Group): string { return pickName(g.name, g.id); }

export function editGroup(g: Group | null): void {
  const input = h('input', { type: 'text', 'data-nav': '', maxlength: '40', value: g ? groupName(g) : '', placeholder: t('group.name_ph') }) as HTMLInputElement;
  function ok() {
    const v = input.value.trim();
    if (!v) { toast(t('group.err_name'), 'error'); return; }
    const gs = groupsCopy();
    const lang = getLang();
    if (g) gs.forEach(function (x) { if (x.id === g.id) { const n: any = {}; for (const k in x.name) n[k] = x.name[k]; n[lang] = v; x.name = n; } });
    else {
      let k = 1; while (gs.some(function (x) { return x.id === 'g' + k; })) k++;
      const n: any = {}; n[lang] = v;
      gs.push({ id: 'g' + k, name: n, order: gs.length, collapsed: false });
    }
    closeModal();
    saveLayout(null, gs).then(function () { toast(t('settings.saved')); }, function () { /* shown */ });
  }
  openModal(g ? t('group.rename') : t('group.add'), h('label.field', null, h('span.field-label', { text: t('group.name') }), input), [
    h('button.btn.ghost', { type: 'button', 'data-nav': '', text: t('common.cancel'), onClick: function () { closeModal(); } }),
    h('button.btn.primary', { type: 'button', 'data-nav': '', text: t('common.save'), onClick: ok })]);
}

export function groupsCard(): HTMLElement {
  const gs = groupsCopy().sort(function (a, b) { return a.order - b.order; });
  return h('section.card#card-groups', null, h('h2', { text: t('group.title') }),
    gs.length ? null : h('p.hint', { text: t('group.none') }),
    gs.map(function (g, i) {
      return h('div.set-row.group-row', null, h('span.set-label', { text: groupName(g) }),
        h('span.row-btns', null,
          h('button.btn.small', { type: 'button', 'data-nav': '', title: t('group.up'), 'aria-label': t('group.up'), disabled: i ? null : 'disabled', text: '↑',
            onClick: function () { const a = gs[i - 1]; gs[i - 1] = gs[i]; gs[i] = a; gs.forEach(function (x, k) { x.order = k; }); saveLayout(null, gs).catch(function () { /* shown */ }); } }),
          h('button.btn.small', { type: 'button', 'data-nav': '', title: t('group.rename'), 'aria-label': t('group.rename'), onClick: function () { editGroup(g); } }, icon('edit')),
          h('button.btn.small', { type: 'button', 'data-nav': '', title: t('group.delete'), 'aria-label': t('group.delete'),
            onClick: function () {
              confirmDialog(t('group.delete_q', { name: groupName(g) }), t('group.delete'), function () {
                saveLayout(null, gs.filter(function (x) { return x.id !== g.id; })).catch(function () { /* shown */ });
              });
            } }, icon('trash'))));
    }),
    h('button.btn', { type: 'button', 'data-nav': '', id: 'group-add', onClick: function () { editGroup(null); } }, icon('plus'), h('span', { text: t('group.add') })));
}

/** tile -> group chooser */
export function chooseGroup(tileId: string): void {
  const gs = groupsCopy().sort(function (a, b) { return a.order - b.order; });
  const pick = function (gid: string | null) {
    closeModal();
    api.patchTile(tileId, { groupId: gid }).then(function () { app.refresh(); }, function (e) { toast(errText(e), 'error'); });
  };
  openModal(t('group.choose'), h('div.menu', null,
    h('button.btn.menu-item', { type: 'button', 'data-nav': '', text: t('group.ungrouped'), onClick: function () { pick(null); } }),
    gs.map(function (g) { return h('button.btn.menu-item', { type: 'button', 'data-nav': '', text: groupName(g), onClick: function () { pick(g.id); } }); }),
    h('button.btn.menu-item', { type: 'button', 'data-nav': '', onClick: function () { closeModal(); editGroup(null); } }, icon('plus'), h('span', { text: t('group.add') }))),
    [h('button.btn.ghost', { type: 'button', 'data-nav': '', text: t('common.close'), onClick: function () { closeModal(); } })]);
}

/* ---- icon picker ---- */
export function iconPicker(current: string | null, onPick: (v: string | null) => void, hasPm?: boolean): void {
  const m = app.state!.media;
  const cell = function (val: string | null, inner: HTMLElement | string, label: string) {
    const b = h('button.icon-cell', { type: 'button', 'data-nav': '', role: 'radio', 'aria-checked': String(val === current), 'aria-label': label, title: label,
      onClick: function () { closeModal(); onPick(val); } });
    if (typeof inner === 'string') b.innerHTML = inner; else b.appendChild(inner);
    return b;
  };
  const body = h('div', null,
    h('div.icon-grid', { role: 'radiogroup' },
      cell(null, h('span.icon-auto', { text: 'A' }), t('icon.auto')),
      hasPm ? cell('pm', h('span.icon-auto', { text: 'PM' }), t('icon.pm')) : null,
      GLYPH_NAMES.map(function (g) { return cell('glyph:' + g, glyphSvg(g), g); }),
      (m ? m.icons : []).map(function (ic) { return cell('upload:' + ic.name, h('img', { src: ic.url, alt: '' }), ic.name); })),
    h('div.row-btns.icon-src', null,
      h('button.btn', { type: 'button', 'data-nav': '', id: 'icon-pick-console', onClick: function () {
        pickConsole({ kind: 'picture', maxBytes: m ? m.limits.icon_bytes : 262144, onPick: function (path) {
          return api.importIcon(path).then(function (res) { closeModal(); onPick(res.data.icon); toast(t('icon.uploaded')); app.refresh(); });
        } });
      } }, icon('folder'), h('span', { text: t('bg.pick_console') })),
      isConsole ? null : fileButton(t('icon.upload'), 'image/png,image/svg+xml', m ? m.limits.icon_bytes : 262144, function (f) {
        api.uploadIcon(f).then(function (r) { closeModal(); onPick(r.data.icon); toast(t('icon.uploaded')); app.refresh(); }, function (e) { toast(errText(e), 'error'); });
      })),
    h('p.hint', { text: t('icon.upload_hint') }));
  openModal(t('icon.title'), body, [h('button.btn.ghost', { type: 'button', 'data-nav': '', text: t('common.close'), onClick: function () { closeModal(); } })]);
}
