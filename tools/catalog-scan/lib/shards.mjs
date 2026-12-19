// SPDX-License-Identifier: GPL-3.0-or-later
// Stage C: LLM only for ambiguous records. We prepare shards of 15-20 records with a trimmed
// evidence slice; cheap models run in parallel (collect + outputSchema = LLM_OUTPUT_SCHEMA);
// their answers go to data/signatures.overrides.json after one reconciliation pass.

export const SHARD_SIZE = 18;
export const MAX_EVIDENCE_PER_RECORD = 25;

export const LLM_OUTPUT_SCHEMA = {
  $schema: 'https://json-schema.org/draft/2020-12/schema',
  title: 'catalog-scan stage C verdicts',
  type: 'object',
  required: ['verdicts'],
  properties: {
    verdicts: {
      type: 'array',
      items: {
        type: 'object',
        required: ['key', 'service', 'reason'],
        additionalProperties: false,
        properties: {
          key: { type: 'string', description: 'titleid or pm_id from the input' },
          service: { type: 'boolean', description: 'program listens on a TCP/UDP port on the console' },
          ports: { type: 'array', items: { type: 'object', required: ['port', 'proto'],
            properties: { port: { type: 'integer', minimum: 1, maximum: 65535 }, proto: { enum: ['tcp', 'udp'] } } } },
          kind: { enum: ['http', 'ftp', 'ssh', 'telnet', 'tcp', 'udp'] },
          path: { type: 'string', description: 'HTTP path of the UI, default /' },
          confidence: { enum: ['low', 'medium', 'high'] },
          reason: { type: 'string', maxLength: 300 },
          evidence: { type: 'array', items: { type: 'string', description: 'file:line from the input' } },
        },
      },
    },
  },
};

export const LLM_PROMPT = `You classify PS5 homebrew. For each record decide whether the program itself LISTENS on a
port on the console (web UI, FTP/SSH/telnet server, RPC/API used by a phone/PC companion). Network CLIENTS
(streaming players, browsers, downloaders without a server) are service=false. Elfldr ports 9020/9021 belong to
the loader, not to the app. Use only the given evidence; when unsure set confidence=low. Answer with the schema.`;

export function shardKey(rec) { return rec.titleid || rec.pm_id || rec.repo; }

export function makeShards(items, size = SHARD_SIZE) {
  const shards = [];
  for (let i = 0; i < items.length; i += size) {
    shards.push({
      prompt: LLM_PROMPT,
      records: items.slice(i, i + size).map(({ rec, summary, rows }) => ({
        key: shardKey(rec), name: rec.name, description: rec.description, repo: rec.repo,
        reasons: summary.reasons, ports: summary.ports.slice(0, 8),
        evidence: rows.slice(0, MAX_EVIDENCE_PER_RECORD).map((r) => `${r.file} [${r.rule}] ${r.snippet}`),
      })),
    });
  }
  return shards;
}

/** LLM verdict -> override entry. Conflicting verdicts for one key: keep the higher confidence. */
export function verdictsToOverrides(verdictLists) {
  const rank = { low: 0, medium: 1, high: 2 };
  const out = {};
  for (const list of verdictLists) {
    for (const v of list.verdicts || []) {
      const ov = v.service && v.ports?.length
        ? { ports: v.ports, kind: v.kind || 'http', path: v.path || '/', confidence: v.confidence || 'low', note: `llm: ${v.reason}` }
        : { drop: true, note: `llm: ${v.reason}` };
      const prev = out[v.key];
      if (!prev || rank[ov.confidence || 'low'] > rank[prev.confidence || 'low']) out[v.key] = ov;
    }
  }
  return out;
}
