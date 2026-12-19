// SPDX-License-Identifier: GPL-3.0-or-later
// Stage E: docs/signatures-review.md (low/medium for the owner to verify on 12.60) + titleid checks.

import { shardKey } from './shards.mjs';

export const TITLEID_RE = /^[A-Z]{4}\d{5}$/;

/** Collision check for our shortcut titleid. Sony prefixes (PPSA/CUSA/...) are avoided too. */
export function collisions(candidate, taken) {
  const id = String(candidate).toUpperCase();
  const set = new Set(taken.map((t) => String(t).toUpperCase()));
  const prefix = id.slice(0, 4);
  const samePrefix = [...set].filter((t) => t.startsWith(prefix)).sort();
  const sonyPrefix = /^(PPSA|CUSA|PCAS|PCJS|PCKS|ECAS|ELAS|EPPA|ERPA|NPXS|NPXX|PPSM)$/.test(prefix);
  return { candidate: id, valid_format: TITLEID_RE.test(id), exact_collision: set.has(id),
    same_prefix: samePrefix, sony_prefix: sonyPrefix, ok: TITLEID_RE.test(id) && !set.has(id) && !sonyPrefix };
}

function row(cells) { return `| ${cells.map((c) => String(c ?? '').replace(/\|/g, '\\|').replace(/\n/g, ' ')).join(' | ')} |`; }

export function reviewMarkdown(src, results, overrides) {
  const L = [];
  L.push('# Сигнатуры: проверка владельцем (PS5 12.60)', '');
  L.push('Сгенерировано `tools/catalog-scan/cli.mjs build`. Не править руками: правки — в',
    '`data/signatures.overrides.json`, затем `build`. Проверенную на консоли сигнатуру пометить',
    '`"verified": true` через override.', '');
  L.push('Как проверять: запустить приложение, открыть `http://<ip консоли>:<порт>/` (или FTP/telnet-клиентом),',
    'отметить ✅/❌ и, если порт другой, вписать фактический.', '');
  const by = (c) => src.signatures.filter((s) => s.confidence === c && !s.verified);
  for (const [c, title] of [['low', 'Low (не входят в ELF, пока не подтверждены)'], ['medium', 'Medium (входят в ELF, нужна проверка)']]) {
    const list = by(c);
    L.push(`## ${title}: ${list.length}`, '');
    if (!list.length) { L.push('—', ''); continue; }
    L.push(row(['id', 'titleid / pm_id', 'порты', 'тип', 'URL', 'почему', 'OK?']), row(['---', '---', '---', '---', '---', '---', '---']));
    for (const s of list) {
      const why = s.note || (s.evidence || []).slice(0, 2).map((e) => `${e.file} [${e.rule}]`).join('; ');
      L.push(row([s.id, s.titleid || s.pm_id || '', s.ports.map((p) => `${p.port}/${p.proto}`).join(', '), s.kind, s.url || '', why, '']));
    }
    L.push('');
  }
  const high = src.signatures.filter((s) => s.confidence === 'high' && !s.verified);
  L.push(`## High (README + код): ${high.length}`, '', 'Достаточно выборочной проверки.', '');
  L.push(row(['id', 'порты', 'URL']), row(['---', '---', '---']));
  for (const s of high) L.push(row([s.id, s.ports.map((p) => p.port).join(', '), s.url || '']));
  L.push('');
  const left = results.filter((x) => x.summary.cls === 'ambiguous' && !overrides[shardKey(x.rec)]);
  L.push(`## Неразобранные неоднозначные записи (этап C): ${left.length}`, '');
  for (const x of left) L.push(`- ${shardKey(x.rec)} ${x.rec.name}: ${x.summary.reasons.join(', ')}`);
  L.push('');
  return L.join('\n');
}
