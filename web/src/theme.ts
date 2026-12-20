// SPDX-License-Identifier: GPL-3.0-or-later
// Appearance from settings: theme (dark/light/auto), accent, tile opacity and the background layer
// (#bg: colour, SVG pattern with a scale, or own picture; cover/contain/tile; dim overlay; blur via CSS filter on the
// layer itself -- backdrop-filter is not used, the console WebKit lacks it) and the header text colour (auto = the
// better WCAG contrast against the effective background, or a fixed colour).
import { MediaItem, Settings } from './types';

export const ACCENTS = ['#4f8cff', '#7c5cff', '#e5484d', '#ff8a3d', '#f5c400', '#2fbf71', '#14b8c4', '#ec4899'];
export const HEADER_COLORS = ['#ffffff', '#e9ecf2', '#151922', '#000000', '#f5c400', '#4f8cff', '#2fbf71', '#ec4899'];
export const BG_COLORS = ['', '#0b0d12', '#101826', '#1b1230', '#0f2a24', '#2a1414', '#e9edf3', '#f6efe4'];

/** CSS url of a background value, or '' for a plain colour */
export function bgUrl(bg: Settings['background']): string {
  const v = bg.value || '';
  if (bg.kind === 'pattern' && /^[a-z0-9-]+$/.test(v)) return '/bg/p/' + v + '.svg';
  if (bg.kind === 'upload' && /^b\d+\.(jpg|png)$/.test(v)) return '/bg/u/' + v;
  return '';
}

export function clampScale(v: unknown): number {
  const n = typeof v === 'number' && isFinite(v) ? Math.round(v / 10) * 10 : 100;
  return Math.max(50, Math.min(300, n));
}

/** inline style for the image layer (also used for previews in settings); size = intrinsic pattern size */
export function bgStyle(bg: Settings['background'], size?: { w?: number; h?: number } | null): string {
  const url = bgUrl(bg);
  if (!url) return bg.kind === 'color' && bg.value ? 'background-color:' + bg.value : '';
  if (bg.kind === 'pattern') {
    const k = clampScale(bg.scale) / 100;
    const sz = size && size.w && size.h ? Math.round(size.w * k) + 'px ' + Math.round(size.h * k) + 'px' : 'auto';
    return 'background-image:url(' + url + ');background-repeat:repeat;background-size:' + sz;
  }
  const fit = bg.fit === 'tile' ? 'background-repeat:repeat;background-size:auto' :
    'background-repeat:no-repeat;background-position:center;background-size:' + (bg.fit === 'contain' ? 'contain' : 'cover');
  return 'background-image:url(' + url + ');' + fit;
}

function layer(): { root: HTMLElement; img: HTMLElement; dim: HTMLElement } {
  let root = document.getElementById('bg');
  if (!root) {
    root = document.createElement('div');
    root.id = 'bg';
    root.setAttribute('aria-hidden', 'true');
    root.innerHTML = '<div class="bg-img"></div><div class="bg-dim"></div>';
    document.body.insertBefore(root, document.body.firstChild);
  }
  return { root: root, img: root.firstChild as HTMLElement, dim: root.lastChild as HTMLElement };
}

export function resolveTheme(theme: string): 'dark' | 'light' {
  if (theme === 'auto') return window.matchMedia && window.matchMedia('(prefers-color-scheme: light)').matches ? 'light' : 'dark';
  return theme === 'light' ? 'light' : 'dark';
}

export function applyAppearance(s: Settings, patterns?: MediaItem[] | null): void {
  const html = document.documentElement;
  const theme = resolveTheme(s.theme);
  html.setAttribute('data-theme', theme);
  html.style.setProperty('--accent', s.accent);
  const alpha = typeof s.tile_alpha === 'number' ? s.tile_alpha : 92;
  html.style.setProperty('--tile-alpha', String(Math.max(40, Math.min(100, alpha)) / 100));
  const bg = s.background || { kind: 'color', value: '', fit: 'cover', dim: 0.4 };
  const l = layer();
  const url = bgUrl(bg);
  html.setAttribute('data-bg', url ? bg.kind : 'color');
  const pat = bg.kind === 'pattern' && patterns ? patterns.filter(function (p) { return p.name === bg.value; })[0] : null;
  l.img.setAttribute('style', bgStyle(bg, pat));
  const blur = url && bg.kind !== 'pattern' ? Math.max(0, Math.min(20, bg.blur || 0)) : 0;
  l.img.style.setProperty('-webkit-filter', blur ? 'blur(' + blur + 'px)' : '');
  l.img.style.setProperty('filter', blur ? 'blur(' + blur + 'px)' : '');
  l.dim.style.opacity = url && bg.kind !== 'pattern' ? String(Math.max(0, Math.min(0.9, bg.dim))) : '0';
  applyHeader(s, theme);
}

/* ---- header colour: WCAG contrast ---- */
export type Rgb = [number, number, number];
export function parseHex(c: string): Rgb | null {
  const m = /^#([0-9a-f]{2})([0-9a-f]{2})([0-9a-f]{2})$/i.exec(c || '');
  return m ? [parseInt(m[1], 16), parseInt(m[2], 16), parseInt(m[3], 16)] : null;
}
/** WCAG 2.x relative luminance */
export function luminance(c: Rgb): number {
  const ch = c.map(function (v) { const x = v / 255; return x <= 0.03928 ? x / 12.92 : Math.pow((x + 0.055) / 1.055, 2.4); });
  return 0.2126 * ch[0] + 0.7152 * ch[1] + 0.0722 * ch[2];
}
export function contrast(a: Rgb, b: Rgb): number {
  const la = luminance(a), lb = luminance(b);
  return (Math.max(la, lb) + 0.05) / (Math.min(la, lb) + 0.05);
}
export const HEAD_LIGHT = '#ffffff', HEAD_DARK = '#111418';
/** the header text colour with the better contrast against bg */
export function autoHeaderColor(bg: Rgb): string {
  return contrast(parseHex(HEAD_LIGHT)!, bg) >= contrast(parseHex(HEAD_DARK)!, bg) ? HEAD_LIGHT : HEAD_DARK;
}
const THEME_BG: { [k: string]: Rgb } = { dark: [15, 17, 21], light: [243, 245, 249] };
const avgCache: { [url: string]: Rgb } = {};

/** effective colour behind the header: plain colour, theme background (patterns are faint lines on it), or the
 *  average of the top of an own picture (async, cached) darkened by the dim overlay. null = not known yet */
export function effectiveBg(s: Settings, theme: 'dark' | 'light'): Rgb | null {
  const bg = s.background || { kind: 'color', value: '', fit: 'cover', dim: 0 };
  if (bg.kind === 'color') return parseHex(bg.value) || THEME_BG[theme];
  if (bg.kind !== 'upload') return THEME_BG[theme];
  const url = bgUrl(bg), avg = url ? avgCache[url] : null;
  if (!avg) return null;
  const k = 1 - Math.max(0, Math.min(0.9, bg.dim || 0));
  return [Math.round(avg[0] * k), Math.round(avg[1] * k), Math.round(avg[2] * k)];
}

/** average colour of the top quarter of a picture (header area); cb only on success */
function sampleTop(url: string, cb: () => void): void {
  if (avgCache[url] || typeof Image === 'undefined') return;
  const img = new Image();
  img.onload = function () {
    try {
      const cv = document.createElement('canvas'); cv.width = 16; cv.height = 16;
      const cx = cv.getContext('2d');
      if (!cx) return;
      cx.drawImage(img, 0, 0, img.naturalWidth || img.width, Math.max(1, (img.naturalHeight || img.height) / 4), 0, 0, 16, 16);
      const d = cx.getImageData(0, 0, 16, 16).data;
      let r = 0, g = 0, b = 0;
      for (let i = 0; i < d.length; i += 4) { r += d[i]; g += d[i + 1]; b += d[i + 2]; }
      const n = d.length / 4;
      avgCache[url] = [Math.round(r / n), Math.round(g / n), Math.round(b / n)];
      cb();
    } catch (e) { /* tainted or no canvas: keep the fallback */ }
  };
  img.src = url;
}

/** sets --head-fg / --head-muted / --head-btn-bg / --head-btn-line / --head-shadow on <html> */
export function applyHeader(s: Settings, theme: 'dark' | 'light'): void {
  const html = document.documentElement;
  let fg = s.header_color && s.header_color !== 'auto' ? s.header_color : '';
  if (!fg) {
    const eb = effectiveBg(s, theme);
    if (!eb) {
      const url = bgUrl(s.background);
      if (url) sampleTop(url, function () { applyHeader(s, theme); });
      fg = s.background && s.background.kind === 'upload' ? HEAD_LIGHT : '';   /* own picture: light + shadow until sampled */
      if (!fg) fg = theme === 'light' ? HEAD_DARK : HEAD_LIGHT;
    } else fg = autoHeaderColor(eb);
  }
  const rgb = parseHex(fg) || [255, 255, 255];
  const light = luminance(rgb) > 0.4;
  html.setAttribute('data-head', light ? 'light' : 'dark');
  html.style.setProperty('--head-fg', fg);
  html.style.setProperty('--head-muted', 'rgba(' + rgb.join(',') + ',0.78)');
  html.style.setProperty('--head-btn-bg', light ? 'rgba(0,0,0,0.38)' : 'rgba(255,255,255,0.62)');
  html.style.setProperty('--head-btn-line', light ? 'rgba(255,255,255,0.28)' : 'rgba(0,0,0,0.22)');
  html.style.setProperty('--head-shadow', light ? '0 1px 3px rgba(0,0,0,0.55)' : '0 1px 2px rgba(255,255,255,0.5)');
}
