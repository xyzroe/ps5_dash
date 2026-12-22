// SPDX-License-Identifier: GPL-3.0-or-later
// PS5-elfs (MIT, morsyfadl/PS5-elfs): hand-kept list of payload web pages {id, name, ports, match (title regex), repo}.
// Adds the repo as a record and its ports/title as evidence.

import fs from 'node:fs';

export const id = 'ps5elfs';
export const PATH = 'repos/morsyfadl/PS5-elfs/contents/dashboard/tools/known_payloads.json';

export function fromData(items) {
  return (items || []).filter((p) => p?.repo && p.ports?.length).map((p) => ({
    titleid: null, name: p.name, kind: 'payload', category: null, description: `web page on port ${p.ports[0]}`, version: null,
    source_repo: `https://github.com/${p.repo}`, artifact_url: null, sha256: null, icon_url: null,
    extra: { known_ports: p.ports, known_title: p.match || null },
  }));
}

export async function list({ gh, file } = {}) {
  if (file) return fromData(JSON.parse(fs.readFileSync(file, 'utf8')));
  return fromData(JSON.parse(await gh.get(PATH, { raw: true })));
}
