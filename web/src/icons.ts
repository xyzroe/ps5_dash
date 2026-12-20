// SPDX-License-Identifier: GPL-3.0-or-later
// Tile icons: the payload's icon from Payload Manager (cached by the server, /icon/pm/...), built-in monochrome
// glyphs (own SVG paths, GPL), uploaded PNG/SVG (/icon/u<N>.png|svg) and a letter avatar as the fallback.
// Tile.icon values: "pm", "glyph:<name>", "upload:<file>", or empty / a signature icon id (auto by settings.icon_source;
// glyph by keywords). Logos of third-party payloads are not shipped: PM serves them from its catalogs.
import { h } from './h';

export const GLYPHS: { [k: string]: string } = {
  globe: 'M12 2a10 10 0 1 0 0 20 10 10 0 0 0 0-20zm6.9 6h-3a15.7 15.7 0 0 0-1.4-3.9A8 8 0 0 1 18.9 8zM12 4c.8 1.2 1.5 2.5 1.9 4h-3.8c.4-1.5 1.1-2.8 1.9-4zM4.3 14a8 8 0 0 1 0-4h3.4a16.5 16.5 0 0 0 0 4zm.8 2h3a15.7 15.7 0 0 0 1.4 3.9A8 8 0 0 1 5.1 16zm3-8h-3a8 8 0 0 1 4.4-3.9C8.9 5.3 8.4 6.6 8.1 8zM12 20c-.8-1.2-1.5-2.5-1.9-4h3.8c-.4 1.5-1.1 2.8-1.9 4zm2.3-6H9.7a14.7 14.7 0 0 1 0-4h4.6a14.7 14.7 0 0 1 0 4zm.3 5.9c.6-1.2 1.1-2.5 1.4-3.9h3a8 8 0 0 1-4.4 3.9zm1.7-5.9a16.5 16.5 0 0 0 0-4h3.4a8 8 0 0 1 0 4z',
  folder: 'M10 4H4a2 2 0 0 0-2 2v12a2 2 0 0 0 2 2h16a2 2 0 0 0 2-2V8a2 2 0 0 0-2-2h-8z',
  terminal: 'M3 4h18a1 1 0 0 1 1 1v14a1 1 0 0 1-1 1H3a1 1 0 0 1-1-1V5a1 1 0 0 1 1-1zm2.4 4L4 9.4 6.6 12 4 14.6 5.4 16l4-4zM11 15v2h7v-2z',
  download: 'M11 3h2v9.2l3.3-3.3 1.4 1.4L12 16l-5.7-5.7 1.4-1.4 3.3 3.3zM4 18h16v2H4z',
  gamepad: 'M7 7h10a5 5 0 0 1 4.9 6l-.6 3a3 3 0 0 1-5.2 1.4L14.5 16h-5l-1.6 1.4A3 3 0 0 1 2.7 16l-.6-3A5 5 0 0 1 7 7zm0 3v1.5H5.5v2H7V15h2v-1.5h1.5v-2H9V10zm8.5.5a1 1 0 1 0 0 2 1 1 0 0 0 0-2zm2 2a1 1 0 1 0 0 2 1 1 0 0 0 0-2z',
  store: 'M4 4h16l1 5a3 3 0 0 1-2 2.8V20H5v-8.2A3 3 0 0 1 3 9zm3 9v5h4v-5zm6 0v3h4v-3z',
  film: 'M4 4h16a1 1 0 0 1 1 1v14a1 1 0 0 1-1 1H4a1 1 0 0 1-1-1V5a1 1 0 0 1 1-1zm1 2v2h2V6zm12 0v2h2V6zM5 10v2h2v-2zm12 0v2h2v-2zM5 14v2h2v-2zm12 0v2h2v-2zM9 6v12h6V6z',
  music: 'M9 4l11-2v13.5a3 3 0 1 1-2-2.8V6.3l-7 1.3v9.9a3 3 0 1 1-2-2.8z',
  save: 'M5 3h11l4 4v12a2 2 0 0 1-2 2H6a2 2 0 0 1-2-2V4a1 1 0 0 1 1-1zm2 2v4h8V5zm5 8a3 3 0 1 0 0 6 3 3 0 0 0 0-6z',
  bolt: 'M13 2 4 14h6l-1 8 9-12h-6z',
  grid: 'M4 4h7v7H4zm9 0h7v7h-7zM4 13h7v7H4zm9 0h7v7h-7z',
  server: 'M4 3h16a1 1 0 0 1 1 1v6a1 1 0 0 1-1 1H4a1 1 0 0 1-1-1V4a1 1 0 0 1 1-1zm0 10h16a1 1 0 0 1 1 1v6a1 1 0 0 1-1 1H4a1 1 0 0 1-1-1v-6a1 1 0 0 1 1-1zm2-7v2h2V6zm0 10v2h2v-2z',
  chart: 'M4 20V10h3v10zm6 0V4h3v16zm6 0v-7h3v7z',
  code: 'M8.6 16.6 4 12l4.6-4.6L10 8.8 6.8 12l3.2 3.2zm6.8 0L14 15.2l3.2-3.2L14 8.8l1.4-1.4L20 12z',
  cloud: 'M6.5 19a4.5 4.5 0 0 1-.6-9A6.5 6.5 0 0 1 18.4 9 5 5 0 0 1 18 19z',
  shield: 'M12 2 4 5v6c0 5 3.4 9.7 8 11 4.6-1.3 8-6 8-11V5z',
  puzzle: 'M10 3a2 2 0 0 1 4 0v2h5v5h-2a2 2 0 1 0 0 4h2v5h-5v-2a2 2 0 1 0-4 0v2H5v-5h2a2 2 0 1 0 0-4H5V5h5z',
  wrench: 'M21 6.5a5.5 5.5 0 0 1-7.4 5.2L6.4 19a2 2 0 0 1-2.8-2.8l7.3-7.2A5.5 5.5 0 0 1 17.5 1.6L14 5l1 3 3 1z',
};
export const GLYPH_NAMES = Object.keys(GLYPHS);

const KEYWORDS: [RegExp, string][] = [
  [/ftp|file|nfs|smb|explor|browser/, 'folder'], [/term|shell|telnet|ssh|klog|log/, 'terminal'],
  [/torrent|transmission|download|upload|ps5upload/, 'download'], [/store|shop|catalog/, 'store'],
  [/retro|emu|play|game|kstuff|ghost|bfpilot/, 'gamepad'], [/media|video|jelly|plex|kodi|movie|film/, 'film'],
  [/music|audio|radio/, 'music'], [/save|backup|garlic/, 'save'], [/cheat|trainer|hack/, 'bolt'],
  [/manager|pldmgr|home-?screen|launcher/, 'grid'], [/elfldr|loader|etahen|hen|kernel/, 'puzzle'],
  [/web|http|dash|site/, 'globe'], [/stat|monitor|temp|sys/, 'chart'], [/dev|debug|gdb|code/, 'code'],
];

export function glyphFor(name: string): string | null {
  const s = (name || '').toLowerCase();
  if (GLYPHS[s]) return s;
  for (let i = 0; i < KEYWORDS.length; i++) if (KEYWORDS[i][0].test(s)) return KEYWORDS[i][1];
  return null;
}

export function glyphSvg(name: string): string {
  return '<svg viewBox="0 0 24 24" width="24" height="24" aria-hidden="true"><path fill="currentColor" d="' + (GLYPHS[name] || '') + '"/></svg>';
}

function hue(s: string): number { let x = 7; for (let i = 0; i < s.length; i++) x = (x * 31 + s.charCodeAt(i)) % 9973; return (x * 137) % 360; }

/** the icon element of a tile: <span.tile-icon> with an image, a glyph or a letter.
 *  icon: "upload:<file>" (own), "glyph:<name>" (built-in), "pm" (Payload Manager), null / signature icon id = auto:
 *  the global source decides (pm: the payload's icon from Payload Manager if the server has one, else a glyph). */
export function tileIcon(icon: string | null, name: string, sigId: string | null, pmIcon?: string | null, source?: string): HTMLElement {
  const el = h('span.tile-icon', { 'aria-hidden': 'true', style: 'background:hsl(' + hue(name) + ',45%,42%)' });
  const v = icon || '';
  const img = function (src: string) {
    el.className += ' has-img';
    el.removeAttribute('style');
    el.appendChild(h('img', { src: src, alt: '' }));
    return el;
  };
  if (v.indexOf('upload:') === 0 && /^u\d+\.(png|svg)$/.test(v.slice(7))) return img('/icon/' + v.slice(7));
  const pmOk = !!pmIcon && /^\/icon\/pm\/[A-Za-z0-9_-]+\.(png|jpg|svg)$/.test(pmIcon);
  if (pmOk && (v === 'pm' || (v.indexOf('glyph:') !== 0 && (source || 'pm') === 'pm'))) return img(pmIcon!);
  const g = v.indexOf('glyph:') === 0 ? v.slice(6) : glyphFor(v === 'pm' ? '' : v) || glyphFor(sigId || '');
  if (g && GLYPHS[g]) { el.className += ' has-glyph'; el.innerHTML = glyphSvg(g); return el; }
  el.textContent = name.charAt(0).toUpperCase();
  return el;
}
