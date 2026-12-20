// SPDX-License-Identifier: GPL-3.0-or-later
// i18n: flat keys, locales/<lang>.json (en = source). t('key', {n: 3}) substitutes {n}; plural forms are keys with
// suffixes _one/_few/_many/_other chosen by the language's rule. New language = new file + entry in LOCALES.
// tools/i18n-check.mjs verifies that every key used in web/src exists in every locale and none is unused.
import en from '../locales/en.json';
import ru from '../locales/ru.json';

type Dict = { [k: string]: string };
const LOCALES: { [lang: string]: Dict } = { en: en as Dict, ru: ru as Dict };
export const LANGS = ['en', 'ru'];
let cur = 'en';

export function pluralForm(lang: string, n: number): string {
  n = Math.abs(n);
  if (lang === 'ru') {
    const m10 = n % 10, m100 = n % 100;
    if (m10 === 1 && m100 !== 11) return 'one';
    if (m10 >= 2 && m10 <= 4 && (m100 < 12 || m100 > 14)) return 'few';
    return 'many';
  }
  return n === 1 ? 'one' : 'other';
}

/** setting ('auto'|'en'|'ru') -> language; auto = browser language, then English */
export function resolveLang(setting: string, nav?: string): string {
  if (setting && setting !== 'auto' && LOCALES[setting]) return setting;
  const l = (nav || (typeof navigator !== 'undefined' ? navigator.language || '' : '')).toLowerCase().slice(0, 2);
  return LOCALES[l] ? l : 'en';
}

export function setLang(lang: string): void {
  cur = LOCALES[lang] ? lang : 'en';
  if (typeof document !== 'undefined') document.documentElement.setAttribute('lang', cur);
}
export function getLang(): string { return cur; }

export function t(key: string, params?: { [k: string]: string | number }): string {
  const d = LOCALES[cur], base = LOCALES.en;
  let k = key;
  if (params && typeof params.n === 'number') {
    const f = key + '_' + pluralForm(cur, params.n);
    if (d[f] !== undefined || base[f] !== undefined) k = f;
    else if (d[key + '_other'] !== undefined) k = key + '_other';
  }
  let s = d[k] !== undefined ? d[k] : base[k] !== undefined ? base[k] : key;
  if (params) for (const p in params) s = s.split('{' + p + '}').join(String(params[p]));
  return s;
}

export function has(key: string): boolean { return LOCALES[cur][key] !== undefined || LOCALES.en[key] !== undefined; }

/** display name from a {lang: text} map: current language, English, then the first non-empty value */
export function pickName(m: { [k: string]: string } | null | undefined, fallback: string): string {
  if (!m) return fallback;
  if (m[cur]) return m[cur];
  if (m.en) return m.en;
  for (const k in m) if (m[k]) return m[k];
  return fallback;
}
