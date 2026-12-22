// SPDX-License-Identifier: GPL-3.0-or-later
// Tiny DOM helper instead of a framework: h('div.cls#id', {attrs}, children...). Event handlers: on<Event>.
type Child = Node | string | number | null | undefined | false | Child[];
export function h(sel: string, attrs?: { [k: string]: any } | null, ...children: Child[]): HTMLElement {
  const m = sel.match(/^[a-z0-9]+/i);
  const el = document.createElement(m ? m[0] : 'div');
  const cls = sel.match(/\.[\w-]+/g), id = sel.match(/#[\w-]+/);
  if (cls) el.className = cls.map(function (c) { return c.slice(1); }).join(' ');
  if (id) el.id = id[0].slice(1);
  if (attrs) for (const k in attrs) {
    const v = attrs[k];
    if (v === undefined || v === null || v === false) continue;
    if (k.slice(0, 2) === 'on' && typeof v === 'function') el.addEventListener(k.slice(2).toLowerCase(), v);
    else if (k === 'text') el.textContent = String(v);
    else if (k === 'html') el.innerHTML = String(v);
    else if (k === 'class') el.className = (el.className ? el.className + ' ' : '') + v;
    else el.setAttribute(k, v === true ? '' : String(v));
  }
  append(el, children);
  return el;
}
function append(el: Node, c: Child): void {
  if (c === null || c === undefined || c === false) return;
  if (Array.isArray(c)) { for (let i = 0; i < c.length; i++) append(el, c[i]); return; }
  el.appendChild(typeof c === 'object' ? c : document.createTextNode(String(c)));
}
export function clear(el: Node): void { while (el.firstChild) el.removeChild(el.firstChild); }
export function $(sel: string, root?: ParentNode): HTMLElement | null { return (root || document).querySelector(sel) as HTMLElement | null; }

// monochrome SVG icons (currentColor), no emoji: the console has no emoji font
const P: { [k: string]: string } = {
  plus: 'M11 5h2v6h6v2h-6v6h-2v-6H5v-2h6z',
  chip: 'M9 2h2v3h2V2h2v3h2a2 2 0 0 1 2 2v2h3v2h-3v2h3v2h-3v2a2 2 0 0 1-2 2h-2v3h-2v-3h-2v3H9v-3H7a2 2 0 0 1-2-2v-2H2v-2h3v-2H2V9h3V7a2 2 0 0 1 2-2h2zM8 8v8h8V8z',
  gear: 'M10.1 5.1L10.3 2.1 13.7 2.1 13.9 5.1 15.5 5.7 17.8 3.8 20.2 6.2 18.3 8.5 18.9 10.1 21.9 10.3 21.9 13.7 18.9 13.9 18.3 15.5 20.2 17.8 17.8 20.2 15.5 18.3 13.9 18.9 13.7 21.9 10.3 21.9 10.1 18.9 8.5 18.3 6.2 20.2 3.8 17.8 5.7 15.5 5.1 13.9 2.1 13.7 2.1 10.3 5.1 10.1 5.7 8.5 3.8 6.2 6.2 3.8 8.5 5.7zM12 8.8a3.2 3.2 0 1 0 0 6.4 3.2 3.2 0 0 0 0-6.4z',
  edit: 'M4 17.2V20h2.8l8.3-8.3-2.8-2.8zm14.7-7.5a1 1 0 0 0 0-1.4l-1.9-1.9a1 1 0 0 0-1.4 0l-1.5 1.5 2.8 2.8z',
  trash: 'M7 6h10l-1 14H8zm2-3h6l1 2h4v2H4V5h4z',
  back: 'M15.4 6.6 14 5.2 7.2 12l6.8 6.8 1.4-1.4L10 12z',
  check: 'M9 16.2 4.8 12l-1.4 1.4L9 19 21 7l-1.4-1.4z',
  search: 'M10 4a6 6 0 1 0 3.7 10.7l4.8 4.8 1.4-1.4-4.8-4.8A6 6 0 0 0 10 4zm0 2a4 4 0 1 1 0 8 4 4 0 0 1 0-8z',
  down: 'M6.6 8.6 5.2 10l6.8 6.8 6.8-6.8-1.4-1.4L12 14z',
  next: 'M8.6 17.4 10 18.8l6.8-6.8L10 5.2 8.6 6.6 14 12z',
  close: 'M6.4 5 5 6.4 10.6 12 5 17.6 6.4 19l5.6-5.6 5.6 5.6 1.4-1.4-5.6-5.6L19 6.4 17.6 5 12 10.6z',
  heart: 'M12 20.5 3.4 12a5.1 5.1 0 0 1 8.6-5.2A5.1 5.1 0 0 1 20.6 12z',
  hide: 'M2 12a12 12 0 0 1 20 0 12 12 0 0 1-20 0zm10-3a3 3 0 1 0 0 6 3 3 0 0 0 0-6zM4.5 3 21 19.5 19.5 21 3 4.5z',
  play: 'M8 5v14l11-7z',
  stop: 'M6 6h12v12H6z',
  download: 'M11 3h2v9.2l3.3-3.3 1.4 1.4L12 16l-5.7-5.7 1.4-1.4 3.3 3.3zM4 18h16v2H4z',
  refresh: 'M17.7 6.3A8 8 0 1 0 19.7 14h-2.1a6 6 0 1 1-1.4-6.2L13 11h7V4z',
  move: 'M12 2 8 6h3v5H6V8l-4 4 4 4v-3h5v5H8l4 4 4-4h-3v-5h5v3l4-4-4-4v3h-5V6h3z',
  image: 'M4 4h16a1 1 0 0 1 1 1v14a1 1 0 0 1-1 1H4a1 1 0 0 1-1-1V5a1 1 0 0 1 1-1zm1 13h14l-4.5-6-3.5 4.5-2.5-3zm3-7a1.5 1.5 0 1 0 0-3 1.5 1.5 0 0 0 0 3z',
  file: 'M6 3h7v6h6v12H6zm9 0 4 4h-4z',
  folder: 'M10 4H4a2 2 0 0 0-2 2v12a2 2 0 0 0 2 2h16a2 2 0 0 0 2-2V8a2 2 0 0 0-2-2h-8z',
};
export function icon(name: string): HTMLElement {
  const s = document.createElement('span');
  s.className = 'ic';
  s.setAttribute('aria-hidden', 'true');
  s.innerHTML = '<svg viewBox="0 0 24 24" width="24" height="24"><path fill="currentColor" d="' + (P[name] || '') + '"/></svg>';
  return s;
}
