// SPDX-License-Identifier: GPL-3.0-or-later
// Appearance from settings: theme (dark/light/auto), accent, tile opacity and the background layer
// (#bg: colour, built-in photo, SVG pattern or uploaded picture; cover/contain/tile; dim overlay; blur via CSS
// filter on the layer itself -- backdrop-filter is not used, the console WebKit lacks it).
import { Settings } from './types';

export const ACCENTS = ['#4f8cff', '#7c5cff', '#e5484d', '#ff8a3d', '#f5c400', '#2fbf71', '#14b8c4', '#ec4899'];
export const BG_COLORS = ['', '#0b0d12', '#101826', '#1b1230', '#0f2a24', '#2a1414', '#e9edf3', '#f6efe4'];

/** CSS url of a background value, or '' for a plain colour */
export function bgUrl(bg: Settings['background']): string {
  const v = bg.value || '';
  if (bg.kind === 'builtin' && /^[a-z0-9-]+$/.test(v)) return '/bg/b/' + v + '.jpg';
  if (bg.kind === 'pattern' && /^[a-z0-9-]+$/.test(v)) return '/bg/p/' + v + '.svg';
  if (bg.kind === 'upload' && /^b\d+\.(jpg|png)$/.test(v)) return '/bg/u/' + v;
  return '';
}

/** inline style for the image layer (also used for previews in settings) */
export function bgStyle(bg: Settings['background']): string {
  const url = bgUrl(bg);
  if (!url) return bg.kind === 'color' && bg.value ? 'background-color:' + bg.value : '';
  if (bg.kind === 'pattern') return 'background-image:url(' + url + ');background-repeat:repeat;background-size:auto';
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

export function applyAppearance(s: Settings): void {
  const html = document.documentElement;
  html.setAttribute('data-theme', resolveTheme(s.theme));
  html.style.setProperty('--accent', s.accent);
  const alpha = typeof s.tile_alpha === 'number' ? s.tile_alpha : 92;
  html.style.setProperty('--tile-alpha', String(Math.max(40, Math.min(100, alpha)) / 100));
  const bg = s.background || { kind: 'color', value: '', fit: 'cover', dim: 0.4 };
  const l = layer();
  const url = bgUrl(bg);
  html.setAttribute('data-bg', url ? bg.kind : 'color');
  l.img.setAttribute('style', bgStyle(bg));
  const blur = url && bg.kind !== 'pattern' ? Math.max(0, Math.min(20, bg.blur || 0)) : 0;
  l.img.style.setProperty('-webkit-filter', blur ? 'blur(' + blur + 'px)' : '');
  l.img.style.setProperty('filter', blur ? 'blur(' + blur + 'px)' : '');
  l.dim.style.opacity = url && bg.kind !== 'pattern' ? String(Math.max(0, Math.min(0.9, bg.dim))) : '0';
}
